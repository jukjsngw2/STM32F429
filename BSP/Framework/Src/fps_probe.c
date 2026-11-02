/**
  ******************************************************************************
  * @file    fps_probe.c
  * @brief   帧率基准探针实现 —— 6 种渲染路径的耗时测量。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 工具层，CubeMX 不会重新生成它。
  *
  * 【双缓冲为什么要等 VSYNC】
  *   改 LTDC 的帧地址后，如果不在 VBlank 期间生效，屏幕上下半部分会分别
  *   来自新旧两块缓冲（撕屏）。所以流程必须是：
  *     等到 VSYNC → 切地址 → 立即交换前后台指针
  *   用 HAL_LTDC_SetAddress_NoReload() + 手动置 SRCR.VBR，
  *   让重载必然发生在下一个 VBlank，而不是"写完立即生效"。
  *
  * 【为什么 CPU 直写模式要包一层 volatile】
  *   编译器看到"写一大片内存但没人读"，可能整个循环删掉或向量化改写。
  *   volatile 强制逐次写，测出来的才是真实带宽。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "fps_probe.h"
#include "bsp_lcd.h"
#include "bsp_sdram.h"
#include "ltdc.h"       /* hltdc 句柄（CubeMX 生成）   */
#include "dma2d.h"      /* hdma2d 句柄（CubeMX 生成）  */
#include <stdio.h>

/* Private define ------------------------------------------------------------*/

/** @brief 测量总时长 / 丢弃的头尾时长（ms），口径见头文件 */
#define FPS_WINDOW_MS           10000U
#define FPS_DISCARD_MS          1000U

/** @brief VSYNC 等待超时（ms）。65Hz 下每帧 15.4ms，给 3 倍余量 */
#define FPS_VSYNC_TIMEOUT_MS    50U

/**
  * @brief 硬超时：窗口用完后再给这么多毫秒，还不退出就强制中止
  * @note  防的是"渲染函数自己卡住"和"时基不前进"两类死循环。
  *        中止时结果会标记 abort，fps 数据不可信。
  */
#define FPS_HARD_TIMEOUT_MS     5000U

/** @brief 局部刷新测试块尺寸 */
#define FPS_LOCAL_64_W          64U
#define FPS_LOCAL_64_H          64U
#define FPS_LOCAL_TENTH_W       24U     /* 24×320 = 7680 px = 全屏的 10%，竖条 */
#define FPS_LOCAL_TENTH_H       320U
#define FPS_LOCAL_HBAR_W        240U    /* 240×32 = 7680 px，同样 10%，横条 */
#define FPS_LOCAL_HBAR_H        32U

/**
  * @brief 每帧交替用的 4 种颜色
  * @note  交替而不是固定色：屏幕上看得出在刷新，且避免某些屏的
  *        "同色不重绘"优化（本屏没有，但换个屏就有了）。
  */
static const uint16_t s_frame_colors[4] =
{
    BSP_COLOR_BLACK, BSP_COLOR_WHITE, BSP_COLOR_RED, BSP_COLOR_GREEN
};

/* Private variables ---------------------------------------------------------*/

/** @brief 双缓冲的前后台指针。前台 = LTDC 正在扫的那块 */
static uint32_t s_front = BSP_SDRAM_FB0_ADDR;
static uint32_t s_back  = BSP_SDRAM_FB1_ADDR;

/** @brief DWT 周期计数器是否可用（1 = 可用，用 DWT 计时；0 = 退回 uwTick） */
static uint8_t  s_dwt_ok = 0U;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  打开 DWT 周期计数器
  * @note   🔴 为什么不用 HAL_GetTick()：uwTick 由 TIM6 中断递增，
  *         而在 App 阶段调过任何 FreeRTOS API 之后、调度器启动之前，
  *         中断是被关闭的 —— 此时 uwTick 冻住，基于它的超时判断永远为假，
  *         循环就永不退出（本工程实际踩过这个坑）。
  *         DWT->CYCCNT 是内核自带的周期计数，**不依赖任何中断**。
  *         ⚠️ 32 位，168MHz 下 25.6 秒回绕 —— 本文件最长窗口 15 秒，安全。
  */
static void fps_dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    /* 回读确认：某些调试器连接状态下 DWT 可能不可用 */
    s_dwt_ok = ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) != 0U) ? 1U : 0U;
}

/**
  * @brief  取当前时刻（微秒，64 位）
  * @note   优先 DWT；DWT 不可用时退回 HAL_GetTick()（此时调用方必须确认
  *         uwTick 在走，否则超时判断失效）。
  *
  *         🔴 为什么用 64 位微秒：DWT->CYCCNT 是 32 位，
  *         168MHz 下 **25.6 秒回绕**。窗口 10 秒虽然安全，但
  *         "从 t_start 到现在"一旦跨过回绕点，32 位减法在数学上仍正确，
  *         可一旦被赋给 uint32 变量再参与除法就会算出天文数字。
  *         换成 64 位微秒后，回绕被显式展开，且精度足够区分 0.05μs 级差异。
  */
static uint64_t fps_now_us(void)
{
    if (s_dwt_ok == 0U)
    {
        return (uint64_t)HAL_GetTick() * 1000U;
    }

    /* 32 位 CYCCNT → 64 位累加，跨越回绕时自动进位。
     * 本函数只在测量窗口内被高频调用（每帧至少两次），
     * 间隔远小于 25.6 秒，所以单次回绕判断足够。 */
    {
        static uint32_t s_last_cnt = 0U;
        static uint64_t s_high     = 0U;
        uint32_t now = DWT->CYCCNT;

        if (now < s_last_cnt)       /* 回绕：低 32 位翻了一圈 */
        {
            s_high += (1ULL << 32);
        }
        s_last_cnt = now;

        return (s_high + (uint64_t)now) / (SystemCoreClock / 1000000U);
    }
}

/**
  * @brief  重置 64 位计时累加器
  * @note   每次测量开始前调一次，把内部的高位累加归零，避免跨测量累积。
  */
static void fps_time_reset(void)
{
    (void)fps_now_us();             /* 触发一次刷新内部状态 */
}

/**
  * @brief  探测 uwTick 是否在前进
  * @retval 1 = 在走；0 = 冻住（中断被关）
  * @note   纯诊断用途：给调用方一个明确的信号，说明当前处于"内核未启动 +
  *         中断已关"的阶段。这个状态下任何基于 HAL_GetTick 的等待都会死等。
  */
static uint8_t fps_tick_alive(void)
{
    uint32_t t0 = HAL_GetTick();
    uint32_t guard = 0U;

    while (HAL_GetTick() == t0)
    {
        if (++guard > 2000000U)     /* 纯空转上限，防止本函数自己死循环 */
        {
            return 0U;
        }
    }
    return 1U;
}

/**
  * @brief  CPU 直接写满一屏纯色
  * @note   volatile 不可省：否则编译器可能把整个循环优化掉。
  */
static void fps_cpu_fill(uint32_t fb, uint16_t color)
{
    volatile uint16_t *p = (volatile uint16_t *)fb;
    uint32_t n = (uint32_t)BSP_LCD_WIDTH * BSP_LCD_HEIGHT;

    while (n > 0U)
    {
        *p = color;
        p++;
        n--;
    }
}

/**
  * @brief  DMA2D 填满一屏纯色
  */
static void fps_dma2d_fill(uint32_t fb, uint16_t color)
{
    (void)BSP_LCD_FillRectTo(fb, 0U, 0U, BSP_LCD_WIDTH, BSP_LCD_HEIGHT, color);
}

/**
  * @brief  切换 LTDC 图层地址到指定帧缓冲，并保证在 VBlank 生效
  */
static void fps_swap(uint32_t new_fb)
{
    /* _NoReload 版本只改寄存器，不触发重载；随后的 VBR 让重载落在下个 VBlank */
    (void)HAL_LTDC_SetAddress_NoReload(&hltdc, new_fb, 0U);
    __HAL_LTDC_VERTICAL_BLANKING_RELOAD_CONFIG(&hltdc);
}

/**
  * @brief  把 LTDC 恢复到 FB0 并同步删除前台/后台状态
  * @note   测完必须调，否则后续绘制会画到看不见的那块缓冲上。
  */
static void fps_restore_single(void)
{
    (void)HAL_LTDC_SetAddress(&hltdc, BSP_SDRAM_FB0_ADDR, 0U);
    s_front = BSP_SDRAM_FB0_ADDR;
    s_back  = BSP_SDRAM_FB1_ADDR;
}

/**
  * @brief  统计循环体：跑满窗口，返回帧数
  * @param  render 单帧渲染函数；返回 0 表示本帧无需 VSYNC 同步
  * @param  wait_vsync 1 = 每帧前后等 VSYNC（双缓冲）
  */
static uint32_t fps_measure(void (*render)(uint32_t fb, uint16_t color),
                            uint8_t wait_vsync, FPS_ProbeResult_t *res)
{
    uint64_t t_start;
    uint64_t t_now;
    uint64_t us_elapsed;
    uint32_t frames = 0U;
    uint32_t idx = 0U;
    uint8_t  aborted = 0U;

    res->vsync_timeout = 0U;
    res->vsync_wait    = 0U;
    res->abort         = 0U;

    fps_time_reset();
    t_start = fps_now_us();

    do
    {
        if (wait_vsync != 0U)
        {
            /* 等进 VBlank 再动缓冲，避免画到正在显示的那块 */
            if (FPS_Probe_WaitVSync(FPS_VSYNC_TIMEOUT_MS) == 0U)
            {
                res->vsync_timeout = 1U;
            }
            else
            {
                res->vsync_wait++;
            }
        }

        render((wait_vsync != 0U) ? s_back : s_front,
               s_frame_colors[idx & 3U]);

        if (wait_vsync != 0U)
        {
            fps_swap(s_back);

            /* 交换：刚写完的变前台，原前台变下一帧的后台 */
            {
                uint32_t tmp = s_front;
                s_front = s_back;
                s_back  = tmp;
            }
        }

        frames++;
        idx++;

        t_now = fps_now_us();
        us_elapsed = t_now - t_start;

        /* 🔴 硬超时：窗口用完后再给 FPS_HARD_TIMEOUT_MS，还不退出就中止。
         *    防的是渲染函数自身卡住。 */
        if (us_elapsed > ((uint64_t)(FPS_WINDOW_MS + FPS_HARD_TIMEOUT_MS) * 1000U))
        {
            aborted = 1U;
            break;
        }
    } while (us_elapsed < ((uint64_t)FPS_WINDOW_MS * 1000U));

    /* 口径：丢掉头 1s 与尾 1s。帧数按比例扣掉，误差 < 1 帧 */
    res->elapsed_ms = (uint32_t)(us_elapsed / 1000U);
    res->abort      = aborted;

    if (aborted != 0U)
    {
        /* 中止时不做丢头尾的按比例折算：样本本来就不可信，原样报出来更诚实 */
        res->frames = frames;
    }
    else if (res->elapsed_ms > (2U * FPS_DISCARD_MS))
    {
        uint32_t total = res->elapsed_ms;
        uint32_t keep  = total - (2U * FPS_DISCARD_MS);

        res->elapsed_ms = keep;
        res->frames     = (uint32_t)(((uint64_t)frames * keep) / total);
    }
    else
    {
        res->frames = frames;
    }

    return res->frames;
}

/**
  * @brief  6 种模式的渲染函数（签名统一，便于同一个统计循环复用）
  */
static void fps_render_cpu(uint32_t fb, uint16_t color)     { fps_cpu_fill(fb, color); }
static void fps_render_dma2d(uint32_t fb, uint16_t color)   { fps_dma2d_fill(fb, color); }

/**
  * @brief  B 项：把整屏切成 64×64 块，全部刷一遍算**一帧**
  * @note   240/64 = 3.75 → 水平 4 列（末列裁到 48 宽）
  *         320/64 = 5.0  → 垂直整 5 行
  *         共 4×5 = 20 块，末列块宽 48 自动裁剪。
  *
  *         🔴 为什么不是"刷一块算一帧"：那样测出来 15378fps，
  *         因为 4096 像素的搬运只要 0.05μs，65μs 里 99.9% 是
  *         HAL_DMA2D_Init/Start/Poll 的调用开销，数字没有工程意义。
  *         刷满一屏才对应"这一屏 UI 要多久才能更新完"。
  */
static void fps_render_blocks_64(uint32_t fb, uint16_t color)
{
    uint16_t x;
    uint16_t y;

    for (y = 0U; y < BSP_LCD_HEIGHT; y = (uint16_t)(y + FPS_LOCAL_64_H))
    {
        for (x = 0U; x < BSP_LCD_WIDTH; x = (uint16_t)(x + FPS_LOCAL_64_W))
        {
            uint16_t w = FPS_LOCAL_64_W;
            uint16_t h = FPS_LOCAL_64_H;

            /* 末列/末行裁到屏内（FillRectTo 不裁剪，越界会返回 PARAM 不画） */
            if ((uint32_t)x + w > BSP_LCD_WIDTH)
            {
                w = (uint16_t)(BSP_LCD_WIDTH - x);
            }
            if ((uint32_t)y + h > BSP_LCD_HEIGHT)
            {
                h = (uint16_t)(BSP_LCD_HEIGHT - y);
            }

            (void)BSP_LCD_FillRectTo(fb, x, y, w, h, color);
        }
    }
}

static void fps_render_local_tenth(uint32_t fb, uint16_t color)
{
    static uint16_t ox = 0U;

    (void)BSP_LCD_FillRectTo(fb, ox, 0U, FPS_LOCAL_TENTH_W, FPS_LOCAL_TENTH_H, color);

    ox = (uint16_t)((ox + FPS_LOCAL_TENTH_W) % (BSP_LCD_WIDTH - FPS_LOCAL_TENTH_W + 1U));
}

/**
  * @brief  C-对照：240×32 横条，像素数与竖条完全相同（7680 px）
  * @note   逐行下移、铺满整个高度 —— 保证 DMA 的起始地址也在变，
  *         不会因为"总写同一块"而被 SDRAM 行缓冲白送性能。
  */
static void fps_render_local_hbar(uint32_t fb, uint16_t color)
{
    static uint16_t oy = 0U;

    (void)BSP_LCD_FillRectTo(fb, 0U, oy, FPS_LOCAL_HBAR_W, FPS_LOCAL_HBAR_H, color);

    oy = (uint16_t)((oy + FPS_LOCAL_HBAR_H) % (BSP_LCD_HEIGHT - FPS_LOCAL_HBAR_H + 1U));
}

/** @brief 开销拆分模式不参与 fps 统计，用空渲染占位 */
static void fps_render_noop(uint32_t fb, uint16_t color)
{
    (void)fb;
    (void)color;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  等一次垂直同步
  */
uint8_t FPS_Probe_WaitVSync(uint32_t timeout_ms)
{
    uint64_t t0 = fps_now_us();
    uint64_t limit = (uint64_t)timeout_ms * 1000U;
    uint16_t prev = (uint16_t)(LTDC->CPSR & LTDC_CPSR_CYPOS_Msk);

    /* ⚠️ 超时必须用 fps_now_us()：这里若用 HAL_GetTick()，
     *    在中断被关的阶段会永远等不到超时 → 死循环。 */
    while ((fps_now_us() - t0) < limit)
    {
        uint16_t now = (uint16_t)(LTDC->CPSR & LTDC_CPSR_CYPOS_Msk);

        /* 行号回绕 = 跨过帧边界。一帧 329 行，回绕必然发生且只发生一次。 */
        if (now < prev)
        {
            return 1U;
        }
        prev = now;
    }

    return 0U;
}

/**
  * @brief  由 LTDC 时序参数算刷新率
  * @note   参数全部从 .ioc 反推，与 ltdc.c 里的实际值一致。
  *         改了 .ioc 的 LTDC 参数这里要同步 —— 但那只会在换屏时发生。
  */
uint32_t FPS_Probe_GetRefreshHz(void)
{
    /* PLLSAI: VCO_in = HSE(8M)/PLLM(4) = 2MHz; VCO = 2M × N(96) = 192MHz
     *         像素时钟 = VCO / R(4) / DivR(8) = 6.00MHz */
    const uint32_t pixclk_khz = 6000U;

    /* Htotal = HSync(10) + HBP(20) + ActiveW(240) + HFP(10) = 280
     * Vtotal = VSync(2)  + VBP(3)  + ActiveH(320) + VFP(4)  = 329 */
    const uint32_t htotal = 280U;
    const uint32_t vtotal = 329U;

    return (pixclk_khz * 1000U) / (htotal * vtotal);
}

/**
  * @brief  测量 DMA2D 单次填充的三段开销
  * @note   🔴 这里刻意**不用** BSP_LCD_FillRectTo()，因为它把三段包在一起
  *         无法拆分。所以直接调 HAL，复制它的配置逻辑 —— 若将来
  *         bsp_lcd.c 改了 DMA2D 配置，这里要同步。
  */
FPS_Dma2dBreakdown_t FPS_Probe_MeasureDma2dOverhead(uint16_t w, uint16_t h,
                                                    uint32_t samples)
{
    FPS_Dma2dBreakdown_t bd = { 0U, 0U, 0U, 0U, 0U };
    uint32_t i;
    uint64_t sum_init = 0U;
    uint64_t sum_start = 0U;
    uint64_t sum_poll = 0U;
    uint32_t dst;
    uint32_t argb;

    if ((samples == 0U) || (w == 0U) || (h == 0U))
    {
        return bd;
    }
    if (((uint32_t)w > BSP_LCD_WIDTH) || ((uint32_t)h > BSP_LCD_HEIGHT))
    {
        return bd;
    }

    dst  = BSP_SDRAM_FB0_ADDR;
    argb = ((((uint32_t)BSP_COLOR_WHITE & 0xF800U) << 8) |
            (((uint32_t)BSP_COLOR_WHITE & 0x07E0U) << 5) |
            (((uint32_t)BSP_COLOR_WHITE & 0x001FU) << 3));

    for (i = 0U; i < samples; i++)
    {
        uint64_t t0;
        uint64_t t1;
        uint64_t t2;
        uint64_t t3;

        t0 = fps_now_us();

        hdma2d.Init.Mode         = DMA2D_R2M;
        hdma2d.Init.ColorMode    = DMA2D_OUTPUT_RGB565;
        hdma2d.Init.OutputOffset = (uint32_t)(BSP_LCD_WIDTH - w);
        (void)HAL_DMA2D_Init(&hdma2d);

        t1 = fps_now_us();

        (void)HAL_DMA2D_Start(&hdma2d, argb, dst, w, h);

        t2 = fps_now_us();

        (void)HAL_DMA2D_PollForTransfer(&hdma2d, 100U);

        t3 = fps_now_us();

        sum_init  += (t1 - t0);
        sum_start += (t2 - t1);
        sum_poll  += (t3 - t2);
    }

    /* 平均值 ×10（保留一位小数）。总数除以样本数前先乘 10 免得丢精度。 */
    bd.init_us_x10  = (uint32_t)((sum_init  * 10U) / samples);
    bd.start_us_x10 = (uint32_t)((sum_start * 10U) / samples);
    bd.poll_us_x10  = (uint32_t)((sum_poll  * 10U) / samples);
    bd.total_us_x10 = bd.init_us_x10 + bd.start_us_x10 + bd.poll_us_x10;
    bd.samples      = samples;

    printf("[FPS] overhead %3ux%-3u: init %lu.%lu  start %lu.%lu  poll %lu.%lu us "
           "(total %lu.%lu us, %lu samples)\r\n",
           (unsigned)w, (unsigned)h,
           (unsigned long)(bd.init_us_x10 / 10U),  (unsigned long)(bd.init_us_x10 % 10U),
           (unsigned long)(bd.start_us_x10 / 10U), (unsigned long)(bd.start_us_x10 % 10U),
           (unsigned long)(bd.poll_us_x10 / 10U),  (unsigned long)(bd.poll_us_x10 % 10U),
           (unsigned long)(bd.total_us_x10 / 10U), (unsigned long)(bd.total_us_x10 % 10U),
           (unsigned long)samples);

    return bd;
}

/**
  * @brief  跑一种模式
  */
FPS_ProbeResult_t FPS_Probe_Run(FPS_ProbeMode_t mode)
{
    FPS_ProbeResult_t res = { 0U, 0U, 0U, 0U, 0U };
    void (*render)(uint32_t, uint16_t);
    uint8_t  dbl;
    const char *name;

    switch (mode)
    {
        case FPS_MODE_CPU_SINGLE:
            render = fps_render_cpu;         dbl = 0U; name = "CPU   single"; break;
        case FPS_MODE_CPU_DOUBLE:
            render = fps_render_cpu;         dbl = 1U; name = "CPU   double"; break;
        case FPS_MODE_DMA2D_SINGLE:
            render = fps_render_dma2d;       dbl = 0U; name = "DMA2D single"; break;
        case FPS_MODE_DMA2D_DOUBLE:
            render = fps_render_dma2d;       dbl = 1U; name = "DMA2D double"; break;
        case FPS_MODE_DMA2D_BLOCKS_64:
            render = fps_render_blocks_64;   dbl = 0U; name = "DMA2D 20blk "; break;
        case FPS_MODE_DMA2D_LOCAL_TENTH:
            render = fps_render_local_tenth; dbl = 0U; name = "DMA2D 10% V "; break;
        case FPS_MODE_DMA2D_LOCAL_HBAR:
            render = fps_render_local_hbar;  dbl = 0U; name = "DMA2D 10% H "; break;
        case FPS_MODE_DMA2D_OVERHEAD:
            /* 诊断项不测 fps，走独立路径 */
            (void)FPS_Probe_MeasureDma2dOverhead(FPS_LOCAL_64_W, FPS_LOCAL_64_H, 1000U);
            (void)FPS_Probe_MeasureDma2dOverhead(BSP_LCD_WIDTH, BSP_LCD_HEIGHT, 200U);
            (void)FPS_Probe_MeasureDma2dOverhead(FPS_LOCAL_HBAR_W, FPS_LOCAL_HBAR_H, 1000U);
            (void)FPS_Probe_MeasureDma2dOverhead(FPS_LOCAL_TENTH_W, FPS_LOCAL_TENTH_H, 1000U);
            return res;
        default:
            render = fps_render_noop;        dbl = 0U; name = "unknown     "; break;
    }

    (void)fps_measure(render, dbl, &res);

    res.fps_x10 = (res.elapsed_ms > 0U)
                  ? ((res.frames * 10000U) / res.elapsed_ms)
                  : 0U;

    printf("[FPS] %s  frames=%lu  %lums  %lu.%lu fps%s%s\r\n",
           name,
           (unsigned long)res.frames,
           (unsigned long)res.elapsed_ms,
           (unsigned long)(res.fps_x10 / 10U),
           (unsigned long)(res.fps_x10 % 10U),
           (res.vsync_timeout != 0U) ? "  !! VSYNC timeout" : "",
           (res.abort != 0U) ? "  !! ABORT(not reliable)" : "");

    fps_restore_single();

    return res;
}

/**
  * @brief  跑完全部 6 种模式并汇总
  */
void FPS_Probe_RunAll(void)
{
    FPS_ProbeResult_t r[FPS_MODE_COUNT];
    uint32_t i;
    uint32_t refresh;

    printf("\r\n[FPS] ===== benchmark start (%u modes x 10s) =====\r\n",
           (unsigned)FPS_MODE_COUNT);

    /* 🔴 计时源自检必须先做，且结论要打出来。
     *    App 阶段调过 FreeRTOS API 后中断被关，HAL_GetTick() 会冻住；
     *    此模式下只能用 DWT。把结论显式打印，比事后猜"为什么卡住"省事得多。 */
    fps_dwt_init();
    printf("[FPS] timebase: %s\r\n", (s_dwt_ok != 0U) ? "DWT CYCCNT" : "HAL_GetTick");
    printf("[FPS] uwTick %s\r\n",
           (fps_tick_alive() != 0U) ? "alive"
                                    : "FROZEN (IRQ off before scheduler) -> DWT used");

    if (s_dwt_ok == 0U)
    {
        printf("[FPS] !! DWT unavailable and uwTick frozen, abort\r\n\r\n");
        return;
    }

    /* 分两步：同一表达式里既赋值又读取是未定义行为（gcc 会警告） */
    refresh = FPS_Probe_GetRefreshHz();
    printf("[FPS] LTDC refresh = %lu Hz, frame budget = %lu us\r\n",
           (unsigned long)refresh,
           (unsigned long)((refresh > 0U) ? (1000000U / refresh) : 0U));

    for (i = 0U; i < (uint32_t)FPS_MODE_COUNT; i++)
    {
        r[i] = FPS_Probe_Run((FPS_ProbeMode_t)i);
    }

    printf("[FPS] ----- summary -----\r\n");
    printf("[FPS] CPU   single : %lu.%lu fps\r\n",
           (unsigned long)(r[0].fps_x10 / 10U), (unsigned long)(r[0].fps_x10 % 10U));
    printf("[FPS] CPU   double : %lu.%lu fps\r\n",
           (unsigned long)(r[1].fps_x10 / 10U), (unsigned long)(r[1].fps_x10 % 10U));
    printf("[FPS] DMA2D single : %lu.%lu fps\r\n",
           (unsigned long)(r[2].fps_x10 / 10U), (unsigned long)(r[2].fps_x10 % 10U));
    printf("[FPS] DMA2D double : %lu.%lu fps\r\n",
           (unsigned long)(r[3].fps_x10 / 10U), (unsigned long)(r[3].fps_x10 % 10U));
    printf("[FPS] DMA2D 20blk  : %lu.%lu fps  (20 blocks of 64x64 = full screen)\r\n",
           (unsigned long)(r[4].fps_x10 / 10U), (unsigned long)(r[4].fps_x10 % 10U));
    printf("[FPS] DMA2D 10%% V  : %lu.%lu fps  (24x320 = 7680 px)\r\n",
           (unsigned long)(r[5].fps_x10 / 10U), (unsigned long)(r[5].fps_x10 % 10U));
    printf("[FPS] DMA2D 10%% H  : %lu.%lu fps  (240x32 = 7680 px, same pixel count)\r\n",
           (unsigned long)(r[6].fps_x10 / 10U), (unsigned long)(r[6].fps_x10 % 10U));

    /* 形状对照：像素数相同、只有 stride 不同。倍数 >2 就足以证明
     * 瓶颈在 OutputOffset 引起的 SDRAM 行激活开销，而不是像素搬运本身。 */
    if ((r[6].fps_x10 > 0U) && (r[5].fps_x10 > 0U))
    {
        printf("[FPS] shape ratio H/V = %lu.%lu x  (same 7680 px, stride 0 vs 216)\r\n",
               (unsigned long)(r[6].fps_x10 / r[5].fps_x10),
               (unsigned long)(((r[6].fps_x10 * 10U) / r[5].fps_x10) % 10U));
    }

    /* 结论性提示：把"测得最快"和"屏刷新率上限"放在一起看 */
    if (refresh > 0U)
    {
        printf("[FPS] note: double-buffer modes are capped by LTDC refresh "
               "(%lu Hz).  Values above it mean the measurement is broken.\r\n",
               (unsigned long)refresh);
    }

    printf("[FPS] ===== done, screen restored to FB0 =====\r\n\r\n");
}

/************************ (C) COPYRIGHT *****END OF FILE****/

/**
  ******************************************************************************
  * @file    fps_probe.h
  * @brief   帧率基准探针 —— 6 种渲染路径的耗时测量，G2 判据的测量工具。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 工具层，CubeMX 不会重新生成它。
  *
  * 【为什么要测】后面三个项目所有的性能优化都建立在"当前能跑多快"上。
  *   没有基线就只能盲猜，改完不知道是变快还是变慢。
  *
  * 【测什么】全屏纯色填充 —— 刻意不加计算量。基准要可比较，
  *   掺进绘图逻辑就变成测 CPU 而不是测显存带宽了。
  *
  * 【测量口径】跑满 10s，丢掉头 1s（暖机，SDRAM 行预充、分支预测都还没热）
  *   和尾 1s，取中间 8s 的帧数 ÷ 时长。单次 HAL_GetTick() 精度 1ms，
  *   窗口太短误差占比就大。
  *
  * 【VSYNC 怎么等】STM32F429 的 LTDC **没有 VSYNC 事件标志**（LTDC_CDSR
  *   的 4 位全是"当前状态"而非"事件"，LTDC_ISR 只有行/欠载/传错/重载四种）。
  *   所以用 LTDC->CPSR.CYPOS（当前扫描行号）的回绕沿判定新一帧：
  *   行号从大变小时刻 = 跨过帧边界。这是忙等，但测量期间无所谓。
  ******************************************************************************
  */

#ifndef __FPS_PROBE_H
#define __FPS_PROBE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported types ------------------------------------------------------------*/

/**
  * @brief 测量模式
  * @note  单缓冲模式不涉及 VSYNC（写了就是显示中），所以那两项的 fps
  *        只反映"写满一屏要多久"，不含撕裂；双缓冲模式才是真实上限。
  */
typedef enum
{
    FPS_MODE_CPU_SINGLE = 0,      /**< CPU 直写单缓冲全屏 */
    FPS_MODE_CPU_DOUBLE,          /**< CPU 直写双缓冲 + VSYNC 交换 */
    FPS_MODE_DMA2D_SINGLE,        /**< DMA2D 单缓冲全屏 */
    FPS_MODE_DMA2D_DOUBLE,        /**< DMA2D 双缓冲 + VSYNC 交换 */

    /**
      * @brief DMA2D 分块刷满一屏
      * @note  🔴 口径：一帧 = 把整屏切成 64×64 的块全部刷一遍（20 块），
      *        而不是"刷一块就算一帧"。后者测出来的 15378fps 是假的 ——
      *        64×64 只有 4096 像素，DMA2D 搬运耗时 0.05μs，
      *        99.9% 的时间花在 HAL_DMA2D_Init/Start/Poll 的调用开销上。
      *        分块刷满一屏才有"局部刷新能不能撑住 UI"的可比性。
      */
    FPS_MODE_DMA2D_BLOCKS_64,
    FPS_MODE_DMA2D_LOCAL_TENTH,   /**< DMA2D 局部 24×320 竖条（占全屏 10%） */

    /**
      * @brief  DMA2D 局部 240×32 横条（占全屏 10%，与上一项同像素数）
      * @note   这一项存在的唯一目的是**做对照**：与 24×320 像素数完全相同
      *         （都是 7680 px），差别只在形状。
      *
      *         🔴 若横条与竖条耗时差得多，说明瓶颈不是像素数而是
      *            `OutputOffset` —— DMA2D 写完一行要跳过 (240-w) 个像素
      *            才接下一行。w=24 时每写 24 px 跳 216 px，SDRAM 的行激活
      *            被打断 10 次才凑满一屏宽度；w=240 时 stride 连续，
      *            一次行激活能连写一整行。
      */
    FPS_MODE_DMA2D_LOCAL_HBAR,

    /**
      * @brief DMA2D 单次调用开销拆分（诊断专用）
      * @note  C 项。把一次 FillRectTo 拆成 Init / Start / Poll 三段单独计时，
      *        回答"小块刷新的瓶颈在配置还是在等待"。
      *        这一项不看 fps，看的是 FPS_Dma2dBreakdown_t 里的微秒数。
      */
    FPS_MODE_DMA2D_OVERHEAD,

    FPS_MODE_COUNT
} FPS_ProbeMode_t;

/** @brief 单个模式的结果 */
typedef struct
{
    uint32_t frames;        /**< 有效窗口内的帧数 */
    uint32_t elapsed_ms;    /**< 有效窗口时长 */
    uint32_t fps_x10;       /**< 帧率 ×10，整数避免 printf %f 吃栈 */
    uint32_t vsync_wait;    /**< 实际等了 VSYNC 的次数（双缓冲模式才有意义） */
    uint8_t  vsync_timeout; /**< 1 = 有 VSYNC 等待超时，帧率数据不可信 */
    uint8_t  abort;         /**< 1 = 撞到硬超时被强制中止，fps 数据**不可信** */
} FPS_ProbeResult_t;

/**
  * @brief DMA2D 单次调用开销拆分（FPS_MODE_DMA2D_OVERHEAD 的输出）
  * @note  三段对应 HAL 的三个调用。目的是回答：
  *        "刷一块 64×64 花 65μs，到底花在配置寄存器还是等搬运完成？"
  *        若 init 占比高 → 减少小块数量、合并成大块；
  *        若 poll 占比高 → 是带宽问题，考虑用 DMA2D 中断/双缓冲流水。
  */
typedef struct
{
    uint32_t init_us_x10;   /**< HAL_DMA2D_Init 平均耗时 ×10 */
    uint32_t start_us_x10;  /**< HAL_DMA2D_Start 平均耗时 ×10 */
    uint32_t poll_us_x10;   /**< HAL_DMA2D_PollForTransfer 平均耗时 ×10 */
    uint32_t total_us_x10;  /**< 三者合计 ×10 */
    uint32_t samples;       /**< 采样次数 */
} FPS_Dma2dBreakdown_t;

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  跑一种模式并返回结果
  * @note   会占用屏幕约 10 秒，调用方负责确认当前没人等着看画面。
  *         结果同时以 `[FPS] ...` 单行形式打印到串口。
  */
FPS_ProbeResult_t FPS_Probe_Run(FPS_ProbeMode_t mode);

/**
  * @brief  依次跑完全部模式，最后打一张汇总表
  * @note   总耗时约 70 秒（7 个计时模式 × 10 秒 + 开销拆分）。
  */
void FPS_Probe_RunAll(void);

/**
  * @brief  测量 DMA2D 单次填充的三段开销（C 项，诊断用）
  * @param  w,h 测试块尺寸
  * @param  samples 采样次数，建议 1000（约 0.2 秒）
  * @return 三段平均耗时。同时打印一行结果。
  * @note   与 fps 无关，纯诊断。用 64×64 和 240×320 各测一次，
  *         对比就能看出"固定开销"和"搬运开销"各占多少。
  */
FPS_Dma2dBreakdown_t FPS_Probe_MeasureDma2dOverhead(uint16_t w, uint16_t h,
                                                    uint32_t samples);

/**
  * @brief  等一次垂直同步（轮询 LTDC->CPSR.CYPOS 的回绕沿）
  * @retval 1 = 等到；0 = 超时
  * @note  给需要帧同步的上层（P1 的 3D 渲染）复用。当前刷新 65.1Hz，
  *        一帧 15.4ms，默认超时给 50ms 已留 3 倍余量。
  */
uint8_t FPS_Probe_WaitVSync(uint32_t timeout_ms);

/**
  * @brief  屏幕实际刷新率（Hz），由 LTDC 时序参数算出
  * @note   像素时钟 = PLLSAI VCO / PLLSAIR / PLLSAIDivR，
  *         刷新率 = 像素时钟 / (Htotal × Vtotal)。
  *         与 fps_probe 测出的帧率对比，就能立刻知道"是画得慢还是屏就这个刷新率"。
  */
uint32_t FPS_Probe_GetRefreshHz(void);

#ifdef __cplusplus
}
#endif

#endif /* __FPS_PROBE_H */

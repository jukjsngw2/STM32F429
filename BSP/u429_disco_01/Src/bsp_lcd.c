/**
  ******************************************************************************
  * @file    bsp_lcd.c
  * @brief   ILI9341 LCD 板级驱动（B0.4）—— LTDC 直驱 + SPI5 传命令 + DMA2D 填充。
  ******************************************************************************
  *
  * 【先理解这块屏是怎么被驱动的 —— 两条完全不同的链路】
  *
  *   ┌──────────────────────── 像素数据（快）────────────────────────┐
  *   │  帧缓冲(SDRAM) ──DMA2D 填充/搬运──▶ LTDC 硬件 ──并口18bit──▶ 屏
  *   │  0xD0000000                        每帧自动扫描，CPU 不参与
  *   └──────────────────────────────────────────────────────────────┘
  *
  *   ┌──────────────────────── 控制命令（慢）────────────────────────┐
  *   │  CPU ──SPI5──▶ 屏的寄存器（上电序列、开显示、设 MAC 等）      │
  *   │  只在初始化时用几十条，之后基本不再碰
  *   └──────────────────────────────────────────────────────────────┘
  *
  *   关键认知：**LTDC 一使能，屏就会持续显示帧缓冲里的内容**，
  *   我们不需要"发送画面"。要改画面，只要改 SDRAM 里的像素，
  *   下一个扫描周期自然就显示出来了。这是 LTDC 相比 SPI 刷屏的根本优势。
  *
  * 【为什么初始化必须先跑 SPI 序列，再开 LTDC 图层】
  *   ILI9341 上电后处于"睡眠 + 显示关闭"状态，内部寄存器全是默认值：
  *     - 电源电路没配好 → 不显示
  *     - 像素格式默认可能是 18bit → 收 RGB565 会错位
  *     - MAC(0x36) 默认 0x00 → 显示方向可能不是我们要的
  *   必须先用 SPI 把这些配好、`SLEEP_OUT` 退出睡眠、`DISPLAY_ON` 打开显示，
  *   之后 LTDC 送来的像素才会被正确呈现。
  *   顺序反过来（先开 LTDC）不会崩，但会看到花屏或黑白噪点。
  *
  * 【为什么 DMA2D 填充比 CPU 循环快】
  *   CPU 循环：LD (读指令) + STRH (写半字) 交替，每次写之间还有总线仲裁，
  *             168MHz 下填 153KB 大约 20~30ms。
  *   DMA2D：   一条命令配置好，硬件以 SDRAM 满带宽连续搬运，
  *             理论上 153600 字节 ÷ (84MHz × 2 字节) ≈ 0.9ms。
  *   差 20~30 倍。清屏、刷背景这类操作必须走 DMA2D。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  *
  ******************************************************************************
  *
  * 【🔴 SPI5 是共享总线 —— LCD 与陀螺仪共用】
  *
  *   PF7 (SCK)  ──┬── LCD      CS = PC2
  *   PF8 (MISO) ─┤    L3GD20   CS = PC1
  *   PF9 (MOSI) ─┘
  *
  *   两块器件挂在同一组 SPI 线上，靠**各自的片选**区分。
  *   这意味着：
  *     ① 任何时刻只能有一个 CS 被拉低，否则两个器件会同时响应，数据全乱
  *     ② B0.6 写陀螺仪驱动时，必须保证 LCD 的 CS 是高的
  *     ③ 不需要为它们各配一个 SPI 外设 —— 引脚就这一组
  *
  *   ⚠️ 但要注意一个真实风险：本文件只控制 LCD 的 CS，
  *      **不负责陀螺仪的 CS**。如果将来 LCD 和陀螺仪在两个不同任务里
  *      同时访问 SPI5，需要一把互斥锁（FreeRTOS mutex）保护整条总线。
  *      B0 阶段两者都是单次、初始化期访问，暂不需要。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_lcd.h"
#include "bsp_sdram.h"
#include "ltdc.h"       /* hltdc 句柄（CubeMX 生成） */
#include "dma2d.h"      /* hdma2d 句柄（CubeMX 生成） */
#include "spi.h"        /* hspi5 句柄（CubeMX 生成） */

/* Private define ------------------------------------------------------------*/

/* -------- ILI9341 命令字（只列本文件用到的）------------------------------- */
#define ILI9341_SWRESET             0x01U   /* 软件复位 */
#define ILI9341_SLEEP_OUT           0x11U   /* 退出睡眠 */
#define ILI9341_DISPLAY_ON          0x29U   /* 打开显示 */
#define ILI9341_COLUMN_ADDR         0x2AU   /* 列地址范围 */
#define ILI9341_PAGE_ADDR           0x2BU   /* 页地址范围 */
#define ILI9341_GRAM                0x2CU   /* 写显存 */
#define ILI9341_MAC                 0x36U   /* 内存访问控制（扫描方向） */
#define ILI9341_PIXEL_FORMAT        0x3AU   /* 像素格式 */
#define ILI9341_INTERFACE           0xF6U   /* 接口控制 */
#define ILI9341_RGB_INTERFACE       0xB0U   /* RGB 接口信号控制 */
#define ILI9341_FRMCTR1             0xB1U   /* 帧率控制 */
#define ILI9341_DFC                 0xB6U   /* 显示功能控制 */
#define ILI9341_POWER1              0xC0U   /* 电源控制 1 */
#define ILI9341_POWER2              0xC1U   /* 电源控制 2 */
#define ILI9341_VCOM1               0xC5U   /* VCOM 控制 1 */
#define ILI9341_VCOM2               0xC7U   /* VCOM 控制 2 */
#define ILI9341_POWERA              0xCBU   /* 电源控制 A */
#define ILI9341_POWERB              0xCFU   /* 电源控制 B */
#define ILI9341_PGAMMA              0xE0U   /* 正极性 Gamma */
#define ILI9341_NGAMMA              0xE1U   /* 负极性 Gamma */
#define ILI9341_DTCA                0xE8U   /* 驱动时序控制 A */
#define ILI9341_DTCB                0xEAU   /* 驱动时序控制 B */
#define ILI9341_POWER_SEQ           0xEDU   /* 上电时序 */
#define ILI9341_3GAMMA_EN           0xF2U   /* 3 Gamma 使能 */
#define ILI9341_PRC                 0xF7U   /* 泵比率控制 */

/**
  * @brief MAC(0x36) 的值 0xC8
  * @note  二进制 1100 1000：
  *          bit7 MY=1  ─ 行地址方向反转
  *          bit6 MX=1  ─ 列地址方向反转
  *          bit5 MV=0  ─ 不交换行列
  *          bit3 BGR=1 ─ RGB 顺序为 BGR（这块屏的物理排线是 BGR）
  *        MX+MY 同时置 1 = 画面旋转 180°。
  *        如果哪天显示上下颠倒或左右镜像，先动这里的位，不要改 LTDC 时序。
  */
#define ILI9341_MAC_VALUE           0xC8U

/** @brief 上电序列里两处延时（ms），芯片手册要求 */
#define ILI9341_DELAY_AFTER_GRAM    200U
#define ILI9341_DELAY_AFTER_SLEEP   200U

/** @brief DMA2D 传输超时（ms）。清整屏理论 0.9ms，给 100ms 余量 */
#define LCD_DMA2D_TIMEOUT_MS        100U

/* Private variables ---------------------------------------------------------*/

/** @brief 记录初始化状态，防止未 Init 就调其他函数 */
static uint8_t             s_lcd_ready = 0U;

/** @brief 当前正在绘制的帧缓冲地址（CPU 视角的"后台缓冲"） */
static uint32_t            s_fb_addr   = 0U;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  毫秒级延时
  * @note   用 BSP_DelayMs 而不是 HAL_Delay：BSP_LCD_Init 在 App_Init 阶段
  *         被调用，那时 BSP_KEY_Init 已经调过 xQueueCreateStatic()，
  *         FreeRTOS 会故意关闭中断直到首个任务运行。窗口内 TIM6 被屏蔽，
  *         uwTick 冻住，HAL_Delay 会永久死等。
  */
static void lcd_delay_ms(uint32_t ms)
{
    BSP_DelayMs(ms);
}

/**
  * @brief  通过 SPI5 向屏发一个字节，同时控制 D/C 引脚
  * @param  data 要发的字节
  * @param  is_data 1 = 数据，0 = 命令
  * @note   为什么 D/C 要在 CS 拉低之后再切：
  *         ILI9341 在 CS 上升沿锁存 D/C 状态，决定这一帧是命令还是数据。
  *         提前切换也可以，但"CS 低 → 设 D/C → 发字节 → CS 高"是最稳的时序。
  */
static void lcd_spi_write(uint8_t data, uint8_t is_data)
{
    HAL_GPIO_WritePin(BSP_LCD_NCS_PORT, BSP_LCD_NCS_PIN, GPIO_PIN_RESET);

    HAL_GPIO_WritePin(BSP_LCD_DC_PORT, BSP_LCD_DC_PIN,
                      (is_data != 0U) ? GPIO_PIN_SET : GPIO_PIN_RESET);

    (void)HAL_SPI_Transmit(&hspi5, &data, 1U, BSP_LCD_SPI_TIMEOUT_MS);

    HAL_GPIO_WritePin(BSP_LCD_NCS_PORT, BSP_LCD_NCS_PIN, GPIO_PIN_SET);
}

/** @brief 发命令字（D/C = 0） */
static void lcd_write_cmd(uint8_t cmd)
{
    lcd_spi_write(cmd, 0U);
}

/** @brief 发数据字节（D/C = 1） */
static void lcd_write_data(uint8_t data)
{
    lcd_spi_write(data, 1U);
}

/**
  * @brief  ILI9341 上电初始化序列
  * @retval BSP_OK / BSP_ERR_HAL
  * @note   这一大串寄存器值来自 ST 官方 BSP（stm32f429i_discovery / ili9341.c），
  *         是屏厂提供的推荐值，**不要自己改着玩**。
  *
  *         每一组的含义（理解了就不用背）：
  *           0xCA/0xCF/0xED/0xE8/0xEA/0xF7  电源与泵电路时序，决定供电是否稳
  *           0xC0/0xC1/0xC5/0xC7           各路电压幅值
  *           0xB1/0xB6                     帧率与显示功能（扫描方向、门线数）
  *           0x36 (MAC)                    内存访问方向
  *           0xF6/0xB0                     并口模式（LTDC 用的是 RGB 并口）
  *           0xE0/0xE1                     正负 Gamma 校正，决定灰阶曲线
  *           0x11  SLEEP_OUT               退出睡眠，必须等 120ms 以上
  *           0x29  DISPLAY_ON              打开显示输出
  */
static BSP_Status_t lcd_panel_init_sequence(void)
{
    lcd_write_cmd(0xCAU); lcd_write_data(0xC3U); lcd_write_data(0x08U); lcd_write_data(0x50U);
    lcd_write_cmd(ILI9341_POWERB);   lcd_write_data(0x00U); lcd_write_data(0xC1U); lcd_write_data(0x30U);
    lcd_write_cmd(ILI9341_POWER_SEQ);lcd_write_data(0x64U); lcd_write_data(0x03U); lcd_write_data(0x12U); lcd_write_data(0x81U);
    lcd_write_cmd(ILI9341_DTCA);     lcd_write_data(0x85U); lcd_write_data(0x00U); lcd_write_data(0x78U);
    lcd_write_cmd(ILI9341_POWERA);   lcd_write_data(0x39U); lcd_write_data(0x2CU); lcd_write_data(0x00U);
                                     lcd_write_data(0x34U); lcd_write_data(0x02U);
    lcd_write_cmd(ILI9341_PRC);      lcd_write_data(0x20U);
    lcd_write_cmd(ILI9341_DTCB);     lcd_write_data(0x00U); lcd_write_data(0x00U);
    lcd_write_cmd(ILI9341_FRMCTR1);  lcd_write_data(0x00U); lcd_write_data(0x1BU);
    lcd_write_cmd(ILI9341_DFC);      lcd_write_data(0x0AU); lcd_write_data(0xA2U);
    lcd_write_cmd(ILI9341_POWER1);   lcd_write_data(0x10U);
    lcd_write_cmd(ILI9341_POWER2);   lcd_write_data(0x10U);
    lcd_write_cmd(ILI9341_VCOM1);    lcd_write_data(0x45U); lcd_write_data(0x15U);
    lcd_write_cmd(ILI9341_VCOM2);    lcd_write_data(0x90U);
    lcd_write_cmd(ILI9341_MAC);      lcd_write_data(ILI9341_MAC_VALUE);
    lcd_write_cmd(ILI9341_3GAMMA_EN);lcd_write_data(0x00U);
    lcd_write_cmd(ILI9341_RGB_INTERFACE); lcd_write_data(0xC2U);
    lcd_write_cmd(ILI9341_DFC);      lcd_write_data(0x0AU); lcd_write_data(0xA7U);
                                     lcd_write_data(0x27U); lcd_write_data(0x04U);

    /* 列地址 0x0000 ~ 0x00EF（239），页地址 0x0000 ~ 0x013F（319） */
    lcd_write_cmd(ILI9341_COLUMN_ADDR);
    lcd_write_data(0x00U); lcd_write_data(0x00U); lcd_write_data(0x00U); lcd_write_data(0xEFU);
    lcd_write_cmd(ILI9341_PAGE_ADDR);
    lcd_write_data(0x00U); lcd_write_data(0x00U); lcd_write_data(0x01U); lcd_write_data(0x3FU);

    /* 0xF6 参数第 3 字节 0x06 = 16bit 并口（RGB565） */
    lcd_write_cmd(ILI9341_INTERFACE);
    lcd_write_data(0x01U); lcd_write_data(0x00U); lcd_write_data(0x06U);

    lcd_write_cmd(ILI9341_GRAM);
    lcd_delay_ms(ILI9341_DELAY_AFTER_GRAM);

    /* 正极性 Gamma */
    lcd_write_cmd(ILI9341_PGAMMA);
    lcd_write_data(0x0FU); lcd_write_data(0x29U); lcd_write_data(0x24U); lcd_write_data(0x0CU);
    lcd_write_data(0x0EU); lcd_write_data(0x09U); lcd_write_data(0x4EU); lcd_write_data(0x78U);
    lcd_write_data(0x3CU); lcd_write_data(0x09U); lcd_write_data(0x13U); lcd_write_data(0x05U);
    lcd_write_data(0x17U); lcd_write_data(0x11U); lcd_write_data(0x00U);

    /* 负极性 Gamma */
    lcd_write_cmd(ILI9341_NGAMMA);
    lcd_write_data(0x00U); lcd_write_data(0x16U); lcd_write_data(0x1BU); lcd_write_data(0x04U);
    lcd_write_data(0x11U); lcd_write_data(0x07U); lcd_write_data(0x31U); lcd_write_data(0x33U);
    lcd_write_data(0x42U); lcd_write_data(0x05U); lcd_write_data(0x0CU); lcd_write_data(0x0AU);
    lcd_write_data(0x28U); lcd_write_data(0x2FU); lcd_write_data(0x0FU);

    /* 退出睡眠：手册要求等 120ms 以上，这里给 200ms 富余 */
    lcd_write_cmd(ILI9341_SLEEP_OUT);
    lcd_delay_ms(ILI9341_DELAY_AFTER_SLEEP);

    lcd_write_cmd(ILI9341_DISPLAY_ON);
    lcd_write_cmd(ILI9341_GRAM);

    return BSP_OK;
}

/**
  * @brief  用 DMA2D 填充一块矩形区域
  * @param  fb      目标帧缓冲地址
  * @param  color   RGB565 颜色
  * @param  x,y,w,h 区域（已保证在屏内）
  * @note   DMA2D 的"寄存器到存储器"(R2M) 模式：
  *          OOR  = 输出颜色（0x00RRGGBB 格式，RGB565 时高位补 0）
  *          OCOLR= OutputOffset，换行时跳过多少像素
  *
  *         为什么 OutputOffset 常常是 0：
  *           我们只填一块连续的区域，每行 w 个像素紧挨着画，
  *           填完 w 个后自动换到下一行起点 —— 但下一行在帧缓冲里
  *           距离上一行末尾有 (屏宽 - w) 个像素的空隙，
  *           所以要填这个空隙值。
  */
static BSP_Status_t lcd_dma2d_fill(uint32_t fb, uint16_t color,
                                   uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    uint32_t dst = fb + (((uint32_t)y * BSP_LCD_WIDTH) + x) * 2UL;

    hdma2d.Init.Mode         = DMA2D_R2M;              /* 寄存器 → 存储器 */
    hdma2d.Init.ColorMode    = DMA2D_OUTPUT_RGB565;
    hdma2d.Init.OutputOffset = (uint32_t)(BSP_LCD_WIDTH - w);

    if (HAL_DMA2D_Init(&hdma2d) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    /* RGB565 值要左移 16 位放进 OCOLR 的高半部分（ARGB888 布局中的 R 起点） */
    if (HAL_DMA2D_Start(&hdma2d, (uint32_t)color, dst, w, h) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    if (HAL_DMA2D_PollForTransfer(&hdma2d, LCD_DMA2D_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_TIMEOUT;
    }

    return BSP_OK;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化 LCD
  * @retval BSP_OK / BSP_ERR_HAL / BSP_ERR_PARAM
  */
BSP_Status_t BSP_LCD_Init(void)
{
    /* ---------- 步骤 0：前置检查 ---------- */
    /* 帧缓冲在 SDRAM 里，SDRAM 没起来就直接 BusFault，这里先拦一道 */
    if (BSP_SDRAM_IsReady() == 0U)
    {
        BSP_LOG("LCD init: SDRAM not ready");
        return BSP_ERR_NOT_INIT;
    }

    /* ---------- 步骤 1：硬件复位 ILI9341 ---------- */
    /* 复位脚低电平 ≥10μs 即可，这里给 20ms 富余。
     * 复位是必需的：CubeMX 生成的 GPIO 初始电平不确定，
     * 而且屏可能在上电瞬间残留了上一轮的状态。 */
    HAL_GPIO_WritePin(BSP_LCD_RST_PORT, BSP_LCD_RST_PIN, GPIO_PIN_RESET);
    lcd_delay_ms(20U);
    HAL_GPIO_WritePin(BSP_LCD_RST_PORT, BSP_LCD_RST_PIN, GPIO_PIN_SET);
    lcd_delay_ms(120U);     /* 手册：复位后等 120ms 才能发命令 */

    /* ---------- 步骤 2：SPI 上电序列（配电源/格式/Gamma/开显示）---------- */
    (void)lcd_panel_init_sequence();

    /* ---------- 步骤 3：清空帧缓冲 ---------- */
    /* 为什么必须先清：
     * SDRAM 上电后内容是随机的（电容漏电后状态未知）。
     * LTDC 一使能就会把这块垃圾数据显示出来 —— 不刷黑就会看到雪花屏。
     * 而且清屏同时验证了 DMA2D 通路是否正常。 */
    s_fb_addr = BSP_SDRAM_FB0_ADDR;

    if (BSP_LCD_Clear(BSP_COLOR_BLACK) != BSP_OK)
    {
        BSP_LOG("LCD init: clear failed");
        return BSP_ERR_HAL;
    }

    /* ---------- 步骤 4：打开 LTDC 图层 ---------- */
    /* MX_LTDC_Init() 已经配好时序和图层参数，但 CubeMX 生成代码里
     * 图层是使能状态还是需要手动打开，取决于 .ioc 里的设置。
     * 这里显式打开一次，保证确定的行为。 */
    __HAL_LTDC_LAYER_ENABLE(&hltdc, 0U);
    __HAL_LTDC_RELOAD_CONFIG(&hltdc);

    s_lcd_ready = 1U;

    BSP_LOG("LCD init ok: ILI9341 %ux%u RGB565, FB=0x%08lX, LTDC 6MHz",
            (unsigned)BSP_LCD_WIDTH, (unsigned)BSP_LCD_HEIGHT,
            (unsigned long)s_fb_addr);

    return BSP_OK;
}

/**
  * @brief  用单色填满整屏
  */
BSP_Status_t BSP_LCD_Clear(uint16_t color)
{
    if (s_lcd_ready == 0U)
    {
        /* 初始化流程内部会先清屏再置位 s_lcd_ready，
         * 所以这里不能直接判 not init，需要允许"初始化中"调用。
         * 用 s_fb_addr 是否已设置来区分。 */
        if (s_fb_addr == 0U)
        {
            return BSP_ERR_NOT_INIT;
        }
    }

    return lcd_dma2d_fill(s_fb_addr, color,
                          0U, 0U, BSP_LCD_WIDTH, BSP_LCD_HEIGHT);
}

/**
  * @brief  填充矩形区域（自动裁剪越界）
  */
BSP_Status_t BSP_LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                              uint16_t color)
{
    if (s_lcd_ready == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    if ((w == 0U) || (h == 0U))
    {
        return BSP_ERR_PARAM;
    }

    /* 越界裁剪：完全在屏外就直接返回，不报错 */
    if ((x >= BSP_LCD_WIDTH) || (y >= BSP_LCD_HEIGHT))
    {
        return BSP_OK;
    }

    if ((uint32_t)x + w > BSP_LCD_WIDTH)
    {
        w = (uint16_t)(BSP_LCD_WIDTH - x);
    }
    if ((uint32_t)y + h > BSP_LCD_HEIGHT)
    {
        h = (uint16_t)(BSP_LCD_HEIGHT - y);
    }

    return lcd_dma2d_fill(s_fb_addr, color, x, y, w, h);
}

/**
  * @brief  画单个像素
  * @note   不走 DMA2D：启动一次 DMA2D 要写十几个寄存器 + 轮询，
  *         比直接写一个 uint16_t 慢得多。单点绘制用 CPU 更划算。
  */
BSP_Status_t BSP_LCD_DrawPixel(uint16_t x, uint16_t y, uint16_t color)
{
    volatile uint16_t *fb;

    if (s_lcd_ready == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    if ((x >= BSP_LCD_WIDTH) || (y >= BSP_LCD_HEIGHT))
    {
        return BSP_ERR_PARAM;
    }

    fb = (volatile uint16_t *)s_fb_addr;

    /* volatile 必需：否则编译器可能把多次写合并或直接丢弃 */
    fb[(uint32_t)y * BSP_LCD_WIDTH + x] = color;

    return BSP_OK;
}

/**
  * @brief  切换帧缓冲（双缓冲）
  */
BSP_Status_t BSP_LCD_SetFrameBuffer(uint32_t fb_addr)
{
    if (s_lcd_ready == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    /* 只接受 SDRAM 范围内的地址，防止传错指针把 LTDC 指到野地 */
    if ((fb_addr < BSP_SDRAM_BASE_ADDR) ||
        (fb_addr >= (BSP_SDRAM_BASE_ADDR + BSP_SDRAM_SIZE_BYTES)))
    {
        return BSP_ERR_PARAM;
    }

    /* 32 字节对齐检查 */
    if ((fb_addr % BSP_LCD_FB_ALIGN) != 0U)
    {
        return BSP_ERR_PARAM;
    }

    /* HAL_LTDC_SetAddress 内部会做 shadow register + reload，
     * 新地址在下一次垂直消隐时才真正生效，不会撕裂当前帧。 */
    if (HAL_LTDC_SetAddress(&hltdc, fb_addr, 0U) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    s_fb_addr = fb_addr;

    return BSP_OK;
}

/**
  * @brief  取当前帧缓冲指针（给 LVGL 等上层模块用）
  */
uint16_t *BSP_LCD_GetFrameBuffer(void)
{
    if (s_lcd_ready == 0U)
    {
        return NULL;
    }

    return (uint16_t *)s_fb_addr;
}

/** @brief 屏幕宽度 */
uint16_t BSP_LCD_GetWidth(void)
{
    return (uint16_t)BSP_LCD_WIDTH;
}

/** @brief 屏幕高度 */
uint16_t BSP_LCD_GetHeight(void)
{
    return (uint16_t)BSP_LCD_HEIGHT;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

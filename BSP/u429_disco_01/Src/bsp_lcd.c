/**
  ******************************************************************************
  * @file    bsp_lcd.c
  * @brief   ILI9341 LCD 板级驱动（B0.4）—— LTDC 直驱 + SPI5 传命令 + DMA2D 填充。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  *
  * 【两条完全不同的链路】
  *   像素数据：帧缓冲(SDRAM 0xD0000000) ──DMA2D──▶ LTDC ──并口 18bit──▶ 屏
  *   控制命令：CPU ──SPI5──▶ 屏寄存器（只在初始化时用）
  *
  *   🔴 关键认知：LTDC 一使能就持续扫描帧缓冲，我们不需要"发送画面"。
  *      改画面 = 改 SDRAM 里的像素。
  *
  *   必须先跑 SPI 序列再开 LTDC 图层：ILI9341 上电是"睡眠 + 显示关闭"，
  *   电源/像素格式/MAC 全是默认值。顺序反过来不崩，但会花屏或黑白噪点。
  *
  *   清屏/刷背景必须走 DMA2D：CPU 循环填 153KB 约 20~30ms，
  *   DMA2D 约 0.9ms，差 20~30 倍。
  *
  * 🔴 SPI5 是共享总线：LCD(CS=PC2) 与 L3GD20(CS=PC1) 共用 PF7/PF8/PF9。
  *     任何时刻只能有一个 CS 拉低。B0.6 写陀螺仪驱动时必须保证 LCD CS 为高。
  *     若将来两者在不同任务里同时访问 SPI5，需要一把互斥锁保护整条总线。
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
  * @note  bit7 MY=1（行反转）| bit6 MX=1（列反转）| bit5 MV=0（不交换行列）
  *        | bit3 BGR=1（本屏物理排线是 BGR）
  *        MX+MY 同时置 1 = 画面旋转 180°。
  *        ⚠️ 显示上下颠倒或左右镜像时，先动这里的位，不要改 LTDC 时序。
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
  * @brief  RGB565 展开成 ARGB8888 位段布局，供 DMA2D 的 R2M 模式使用
  * @retval 0x00RRGGBB 布局的 32 位色值
  *
  * @note   🔴 HAL_DMA2D_Start() 的 pdata 在 R2M 模式下不会原样写 OCOLR，
  *         而是由 DMA2D_SetConfig() 按 A[31:24] R[23:16] G[15:8] B[7:0]
  *         分三段提取再压回 RGB565。所以必须传 RGB888 位宽的布局 ——
  *         裸 RGB565 或整体左移都是错的：
  *           0xFFE0 裸传      → HAL 算出 0x07FC（黄变绿）
  *           0xFFE0 << 16     → HAL 算出 0xE000（黄变红）
  *         写法与 ST 官方 stm32f429i_discovery_lcd.c 的 LL_FillBuffer() 一致。
  */
static uint32_t lcd_rgb565_to_argb8888(uint16_t color)
{
    return ((((uint32_t)color & 0xF800U) << 8) |
            (((uint32_t)color & 0x07E0U) << 5) |
            (((uint32_t)color & 0x001FU) << 3));
}

/**
  * @brief  毫秒级延时
  * @note   ⚠️ 用 BSP_DelayMs 而不是 HAL_Delay：BSP_LCD_Init 在 App_Init 阶段
  *         被调用，那时 BSP_KEY_Init 已调过 FreeRTOS API，中断被故意关闭
  *         直到首个任务运行，uwTick 冻住，HAL_Delay 会永久死等。
  */
static void lcd_delay_ms(uint32_t ms)
{
    BSP_DelayMs(ms);
}

/**
  * @brief  通过 SPI5 向屏发一个字节，同时控制 D/C 引脚
  * @param  is_data 1 = 数据，0 = 命令
  * @note   D/C 在 CS 拉低之后才切换：ILI9341 在 CS 上升沿锁存 D/C 状态。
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
  * @note   寄存器值来自 ST 官方 BSP（stm32f429i_discovery / ili9341.c），
  *         是屏厂推荐值，**不要自己改着玩**。
  *         分组含义：0xCA/0xCF/0xED/0xE8/0xEA/0xF7 电源与泵电路时序；
  *         0xC0/0xC1/0xC5/0xC7 各路电压；0xB1/0xB6 帧率与扫描；
  *         0x36 MAC 方向；0xF6/0xB0 并口模式；
  *         0xE0/0xE1 Gamma；0x11 退睡眠（必等 120ms+）；0x29 开显示。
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
  * @brief  用 DMA2D 填充一块矩形区域（区域已保证在屏内）
  * @note   R2M 模式：OCOLR = 输出颜色，OOR = 换行时跳过的像素数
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

    if (HAL_DMA2D_Start(&hdma2d, lcd_rgb565_to_argb8888(color), dst, w, h) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    if (HAL_DMA2D_PollForTransfer(&hdma2d, LCD_DMA2D_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_TIMEOUT;
    }

    return BSP_OK;
}

/**
  * @brief  DMA2D M2M 模式：把 src 的紧密 RGB565 像素块搬到 fb 的矩形区域
  * @note   与 lcd_dma2d_fill 的差别只有两点：模式从 R2M 换成 M2M
  *         （pdata 从"颜色值"变成"源地址指针"）；源行偏移 FGOR 必须显式清 0。
  */
static BSP_Status_t lcd_dma2d_copy(uint32_t fb, const void *src,
                                   uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    uint32_t dst = fb + (((uint32_t)y * BSP_LCD_WIDTH) + x) * 2UL;

    hdma2d.Init.Mode         = DMA2D_M2M;              /* 存储器 → 存储器 */
    hdma2d.Init.ColorMode    = DMA2D_OUTPUT_RGB565;
    hdma2d.Init.OutputOffset = (uint32_t)(BSP_LCD_WIDTH - w);

    if (HAL_DMA2D_Init(&hdma2d) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    /* 🔴 FGOR 必须显式清 0：
     *    HAL_DMA2D_Init() 不碰 FGOR，DMA2D_SetConfig() 的 M2M 分支也只写 FGMAR。
     *    如果上一次传输是 R2M（FillRect/Clear 之后），FGOR 残留旧值，
     *    每行源地址会多跳若干个像素 → 图像斜切。这个 bug 只在
     *    "先 FillRect 再 CopyTo" 的顺序下出现，单独测 CopyTo 永远正常。
     *    源数据要求紧密排列（无 padding），所以偏移就是 0。 */
    WRITE_REG(hdma2d.Instance->FGOR, 0U);

    /* FGPFCCR：源格式 RGB565。M2M（非 PFC）模式下该寄存器不参与运算，
     * 但显式设置可以在将来切换 M2M_PFC 时不遗漏。 */
    WRITE_REG(hdma2d.Instance->FGPFCCR, DMA2D_INPUT_RGB565);

    if (HAL_DMA2D_Start(&hdma2d, (uint32_t)src, dst, w, h) != HAL_OK)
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
  */
BSP_Status_t BSP_LCD_Init(void)
{
    /* 帧缓冲在 SDRAM 里，SDRAM 没起来就直接 BusFault，先拦一道 */
    if (BSP_SDRAM_IsReady() == 0U)
    {
        BSP_LOG("LCD init: SDRAM not ready");
        return BSP_ERR_NOT_INIT;
    }

    /* 硬件复位：复位脚低电平 ≥10μs 即可，这里给 20ms 富余。
     * 必需：CubeMX 生成的 GPIO 初始电平不确定，屏也可能残留上一轮状态。 */
    HAL_GPIO_WritePin(BSP_LCD_RST_PORT, BSP_LCD_RST_PIN, GPIO_PIN_RESET);
    lcd_delay_ms(20U);
    HAL_GPIO_WritePin(BSP_LCD_RST_PORT, BSP_LCD_RST_PIN, GPIO_PIN_SET);
    lcd_delay_ms(120U);     /* 手册：复位后等 120ms 才能发命令 */

    (void)lcd_panel_init_sequence();

    /* 必须先清帧缓冲：SDRAM 上电内容随机，LTDC 一使能就会显示出来（雪花屏）。
     * 清屏同时验证了 DMA2D 通路。 */
    s_fb_addr = BSP_SDRAM_FB0_ADDR;

    if (BSP_LCD_Clear(BSP_COLOR_BLACK) != BSP_OK)
    {
        BSP_LOG("LCD init: clear failed");
        return BSP_ERR_HAL;
    }

    /* MX_LTDC_Init() 已配好时序与图层参数，这里显式打开一次保证确定行为 */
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
        /* ⚠️ 初始化流程内部会先清屏再置位 s_lcd_ready，所以不能直接判
         * not init；用 s_fb_addr 是否已设置来区分。 */
        if (s_fb_addr == 0U)
        {
            return BSP_ERR_NOT_INIT;
        }
    }

    return lcd_dma2d_fill(s_fb_addr, color,
                          0U, 0U, BSP_LCD_WIDTH, BSP_LCD_HEIGHT);
}

/**
  * @brief  填充矩形区域（自动裁剪越界，完全在屏外时静默返回 OK）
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
  * @brief  在指定帧缓冲上填充矩形（不裁剪，供双缓冲/离屏渲染）
  */
BSP_Status_t BSP_LCD_FillRectTo(uint32_t fb_addr, uint16_t x, uint16_t y,
                                uint16_t w, uint16_t h, uint16_t color)
{
    if ((w == 0U) || (h == 0U))
    {
        return BSP_ERR_PARAM;
    }

    /* ⚠️ 不裁剪但要拦越界：DMA2D 会照着 w/h 一路写下去，
     *    超出本帧末尾就踩到下一块缓冲（双缓冲下就是踩到前台正在显示的帧）。 */
    if (((uint32_t)x + w > BSP_LCD_WIDTH) || ((uint32_t)y + h > BSP_LCD_HEIGHT))
    {
        return BSP_ERR_PARAM;
    }

    return lcd_dma2d_fill(fb_addr, color, x, y, w, h);
}

BSP_Status_t BSP_LCD_FillSquare(uint16_t cx, uint16_t cy, uint16_t size,
                                uint16_t color)
{
    uint16_t half;
    uint16_t x0;
    uint16_t y0;

    if (size == 0U)
    {
        return BSP_ERR_PARAM;
    }

    /* ⚠️ 两层夹紧，缺一不可：
     *   上溢 —— cx < size/2 时 cx - half 会回绕成 65532，必须先夹到 0；
     *   下溢 —— x0 顶到 239 时 FillRect 判"完全在屏外"而整个不画，
     *           所以这里要把 x0 压回屏内，尺寸交给 FillRect 裁。 */
    half = (uint16_t)(size / 2U);
    x0 = (cx > half) ? (uint16_t)(cx - half) : 0U;
    y0 = (cy > half) ? (uint16_t)(cy - half) : 0U;

    if (x0 >= BSP_LCD_WIDTH)
    {
        x0 = (uint16_t)(BSP_LCD_WIDTH - 1U);
    }
    if (y0 >= BSP_LCD_HEIGHT)
    {
        y0 = (uint16_t)(BSP_LCD_HEIGHT - 1U);
    }

    return BSP_LCD_FillRect(x0, y0, size, size, color);
}

/**
  * @brief  画单个像素
  * @note   不走 DMA2D：启动一次 DMA2D 要写十几个寄存器 + 轮询，
  *         比直接写一个 uint16_t 慢得多。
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

/**
  * @brief  把 RGB565 像素块搬到指定帧缓冲（DMA2D M2M）
  */
BSP_Status_t BSP_LCD_CopyTo(uint32_t fb_addr, const void *src,
                            uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    if ((src == NULL) || (w == 0U) || (h == 0U))
    {
        return BSP_ERR_PARAM;
    }

    /* ⚠️ 与 FillRectTo 同一套越界拦截理由：DMA2D 不检查边界，
     *    超出本帧末尾会直接踩到下一块缓冲（双缓冲时就是前台正在显示的帧）。 */
    if (((uint32_t)x + w > BSP_LCD_WIDTH) || ((uint32_t)y + h > BSP_LCD_HEIGHT))
    {
        return BSP_ERR_PARAM;
    }

    return lcd_dma2d_copy(fb_addr, src, x, y, w, h);
}

/**
  * @brief  取 LTDC 当前扫描的帧缓冲
  * @note   单缓冲实现：s_fb_addr 在 Init 里设为 FB0 后再没变过。
  *         将来加双缓冲时，这里返回"后台缓冲"，交换动作在 VSYNC 处做。
  */
uint32_t BSP_LCD_GetActiveFramebuffer(void)
{
    return s_fb_addr;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

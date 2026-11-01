/**
  ******************************************************************************
  * @file    bsp_lcd.h
  * @brief   板载 ILI9341 LCD（240×320）板级接口，基于 LTDC + DMA2D。
  ******************************************************************************
  *
  * 【本板 LCD 关键参数】（来自 MY_BOARD 的 ltdc.c / fmc.c，已核对）
  *   控制器     ILI9341
  *   分辨率     240 (W) × 320 (H)
  *   像素格式   RGB565（16bit），一帧 153,600 字节
  *   接法       LTDC 直驱（18 根 RGB 数据线 + HSYNC/VSYNC/CLK/DE）
  *              + SPI5 传命令（PF7/8/9，CS=PC2，D/C=PD13，RST=PD12）
  *   帧存位置   SDRAM @ 0xD0000000
  *   LTDC 时钟  6 MHz（PLLSAIN=96, /R=4, DivR=8）→ 65.3 Hz
  *
  * 【B0.4 实现范围 —— 只做"能看见东西"】
  *   ✓ 初始化（ILI9341 上电序列 + LTDC 图层开关）
  *   ✓ 单色填充（DMA2D 硬件搬运）
  *   ✓ 画矩形 / 画点
  *   ✓ 双缓冲切换
  *   ✗ 画线 / 画圆 / 多边形  → 用 DMA2D 一行行填更好，留给 P2
  *   ✗ 文字显示               → LVGL 负责，BSP 不管
  *   ✗ 图片 / 贴图            → P2 精灵区时再做
  *
  * 【分层职责 —— 为什么文字不在这里】
  *   BSP 只管"把内存里的像素送到屏上"这类**硬件搬运**动作。
  *   字形渲染、字体管理、抗锯齿属于**内容生成**，应由 LVGL 之类的图形库负责。
  *   如果 BSP 里塞一套点阵字库，等 LVGL 接进来就变成两套并存的烂摊子。
  *
  * 【为什么用 RGB565 而不是官方的 ARGB8888】
  *   官方 BSP 用 ARGB8888（4 字节/像素），一帧 300KB，双缓冲 600KB。
  *   本板内部 SRAM 只有 256KB，双缓冲必须全放 SDRAM（8MB 够用）。
  *   RGB565 省一半空间和一半带宽；ILI9341 本身只有 18bit 色深，
  *   ARGB8888 送过去还要硬件抖动，实际观感差异很小。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  *
  ******************************************************************************
  */

#ifndef __BSP_LCD_H
#define __BSP_LCD_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/** @brief 屏幕宽高（像素） */
#define BSP_LCD_WIDTH               240U
#define BSP_LCD_HEIGHT              320U

/** @brief 一帧字节数（RGB565 = 2 字节/像素）= 153600 = 0x25800 */
#define BSP_LCD_FRAME_BYTES         (BSP_LCD_WIDTH * BSP_LCD_HEIGHT * 2U)

/**
  * @brief 帧缓冲起始地址必须 32 字节对齐
  * @note  DMA2D 和 LTDC 内部都按 32 字节突发（burst）访问 SDRAM。
  *        起始地址不对齐会让每次突发跨越两个行边界，带宽直接掉一半。
  *        BSP_LCD_FRAME_BYTES = 0x25800 是 32 的整数倍，所以连续排布天然对齐。
  */
#define BSP_LCD_FB_ALIGN            32U

/* -------- ILI9341 控制引脚（与 STM32F429.ioc 一致，勿手改）---------------- */
#define BSP_LCD_NCS_PORT            GPIOC   /**< 片选，低有效 */
#define BSP_LCD_NCS_PIN             GPIO_PIN_2

#define BSP_LCD_DC_PORT             GPIOD   /**< 数据/命令选择：0=命令 1=数据 */
#define BSP_LCD_DC_PIN              GPIO_PIN_13

#define BSP_LCD_RST_PORT            GPIOD   /**< 硬件复位，低有效 */
#define BSP_LCD_RST_PIN             GPIO_PIN_12

/** @brief SPI 传输超时（ms）。一条命令最多 2 字节，1ms 已经非常宽松 */
#define BSP_LCD_SPI_TIMEOUT_MS      10U

/* Exported types ------------------------------------------------------------*/

/**
  * @brief 常用颜色（RGB565）
  * @note  用宏而非枚举：方便直接参与位运算和 DMA2D 的填充参数。
  *        RGB565 位布局：RRRRR GGGGGG BBBBB（5-6-5）
  */
#define BSP_COLOR_BLACK             0x0000U
#define BSP_COLOR_WHITE             0xFFFFU
#define BSP_COLOR_RED               0xF800U
#define BSP_COLOR_GREEN             0x07E0U
#define BSP_COLOR_BLUE              0x001FU
#define BSP_COLOR_YELLOW            0xFFE0U
#define BSP_COLOR_CYAN              0x07FFU
#define BSP_COLOR_MAGENTA           0xF81FU
#define BSP_COLOR_GRAY              0x8410U
#define BSP_COLOR_ORANGE            0xFD20U

/** @brief RGB888 → RGB565 打包。放宏里方便编译期算常量 */
#define BSP_RGB565(r, g, b)         ((uint16_t)((((r) & 0xF8U) << 8) | \
                                                (((g) & 0xFCU) << 3) | \
                                                (((b) & 0xF8U) >> 3)))

/**
  * @brief 帧缓冲描述
  * @note  为双缓冲和将来的三缓冲预留。当前用 FB0/FB1 两个，
  *        增加缓冲只需在 SDRAM 分区里多划一块，不动任何函数签名。
  */
typedef struct
{
    uint32_t addr;      /**< 帧存起始地址（必须 32 字节对齐） */
    uint32_t size;      /**< 字节数 */
} BSP_LCD_FrameBuf_t;

/**
  * @brief 绘制上下文（将来多图层 / 局部刷新用）
  * @note  B0.4 只用 layer 0 全屏。预留字段是为了避免将来
  *        加"局部刷新"时改动所有绘制函数的签名。
  */
typedef struct
{
    uint16_t x0;        /**< 左上角 X */
    uint16_t y0;        /**< 左上角 Y */
    uint16_t x1;        /**< 右下角 X（不含） */
    uint16_t y1;        /**< 右下角 Y（不含） */
} BSP_LCD_Area_t;

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化 LCD：SPI5 上电序列 + 打开 LTDC 图层
  * @retval BSP_OK / BSP_ERR_HAL / BSP_ERR_PARAM
  * @note   前提：SDRAM 必须已初始化。
  *         MX_LTDC_Init() 里已经把 FBStartAdress 配成 0xD0000000，
  *         LTDC 一使能就会从那里取数，SDRAM 没好会直接 BusFault。
  */
BSP_Status_t BSP_LCD_Init(void);

/**
  * @brief  用单色填满整屏（DMA2D 硬件搬运，CPU 零参与）
  * @param  color RGB565 颜色值
  * @retval BSP_OK / BSP_ERR_NOT_INIT / BSP_ERR_HAL
  */
BSP_Status_t BSP_LCD_Clear(uint16_t color);

/**
  * @brief  填充矩形区域
  * @param  x,y      左上角坐标
  * @param  w,h      宽高（像素）
  * @param  color    RGB565 颜色
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_NOT_INIT / BSP_ERR_HAL
  * @note   越界会自动裁剪到屏内，不报错。这样上层调用不用自己算边界。
  */
BSP_Status_t BSP_LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                              uint16_t color);

/**
  * @brief  画单个像素（CPU 直接写，DMA2D 启动开销比写一个点还大）
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_NOT_INIT
  */
BSP_Status_t BSP_LCD_DrawPixel(uint16_t x, uint16_t y, uint16_t color);

/**
  * @brief  设置当前绘制使用的帧缓冲（双缓冲切换）
  * @param  fb_addr 帧存地址，通常是 BSP_SDRAM_FB0_ADDR 或 FB1_ADDR
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_NOT_INIT
  * @note   ⚠️ 只是切换 LTDC 的读取源，不会等垂直同步。
  *         正确的双缓冲用法（P2 游戏循环）：
  *           ① 往"后台缓冲"画完
  *           ② 调本函数切过去
  *           ③ 等一帧（16.7ms @60Hz）再画旧缓冲，否则会撕裂
  *         将来如果开了 LTDC 的垂直消隐中断，可以在 ISR 里切，无需等待。
  */
BSP_Status_t BSP_LCD_SetFrameBuffer(uint32_t fb_addr);

/**
  * @brief  直接拿到帧缓冲指针，供 LVGL / 图片解码等需要自己写像素的模块用
  * @retval 当前帧缓冲首地址；未初始化时返回 NULL
  * @note   给上层留的后门。LVGL 的 flush_cb 就是拿到这块内存直接画，
  *         不必经过本模块的绘图 API。
  */
uint16_t *BSP_LCD_GetFrameBuffer(void);

/**
  * @brief  返回屏幕宽度（像素）
  * @note   写成函数而非直接用宏：将来接不同尺寸的屏，
  *         上层代码不用改（宏是编译期常量，函数是运行时值）。
  */
uint16_t BSP_LCD_GetWidth(void);

/**
  * @brief  返回屏幕高度（像素）
  */
uint16_t BSP_LCD_GetHeight(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_LCD_H */

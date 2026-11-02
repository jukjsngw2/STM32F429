/**
  ******************************************************************************
  * @file    bsp_lcd.h
  * @brief   板载 ILI9341 LCD（240×320）板级接口，基于 LTDC + DMA2D。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  *
  * 【关键参数】240×320 RGB565（一帧 153,600 B），LTDC 直驱 + SPI5 传命令
  *             （PF7/8/9，CS=PC2，D/C=PD13，RST=PD12），帧存在 SDRAM 0xD0000000。
  *
  * 【分层职责】BSP 只做"把内存里的像素送到屏上"这类硬件搬运。
  *            字形渲染/字体/抗锯齿属内容生成，归 LVGL。BSP 里塞点阵字库，
  *            等 LVGL 接进来就变成两套并存的烂摊子。
  *
  * 【为什么用 RGB565 而非官方 ARGB8888】官方一帧 300KB、双缓冲 600KB，
  *            本板 SRAM 只有 256KB 必须全放 SDRAM。RGB565 省一半空间和带宽，
  *            而 ILI9341 本身只有 18bit 色深，观感差异很小。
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
  * @note  DMA2D 和 LTDC 内部都按 32 字节突发访问 SDRAM，不对齐会让每次突发
  *        跨越两个行边界，带宽直接掉一半。
  *        BSP_LCD_FRAME_BYTES = 0x25800 是 32 的整数倍，连续排布天然对齐。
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

/** @brief 常用颜色（RGB565，位布局 RRRRR GGGGGG BBBBB） */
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

/** @brief 帧缓冲描述（为双缓冲/三缓冲预留，加缓冲只需多划一块） */
typedef struct
{
    uint32_t addr;      /**< 帧存起始地址（必须 32 字节对齐） */
    uint32_t size;      /**< 字节数 */
} BSP_LCD_FrameBuf_t;

/** @brief 绘制上下文（预留：避免将来加局部刷新时改动所有绘制函数签名） */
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
  * @note   ⚠️ 前提：SDRAM 必须已初始化。LTDC 一使能就从 0xD0000000 取数，
  *         SDRAM 没好会直接 BusFault。
  */
BSP_Status_t BSP_LCD_Init(void);

/** @brief  用单色填满整屏（DMA2D 硬件搬运，CPU 零参与） */
BSP_Status_t BSP_LCD_Clear(uint16_t color);

/**
  * @brief  填充矩形区域（越界自动裁剪到屏内，不报错，上层不用自己算边界）
  */
BSP_Status_t BSP_LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                              uint16_t color);

/**
  * @brief  在**指定**帧缓冲上填充矩形（双缓冲的后台缓冲、离屏缓冲用）
  * @param  fb_addr 目标帧存起始地址，必须在 SDRAM 内且 32 字节对齐
  * @note   ⚠️ 与 BSP_LCD_FillRect() 的两点差别，都是故意的：
  *           ① 不检查 s_lcd_ready —— 离屏缓冲与屏幕是否初始化无关；
  *           ② 不裁剪 —— 调用者要自己保证区域在屏内。
  *         给 fps_probe 测双缓冲用；P1 的离屏渲染也会需要它。
  */
BSP_Status_t BSP_LCD_FillRectTo(uint32_t fb_addr, uint16_t x, uint16_t y,
                                uint16_t w, uint16_t h, uint16_t color);

/** @brief  以 (cx,cy) 为中心画实心方块（触点标记、校准角标用） */
BSP_Status_t BSP_LCD_FillSquare(uint16_t cx, uint16_t cy, uint16_t size,
                                uint16_t color);

/** @brief  画单个像素（CPU 直写，DMA2D 启动开销比写一个点还大） */
BSP_Status_t BSP_LCD_DrawPixel(uint16_t x, uint16_t y, uint16_t color);

/** @brief  取帧缓冲指针，供 LVGL 等需要自己写像素的模块用；未初始化返回 NULL */
uint16_t *BSP_LCD_GetFrameBuffer(void);

/** @brief  返回屏幕宽度（像素）。写成函数而非宏，将来换屏上层代码不用改 */
uint16_t BSP_LCD_GetWidth(void);

/** @brief  返回屏幕高度（像素） */
uint16_t BSP_LCD_GetHeight(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_LCD_H */

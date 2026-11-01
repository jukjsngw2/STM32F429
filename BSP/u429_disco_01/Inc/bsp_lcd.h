/**
  ******************************************************************************
  * @file    bsp_lcd.h
  * @brief   板载 ILI9341 LCD（240×320）板级接口，基于 LTDC。
  ******************************************************************************
  *
  * 【本板 LCD 关键参数】（来自 MY_BOARD 的 ltdc.c，已核对）
  *   控制器     ILI9341
  *   分辨率     240 (W) × 320 (H)
  *   像素格式   RGB565（16bit），一帧 153,600 字节
  *   接法       LTDC 直驱（18 根 RGB 数据线 + HSYNC/VSYNC/CLK/DE）
  *   帧存位置   SDRAM @ 0xD0000000
  *
  * ⚠️ 已知问题（docs/01-myboard.md 第 2 节详述）
  *   当前 LTDC 像素时钟 = 25 MHz，算出刷新率约 271 Hz，
  *   远超 ILI9341 的规格上限。用户已决定**先不处理**，等屏真出问题再改。
  *   若将来要改：PLLSAIN=28, PLLSAIR=5, PLLSAIDivR=2 → 5.60MHz → 60.6Hz。
  *
  * 【为什么用 LTDC 而不是 SPI 刷屏】
  *   LTDC 是硬件图层合成，MCU 只管往帧存写数据，不占用 CPU 带宽做搬运。
  *   配合 DMA2D 可以做到"填充/拷贝/颜色转换"全硬件完成。
  *   代价是帧存必须放在 SDRAM（153KB > 内部 SRAM 的一半），
  *   所以要严格按顺序：SDRAM 起来 → LTDC 才能正常显示。
  *
  * @attention B0.3/B0.5 实现。当前为空接口。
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

/** @brief 一帧字节数（RGB565 = 2 字节/像素） */
#define BSP_LCD_FRAME_BYTES         (BSP_LCD_WIDTH * BSP_LCD_HEIGHT * 2U)

/* Exported types ------------------------------------------------------------*/

/**
  * @brief 常用颜色（RGB565）
  * @note  用宏而非枚举：方便直接参与位运算和 DMA2D 的填充参数。
  */
#define BSP_COLOR_BLACK             0x0000U
#define BSP_COLOR_WHITE             0xFFFFU
#define BSP_COLOR_RED               0xF800U
#define BSP_COLOR_GREEN             0x07E0U
#define BSP_COLOR_BLUE              0x001FU
#define BSP_COLOR_YELLOW            0xFFE0U
#define BSP_COLOR_CYAN              0x07FFU
#define BSP_COLOR_MAGENTA           0xF81FU

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化 LCD：打开 LTDC 图层、清屏
  * @retval BSP_OK / BSP_ERR_HAL
  * @note   前提：SDRAM 必须已初始化，否则写帧存会触发 HardFault
  *         （写一块没配好的 FMC 区域，总线错误）。
  */
BSP_Status_t BSP_LCD_Init(void);

/**
  * @brief  用单色填满整屏
  * @param  color RGB565 颜色值
  * @retval BSP_OK / BSP_ERR_PARAM
  * @note   B0.5 之后改为用 DMA2D 填充（CPU 零参与），
  *         目前留接口，实现时先可以用 CPU 循环。
  */
BSP_Status_t BSP_LCD_Clear(uint16_t color);

/**
  * @brief  设置当前绘制层使用的帧缓冲地址（双缓冲切换用）
  * @param  fb_addr 帧存地址，通常是 BSP_SDRAM_FB0_ADDR 或 FB1_ADDR
  * @retval BSP_OK / BSP_ERR_PARAM
  * @note   切换后要等一帧再往旧缓冲写，否则会撕裂。详见 P2 的 game loop。
  */
BSP_Status_t BSP_LCD_SetFrameBuffer(uint32_t fb_addr);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_LCD_H */

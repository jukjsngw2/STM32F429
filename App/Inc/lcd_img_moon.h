/**
  ******************************************************************************
  * @file    lcd_img_moon.h
  * @brief   中秋 · 玉兔望月（240x320 RGB565）— 由 tools/img2rgb565.py 自动生成，勿手改
  ******************************************************************************
  * 源图      : assets/images/moon_768x1152.png
  * 生成参数  : size=240x320 fit=cover dither=on
  * 数据大小  : 150.0 KiB（153,600 字节）
  ******************************************************************************
  */

#ifndef __LCD_IMG_MOON_H
#define __LCD_IMG_MOON_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define LCD_IMG_MOON_W    240U
#define LCD_IMG_MOON_H    320U

/**
  * @brief  色键（代表"透明"的 RGB565 值）
  * @note   交给 BSP_LCD_BlitColorKey() 使用。取模时该颜色的像素会被
  *         DMA2D 跳过，露出屏幕原有内容。若本图不做抠图，此值为 0xFFFF
  *         且 keyed=0，此时应该用 BSP_LCD_CopyTo()。
  */
#define LCD_IMG_MOON_KEY      0xF81FU
#define LCD_IMG_MOON_KEYED    1U

/**
  * @brief  像素数据，行优先紧密排列，无 padding
  * @note   __attribute__((aligned(32))) 是给 DMA2D 用的：BSP_LCD_CopyTo
  *         内部走 DMA2D M2M，源地址不 32 字节对齐会让每次突发跨行，
  *         带宽掉一半（见 BSP/u429_disco_01/Inc/bsp_lcd.h 注释 ④）。
  */
extern const uint16_t g_lcd_img_moon[LCD_IMG_MOON_W * LCD_IMG_MOON_H];

#ifdef __cplusplus
}
#endif

#endif /* __LCD_IMG_MOON_H */

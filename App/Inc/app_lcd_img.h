/**
  ******************************************************************************
  * @file    app_lcd_img.h
  * @brief   比赛任务① 图片显示：把取模得到的 RGB565 数组刷到 LCD
  ******************************************************************************
  */

#ifndef __APP_LCD_IMG_H
#define __APP_LCD_IMG_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "bsp_common.h"

/**
  * @brief  播放一轮图片（每张停留 dwell_ms），返回时屏幕停在最后一张
  * @param  dwell_ms 每张停留毫秒数，传 0 表示只显示不延时（单张场景用）
  * @note   ⚠️ 阻塞函数。内部用 HAL_Delay，不要在 LVGL 任务上下文调用，
  *         也不要放在 task 里循环跑（会饿死其它任务）。
  *         本任务是"演示一次就走"，在 App_StartTasks() 之前调最安全。
  */
void App_LCDImg_PlayAll(uint32_t dwell_ms);

/**
  * @brief  显示指定索引的一张图（用于单张调试）
  * @param  idx 图片序号，越界返回 BSP_ERR_PARAM
  */
BSP_Status_t App_LCDImg_Show(uint32_t idx);

/** @brief 已注册的图片数量 */
uint32_t App_LCDImg_Count(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_LCD_IMG_H */

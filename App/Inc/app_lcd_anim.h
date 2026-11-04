/**
  ******************************************************************************
  * @file    app_lcd_anim.h
  * @brief   中秋字符动画（绕开 LVGL，直接画帧缓冲）
  ******************************************************************************
  */

#ifndef __APP_LCD_ANIM_H
#define __APP_LCD_ANIM_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/**
  * @brief  播放字符动画，**永不返回**（直到 App_LCDAnim_Stop()）
  * @note   🔴 这是主循环级的阻塞函数，调用后调度器永远起不来。
  *         用于"整机只做这一件事"的演示模式。
  *
  *         ⚠️ 必须在 App_LVGL_Init() **之前**调用：
  *           ① 本函数内部用 HAL_Delay，需要 SysTick；
  *           ② 一旦进入就不会返回，后面建 LVGL 界面的代码不会执行，
  *              建了也是白耗 RAM 和 FLASH。
  *         ⚠️ 只能在调度器启动前调用 —— 那时没有别的任务抢 CPU，
  *            HAL_Delay 能正常工作。
  */
void App_LCDAnim_RunForever(void);

/** @brief 请求退出动画循环。可从定时器中断里调（只清一个标志） */
void App_LCDAnim_Stop(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_LCD_ANIM_H */

/**
  ******************************************************************************
  * @file    lv_freertos_tick.h
  * @brief   LVGL 时基桥接头：给 lv_conf.h 的 LV_TICK_CUSTOM_INCLUDE 用。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP Framework 工具层，CubeMX 不会重新生成它。
  *
  * 【这个文件为什么必须存在】
  *   lv_conf.h 里想写：
  *       #define LV_TICK_CUSTOM_INCLUDE "FreeRTOS.h"
  *       #define LV_TICK_CUSTOM_SYS_TIME_EXPR (xTaskGetTickCount() * portTICK_PERIOD_MS)
  *   看起来对，但**编译不过**，原因是两个头文件的包含顺序有硬约束：
  *
  *     ① xTaskGetTickCount() 声明在 task.h，FreeRTOS.h **不包含** task.h
  *        → 只 include FreeRTOS.h 会得到 implicit declaration
  *
  *     ② task.h 开头有：
  *          #ifndef INC_FREERTOS_H
  *              #error "include FreeRTOS.h must appear in source files before include task.h"
  *        → 想 include task.h 就必须先 include FreeRTOS.h
  *
  *     ③ 但 lv_conf.h 会被 LVGL 的 192 个 .c 里的任何一个包含，
  *        那些文件里 FreeRTOS.h 的包含状态不确定 —— 有的先包含了，
  *        有的完全没有（比如 lv_obj.c 根本不需要 RTOS）。
  *
  *   结论：不能直接在 lv_conf.h 写两行 include，必须包一层。
  *   本文件保证「FreeRTOS.h → task.h」的顺序，且**有幂等保护**，
  *   被包含多少次都安全。
  *
  * 【为什么放 BSP/Framework/Inc 而不是 App/Inc】
  *   这是"把 LVGL 接到某个 RTOS"的胶水代码，属于工具层职责。
  *   将来若换 RTOS 或不带 RTOS，只改这一个文件，lv_conf.h 不动。
  *
  * @note  ⚠️ 不要图省事改成 #include "FreeRTOS.h" 然后自己写
  *        xTaskGetTickCount() 的 extern 声明 —— 声明签名一旦和
  *        FreeRTOS 版本不匹配（TickType_t 的位宽），返回值是垃圾，
  *        LVGL 的时间轴会静默跑飞（动画卡住或不刷新），极难查。
  ******************************************************************************
  */

#ifndef __LV_FREERTOS_TICK_H
#define __LV_FREERTOS_TICK_H

#ifdef __cplusplus
extern "C" {
#endif

/* 🔴 顺序不可调换：FreeRTOS.h 必须先于 task.h（见文件头第 ② 条） */
#include "FreeRTOS.h"
#include "task.h"

/**
  * @brief LVGL 时基表达式
  * @note  portTICK_PERIOD_MS 恒为 1（configTICK_RATE_HZ = 1000），
  *        保留乘法是为了将来改 tick 频率时不用动这里。
  */
#define LV_TICK_FREERTOS_MS()   ((uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS))

#ifdef __cplusplus
}
#endif

#endif /* __LV_FREERTOS_TICK_H */

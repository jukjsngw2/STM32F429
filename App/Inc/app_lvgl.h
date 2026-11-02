/**
  ******************************************************************************
  * @file    app_lvgl.h
  * @brief   LVGL 应用层入口：初始化、UI 任务节拍、显示/输入对接。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会碰它。
  *
  * 【分层位置】
  *   Middlewares/Third_Party/LVGL/  ← 第三方源码，只读，不改
  *   App/Inc/lv_conf.h              ← 配置（必须在这，不会随库升级丢失）
  *   App/Src/app_lvgl.c             ← 本文件：lv_init + 显示/输入驱动注册
  *   App/Src/app_lvgl_port.c        ← 板级对接（flush_cb / read_cb）
  *   BSP/Framework/Inc/lv_freertos_tick.h ← 时基桥接
  *
  * 【为什么单独一个 app_lvgl.c 而不是塞进 app_main.c】
  *   lv_init() 有明确的时序要求（必须在调度器启动前、SDRAM 就绪后），
  *   和 BSP 初始化表混在一起会让"谁依赖谁"变得看不清。
  *   独立文件后，app_main.c 只需在表里加一行 { "LVGL ", App_LVGL_Init, 1U }。
  ******************************************************************************
  */

#ifndef __APP_LVGL_H
#define __APP_LVGL_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include "app_main.h"       /* App_Status_t */

/* Exported constants --------------------------------------------------------*/

/**
  * @brief UI 任务节拍（ms）
  * @note  LVGL 的刷新周期 LV_DISP_DEF_REFR_PERIOD = 16ms，
  *        这里取 10ms 是因为 lv_timer_handler() 内部自己判断"该不该刷"，
  *        调用频率略高于刷新周期能保证刷新时刻不被推迟超过一个节拍。
  *        ⚠️ 不要设成 1 —— 每秒 1000 次空转轮询纯属浪费，且会压制低优先级任务。
  */
#define APP_UI_TICK_MS          10U

/**
  * @brief 显示缓冲高度（行数）
  * @note  一个缓冲 = 240 × 40 × 2 B = 19,200 B，两个共 38,400 B。
  *        实测依据（docs/projects/B0-bsp.md §6）：240×32 横条走 DMA2D
  *        约 105µs，40 行略高但仍 <150µs，16ms 周期下余量充足。
  *        ⚠️ 改成 320（整屏）会让缓冲涨到 307KB，且失去局部刷新优势。
  */
#define APP_LVGL_BUF_LINES      40U

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化 LVGL 并注册显示驱动
  * @retval APP_OK 成功；APP_ERR_* 失败
  * @note   ⚠️ 前提：SDRAM 与 LCD 都已初始化（显示缓冲与 LVGL 堆都在 SDRAM）。
  *         调用点：app_main.c 的 BSP 初始化表末尾，调度器启动之前。
  *         lv_init() 本身不依赖 tick，所以此时 LV_TICK_CUSTOM 还不会被读取。
  */
App_Status_t App_LVGL_Init(void);

/**
  * @brief  LVGL 节拍处理，由 UI 任务每 APP_UI_TICK_MS 调用一次
  * @note   内部就是 lv_timer_handler()，包一层是为了将来加耗时统计/看门狗。
  *         返回值为下次建议的等待毫秒数（LVGL 的约定），目前调用方忽略。
  */
uint32_t App_LVGL_Process(void);

/**
  * @brief  界面冒烟测试：画三个色块 + 一行版本号
  * @note   B0.7b 的验收手段。确认 flush 通路通、颜色通道对、坐标不偏。
  *         验完删掉或改成正式界面。
  */
void App_LVGL_SmokeTest(void);

/**
  * @brief  刷新一帧统计行（冒烟测试用）
  * @param  ms  当前系统毫秒（由 UI 任务传 BSP_GetTick()）
  * @note   内部按 1000ms 节流，无需调用方控制频率。
  *         显示 "flush: 次数/平均µs"，用于确认 lv_timer_handler 持续在跑。
  */
void App_LVGL_UpdateStat(uint32_t now_ms);

/**
  * @brief  取累计 flush 次数与总耗时（µs），给 G2 的 D 项做量化
  * @param  cnt  输出：flush 次数（可为 NULL）
  * @param  us   输出：累计耗时 µs（可为 NULL）
  */
void App_LVGL_GetFlushStat(uint32_t *cnt, uint32_t *us);

#ifdef __cplusplus
}
#endif

#endif /* __APP_LVGL_H */

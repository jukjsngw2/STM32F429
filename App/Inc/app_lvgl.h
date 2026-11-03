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
  * @brief  初始化 LVGL 并注册显示驱动 + 触摸输入设备
  * @retval APP_OK 成功；APP_ERR_BSP（LCD 未就绪）/ APP_ERR_INIT（注册失败）
  *
  * @note   【作用】LVGL 的运行时入口：lv_init() + 注册显示驱动 + 注册输入设备。
  * @note   【调用场景】app_main.c 的初始化表末尾，调度器启动之前，**只调一次**。
  *         必须在 SDRAM 与 LCD 都就绪之后 —— 显示缓冲与 LVGL 堆池都在 SDRAM。
  *         lv_init() 本身不依赖 tick（LV_TICK_CUSTOM 只在 lv_timer_handler
  *         里被读取），所以此时时钟还没跑起来也没关系。
  */
App_Status_t App_LVGL_Init(void);

/**
  * @brief  LVGL 节拍处理（内部就是 lv_timer_handler）
  * @retval 建议距离下次调用的毫秒数（本工程忽略，节拍由任务固定给）
  *
  * @note   【作用】驱动 LVGL 所有内部定时器：显示刷新、输入读取、用户定时器。
  *         **不调它，界面就永远停在第 0 帧。**
  * @note   【调用场景】AppHeartTask 循环里每 APP_UI_TICK_MS(10ms) 调一次。
  *         🔴 必须在且只在一个任务里调用，LVGL v8 无内部锁。
  *         包一层是为了统一"未初始化时安全短路"和将来加耗时统计。
  */
uint32_t App_LVGL_Process(void);

/**
  * @brief  界面冒烟测试：三色块 + 版本号 + flush 统计 + TAP ME 按钮
  *
  * @note   【作用】用最少的东西验证移植正确性（色序、行偏移、闭区间 +1、节拍）。
  * @note   【调用场景】调度器启动前调一次；**只建对象不画像素**，
  *         真正出图要等 AppHeartTask 第一次 lv_timer_handler。
  * @note   ⚠️ B0.7d 起被 App_UI_Create() 顶替，调用点已注释。
  *         切回时务必**同时**注释掉 App_UI_Create()，两者都往 lv_scr_act() 挂对象。
  */
void App_LVGL_SmokeTest(void);

/**
  * @brief  刷新屏上的"flush 次数 / 平均耗时"统计行
  * @param  now_ms 当前系统毫秒
  *
  * @note   【作用】把 flush_cb 的累计数据写到一个 label 上，肉眼观察刷新开销。
  *         走屏幕不走串口，因为每秒都要改，串口会被冲烂。
  * @note   【调用场景】AppHeartTask 每 10ms 调一次，内部 1000ms 节流。
  *         必须与 lv_timer_handler 同任务（LVGL 非线程安全）。
  *         B0.7d 正式界面里没有这个 label，函数会直接返回。
  */
void App_LVGL_UpdateStat(uint32_t now_ms);

/**
  * @brief  取累计 flush 次数与总耗时（µs）
  * @param  cnt  输出：flush 次数（可为 NULL）
  * @param  us   输出：累计耗时 µs（可为 NULL）
  *
  * @note   【作用】把刷新耗时暴露给上层做量化诊断，不参与绘制流程。
  * @note   【调用场景】任意上下文均可（只读两个 32 位变量），
  *         典型用途是接串口上报或在帧率基准里做对照。
  */
void App_LVGL_GetFlushStat(uint32_t *cnt, uint32_t *us);

#ifdef __cplusplus
}
#endif

#endif /* __APP_LVGL_H */

/**
  ******************************************************************************
  * @file    app_tasks.h
  * @brief   App 层任务：划分、优先级、栈大小、创建接口。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会碰它。
  ******************************************************************************
  */

#ifndef __APP_TASKS_H
#define __APP_TASKS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "app_main.h"           /* App_Status_t */

/* Exported constants --------------------------------------------------------*/

/** @brief 任务名（上限 configMAX_TASK_NAME_LEN=16，含结尾 '\0'） */
#define APP_TASK_NAME_KEY               "AppKeyTask"
#define APP_TASK_NAME_HEART             "AppHeartTask"
#define APP_TASK_NAME_TOUCH             "AppTouchTask"
#define APP_TASK_NAME_SD                "AppSdTask"

/**
  * @brief 栈大小（**字节**，人类直观单位）
  * @note  ⚠️ 必须是 8 的倍数：Cortex-M 的 AAPCS 要求 8 字节对齐，栈顶由
  *        port 向下取整，填奇数只会白白丢掉几个字节。
  *
  * @note  KEY 用 1024 U：实测高水位只剩 316 B，余量 < 45%。加 LVGL 的
  *        按键事件回调后会再吃掉一截（表达式求值 + 格式化），趁早留够。
  *
  * @note  🔴 HEART 用 4096 U 不是浪费：B0.7 起 **LVGL 的渲染就在本任务里**
  *        （设计上就是"心跳 = 界面节拍"），lv_timer_handler → _lv_disp_refr_timer
  *        → 控件绘制 → 编译器临时区是调用链里最深的一段。
  *
  *        🔴 2080 U 实测爆栈（2026-11-02 上板验证）：调试器里看到
  *           lv_timer_handler 的局部变量 idle_period_time 读出 0xA5A5A5A5
  *           （FreeRTOS 的 tskSTACK_FILL_BYTE），time_till_next 被写成
  *           一个栈地址 0x20001C70 —— 典型的栈帧被改写。
  *           改成 4096 U 后栈帧完整，界面正常出图。
  *
  *        ⚠️ 如果将来界面更复杂（P1 陀螺仪曲线 + chart），先看
  *           uxTaskGetStackHighWaterMark(AppHeartTaskHandle)，低于 25% 再加。
  */
#define APP_TASK_STACK_KEY_BYTES        1024U
#define APP_TASK_STACK_HEART_BYTES      4096U

/**
  * @brief 触摸任务栈
  * @note  比按键多 256 B：`BSP_Touch_Read()` 内含 printf。
  *        ⚠️ 调校准时（BSP_TOUCH_LOG_RAW=1）留意 touch 余量，低于 30% 就加到 1280 B。
  */
#define APP_TASK_STACK_TOUCH_BYTES      1024U

/**
  * @brief SD 卡自检任务栈
  * @note  🔴 只需要 1024 B，因为 `FIL` 和 512 B 读写缓冲都做成了 static
  *        （放在 app_sd_card.c 的 .bss 里），没有压在栈上。
  *        如果哪天改成局部 FIL，这个栈至少要 2048 B —— `FIL` 在
  *        `_FS_TINY = 0` 时内含 512 B 扇区缓冲，一个就吃掉半条命。
  *
  *        任务本身是一次性的：跑完自检就 vTaskDelete(NULL) 自杀，
  *        栈和 TCB 会一直占着 .bss（静态创建不会回收），但不再消耗 CPU。
  */
#define APP_TASK_STACK_SD_BYTES         1024U

/** @brief 字节 → word 换算，供 xTaskCreateStatic 使用（单位是 word，不是字节） */
#define APP_TASK_STACK_KEY_WORDS        (APP_TASK_STACK_KEY_BYTES / 4U)
#define APP_TASK_STACK_HEART_WORDS      (APP_TASK_STACK_HEART_BYTES / 4U)
#define APP_TASK_STACK_TOUCH_WORDS      (APP_TASK_STACK_TOUCH_BYTES / 4U)
#define APP_TASK_STACK_SD_WORDS         (APP_TASK_STACK_SD_BYTES / 4U)

/**
  * @brief 任务优先级（FreeRTOS **原生值**，合法范围 0~6，0 保留给 IDLE）
  *
  * @note  🔴 **不要用 3**：CubeMX 的 defaultTask 走 osThreadCreate()，
  *        osPriorityNormal 经 makeFreeRtosPriority() 换算后正好是 3。
  *        可用空档只有 1、2、4、5、6。
  *        （本文件的 xTaskCreateStatic 传原生值，不做任何换算；两种创建
  *         方式计量单位不同，这是历史上 printf 被截断的根因。）
  *
  *        AppTouchTask 与 AppKeyTask 同级（5）：都是人机输入，且都平时阻塞
  *        在信号量/队列上，同级不会互相饿死。
  *
  *        AppHeartTask 刻意压到 2：它要 printf，低于 defaultTask 才不会被截断。
  */
#define APP_TASK_PRIO_KEY               5U
#define APP_TASK_PRIO_HEART             2U
#define APP_TASK_PRIO_TOUCH             5U

/**
  * @brief SD 自检任务优先级，比心跳还低
  * @note  它是一次性任务：跑一遍（约 0.3~1 秒，含 SD 初始化和文件操作）
  *        就退出。用最低优先级是为了不打断按键/触摸/LVGL 刷新 ——
  *        自检慢一点无所谓，界面卡一下用户立刻能感觉到。
  */
#define APP_TASK_PRIO_SD                1U

/**
  * @brief 触摸任务两次读点的最小间隔（ms）
  * @note  15ms + 约 1ms 的读点耗时 ≈ 60Hz。
  *        ⚠️ 不要设成 0 —— 会连续占满 I2C 总线和 CPU。
  */
#define APP_TOUCH_POLL_MS               15U

/**
  * @brief 按下瞬间"读不到点"的重试次数
  * @note  🔴 必需，不是优化：EXTI 在接触瞬间触发，但 TSC_CFG=0x9A 意味着
  *        一组数据要 2~3ms 才落进 FIFO，边沿刚到时 FIFO 必然为空。
  *
  *  🔴 现在只是兜底保险 —— `touch_detect()` 自带 10ms 宽限窗口才是主力。
  *     要压抬手延迟，**先降 `BSP_TOUCH_GRACE_POLLS` 而不是这里**（BSP 层
  *     有数据立刻返回，这里会白等满 15ms）。
  */
#define APP_TOUCH_READ_RETRY            3U

/* 编译期校验 ---------------------------------------------------------------- */

/** @brief CubeMX defaultTask 换算后的优先级。改这里前先确认 .ioc 的 Tasks01 优先级 */
#define APP_TASK_PRIO_DEFAULT_TASK      3U
_Static_assert(APP_TASK_PRIO_KEY   != APP_TASK_PRIO_DEFAULT_TASK,
               "APP_TASK_PRIO_KEY must not be 3 (defaultTask owns it)");
_Static_assert(APP_TASK_PRIO_HEART != APP_TASK_PRIO_DEFAULT_TASK,
               "APP_TASK_PRIO_HEART must not be 3 (defaultTask owns it)");
_Static_assert(APP_TASK_PRIO_TOUCH != APP_TASK_PRIO_DEFAULT_TASK,
               "APP_TASK_PRIO_TOUCH must not be 3 (defaultTask owns it)");

_Static_assert(APP_TASK_PRIO_HEART < APP_TASK_PRIO_DEFAULT_TASK,
               "AppHeartTask must stay below defaultTask, or its printf gets cut");

_Static_assert((APP_TASK_PRIO_KEY   < 7U) &&
               (APP_TASK_PRIO_HEART < 7U) &&
               (APP_TASK_PRIO_TOUCH < 7U),
               "priority must be < configMAX_PRIORITIES (7)");

/* Exported types ------------------------------------------------------------*/

/**
  * @brief 触摸任务 → LVGL 的输入交接点
  * @note  单生产者（AppTouchTask）单消费者（LVGL 的 read_cb，跑在 AppHeartTask 里），
  *        三个字段各自 8/16 位读写是原子的，**不需要临界区**。
  *        代价是可能读到"x 已更新、pressed 还没更新"的中间态，LVGL 会当成
  *        一个坐标抖动吞掉（最多错一帧），不影响功能。
  */
typedef struct
{
    volatile uint16_t x;
    volatile uint16_t y;
    volatile uint8_t  pressed;
} App_TouchPoint_t;

/* Exported variables --------------------------------------------------------*/

/** @brief 当前的触摸点，由 AppTouchTask 写、LVGL 的 read_cb 读 */
extern App_TouchPoint_t g_touch_point;

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  创建 App 的三个任务（静态分配），由 MX_FREERTOS_Init() 调用
  * @retval 0 = 成功；1 = 创建失败
  * @note   ⚠️ 调用点必须在 `Core/Src/freertos.c` 的
  *         `USER CODE BEGIN RTOS_THREADS` 段里 —— CubeMX 重生成代码时
  *         会保留该段内容。
  */
uint8_t App_TasksCreate(void);

/**
  * @brief  任务句柄检查（上电自检）
  * @note   抓"freertos.c 里 App_TasksCreate() 那行被人删了"。
  *         调用点必须在 MX_FREERTOS_Init() **之后**，否则句柄还是 NULL 会误报。
  */
App_Status_t App_StartTasks(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_TASKS_H */

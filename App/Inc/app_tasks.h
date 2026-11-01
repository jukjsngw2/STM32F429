/**
  ******************************************************************************
  * @file    app_tasks.h
  * @brief   App 层任务：划分、优先级、栈大小、创建接口。
  ******************************************************************************
  *
  * 【任务划分原则】
  *
  *   按"**阻塞源**"划任务，而不是按"功能"划。同一个任务里的代码
  *   应该等待同一类事件；如果一个任务里既等按键又等定时器，
  *   那它的 `osDelay` 周期就被最快的那个绑死，慢的那件事白白唤醒。
  *
  *   本工程的阻塞源只有两种：
  *     ① 人按键          → 事件驱动，等待时长不可预测
  *     ② 定期要做事      → 时间驱动，周期固定
  *
  *   所以划成两个任务，各自用最自然的等待方式。
  *
  * 【优先级分配】
  *
  *   FreeRTOS 是抢占式，数值越大优先级越高（0 = 空闲）。
  *   本工程实际用 FreeRTOS 原生值 4 / 3（不是 CMSIS 的 24 / 16，
  *   因为这里直接调 xTaskCreateStatic，不经过 cmsis_os 的映射）：
  *
  *   ┌──────────────┬──────────┬─────────┬──────────────────────────┐
  *   │ 任务          │ 优先级    │ 栈       │ 理由                      │
  *   ├──────────────┼──────────┼─────────┼──────────────────────────┤
  *   │ AppKeyTask   │ 4        │ 768 B   │ 人按键的响应要快，且它平时   │
  *   │              │          │         │ 是阻塞的，占不到 CPU        │
  *   │ AppHeartTask │ 3        │ 1024 B  │ 心跳和日志都不急，慢一点无妨 │
  *   │              │          │         │ 但它要 printf，栈要够       │
  *   │ defaultTask  │ 3        │ 16 KB   │ CubeMX 建的，跑 USB Host   │
  *   │ IDLE         │ 0        │ 512 B   │ 内核，静态分配              │
  *   └──────────────┴──────────┴─────────┴──────────────────────────┘
  *
  *   ⚠️ 优先级不能都设成一样 —— 那就退化成时间片轮转，
  *      按键任务要等心跳任务用完时间片才轮到，响应会变差。
  *
  * 【三个任务分别归谁管 —— 三方分工】
  *
  *   ┌──────────────┬──────────────────────────────────────────────┐
  *   │ defaultTask  │ **完全归 CubeMX**：.ioc 的 FREERTOS.Tasks01     │
  *   │              │ 定义，freertos.c 生成创建代码。本项目不碰它。   │
  *   ├──────────────┼──────────────────────────────────────────────┤
  *   │ AppKeyTask    │ **完全归本项目**：宏定义在本文件，创建在          │
  *   │ AppHeartTask  │ app_tasks.c 的 App_TasksCreate()，函数体在       │
  *   │              │ app_tasks.c。.ioc 里**不登记**这两个任务。       │
  *   └──────────────┴──────────────────────────────────────────────┘
  *
  *   ⚠️ 为什么不在 CubeMX 的 Tasks 表格里加这两行：
  *      .ioc 是 CubeMX 的私有格式，手改容易出问题（行尾稍变就整段
  *      读不出来）。凡是需要 CubeMX 侧配置的事情，一律由人在界面里做，
  *      代码这边不写 .ioc。
  *
  *      所以两个 App 任务用**静态分配**创建（xTaskCreateStatic），
  *      栈放在 .bss 里，完全不依赖 CubeMX 的任务表，也不和
  *      defaultTask 抢 configTOTAL_HEAP_SIZE。
  *
  * 【栈大小的单位】
  *
  *   xTaskCreateStatic 的第 3 个参数（usStackDepth）单位是 **word（4 字节）**。
  *   本文件用 `_BYTES` 宏写人类可读的字节数，再用 `_WORDS` 换算，
  *   换算点只有这一处，不会搞混。
  *
  *   实测方法（本工程已开 configCHECK_FOR_STACK_OVERFLOW=2）：
  *   跑一段时间后看串口的 `free key=xxx B / heart=xxx B`，
  *   应保留 25% 以上余量。
  *
  * @attention 本文件属于 App 层，CubeMX 不会碰它。
  *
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

/** @brief 栈大小（**字节**，人类直观单位） */
#define APP_TASK_STACK_KEY_BYTES        768U
#define APP_TASK_STACK_HEART_BYTES      1024U

/** @brief 字节 → word 换算，供 xTaskCreateStatic 使用 */
#define APP_TASK_STACK_KEY_WORDS        (APP_TASK_STACK_KEY_BYTES / 4U)
#define APP_TASK_STACK_HEART_WORDS      (APP_TASK_STACK_HEART_BYTES / 4U)

/**
  * @brief 任务优先级（FreeRTOS 原生值，范围 1~6，0 保留给 IDLE）
  * @note  configMAX_PRIORITIES = 7，所以合法范围 0~6。
  */
#define APP_TASK_PRIO_KEY               4U      /* 按键要灵敏 */
#define APP_TASK_PRIO_HEART             3U      /* 心跳不急 */

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  创建 App 的两个任务（静态分配），由 MX_FREERTOS_Init() 调用
  * @retval 0 = 成功；1 = 创建失败
  * @note   ⚠️ 调用点必须在 `Core/Src/freertos.c` 的
  *         `USER CODE BEGIN RTOS_THREADS` 段里 —— CubeMX 重生成代码时
  *         会保留该段内容。
  */
uint8_t App_TasksCreate(void);

/**
  * @brief  任务句柄检查（上电自检）
  * @retval App_Status_t
  * @note   主要抓"freertos.c 里 App_TasksCreate() 那行被人删了"。
  *         调用点必须在 MX_FREERTOS_Init() **之后**，
  *         否则句柄还是 NULL 会误报。
  */
App_Status_t App_StartTasks(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_TASKS_H */

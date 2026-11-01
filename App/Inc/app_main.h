/**
  ******************************************************************************
  * @file    app_main.h
  * @brief   应用层总入口。CubeMX 生成的 main.c 只调 App_Init / App_Main。
  ******************************************************************************
  *
  * 【分层原则】
  *   Core/   —— CubeMX 的地盘，重新生成会覆盖。一个字符都不要改。
  *   App/    —— 本层。业务逻辑，与具体引脚无关的调度。
  *   BSP/    —— 板级能力。知道引脚、知道外设编号，封装成动词。
  *
  * 【App 层内部模块划分（B0.6，任务由代码静态创建，不登记 .ioc）】
  *
  *   ┌──────────────────┬──────────────────────────────────────────┐
  *   │ app_main.c       │ 初始化编排 + 启动前自检 + 故障停机灯效     │
  *   │ app_tasks.c      │ 任务函数体 + 静态创建 + 按键动作           │
  *   │ app_retarget.c   │ printf → VCP 重定向                       │
  *   └──────────────────┴──────────────────────────────────────────┘
  *
  * @attention 本文件属于 App 层，可以随意修改，CubeMX 不会碰它。
  *
  ******************************************************************************
  */

#ifndef __APP_MAIN_H
#define __APP_MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>

/* Exported types ------------------------------------------------------------*/

/**
  * @brief  App_Init / App_Main 的返回值
  */
typedef enum
{
    APP_OK       = 0,    /**< 一切正常 */
    APP_ERR_BSP  = 1,    /**< BSP 层初始化失败（SDRAM/LCD/传感器） */
    APP_ERR_INIT = 2,    /**< App 自身初始化失败 */
} App_Status_t;

/* Exported constants --------------------------------------------------------*/

/** @brief 绿灯心跳周期（ms）。500ms 翻转一次 = 1Hz */
#define APP_HEARTBEAT_MS        500U

/**
  * @brief 存活日志周期（ms）
  * @note  每 10 秒打印一行，确认调度器和主循环都还健康。
  *        这行停了但 LED 还在闪 → 串口问题；
  *        LED 也停了 → 某处 HardFault 或任务卡死。
  */
#define APP_ALIVE_LOG_MS        10000U

/** @brief 版本号。每次提交有意义的改动时递增，方便从串口日志确认烧的是哪一版 */
#define APP_VERSION_MAJOR       0
#define APP_VERSION_MINOR       6
#define APP_VERSION_PATCH       0

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  应用层初始化。在 CubeMX 外设初始化之后调用。
  * @retval App_Status_t
  * @note   放在 main.c 的 USER CODE BEGIN 2 段里，在 `MX_FREERTOS_Init()`
  *         和 `App_Main()` 之前。
  *         此时调度器还没启动，**不能**用 osDelay / 信号量等 RTOS API。
  */
App_Status_t App_Init(void);

/**
  * @brief  应用层主入口：时基自检 + 任务句柄检查
  * @retval App_Status_t
  *
  * @note   ⚠️ **B0.4 起本函数不再有 while(1)，正常返回。**
  *
  *         【B0.5 的关键变化：本函数不再创建任务】
  *
  *         任务的定义（名字/优先级/栈）搬进了 STM32F429.ioc，
  *         创建动作搬进了 Core/Src/freertos.c 的 `USER CODE BEGIN RTOS_THREADS`。
  *         本函数现在只做两件事：查 HAL 时基有没有在跑、查两个任务句柄
  *         是不是非空。业务代码全部在 app_tasks.c 的任务体里。
  *
  *         好处：改优先级/栈大小在 CubeMX 界面点两下，不用碰 C 代码，
  *         `.ioc = RTOS 配置真相` 这条判据成立。
  *
  *         【调用顺序（B0.6 起，main.c 里只剩三步）】
  *
  *           App_Init();          // ① 外设 + BSP 就绪，调度器未启动
  *           MX_FREERTOS_Init();  // ② 建任务 + 调 App_Main() 自检
  *           osKernelStart();     // ③ 调度器接管
  *
  *         ⚠️ App_Main() **不写在 main.c 里**，而是在
  *            Core/Src/freertos.c 的 `USER CODE BEGIN RTOS_THREADS` 段，
  *            紧跟在 App_TasksCreate() 之后。
  *
  *            原因：本函数要读任务句柄，必须晚于任务创建；
  *            而 main.c 的 USER CODE 2 段在 MX_FREERTOS_Init() 之前。
  *            放那一段正好满足"创建之后、osKernelStart 之前"，
  *            并且是 CubeMX 标准段名，GENERATE CODE 不会清掉。
  */
App_Status_t App_Main(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_MAIN_H */

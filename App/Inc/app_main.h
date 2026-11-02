/**
  ******************************************************************************
  * @file    app_main.h
  * @brief   应用层总入口。CubeMX 生成的 main.c 只调 App_Init / App_Main。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，可以随意修改，CubeMX 不会碰它。
  *
  * 分层：Core/ = CubeMX 地盘（一个字符都不要改）；App/ = 业务逻辑与调度；
  * BSP/ = 板级能力（知道引脚和外设编号，封装成动词）。
  *
  * App 层模块：app_main.c 初始化编排；app_tasks.c 任务函数体 + 静态创建；
  * app_retarget.c printf → VCP 重定向。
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

/** @brief  App_Init / App_Main 的返回值 */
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
  * @note  这行停了但 LED 还在闪 → 串口问题；LED 也停了 → HardFault 或任务卡死。
  */
#define APP_ALIVE_LOG_MS        10000U

/** @brief 版本号。每次提交有意义的改动时递增，方便从串口日志确认烧的是哪一版 */
#define APP_VERSION_MAJOR       0
#define APP_VERSION_MINOR       5
#define APP_VERSION_PATCH       1

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  应用层初始化。在 CubeMX 外设初始化之后调用。
  * @note   放在 main.c 的 USER CODE BEGIN 2 段里，在 `MX_FREERTOS_Init()`
  *         和 `App_Main()` 之前。此时调度器还没启动，**不能**用 RTOS API。
  */
App_Status_t App_Init(void);

/**
  * @brief  应用层主入口：任务句柄检查
  *
  * @note   ⚠️ 不含 while(1)，正常返回；也不创建任务（创建在 freertos.c 的
  *         `USER CODE BEGIN RTOS_THREADS` 段）。
  *
  *         调用顺序：App_Init() → MX_FREERTOS_Init() → osKernelStart()。
  *
  *         ⚠️ App_Main() **不写在 main.c 里**，而是在 freertos.c 紧跟
  *            App_TasksCreate() 之后：本函数要读任务句柄，必须晚于任务创建；
  *            而 main.c 的 USER CODE 2 段在 MX_FREERTOS_Init() 之前。
  */
App_Status_t App_Main(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_MAIN_H */

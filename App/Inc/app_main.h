/**
  ******************************************************************************
  * @file    app_main.h
  * @brief   应用层总入口。CubeMX 生成的 main.c 只调一行 App_Main()，
  *          之后所有业务都从这里展开，不再碰 Core/ 目录。
  ******************************************************************************
  *
  * 【分层原则】
  *   Core/   —— CubeMX 的地盘，重新生成会覆盖。一个字符都不要改。
  *   App/    —— 本层。业务逻辑，与具体引脚无关的调度。
  *   BSP/    —— 板级能力。知道引脚、知道外设编号，封装成"读陀螺仪""刷屏"这种动词。
  *
  * @attention
  *   本文件属于 App 层，可以随意修改，CubeMX 不会碰它。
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
  * @brief  App_Main 的返回值
  * @note   只在初始化阶段使用。一旦进入 App_Main 的主循环，正常情况不会返回。
  */
typedef enum
{
    APP_OK       = 0,    /**< 一切正常 */
    APP_ERR_BSP  = 1,    /**< BSP 层初始化失败（SDRAM/LCD/传感器） */
    APP_ERR_INIT = 2,    /**< App 自身初始化失败 */
} App_Status_t;

/* Exported constants --------------------------------------------------------*/

/** @brief 应用主循环的心跳周期（ms）。B0 阶段只用来闪灯，后续由各业务自己调整 */
#define APP_HEARTBEAT_MS        500U

/**
  * @brief 按键扫描周期（ms）
  * @note  决定按键响应延迟。10ms 是常见取值：
  *        足够快（人感知不到延迟），又不会太频繁浪费 CPU。
  *        配合 BSP_KEY_DEBOUNCE_MS=20，总响应约 20~30ms。
  */
#define APP_KEY_SCAN_MS         10U

/** @brief 版本号。每次提交有意义的改动时递增，方便从串口日志确认烧的是哪一版 */
#define APP_VERSION_MAJOR       0
#define APP_VERSION_MINOR       2
#define APP_VERSION_PATCH       0

/* Exported macro ------------------------------------------------------------*/

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  应用层初始化。在 CubeMX 外设初始化之后、FreeRTOS 调度器启动之前调用。
  * @retval App_Status_t
  * @note   放在 main.c 的 USER CODE BEGIN 2 段里调用：
  *           MX_FREERTOS_Init() 之前。
  *         这一步只做"能让后续业务跑起来"的最小初始化，不要在这里写业务。
  */
App_Status_t App_Init(void);

/**
  * @brief  应用层主入口。
  * @retval App_Status_t
  * @note   B0 阶段：此函数内部是一个 while(1) 心跳循环，永远不返回。
  *         接 FreeRTOS 之后：改为创建任务然后 return APP_OK，由调度器接管。
  */
App_Status_t App_Main(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_MAIN_H */

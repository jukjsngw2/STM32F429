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

/**
  * @brief 存活日志周期（ms）
  * @note  每 10 秒打印一行 "[APP] alive: tick=…, loops=…"。
  *        用途：长时间运行后确认主循环和 HAL tick 都还健康。
  *        如果这行停了但 LED 还在闪，说明串口出问题；
  *        如果 LED 停了，说明主循环或 tick 死了。
  */
#define APP_ALIVE_LOG_MS        10000U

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
  * @retval App_Status_t（B0 阶段永不返回）
  *
  * @note   ⚠️⚠️⚠️ **必须在 `osKernelStart()` 之前调用**
  *
  * 【为什么这个顺序不能反 —— 这是 2026-11-01 实测确认的根因】
  *
  *   本工程 HAL 时基用 TIM6（`stm32f4xx_hal_timebase_tim.c`），
  *   `HAL_GetTick()` 由 TIM6 中断里的 `HAL_IncTick()` 推进。
  *
  *   而 `osKernelStart()` 一启动，FreeRTOS 会**接管 SysTick**，
  *   并开始按优先级调度任务。
  *
  *   `App_Main()` 是**忙等待主循环**（B0 阶段还没建 FreeRTOS 任务），
  *   它一旦跑起来就不让出 CPU。此时：
  *
  *     ┌─ 主循环死转，从不阻塞
  *     ├─ 空闲任务（idle task）永远得不到执行
  *     ├─ FreeRTOS 的 tick 处理被拖死
  *     └─ → `HAL_GetTick()` **冻住不动**
  *           ↓
  *        按键消抖靠 `HAL_GetTick()` 算 20ms 窗口
  *           ↓
  *        时间永远不动，窗口永远不满
  *           ↓
  *        **按键完全没反应**（且 LED 心跳也停）
  *
  *   症状极具欺骗性：编译通过、串口有启动日志、程序看起来"在跑"，
  *   但所有基于 tick 的功能全部失效。之前排查了很久才定位到这一点。
  *
  * 【正确位置】
  *
  *   MX_FREERTOS_Init();       // 只是创建对象，不启动调度
  *   ...
  *   (void)App_Main();          // ← 在这里，调度器还没跑，tick 由 TIM6 正常推进
  *   osKernelStart();           // 永远到不了
  *
  *   注意：`MX_FREERTOS_Init()` 在它前面没问题 —— 那个函数只创建
  *   队列/信号量/任务对象，**不启动调度器**，tick 仍由 TIM6 推进。
  *
  * 【B0.4 之后会变】
  *
  *   改成真正的 FreeRTOS 架构后，`App_Main()` 变成
  *   "创建任务 → return APP_OK"，此时它**可以**在 `osKernelStart()`
  *   之前调用，主循环体搬进任务函数里，由 `osDelay()` 让出 CPU。
  *   届时 tick 由 FreeRTOS 自己维护，就不存在这个问题了。
  *
  * 【调用链上的三层约束】
  *
  *   1. `g_app_main_entered`（app_main.c）—— 运行期标志，
  *      若检测到"已经开调度器了却还调 App_Main"，会打印警告
  *   2. `HAL_GetTick()` 有效性判断 —— App_Main 开头自检 tick 是否在走
  *   3. 见 app_main.c 里 `app_assert_tick_alive()` 的实现
  */
App_Status_t App_Main(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_MAIN_H */

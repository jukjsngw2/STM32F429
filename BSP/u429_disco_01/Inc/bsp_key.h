/**
  ******************************************************************************
  * @file    bsp_key.h
  * @brief   板载按键驱动（B1 蓝色按钮 PA0）—— EXTI 中断 + 事件队列版本。
  ******************************************************************************
  *
  * 【为什么这一版彻底重写】
  *
  *   前两版都用"主循环里每 10ms 轮询一次"的做法，结果反复出问题：
  *   状态机初值搞错、极性假设错误、探针显示电平根本不跳……
  *   而且轮询还有个致命弱点：**主循环一旦卡住，按键就彻底失灵**，
  *   可这时候恰恰最需要按键来救场。
  *
  *   本版改成 CubeMX 的本意设计：EXTI 中断 + 事件队列。
  *
  *   好处：
  *     ① 按键响应不依赖主循环是否活着 —— 中断永远会来
  *     ② 消抖可以精确控制，不消耗 CPU
  *     ③ 事件进队列，上层按需取，天然适配 FreeRTOS
  *     ④ 和 CubeMX 的默认配置完全一致，不再有"运行期覆盖"的隐患
  *
  * 【消抖怎么做的：双重保险】
  *
  *   第一层 —— 硬件/时基粗滤（中断里）：
  *     中断触发后不立即出事件，而是**关掉自己的 EXTI 中断**，
  *     启动一个 20ms 的单次定时器（用 HAL 的 tick 差值轮询，不占 TIM）。
  *     20ms 内再抖也不会再进中断，等于把整段抖动"屏蔽"掉。
  *
  *   第二层 —— 状态确认（GetEvent 里）：
  *     20ms 到了，读一次稳定电平，和上次已确认的状态比对，
  *     真的变了才产生 PRESS/RELEASE 事件。
  *
  *   这样即使 20ms 内又抖了，也只会被第一层挡掉；20ms 后确认的电平
  *   就是真实状态。比"连续 N 次采样相同"更省，也更准。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  ******************************************************************************
  */

#ifndef __BSP_KEY_H
#define __BSP_KEY_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported types ------------------------------------------------------------*/

/**
  * @brief  按键编号
  * @note   本板只有 B1 一个用户按键。
  *         （CubeMX 里 PA3 的标签叫 `B5`，但那是 LTDC 的蓝色 B5 数据线，
  *           不是按键；`PA3.Signal=LTDC_B5`。）
  */
typedef enum
{
    BSP_KEY_B1 = 0,         /**< PA0，蓝色按钮 */
    BSP_KEY_COUNT = 1,
} BSP_KEY_Id_t;

/**
  * @brief  按键事件类型
  * @note   只在本文件内部用于队列存储，上层拿到的是上面的 Action。
  */
typedef enum
{
    BSP_KEY_EVENT_NONE    = 0,      /**< 无事发生 */
    BSP_KEY_EVENT_PRESS   = 1,      /**< 已按下（消抖后确认） */
    BSP_KEY_EVENT_RELEASE = 2,      /**< 已松开（消抖后确认） */
} BSP_KEY_Event_t;

/* Exported constants --------------------------------------------------------*/

/** @brief 按键端口与引脚（与 CubeMX 的 gpio.c 保持一致） */
#define BSP_KEY_B1_PORT             GPIOA
#define BSP_KEY_B1_PIN              B1_Pin      /* PA0 */
#define BSP_KEY_B1_EXTI_IRQn        EXTI0_IRQn

/** @brief 按下时为低电平（按键一端接 GND） */
#define BSP_KEY_LEVEL_PRESSED       GPIO_PIN_RESET

/** @brief 消抖时间（ms）。机械按键典型 5~20ms，取 20ms 偏保守但更稳 */
#define BSP_KEY_DEBOUNCE_MS         20U

/** @brief 事件队列深度。人最快约 5 次/秒，8 个足够缓冲 */
#define BSP_KEY_QUEUE_SIZE          8U

/** @brief EXTI 中断优先级 —— 必须与 .ioc 里 NVIC.EXTI0_IRQn 的值一致
  *
  *  【为什么不能随便写】
  *    FreeRTOS 用 BASEPRI 实现临界区：优先级**数值 < `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`**
  *    的中断不受 FreeRTOS 屏蔽，因此**绝对不能**在里面调用 `xxxFromISR` 系列函数
  *    （`xQueueSendFromISR`、`osMessageQueuePut(..., fromISR)` 等），否则断言失败或内存损坏。
  *
  *    本工程 `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY = 5`，
  *    所以 EXTI0 的优先级必须 **>= 5**。
  *
  *  【当前取 6 的理由】
  *    .ioc 里 CubeMX 默认给的是 5（边界值，勉强合规但零余量）。
  *    6 比 5 低一档，留出安全余量；同时比 SysTick/PendSV（15）高，
  *    仍能及时响应按键。
  *
  *  【注意】
  *    `HAL_NVIC_SetPriority()` 在 `BSP_KEY_Init()` 里会执行，
  *    但那是在 CubeMX 的 `MX_GPIO_Init()` 之后 —— 所以 BSP 的设置**会覆盖 .ioc 的值**。
  *    两处必须一致，否则会出现"改了 .ioc 却不生效"的困惑。
  *    ⚠️ 建议在 CubeMX 里也同步改成 6。 */
#define BSP_KEY_IRQ_PRIORITY        6U

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化按键（配置 EXTI 中断 + 使能 NVIC）
  * @retval BSP_OK        正常
  * @retval BSP_ERR_ID    自检失败：静止时 PA0 读到低电平，
  *                       说明板上按键可能是 active-high，或上拉未生效。
  *                       此时按键被禁用，但不影响系统其它功能。
  * @note   前提：CubeMX 的 .ioc 里 PA0 必须配成
  *         `Signal=GPIO_Input` + `GPIO_PuPd=GPIO_PULLUP`。
  *         本函数**只校验不修改**，避免运行期覆盖 CubeMX 的配置。
  */
BSP_Status_t BSP_KEY_Init(void);

/**
  * @brief  取一个按键事件（从队列里弹，非阻塞）
  * @param  id 按键编号
  * @retval BSP_KEY_EVENT_NONE 队列空
  * @retval BSP_KEY_EVENT_PRESS    按下了
  * @retval BSP_KEY_EVENT_RELEASE  松开了
  * @note   **不需要周期性调用**。中断自己会填队列，
  *         你在主循环里什么时候调都行，调得慢只会让事件排队。
  *         每调一次消费一个事件，调用方自己 while 循环取干净即可。
  */
BSP_KEY_Event_t BSP_KEY_GetEvent(BSP_KEY_Id_t id);

/**
  * @brief  读按键当前是否按下（已消抖，反映确认后的状态）
  * @retval 1 = 按下，0 = 松开
  * @note   适合"按住不放持续加速"这类需求。不消费事件。
  */
uint8_t BSP_KEY_IsPressed(BSP_KEY_Id_t id);

/**
  * @brief  EXTI 中断回调，由 stm32f4xx_it.c 的 EXTI0_IRQHandler 调用
  * @note   ⚠️ 这个函数**由 CubeMX 生成的 HAL_GPIO_EXTI_Callback 链路进来**，
  *         用户不需要手动调用。声明成公开是为了让它在头文件里可见，
  *         便于在 ISR 里加断点调试。
  */
void BSP_KEY_EXTI_Handler(void);

/**
  * @brief  队列溢出次数（诊断用）
  * @retval 累计溢出次数，正常应为 0
  * @note   持续增长说明上层取事件太慢，需要调大 `BSP_KEY_QUEUE_SIZE`
  *         或提高 `BSP_KEY_GetEvent()` 的调用频率。
  *         深度循环（上百次按键）时若为 0，说明队列设计合理。
  */
uint32_t BSP_KEY_GetOverflowCount(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_KEY_H */

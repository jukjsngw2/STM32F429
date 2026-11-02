/**
  ******************************************************************************
  * @file    bsp_key.h
  * @brief   板载按键 B1（蓝色按钮 PA0）—— 高电平有效，EXTI + 任务侧采样消抖。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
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
  * @note   CubeMX 里 PA3 标签叫 `B5`，那是 LTDC 蓝色数据线，不是按键。
  */
typedef enum
{
    BSP_KEY_B1 = 0,         /**< PA0，蓝色按钮 */
    BSP_KEY_COUNT = 1,
} BSP_KEY_Id_t;

/** @brief 按键事件类型（只保留"按下"，全项目动作都挂在按下侧） */
typedef enum
{
    BSP_KEY_EVENT_NONE  = 0,        /**< 无事发生（超时） */
    BSP_KEY_EVENT_PRESS = 1,        /**< 已按下（消抖后确认） */
} BSP_KEY_Event_t;

/* Exported constants --------------------------------------------------------*/

/** @brief 按键端口与引脚（与 CubeMX 的 gpio.c 保持一致） */
#define BSP_KEY_B1_PORT             GPIOA
#define BSP_KEY_B1_PIN              B1_Pin      /* PA0 */
#define BSP_KEY_B1_EXTI_IRQn        EXTI0_IRQn

/** @brief 按下时的电平 —— **高电平**
  *
  *  电路（MB1075）：VDD ─[R25 100]─┬─ B1 ─┬─ PA0，PA0 经 R22(220K) 下拉到 GND。
  *    未按：B1 断开，PA0 拉到 GND → 低；按下：≈3.298V → 高。
  *
  *  ⚠️ 板上**已有硬件下拉**，.ioc 必须是 `GPIO_NOPULL`；配成 PULLUP 会分压，
  *     抬高静止电平、误判按下。
  *
  *  ⚠️ C11(100nF) **不是消抖电容**：τ = R25(100Ω)×C11 = 10µs，截止 16kHz，
  *     只滤射频。机械抖动 0.1~10ms 它拦不住。
  *
  *  EXTI 必须是上升沿或双边沿，纯下降沿会导致按下根本不进中断。
  */
#define BSP_KEY_LEVEL_PRESSED       GPIO_PIN_SET

/** @brief 消抖时间（ms）—— 电平连续稳定这么久才算数
  * @note  ⚠️ 副作用：按下时长小于本值的一次点击会被丢弃。人手最快也在 60ms
  *        以上，20ms 不会误杀。
  */
#define BSP_KEY_DEBOUNCE_MS         20U

/** @brief 阻塞等待时的采样周期（ms）。2ms → 20ms 窗口内采 10 次 */
#define BSP_KEY_POLL_MS             2U

/** @brief 静态队列深度。人最快约 5 次/秒，8 个足够缓冲 */
#define BSP_KEY_QUEUE_SIZE          8U

/** @brief EXTI0 中断优先级
  *
  *  ⚠️ 必须 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)，否则 ISR 里调
  *     xxxFromISR 会触发断言。取 6 留一档余量。
  *  ⚠️ .ioc 里 NVIC.EXTI0_IRQn 目前填的是 5，本值是 6 —— BSP_KEY_Init() 会
  *     在运行期覆盖成 6，功能正确但两边不一致，建议在 CubeMX 里同步改成 6。
  */
#define BSP_KEY_IRQ_PRIORITY        6U

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化按键（清状态 + 建静态队列 + 开 EXTI）
  * @note   前提：.ioc 里 PA0 配成 `Signal=GPXTI0` + `GPIO_PuPd=GPIO_NOPULL`，
  *         EXTI 触发沿为 RING 或 RING_FALLING，NVIC 里 `EXTI0_IRQn` 已勾选。
  *         本函数**不改引脚配置**，只设 NVIC 优先级。
  */
BSP_Status_t BSP_KEY_Init(void);

/**
  * @brief  阻塞等待一次按下
  * @param  timeout_ms  超时（ms）。0xFFFFFFFF = 永久等待
  * @note   ⚠️ **只能在任务上下文调用**。内部每 BSP_KEY_POLL_MS 醒一次采样，
  *         没按键时任务不占 CPU。
  */
BSP_KEY_Event_t BSP_KEY_WaitEvent(BSP_KEY_Id_t id, uint32_t timeout_ms);

/** @brief  读按键当前是否按下（已消抖）。适合"按住不放持续加速"，不消费事件 */
uint8_t BSP_KEY_IsPressed(BSP_KEY_Id_t id);

/**
  * @brief  读按键的**原始电平**：1 = 按下，0 = 松开
  * @param  id 按键编号
  * @retval 原始电平，未经消抖
  *
  * @note   【与 BSP_KEY_IsPressed() 的区别，别用错】
  *         - IsPressed()：推进消抖状态机，结果要 20ms 才变化，但**要求
  *           HAL tick 在走**（内部用 HAL_GetTick 计时）。
  *         - ReadRaw()：一条 GPIO 读指令，绝对可靠，但机械抖动会原样读出来。
  *
  *         "按住 B1 上电"这类**调度器启动前**的判断必须用 ReadRaw：
  *         那个窗口里 tick 已经冻住（调过 FreeRTOS API 后中断被关），
  *         IsPressed 会永远返回上一次的 stable 值 —— 表现为"怎么按都不进校准"。
  *
  * @note   需要消抖自己在外层做：连续采 N 次、全部为按下才认。
  *         这正是 app_touch_cal.c 里 10 次 × 10ms 的写法。
  */
uint8_t BSP_KEY_ReadRaw(BSP_KEY_Id_t id);

/**
  * @brief  EXTI 中断处理，经 HAL_GPIO_EXTI_Callback 链路进来
  * @note   用户不需要手动调用。声明成公开只是为了便于在 ISR 里加断点。
  */
void BSP_KEY_EXTI_Handler(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_KEY_H */

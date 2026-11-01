/**
  ******************************************************************************
  * @file    bsp_key.h
  * @brief   板载按键 B1（蓝色按钮 PA0）—— 高电平有效，EXTI + 任务侧采样消抖。
  ******************************************************************************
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
  * @note   本板只有一个用户按键。
  *         （CubeMX 里 PA3 标签叫 `B5`，那是 LTDC 的蓝色数据线，不是按键。）
  */
typedef enum
{
    BSP_KEY_B1 = 0,         /**< PA0，蓝色按钮 */
    BSP_KEY_COUNT = 1,
} BSP_KEY_Id_t;

/**
  * @brief  按键事件类型
  * @note   只保留了"按下"。全项目所有动作都挂在按下侧，
  *         松手不需要通知（4.3 要按键释放时再加 RELEASE 即可）。
  */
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
  *  原理图（MB1075 USER & WAKE-UP Button）：
  *    VDD ─[R25 100]─┬─ B1 ─┬──── PA0
  *                   │      │
  *                [C11 100nF] [R22 220K]
  *                   │      │
  *                   GND────GND
  *
  *    未按：B1 断开，PA0 被 R22(220K) 拉到 GND → 低
  *    按下：PA0 ≈ 3.3×220k/(220k+100) ≈ 3.298V    → 高
  *
  *  ⚠️ 板上**已有硬件下拉**，所以 .ioc 必须是 `GPIO_NOPULL`；
  *     配成 PULLUP 反而会分压，抬高静止电平、误判按下。
  *
  *  ⚠️ **C11 不是消抖电容**：τ = R25(100Ω) × C11(100nF) = 10µs，
  *     截止约 16kHz，只滤射频。机械抖动 0.1~10ms 它拦不住。
  *     硬件在这里只做两件事：静态下拉、按下瞬间的电荷缓冲。
  *
  *  EXTI 用**上升沿或双边沿**（`GPIO_MODE_IT_RISING` / `_RISING_FALLING`，
  *  纯下降沿不行 —— 那样按下根本不进中断）。 */
#define BSP_KEY_LEVEL_PRESSED       GPIO_PIN_SET

/** @brief 消抖时间（ms）—— 电平必须连续稳定这么久才算数
  *
  *  ⚠️ 副作用：**按下时长小于本值的一次点击会被丢弃**。
  *     人手最快的一次点击也在 60ms 以上，所以 20ms 不会误杀。
  */
#define BSP_KEY_DEBOUNCE_MS         20U

/** @brief 阻塞等待时的采样周期（ms）。2ms → 20ms 窗口内采 10 次 */
#define BSP_KEY_POLL_MS             2U

/** @brief 静态队列深度。人最快约 5 次/秒，8 个足够缓冲 */
#define BSP_KEY_QUEUE_SIZE          8U

/** @brief EXTI0 中断优先级
  *
  *  ⚠️ 必须 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)，
  *     否则 ISR 里调 xxxFromISR 会触发断言。取 6 留一档余量。
  *
  *  ⚠️ 目前 .ioc 里 NVIC.EXTI0_IRQn 填的是 5，本值是 6 ——
  *     BSP_KEY_Init() 会在运行期覆盖成 6，功能正确但两边不一致。
  *     建议在 CubeMX 里同步改成 6。 */
#define BSP_KEY_IRQ_PRIORITY        6U

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化按键（清状态 + 建静态队列 + 开 EXTI）
  * @retval BSP_OK        正常
  * @retval BSP_ERR_HAL   静态队列创建失败（正常不会发生）
  * @note   前提：.ioc 里 PA0 配成 `Signal=GPXTI0` + `GPIO_PuPd=GPIO_NOPULL`，
  *         EXTI 触发沿为 RING 或 RING_FALLING，NVIC 里 `EXTI0_IRQn` 已勾选。
  *         本函数**不改引脚配置**，只设 NVIC 优先级。
  */
BSP_Status_t BSP_KEY_Init(void);

/**
  * @brief  阻塞等待一次按下
  * @param  timeout_ms  超时（ms）。0xFFFFFFFF = 永久等待
  * @retval BSP_KEY_EVENT_PRESS / BSP_KEY_EVENT_NONE（超时）
  * @note   ⚠️ **只能在任务上下文调用**。内部每 BSP_KEY_POLL_MS 醒一次采样，
  *         所以没按键时任务也不占 CPU。
  */
BSP_KEY_Event_t BSP_KEY_WaitEvent(BSP_KEY_Id_t id, uint32_t timeout_ms);

/**
  * @brief  读按键当前是否按下（已消抖）
  * @retval 1 = 按下，0 = 松开
  * @note   适合"按住不放持续加速"这类需求。不消费事件。
  */
uint8_t BSP_KEY_IsPressed(BSP_KEY_Id_t id);

/**
  * @brief  EXTI 中断处理，经 HAL_GPIO_EXTI_Callback 链路进来
  * @note   用户不需要手动调用。声明成公开只是为了便于在 ISR 里加断点。
  */
void BSP_KEY_EXTI_Handler(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_KEY_H */

/**
  ******************************************************************************
  * @file    bsp_key.h
  * @brief   板载按键驱动（B1 蓝色按钮 PA0）。
  ******************************************************************************
  *
  * 【硬件事实】
  *   名称    引脚    标签                    有效电平
  *   B1      PA0     Blue PushButton         低电平（按下接地）
  *
  * ⚠️ **三个必须注意的坑**
  *
  *   坑 1：CubeMX 默认配成了 `GPIO_MODE_EVT_RISING`（事件模式）
  *         这种模式下引脚**读不到电平**——它只用于 EXTI 事件触发，
  *         不把引脚状态同步到 IDR。直接 HAL_GPIO_ReadPin 会返回 0，
  *         无论按键是否按下。
  *
  *         本项目确认过 NVIC 里没有使能 EXTI0 中断（.ioc 的 NVIC 段里
  *         只有 DMA2D/LTDC/OTG_HS/TIM6 等，没有 EXTI0_IRQn），
  *         所以 PA0 目前完全没被使用，可以安全地改成普通输入。
  *
  *         处理：在 BSP_KEY_Init() 里用 HAL_GPIO_Init 重配为
  *               GPIO_MODE_INPUT + GPIO_PULLUP。
  *         ⚠️ 这一句在 CubeMX 重新生成后仍然有效（代码在 BSP 层，
  *            是运行期覆盖），不需要改 .ioc。但如果你以后在 CubeMX
  *            里主动配了 EXTI0 中断，要回来重新评估。
  *
  *   坑 2：板上没有外部上拉电阻
  *         .ioc 里是 GPIO_NOPULL。不配上拉的话引脚浮空，
  *         读到的值随机跳变，表现为"按键自己乱触发"。
  *         必须开内部上拉（GPIO_PULLUP）。
  *
  *   坑 3：没有硬件消抖
  *         机械按键按下/松开时有 5~20ms 的抖动。
  *         不消抖的话一次按下会被识别成好几次。
  *         本驱动在 BSP_KEY_GetEvent() 里做软件消抖。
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
  * @note   本板只有 B1 一个用户按键（B5/PA3 被 LTDC 的 B5 数据线占用，
  *         不是按键；CubeMX 里它的标签 B5 是"Blue 5"颜色分量，别被骗了）。
  */
typedef enum
{
    BSP_KEY_B1 = 0,         /**< PA0，蓝色按钮 */
    BSP_KEY_COUNT = 1,
} BSP_KEY_Id_t;

/**
  * @brief  按键事件类型
  * @note   用事件而不是"是否按下"，因为上层关心的通常是"刚按下这一刻"。
  *         每调用一次 BSP_KEY_GetEvent() 消费一个事件。
  */
typedef enum
{
    BSP_KEY_EVENT_NONE    = 0,      /**< 无事发生 */
    BSP_KEY_EVENT_PRESS   = 1,      /**< 刚按下（已消抖） */
    BSP_KEY_EVENT_RELEASE = 2,      /**< 刚松开（已消抖） */
} BSP_KEY_Event_t;

/* Exported constants --------------------------------------------------------*/

/** @brief 按键端口与引脚 */
#define BSP_KEY_B1_PORT             GPIOA
#define BSP_KEY_B1_PIN              B1_Pin      /* PA0 */

/** @brief 按下时为低电平 */
#define BSP_KEY_LEVEL_PRESSED       GPIO_PIN_RESET

/** @brief 消抖时间（ms）。机械按键典型 5~20ms，取 20ms 偏保守但更稳 */
#define BSP_KEY_DEBOUNCE_MS         20U

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化按键
  * @retval BSP_OK
  * @note   会**覆盖 CubeMX 的配置**：把 PA0 从事件模式改为输入+上拉。
  *         原因见文件头"坑 1""坑 2"。
  */
BSP_Status_t BSP_KEY_Init(void);

/**
  * @brief  读按键当前是否处于按下状态（已消抖）
  * @param  id 按键编号
  * @retval 1 = 按下，0 = 松开
  * @note   本函数**不消费事件**，可以任意次调用。
  *         适合"按住不放持续加速"这类需求。
  */
uint8_t BSP_KEY_IsPressed(BSP_KEY_Id_t id);

/**
  * @brief  取按键事件（必须周期性调用，建议 10ms 一次）
  * @param  id 按键编号
  * @retval BSP_KEY_EVENT_NONE / PRESS / RELEASE
  * @note   内部维护状态机。**调用频率决定响应延迟**：
  *         每 10ms 调一次 → 最迟 10ms 后的下一个周期识别到按下。
  *         加上 20ms 消抖，总响应时间约 20~30ms，人感觉不到。
  *
  *         不要在主循环里 while 死等，那样会饿死其他逻辑。
  */
BSP_KEY_Event_t BSP_KEY_GetEvent(BSP_KEY_Id_t id);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_KEY_H */

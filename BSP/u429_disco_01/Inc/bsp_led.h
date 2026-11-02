/**
  ******************************************************************************
  * @file    bsp_led.h
  * @brief   板载 LED 驱动（LD3 绿色 PG13 / LD4 红色 PG14）。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  * ⚠️ **低电平点亮**（active-low）：板上 LED 阳极接 3.3V，阴极串电阻接 GPIO。
  *    GPIO 拉低 → 有压差 → 亮；拉高 → 灭。写代码时最容易搞错的地方。
  *    实测若上电 LED 常亮，正说明是 active-low —— 这也是一次硬件自检。
  *
  * 封装成 BSP 的理由：把"低电平点亮"这个反直觉的事实封在一次，上层不用每次记；
  * 换板子只改这一个文件。
  ******************************************************************************
  */

#ifndef __BSP_LED_H
#define __BSP_LED_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported types ------------------------------------------------------------*/

/** @brief 可操作的 LED 编号 */
typedef enum
{
    BSP_LED_GREEN = 0,      /**< LD3，PG13 */
    BSP_LED_RED   = 1,      /**< LD4，PG14 */
    BSP_LED_COUNT = 2,
} BSP_LED_Id_t;

/** @brief LED 亮灭状态（语义层，不是电平）。active-low 由本层内部翻译 */
typedef enum
{
    BSP_LED_OFF = 0,
    BSP_LED_ON  = 1,
} BSP_LED_State_t;

/* Exported constants --------------------------------------------------------*/

/** @brief 两个 LED 的复位 / 置位电平（active-low：亮=RESET，灭=SET） */
#define BSP_LED_PORT                GPIOG
#define BSP_LED_GREEN_PIN           LD3_Pin     /* PG13 */
#define BSP_LED_RED_PIN             LD4_Pin     /* PG14 */
#define BSP_LED_MASK                (BSP_LED_GREEN_PIN | BSP_LED_RED_PIN)

/** @brief active-low 电平定义，改板子时只改这两行 */
#define BSP_LED_LEVEL_ON            GPIO_PIN_RESET
#define BSP_LED_LEVEL_OFF           GPIO_PIN_SET

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化 LED（引脚由 MX_GPIO_Init 配好，这里只做上电默认状态）
  * @note   默认全部熄灭。active-low 下"熄灭"= 输出高电平。
  */
BSP_Status_t BSP_LED_Init(void);

/** @brief  设置单个 LED 亮灭 */
BSP_Status_t BSP_LED_Set(BSP_LED_Id_t id, BSP_LED_State_t state);

/** @brief  翻转单个 LED */
BSP_Status_t BSP_LED_Toggle(BSP_LED_Id_t id);

/**
  * @brief  两个 LED 全亮 / 全灭
  * @note   一次写两个引脚，比调两次 Set 快，且两灯状态严格同步。
  */
BSP_Status_t BSP_LED_SetAll(uint8_t on);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_LED_H */

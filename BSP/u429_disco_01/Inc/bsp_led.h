/**
  ******************************************************************************
  * @file    bsp_led.h
  * @brief   板载 LED 驱动（LD3 绿色 PG13 / LD4 红色 PG14）。
  ******************************************************************************
  *
  * 【硬件事实】
  *   名称        引脚    颜色    默认状态
  *   LD3         PG13    绿     灭
  *   LD4         PG14    红     灭
  *
  * ⚠️ **低电平点亮**（active-low）
  *   板上 LED 阳极接 3.3V，阴极串电阻接 GPIO。所以：
  *       GPIO 拉低  →  有压差  →  亮
  *       GPIO 拉高  →  无压差  →  灭
  *   这和大多数教程的"高电平点亮"相反，写代码时最容易搞错的地方。
  *   CubeMX 生成的 gpio.c 里初值就是 GPIO_PIN_RESET（拉低），
  *   但那是"输出寄存器为低"，如果 LED 是低电平点亮，上电瞬间应该会亮一下。
  *   实测若上电 LED 常亮，正说明是 active-low —— 这也是一次硬件自检。
  *
  * 【为什么封装成 BSP 而不是直接调 HAL_GPIO_WritePin】
  *   1. 把"低电平点亮"这个反直觉的事实封在一次，上层不需要每次都记
  *   2. 所有 LED 操作只在这一处，将来换板子改引脚只改这一个文件
  *   3. 提供 Toggle / Blink 这类语义化接口，比位操作清楚
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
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

/**
  * @brief  可操作的 LED 编号
  * @note   用枚举而不是裸数字，调用处 BSP_LED_On(BSP_LED_GREEN) 一眼知道是哪个灯。
  */
typedef enum
{
    BSP_LED_GREEN = 0,      /**< LD3，PG13 */
    BSP_LED_RED   = 1,      /**< LD4，PG14 */
    BSP_LED_COUNT = 2,
} BSP_LED_Id_t;

/**
  * @brief  LED 亮灭状态（语义层，不是电平）
  * @note   BSP_LED_OFF 内部会转成"输出高电平"，
  *         这样上层完全不用关心 active-low 这件事。
  */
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
  * @brief  初始化 LED（引脚本身由 CubeMX 的 MX_GPIO_Init 配好，
  *         这里只做上电默认状态）
  * @retval BSP_OK
  * @note   默认全部熄灭。注意 active-low 下"熄灭"= 输出高电平。
  */
BSP_Status_t BSP_LED_Init(void);

/**
  * @brief  设置单个 LED 亮灭
  * @param  id    BSP_LED_GREEN / BSP_LED_RED
  * @param  state BSP_LED_ON / BSP_LED_OFF
  * @retval BSP_OK / BSP_ERR_PARAM
  */
BSP_Status_t BSP_LED_Set(BSP_LED_Id_t id, BSP_LED_State_t state);

/**
  * @brief  翻转单个 LED
  * @param  id BSP_LED_GREEN / BSP_LED_RED
  * @retval BSP_OK / BSP_ERR_PARAM
  */
BSP_Status_t BSP_LED_Toggle(BSP_LED_Id_t id);

/**
  * @brief  两个 LED 全亮 / 全灭
  * @param  on 1 = 全亮，0 = 全灭
  * @retval BSP_OK
  * @note   一次写两个引脚，比调两次 Set 快，且两灯状态严格同步。
  */
BSP_Status_t BSP_LED_SetAll(uint8_t on);

/**
  * @brief  查询 LED 当前是否亮着（语义状态，已换算 active-low）
  * @param  id  LED 编号
  * @retval BSP_LED_ON / BSP_LED_OFF
  * @note   读的是输出寄存器的值，不是引脚实测电平。
  *         想知道引脚真实电平，直接读 GPIO 的 ODR 位（这里不用）。
  */
BSP_LED_State_t BSP_LED_Get(BSP_LED_Id_t id);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_LED_H */

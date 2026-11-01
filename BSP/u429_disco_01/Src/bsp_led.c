/**
  ******************************************************************************
  * @file    bsp_led.c
  * @brief   板载 LED（LD3 绿 PG13 / LD4 红 PG14）实现。
  ******************************************************************************
  *
  * 【核心：active-low 的封装】
  *   上层说 BSP_LED_ON，本层翻译成 GPIO_PIN_RESET（低电平）。
  *   这个翻译只在这里发生一次。上层永远不用想"到底高低电平亮"。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_led.h"

/* Private define ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

/**
  * @brief  把 LED 编号转成引脚掩码
  * @param  id  LED 编号
  * @retval 引脚掩码，编号非法时返回 0
  */
static uint16_t led_pin_of(BSP_LED_Id_t id)
{
    switch (id)
    {
        case BSP_LED_GREEN: return BSP_LED_GREEN_PIN;
        case BSP_LED_RED:   return BSP_LED_RED_PIN;
        default:            return 0U;
    }
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化 LED
  * @retval BSP_OK
  * @note   引脚的"输出模式"已由 CubeMX 的 MX_GPIO_Init() 配好，
  *         这里只把两个灯都置为熄灭，保证上电状态确定。
  */
BSP_Status_t BSP_LED_Init(void)
{
    /* active-low：熄灭 = 输出高电平 */
    HAL_GPIO_WritePin(BSP_LED_PORT, BSP_LED_MASK, BSP_LED_LEVEL_OFF);

    BSP_LOG("LED init: LD3(PG13) green, LD4(PG14) red, active-low");
    return BSP_OK;
}

/**
  * @brief  设置单个 LED 亮灭
  */
BSP_Status_t BSP_LED_Set(BSP_LED_Id_t id, BSP_LED_State_t state)
{
    uint16_t pin = led_pin_of(id);

    if (pin == 0U)
    {
        return BSP_ERR_PARAM;
    }

    /* 语义 → 电平的翻译就在这里。注意是反的。 */
    HAL_GPIO_WritePin(BSP_LED_PORT, pin,
                      (state == BSP_LED_ON) ? BSP_LED_LEVEL_ON : BSP_LED_LEVEL_OFF);

    return BSP_OK;
}

/**
  * @brief  翻转单个 LED
  */
BSP_Status_t BSP_LED_Toggle(BSP_LED_Id_t id)
{
    uint16_t pin = led_pin_of(id);

    if (pin == 0U)
    {
        return BSP_ERR_PARAM;
    }

    HAL_GPIO_TogglePin(BSP_LED_PORT, pin);
    return BSP_OK;
}

/**
  * @brief  两个 LED 全亮 / 全灭
  */
BSP_Status_t BSP_LED_SetAll(uint8_t on)
{
    HAL_GPIO_WritePin(BSP_LED_PORT, BSP_LED_MASK,
                      (on != 0U) ? BSP_LED_LEVEL_ON : BSP_LED_LEVEL_OFF);
    return BSP_OK;
}

/**
  * @brief  查询 LED 是否亮着
  */
BSP_LED_State_t BSP_LED_Get(BSP_LED_Id_t id)
{
    uint16_t pin = led_pin_of(id);

    if (pin == 0U)
    {
        return BSP_LED_OFF;
    }

    /* 读 ODR：返回 SET 说明输出高电平 = 灭（active-low 再翻一次） */
    GPIO_PinState level = HAL_GPIO_ReadPin(BSP_LED_PORT, pin);

    return (level == BSP_LED_LEVEL_ON) ? BSP_LED_ON : BSP_LED_OFF;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

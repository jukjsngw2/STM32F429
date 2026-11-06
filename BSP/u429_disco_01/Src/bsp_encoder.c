/**
  ******************************************************************************
  * @file    bsp_encoder.c
  * @brief   旋转编码器 —— TIM2 硬件编码器模式，只读计数器，不做中断
  ******************************************************************************
  *
  * 【整个文件就三件事】
  *   启动定时器 → 读 CNT → 记录上次位置做差。
  *   方向和计数全由硬件完成，这里没有任何一条语句参与实时处理。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_encoder.h"
#include "tim.h"            /* htim2（CubeMX 生成） */

/* Private variables ---------------------------------------------------------*/

/**
  * @brief 上一次读到的计数值，供 GetDelta 做差
  * @note  volatile 不是给中断用的（这里没有中断），而是防止优化器
  *        把它优化到寄存器里 —— 它是跨调用保持的状态。
  */
static int32_t s_last_count = 0;

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_Encoder_Init(void)
{
    /* TIM_CHANNEL_ALL = 两相都启用。只启一相的话无法判断方向，
     * 计数会变成"一直在加"或"一直在减"。 */
    if (HAL_TIM_Encoder_Start(&BSP_ENCODER_TIM_HANDLE, TIM_CHANNEL_ALL) != HAL_OK)
    {
        BSP_LOG("ENCODER: HAL_TIM_Encoder_Start failed");
        return BSP_ERR_HAL;
    }

    s_last_count = (int32_t)__HAL_TIM_GET_COUNTER(&BSP_ENCODER_TIM_HANDLE);

    BSP_LOG("ENCODER: started, count=%ld", (long)s_last_count);
    return BSP_OK;
}

int32_t BSP_Encoder_GetCount(void)
{
    return (int32_t)__HAL_TIM_GET_COUNTER(&BSP_ENCODER_TIM_HANDLE);
}

int32_t BSP_Encoder_GetDelta(void)
{
    int32_t now = (int32_t)__HAL_TIM_GET_COUNTER(&BSP_ENCODER_TIM_HANDLE);
    int32_t delta = now - s_last_count;

    s_last_count = now;
    return delta;
}

void BSP_Encoder_SetCount(int32_t value)
{
    __HAL_TIM_SET_COUNTER(&BSP_ENCODER_TIM_HANDLE, (uint32_t)value);

    /* 🔴 必须同步更新 s_last_count，否则下一次 GetDelta 会算出一个
     *    巨大的跳变（新值 - 旧位置）。这是"归零后第一格读数异常"的根因。 */
    s_last_count = value;
}

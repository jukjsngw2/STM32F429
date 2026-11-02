/**
  ******************************************************************************
  * @file    bsp_common.c
  * @brief   BSP 层公共实现：错误码字符串化 + 空转延时。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  把 BSP_Status_t 转成可读字符串
  * @retval 静态字符串指针，永不返回 NULL
  */
const char *BSP_StatusToStr(BSP_Status_t status)
{
    switch (status)
    {
        case BSP_OK:            return "OK";
        case BSP_ERR_PARAM:     return "ERR_PARAM";
        case BSP_ERR_HAL:       return "ERR_HAL";
        case BSP_ERR_TIMEOUT:   return "ERR_TIMEOUT";
        case BSP_ERR_ID:        return "ERR_ID";
        case BSP_ERR_VERIFY:    return "ERR_VERIFY";
        case BSP_ERR_NOT_INIT:  return "ERR_NOT_INIT";
        default:                return "ERR_UNKNOWN";
    }
}

/**
  * @brief  毫秒级空转延时
  * @note   ⚠️ volatile 必须加在循环变量上，否则 -Os 下整个循环会被优化掉，
  *         函数直接返回，延时为零。
  */
void BSP_DelayMs(uint32_t ms)
{
    while (ms-- > 0U)
    {
        for (volatile uint32_t i = 0U; i < BSP_DELAY_SPIN_PER_MS; i++)
        {
            __NOP();
        }
    }
}

/************************ (C) COPYRIGHT *****END OF FILE****/

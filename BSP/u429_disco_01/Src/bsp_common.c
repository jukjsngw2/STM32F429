/**
  ******************************************************************************
  * @file    bsp_common.c
  * @brief   BSP 层公共实现。
  ******************************************************************************
  *
  * 目前只有一件东西：把错误码翻译成人能看懂的字符串。
  * 别小看它——调试时串口打出 "BSP_ERR_ID" 和打出 "4"，
  * 排查速度差好几倍。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  把 BSP_Status_t 转成可读字符串
  * @param  status 错误码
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
  * @param  ms 毫秒数
  * @note   实现原理见 bsp_common.h 的说明。这里只强调一点：
  *         volatile 必须加在循环变量上，否则 -Os 下整个循环会被优化掉，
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

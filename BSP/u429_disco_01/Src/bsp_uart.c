/**
  ******************************************************************************
  * @file    bsp_uart.c
  * @brief   板载调试串口 UART1 实现 —— 唯一还允许摸 usart.c 私有句柄的地方。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  *
  * ⚠️ 这里 include 了 CubeMX 的 "usart.h"，是为了拿 huart1 句柄。
  *    这是**故意**的边界穿透：CubeMX 只能生成 usart.c 的初始化代码，
  *    它不知道我们想把发送封装起来。让 BSP 单向依赖 Core 是安全的；
  *    反过来（Core 依赖 BSP）才是灾难。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_uart.h"
#include "usart.h"      /* huart1 + MX_USART1_UART_Init（CubeMX 生成） */

/* Private variables ---------------------------------------------------------*/

static uint8_t s_ready = 0U;

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_UART1_Init(void)
{
    /* 幂等：main.c 里 CubeMX 自己调过一次，这里再调一次不会出事，
     * 但重复 init 会重新写 CR1/BRR —— 发送进行中调会丢字符。
     * 用 s_ready 挡住，只记第一次。 */
    if (s_ready != 0U)
    {
        return BSP_OK;
    }

    MX_USART1_UART_Init();

    if (huart1.gState != HAL_UART_STATE_READY)
    {
        BSP_LOG("UART1: init failed, gState=%d", (int)huart1.gState);
        return BSP_ERR_HAL;
    }

    s_ready = 1U;

    return BSP_OK;
}

BSP_Status_t BSP_UART1_Send(const uint8_t *data, uint32_t len)
{
    uint32_t timeout;

    if ((data == NULL) || (len == 0U))
    {
        return BSP_ERR_PARAM;
    }

    /* ⚠️ 未初始化时静默丢弃而不是报错：printf 的调用点遍布全工程，
     *    上电早期（banner 之前）也可能触发；此时报错只会产生
     *    自己打印自己失败的递归日志。丢弃一个字符比死锁好。 */
    if (s_ready == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    if (len > 0xFFFFU)
    {
        len = 0xFFFFU;
    }

    timeout = len * BSP_UART_TX_TIMEOUT_PER_BYTE;

    if (HAL_UART_Transmit(&huart1, (uint8_t *)data, (uint16_t)len, timeout) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

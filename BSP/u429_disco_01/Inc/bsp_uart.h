/**
  ******************************************************************************
  * @file    bsp_uart.h
  * @brief   板载调试串口 UART1（ST-LINK VCP，PA9/PA10，115200 8N1）。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  * 【为什么要有这一层】
  *   工程的分层铁律是「App 层不许出现 HAL_」。但 printf 重定向
  *   （_write → VCP）既是 App 的事、又必须摸 HAL 句柄，是唯一绕不开的
  *   交叉点。把它收在这里，App 的 app_retarget.c 就只剩 newlib 的胶水逻辑。
  *
  *   同时它让「串口」从 CubMX 的私有资产变成 BSP 的公开能力：
  *   将来 App 要发二进制帧、要改波特率，都不用再碰 Core/ 里的 usart.c。
  ******************************************************************************
  */

#ifndef __BSP_UART_H
#define __BSP_UART_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/** @brief 每个字节的发送超时余量（ms）
  * @note  115200 下 1 字节约 87µs，给 1ms 余量已是 11 倍。
  *        取 0 就等于"一次都不许超时"，字节量大时容易假超时。
  */
#define BSP_UART_TX_TIMEOUT_PER_BYTE    1U

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化调试串口 UART1
  * @retval BSP_OK / BSP_ERR_HAL
  * @note   ⚠️ 必须在 **第一个字符输出之前**、且在 SystemClock_Config() 之后调用。
  *         本工程在 main.c 里把它和 GPIO/时钟并排放（CubeMX 本来生成
  *         MX_USART1_UART_Init 的位置），但如果哪天把该调用从 main.c 删了，
  *         本函数会自己补上 —— 调两次是安全的，HAL_UART_Init 幂等。
  */
BSP_Status_t BSP_UART1_Init(void);

/**
  * @brief  阻塞发送一段字节
  * @retval BSP_OK / BSP_ERR_PARAM（空指针）/ BSP_ERR_HAL（超时）
  *
  * @note   【为什么阻塞】调试口只输出日志，115200 下最坏情况把整个发送缓冲
  *         排空也就几毫秒，比"环形缓冲 + 中断 + 溢出检测"简单一个数量级。
  *         P2 若要做高速数据回传（波形），届时换 DMA 版本，接口不变。
  *
  * @note   ⚠️ 长度字段是 uint16_t —— 一次最多发 65535 字节，超过的截断。
  *         printf 的单次 _write 远达不到这个量级，不额外处理。
  *
  * @note   ⚠️ 不可重入（内部是同一个 UART 句柄）。串行化由上层
  *         `APP_Printf()` 的互斥量负责，**不要在中断里调用**。
  */
BSP_Status_t BSP_UART1_Send(const uint8_t *data, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_UART_H */

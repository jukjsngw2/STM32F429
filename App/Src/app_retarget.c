/**
  ******************************************************************************
  * @file    app_retarget.c
  * @brief   把 printf 重定向到 VCP 串口（USART1）。
  ******************************************************************************
  *
  * 【为什么需要这个文件】
  *   CubeMX 生成的 Core/Src/syscalls.c 里，_write() 标记为 __attribute__((weak))，
  *   默认实现是空返回 —— 也就是 printf 调用后什么都不会发生，串口一片安静。
  *
  *   而 syscalls.c 属于 CubeMX 的地盘，重新生成会覆盖，不能在里面写代码。
  *   正确做法就是在这里提供一个**强符号** _write()，链接器会自动优先选它。
  *
  * 【为什么不用 HAL_UART_Transmit 逐字节发】
  *   printf 一次可能输出几十字节，用 HAL_UART_Transmit 每字节调一次太浪费。
  *   这里一次性发出整块，阻塞超时按 1ms/字节 估算，足够宽松。
  *
  * 【已知限制】
  *   这是**阻塞式**输出。如果在中断或高优先级任务里 printf 长字符串，
  *   会拖慢实时性。B0 阶段调试够用；P2 之后如果需要，改成 DMA + 环形缓冲。
  *
  * @attention 本文件属于 App 层，CubeMX 不会覆盖。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "usart.h"

/* Private define ------------------------------------------------------------*/

/** @brief 每个字节的发送超时（ms）。115200 下 1 字节约 87μs，1ms 余量很大 */
#define RETARGET_TX_TIMEOUT_PER_BYTE    1U

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  _write 的重定向实现（覆盖 syscalls.c 里的 weak 版本）
  * @param  file 文件描述符，固定为 1（stdout），本实现忽略
  * @param  ptr  数据缓冲区
  * @param  len  字节数
  * @retval 实际写入的字节数
  * @note   Newlib 的 printf 最终会调到这里。
  */
int _write(int file, char *ptr, int len)
{
    (void)file;     /* 只有 stdout，不区分 */

    if ((ptr == NULL) || (len <= 0))
    {
        return 0;
    }

    /* huart1 是 CubeMX 在 usart.c 里定义的全局变量（extern 声明在 usart.h） */
    (void)HAL_UART_Transmit(&huart1,
                            (uint8_t *)ptr,
                            (uint16_t)len,
                            (uint32_t)len * RETARGET_TX_TIMEOUT_PER_BYTE);

    return len;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

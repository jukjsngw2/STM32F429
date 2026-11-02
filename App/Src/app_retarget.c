/**
  ******************************************************************************
  * @file    app_retarget.c
  * @brief   把 printf 重定向到 VCP 串口（USART1），并给 newlib 加并发保护。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会覆盖。
  *
  * 🔴 加锁是必需的，不是优化：newlib-nano 的 printf **不可重入**
  *    （_vfprintf_r 内部用静态 FILE 结构，格式化缓冲区也是共享的）。
  *    多个任务同时 printf 会输出"缝合怪"—— 实测见过 `AppTouTask` 和
  *    `stack 768 B`，实际应为 AppTouchTask / 1024 B。
  *
  * ⚠️ 光给 _write 加锁不够：_write 只是最后一步，污染发生在更早的格式化阶段。
  *    所以必须把整个 printf 包起来 —— 即 **任务里一律用 APP_Printf()**。
  *    调度器启动前的裸 printf 只有一个上下文，无需加锁，可以保留。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdarg.h>
#include <stdio.h>          /* vprintf */
#include "main.h"
#include "usart.h"

#include "FreeRTOS.h"
#include "semphr.h"

/* Private define ------------------------------------------------------------*/

/** @brief 每个字节的发送超时（ms）。115200 下 1 字节约 87μs，1ms 余量很大 */
#define RETARGET_TX_TIMEOUT_PER_BYTE    1U

/* Private variables ---------------------------------------------------------*/

/**
  * @brief printf 互斥量（静态分配，不吃 heap，创建不会失败）
  * @note  ⚠️ 调度器启动前创建也可：xSemaphoreCreateMutexStatic 只写内存、
  *        不依赖 tick。
  */
static StaticSemaphore_t s_print_mutex_obj;
static SemaphoreHandle_t s_print_mutex = NULL;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  懒创建互斥量
  * @note   不依赖特定 Init 时机 —— 无论谁第一个 printf 都能拿到锁对象。
  */
static void retarget_mutex_init(void)
{
    if (s_print_mutex == NULL)
    {
        s_print_mutex = xSemaphoreCreateMutexStatic(&s_print_mutex_obj);
    }
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  带锁的 printf —— **任务里请一律用它**
  * @note   调度器未启动时退化成直接 printf（只有一个上下文）。
  */
int APP_Printf(const char *fmt, ...)
{
    va_list ap;
    int ret;
    BaseType_t locked = pdFALSE;

    retarget_mutex_init();

    if ((s_print_mutex != NULL) && (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED))
    {
        if (xSemaphoreTake(s_print_mutex, portMAX_DELAY) == pdTRUE)
        {
            locked = pdTRUE;
        }
    }

    va_start(ap, fmt);
    ret = vprintf(fmt, ap);
    va_end(ap);

    if (locked == pdTRUE)
    {
        (void)xSemaphoreGive(s_print_mutex);
    }

    return ret;
}

/**
  * @brief  _write 的重定向实现（覆盖 syscalls.c 里的 weak 版本）
  * @retval 实际写入的字节数
  *
  * @note   ⚠️ 这里**不再加锁** —— 锁已在 APP_Printf() 外面拿了，
  *         非递归互斥量重复获取会死锁。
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

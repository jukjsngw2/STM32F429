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
 *
 * 【分层说明】本文件只管 newlib 的胶水（互斥量 + _write 覆盖），
 *    真正的串口发送在 BSP_UART1_Send()（bsp_uart.c）。这样 App 层
 *    不再 include "usart.h"、不再摸 huart1 句柄 —— G1 判据要求
 *    `grep -rn HAL_ App/` 干净，而 printf 恰恰是最容易漏掉的那一处。
 ******************************************************************************
 */

/* Includes ------------------------------------------------------------------*/
#include <stdarg.h>
#include <stdio.h>          /* vprintf */
#include "app_retarget.h"
#include "bsp_uart.h"

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

/* Private variables ---------------------------------------------------------*/

/**
  * @brief printf 互斥量（静态分配，不吃 heap，创建不会失败）
  * @note  🔴 只能在调度器启动后创建。xSemaphoreCreateMutexStatic 内部会进
  *        taskENTER_CRITICAL()，而调度器启动前 uxCriticalNesting 是 0xAAAAAAAA，
  *        退出临界区不满足 ==0 的条件、不会恢复中断 → BASEPRI 永久停在 0x50，
  *        TIM6（HAL 时基）从此不响应，HAL_Delay 死等。
  */
static StaticSemaphore_t s_print_mutex_obj;
static SemaphoreHandle_t s_print_mutex = NULL;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  懒创建互斥量
  * @note   不依赖特定 Init 时机 —— 无论谁第一个 printf 都能拿到锁对象。
  *         🔴 调度器未启动时直接放弃创建：此时只有一个上下文，不需要锁。
  *
  * @note   🔴 必须双检 + 临界区。两个任务可能同时第一次 printf：
  *         都看到 `s_print_mutex == NULL`、都去创建，而静态方式用的是**同一块**
  *         `s_print_mutex_obj` —— 后一次创建会把队列计数重置成"可用"，
  *         把先进入者的占用抹掉，两个任务于是同时进 vprintf。
  *         后果不是简单的字交错：两个 `HAL_UART_Transmit()` 并发，第二个
  *         直接返回 `HAL_BUSY`，而 `_write` 是静默吞掉的 —— 表现是**整段日志丢失**。
  */
static void retarget_mutex_init(void)
{
    if (s_print_mutex != NULL)
    {
        return;
    }

    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED)
    {
        return;
    }

    taskENTER_CRITICAL();
    {
        if (s_print_mutex == NULL)
        {
            s_print_mutex = xSemaphoreCreateMutexStatic(&s_print_mutex_obj);
        }
    }
    taskEXIT_CRITICAL();
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  带锁的 printf —— **任务里请一律用它**
  * @note   调度器未启动时退化成直接 printf（只有一个上下文）。
  *
  * @note   ⚠️ 首次调用会顺带懒初始化 UART1：printf 的重定向链在这里才真正
  *         接上串口。main.c 里 CubeMX 已经调过 MX_USART1_UART_Init，
  *         BSP_UART1_Init 是幂等的，这次调用只是把 s_ready 置上。
  */
int APP_Printf(const char *fmt, ...)
{
    va_list ap;
    int ret;
    BaseType_t locked = pdFALSE;

    (void)BSP_UART1_Init();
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
  *
  * @note   发送细节全在 BSP_UART1_Send()：本文件只负责 newlib 的胶水，
  *         不碰 huart1 句柄（CubeMX 随时可能重新生成 usart.c）。
  */
int _write(int file, char *ptr, int len)
{
    (void)file;     /* 只有 stdout，不区分 */

    if ((ptr == NULL) || (len <= 0))
    {
        return 0;
    }

    /* ⚠️ 失败也返回 len：newlib 看到"写的比要的少"会在上层重试，
     *    串口真丢字节时重试只会重复丢。这里静默吞掉，由 BSP 层自行记录。 */
    (void)BSP_UART1_Send((const uint8_t *)ptr, (uint32_t)len);

    return len;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

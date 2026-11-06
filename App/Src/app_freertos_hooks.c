/**
  ******************************************************************************
  * @file    app_freertos_hooks.c
  * @brief   vApplicationStackOverflowHook / vApplicationMallocFailedHook 的实现
  ******************************************************************************
  * @attention 本文件属于 App 层，CubeMX 不会重新生成。
  *            这里的两个函数是**强符号**，覆盖 Core/Src/freertos.c 里的 __weak 空壳。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "app_freertos_hooks.h"
#include "main.h"           /* GPIO_PIN_13 / GPIO_PIN_14 */
#include "FreeRTOS.h"
#include "task.h"

/* Private variables ---------------------------------------------------------*/

/**
  * @brief 栈溢出现场（停机后只能靠调试器看，所以不加 static）
  * @note  hook 里不能打印，能留下的证据就只有这两个变量。
  *        断在下面的 for(;;) 之后，在 watch 窗口 add 这两个名字即可。
  */
volatile const char *g_ovf_task_name;    /**< 出事任务名，指向 TCB 内的字符数组 */
volatile uint32_t    g_ovf_hit;          /**< 1 = 确实发生过栈溢出 */

/** @brief 堆分配失败计数 */
static volatile uint16_t s_malloc_fail_cnt;

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  栈溢出钩子
  * @param  xTask      出事的任务句柄，本函数里没用（任务名已经够了）
  * @param  pcTaskName 任务名，指向 TCB 内部，TCB 不会在溢出时被回收
  *
  * @note   🔴 这个函数的上下文极其恶劣，下面每条限制都不是保守：
  *           ① 它在 `vTaskSwitchContext()` 里被调用，**中断已经屏蔽** ——
  *              `APP_Printf` 要拿互斥量，中断关着永远拿不到，直接死锁；
  *           ② **栈已经写坏了**，本函数的局部变量也压在那片栈上，
  *              任何多吃几十字节的调用都可能把自己也压崩；
  *           ③ 所以只做「存两个变量 + 直写寄存器 + 停住」。
  *
  *         🔴 为什么直接写 BSRR 而不用 BSP_LED_Set：省一层函数调用和栈帧。
  *            GPIO 是低电平点亮，所以写 BSRR 的高 16 位（复位字段）。
  *
  *         ⚠️ 现象：**两灯常亮**即栈溢出。
  *            区别于 `app_halt_blink()` 的「两灯同步快闪」（那是时基自检失败）。
  */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;

    g_ovf_task_name = pcTaskName;
    g_ovf_hit       = 1U;

    GPIOG->BSRR = ((uint32_t)(GPIO_PIN_13 | GPIO_PIN_14) << 16);

    for (;;)
    {
        __NOP();
    }
}

/**
  * @brief  堆分配失败钩子
  * @note   与栈溢出不同，**这里不死循环**：一次 `pvPortMalloc` 失败不一定致命
  *         （FatFs 可能只是在要一块临时扇区缓冲，失败后自己返回 FR_NOT_ENOUGH_CORE），
  *         把机器停掉反而丢掉了现场。只记账，让心跳任务的 alive 日志报出来。
  *
  *         ⚠️ 同样是"不能打印"的场景之一：本钩子可能在临界区里被调用。
  */
void vApplicationMallocFailedHook(void)
{
    if (s_malloc_fail_cnt < 0xFFFFU)
    {
        s_malloc_fail_cnt++;
    }
}

uint16_t App_FreeRtosHook_MallocFailCount(void)
{
    return s_malloc_fail_cnt;
}

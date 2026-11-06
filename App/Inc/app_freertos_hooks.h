/**
  ******************************************************************************
  * @file    app_freertos_hooks.h
  * @brief   FreeRTOS 故障钩子的强符号实现 —— 把"静默失败"变成"有记录"
  ******************************************************************************
  * @attention 本文件属于 App 层，CubeMX 不会重新生成。
  *
  * 【为什么单独一个文件，不写进 Core/Src/freertos.c】
  *   CubeMX 在那里生成的是 `__weak` 空实现。本文件提供同名**强符号**，
  *   链接器自动选强的，`Core/` 一个字符都不用改 ——
  *   生成物和手写代码分得干净，重新 GENERATE 也不会两边打架。
  *
  * 【为什么只实现两个，不碰 idle hook】
  *   空闲任务优先级是 0，任何就绪任务都能把它挤走，节奏完全不可控，
  *   往里面放业务是反模式。而且本工程四个任务全是 xTaskCreateStatic，
  *   栈和 TCB 是静态的，也不需要空闲任务替我们回收内存。
  *   所以 `vApplicationIdleHook` 保持 CubeMX 的空实现即可。
  *
  * 【与 HardFault 的分工】
  *   HardFault 抓的是"CPU 层面的非法操作"（野指针、未对齐、执行非法指令），
  *   由 `BSP_Fault_Handler` 打印 CFSR/BFAR/PC 后停机。
  *   本文件抓的是"RTOS 层面的资源问题"（栈溢出、堆耗尽）—— 这类问题
  *   **CPU 完全不知道**，HardFault 一次都不会进。两者互补，不重叠。
  ******************************************************************************
  */

#ifndef __APP_FREERTOS_HOOKS_H
#define __APP_FREERTOS_HOOKS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  累计的 pvPortMalloc 失败次数
  * @retval 0 = 从开机到现在没失败过
  * @note   心跳任务的 alive 日志会打这个值，串口就能看出来，不必挂调试器。
  *
  *         ⚠️ 它**只统计 FreeRTOS 的堆**（32KB，FatFs / 动态创建的 RTOS 对象）。
  *            newlib 的 `malloc()`（链接脚本 `_Min_Heap_Size = 0x200`，512 B）
  *            失败时不会走这个钩子 —— 那是另一套堆。
  */
uint16_t App_FreeRtosHook_MallocFailCount(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_FREERTOS_HOOKS_H */

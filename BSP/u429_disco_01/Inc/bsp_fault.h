/**
  ******************************************************************************
  * @file    bsp_fault.h
  * @brief   HardFault 现场捕获与打印（B0.8 收尾项）。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  * 【为什么需要这个】默认的 HardFault_Handler 是 `while(1){}`，崩了以后
  *   串口没有任何输出，只能靠调试器挂上去看。而本项目大量问题（栈溢出、
  *   野指针、SDRAM 未初始化就访问）恰恰是"偶发崩溃"，不一定能复现。
  *   把现场打出来，是唯一能在没有调试器时定位的手段。
  *
  * 【能拿到什么】
  *   · 栈帧里的 R0/R1/R2/R3/R12/LR/PC/xPSR —— **PC 直接指向出错的那条指令**
  *   · 精确故障状态 CFSR / HFSR，细分到"取指总线错""非对齐访问""除零"等
  *   · 出错地址 MMFAR / BFAR
  *   · 外加 LR 的位模式判定"崩在中断里还是线程里"
  *
  * 【怎么用】把这份代码里的 BSP_Fault_Handler() 挂进 HardFault_Handler，
  *   见 stm32f4xx_it.c 的 USER CODE 段（CubeMX 重新生成也保留）。
  ******************************************************************************
  */

#ifndef __BSP_FAULT_H
#define __BSP_FAULT_H

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief  打印 HardFault 现场，然后进入死循环
  * @param  msp  进入异常时的栈指针（汇编里传进来）
  * @param  lr   进入异常时的 EXC_RETURN 值，用来判定用的是 MSP 还是 PSP
  *
  * @note   【调用位置】HardFault_Handler 的汇编入口，**不能**用普通 C 函数声明
  *         直接调 —— 因为汇编要在压栈之前先把现场保存下来。
  *
  * @note   🔴 本函数内部只做两件事：拼字符串 + 阻塞发串口。
  *         不调用任何 RTOS API、不用 printf（newlib 的 printf 不可重入且可能
  *         在故障后再次触发故障）、不动态分配内存。
  *         用裸 HAL_UART_Transmit 直接怼寄存器，这是故障上下文里唯一可靠的路。
  *
  * @note   ⚠️ 打印完**不返回**，停在死循环里。此时心跳 LED 会停 —— 这是
  *         有意的，肉眼可见的"死机"信号比静默重启更容易发现问题。
  */
void BSP_Fault_Handler(uint32_t *msp, uint32_t lr);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_FAULT_H */

/**
  ******************************************************************************
  * @file    bsp_encoder.h
  * @brief   旋转编码器（TIM2 硬件编码器模式，PA5=A 相 / PB3=B 相）
  ******************************************************************************
  * @attention 本文件属 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  *
  * 【为什么用硬件编码器模式，不用外部中断】
  *   中断方案要在 A/B 两相的每次跳变都进一次中断，转快时（人手能到每秒
  *   几十格）中断风暴会挤掉 LVGL 的 10ms 心跳。硬件编码器模式让定时器
  *   自己根据 A/B 相位差判断方向和计数，CPU 完全不参与，读一次 CNT 即可。
  *
  * 【TIM2 的配置现状】
  *   `tim.c` 里 `EncoderMode = TIM_ENCODERMODE_TI1`，即 **2 倍频**
  *   （只在 TI1 的上升沿和下降沿计数，方向由 TI2 电平判断）。
  *   常见的 EC11 编码器一格 20 个脉冲，2 倍频后一格的计数值变化
  *   取决于具体型号，**不要假设"一格 = 1"** —— 先跑自检看实际增量。
  *
  * 【PB3 的隐藏前提】
  *   PB3 复位后默认是 JTAG 的 JTDO，不是普通 GPIO。
  *   CubeMX 里 Debug 必须选 `Serial Wire`，否则 B 相收不到信号，
  *   表现为"只能朝一个方向计数"或"完全不计数"。
  ******************************************************************************
  */

#ifndef __BSP_ENCODER_H
#define __BSP_ENCODER_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/** @brief 编码器定时器句柄（CubeMX 生成在 tim.c，TIM2 是 32 位计数器） */
#define BSP_ENCODER_TIM_HANDLE      htim2

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  启动编码器（调 HAL_TIM_Encoder_Start）
  * @retval BSP_OK / BSP_ERR_HAL
  * @note   只需调一次。启动后计数由硬件维护，不占 CPU。
  *         ⚠️ 不依赖 tick，调度器启动前后都能调用。
  */
BSP_Status_t BSP_Encoder_Init(void);

/**
  * @brief  读当前计数值（绝对值，掉电清零）
  * @retval 有符号计数值。顺时针增、逆时针减（具体方向取决于接线）
  */
int32_t BSP_Encoder_GetCount(void);

/**
  * @brief  读自上次调用以来的增量，并记住本次位置
  * @retval 正数 = 顺时针，负数 = 逆时针，0 = 没动
  *
  * @note   🔴 主循环/任务里用**这个**而不是 GetCount()：
  *         GetCount 给的是绝对值，上层还得自己存上一次的值做差，
  *         多一处状态就多一处出错机会。
  *
  *         用有符号减法，天然处理计数器回绕 —— TIM2 是 32 位，
  *         以人手速度转几十年才会回绕，实际不用管。
  */
int32_t BSP_Encoder_GetDelta(void);

/**
  * @brief  把计数器归零
  * @param  value 归零后的值，一般传 0
  * @note   要在"想让某个位置成为原点"时显式调用；
  *         不要每次读完都归零 —— 那样就没法检测回绕了。
  */
void BSP_Encoder_SetCount(int32_t value);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_ENCODER_H */

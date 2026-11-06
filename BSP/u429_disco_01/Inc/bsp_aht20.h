/**
  ******************************************************************************
  * @file    bsp_aht20.h
  * @brief   温湿度传感器 AHT20（I2C3，7 位地址 0x38）
  ******************************************************************************
  * @attention 本文件属 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  *
  * 【AHT20 与常见 I2C 传感器的两个不同点】
  *   ① 它没有"寄存器地址"的概念。命令直接往从机地址写，不是
  *      "写寄存器地址 → 写数据"。所以用 `HAL_I2C_Master_Transmit`，
  *      **不能用 `HAL_I2C_Mem_Write`** —— 后者会多塞一个寄存器地址字节，
  *      AHT20 会把它当成命令的一部分，直接进错误状态。
  *
  *   ② 测量是"触发 → 等待 → 读结果"的三段式，不是随时可读。
  *      触发后必须等 80ms，期间读到的还是上一次的旧数据。
  *
  * 【与 BMP280 同一条总线】
  *   地址 0x38 与 BMP280 的 0x76/0x77 不冲突，可以同时挂在 I2C3 上。
  ******************************************************************************
  */

#ifndef __BSP_AHT20_H
#define __BSP_AHT20_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/**
  * @brief 7 位器件地址
  * @note  AHT20 只有 0x38 这一个地址，没有地址选择脚。
  *        网上常见 `0x70`，那是含读写位的 8 位写法。
  */
#define BSP_AHT20_I2C_ADDR          0x38U

/** @brief I2C 句柄（与 MAX30100 / AT24C64 / BMP280 共用） */
#define BSP_AHT20_I2C_HANDLE        hi2c3

/** @brief I2C 传输超时（ms） */
#define BSP_AHT20_I2C_TIMEOUT_MS    50U

/* -------- 命令字 ----------------------------------------------------------- */

#define AHT20_CMD_STATUS            0x71U   /**< 读状态寄存器（1 字节） */
#define AHT20_CMD_INIT              0xBEU   /**< 初始化/校准，后跟 0x08 0x00 */
#define AHT20_CMD_TRIGGER           0xACU   /**< 触发测量，后跟 0x33 0x00 */
#define AHT20_CMD_SOFT_RESET        0xBAU   /**< 软复位 */

/* -------- 时序（单位 ms，来自数据手册） ------------------------------------ */

/**
  * @brief 上电后等待时间
  * @note  🔴 数据手册要求 ≥40ms。上电立刻读状态会得到全 0，
  *        容易被误判成"器件不存在"。
  */
#define AHT20_POWER_ON_MS           40U

/**
  * @brief 触发测量后的转换时间
  * @note  🔴 手册给的是典型 75ms、最大 80ms。这里按最大值等，
  *        提前读会拿到 busy=1 的状态，此时数据无效。
  */
#define AHT20_MEASURE_MS            80U

/** @brief 软复位后的恢复时间 */
#define AHT20_RESET_MS              20U

/* -------- 状态位（读 0x71 得到的字节） ------------------------------------ */

#define AHT20_STATUS_BUSY           (1U << 7)   /**< 1 = 正在测量，数据不可用 */
#define AHT20_STATUS_CALIBRATED     (1U << 3)   /**< 0 = 未校准，需发初始化命令 */

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化 AHT20
  * @retval BSP_OK        已就绪
  * @retval BSP_ERR_HAL   I2C 无应答
  * @retval BSP_ERR_ID     校准失败（器件有应答但状态位一直是 0）
  *
  * @note   流程：上电等 40ms → 读状态 → 若未校准则发 0xBE 0x08 0x00
  *         → 等 10ms 再查一次。
  *
  *         ⚠️ 内部用 `BSP_DelayUs` 忙等，约 50ms。放在启动流程里没问题
  *            （总共几十毫秒），但**不要在中断里调**。
  */
BSP_Status_t BSP_AHT20_Init(void);

/**
  * @brief  读一次温湿度（阻塞，约 85ms）
  * @param  temperature 输出摄氏温度，可为 NULL
  * @param  humidity    输出相对湿度百分比 0~100，可为 NULL
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL / BSP_ERR_TIMEOUT
  *
  * @note   🔴 内部忙等 80ms 等转换完成。要连续采集的话，
  *         采样间隔至少 100ms，否则会拿到重复值。
  *
  *         温度范围 -40~85℃，湿度 0~100%，超出范围的读数
  *         说明传感器没焊好或受潮，此时返回 BSP_ERR_VERIFY。
  */
BSP_Status_t BSP_AHT20_Read(float *temperature, float *humidity);

/**
  * @brief  读原始状态字节（调试用）
  * @param  status 输出
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL
  */
BSP_Status_t BSP_AHT20_ReadStatus(uint8_t *status);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_AHT20_H */

/**
  ******************************************************************************
  * @file    bsp_bmp280.h
  * @brief   气压温度传感器 BMP280（I2C3，7 位地址 0x76）
  ******************************************************************************
  * @attention 本文件属 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  *
  * 【为什么自己写而不用 libdriver 那份】
  *   libdriver 的 `driver_bmp280` 分了 interface / basic / 完整三层，
  *   光文件就 6 个。本工程只需要"读温度气压"两个数，用不着它那套
  *   抽象。自己写约 300 行，其中 200 行是数据手册的补偿算法 —— 那部分
  *   是**照抄手册**的，不是自创，所以不存在"自己写容易错"的问题。
  *
  * 【BMP280 的补偿算法绕不过去】
  *   `0xF7~0xFC` 读出来的是**未补偿的 ADC 值**，必须配合片内 24 字节
  *   校准系数做多项式运算才能换算成 Pa 和 ℃。
  *   直接把 ADC 值当气压用，读数会差几个数量级。
  *
  * 【地址】
  *   SDO 接 GND → 0x76；接 VDD → 0x77。本板按 0x76 配，
  *   如果读 ID 不匹配（0x58），先量 SDO 脚电平。
  ******************************************************************************
  */

#ifndef __BSP_BMP280_H
#define __BSP_BMP280_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/**
  * @brief 7 位器件地址（SDO 接 VDD / 悬空拉高 → 0x77；接地是 0x76）
  * @note  网上常见 `0xEC`，那是含读写位的 8 位写法。
  *        本模块实测 0x77，改地址前先用 I2C 扫描确认。
  */
#define BSP_BMP280_I2C_ADDR         0x77U

/** @brief I2C 句柄（与 AHT20 / MAX30100 / AT24C64 共用） */
#define BSP_BMP280_I2C_HANDLE       hi2c3

/** @brief I2C 传输超时（ms） */
#define BSP_BMP280_I2C_TIMEOUT_MS   50U

/** @brief 芯片 ID（读 0xD0 得到）。BME280 是 0x60，寄存器不兼容 */
#define BSP_BMP280_CHIP_ID          0x58U

/* -------- 寄存器 ----------------------------------------------------------- */

#define BMP280_REG_CALIB00          0x88U   /**< 校准系数起点，共 24 字节 */
#define BMP280_REG_CHIP_ID          0xD0U   /**< 固定 0x58 */
#define BMP280_REG_RESET            0xE0U   /**< 写 0xB6 软复位 */
#define BMP280_REG_STATUS           0xF3U   /**< bit0 = im_update, bit3 = measuring */
#define BMP280_REG_CTRL_MEAS        0xF4U   /**< 过采样与工作模式 */
#define BMP280_REG_CONFIG           0xF5U   /**< 待机时间与 IIR 滤波 */
#define BMP280_REG_PRESS_MSB        0xF7U   /**< 气压 20 位，占 F7~F9 */
#define BMP280_REG_TEMP_MSB         0xFAU   /**< 温度 20 位，占 FA~FC */

/* -------- 配置取值 --------------------------------------------------------- */

/**
  * @brief CTRL_MEAS = 0x57
  * @note  [7:5] osrs_t = 010（温度 x2 过采样）
  *        [4:2] osrs_p = 101（气压 x16 过采样）
  *        [1:0] mode   = 11 （normal，连续测量）
  *
  *        气压过采样给到 x16 是因为它的噪声本来就比温度大一个量级；
  *        温度 x2 足够，反正只用来做气压补偿。
  *
  *        ⚠️ mode 用 normal 会让芯片持续测量、持续耗电（约 700µA）。
  *           纽扣电池场景应改成 forced（`0x56` 触发一次后自动睡眠）。
  */
#define BMP280_CTRL_MEAS_VALUE      0x57U

/**
  * @brief CONFIG = 0x00
  * @note  [7:5] t_sb    = 000（待机 0.5ms）
  *        [4:2] filter = 000（IIR 关）
  *        [0]   spi3w_en = 0
  *
  *        没开 IIR 是因为本工程读一次用一次，不需要抑制抖动；
  *        要画气压曲线的话改成 `0x10`（filter x4）。
  */
#define BMP280_CONFIG_VALUE         0x00U

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化 BMP280
  * @retval BSP_OK         芯片在位且校准系数读取成功
  * @retval BSP_ERR_ID     CHIP_ID 不是 0x58（可能是 BME280 = 0x60）
  * @retval BSP_ERR_HAL    I2C 无应答
  *
  * @note   流程：读 ID → 软复位 → 等 3ms → 读 24 字节校准系数 → 写配置。
  *         ⚠️ 用 `BSP_DelayUs` 忙等，总耗时约 5ms，可以在启动流程里调。
  */
BSP_Status_t BSP_BMP280_Init(void);

/**
  * @brief  读一次温度和气压
  * @param  temperature 输出摄氏温度，可为 NULL
  * @param  pressure_pa 输出气压（帕斯卡），可为 NULL
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL / BSP_ERR_NOT_INIT / BSP_ERR_VERIFY
  *
  * @note   🔴 必须先 `BSP_BMP280_Init()`，否则校准系数是全 0，
   *         算出来的温度会是 -273℃ 之类离谱的值。
  *
  *         normal 模式下数据一直在更新，直接读即可，不需要触发。
   *         读出的气压典型值：海平面约 101325 Pa。
   */
BSP_Status_t BSP_BMP280_Read(float *temperature, float *pressure_pa);

/**
  * @brief  读海拔（由气压换算，需要提供当地海平面基准气压）
  * @param  sea_level_pa 当地海平面气压，不知道就传 101325.0f
  * @param  altitude_m   输出海拔（米）
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL / BSP_ERR_NOT_INIT
  *
  * @note   ⚠️ 这个值只对"相对变化"有意义。天气变化带动的海平面气压
  *         每天能差 ±500 Pa，对应海拔误差 ±40 米。想准必须用当天的
  *         本地气压数据做基准。
  */
BSP_Status_t BSP_BMP280_ReadAltitude(float sea_level_pa, float *altitude_m);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_BMP280_H */

/**
  ******************************************************************************
  * @file    bsp_gyro.h
  * @brief   板载陀螺仪 L3GD20 的板级接口（绑定 SPI5 与 PC1 片选）。
  ******************************************************************************
  *
  * 【为什么分两层】
  *   BSP/Components/l3gd20/  —— 只管寄存器：WHO_AM_I 是多少、怎么算角速度。
  *                              不知道引脚，不知道 SPI5，换块板子也能用。
  *   BSP/u429_disco_01/      —— 只管"接到哪"：CS=PC1、SPI5、5.25MHz。
  *                              把这两件事喂给 Components 层。
  *
  *   这个拆分的好处：哪天换了块板、SPI 换成 SPI2，只改这一层；
  *                  哪天换了芯片型号，只改 Components 层。
  *
  * 【本板硬件事实】（已由 STM32F429.ioc 核对）
  *   型号       L3GD20（E01 板是 I3G4250D，差一个 WHO_AM_I）
  *   WHO_AM_I   0xD4
  *   接口       SPI5
  *   CS         PC1（CubeMX 里标签直接写的就是 L3GD20）
  *   SCK        PF7
  *   MISO       PF8
  *   MOSI       PF9
  *   INT1       PA1
  *   INT2       PA2
  *   ⚠️ 板上**只有陀螺仪，没有加速度计**。所以做姿态解算只能得到
  *      角速度积分出的角度，会缓慢漂移。P1 后期外接 MPU6050 才能融合。
  *
  * @attention B0.6 实现。当前为空接口。
  *
  ******************************************************************************
  */

#ifndef __BSP_GYRO_H
#define __BSP_GYRO_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/** @brief L3GD20 的 WHO_AM_I 寄存器固定值 */
#define BSP_GYRO_WHO_AM_I_VALUE     0xD4U

/* Exported types ------------------------------------------------------------*/

/**
  * @brief 三轴角速度（单位：度/秒，dps）
  * @note  用 float 而非原始 int16：上层要做积分和滤波，
  *        在这一层就换算成物理量，上层不必再关心量程。
  */
typedef struct
{
    float x_dps;
    float y_dps;
    float z_dps;
    int16_t raw_x;      /**< 原始值，调试用，怀疑换算有问题时对照 */
    int16_t raw_y;
    int16_t raw_z;
    uint8_t valid;      /**< 1 = 本次读数有效；0 = 读取失败，别用这三个值 */
} BSP_Gyro_Data_t;

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化陀螺仪：读 WHO_AM_I 验证、配置量程与输出速率
  * @retval BSP_OK / BSP_ERR_ID（WHO_AM_I 不对）/ BSP_ERR_HAL
  * @note   WHO_AM_I 读不到 0xD4 是最常见的问题，先查：
  *           1. CS 是否真的拉低（PC1）
  *           2. SPI5 是否已 Init
  *           3. 板上到底是 L3GD20 还是 I3G4250D（后者是 0xD3）
  */
BSP_Status_t BSP_Gyro_Init(void);

/**
  * @brief  读一次三轴角速度
  * @param  data 输出，不能为空
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_NOT_INIT
  * @note   阻塞式读取，耗时为一次 SPI 突发（约 8 字节 × 8bit / 5.25MHz ≈ 12μs）。
  *         需要高采样率时改用中断 + FIFO，那是 P1 的事。
  */
BSP_Status_t BSP_Gyro_Read(BSP_Gyro_Data_t *data);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_GYRO_H */

/**
  ******************************************************************************
  * @file    bsp_gyro.h
  * @brief   板载陀螺仪 L3GD20 的板级接口（绑定 SPI5 与 PC1 片选）。
  ******************************************************************************
  *
  * @attention B0.6 实现。当前为空接口。
  *
  * 【为什么分两层】Components/l3gd20/ 只管寄存器（不知道引脚，换板也能用）；
  *   本层只管"接到哪"（CS/SPI/时钟），把前者喂进去。换板只改本层，
  *   换芯片只改 Components。
  *
  * 【硬件】L3GD20，WHO_AM_I=0xD4（E01 板是 I3G4250D，为 0xD3）。
  *   SPI5：CS=PC1，SCK=PF7，MISO=PF8，MOSI=PF9，INT1=PA1，INT2=PA2。
  *
  *   ⚠️ 板上**只有陀螺仪，没有加速度计**，姿态解算只能靠角速度积分，会缓慢
  *      漂移。P1 后期外接 MPU6050 才能融合。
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
  * @note  在这一层就换算成物理量，上层不必再关心量程。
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
  * @note   读不到 0xD4 是最常见问题，先查：① CS 是否真拉低（PC1）；
  *         ② SPI5 是否已 Init；③ 板上是 L3GD20 还是 I3G4250D（后者 0xD3）。
  */
BSP_Status_t BSP_Gyro_Init(void);

/**
  * @brief  读一次三轴角速度
  * @param  data 输出，不能为空
  * @note   阻塞式读取，约 8 字节 × 8bit / 5.25MHz ≈ 12μs。
  *         需要高采样率时改用中断 + FIFO，那是 P1 的事。
  */
BSP_Status_t BSP_Gyro_Read(BSP_Gyro_Data_t *data);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_GYRO_H */

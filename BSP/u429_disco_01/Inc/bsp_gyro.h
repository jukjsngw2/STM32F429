/**
  ******************************************************************************
  * @file    bsp_gyro.h
  * @brief   板载陀螺仪 L3GD20 的板级接口（绑定 SPI5 与 PC1 片选）。
  ******************************************************************************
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

/** @brief I3G4250D（E01 板的同系列芯片）的 WHO_AM_I，寄存器兼容 */
#define BSP_GYRO_WHO_AM_I_I3G4250D  0xD3U

/**
  * @brief 片选引脚（与 `.ioc` 的 PC1 / NCS_MEMS_SPI 一致），低电平有效
  * @note  由 CubeMX 初始化为高电平（空闲不选中）。
  */
#define BSP_GYRO_CS_PORT            GPIOC
#define BSP_GYRO_CS_PIN             GPIO_PIN_1

/** @brief SPI 句柄（CubeMX 生成在 spi.c） */
#define BSP_GYRO_SPI_HANDLE         hspi5

/**
  * @brief 量程与灵敏度
  * @note  🔴 **这两个必须成对改**。改成 500dps 却不改系数，读数正好差 2 倍，
  *        而且看起来"转得挺正常"，只是慢了一半 —— 极难发现。
  *        250dps: 8.75 mdps/digit（系数 0.00875f），CTRL_REG4 = 0x00
  *        500dps: 17.5 mdps/digit（系数 0.0175f）， CTRL_REG4 = 0x10
  */
#define BSP_GYRO_FS_DPS             250
#define BSP_GYRO_SENSITIVITY        0.00875f

/**
  * @brief 输出数据速率
  * @note  95Hz（CTRL_REG1 的 DR=0011，带宽 12.5Hz），对齐 P1 姿态融合的 100Hz。
  */
#define BSP_GYRO_ODR_HZ             95U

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
  * @retval BSP_OK / BSP_ERR_ID（WHO_AM_I 不对）/ BSP_ERR_HAL / BSP_ERR_VERIFY
  * @note   读不到 0xD4 是最常见问题，先查：① CS 是否真拉低（PC1）；
  *         ② SPI5 是否已 Init；③ 板上是 L3GD20 还是 I3G4250D（后者 0xD3）。
  * @note   ⚠️ 必须在 `MX_SPI5_Init()` 之后调用。
  */
BSP_Status_t BSP_Gyro_Init(void);

/**
  * @brief  读一次三轴角速度
  * @param  data 输出，不能为空
  * @note   阻塞式读取，6 字节连读 / 5.25MHz ≈ 12μs。
  *         需要高采样率时改用中断 + FIFO，那是 P1 的事。
  */
BSP_Status_t BSP_Gyro_Read(BSP_Gyro_Data_t *data);

/**
  * @brief  陀螺仪是否已初始化成功
  * @retval 1 = 可用；0 = 未初始化或初始化失败
  */
uint8_t BSP_Gyro_IsReady(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_GYRO_H */

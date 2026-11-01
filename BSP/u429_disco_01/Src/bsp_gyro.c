/**
  ******************************************************************************
  * @file    bsp_gyro.c
  * @brief   L3GD20 陀螺仪板级驱动实现 —— 【B0.6 待实现】
  ******************************************************************************
  *
  * @attention 当前是空骨架，两个函数都返回 BSP_ERR_NOT_INIT。
  *
  * 【实现要点】
  *
  * 1. 本层只负责"接到哪"，寄存器含义交给 BSP/Components/l3gd20/。
  *    所以这里要做的是提供三个回调给 Components 层：
  *
  *      static void cs_low(void)   { HAL_GPIO_WritePin(GPIOC, GPIO_PIN_1, GPIO_PIN_RESET); }
  *      static void cs_high(void)  { HAL_GPIO_WritePin(GPIOC, GPIO_PIN_1, GPIO_PIN_SET);   }
  *      static int  spi_xfer(uint8_t *tx, uint8_t *rx, uint16_t len)
  *                                 { return HAL_SPI_TransmitReceive(&hspi5, tx, rx, len, 10); }
  *
  * 2. L3GD20 的 SPI 时序有三个坑，务必按手册写：
  *
  *    ⚠️ 坑 1：读操作要置位 bit7
  *        读：地址 | 0x80     写：地址 & 0x7F
  *        忘了置 0x80 会变成写操作，读回的值全错。
  *
  *    ⚠️ 坑 2：多字节读要置位 bit6（auto-increment）
  *        连续读 6 个字节（OUT_X_L..OUT_Z_H）时，地址 | 0xC0
  *        不置 bit6 的话，每个字节都读同一个寄存器。
  *
  *    ⚠️ 坑 3：SPI 模式必须是 Mode 3（CPOL=1, CPHA=1）
  *        CubeMX 里 SPI5 要确认这一点。配错的表现是读回全 0x00 或 0xFF。
  *
  * 3. WHO_AM_I 是第一个要验证的东西：
  *      L3GD20   → 0xD4   ← 本板
  *      I3G4250D → 0xD3   （E01 板是这颗）
  *    读不到 0xD4 就别往下写了，先查硬件和 SPI 配置。
  *
  * 4. 单位换算（量程 250 dps 时）：
  *      灵敏度 8.75 mdps/digit
  *      角速度(dps) = raw * 0.00875f
  *    量程 500dps 时是 17.5 mdps/digit = raw * 0.0175f。
  *    ⚠️ 这个系数必须和 CTRL_REG4 里设的量程一致，否则数值差 2 倍/4 倍。
  *
  * 5. 板上**没有加速度计**。所以陀螺仪积分得到的角度会持续漂移
  *    （零偏误差累积）。P1 的 Mahony 融合需要加速度计提供重力方向
  *    来校正，单靠陀螺仪做不到。P1 后期必须外接 MPU6050。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_gyro.h"

/* Private variables ---------------------------------------------------------*/

/** @brief 初始化状态，防止未 Init 就读数据 */
static uint8_t s_gyro_ready = 0U;

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化陀螺仪
  * @retval BSP_ERR_NOT_INIT —— 尚未实现
  */
BSP_Status_t BSP_Gyro_Init(void)
{
    BSP_LOG("GYRO init: not implemented yet (B0.6)");
    return BSP_ERR_NOT_INIT;
}

/**
  * @brief  读一次三轴角速度
  * @retval BSP_ERR_NOT_INIT —— 尚未实现
  */
BSP_Status_t BSP_Gyro_Read(BSP_Gyro_Data_t *data)
{
    if (data == NULL)
    {
        return BSP_ERR_PARAM;
    }

    /* 清零并标记无效，调用者看到 valid=0 就知道这次读数不能用，
     * 不会拿垃圾值去做积分导致角度乱飞。 */
    data->x_dps = 0.0f;
    data->y_dps = 0.0f;
    data->z_dps = 0.0f;
    data->raw_x = 0;
    data->raw_y = 0;
    data->raw_z = 0;
    data->valid = 0U;

    if (!s_gyro_ready)
    {
        return BSP_ERR_NOT_INIT;
    }

    BSP_LOG("GYRO read: not implemented yet (B0.6)");
    return BSP_ERR_NOT_INIT;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

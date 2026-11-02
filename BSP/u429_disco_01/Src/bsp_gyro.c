/**
  ******************************************************************************
  * @file    bsp_gyro.c
  * @brief   L3GD20 陀螺仪板级驱动实现 —— 【B0.6 待实现】
  ******************************************************************************
  *
  * @attention 当前是空骨架，两个函数都返回 BSP_ERR_NOT_INIT（B0.6 实现）。
  *
  * 本层只管"接到哪"，寄存器含义交给 BSP/Components/l3gd20/。需向 Components
  * 层提供三个回调：cs_low / cs_high（PC1）与 spi_xfer（hspi5）。
  *
  * 🔴 SPI 时序三个坑：
  *   1. 读要置位 bit7（地址 | 0x80），写要清（地址 & 0x7F）。忘了会变成写。
  *   2. 多字节读要置位 bit6（auto-increment），连读 6 字节用 地址 | 0xC0，
  *      不置则每个字节都读同一个寄存器。
  *   3. 必须是 Mode 3（CPOL=1, CPHA=1）。配错表现是读回全 0x00 或 0xFF。
  *
  * 量程 250dps 灵敏度 8.75 mdps/digit（raw * 0.00875f），500dps 为 17.5。
  * ⚠️ 系数必须与 CTRL_REG4 的量程一致。
  *
  * ⚠️ 板上**没有加速度计**，陀螺仪积分会持续漂移。P1 的 Mahony 融合需要
  *    加速度计提供重力方向来校正，后期必须外接 MPU6050。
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

    /* 清零并标记无效：调用者看到 valid=0 就不会拿垃圾值去做积分 */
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

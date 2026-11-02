/**
  ******************************************************************************
  * @file    bsp_gyro.c
  * @brief   L3GD20 陀螺仪板级驱动 —— SPI5 读写 + WHO_AM_I 验证 + 三轴换算。
  ******************************************************************************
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
  * ⚠️ SPI5 与 LCD（CS=PC2）共享。LCD 只在初始化时发命令，运行期不再占用，
  *    但本层每次事务前仍强制把 PC2 拉高，避免它响应时钟。
  *
  * ⚠️ 板上**没有加速度计**，陀螺仪积分会持续漂移。P1 的 Mahony 融合需要
  *    加速度计提供重力方向来校正，后期必须外接 MPU6050。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_gyro.h"
#include "bsp_lcd.h"        /* 共享 SPI5：事务前要把 LCD 的 CS 拉高 */
#include "spi.h"            /* hspi5（CubeMX 生成） */

/* Private define ------------------------------------------------------------*/

/** @brief 器件地址（7 位），SPI 模式下 SA0=1 */
#define L3GD20_SPI_ADDR         0x69U

/** @brief 读操作置 bit7 */
#define L3GD20_READ_BIT         0x80U

/** @brief 多字节连读置 bit6（auto-increment） */
#define L3GD20_AUTO_INC         0x40U

/* 关键寄存器 */
#define L3GD20_REG_WHO_AM_I     0x0FU
#define L3GD20_REG_CTRL_REG1    0x20U
#define L3GD20_REG_CTRL_REG4    0x23U
#define L3GD20_REG_OUT_X_L      0x28U

/**
  * @brief CTRL_REG1 = 0x0F
  * @note  DR[7:6]=00（与带宽[5:4]组合出 95Hz）、BW=00、
  *        PD[3]=1（正常模式）、Zen/Yen/Xen[2:0]=111（三轴全开）。
  */
#define L3GD20_CTRL_REG1_VALUE  0x0FU

/**
  * @brief CTRL_REG4 = 0x00 → FS[5:4]=00 → 250dps
  * @note  🔴 改了量程必须同步改 BSP_GYRO_SENSITIVITY，否则读数差整数倍。
  */
#define L3GD20_CTRL_REG4_VALUE  0x00U

/** @brief SPI 单次事务超时（ms）。6 字节 @5.25MHz ≈ 12μs，1ms 绰绰有余 */
#define GYRO_SPI_TIMEOUT_MS     5U

/** @brief CS 拉高到下一次拉低的间隔（µs 级），芯片要求至少一个时钟周期 */
#define GYRO_CS_GAP_US          2U

/* Private variables ---------------------------------------------------------*/

/** @brief 初始化状态，防止未 Init 就读数据 */
static uint8_t s_gyro_ready = 0U;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  片选拉低，开始一次事务
  * @note   同时把 LCD 的 CS 拉高 —— 共享 SPI5，两个低有效片选不能同时选中。
  */
static void gyro_cs_low(void)
{
    HAL_GPIO_WritePin(BSP_LCD_NCS_PORT, BSP_LCD_NCS_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(BSP_GYRO_CS_PORT, BSP_GYRO_CS_PIN, GPIO_PIN_RESET);
}

/** @brief 片选拉高，结束一次事务。两次事务间至少留一个时钟周期的间隔 */
static void gyro_cs_high(void)
{
    HAL_GPIO_WritePin(BSP_GYRO_CS_PORT, BSP_GYRO_CS_PIN, GPIO_PIN_SET);

    for (volatile uint32_t i = 0U; i < (GYRO_CS_GAP_US * 20U); i++)
    {
        __NOP();
    }
}

/**
  * @brief  写单个寄存器
  * @note   写操作地址不置 bit7，也**不能**置 bit6（单字节无自动递增）。
  */
static BSP_Status_t gyro_write_reg(uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = { (uint8_t)(reg & 0x7FU), value };

    gyro_cs_low();

    if (HAL_SPI_Transmit(&hspi5, buf, 2U, GYRO_SPI_TIMEOUT_MS) != HAL_OK)
    {
        gyro_cs_high();
        return BSP_ERR_HAL;
    }

    gyro_cs_high();
    return BSP_OK;
}

/**
  * @brief  连读多个寄存器
  * @note   🔴 地址必须置 bit7（读）和 bit6（auto-increment），即 | 0xC0。
  *         不置 bit6 时每个字节都读同一个寄存器。
  */
static BSP_Status_t gyro_read_regs(uint8_t reg, uint8_t *buf, uint16_t len)
{
    uint8_t addr = (uint8_t)((reg & 0x7FU) | L3GD20_READ_BIT | L3GD20_AUTO_INC);

    gyro_cs_low();

    if (HAL_SPI_Transmit(&hspi5, &addr, 1U, GYRO_SPI_TIMEOUT_MS) != HAL_OK)
    {
        gyro_cs_high();
        return BSP_ERR_HAL;
    }

    if (HAL_SPI_Receive(&hspi5, buf, len, GYRO_SPI_TIMEOUT_MS) != HAL_OK)
    {
        gyro_cs_high();
        return BSP_ERR_HAL;
    }

    gyro_cs_high();
    return BSP_OK;
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_Gyro_Init(void)
{
    uint8_t id = 0U;

    s_gyro_ready = 0U;

    if (gyro_read_regs(L3GD20_REG_WHO_AM_I, &id, 1U) != BSP_OK)
    {
        BSP_LOG("GYRO init failed: SPI transfer error");
        return BSP_ERR_HAL;
    }

    /* 🔴 读回值的诊断分级：三种异常的处理完全不同，别只报一个错误码 */
    if ((id != BSP_GYRO_WHO_AM_I_VALUE) && (id != BSP_GYRO_WHO_AM_I_I3G4250D))
    {
        BSP_LOG("GYRO: WHO_AM_I = 0x%02X (expect 0xD4)", (unsigned)id);

        if (id == 0x00U)
        {
            BSP_LOG("  MISO stuck LOW  -> check PF8, or SPI mode is not 3");
        }
        else if (id == 0xFFU)
        {
            BSP_LOG("  MISO stuck HIGH -> CS(PC1) not asserted, or chip unpowered");
        }
        else
        {
            BSP_LOG("  unexpected id   -> SPI timing mismatch (need Mode 3)");
        }

        return BSP_ERR_ID;
    }

    if (id == BSP_GYRO_WHO_AM_I_I3G4250D)
    {
        BSP_LOG("GYRO: I3G4250D detected (0xD3), registers are compatible");
    }

    /* 先配量程再开输出：CTRL_REG4 的 FS 决定后续所有读数的换算系数 */
    if (gyro_write_reg(L3GD20_REG_CTRL_REG4, L3GD20_CTRL_REG4_VALUE) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    if (gyro_write_reg(L3GD20_REG_CTRL_REG1, L3GD20_CTRL_REG1_VALUE) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* 回读确认 CTRL_REG1：L3GD20 在切换状态时可能拒收一次写入 */
    {
        uint8_t chk = 0U;

        if (gyro_read_regs(L3GD20_REG_CTRL_REG1, &chk, 1U) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }

        if (chk != L3GD20_CTRL_REG1_VALUE)
        {
            BSP_LOG("GYRO: CTRL_REG1 write verify failed (0x%02X)", (unsigned)chk);
            return BSP_ERR_VERIFY;
        }
    }

    s_gyro_ready = 1U;

    BSP_LOG("GYRO init ok: WHO_AM_I=0x%02X, FS=%ddps, ODR=%uHz",
            (unsigned)id, BSP_GYRO_FS_DPS, (unsigned)BSP_GYRO_ODR_HZ);

    return BSP_OK;
}

BSP_Status_t BSP_Gyro_Read(BSP_Gyro_Data_t *data)
{
    uint8_t buf[6];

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

    if (s_gyro_ready == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    /* 一次连读 6 字节：三轴来自同一采样时刻，积分时不会引入时间差 */
    if (gyro_read_regs(L3GD20_REG_OUT_X_L, buf, 6U) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* L3GD20 输出为低字节在前（little-endian） */
    data->raw_x = (int16_t)(((uint16_t)buf[1] << 8) | (uint16_t)buf[0]);
    data->raw_y = (int16_t)(((uint16_t)buf[3] << 8) | (uint16_t)buf[2]);
    data->raw_z = (int16_t)(((uint16_t)buf[5] << 8) | (uint16_t)buf[4]);

    /* ⚠️ 系数必须与 CTRL_REG4 的量程一致，否则读数差整数倍 */
    data->x_dps = (float)data->raw_x * BSP_GYRO_SENSITIVITY;
    data->y_dps = (float)data->raw_y * BSP_GYRO_SENSITIVITY;
    data->z_dps = (float)data->raw_z * BSP_GYRO_SENSITIVITY;

    data->valid = 1U;

    return BSP_OK;
}

uint8_t BSP_Gyro_IsReady(void)
{
    return s_gyro_ready;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

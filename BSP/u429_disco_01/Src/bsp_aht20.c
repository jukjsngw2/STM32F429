/**
  ******************************************************************************
  * @file    bsp_aht20.c
  * @brief   温湿度传感器 AHT20 —— I2C3 命令式访问 + 20 位数据解析
  ******************************************************************************
  *
  * 【数据帧格式（读 6 字节）】
  *   byte0      状态：bit7 = busy，bit3 = 已校准
  *   byte1..3   湿度 20 位：b1<<12 | b2<<4 | b3>>4
  *   byte3..5   温度 20 位：(b3 & 0x0F)<<16 | b4<<8 | b5
  *
  *   换算：
  *     湿度(%) = raw / 2^20 * 100
  *     温度(℃) = raw / 2^20 * 200 - 50
  *
  *   注意 byte3 被两个量共用：高 4 位是湿度末尾，低 4 位是温度开头。
  *   这是 20 位数据挤进字节数组的必然结果，不是笔误。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_aht20.h"
#include "i2c.h"            /* hi2c3 */

/* Private define ------------------------------------------------------------*/

/** @brief 2^20，用于把 20 位原始值归一化到 0~1 */
#define AHT20_RAW_SCALE         1048576.0f

/** @brief 读回的字节数：状态 1 + 数据 5 */
#define AHT20_RX_LEN            6U

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  发一条命令（1~3 字节）
  * @note   AHT20 是命令式器件，**不能**用 Mem_Write（那会多一个寄存器地址字节）。
  */
static BSP_Status_t aht20_send_cmd(const uint8_t *cmd, uint16_t len)
{
    if (HAL_I2C_Master_Transmit(&BSP_AHT20_I2C_HANDLE,
                                (uint16_t)(BSP_AHT20_I2C_ADDR << 1U),
                                (uint8_t *)cmd,
                                len,
                                BSP_AHT20_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_AHT20_ReadStatus(uint8_t *status)
{
    if (status == NULL)
    {
        return BSP_ERR_PARAM;
    }

    if (HAL_I2C_Master_Receive(&BSP_AHT20_I2C_HANDLE,
                               (uint16_t)(BSP_AHT20_I2C_ADDR << 1U),
                               status,
                               1U,
                               BSP_AHT20_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

BSP_Status_t BSP_AHT20_Init(void)
{
    const uint8_t init_cmd[3] = { AHT20_CMD_INIT, 0x08U, 0x00U };
    uint8_t status = 0U;
    BSP_Status_t ret;

    /* ---- ① 上电稳定。手册要求 ≥40ms，这里不省略 ---- */
    BSP_DelayUs(AHT20_POWER_ON_MS * 1000U);

    /* ---- ② 查是否已校准 ---- */
    ret = BSP_AHT20_ReadStatus(&status);
    if (ret != BSP_OK)
    {
        BSP_LOG("AHT20: no response at 0x%02X", (unsigned)BSP_AHT20_I2C_ADDR);
        return ret;
    }

    /* ---- ③ 未校准则发初始化命令 ----
     * 0xBE 0x08 0x00：0x08 是校准使能，0x00 是保留字节。
     * 全新芯片第一次上电一定走这条路。 */
    if ((status & AHT20_STATUS_CALIBRATED) == 0U)
    {
        if (aht20_send_cmd(init_cmd, sizeof(init_cmd)) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }

        /* 校准内部要 10ms，手册没给具体值，取 20ms 保守 */
        BSP_DelayUs(20U * 1000U);

        /* 复查询问一次，确认真的校准完了 */
        ret = BSP_AHT20_ReadStatus(&status);
        if (ret != BSP_OK)
        {
            return ret;
        }

        if ((status & AHT20_STATUS_CALIBRATED) == 0U)
        {
            /* 走到这里通常是供电不足或 SDA/SCL 上拉太弱 */
            BSP_LOG("AHT20: calibration failed, status=0x%02X", (unsigned)status);
            return BSP_ERR_ID;
        }
    }

    BSP_LOG("AHT20: init ok, status=0x%02X", (unsigned)status);
    return BSP_OK;
}

BSP_Status_t BSP_AHT20_Read(float *temperature, float *humidity)
{
    const uint8_t trig_cmd[3] = { AHT20_CMD_TRIGGER, 0x33U, 0x00U };
    uint8_t buf[AHT20_RX_LEN];
    uint32_t raw_humi;
    uint32_t raw_temp;

    /* ---- ① 触发测量 ---- */
    if (aht20_send_cmd(trig_cmd, sizeof(trig_cmd)) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* ---- ② 等转换完成 ----
     * 🔴 这里必须真的等。提前读回的 byte0 里 busy=1，
     *    后面 5 个字节还是上一次的结果，看起来"有数"但是旧的。 */
    BSP_DelayUs(AHT20_MEASURE_MS * 1000U);

    /* ---- ③ 读回 6 字节 ---- */
    if (HAL_I2C_Master_Receive(&BSP_AHT20_I2C_HANDLE,
                               (uint16_t)(BSP_AHT20_I2C_ADDR << 1U),
                               buf,
                               AHT20_RX_LEN,
                               BSP_AHT20_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    /* ---- ④ 忙则视为超时。等满了还忙，说明器件状态异常 ---- */
    if ((buf[0] & AHT20_STATUS_BUSY) != 0U)
    {
        return BSP_ERR_TIMEOUT;
    }

    /* ---- ⑤ 拼 20 位原始值 ---- */
    raw_humi = ((uint32_t)buf[1] << 12) |
               ((uint32_t)buf[2] << 4)  |
               ((uint32_t)buf[3] >> 4);

    raw_temp = (((uint32_t)buf[3] & 0x0FU) << 16) |
               ((uint32_t)buf[4] << 8) |
               ((uint32_t)buf[5]);

    if (humidity != NULL)
    {
        float h = ((float)raw_humi / AHT20_RAW_SCALE) * 100.0f;

        /* 超范围说明数据不可信（受潮、虚焊、供电不足都会这样） */
        if ((h < 0.0f) || (h > 100.5f))
        {
            return BSP_ERR_VERIFY;
        }

        *humidity = h;
    }

    if (temperature != NULL)
    {
        float t = ((float)raw_temp / AHT20_RAW_SCALE) * 200.0f - 50.0f;

        if ((t < -40.0f) || (t > 85.0f))
        {
            return BSP_ERR_VERIFY;
        }

        *temperature = t;
    }

    return BSP_OK;
}

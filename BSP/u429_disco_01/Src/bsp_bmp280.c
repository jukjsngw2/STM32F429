/**
  ******************************************************************************
  * @file    bsp_bmp280.c
  * @brief   气压温度传感器 BMP280 —— I2C3 寄存器访问 + 手册补偿算法
  ******************************************************************************
  *
  * 【这个文件里 200 行是抄数据手册的，没必要重写】
  *   补偿算法（`bmp280_compensate_T` / `bmp280_compensate_P`）来自
  *   BMP280 数据手册 3.11.3 节的官方参考实现，用的是定点整数运算。
  *   自己"优化"成浮点版本看起来很优雅，但手册那套系数是按定点调的，
  *   换算错一位结果就差得离谱，而且没有明显现象提示。
  *
  *   所以：算法原样保留，只改命名与注释风格。
  *
  * 【为什么用 int64 算气压】
  *   中间量 `var1 * var1 * dig_P6` 会超过 32 位。用 int32 会溢出，
  *   结果是气压读数在某个区间突然跳变 —— 那种 bug 极难定位。
  *   F429 没有 64 位硬件乘法，编译器会用软件模拟，一次运算几十微秒，
  *   对"读一次"来说完全可以接受。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_bmp280.h"
#include "i2c.h"            /* hi2c3 */

#include <math.h>
#include <string.h>

/* Private define ------------------------------------------------------------*/

/** @brief 校准系数总字节数（0x88 ~ 0x9F） */
#define BMP280_CALIB_LEN            24U

/** @brief 读温度气压的字节数（0xF7 ~ 0xFC） */
#define BMP280_DATA_LEN             6U

/** @brief 软复位等待时间（ms），手册给 2ms，取 3ms 留余量 */
#define BMP280_RESET_MS             3U

/* Private types -------------------------------------------------------------*/

/**
  * @brief 片内校准系数
  * @note  T1/P1 是无符号，其余是有符号。手册表格里标注得很清楚，
  *        照抄时最常错的就是把 T1 也写成 int16 —— 那样温度会偏十几度。
  */
typedef struct
{
    uint16_t dig_T1;
    int16_t  dig_T2;
    int16_t  dig_T3;

    uint16_t dig_P1;
    int16_t  dig_P2;
    int16_t  dig_P3;
    int16_t  dig_P4;
    int16_t  dig_P5;
    int16_t  dig_P6;
    int16_t  dig_P7;
    int16_t  dig_P8;
    int16_t  dig_P9;
} bmp280_calib_t;

/* Private variables ---------------------------------------------------------*/

static bmp280_calib_t s_calib;

/** @brief 温度补偿的中间量，气压补偿要用它，所以必须是全局状态 */
static int32_t s_t_fine = 0;

/** @brief 1 = 校准系数已读。防止没 Init 就 Read 算出离谱值 */
static uint8_t s_inited = 0U;

/* Private functions ---- I2C -------------------------------------------------*/

static BSP_Status_t bmp280_reg_write(uint8_t reg, uint8_t value)
{
    if (HAL_I2C_Mem_Write(&BSP_BMP280_I2C_HANDLE,
                          (uint16_t)(BSP_BMP280_I2C_ADDR << 1U),
                          (uint16_t)reg,
                          I2C_MEMADD_SIZE_8BIT,
                          &value,
                          1U,
                          BSP_BMP280_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

static BSP_Status_t bmp280_reg_read(uint8_t reg, uint8_t *buf, uint16_t len)
{
    if ((buf == NULL) || (len == 0U))
    {
        return BSP_ERR_PARAM;
    }

    if (HAL_I2C_Mem_Read(&BSP_BMP280_I2C_HANDLE,
                         (uint16_t)(BSP_BMP280_I2C_ADDR << 1U),
                         (uint16_t)reg,
                         I2C_MEMADD_SIZE_8BIT,
                         buf,
                         len,
                         BSP_BMP280_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/* Private functions ---- 补偿算法（数据手册 3.11.3） -------------------------*/

/**
  * @brief  温度补偿
  * @param  adc_T 原始 20 位温度值
  * @retval 温度，单位 0.01 ℃（返回值除以 100 才是摄氏度）
  * @note   同时把中间量写进 s_t_fine，气压补偿要用。
  */
static int32_t bmp280_compensate_temperature(int32_t adc_T)
{
    int32_t var1;
    int32_t var2;
    int32_t temperature;

    var1 = ((((adc_T >> 3) - ((int32_t)s_calib.dig_T1 << 1))) *
            ((int32_t)s_calib.dig_T2)) >> 11;

    var2 = (((((adc_T >> 4) - ((int32_t)s_calib.dig_T1)) *
              ((adc_T >> 4) - ((int32_t)s_calib.dig_T1))) >> 12) *
            ((int32_t)s_calib.dig_T3)) >> 14;

    s_t_fine = var1 + var2;

    temperature = (s_t_fine * 5 + 128) >> 8;
    return temperature;
}

/**
  * @brief  气压补偿
  * @param  adc_P 原始 20 位气压值
  * @retval 气压，单位 Pa
  * @note   🔴 必须先调过温度补偿，s_t_fine 才有值。
  */
static uint32_t bmp280_compensate_pressure(int32_t adc_P)
{
    int64_t var1;
    int64_t var2;
    int64_t p;

    var1 = ((int64_t)s_t_fine) - 128000;
    var2 = var1 * var1 * (int64_t)s_calib.dig_P6;
    var2 = var2 + ((var1 * (int64_t)s_calib.dig_P5) << 17);
    var2 = var2 + (((int64_t)s_calib.dig_P4) << 35);

    var1 = ((var1 * var1 * (int64_t)s_calib.dig_P3) >> 8) +
           ((var1 * (int64_t)s_calib.dig_P2) << 12);
    var1 = (((((int64_t)1) << 47) + var1)) * ((int64_t)s_calib.dig_P1) >> 33;

    /* 手册明确要求：var1 为 0 时返回 0，不然后面除零 */
    if (var1 == 0)
    {
        return 0U;
    }

    p = 1048576 - adc_P;
    p = (((p << 31) - var2) * 3125) / var1;

    var1 = (((int64_t)s_calib.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
    var2 = (((int64_t)s_calib.dig_P8) * p) >> 19;

    p = ((p + var1 + var2) >> 8) + (((int64_t)s_calib.dig_P7) << 4);

    return (uint32_t)p;
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_BMP280_Init(void)
{
    uint8_t id = 0U;
    uint8_t calib[BMP280_CALIB_LEN];
    BSP_Status_t ret;

    s_inited = 0U;

    /* ---- ① 确认器件型号 ---- */
    if ((ret = bmp280_reg_read(BMP280_REG_CHIP_ID, &id, 1U)) != BSP_OK)
    {
        BSP_LOG("BMP280: no response at 0x%02X", (unsigned)BSP_BMP280_I2C_ADDR);
        return ret;
    }

    if (id != BSP_BMP280_CHIP_ID)
    {
        /* 0x60 是 BME280（多了湿度），寄存器前缀兼容但补偿系数不同 */
        BSP_LOG("BMP280: CHIP_ID = 0x%02X, expect 0x%02X",
                (unsigned)id, (unsigned)BSP_BMP280_CHIP_ID);
        return BSP_ERR_ID;
    }

    /* ---- ② 软复位，让寄存器回到已知状态 ---- */
    if ((ret = bmp280_reg_write(BMP280_REG_RESET, 0xB6U)) != BSP_OK)
    {
        return ret;
    }

    BSP_DelayUs(BMP280_RESET_MS * 1000U);

    /* ---- ③ 读 24 字节校准系数 ----
     * 🔴 这一步不能省。不读的话补偿算法里全是 0，
     *    温度会算出 -273℃、气压算出 0，看起来像芯片坏了。 */
    if ((ret = bmp280_reg_read(BMP280_REG_CALIB00, calib, BMP280_CALIB_LEN)) != BSP_OK)
    {
        return ret;
    }

    s_calib.dig_T1 = (uint16_t)(((uint16_t)calib[1]  << 8) | calib[0]);
    s_calib.dig_T2 = (int16_t) (((uint16_t)calib[3]  << 8) | calib[2]);
    s_calib.dig_T3 = (int16_t) (((uint16_t)calib[5]  << 8) | calib[4]);

    s_calib.dig_P1 = (uint16_t)(((uint16_t)calib[7]  << 8) | calib[6]);
    s_calib.dig_P2 = (int16_t) (((uint16_t)calib[9]  << 8) | calib[8]);
    s_calib.dig_P3 = (int16_t) (((uint16_t)calib[11] << 8) | calib[10]);
    s_calib.dig_P4 = (int16_t) (((uint16_t)calib[13] << 8) | calib[12]);
    s_calib.dig_P5 = (int16_t) (((uint16_t)calib[15] << 8) | calib[14]);
    s_calib.dig_P6 = (int16_t) (((uint16_t)calib[17] << 8) | calib[16]);
    s_calib.dig_P7 = (int16_t) (((uint16_t)calib[19] << 8) | calib[18]);
    s_calib.dig_P8 = (int16_t) (((uint16_t)calib[21] << 8) | calib[20]);
    s_calib.dig_P9 = (int16_t) (((uint16_t)calib[23] << 8) | calib[22]);

    /* ---- ④ 写配置 ---- */
    if ((ret = bmp280_reg_write(BMP280_REG_CONFIG, BMP280_CONFIG_VALUE)) != BSP_OK)
    {
        return ret;
    }

    if ((ret = bmp280_reg_write(BMP280_REG_CTRL_MEAS, BMP280_CTRL_MEAS_VALUE)) != BSP_OK)
    {
        return ret;
    }

    /* normal 模式第一次转换需要一点时间，等一小下再让上层读 */
    BSP_DelayUs(10U * 1000U);

    s_inited = 1U;

    BSP_LOG("BMP280: init ok (ID 0x%02X, T1=%u P1=%u)",
            (unsigned)id, (unsigned)s_calib.dig_T1, (unsigned)s_calib.dig_P1);

    return BSP_OK;
}

BSP_Status_t BSP_BMP280_Read(float *temperature, float *pressure_pa)
{
    uint8_t buf[BMP280_DATA_LEN];
    int32_t adc_p;
    int32_t adc_t;
    BSP_Status_t ret;

    if ((temperature == NULL) && (pressure_pa == NULL))
    {
        return BSP_ERR_PARAM;
    }

    if (s_inited == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    /* 一次读 6 字节：气压 3 字节在前，温度 3 字节在后 */
    if ((ret = bmp280_reg_read(BMP280_REG_PRESS_MSB, buf, BMP280_DATA_LEN)) != BSP_OK)
    {
        return ret;
    }

    /* 每个量 20 位：MSB<<12 | LSB<<4 | XLSB>>4 */
    adc_p = ((int32_t)buf[0] << 12) | ((int32_t)buf[1] << 4) | ((int32_t)buf[2] >> 4);
    adc_t = ((int32_t)buf[3] << 12) | ((int32_t)buf[4] << 4) | ((int32_t)buf[5] >> 4);

    /* 🔴 顺序不能反：气压补偿要用温度算出的 s_t_fine */
    {
        int32_t t_centi = bmp280_compensate_temperature(adc_t);

        if (temperature != NULL)
        {
            *temperature = (float)t_centi / 100.0f;
        }
    }

    if (pressure_pa != NULL)
    {
        uint32_t p = bmp280_compensate_pressure(adc_p);

        /* 返回 0 是手册规定的"补偿失败"信号（var1 为 0 时） */
        if (p == 0U)
        {
            return BSP_ERR_VERIFY;
        }

        *pressure_pa = (float)p/256.0f;  /* 手册里说要除 256 才是 Pa */
    }

    return BSP_OK;
}

BSP_Status_t BSP_BMP280_ReadAltitude(float sea_level_pa, float *altitude_m)
{
    float pressure = 0.0f;
    BSP_Status_t ret;

    if (altitude_m == NULL)
    {
        return BSP_ERR_PARAM;
    }

    if (sea_level_pa <= 0.0f)
    {
        return BSP_ERR_PARAM;
    }

    ret = BSP_BMP280_Read(NULL, &pressure);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* 国际标准大气公式：h = 44330 * (1 - (P/P0)^(1/5.255)) */
    *altitude_m = 44330.0f * (1.0f - powf(pressure / sea_level_pa, 0.1903f));

    return BSP_OK;
}

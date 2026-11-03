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
  * @brief CTRL_REG1 = 0x4F
  * @note  DR[7:6]=01（190Hz）、BW[5:4]=00（带宽 12.5Hz）、
  *        PD[3]=1（正常模式）、Zen/Yen/Xen[2:0]=111（三轴全开）。
  *
  *        🔴 B0.7e 从 0x0F 改到这里：0x0F 是 DR=00 → 95Hz，
  *        连"每个样本都唯一"都保证不了（10.5ms/样本），P1 要 200Hz 采样。
  *        带宽仍留 12.5Hz 是为了低噪声（见 bsp_gyro.h 的 BSP_GYRO_ODR_HZ）。
  */
#define L3GD20_CTRL_REG1_VALUE  0x4FU

/** @brief 标定采样间隔（ms）。190Hz 的样本间隔是 5.26ms，取 6ms 保证每次都是新样本 */
#define GYRO_CALIB_INTERVAL_MS  6U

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

/**
  * @brief 当前生效的零偏（原始 LSB）
  * @note  🔴 用 int32 而不是 int16：BSP_Gyro_Calibrate 累加 200 点时
  *        32 位才装得下（200 × 28571 ≈ 5.7M）。求完均值后落在 int16 范围内，
  *        但保持 int32 省掉一次窄化转换的隐患。
  *        三个分量在 BSP_Gyro_Read 里被减掉。
  */
static int32_t s_bias_lsb[3] = { 0, 0, 0 };

/** @brief 最近一次标定结果（dps），供 GetBias 与诊断使用 */
static BSP_Gyro_Bias_t s_bias_info = { 0.0f, 0.0f, 0.0f, 0U, 0U };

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

    /* ⚠️ 系数必须与 CTRL_REG4 的量程一致，否则读数差整数倍。
     * ⚠️ raw_* 保持原始 LSB（不扣零偏）：它是"芯片到底输出了什么"的凭证，
     *    怀疑零偏标定有问题时要靠它对照。扣零偏只作用于 *_dps。 */
    data->x_dps = (float)((int32_t)data->raw_x - s_bias_lsb[0]) * BSP_GYRO_SENSITIVITY;
    data->y_dps = (float)((int32_t)data->raw_y - s_bias_lsb[1]) * BSP_GYRO_SENSITIVITY;
    data->z_dps = (float)((int32_t)data->raw_z - s_bias_lsb[2]) * BSP_GYRO_SENSITIVITY;

    data->valid = 1U;

    return BSP_OK;
}

uint8_t BSP_Gyro_IsReady(void)
{
    return s_gyro_ready;
}

/**
  * @brief  单轮采样：累加 N 点原始值，同时记录"最偏离均值"的幅度
  * @param  acc      累加器（3 轴）
  * @param  max_dev  输出：三轴中最大的单样本偏离（LSB）
  * @retval BSP_OK / BSP_ERR_HAL
  *
  * @note   🔴 必须分两遍判断，不能边采边判：
  *        均值本身就是从这批样本算出来的，采样期间无法知道"均值是多少"。
  *        所以先累加并**记录每个样本**，算完均值再回放比对。
  *        为了不额外占 200×6 字节的 RAM，这里用"记录最小/最大原始值"代替：
  *        静止时样本应该紧贴均值，极差（max-min）超过阈值就说明动了。
  *
  * @note   ⚠️ 用极差而非标准差：极差对"整段被缓慢转动"最敏感，
  *        而且不需要浮点、不需要第二遍遍历，代价是两个 int16 比较。
  */
static BSP_Status_t gyro_sample_round(BSP_Gyro_BiasAcc_t acc[3], int32_t *max_range)
{
    int16_t vmin[3];
    int16_t vmax[3];
    uint8_t buf[6];
    uint16_t i;
    uint8_t  k;

    for (k = 0U; k < 3U; k++)
    {
        acc[k].sum_lsb = 0;
        acc[k].samples = 0U;
        vmin[k] = 32767;
        vmax[k] = -32768;
    }

    for (i = 0U; i < BSP_GYRO_CALIB_SAMPLES; i++)
    {
        int16_t raw[3];

        if (gyro_read_regs(L3GD20_REG_OUT_X_L, buf, 6U) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }

        raw[0] = (int16_t)(((uint16_t)buf[1] << 8) | (uint16_t)buf[0]);
        raw[1] = (int16_t)(((uint16_t)buf[3] << 8) | (uint16_t)buf[2]);
        raw[2] = (int16_t)(((uint16_t)buf[5] << 8) | (uint16_t)buf[4]);

        for (k = 0U; k < 3U; k++)
        {
            acc[k].sum_lsb += (int32_t)raw[k];
            acc[k].samples++;

            if (raw[k] < vmin[k]) { vmin[k] = raw[k]; }
            if (raw[k] > vmax[k]) { vmax[k] = raw[k]; }
        }

        /* 190Hz 的样本间隔 5.26ms，取 6ms 保证下一次读到的是新样本。
         * ⚠️ 这是个阻塞延时，只能在调度器启动前用（本函数正是如此）。 */
        BSP_DelayMs(GYRO_CALIB_INTERVAL_MS);
    }

    /* 三轴里最大的极差，换算成 dps 由调用者判断 */
    {
        int32_t r = 0;

        for (k = 0U; k < 3U; k++)
        {
            int32_t d = (int32_t)vmax[k] - (int32_t)vmin[k];

            if (d > r) { r = d; }
        }
        *max_range = r;
    }

    return BSP_OK;
}

BSP_Status_t BSP_Gyro_Calibrate(BSP_Gyro_Bias_t *out)
{
    BSP_Gyro_BiasAcc_t acc[3];
    int32_t range_lsb = 0;
    int32_t limit_lsb;
    uint8_t round;
    uint8_t k;

    if (s_gyro_ready == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    /* 抖动阈值换算成 LSB：3.0dps / 0.00875 = 343 LSB */
    limit_lsb = (int32_t)(BSP_GYRO_CALIB_MAX_DPS / BSP_GYRO_SENSITIVITY);

    BSP_LOG("GYRO calib: %u x %u samples (%u ms)...",
            (unsigned)BSP_GYRO_CALIB_RETRY, (unsigned)BSP_GYRO_CALIB_SAMPLES,
            (unsigned)(BSP_GYRO_CALIB_SAMPLES * GYRO_CALIB_INTERVAL_MS));

    for (round = 1U; round <= BSP_GYRO_CALIB_RETRY; round++)
    {
        if (gyro_sample_round(acc, &range_lsb) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }

        if (range_lsb <= limit_lsb)
        {
            break;      /* 这一轮板子够静，采用 */
        }

        BSP_LOG("GYRO calib: round %u rejected (range %.2f dps, need <= %.2f), retry",
                (unsigned)round,
                (double)((float)range_lsb * BSP_GYRO_SENSITIVITY),
                (double)BSP_GYRO_CALIB_MAX_DPS);
    }

    if (round > BSP_GYRO_CALIB_RETRY)
    {
        /* 🔴 全轮失败：零偏置 0 并**继续开机**。
         *    姿态会稍微漂，但比"上电黑屏"好得多 —— 这是可用性优先的取舍。 */
        for (k = 0U; k < 3U; k++)
        {
            s_bias_lsb[k] = 0;
        }
        s_bias_info.x_dps = 0.0f;
        s_bias_info.y_dps = 0.0f;
        s_bias_info.z_dps = 0.0f;
        s_bias_info.valid = 0U;
        s_bias_info.rounds = (uint8_t)BSP_GYRO_CALIB_RETRY;

        BSP_LOG("GYRO calib: FAILED (board moved?), bias set to 0");

        if (out != NULL)
        {
            *out = s_bias_info;
        }
        return BSP_ERR_VERIFY;
    }

    for (k = 0U; k < 3U; k++)
    {
        /* 四舍五入到最近的 LSB：直接截断会引入最多 1 LSB（8.75mdps）的额外偏差 */
        int32_t n  = (int32_t)acc[k].samples;
        int32_t sum = acc[k].sum_lsb;

        s_bias_lsb[k] = (sum >= 0) ? ((sum + (n / 2)) / n)
                                   : ((sum - (n / 2)) / n);
    }

    s_bias_info.x_dps = (float)s_bias_lsb[0] * BSP_GYRO_SENSITIVITY;
    s_bias_info.y_dps = (float)s_bias_lsb[1] * BSP_GYRO_SENSITIVITY;
    s_bias_info.z_dps = (float)s_bias_lsb[2] * BSP_GYRO_SENSITIVITY;
    s_bias_info.valid = 1U;
    s_bias_info.rounds = round;

    BSP_LOG("GYRO calib: ok (round %u, range %.2f dps)", (unsigned)round,
            (double)((float)range_lsb * BSP_GYRO_SENSITIVITY));
    BSP_LOG("GYRO bias: %+.3f %+.3f %+.3f dps (%ld %ld %ld LSB)",
            (double)s_bias_info.x_dps, (double)s_bias_info.y_dps,
            (double)s_bias_info.z_dps,
            (long)s_bias_lsb[0], (long)s_bias_lsb[1], (long)s_bias_lsb[2]);

    if (out != NULL)
    {
        *out = s_bias_info;
    }

    return BSP_OK;
}

BSP_Status_t BSP_Gyro_GetBias(BSP_Gyro_Bias_t *bias)
{
    if (bias == NULL)
    {
        return BSP_ERR_PARAM;
    }

    *bias = s_bias_info;
    return BSP_OK;
}

BSP_Status_t BSP_Gyro_GetBiasLsb(int32_t out[3])
{
    if (out == NULL)
    {
        return BSP_ERR_PARAM;
    }

    out[0] = s_bias_lsb[0];
    out[1] = s_bias_lsb[1];
    out[2] = s_bias_lsb[2];

    return BSP_OK;
}

BSP_Status_t BSP_Gyro_SampleRaw(uint16_t n, float dps[3])
{
    uint8_t  buf[6];
    int32_t  sum[3] = { 0, 0, 0 };
    uint16_t i;
    uint8_t  k;

    if (dps == NULL)
    {
        return BSP_ERR_PARAM;
    }

    if (s_gyro_ready == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    if (n == 0U)
    {
        return BSP_ERR_PARAM;
    }

    for (i = 0U; i < n; i++)
    {
        if (gyro_read_regs(L3GD20_REG_OUT_X_L, buf, 6U) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }

        sum[0] += (int32_t)(int16_t)(((uint16_t)buf[1] << 8) | (uint16_t)buf[0]);
        sum[1] += (int32_t)(int16_t)(((uint16_t)buf[3] << 8) | (uint16_t)buf[2]);
        sum[2] += (int32_t)(int16_t)(((uint16_t)buf[5] << 8) | (uint16_t)buf[4]);

        BSP_DelayMs(GYRO_CALIB_INTERVAL_MS);
    }

    /* 🔴 返回**原始**均值，不减 s_bias_lsb：
     *    本函数是用来"看芯片到底输出了什么"的，减掉零偏就失去诊断价值。 */
    for (k = 0U; k < 3U; k++)
    {
        dps[k] = (float)sum[k] / (float)n * BSP_GYRO_SENSITIVITY;
    }

    return BSP_OK;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

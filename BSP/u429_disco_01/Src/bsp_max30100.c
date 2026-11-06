/**
  ******************************************************************************
  * @file    bsp_max30100.c
  * @brief   心率血氧传感器 MAX30100 —— I2C3 通信 + FIFO 取数 + 心率血氧算法
  ******************************************************************************
  *
  * 【整体数据流】
  *   芯片按 50Hz 采样 → 每样本 4 字节塞进 16 深 FIFO
  *   → 任务每 10~20ms 调 BSP_Max30100_Poll()
  *   → 取出新增样本 → 逐个送进算法 → 约 4 秒后出心率/血氧
  *
  * 【算法为什么这样设计】
  *   PPG 信号 = 很大的直流（组织、静脉血）+ 很小的交流（动脉搏动）。
  *   交流分量通常只有直流的 1~5%，直接看原始值根本看不出心跳。
  *   所以：
  *     ① 用慢速低通（α=0.02）估计 DC 基线
  *     ② 原始值减 DC 得到 AC，再用 α=0.25 低通去掉高频噪声
  *     ③ IR 的 AC 做峰值检测 → 心率
  *     ④ RED/IR 的 AC 与 DC 之比相除得 R 值 → 经验公式算血氧
  *
  *   R 值公式：SpO2 = 110 - 25R
  *   这两个系数是**经验值**，不同手指厚度/贴合度/肤色下偏差能有几个百分点。
  *   要准必须自己标定（同时用商用血氧仪对照，拟合一次线性回归）。
  *   本模块给的是"能显示、趋势对"的结果，不能当医疗设备用。
  *
  * 【为什么轮询而不用中断】
  *   C64 这类模块只引出 VIN/GND/SCL/SDA 四根线，INT 脚没接出来。
  *   好在 50Hz 采样 + 16 深 FIFO，20ms 轮询一次绰绰有余。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_max30100.h"
#include "bsp_common.h"
#include "i2c.h"            /* hi2c3（CubeMX 生成） */

#include <string.h>
#include <math.h>

/* Private define ------------------------------------------------------------*/

/**
  * @brief 采样率，必须与 SPO2_CONFIG 的 SPO2_SR 位一致
  * @note  🔴 改 MAX30100_SPO2_CONFIG_VALUE 时必须同步改这里。
  *        心率换算 = 60 * 采样率 / 平均峰间样本数，采样率错了心率就整体缩放。
  */
#define MAX30100_SAMPLE_RATE_HZ     50U

/**
  * @brief 算法窗口样本数（200 / 50Hz = 4 秒）
  * @note  窗口太短（<100）心率抖动大；太长（>400）换手指后反应迟钝。
  */
#define MAX30100_WINDOW_SAMPLES     200U

/** @brief DC 基线的低通系数。越小跟踪越慢，抗运动伪影越强 */
#define MAX30100_DC_ALPHA           0.02f

/** @brief AC 通路的低通系数。越大保留的脉搏细节越多，但噪声也越多 */
#define MAX30100_AC_ALPHA           0.25f

/** @brief 输出结果的平滑系数，避免两次窗口之间数值跳变 */
#define MAX30100_RESULT_ALPHA       0.25f

/** @brief 峰值判定：AC 从谷底上升多少才算一次心跳 */
#define MAX30100_PEAK_THRESHOLD     30.0f

/**
  * @brief 两次心跳的最小间隔（样本数）
  * @note  15 样本 / 50Hz = 0.3 秒，对应上限 200 BPM。
  *        不设这个限制的话，一个脉搏的毛刺会被算成两次心跳。
  */
#define MAX30100_PEAK_MIN_DIST      15U

/** @brief 血氧经验公式的两个系数：SpO2 = HIGH - LOW * R */
#define MAX30100_SPO2_COEF_HIGH     110.0f
#define MAX30100_SPO2_COEF_LOW      25.0f

/** @brief 有效信号的最低灌注指标（AC/DC）。低于这个值认定手指没贴好 */
#define MAX30100_MIN_PERFUSION      0.005f

/** @brief 每个样本在 FIFO 里占 4 字节：RED_H RED_L IR_H IR_L */
#define MAX30100_BYTES_PER_SAMPLE   4U

/* Private types -------------------------------------------------------------*/

/**
  * @brief 一阶 IIR 低通
  * @note  y = y + alpha * (x - y)，第一次调用直接用输入做初值。
  *
  *        ⚠️ 为什么不复用 `Common_Filter_IIR`（参考代码里那份）：
  *           那个模块还带着卡尔曼滤波等一堆用不上的东西，为一个 4 行公式
  *           引入整包不值得，也违反"避免冗余实现"的约定。
  *           如果以后别的模块（陀螺仪、ADC）也要用，再把它提炼到
  *           `BSP/Framework/` 统一出去，那时才有复用价值。
  */
typedef struct
{
    float   alpha;
    float   state;
    uint8_t started;        /**< 0 = 还没喂过样本 */
} max30100_iir_t;

/** @brief 算法运行状态（单实例，放 .bss 不占任务栈） */
typedef struct
{
    /* ---- 滤波器 ---- */
    max30100_iir_t red_dc;
    max30100_iir_t ir_dc;
    max30100_iir_t red_ac;
    max30100_iir_t ir_ac;

    /* ---- 窗口统计 ---- */
    float    red_dc_sum;        /**< 窗口内 DC 累加，用于求均值 */
    float    ir_dc_sum;
    float    red_ac_sq_sum;     /**< AC 平方累加，用于求 RMS */
    float    ir_ac_sq_sum;

    uint32_t sample_count;      /**< 本窗口已收样本数 */
    uint32_t last_peak_sample;  /**< 上一次心跳时的全局样本序号 */
    uint32_t interval_sum;      /**< 有效峰间隔累加（样本数） */
    uint16_t interval_count;    /**< 有效峰间隔个数 */

    /* ---- 峰值检测 ---- */
    float    ir_prev;           /**< 上一拍的 IR AC 值 */
    float    ir_valley;         /**< 当前这轮的谷底值 */
    uint16_t peak_distance;     /**< 距上次心跳过了多少样本 */
    uint8_t  ir_valid;          /**< 0 = 第一个样本还没进来 */
    uint8_t  rising;            /**< 0 = 下降中，1 = 上升中，2 = 本拍已确认 */

    /* ---- 输出 ---- */
    uint16_t heart_rate;
    float    spo2;
    uint8_t  warmup;            /**< 前几个窗口用来让滤波器收玫，结果丢弃 */
    uint8_t  ready;             /**< 1 = 已经出过有效结果 */
} max30100_algo_t;

/* Private variables ---------------------------------------------------------*/

static max30100_algo_t s_algo;

/* Private functions ---- I2C 基础读写 ---------------------------------------*/

/**
  * @brief  I2C 写单个寄存器
  * @note   用 Mem_Write 而非 Master_Transmit：它内部处理了
  *         "寄存器地址 → 重复起始 → 数据"的时序（同 bsp_touch.c）。
  */
static BSP_Status_t max30100_reg_write(uint8_t reg, uint8_t value)
{
    if (HAL_I2C_Mem_Write(&BSP_MAX30100_I2C_HANDLE,
                          (uint16_t)(BSP_MAX30100_I2C_ADDR << 1U),
                          (uint16_t)reg,
                          I2C_MEMADD_SIZE_8BIT,
                          &value,
                          1U,
                          BSP_MAX30100_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/**
  * @brief  I2C 读单个寄存器
  */
static BSP_Status_t max30100_reg_read(uint8_t reg, uint8_t *value)
{
    if (value == NULL)
    {
        return BSP_ERR_PARAM;
    }

    if (HAL_I2C_Mem_Read(&BSP_MAX30100_I2C_HANDLE,
                         (uint16_t)(BSP_MAX30100_I2C_ADDR << 1U),
                         (uint16_t)reg,
                         I2C_MEMADD_SIZE_8BIT,
                         value,
                         1U,
                         BSP_MAX30100_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/**
  * @brief  I2C 连读多个寄存器（FIFO 读 4 字节倍数靠它）
  */
static BSP_Status_t max30100_reg_read_buf(uint8_t reg, uint8_t *buf, uint16_t len)
{
    if ((buf == NULL) || (len == 0U))
    {
        return BSP_ERR_PARAM;
    }

    if (HAL_I2C_Mem_Read(&BSP_MAX30100_I2C_HANDLE,
                         (uint16_t)(BSP_MAX30100_I2C_ADDR << 1U),
                         (uint16_t)reg,
                         I2C_MEMADD_SIZE_8BIT,
                         buf,
                         len,
                         BSP_MAX30100_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/* Private functions ---- FIFO 与算法 ----------------------------------------*/

/**
  * @brief  FIFO 里现在攒了几个样本
  * @note   写指针和读指针都是 4 位环形，所以差值要 & 0x0F。
  *         溢出时两者可能相等 —— 那种情况下读 0 个，本轮数据丢掉，
  *         但不会越界。调用频率足够高时不会走到这里。
  */
static BSP_Status_t max30100_fifo_count(uint8_t *count)
{
    uint8_t wr = 0U;
    uint8_t rd = 0U;

    if (count == NULL)
    {
        return BSP_ERR_PARAM;
    }

    if ((max30100_reg_read(MAX30100_REG_FIFO_WR_PTR, &wr) != BSP_OK) ||
        (max30100_reg_read(MAX30100_REG_FIFO_RD_PTR, &rd) != BSP_OK))
    {
        return BSP_ERR_HAL;
    }

    *count = (uint8_t)((wr - rd) & 0x0FU);
    return BSP_OK;
}

/** @brief 一阶 IIR 初始化 */
static void max30100_iir_init(max30100_iir_t *f, float alpha)
{
    f->alpha   = alpha;
    f->state   = 0.0f;
    f->started = 0U;
}

/** @brief 一阶 IIR 迭代。第一个样本直接当初值，避免开机从 0 慢慢爬 */
static float max30100_iir_update(max30100_iir_t *f, float input)
{
    if (f->started == 0U)
    {
        f->state   = input;
        f->started = 1U;
        return input;
    }

    f->state += f->alpha * (input - f->state);
    return f->state;
}

/**
  * @brief  峰值检测：IR 的 AC 通路每确认一次心跳，记录峰间隔
  * @note   判定用的是"斜率由负转正 + 幅度够 + 间距够"三个条件，
  *         不是简单的阈值比较。只比阈值的话，基线漂移会把整段
  *         顶过门槛，一次心跳被数成好几十次。
  */
static void max30100_detect_peak(float ir_ac)
{
    if (s_algo.ir_valid == 0U)
    {
        /* 第一个样本：只记录，没法判断趋势 */
        s_algo.ir_valley  = ir_ac;
        s_algo.rising     = 0U;
        s_algo.ir_prev    = ir_ac;
        s_algo.ir_valid   = 1U;
        return;
    }

    if (ir_ac <= s_algo.ir_prev)
    {
        /* 还在下降：更新谷底 */
        if (ir_ac < s_algo.ir_valley)
        {
            s_algo.ir_valley = ir_ac;
        }
        s_algo.rising = 0U;
    }
    else
    {
        /* 开始上升 */
        if (s_algo.rising == 0U)
        {
            /* 刚从下降到上升的拐点，就是上一拍的谷底 */
            s_algo.ir_valley = s_algo.ir_prev;
            s_algo.rising    = 1U;
        }

        if ((s_algo.rising == 1U) &&
            ((ir_ac - s_algo.ir_valley) >= MAX30100_PEAK_THRESHOLD) &&
            (s_algo.peak_distance >= MAX30100_PEAK_MIN_DIST))
        {
            /* 幅度和间距都够了，确认一次心跳 */
            s_algo.rising = 2U;      /* 标记本拍已计数，防止继续上升时重复算 */

            if (s_algo.last_peak_sample != 0U)
            {
                uint32_t interval = s_algo.sample_count - s_algo.last_peak_sample;

                /* 正常成人 30~200 BPM 对应 0.3~2 秒；
                 * interval 上限取 2 秒（100 样本），超出说明中间漏拍，不参与平均 */
                if ((interval >= MAX30100_PEAK_MIN_DIST) &&
                    (interval <= (MAX30100_SAMPLE_RATE_HZ * 2U)))
                {
                    s_algo.interval_sum += interval;
                    s_algo.interval_count++;
                }
            }

            s_algo.last_peak_sample = s_algo.sample_count;
            s_algo.peak_distance    = 0U;
        }
    }

    s_algo.ir_prev = ir_ac;
}

/**
  * @brief  窗口满时结算心率与血氧
  * @note   为什么会攒满 200 个样本再算：单个样本的信噪比太差，
  *         用整窗的 DC 均值和 AC 均方根，能把运动伪影平掉一部分。
  */
static void max30100_finish_window(void)
{
    float dc_red;
    float dc_ir;
    float ac_red;
    float ac_ir;

    dc_red = s_algo.red_dc_sum / (float)MAX30100_WINDOW_SAMPLES;
    dc_ir  = s_algo.ir_dc_sum  / (float)MAX30100_WINDOW_SAMPLES;
    ac_red = sqrtf(s_algo.red_ac_sq_sum / (float)MAX30100_WINDOW_SAMPLES);
    ac_ir  = sqrtf(s_algo.ir_ac_sq_sum  / (float)MAX30100_WINDOW_SAMPLES);

    if (s_algo.warmup > 0U)
    {
        s_algo.warmup--;
    }

    /* 三个前置条件都满足才更新结果，否则宁可保持上一次的显示值 */
    if ((s_algo.warmup == 0U) &&
        (dc_red > 1.0f) && (dc_ir > 1.0f) &&
        ((ac_ir / dc_ir) > MAX30100_MIN_PERFUSION) &&
        (s_algo.interval_count >= 1U))
    {
        float r;
        float spo2_new;
        float hr_new;

        /* R 值 = (AC/DAC)_red / (AC/DC)_ir，正常范围 0.5~3 */
        r = (ac_red / dc_red) / (ac_ir / dc_ir);
        if (r < 0.0f) { r = 0.0f; }
        if (r > 4.0f) { r = 4.0f; }

        spo2_new = MAX30100_SPO2_COEF_HIGH - (MAX30100_SPO2_COEF_LOW * r);
        if (spo2_new > 100.0f) { spo2_new = 100.0f; }
        if (spo2_new < 0.0f)   { spo2_new = 0.0f; }

        /* 心率用"平均峰间隔"算，不用"窗口内峰数 × 窗口时长"：
         * 后者在窗口边界上会丢半个周期，结果只能在 90/135 这种档位上跳。 */
        hr_new = 60.0f * (float)MAX30100_SAMPLE_RATE_HZ *
                 (float)s_algo.interval_count /
                 (float)s_algo.interval_sum;

        if (hr_new < 30.0f)  { hr_new = 30.0f; }
        if (hr_new > 220.0f) { hr_new = 220.0f; }

        /* 第一次出结果直接赋值，之后做平滑，避免界面数字跳 */
        if (s_algo.ready != 0U)
        {
            s_algo.spo2       += MAX30100_RESULT_ALPHA * (spo2_new - s_algo.spo2);
            s_algo.heart_rate  = (uint16_t)((float)s_algo.heart_rate +
                                  (MAX30100_RESULT_ALPHA *
                                   (hr_new - (float)s_algo.heart_rate)));
        }
        else
        {
            s_algo.spo2       = spo2_new;
            s_algo.heart_rate = (uint16_t)hr_new;
            s_algo.ready      = 1U;
        }
    }

    /* 只清统计量，不清滤波器状态 —— 低通还要靠它继续跟踪基线 */
    s_algo.red_dc_sum      = 0.0f;
    s_algo.ir_dc_sum       = 0.0f;
    s_algo.red_ac_sq_sum   = 0.0f;
    s_algo.ir_ac_sq_sum    = 0.0f;
    s_algo.sample_count    = 0U;
    s_algo.interval_sum    = 0U;
    s_algo.interval_count  = 0U;
    s_algo.last_peak_sample = 0U;
}

/* Exported functions --------------------------------------------------------*/

void BSP_Max30100_ResetAlgorithm(void)
{
    (void)memset(&s_algo, 0, sizeof(s_algo));

    /* 第一个窗口把滤波器爬升期耗掉，结果整窗丢弃。
     * 不这么做的话，开机第一个窗口的 DC 还是从 0 爬上来的，
     * 算出的 R 值离谱，会把结果拉到 100% 血氧。 */
    s_algo.warmup = 1U;

    max30100_iir_init(&s_algo.red_dc, MAX30100_DC_ALPHA);
    max30100_iir_init(&s_algo.ir_dc,  MAX30100_DC_ALPHA);
    max30100_iir_init(&s_algo.red_ac, MAX30100_AC_ALPHA);
    max30100_iir_init(&s_algo.ir_ac,  MAX30100_AC_ALPHA);
}

BSP_Status_t BSP_Max30100_Init(void)
{
    uint8_t id = 0U;

    /* ---- ① 确认器件在线且型号对 ---- */
    if (max30100_reg_read(MAX30100_REG_PART_ID, &id) != BSP_OK)
    {
        BSP_LOG("MAX30100: I2C no response at 0x%02X", (unsigned)BSP_MAX30100_I2C_ADDR);
        return BSP_ERR_HAL;
    }

    if (id != BSP_MAX30100_PART_ID)
    {
        /* 读到 0x15 说明是 MAX30102（寄存器不兼容，本驱动不能用） */
        BSP_LOG("MAX30100: PART_ID = 0x%02X, expect 0x%02X",
                (unsigned)id, (unsigned)BSP_MAX30100_PART_ID);
        return BSP_ERR_ID;
    }

    /* ---- ② 进入 SpO2 模式（含 RED + IR 双 LED） ---- */
    if (max30100_reg_write(MAX30100_REG_MODE_CONFIG, MAX30100_MODE_SPO2) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* ---- ③ 采样率 50Hz、16 bit 分辨率 ---- */
    if (max30100_reg_write(MAX30100_REG_SPO2_CONFIG, MAX30100_SPO2_CONFIG_VALUE) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* ---- ④ LED 电流 ---- */
    if (max30100_reg_write(MAX30100_REG_LED_CONFIG, MAX30100_LED_CONFIG_VALUE) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* ---- ⑤ 清 FIFO 三指针 ----
     * 🔴 三个都要清。只清两个的话，芯片认为 FIFO 里还有残留数据，
     *    第一次读会拿到上一次掉电前的旧样本，心率直接算飞。 */
    if (max30100_reg_write(MAX30100_REG_FIFO_WR_PTR, 0x00U) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }
    if (max30100_reg_write(MAX30100_REG_OVF_COUNTER, 0x00U) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }
    if (max30100_reg_write(MAX30100_REG_FIFO_RD_PTR, 0x00U) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    BSP_Max30100_ResetAlgorithm();

    BSP_LOG("MAX30100: init ok (PART_ID 0x%02X, %u Hz, LED 0x%02X)",
            (unsigned)id,
            (unsigned)MAX30100_SAMPLE_RATE_HZ,
            (unsigned)MAX30100_LED_CONFIG_VALUE);

    return BSP_OK;
}

BSP_Status_t BSP_Max30100_ReadRaw(uint16_t *red, uint16_t *ir,
                                  uint8_t max_num, uint8_t *count)
{
    uint8_t buf[MAX30100_BYTES_PER_SAMPLE * MAX30100_FIFO_DEPTH];
    uint8_t n = 0U;
    uint8_t i;

    if ((red == NULL) || (ir == NULL) || (count == NULL) || (max_num == 0U))
    {
        return BSP_ERR_PARAM;
    }

    *count = 0U;

    if (max30100_fifo_count(&n) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    if (n > max_num)
    {
        n = max_num;
    }

    if (n == 0U)
    {
        return BSP_OK;      /* 还没攒够，不算错误 */
    }

    if (max30100_reg_read_buf(MAX30100_REG_FIFO_DATA, buf,
                              (uint16_t)(n * MAX30100_BYTES_PER_SAMPLE)) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* 解包：每样本 4 字节，**大端**（高字节在前）。
     * 这一点容易搞反 —— 小端解出来的波形是乱的，但看上去"有数据"，
     * 排查时会误以为算法有问题。 */
    for (i = 0U; i < n; i++)
    {
        const uint8_t *p = &buf[i * MAX30100_BYTES_PER_SAMPLE];

        red[i] = (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
        ir[i]  = (uint16_t)(((uint16_t)p[2] << 8) | p[3]);
    }

    *count = n;
    return BSP_OK;
}

void BSP_Max30100_Process(uint16_t red, uint16_t ir)
{
    float red_dc;
    float ir_dc;
    float red_ac;
    float ir_ac;

    /* ① 先估 DC 基线（慢速低通），再减掉得到 AC */
    red_dc = max30100_iir_update(&s_algo.red_dc, (float)red);
    ir_dc  = max30100_iir_update(&s_algo.ir_dc,  (float)ir);

    /* ② AC 再过一道低通压掉高频噪声 */
    red_ac = max30100_iir_update(&s_algo.red_ac, (float)red - red_dc);
    ir_ac  = max30100_iir_update(&s_algo.ir_ac,  (float)ir - ir_dc);

    s_algo.sample_count++;
    s_algo.peak_distance++;

    /* ③ 累加统计量，供窗口结算用 */
    s_algo.red_dc_sum    += red_dc;
    s_algo.ir_dc_sum     += ir_dc;
    s_algo.red_ac_sq_sum += red_ac * red_ac;
    s_algo.ir_ac_sq_sum  += ir_ac * ir_ac;

    /* ④ 峰值检测（走 IR 通道 —— 红外受血氧饱和度影响最小，峰值最干净） */
    max30100_detect_peak(ir_ac);

    /* ⑤ 窗口满了就结算 */
    if (s_algo.sample_count >= MAX30100_WINDOW_SAMPLES)
    {
        max30100_finish_window();
    }
}

BSP_Status_t BSP_Max30100_Poll(uint8_t *count)
{
    uint16_t red[MAX30100_FIFO_DEPTH];
    uint16_t ir[MAX30100_FIFO_DEPTH];
    uint8_t  n = 0U;
    uint8_t  i;

    if (count != NULL)
    {
        *count = 0U;
    }

    if (BSP_Max30100_ReadRaw(red, ir, MAX30100_FIFO_DEPTH, &n) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    for (i = 0U; i < n; i++)
    {
        BSP_Max30100_Process(red[i], ir[i]);
    }

    if (count != NULL)
    {
        *count = n;
    }

    return BSP_OK;
}

void BSP_Max30100_GetVital(BSP_Max30100_Vital_t *vital)
{
    if (vital == NULL)
    {
        return;
    }

    if (s_algo.ready != 0U)
    {
        vital->heart_rate = s_algo.heart_rate;
        vital->spo2       = s_algo.spo2;
        vital->valid      = 1U;
    }
    else
    {
        vital->heart_rate = 0U;
        vital->spo2       = 0.0f;
        vital->valid      = 0U;
    }
}

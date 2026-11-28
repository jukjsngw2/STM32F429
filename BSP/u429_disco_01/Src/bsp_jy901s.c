/**
  ******************************************************************************
  * @file    bsp_jy901s.c
  * @brief   JY901S 姿态模块：单字节中断收帧 + 校验 + 原始值缓存
  ******************************************************************************
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_jy901s.h"
#include "usart.h"          /* huart5（CubeMX 生成） */

/* Private define ------------------------------------------------------------*/

/** @brief 三轴顺序固定为 x / y / z，便于下面的循环 */
#define JY_AXIS_NUM     3U

/** @brief 各类型的满量程（raw ±32767 对应 ±range） */
#define JY_ACC_RANGE    16.0f
#define JY_GYRO_RANGE   2000.0f
#define JY_ANGLE_RANGE  180.0f

/* Private variables ---------------------------------------------------------*/

/**
  * @brief 接收与解析状态（只在中断里改）
  * @note  s_rx_byte 由 HAL 直接写入，必须是 volatile；
  *        s_idx / s_frame 也只在中断上下文访问，但加上 volatile 不亏。
  */
static uint8_t s_rx_byte;
static uint8_t s_frame[BSP_JY901S_FRAME_LEN];
static uint8_t s_idx;

/**
  * @brief 中断写、任务读的原始值
  * @note  🔴 存 int16 而不是 float：中断里做浮点换算要动用 FPU + 除法，
  *        而中断每 87µs 就来一次。换算挪到 BSP_JY901S_Get() 里做。
  */
static volatile int16_t s_acc[JY_AXIS_NUM];
static volatile int16_t s_gyro[JY_AXIS_NUM];
static volatile int16_t s_angle[JY_AXIS_NUM];
static volatile int16_t s_mag[JY_AXIS_NUM];
static volatile int16_t s_temp_raw;
static volatile uint8_t s_valid;

static volatile uint32_t s_frames;
static volatile uint32_t s_bad_sum;
static volatile uint32_t s_rx_error;

/* Private functions ---------------------------------------------------------*/

/** @brief 小端拼 int16 */
static int16_t jy_read_i16(const uint8_t *p)
{
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/** @brief 解析一帧（已在中断上下文，校验通过才进来） */
static void jy_handle_frame(void)
{
    int16_t x = jy_read_i16(&s_frame[2]);
    int16_t y = jy_read_i16(&s_frame[4]);
    int16_t z = jy_read_i16(&s_frame[6]);

    switch (s_frame[1])
    {
    case BSP_JY901S_TYPE_ACC:
        s_acc[0] = x;
        s_acc[1] = y;
        s_acc[2] = z;
        /* 温度搭在 0x51 帧的 t 字段里，单位 0.01 ℃ */
        s_temp_raw = jy_read_i16(&s_frame[8]);
        s_valid |= BSP_JY901S_HAS_ACC;
        break;

    case BSP_JY901S_TYPE_GYRO:
        s_gyro[0] = x;
        s_gyro[1] = y;
        s_gyro[2] = z;
        s_valid |= BSP_JY901S_HAS_GYRO;
        break;

    case BSP_JY901S_TYPE_ANGLE:
        s_angle[0] = x;
        s_angle[1] = y;
        s_angle[2] = z;
        s_valid |= BSP_JY901S_HAS_ANGLE;
        break;

    case BSP_JY901S_TYPE_MAG:
        s_mag[0] = x;
        s_mag[1] = y;
        s_mag[2] = z;
        s_valid |= BSP_JY901S_HAS_MAG;
        break;

    default:
        /* 0x55/0x56/0x57 等（气压、四元数、GPS）本模块不用，静默丢弃 */
        break;
    }

    s_frames++;
}

/** @brief 中断里逐字节推动状态机 */
static void jy_parse_byte(uint8_t b)
{
    uint8_t sum = 0U;
    uint8_t i;

    if (s_idx == 0U)
    {
        /* 只在帧头位置对齐。噪声期间收到的字节直接丢，不计数 —— 
         * 空闲线上偶发干扰很常见，统计它没有意义。 */
        if (b == BSP_JY901S_HEADER)
        {
            s_frame[0] = b;
            s_idx = 1U;
        }
        return;
    }

    s_frame[s_idx++] = b;

    if (s_idx < BSP_JY901S_FRAME_LEN)
    {
        return;
    }

    s_idx = 0U;

    for (i = 0U; i < (BSP_JY901S_FRAME_LEN - 1U); i++)
    {
        sum = (uint8_t)(sum + s_frame[i]);
    }

    if (sum == s_frame[BSP_JY901S_FRAME_LEN - 1U])
    {
        jy_handle_frame();
    }
    else
    {
        /* 校验失败通常是丢了一个字节，导致整个窗口错位。
         * 这里不尝试重新同步 —— 11 字节的帧很短，等下一帧自然对齐即可。 */
        s_bad_sum++;
    }
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_JY901S_Init(void)
{
    s_idx = 0U;

    /* 🔴 先确认 NVIC 里 UART5 是开着的。
     *    CubeMX 默认只生成串口外设初始化，**不会自动使能它的全局中断**；
     *    那样 HAL_UART_Receive_IT() 照样返回 HAL_OK，RXNEIE 也照样置位，
     *    但中断永远进不来 —— 现象和"模块没接"一模一样，能白查半小时接线。
     *    与其让它静默失败，不如在这里直接拦住并说清楚。 */
    if ((NVIC->ISER[(uint32_t)UART5_IRQn >> 5U] &
         (1UL << ((uint32_t)UART5_IRQn & 0x1FUL))) == 0UL)
    {
        BSP_LOG("JY901S: UART5 NVIC is NOT enabled");
        BSP_LOG("JY901S: -> CubeMX: NVIC tab, tick 'UART5 global interrupt'");
        return BSP_ERR_HAL;
    }

    if (HAL_UART_Receive_IT(&BSP_JY901S_UART_HANDLE, &s_rx_byte, 1U) != HAL_OK)
    {
        BSP_LOG("JY901S: start RX IT failed");
        return BSP_ERR_HAL;
    }

    /* 打实际波特率，不要写死：CubeMX 里改过速率后，写死的字符串会误导排障 */
    BSP_LOG("JY901S: RX started (%lu, 11-byte frames)",
            (unsigned long)BSP_JY901S_UART_HANDLE.Init.BaudRate);
    return BSP_OK;
}

void BSP_JY901S_Get(BSP_JY901S_Data_t *out)
{
    uint8_t i;

    if (out == NULL)
    {
        return;
    }

    for (i = 0U; i < JY_AXIS_NUM; i++)
    {
        out->acc_g[i]    = ((float)s_acc[i]   / 32768.0f) * JY_ACC_RANGE;
        out->gyro_dps[i] = ((float)s_gyro[i]  / 32768.0f) * JY_GYRO_RANGE;
        out->angle_deg[i] = ((float)s_angle[i] / 32768.0f) * JY_ANGLE_RANGE;
        out->mag_lsb[i]  = (float)s_mag[i];
    }

    out->temperature = (float)s_temp_raw / 100.0f;
    out->valid       = s_valid;
}

void BSP_JY901S_GetStat(BSP_JY901S_Stat_t *out)
{
    if (out == NULL)
    {
        return;
    }

    out->frames   = s_frames;
    out->bad_sum  = s_bad_sum;
    out->rx_error = s_rx_error;
}

void BSP_JY901S_Reset(void)
{
    s_frames    = 0U;
    s_bad_sum   = 0U;
    s_rx_error  = 0U;
    s_valid     = 0U;
    s_temp_raw  = 0;
}

/* Exported functions ---- 全局串口回调（必须按 Instance 分派） -------------- */

/**
  * @brief  单字节接收完成
  * @note   🔴 这里是全局符号，所有开了中断接收的串口都会进来。
  *         新增串口时必须在本函数里加一层 `else if (huart->Instance == USARTx)`，
  *         不要另外定义同名函数（链接会报 multiple definition）。
  */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance != UART5)
    {
        return;
    }

    jy_parse_byte(s_rx_byte);

    /* 重新挂上下一字节。HAL 的单字节 IT 模式每收一个字节都要重挂一次，
     * 挂失败（极少见）就意味着接收链断了，只能靠 Init 重来，所以记账。 */
    if (HAL_UART_Receive_IT(&BSP_JY901S_UART_HANDLE, &s_rx_byte, 1U) != HAL_OK)
    {
        s_rx_error++;
    }
}

/**
  * @brief  串口错误（溢出 / 帧错 / 噪声）
  * @note   🔴 溢出时 HAL 会把接收状态机置回 READY 并停止接收，不重新挂上
  *         就永远收不到下一个字节了。现象是"跑一段时间后数据突然不动"。
  */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance != UART5)
    {
        return;
    }

    s_rx_error++;
    s_idx = 0U;                 /* 丢弃半帧，从帧头重新对齐 */

    (void)HAL_UART_Receive_IT(&BSP_JY901S_UART_HANDLE, &s_rx_byte, 1U);
}

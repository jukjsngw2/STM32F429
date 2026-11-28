/**
  ******************************************************************************
  * @file    bsp_jy901s.h
  * @brief   JY901S 姿态模块（UART5，9600，11 字节定长帧）
  ******************************************************************************
  * @attention 本文件属 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  *
  * 【协议：11 字节定长帧，无转义】
  *   0x55 | type | xL xH | yL yH | zL zH | tL tH | sum
  *
  *   · 多字节字段统一**小端**（低字节在前）
  *   · sum = 前 10 字节累加的低 8 位
  *   · type 决定量程，同一个三轴结构被复用成四种物理量：
  *       0x51 加速度  ±16 g      （t 字段是温度，单位 0.01 ℃）
  *       0x52 角速度  ±2000 dps
  *       0x53 角度    ±180 °
  *       0x54 磁场    （未换算，原样输出 LSB）
  *   · 换算统一是 `raw / 32768 * 量程`
  *
  * 【为什么中断里只存 int16，不存 float】
  *   115200 下每 87µs 就有一个字节中断，换算一次要动用 FPU + 除法。
  *   中断里只做"校验 + 存 3 个 int16"（几条指令），把换算推迟到读的时候 ——
  *   读一次的频率比中断低两个数量级，这点开销随便花。
  *
  * 【与其它串口的冲突】
  *   本文件占用了全局回调 `HAL_UART_RxCpltCallback` 和 `HAL_UART_ErrorCallback`。
  *   🔴 **以后任何串口要开中断接收，都必须在这两个函数里按 `huart->Instance` 分派**，
  *      不能再各自定义一个 —— 全局符号只能有一份，后来的会链接失败。
  *      （USART1 是 printf 的 VCP，只发不收，目前不冲突。）
  ******************************************************************************
  */

#ifndef __BSP_JY901S_H
#define __BSP_JY901S_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/** @brief 串口句柄（CubeMX 生成在 usart.c，PC12=TX / PD2=RX，9600 8N1）
  * @note  波特率以 `usart.c` 里 `huart5.Init.BaudRate` 为准，不要在驱动里写死：
  *        模块出厂 9600，改固件比改模块省事。 */
#define BSP_JY901S_UART_HANDLE      huart5

/** @brief 帧头 */
#define BSP_JY901S_HEADER           0x55U

/** @brief 帧长（含帧头与校验） */
#define BSP_JY901S_FRAME_LEN        11U

/** @brief 数据类型 */
#define BSP_JY901S_TYPE_ACC         0x51U
#define BSP_JY901S_TYPE_GYRO        0x52U
#define BSP_JY901S_TYPE_ANGLE       0x53U
#define BSP_JY901S_TYPE_MAG         0x54U

/* Exported types ------------------------------------------------------------*/

/** @brief 哪几类数据已经收到过（位掩码，对应 data.valid） */
#define BSP_JY901S_HAS_ACC          (1U << 0)
#define BSP_JY901S_HAS_GYRO         (1U << 1)
#define BSP_JY901S_HAS_ANGLE        (1U << 2)
#define BSP_JY901S_HAS_MAG          (1U << 3)

/** @brief 一次完整快照（已经换算成物理单位） */
typedef struct
{
    float   acc_g[3];       /**< 加速度，单位 g（1g ≈ 9.8 m/s²） */
    float   gyro_dps[3];    /**< 角速度，单位 °/s */
    float   angle_deg[3];   /**< 姿态角 roll/pitch/yaw，单位 ° */
    float   mag_lsb[3];     /**< 磁场，未标定，只能用来看变化趋势 */
    float   temperature;    /**< 芯片温度，℃（随 0x51 帧更新） */
    uint8_t valid;          /**< BSP_JY901S_HAS_xxx 的位或 */
} BSP_JY901S_Data_t;

/** @brief 通信质量统计 */
typedef struct
{
    uint32_t frames;        /**< 校验通过的帧数（含四种类型） */
    uint32_t bad_sum;       /**< 校验失败的帧数 */
    uint32_t rx_error;      /**< 串口错误（溢出/帧错/重新挂接收失败）次数 */
} BSP_JY901S_Stat_t;

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  启动接收（挂上单字节中断）
  * @retval BSP_OK / BSP_ERR_HAL
  * @note   只需调一次。调用后中断自己转，不占 CPU。
  *         ⚠️ 重复调用是安全的，可用于"接收链断了"之后重新挂上。
  */
BSP_Status_t BSP_JY901S_Init(void);

/**
  * @brief  取一份最新快照
  * @param  out 输出，不可为 NULL
  * @note   🔴 三个轴是逐个读的，如果正好在这中间来了新帧，会读到
  *         "x 是新值、y 是旧值"的混合。对姿态数据来说这个误差只有一帧
  *         （10~100ms 内变化极小），不值得为它加临界区。
  *         要判断"某类数据到底有没有来过"，看 `out->valid`。
  */
void BSP_JY901S_Get(BSP_JY901S_Data_t *out);

/**
  * @brief  取通信质量统计
  * @param  out 输出，不可为 NULL
  * @note   排障用：`frames == 0` 说明一帧都没收对（接线/波特率/模块没上电）；
  *         `bad_sum` 持续增长说明有丢字节（线太长、干扰、波特率偏差）。
  */
void BSP_JY901S_GetStat(BSP_JY901S_Stat_t *out);

/**
  * @brief  清零统计与已收到的标记（重新测量前调）
  */
void BSP_JY901S_Reset(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_JY901S_H */

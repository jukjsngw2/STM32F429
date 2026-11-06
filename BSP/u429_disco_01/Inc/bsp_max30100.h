/**
  ******************************************************************************
  * @file    bsp_max30100.h
  * @brief   心率血氧传感器 MAX30100 板级驱动（I2C3，7 位地址 0x57）
  ******************************************************************************
  * @attention 本文件属 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  *
  * 【为什么直接放在板级 BSP，不建 BSP/Components/max30100/】
  *   判据是"换板要不要改"：
  *     · STMPE811（bsp_touch.c）同样是 I2C 器件，也是直接写在板级，
  *       因为它的初始化序列和本板供电/上拉绑在一起；
  *     · 只有 sd_spi（1000 行协议）进了 Components，因为它与引脚完全无关。
  *   MAX30100 属于前者：寄存器少、初始化短、算法与采样率绑定。
  *   强行拆两层只会多两个文件、多一层转发，没有可移植性收益。
  *
  * 【I2C3 上的邻居】
  *   PA8 = SCL，PC9 = SDA，100 kHz。同总线还有：
  *     AT24C64   0x50
  *     AHT20     0x38
  *     BMP280    0x76 或 0x77
  *     MAX30100  0x57  ← 本文件
  *   四个地址不冲突。全总线共用上拉，若杜邦线较长导致 NAK，
  *   先把 I2C3 的 ClockSpeed 降到 50 kHz。
  *
  * 【算法为什么放在这里】
  *   心率/血氧不是"读个寄存器就完事"，需要按固定采样率喂样本、
  *   维护滤波器状态和峰值检测。把这套状态机放在任务里会让任务
  *   体膨胀且无法复用；放在 BSP 里，上层只需周期性调
  *   `BSP_Max30100_Poll()` 然后读结果。
  ******************************************************************************
  */

#ifndef __BSP_MAX30100_H
#define __BSP_MAX30100_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported types ------------------------------------------------------------*/

/**
  * @brief  心率与血氧结果
  * @note   `valid == 0` 时 heart_rate / spo2 不可信，别往界面上画。
  *         算法需要累积约 4 秒样本才会给出第一次结果。
  */
typedef struct
{
    uint16_t heart_rate;    /**< 心率 BPM，30~220；未稳定时为 0 */
    float    spo2;          /**< 血氧饱和度 0~100 %；未稳定时为 0 */
    uint8_t  valid;         /**< 1 = 已稳定，可以显示 */
} BSP_Max30100_Vital_t;

/* Exported constants --------------------------------------------------------*/

/**
  * @brief 7 位器件地址（MAX30100 固定值，没有地址选择脚）
  * @note  ⚠️ 不少教程写 `0xAE`，那是**含读写位的 8 位写法**。
  *        HAL 的 `HAL_I2C_Mem_Read/Write` 要 7 位地址，传 0xAE 必然失败。
  */
#define BSP_MAX30100_I2C_ADDR           0x57U

/** @brief I2C 句柄（CubeMX 生成在 i2c.c） */
#define BSP_MAX30100_I2C_HANDLE         hi2c3

/** @brief 单次 I2C 传输超时（ms）。100kHz 下读 16 样本 64 字节约 6ms，给 50ms 够宽 */
#define BSP_MAX30100_I2C_TIMEOUT_MS     50U

/** @brief 器件 ID 期望值（读 0xFF 得到） */
#define BSP_MAX30100_PART_ID            0x11U

/* -------- 寄存器地址 ------------------------------------------------------- */

#define MAX30100_REG_INTERRUPT_STATUS   0x00U   /**< 中断状态，读清 */
#define MAX30100_REG_INTERRUPT_ENABLE   0x01U   /**< 中断使能 */
#define MAX30100_REG_FIFO_WR_PTR        0x02U   /**< FIFO 写指针（0~15） */
#define MAX30100_REG_OVF_COUNTER        0x03U   /**< FIFO 溢出计数 */
#define MAX30100_REG_FIFO_RD_PTR        0x04U   /**< FIFO 读指针（0~15） */
#define MAX30100_REG_FIFO_DATA          0x05U   /**< FIFO 数据，每样本 4 字节 */
#define MAX30100_REG_MODE_CONFIG        0x06U   /**< 模式配置 */
#define MAX30100_REG_SPO2_CONFIG        0x07U   /**< 采样率与脉宽 */
#define MAX30100_REG_LED_CONFIG         0x09U   /**< LED 电流（高 4 位 RED，低 4 位 IR） */
#define MAX30100_REG_TEMP_INTEGER       0x1FU   /**< 温度整数部分（摄氏度） */
#define MAX30100_REG_TEMP_FRACTION      0x20U   /**< 温度小数部分（0.0625 ℃/LSB） */
#define MAX30100_REG_REV_ID             0xFEU   /**< 版本号 */
#define MAX30100_REG_PART_ID            0xFFU   /**< 器件 ID，应为 0x11 */

/* -------- 配置取值 --------------------------------------------------------- */

/**
  * @brief MODE_CONFIG = 0x03 → MODE[2:0] = 011（SpO2 模式），SHDN = 0（正常工作）
  *
  * @note  🔴 参考代码（`BSP/bsp_max30100.c` 那份）写的是 `0x0B`，注释说
  *        "SpO2 模式，开启温度测量功能"，但按数据手册拆开看：
  *          0x0B = 0000_1011
  *            [2:0] MODE    = 011  SpO2 ✅
  *            [3]   SHDN    = 1    ← **进 shutdown，芯片停止采样**
  *            [6]   TEMP_EN = 0    ← 温度测量根本没开
  *        两处都对不上：既没开温度，又把芯片关了。
  *        这里改成 0x03（SpO2、不关机）。若确实要读片上温度，
  *        应写 `0x43`（TEMP_EN 在 bit6，不是 bit3）。
  */
#define MAX30100_MODE_SPO2              0x03U

/**
  * @brief SPO2_CONFIG = 0x43
  * @note  [7:5] SPO2_ADC_RGE = 010（4096 nA 满量程）
  *        [4:2] SPO2_SR      = 000（50 Hz 采样）
  *        [1:0] LED_PW       = 11 （1600 µs，16 bit 分辨率）
  *        采样率直接决定算法里的时间换算，改这里必须同步改
  *        `MAX30100_SAMPLE_RATE_HZ`（在 .c 里）。
  */
#define MAX30100_SPO2_CONFIG_VALUE      0x43U

/**
  * @brief LED_CONFIG = 0x33 → RED_PA = 3，IR_PA = 3（各 1.5 mA，步进 0.5 mA）
  * @note  手指贴合时 1.5 mA 通常够；读数偏小（DC < 5000）再往上加，
  *        但超过 0x77（各 5.5 mA）容易在薄手指上饱和。
  */
#define MAX30100_LED_CONFIG_VALUE       0x33U

/** @brief FIFO 深度（指针是 4 位，所以 16 个样本） */
#define MAX30100_FIFO_DEPTH             16U

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化 MAX30100
  * @retval BSP_OK          器件 ID 匹配且配置写入成功
  * @retval BSP_ERR_ID      PART_ID 不是 0x11（不是 MAX30100，或没接上）
  * @retval BSP_ERR_HAL     I2C 传输失败（地址错、总线被占、无上拉）
  *
  * @note   流程：查 ID → 设 SpO2 模式 → 配采样率 → 配 LED 电流
  *         → 清 FIFO 三指针 → 复位算法状态。
  *         ⚠️ 本函数**不启用中断**，采用任务侧轮询 FIFO，
  *            避免 INT 引脚在本板上没有引出（C64 模块只出了 4 根线）。
  */
BSP_Status_t BSP_Max30100_Init(void);

/**
  * @brief  从 FIFO 取出已有的全部样本，逐个送进算法
  * @param  count 输出本次处理了几个样本，可为 NULL
  * @retval BSP_OK       读取成功（count 可能为 0，说明还没攒够样本）
  * @retval BSP_ERR_HAL  I2C 失败
  *
  * @note   🔴 这是上层唯一需要周期性调用的函数。建议每 10~20ms 一次：
  *        50Hz 采样下 20ms 产生 1 个样本，留出余量不会溢出（深度 16）。
  *        调用频率过低会溢出 FIFO，表现为算法输入丢点、心率跳变。
  *
  *         内部完成"读指针差 → 读 FIFO → 大端解包 → 喂算法"，
  *         上层不需要关心样本缓冲区。
  */
BSP_Status_t BSP_Max30100_Poll(uint8_t *count);

/**
  * @brief  读一批原始样本（不送算法，调试用）
  * @param  red     红光原始值缓冲，长度 ≥ max_num
  * @param  ir      红外原始值缓冲，长度 ≥ max_num
  * @param  max_num 最多读几个，上限 MAX30100_FIFO_DEPTH
  * @param  count   输出实际读到的个数
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL
  */
BSP_Status_t BSP_Max30100_ReadRaw(uint16_t *red, uint16_t *ir,
                                  uint8_t max_num, uint8_t *count);

/**
  * @brief  手动送一个样本进算法（一般不用，除非自己管理 FIFO 节奏）
  * @note   必须严格按 50 Hz 调用，否则心率换算会整体偏移。
  */
void BSP_Max30100_Process(uint16_t red, uint16_t ir);

/**
  * @brief  取心率血氧结果
  * @param  vital 输出，不可为 NULL
  * @note   算法约需 4 秒样本累积，之前 valid 为 0。
  *         手指拿开后会一直保持最后一次 valid 结果 —— 上层若要检测
  *         "手指是否还在"，看原始 DC 值（ReadRaw）而不是 valid。
  */
void BSP_Max30100_GetVital(BSP_Max30100_Vital_t *vital);

/**
  * @brief  清空算法内部状态
  * @note   换人测量、或长时间无有效信号后重新开始时调用。
  *         `BSP_Max30100_Init()` 内部已经调过一次。
  */
void BSP_Max30100_ResetAlgorithm(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_MAX30100_H */

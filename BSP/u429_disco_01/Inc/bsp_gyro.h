/**
  ******************************************************************************
  * @file    bsp_gyro.h
  * @brief   板载陀螺仪 L3GD20 的板级接口（绑定 SPI5 与 PC1 片选）。
  ******************************************************************************
  *
  * 【为什么分两层】Components/l3gd20/ 只管寄存器（不知道引脚，换板也能用）；
  *   本层只管"接到哪"（CS/SPI/时钟），把前者喂进去。换板只改本层，
  *   换芯片只改 Components。
  *
  * 【硬件】L3GD20，WHO_AM_I=0xD4（E01 板是 I3G4250D，为 0xD3）。
  *   SPI5：CS=PC1，SCK=PF7，MISO=PF8，MOSI=PF9，INT1=PA1，INT2=PA2。
  *
  *   ⚠️ 板上**只有陀螺仪，没有加速度计**，姿态解算只能靠角速度积分，会缓慢
  *      漂移。P1 后期外接 MPU6050 才能融合。
  ******************************************************************************
  */

#ifndef __BSP_GYRO_H
#define __BSP_GYRO_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/** @brief L3GD20 的 WHO_AM_I 寄存器固定值 */
#define BSP_GYRO_WHO_AM_I_VALUE     0xD4U

/** @brief I3G4250D（E01 板的同系列芯片）的 WHO_AM_I，寄存器兼容 */
#define BSP_GYRO_WHO_AM_I_I3G4250D  0xD3U

/**
  * @brief 片选引脚（与 `.ioc` 的 PC1 / NCS_MEMS_SPI 一致），低电平有效
  * @note  由 CubeMX 初始化为高电平（空闲不选中）。
  */
#define BSP_GYRO_CS_PORT            GPIOC
#define BSP_GYRO_CS_PIN             GPIO_PIN_1

/** @brief SPI 句柄（CubeMX 生成在 spi.c） */
#define BSP_GYRO_SPI_HANDLE         hspi5

/**
  * @brief 量程与灵敏度
  * @note  🔴 **这两个必须成对改**。改成 500dps 却不改系数，读数正好差 2 倍，
  *        而且看起来"转得挺正常"，只是慢了一半 —— 极难发现。
  *        250dps: 8.75 mdps/digit（系数 0.00875f），CTRL_REG4 = 0x00
  *        500dps: 17.5 mdps/digit（系数 0.0175f）， CTRL_REG4 = 0x10
  */
#define BSP_GYRO_FS_DPS             250
#define BSP_GYRO_SENSITIVITY        0.00875f

/**
  * @brief 输出数据速率
  * @note  🔴 190Hz（CTRL_REG1 的 DR=01，带宽 12.5Hz）。
  *        B0.7e 从 95Hz 升上来，原因是 P1 要求 200Hz 采样能力，
  *        而 95Hz 连"每个样本都唯一"都保证不了（10.5ms/样本）。
  *
  *        ⚠️ 带宽仍是 12.5Hz（BW=00）不是笔误：带宽越低噪声越小，
  *           对我们"静止时读数要稳"的目标有利。代价是快速翻转板子时
  *           超过 12.5Hz 的分量被滤掉，峰值读数偏小 —— 要看清快速动作
  *           需改成 BW=01（20Hz，CTRL_REG1 = 0x5F）。
  *
  *        ⚠️ 界面采样节拍 APP_UI_SAMPLE_MS = 30ms（33Hz）仍远低于 ODR，
  *           不受影响；两者不必相等。
  */
#define BSP_GYRO_ODR_HZ             190U

/**
  * @brief 零偏标定的采样点数
  * @note  190Hz 下 200 点 ≈ 1.05 秒。
  *        点数不是越多越好：零偏随温度慢漂，采太久会把漂移也平均进去；
  *        但太少则均值本身的随机误差大（标准差 ≈ 单次噪声 / √N）。
  *        实测单次噪声约 ±0.5dps → 200 点后标准误差 ≈ 0.035dps，够用。
  */
#define BSP_GYRO_CALIB_SAMPLES      200U

/**
  * @brief 零偏标定期间允许的最大单轴偏差（dps）
  * @note  🔴 用来判"这一轮采样期间板子被动了"。判据是**任一样本**偏离
  *        均值的绝对值超限，而不是看整组均值 —— 后者对斜坡式移动不敏感。
  *        取 3.0dps：静止噪声 ±0.5dps，留足 6 倍余量，正常手持的轻微抖动
  *        不会被误判，但明显转动一定会被抓住。
  */
#define BSP_GYRO_CALIB_MAX_DPS      3.0f

/** @brief 标定失败时的重试轮数（每轮 BSP_GYRO_CALIB_SAMPLES 点） */
#define BSP_GYRO_CALIB_RETRY        3U

/**
  * @brief 零偏标定结果
  * @note  ⚠️ 用 int32 存 LSB 总和而不是 float：累加 200 个 int16 时，
  *        16 位会溢出（200 × 28571 ≈ 5.7M），必须用 32 位。
  */
typedef struct
{
    int32_t  sum_lsb;       /**< 标定期间该轴原始值总和，除样本数得零偏 */
    uint16_t samples;       /**< 参与平均的样本数 */
} BSP_Gyro_BiasAcc_t;

/**
  * @brief 标定状态，供上层显示与诊断
  */
typedef struct
{
    float    x_dps;         /**< 已求出的零偏（dps） */
    float    y_dps;
    float    z_dps;
    uint8_t  valid;         /**< 1 = 本轮采样通过抖动检查；0 = 失败（零偏按 0 处理） */
    uint8_t  rounds;        /**< 实际用掉的轮次（1 表示第一次就成功） */
} BSP_Gyro_Bias_t;

/* Exported types ------------------------------------------------------------*/

/**
  * @brief 三轴角速度（单位：度/秒，dps）
  * @note  在这一层就换算成物理量，上层不必再关心量程。
  */
typedef struct
{
    float x_dps;
    float y_dps;
    float z_dps;
    int16_t raw_x;      /**< 原始值，调试用，怀疑换算有问题时对照 */
    int16_t raw_y;
    int16_t raw_z;
    uint8_t valid;      /**< 1 = 本次读数有效；0 = 读取失败，别用这三个值 */
} BSP_Gyro_Data_t;

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化陀螺仪：读 WHO_AM_I 验证、配置量程与输出速率
  * @retval BSP_OK / BSP_ERR_ID（WHO_AM_I 不对）/ BSP_ERR_HAL / BSP_ERR_VERIFY
  * @note   读不到 0xD4 是最常见问题，先查：① CS 是否真拉低（PC1）；
  *         ② SPI5 是否已 Init；③ 板上是 L3GD20 还是 I3G4250D（后者 0xD3）。
  * @note   ⚠️ 必须在 `MX_SPI5_Init()` 之后调用。
  */
BSP_Status_t BSP_Gyro_Init(void);

/**
  * @brief 读取一次三轴角速度（**已扣除零偏**）
  * @param  data 输出，不能为空
  * @note   阻塞式读取，6 字节连读 / 5.25MHz ≈ 12μs。
  *         需要高采样率时改用中断 + FIFO，那是 P1 的事。
  *
  * @note   🔴 返回的 x_dps/y_dps/z_dps 是**扣过零偏**的值；raw_x/raw_y/raw_z
  *         保持原始 LSB 不变（对照用）。没做过标定时零偏为 0，行为与以前一致。
  */
BSP_Status_t BSP_Gyro_Read(BSP_Gyro_Data_t *data);

/**
  * @brief  零偏标定：静置采样求均值，之后 BSP_Gyro_Read 自动扣除
  * @param  out 输出标定结果，可为 NULL（只做标定不看结果）
  * @retval BSP_OK           标定成功，零偏已生效
  *         BSP_ERR_NOT_INIT 陀螺仪没初始化
  *         BSP_ERR_HAL      SPI 读失败
  *         BSP_ERR_VERIFY   所有轮次都因检测到抖动而作废（零偏按 0 处理）
  *
  * @note   【为什么必须做】任何真实陀螺仪静止输出都不是 0，而是 0.1~2 dps
  *         的固定偏差。这个偏差积分一次就变成角度漂移，P1 的姿态会在几分钟内歪掉。
  *         这是物理规律，不是调参能解决的。
  *
  * @note   【为什么用阻塞轮询而不是定时器中断】
  *         本函数在调度器启动前调用（app_main 里），此时没有 RTOS 时基，
  *         只能用 BSP_DelayUs 精确控制采样间隔。200 点 × 5.26ms = 1.05s，
  *         代价是开机多等 1 秒 —— 用户看得见的是屏还没亮，不像"卡死"。
  *
  * @note   🔴 标定期间**板子必须静止**。判据见 BSP_GYRO_CALIB_MAX_DPS。
  *         失败不会让开机流程中断，只是把零偏置 0 并打印告警 ——
  *         宁可姿态稍微漂，也不要上电直接黑屏。
  *
  * @note   ⚠️ 零偏不保存到 Flash/RTC 备份寄存器：L3GD20 的零偏随温度漂，
  *         存下来的旧值往往比"这次不标"更差。每次上电重标才是最准的，
  *         而且省掉写 Flash 那一套复杂度。
  */
BSP_Status_t BSP_Gyro_Calibrate(BSP_Gyro_Bias_t *out);

/**
  * @brief  取当前生效的零偏（dps）
  * @param  bias 输出，不能为空
  * @note   未标定时三轴均为 0。
  */
BSP_Status_t BSP_Gyro_GetBias(BSP_Gyro_Bias_t *bias);

/**
  * @brief  取当前生效的零偏（**原始 LSB**，整数）
  * @param  out 输出三轴零偏（LSB），不能为空
  * @retval BSP_OK / BSP_ERR_PARAM
  *
  * @note   【为什么要这个"重复"接口】上层要的是"扣过零偏的 LSB，且保持整数"：
  *         bar 的 range 是 ±28571 LSB、chart 直接吃 int16，走 float 再转回来
  *         既多一次乘法也引入舍入。直接给 LSB 零偏，上层做一次整数减法即可。
  *
  * @note   🔴 与 BSP_Gyro_Read 返回的 raw_* 严格同源：两者都来自 OUT_X_L..OUT_Z_H
  *         的同一次 6 字节读取，所以 `raw_x - bias[0]` 是**精确**的，不存在标定
  *         与读取之间量程/系数不一致的风险。
  *
  * @note   ⚠️ 调用方应缓存这个值，不要每次采样都调：它是一个纯 getter，
  *            但零偏在运行期不会变（B0.7e 起已废除 rebase），缓存即可。
  */
BSP_Status_t BSP_Gyro_GetBiasLsb(int32_t out[3]);

/**
  * @brief  短窗平均：连采 n 点求**原始**均值（不扣零偏）
  * @param  n   采样点数，100 点 ≈ 0.6s
  * @param  dps 输出三轴原始均值（dps）
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_NOT_INIT / BSP_ERR_HAL
  *
  * @note   【用途】诊断：标定完**立刻**再量一次，看"再测一遍会不会得到同一个值"。
  *         实测这个值等于零偏本身（差 6 mdps 级），说明零偏在秒级尺度上
  *         是稳定可重复的 —— 这正是"标定结果可信"的证据，也是**不需要**
  *         反复 rebase 的理由。
  *
  * @note   🔴 它返回的是**原始**均值，不减 s_bias_lsb。所以"标定后残余"这个说法
  *         容易误导：这里量到的不是"标定没扣干净的部分"，而是"芯片此刻的真实输出"。
  *         想看残余，得自己减 BSP_Gyro_GetBias() 的值。
  *
  * @note   ⚠️ 阻塞式，内含 n × 6ms 的 BSP_DelayMs，只能在调度器启动前用。
  */
BSP_Status_t BSP_Gyro_SampleRaw(uint16_t n, float dps[3]);

/**
  * @brief  陀螺仪是否已初始化成功
  * @retval 1 = 可用；0 = 未初始化或初始化失败
  */
uint8_t BSP_Gyro_IsReady(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_GYRO_H */

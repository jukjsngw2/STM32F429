/**
  ******************************************************************************
  * @file    bsp_touch.h
  * @brief   电阻触摸屏 STMPE811 板级驱动（I2C3 + PA15 中断唤醒 + 任务侧读点）
  ******************************************************************************
  * @attention 本文件属 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  */

#ifndef __BSP_TOUCH_H
#define __BSP_TOUCH_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported types ------------------------------------------------------------*/

/**
  * @brief  触摸状态（已换算成屏幕像素坐标）
  * @note   pressed == 0 时 x/y 保留上一次的值，不要用它们画东西。
  */
typedef struct
{
    uint16_t x;
    uint16_t y;
    uint8_t  pressed;       /**< 1 = 当前有触摸；0 = 已松开 */
} BSP_Touch_State_t;

/** @brief 未校准的原始 ADC 读数（0 ~ 4095），仅校准用 */
typedef struct
{
    uint16_t raw_x;
    uint16_t raw_y;
} BSP_Touch_Raw_t;

/* Exported constants --------------------------------------------------------*/

/**
  * @brief 7 位器件地址（MB1075 上 ADDR0/ADDR1 都接地）
  * @note  ⚠️ 官方 BSP 的 `0x82` 是 8 位左移写法。HAL 的
  *         `HAL_I2C_Mem_Read/Write` 要 **7 位**地址，传 0x82 必然失败。
  */
#define BSP_TOUCH_I2C_ADDR          0x41U

/** @brief 器件 ID（0x00 是 LSB、0x01 是 MSB，拼法是 (LSB << 8) | MSB） */
#define BSP_TOUCH_CHIP_ID           0x0811U

/* -------- STMPE811 寄存器地址 ---------------------------------------------- */

#define STMPE811_REG_CHIP_ID_LSB    0x00U
#define STMPE811_REG_CHIP_ID_MSB    0x01U
#define STMPE811_REG_ID_VER         0x02U
#define STMPE811_REG_SYS_CTRL1      0x03U
#define STMPE811_REG_SYS_CTRL2      0x04U
#define STMPE811_REG_INT_CTRL       0x09U
#define STMPE811_REG_INT_EN         0x0AU
#define STMPE811_REG_INT_STA        0x0BU   /* 写 1 清除 */
#define STMPE811_REG_IO_AF          0x17U
#define STMPE811_REG_ADC_CTRL1      0x20U
#define STMPE811_REG_ADC_CTRL2      0x21U
#define STMPE811_REG_TSC_CTRL       0x40U
#define STMPE811_REG_TSC_CFG        0x41U
#define STMPE811_REG_FIFO_TH        0x4AU
#define STMPE811_REG_FIFO_STA       0x4BU
#define STMPE811_REG_FIFO_SIZE      0x4CU
#define STMPE811_REG_TSC_DATA_X     0x4DU
#define STMPE811_REG_TSC_DATA_Y     0x4FU
#define STMPE811_REG_TSC_FRACT_XYZ  0x56U
#define STMPE811_REG_TSC_I_DRIVE    0x58U

/**
  * @brief 读 XYZ 的组合寄存器（地址不自动递增）
  * @note  一次连读 4 字节：X[11:4] / X[3:0]<<4|Y[11:8] / Y[7:0] / Z
  */
#define STMPE811_REG_TSC_DATA_NON_INC  0xD7U

/**
  * @brief INT_CTRL 取值：全局中断使能，电平触发、低有效
  * @note  ⚠️ 配电平触发后 `.ioc` 里 PA15 必须支持双边沿
  *         （`GPIO_MODE_IT_RISING_FALLING`）；边沿触发在此芯片上会丢事件。
  */
#define STMPE811_INT_CTRL_VALUE     0x01U

/** @brief INT_EN 取值：TOUCH_DET | FTH | FOV | FF | FE */
#define STMPE811_INT_EN_VALUE       0x1FU

/**
  * @brief IO_AF 触摸模式取值
  * @note  🔴 语义反直觉：0 = 引脚归 TSC，1 = 归 GPIO 扩展器。
  *        写成 0xF0 会让 TSC_CTRL 的 EN 位被硬件**静默拒绝**（写 1 读回 0），
  *        表现为"I2C 正常但触摸毫无反应"。
  */
#define STMPE811_IO_AF_TOUCH_VALUE  0x00U

/**
  * @brief FIFO_STA (0x4B)
  * @note  🔴 FIFO_RESET 是**电平保持型**位，写 1 后必须显式写 0 才恢复运行。
  *        bit5 是只读的 FIFO_EMPTY，复位值 0x20 恰好等于它，极易看错。
  */
#define STMPE811_FIFO_STA_RESET     0x01U
#define STMPE811_FIFO_STA_RUN       0x00U
#define STMPE811_FIFO_STA_OFLOW     0x80U
#define STMPE811_FIFO_STA_FULL      0x40U
#define STMPE811_FIFO_STA_EMPTY     0x20U   /**< 🔴 必须为 0 才能读数据：
                                             *   盲读不报错，但读到的是残留值 */

/**
  * @brief TSC_CTRL (0x40) 位定义
  * @note  🔴 初始化使能时必须**裸写 0x01**，不能读-改-写：
  *        TRACK[6:4] 是运行态而非配置，读回再写会把运行态当配置写进去
  *        （读到 0x11 时写回 → TRACK=001，窗口过窄，手指一动 TSC_STA 就回 0）。
  *        运行期"关→重开 EN"则相反，必须读-改-写以保留 TRACK。
  */
#define STMPE811_TSC_CTRL_ENABLE      0x01U
#define STMPE811_TSC_CTRL_STATUS      0x80U  /* 只读，当前有触摸 */
#define STMPE811_TSC_CTRL_OP_MOD_XYZ  0x00U
#define STMPE811_TSC_CTRL_MASK_TRACK  0xF0U  /* 只保留 TRACK[6:4]+TSC_STA[7] */

/* -------- 与 .ioc 保持一致的引脚定义 ---------------------------------------- */

#define BSP_TOUCH_INT_PORT          TP_INT1_GPIO_Port
#define BSP_TOUCH_INT_PIN           TP_INT1_Pin
#define BSP_TOUCH_INT_EXTI_IRQn     TP_INT1_EXTI_IRQn
#define BSP_TOUCH_I2C_HANDLE        hi2c3

/* -------- 可调参数 --------------------------------------------------------- */

#define BSP_TOUCH_I2C_TIMEOUT_MS    20U

/**
  * @brief EXTI15 中断优先级
  * @note  ⚠️ 必须 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)，
  *        否则 ISR 里调 xSemaphoreGiveFromISR 会触发断言。须与 `.ioc` 一致。
  */
#define BSP_TOUCH_IRQ_PRIORITY      7U

/** @brief 抖动过滤阈值（屏幕像素）。调大会拖影，调小会抖，5 是官方经验值 */
#define BSP_TOUCH_JITTER_PX         5U

/** @brief 一次读点的平均次数。B0 阶段用 1；坐标偏移严重时再加 */
#define BSP_TOUCH_AVG_SAMPLES       1U

/* -------- 默认校准系数（ST 官方 MB1075 值，未经本屏实测） ------------------ */

/**
  * @note  🔵 **这就是默认值**，开箱即用，不需要先校准。精度够"点到大致位置"，
  *        但做 UI 按钮（需要 ±5 像素）就不够了。要精确请走运行期校准：
  *          按住 B1 上电 → 自动进四点校准 → 覆盖本节的宏公式
  *        入口在 `APP_TouchCal_CheckBootRequest()`（已接在 App_Init 里）。
  *
  * @note  ⚠️ 换屏必须重标 —— 这些数字是引线电阻与面板公差综合结果，每块屏不同。
  *        这是**编译期常量**，改它要重新编译；运行期校准则掉电即失。
  *
  * @note  ⚠️ 本组值实测可达范围：Y 恰好铺满 320 行（raw 360~3880）；
  *        X 覆盖 0~258（超出被钳到 239），但 **raw_x >= 3786 这段（占 ADC
  *        行程 7%）全部塌进 px=0**，即屏幕最左侧约 17 像素是死区。
  *        这不是 bug，是官方值按另一块屏标定的固有偏差。
  */

/** @brief Y 方向：`Y = (raw_y - OFFSET) / DIV` */
#define BSP_TOUCH_CAL_Y_OFFSET      360
#define BSP_TOUCH_CAL_Y_DIV         11

/**
  * @brief X 方向（分段线性，本屏 X 是反向的）
  * @note  raw_x <= SPLIT 用 BASE_LO，否则用 BASE_HI，最后除以 DIV。
  */
#define BSP_TOUCH_CAL_X_SPLIT       3000
#define BSP_TOUCH_CAL_X_BASE_LO     3870
#define BSP_TOUCH_CAL_X_BASE_HI     3800
#define BSP_TOUCH_CAL_X_DIV         15

/** @brief 打印原始值。重校准时置 1，平时关（很占串口带宽） */
#ifndef BSP_TOUCH_LOG_RAW
#define BSP_TOUCH_LOG_RAW           0
#endif

/** @brief detect 判定失败时打印定位信息。只在怀疑丢点时临时置 1 */
#ifndef BSP_TOUCH_LOG_DETECT
#define BSP_TOUCH_LOG_DETECT        0
#endif

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化触摸屏
  * @retval BSP_OK / BSP_ERR_HAL / BSP_ERR_ID
  * @note   ⚠️ 必须在 `MX_I2C3_Init()` 之后调用。本函数不改引脚配置。
  */
BSP_Status_t BSP_Touch_Init(void);

/**
  * @brief  读一次触摸状态
  * @note   ⚠️ 只能在任务上下文调用（内部含信号量）；**不可重入**（有 static
  *         的最后坐标用于抖动过滤）。单次约 1ms，按 20Hz 采样即可。
  */
BSP_Status_t BSP_Touch_Read(BSP_Touch_State_t *state);

/**
  * @brief  读一次原始 ADC 值（校准专用，不做换算）
  * @note   无触摸时读到的是 FIFO 里的旧值。
  */
BSP_Status_t BSP_Touch_ReadRaw(BSP_Touch_Raw_t *raw);

/** @brief 触摸是否已初始化 */
uint8_t BSP_Touch_IsReady(void);

/* -------- 运行期校准 -------------------------------------------------------- */

/**
  * @brief  设置运行期校准系数（线性两点式，带方向判定）
  * @param  x_raw_min,x_raw_max  四角中最小的/最大的 raw_x
  * @param  y_raw_min,y_raw_max  四角中最小的/最大的 raw_y
  * @param  x_at_min,x_at_max    采到 raw 最小/最大 x 那个角的屏幕 X 坐标
  * @param  y_at_min,y_at_max    采到 raw 最小/最大 y 那个角的屏幕 Y 坐标
  *
  * @note   🔴 后四个参数不可省：本屏 X 方向是反的，若固定把 raw 最小值
  *         映射到屏幕 0，整块屏会左右镜像（实测误差约 233 像素）。
  * @note   拒绝条件：min == max，或跨度 < 200。
  * @note   ⚠️ 不持久化，掉电丢失，每次上电需重新校准。
  */
void BSP_Touch_SetCalibration(uint16_t x_raw_min, uint16_t x_raw_max,
                              uint16_t y_raw_min, uint16_t y_raw_max,
                              uint16_t x_at_min, uint16_t x_at_max,
                              uint16_t y_at_min, uint16_t y_at_max);

/** @brief 是否已应用运行期校准：1 = 走线性两点式，0 = 走上面的宏公式 */
uint8_t BSP_Touch_IsCalibrated(void);

/**
  * @brief  等待一次触摸（由 EXTI 信号量唤醒）
  * @param  timeout_ms  超时（ms），0xFFFFFFFF = 永久等待
  * @retval 1 = 有触摸事件，0 = 超时/未初始化
  * @note   ⚠️ 只负责"等到有动静"，醒来后要自己调 `BSP_Touch_Read()` 取坐标。
  */
uint8_t BSP_Touch_WaitEvent(uint32_t timeout_ms);

/**
  * @brief  EXTI 中断处理，经 HAL_GPIO_EXTI_Callback 分发进来
  * @note   用户不需要手动调用（中断上下文）。
  */
void BSP_Touch_EXTI_Handler(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_TOUCH_H */

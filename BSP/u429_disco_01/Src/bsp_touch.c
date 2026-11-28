/**
  ******************************************************************************
  * @file    bsp_touch.c
  * @brief   电阻触摸屏 STMPE811 驱动 —— I2C3 通信 + PA15 中断唤醒 + 运行期校准
  ******************************************************************************
  *
  * 【触摸检测为什么以 FIFO_SIZE 为主判据】
  *     TSC_CTRL[7] STA = 面板是否被压（**实测滞后，不可作主判据**）
  *     FIFO_SIZE (0x4C) = 已攒了几组采样（硬事实）
  *   主判据用 FIFO_SIZE，STA 只用来决定"没数据时该等多久"。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_touch.h"
#include "bsp_lcd.h"        /* 校准后的边界钳位要用屏宽高 */
#include "bsp_key.h"        /* HAL_GPIO_EXTI_Callback 要把 B1 转给按键模块 */
#include "i2c.h"            /* hi2c3（CubeMX 生成） */

#include "FreeRTOS.h"
#include "semphr.h"

/* Private define ------------------------------------------------------------*/

/**
  * @brief  STMPE811 软复位（SYS_CTRL1 的 bit2）
  * @note   🔴 ST 官方驱动写的是 `SYS_CTRL1 = 2`（bit1），但 **bit1 是保留位**，
  *         芯片不会复位。实测印证：复位后 TSC_CTRL 的复位值 0x90 仍残留。
  */
#define STMPE811_SYS_CTRL1_SOFT_RESET   (1U << 2)
#define STMPE811_SYS_CTRL1_NORMAL       (0U)

/**
  * @brief  SYS_CTRL2 —— 🔴 **写 1 = 关时钟，写 0 = 开**
  * @note   位序与直觉不同：`[3] TS_OFF  [2] GPIO_OFF  [1] TSC_OFF  [0] ADC_OFF`
  *         复位值 0x0F = 四个模块全关。工作值 0x0C（TSC/ADC 开，其余关）。
  */
#define STMPE811_SYS_CTRL2_ADC_OFF      (1U << 0)
#define STMPE811_SYS_CTRL2_TSC_OFF      (1U << 1)
#define STMPE811_SYS_CTRL2_GPIO_OFF     (1U << 2)
#define STMPE811_SYS_CTRL2_TS_OFF       (1U << 3)

/** @brief SYS_CTRL2 的复位值（手册第 22 页：Reset = 0x0F） */
#define STMPE811_SYS_CTRL2_RESET_VALUE  0x0FU

/** @brief SYS_CTRL2 的正常工作值：关温度传感器 + 关 GPIO，TSC/ADC 开启（同 AN2807） */
#define STMPE811_SYS_CTRL2_WORK_VALUE   (STMPE811_SYS_CTRL2_TS_OFF | \
                                         STMPE811_SYS_CTRL2_GPIO_OFF)

/**
  * @brief  TSC_CFG 的取值（0x9A）
  * @note   展开见手册第 36 页：bit[7:6]=10b 平均 4 次，
  *         bit[5:3]=011b 触摸检测延时 500µs，bit[2:0]=010b 面板建立 500µs。
  *         ✅ ST 官方 / libopencm3 / AN2807 三家都用 0x9A，保持一致。
  */
#define STMPE811_TSC_CFG_VALUE      0x9AU

/* Private variables ---------------------------------------------------------*/

/** @brief 是否初始化完成 */
static uint8_t s_ready = 0U;

/** @brief 最后一次确认的坐标（抖动过滤要用，所以不能是局部变量） */
static uint16_t s_last_x = 0U;
static uint16_t s_last_y = 0U;

/**
  * @brief 中断 → 任务的"敲门"信号量（静态分配，不吃 heap）
  * @note  静态创建不会失败，也不会因运行期碎片导致 init 时灵时不灵
  *        （本工程 configTOTAL_HEAP_SIZE 只有 32KB）。
  */
static StaticSemaphore_t s_sem_obj;
static SemaphoreHandle_t s_sem = NULL;

/* -------- 运行期校准系数（由 BSP_Touch_SetCalibration 写入） ---------------- */

static uint16_t s_cal_x_raw_min = 0U;
static uint16_t s_cal_x_raw_max = 0U;
static uint16_t s_cal_y_raw_min = 0U;
static uint16_t s_cal_y_raw_max = 0U;

/**
  * @brief raw 极值对应的屏幕坐标
  * @note  🔴 本屏 X 方向是反的。若固定把 raw_min 映射到 0，整块屏会左右
  *        镜像。存下两个极值各自的屏幕坐标后，方向由两者大小关系自然决定。
  */
static uint16_t s_cal_x_at_min = 0U;
static uint16_t s_cal_x_at_max = 0U;
static uint16_t s_cal_y_at_min = 0U;
static uint16_t s_cal_y_at_max = 0U;

/** @brief 0 = 未校准（走官方宏公式）；1 = 已校准（走两点线性映射） */
static uint8_t  s_cal_valid = 0U;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  I2C 写单个寄存器
  * @note   用 Mem_Write 而非 Master_Transmit：它内部处理了
  *         "寄存器地址 → 重复起始 → 数据"的时序。
  */
static BSP_Status_t touch_reg_write(uint8_t reg, uint8_t value)
{
    if (HAL_I2C_Mem_Write(&BSP_TOUCH_I2C_HANDLE,
                          (uint16_t)(BSP_TOUCH_I2C_ADDR << 1U),
                          (uint16_t)reg,
                          I2C_MEMADD_SIZE_8BIT,
                          &value,
                          1U,
                          BSP_TOUCH_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/**
  * @brief  I2C 读单个寄存器
  */
static BSP_Status_t touch_reg_read(uint8_t reg, uint8_t *value)
{
    if (value == NULL)
    {
        return BSP_ERR_PARAM;
    }

    if (HAL_I2C_Mem_Read(&BSP_TOUCH_I2C_HANDLE,
                         (uint16_t)(BSP_TOUCH_I2C_ADDR << 1U),
                         (uint16_t)reg,
                         I2C_MEMADD_SIZE_8BIT,
                         value,
                         1U,
                         BSP_TOUCH_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/**
  * @brief  I2C 连读多个寄存器（地址自动递增）
  * @note   读 XYZ 用的是 NON_INC 寄存器，但它本身也是连读 4 字节，同样走这里。
  */
static BSP_Status_t touch_read_buf(uint8_t reg, uint8_t *buf, uint16_t len)
{
    if ((buf == NULL) || (len == 0U))
    {
        return BSP_ERR_PARAM;
    }

    if (HAL_I2C_Mem_Read(&BSP_TOUCH_I2C_HANDLE,
                         (uint16_t)(BSP_TOUCH_I2C_ADDR << 1U),
                         (uint16_t)reg,
                         I2C_MEMADD_SIZE_8BIT,
                         buf,
                         len,
                         BSP_TOUCH_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/**
  * @brief  读芯片 ID
  * @retval 0x0811 = STMPE811
  * @note   字节序反直觉：**LSB 在 0x00、MSB 在 0x01**，拼法是 `(LSB << 8) | MSB`。
  */
static uint16_t touch_read_id(void)
{
    uint8_t lsb = 0U;
    uint8_t msb = 0U;

    if (touch_reg_read(STMPE811_REG_CHIP_ID_LSB, &lsb) != BSP_OK)
    {
        return 0U;
    }
    if (touch_reg_read(STMPE811_REG_CHIP_ID_MSB, &msb) != BSP_OK)
    {
        return 0U;
    }

    return (uint16_t)(((uint16_t)lsb << 8) | (uint16_t)msb);
}

/**
  * @brief  软复位：置 SOFT_RESET(bit2) → 等 → 清回 0
  * @note   ⚠️ 用 BSP_DelayMs 而非 HAL_Delay —— Init 可能在调度器启动前，
  *         HAL_Delay 会死等。
  * @note   复位后 SYS_CTRL2 回到 0x0F（模块全关），之后必须重配。
  */
static void touch_soft_reset(void)
{
    uint8_t rb = 0U;

    /* ⚠️ SOFT_RESET 是自清零位：写后立刻读回 0x00 属正常，不能据此判定
     *    复位没生效。能证明复位成功的是 SYS_CTRL2 回到 0x0F。 */
    (void)touch_reg_write(STMPE811_REG_SYS_CTRL1, STMPE811_SYS_CTRL1_SOFT_RESET);
    BSP_DelayMs(10U);
    (void)touch_reg_write(STMPE811_REG_SYS_CTRL1, STMPE811_SYS_CTRL1_NORMAL);
    BSP_DelayMs(2U);

    /* 只打日志，不作失败判据：TSC/ADC 时钟被打开后本来就不是 0x0F。 */
    if (touch_reg_read(STMPE811_REG_SYS_CTRL2, &rb) == BSP_OK)
    {
        if (rb == STMPE811_SYS_CTRL2_RESET_VALUE)
        {
            BSP_LOG("TOUCH: soft reset ok (SYS_CTRL2 back to 0x%02X)", (unsigned)rb);
        }
        else
        {
            BSP_LOG("TOUCH: SYS_CTRL2 after reset = 0x%02X "
                    "(reset 0x%02X is 'all clocks off'; non-0x0F here is normal "
                    "once TSC/ADC clocks are enabled)",
                    (unsigned)rb, (unsigned)STMPE811_SYS_CTRL2_RESET_VALUE);
        }
    }
}

/**
  * @brief  配置触摸控制器并启动（顺序严格对齐 ST 官方 `stmpe811_TS_Start()`）
  * @note   🔴 不要凭手册推算改写顺序。曾多次"优化"此序列，结果都不对：
  *         TRACK 被写回 001 导致窗口跟踪范围只剩 4、EN 写入被静默丢弃等。
  */
static BSP_Status_t touch_ts_start(void)
{
    uint8_t mode = 0U;

    /* (1) 清 GPIO_OFF（官方分两次写 SYS_CTRL2，这里是第一次） */
    if (touch_reg_read(STMPE811_REG_SYS_CTRL2, &mode) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }
    mode &= (uint8_t)~STMPE811_SYS_CTRL2_GPIO_OFF;
    if (touch_reg_write(STMPE811_REG_SYS_CTRL2, mode) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (2) 引脚 4/5/6/7 归还 TSC
     * 🔴 IO_AF=0 才是触摸模式。残留 0xF0 会让 TSC 拿不到引脚，且**静默**
     *    拒绝启动（EN 写入被丢弃且不报错）。 */
    {
        uint8_t af = 0U;
        if (touch_reg_read(STMPE811_REG_IO_AF, &af) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }
        af &= (uint8_t)~0x0FU;
        if (touch_reg_write(STMPE811_REG_IO_AF, af) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }
    }

    /* (3) 清 TSC_OFF/ADC_OFF = 打开这两个时钟 */
    mode &= (uint8_t)~(STMPE811_SYS_CTRL2_TSC_OFF | STMPE811_SYS_CTRL2_ADC_OFF);
    if (touch_reg_write(STMPE811_REG_SYS_CTRL2, mode) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (4) ADC：采样时间 44clk | 12bit | 内部参考 */
    if (touch_reg_write(STMPE811_REG_ADC_CTRL1, 0x49U) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }
    BSP_DelayMs(2U);        /* 改 ADC 配置后需等稳定 */

    /* (5) ADC 时钟 3.25MHz */
    if (touch_reg_write(STMPE811_REG_ADC_CTRL2, 0x01U) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (6) 4 次平均 + 500µs 触摸延时 + 500µs 面板建立 */
    if (touch_reg_write(STMPE811_REG_TSC_CFG, STMPE811_TSC_CFG_VALUE) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (7) FIFO 阈值 = 1 */
    if (touch_reg_write(STMPE811_REG_FIFO_TH, 0x01U) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (8)(9) FIFO：写 1 清空 → 写 0 恢复运行
     * 🔴 不能省掉写 0。硬件在 EN 0→1 时自动解除复位，不代表主机可以省这一步。 */
    if (touch_reg_write(STMPE811_REG_FIFO_STA, STMPE811_FIFO_STA_RESET) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }
    if (touch_reg_write(STMPE811_REG_FIFO_STA, STMPE811_FIFO_STA_RUN) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (10) Z 轴精度（本工程不读 Z，取官方值） */
    if (touch_reg_write(STMPE811_REG_TSC_FRACT_XYZ, 0x01U) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (11) 引脚驱动能力（太小则屏幕边缘采不到点） */
    if (touch_reg_write(STMPE811_REG_TSC_I_DRIVE, 0x01U) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (12) 使能 TSC：**裸写 0x01，绝不读-改-写**
     * 🔴 读回的 [6:4] TRACK 是运行时状态。读-改-写会把 TRACK=001 写回，
     *    窗口跟踪范围只剩 4 个单位，手指一动就 TSC_STA=0。 */
    if (touch_reg_write(STMPE811_REG_TSC_CTRL, STMPE811_TSC_CTRL_ENABLE) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (13) 清所有中断挂起位 */
    if (touch_reg_write(STMPE811_REG_INT_STA, 0xFFU) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* (14) 中断源使能 + 极性
     * 🔴 INT_EN=0x1F 不是"多开几个无害"：芯片 FIFO 有硅缺陷，只开 TOUCH_DET
     *    时"FIFO 满/溢出但 touch_det 已掉"不产生任何中断，主机永远不知情。
     * 🔴 INT_CTRL=0x01 电平触发：边沿触发下按下瞬间若有高优先级中断在跑，
     *    那个边沿就丢了。电平触发是自愈的。
     * ⚠️ 配电平触发后 `.ioc` 里 PA15 必须同步改成双边沿，否则现象是
     *    "第一次能响应，抬起后再按没反应"。 */
    if (touch_reg_write(STMPE811_REG_INT_EN, STMPE811_INT_EN_VALUE) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }
    if (touch_reg_write(STMPE811_REG_INT_CTRL, STMPE811_INT_CTRL_VALUE) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    BSP_DelayMs(2U);

    /* (15) 收尾再清一次：悬着的挂起位 + 电平触发 = 中断风暴 */
    if (touch_reg_write(STMPE811_REG_INT_STA, 0xFFU) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }
    BSP_DelayMs(1U);

    return BSP_OK;
}

/**
  * @brief  清 FIFO（清空并恢复运行态）
  * @note   🔴 每次读完坐标**必须**调，否则 FIFO 越攒越多、永远读到旧值。
  *         不要省掉"写 0 恢复运行"这一步。
  */
static void touch_fifo_reset(void)
{
    uint8_t v = 0U;

    (void)touch_reg_write(STMPE811_REG_FIFO_STA, STMPE811_FIFO_STA_RESET);
    BSP_DelayMs(1U);
    (void)touch_reg_write(STMPE811_REG_FIFO_STA, STMPE811_FIFO_STA_RUN);
    BSP_DelayMs(1U);

    /* 回读一次：读 FIFO_STA 会顺带清除 FIFO_OFLOW 这类粘滞标志，
     * 否则溢出位一直是 1，下次一读就被误判成"溢出"。 */
    (void)touch_reg_read(STMPE811_REG_FIFO_STA, &v);
}

/* 硅缺陷规避①：取数时关 TSC、读完再重开
 * 依据 Linux 内核 stmpe-ts.c —— FIFO 会崩掉并停止产生中断（silicon bug）。
 * 关 EN 用读-改-写（裸写会连 TRACK/OP_MOD 一起清掉）；
 * 重开 EN 必须回读确认 —— 芯片状态机切换时会拒收一次写入。
 */

/**
  * @brief  关闭 TSC（只清 EN 位，保留 TRACK/OP_MOD 配置）
  */
static BSP_Status_t touch_ts_disable(void)
{
    uint8_t ctrl = 0U;

    if (touch_reg_read(STMPE811_REG_TSC_CTRL, &ctrl) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    ctrl &= (uint8_t)~STMPE811_TSC_CTRL_ENABLE;     /* 只清 EN */

    if (touch_reg_write(STMPE811_REG_TSC_CTRL, ctrl) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/**
  * @brief  重新使能 TSC —— 写后回读确认，失败重试
  * @note   🔴 回读确认是本函数存在的全部理由。只写不读，芯片拒收时调用方
  *         会以为 EN=1，之后永远读不到数据。
  */
static BSP_Status_t touch_ts_reenable(void)
{
    uint8_t ctrl = 0U;
    uint8_t rb   = 0U;
    uint8_t try_i = 0U;

    for (try_i = 0U; try_i < 3U; try_i++)
    {
        if (touch_reg_read(STMPE811_REG_TSC_CTRL, &ctrl) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }

        ctrl |= STMPE811_TSC_CTRL_ENABLE;   /* 只置 EN，保留 TRACK/OP_MOD */

        if (touch_reg_write(STMPE811_REG_TSC_CTRL, ctrl) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }

        BSP_DelayMs(1U);

        if (touch_reg_read(STMPE811_REG_TSC_CTRL, &rb) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }

        if ((rb & STMPE811_TSC_CTRL_ENABLE) != 0U)
        {
            return BSP_OK;                  /* 确认到位 */
        }
    }

    BSP_LOG("TOUCH: TSC re-enable failed after 3 tries, TSC_CTRL=0x%02X",
            (unsigned)rb);
    return BSP_ERR_HAL;
}

/* 硅缺陷规避②：touch_det 会卡住 —— 超时后强制判"无触摸"
 * 依据 Linux 内核 stmpe_work()：40 × udelay(100) = 4ms 内 FIFO 始终为空
 * 就直接释放按键。症状是 `TSC_STA=1 BUT FIFO_SIZE=0`，继续等永远等不到。
 */

/** @brief touch_det 卡死超时（40 × 1ms = 4ms，与 Linux 内核一致） */
#define BSP_TOUCH_STUCK_POLLS        40U
#define BSP_TOUCH_STUCK_POLL_MS      1U

/**
  * @brief  "STA=0 但数据还没落地"的宽限窗口
  * @note   🔴 专治 `touch up (0 updates)`。实测 TSC_STA 的置位比 FIFO 入队
  *         还晚（FIFO=4 时 STA 仍为 0）。若无宽限，会立刻判"无触摸"并清
  *         FIFO，把刚要落地的数据一起清走。
  *         ⚠️ 不要压缩到 1~2ms —— 那正是旧行为，会退回"3/4 次按下读不到点"。
  */
#define BSP_TOUCH_GRACE_POLLS        10U
#define BSP_TOUCH_GRACE_POLL_MS      1U

/**
  * @brief  检测是否有触摸
  * @retval 1 = FIFO 里有数据（可以读点）；0 = 没有
  *
  * @note   🔴 判据优先级（TSC_STA 在本芯片上不可信，只能作辅助量）：
  *           ① FIFO_SIZE > 0          → 有触摸，立刻返回
  *           ② FIFO=0 且 STA=1        → 等 4ms（硅缺陷②）
  *           ③ FIFO=0 且 STA=0        → 等 10ms（数据落地宽限）
  *           ④ 全部超时               → 真的没触摸，清 FIFO
  *
  *         ⚠️ ST 官方 `stmpe811_TS_DetectTouch()` 以 STA 为主判据，该做法
  *            在本工程实测不成立。
  *
  *         无触摸时必须清 FIFO：否则下次按下会先读到上一次的旧坐标，
  *         表现为"点一下跳到别处"。
  */
static uint8_t touch_detect(void)
{
    uint8_t status = 0U;
    uint8_t fifo   = 0U;
    uint8_t try_i  = 0U;

    if (touch_reg_read(STMPE811_REG_TSC_CTRL, &status) != BSP_OK)
    {
        return 0U;
    }

    /* ① 【主判据】FIFO_SIZE > 0 —— 有数据就是有触摸，**不看 TSC_STA**
     *
     *  🔴 实测铁证：FIFO 躺着采样、TOUCH_DET 置位、PA15 被拉低，唯独
     *     TSC_STA(bit7) 报 0。它的更新时机与 FIFO 不同步，不能作主判据。 */
    if (touch_reg_read(STMPE811_REG_FIFO_SIZE, &fifo) != BSP_OK)
    {
        return 0U;
    }

    if (fifo > 0U)
    {
        return 1U;
    }

    /* ② FIFO 空 = 此刻没有新数据。接下来等多久，由 TSC_STA 决定。 */
    if ((status & STMPE811_TSC_CTRL_STATUS) != 0U)
    {
        for (try_i = 0U; try_i < BSP_TOUCH_STUCK_POLLS; try_i++)
        {
            BSP_DelayMs(BSP_TOUCH_STUCK_POLL_MS);

            if (touch_reg_read(STMPE811_REG_FIFO_SIZE, &fifo) != BSP_OK)
            {
                return 0U;
            }
            if (fifo > 0U)
            {
                return 1U;
            }
        }

        /* 走完 4ms 还是空的：判定 touch_det 卡死，强制释放 */
        touch_fifo_reset();

#if BSP_TOUCH_LOG_DETECT
        APP_Printf("[TOUCH] detect: TSC_STA=1 but FIFO stayed empty 4ms -> "
                   "touch_det STUCK (silicon bug), releasing\r\n");
#endif
        return 0U;
    }

    /* ③ STA=0 且 FIFO 空 → 给一个宽限窗口，等数据落地 */
    for (try_i = 0U; try_i < BSP_TOUCH_GRACE_POLLS; try_i++)
    {
        BSP_DelayMs(BSP_TOUCH_GRACE_POLL_MS);

        if (touch_reg_read(STMPE811_REG_FIFO_SIZE, &fifo) != BSP_OK)
        {
            return 0U;
        }
        if (fifo > 0U)
        {
#if BSP_TOUCH_LOG_DETECT
            APP_Printf("[TOUCH] detect: STA=0 but FIFO=%u after %ums -> "
                       "TSC_STA lags behind FIFO (known behavior)\r\n",
                       (unsigned)fifo,
                       (unsigned)((try_i + 1U) * BSP_TOUCH_GRACE_POLL_MS));
#endif
            return 1U;
        }
    }

    /* ④ 宽限窗口内始终没数据：真的没触摸 */
#if BSP_TOUCH_LOG_DETECT
    {
        uint8_t intsta = 0U;
        uint8_t pa15   = 0U;

        (void)touch_reg_read(STMPE811_REG_INT_STA, &intsta);
        pa15 = (uint8_t)HAL_GPIO_ReadPin(BSP_TOUCH_INT_PORT, BSP_TOUCH_INT_PIN);

        APP_Printf("[TOUCH] detect: no touch | TSC_CTRL=0x%02X FIFO=0 INT_STA=0x%02X "
                   "(TOUCH_DET=%u) PA15=%u\r\n",
                   (unsigned)status,
                   (unsigned)intsta,
                   (unsigned)(intsta & 0x01U),
                   (unsigned)pa15);
    }
#endif
    /* 清一次 FIFO，避免残留的旧数据在下次按下时被误读 */
    touch_fifo_reset();

    return 0U;
}/**
  * @brief  读一组原始 XY（调用前必须已确认有触摸）
  * @retval BSP_OK      读到了有效数据
  * @retval BSP_ERR_HAL I2C 失败、FIFO 空 或 TSC 重开失败
  *
  * @note   🔴 连读 4 字节，X/Y **不是**简单的高低 16 位：
  *           byte0 = X[11:4]   byte1 = X[3:0]<<4 | Y[11:8]
  *           byte2 = Y[7:0]    byte3 = Z
  *         故 X = (packed >> 20) & 0xFFF，Y = (packed >> 8) & 0xFFF。
  *
  * @note   步骤顺序照 Linux 内核 stmpe_ts_handler()，少一步就会偶发读到错位数据。
  */
static BSP_Status_t touch_pick_raw(uint16_t *raw_x, uint16_t *raw_y)
{
    uint8_t  data[4] = { 0U, 0U, 0U, 0U };
    uint8_t  fifosta = 0U;
    uint32_t packed  = 0U;

    if ((raw_x == NULL) || (raw_y == NULL))
    {
        return BSP_ERR_PARAM;
    }

    /* ---- ① 确认 FIFO 里真的有货（防读到上一次的残留） ---- */
    if (touch_reg_read(STMPE811_REG_FIFO_STA, &fifosta) != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    if ((fifosta & STMPE811_FIFO_STA_EMPTY) != 0U)
    {
        /* 走到这里说明是 detect 之后 FIFO 被清空的竞态。清一次把状态归零，
         * 避免残留半组数据让 FIFO 指针错位。 */
        touch_fifo_reset();
        return BSP_ERR_HAL;
    }

    /* ---- ② 关 EN：读 FIFO 期间停止采集（硅缺陷规避 ①） ---- */
    if (touch_ts_disable() != BSP_OK)
    {
        return BSP_ERR_HAL;
    }

    /* ---- ③ 连读 4 字节 XYZ ---- */
    if (touch_read_buf(STMPE811_REG_TSC_DATA_NON_INC, data, 4U) != BSP_OK)
    {
        /* 读失败也要清 FIFO + 重开 EN：残留的半组数据会让 FIFO 指针错位，
         * 导致下次读到不报错的错坐标。🔴 EN 无论如何都要重开，否则 TSC 永久停摆。 */
        touch_fifo_reset();
        (void)touch_ts_reenable();
        return BSP_ERR_HAL;
    }

    packed = ((uint32_t)data[0] << 24) |
             ((uint32_t)data[1] << 16) |
             ((uint32_t)data[2] <<  8) |
             ((uint32_t)data[3]);

    *raw_x = (uint16_t)((packed >> 20) & 0x0FFFU);
    *raw_y = (uint16_t)((packed >>  8) & 0x0FFFU);

    /* ---- ④⑤ 清 FIFO 后重开 EN ---- */
    touch_fifo_reset();

    return touch_ts_reenable();
}

/**
  * @brief  把一个值钳位到 [0, max-1]
  */
static uint16_t touch_clamp(uint32_t v, uint16_t max_exclusive)
{
    if (max_exclusive == 0U)
    {
        return 0U;
    }
    if (v >= (uint32_t)max_exclusive)
    {
        return (uint16_t)(max_exclusive - 1U);
    }
    return (uint16_t)v;
}

/**
  * @brief  原始值 → 屏幕坐标
  *
  * @note   两条路径，二选一：
  *           s_cal_valid == 0 → 走 BSP_TOUCH_CAL_* 宏（**默认值**，开箱即用）
  *           s_cal_valid == 1 → 走 BSP_Touch_SetCalibration() 写入的两点线性式
  *         两者数学形式不同，**不能把校准得到的 raw 四角换算成宏值**。
  *
  * @note   ⚠️ 全是无符号运算，减法前必须确认不下溢（手指点在极边缘、或系数对不上）。
  */
static void touch_apply_cal(uint16_t raw_x, uint16_t raw_y,
                            uint16_t *x, uint16_t *y)
{
    uint32_t px = 0U;
    uint32_t py = 0U;
    uint32_t tmp = 0U;

    /* 已载入运行期系数走两点线性式，否则退回官方宏的分段公式。
     * 宏是编译期常量，无法反映每块屏的个体差异。 */
    if (s_cal_valid != 0U)
    {
        /* 🔴 方向由"两个角各自的实际坐标"决定，不能假设 raw 递增或递减 ——
         *    本屏实测 X 反向（手指右移 raw_x 变小）。at_min/at_max 谁大谁小
         *    天然决定方向，无需额外分支。 */
        if (s_cal_x_raw_min < s_cal_x_raw_max)
        {
            if (raw_x <= s_cal_x_raw_min)
            {
                px = s_cal_x_at_min;
            }
            else if (raw_x >= s_cal_x_raw_max)
            {
                px = s_cal_x_at_max;
            }
            else
            {
                tmp = (uint32_t)(raw_x - s_cal_x_raw_min);
                {
                    int32_t span   = (int32_t)(s_cal_x_at_max - s_cal_x_at_min);
                    int32_t scaled = (int32_t)(tmp) * span;
                    int32_t rawspan = (int32_t)(s_cal_x_raw_max - s_cal_x_raw_min);

                    px = (uint32_t)((int32_t)s_cal_x_at_min + (scaled / rawspan));
                }
            }
        }

        if (s_cal_y_raw_min < s_cal_y_raw_max)
        {
            if (raw_y <= s_cal_y_raw_min)
            {
                py = s_cal_y_at_min;
            }
            else if (raw_y >= s_cal_y_raw_max)
            {
                py = s_cal_y_at_max;
            }
            else
            {
                tmp = (uint32_t)(raw_y - s_cal_y_raw_min);
                {
                    int32_t span    = (int32_t)(s_cal_y_at_max - s_cal_y_at_min);
                    int32_t scaled  = (int32_t)(tmp) * span;
                    int32_t rawspan = (int32_t)(s_cal_y_raw_max - s_cal_y_raw_min);

                    py = (uint32_t)((int32_t)s_cal_y_at_min + (scaled / rawspan));
                }
            }
        }

        *x = touch_clamp(px, BSP_LCD_WIDTH);
        *y = touch_clamp(py, BSP_LCD_HEIGHT);
        return;
    }

    /* ---------- 回退路径：官方宏的分段线性公式 ---------- */
    if (raw_y > (uint16_t)BSP_TOUCH_CAL_Y_OFFSET)
    {
        tmp = (uint32_t)raw_y - (uint32_t)BSP_TOUCH_CAL_Y_OFFSET;
    }
    else
    {
        tmp = 0U;
    }
    py = tmp / (uint32_t)BSP_TOUCH_CAL_Y_DIV;

    /* X：反方向，以 X_SPLIT 为界分段 */
    if (raw_x <= (uint16_t)BSP_TOUCH_CAL_X_SPLIT)
    {
        if (raw_x < (uint16_t)BSP_TOUCH_CAL_X_BASE_LO)
        {
            tmp = (uint32_t)BSP_TOUCH_CAL_X_BASE_LO - (uint32_t)raw_x;
        }
        else
        {
            tmp = 0U;
        }
    }
    else
    {
        if (raw_x < (uint16_t)BSP_TOUCH_CAL_X_BASE_HI)
        {
            tmp = (uint32_t)BSP_TOUCH_CAL_X_BASE_HI - (uint32_t)raw_x;
        }
        else
        {
            tmp = 0U;
        }
    }
    px = tmp / (uint32_t)BSP_TOUCH_CAL_X_DIV;

    *x = touch_clamp(px, BSP_LCD_GetWidth());
    *y = touch_clamp(py, BSP_LCD_GetHeight());
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_Touch_Init(void)
{
    uint16_t id = 0U;

    s_ready = 0U;

    BSP_DelayMs(50U);

    /* ① 器件在位性检查最先做：失败的话后面所有超时都是白等，
     *    日志里也分不清"没接"和"地址错"。 */
    id = touch_read_id();
    if (id != BSP_TOUCH_CHIP_ID)
    {
        BSP_LOG("TOUCH: chip id mismatch (got 0x%04X, want 0x%04X)",
                (unsigned)id, (unsigned)BSP_TOUCH_CHIP_ID);
        BSP_LOG("TOUCH: check I2C3 (PA8=SCL, PC9=SDA) and 7-bit addr 0x41");
        return BSP_ERR_ID;
    }

    touch_soft_reset();

    if (touch_ts_start() != BSP_OK)
    {
        BSP_LOG("TOUCH: TS start sequence failed");
        return BSP_ERR_HAL;
    }

    /* 信号量不在这里建 —— 本函数可能在调度器启动前被调用，而
     * xSemaphoreCreateBinaryStatic 内部要进 taskENTER_CRITICAL()：那时
     * uxCriticalNesting 是 0xAAAAAAAA，退出后不恢复中断，BASEPRI 卡在 0x50，
     * TIM6/HAL_Delay/I2C 超时全部失效。改由 WaitEvent 首次调用时懒创建。
     *
     * 中断也一并延后使能：ISR 里要先有信号量才能给令牌，否则挂起位清不干净，
     * 电平型 INT 会反复触发。 */

    /* 运行期重设 NVIC 优先级，防 .ioc 被改成低于 configMAX_SYSCALL_INTERRUPT_PRIORITY */
    HAL_NVIC_SetPriority(BSP_TOUCH_INT_EXTI_IRQn, BSP_TOUCH_IRQ_PRIORITY, 0U);

    s_last_x = 0U;
    s_last_y = 0U;
    s_ready  = 1U;

    BSP_LOG("TOUCH: STMPE811 ok, addr=0x%02X (7bit), I2C3 @100kHz, EXTI15 prio=%u",
            (unsigned)BSP_TOUCH_I2C_ADDR,
            (unsigned)BSP_TOUCH_IRQ_PRIORITY);

    return BSP_OK;
}

/**
  * @brief  清除 STMPE811 所有中断挂起位（写 1 清零）
  * @note   只在任务上下文调用。🔴 INT_CTRL=0x01 是**电平**中断：
  *         INT_STA 有挂起位时 PA15 持续为有效电平，EXTI 清完立刻又触发，
  *         不清就是中断风暴。放任务里清是因为写 I2C 不能在 ISR 里做。
  */
static void touch_int_clear(void)
{
    uint8_t intsta = 0U;

    /* 先读一次：有挂起才写，省掉每轮无谓的 I2C 写。
     * 顺便清掉 FIFO_OFLOW 这类粘滞标志。 */
    if (touch_reg_read(STMPE811_REG_INT_STA, &intsta) != BSP_OK)
    {
        return;
    }

    if (intsta != 0U)
    {
        (void)touch_reg_write(STMPE811_REG_INT_STA, 0xFFU);
    }
}

BSP_Status_t BSP_Touch_ReadRaw(BSP_Touch_Raw_t *raw)
{
    uint16_t rx = 0U;
    uint16_t ry = 0U;

    if (raw == NULL)
    {
        return BSP_ERR_PARAM;
    }
    if (s_ready == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    if (touch_detect() == 0U)
    {
        /* 没触摸：仍要清中断挂起位，否则电平中断会风暴 */
        touch_int_clear();
        return BSP_OK;      /* 没触摸不算错，raw 内容保持原样 */
    }
    if (touch_pick_raw(&rx, &ry) != BSP_OK)
    {
        touch_int_clear();
        return BSP_ERR_HAL;
    }

    raw->raw_x = rx;
    raw->raw_y = ry;

    touch_int_clear();
    return BSP_OK;
}

BSP_Status_t BSP_Touch_Read(BSP_Touch_State_t *state)
{
    uint16_t rx  = 0U;
    uint16_t ry  = 0U;
    uint16_t px  = 0U;
    uint16_t py  = 0U;
    uint32_t sum_x = 0U;
    uint32_t sum_y = 0U;
    uint16_t n     = 0U;
    uint16_t i     = 0U;
    uint8_t  hit   = 0U;

    if (state == NULL)
    {
        return BSP_ERR_PARAM;
    }
    if (s_ready == 0U)
    {
        state->pressed = 0U;
        return BSP_ERR_NOT_INIT;
    }

    state->pressed = 0U;

    /* ---- ① 检测 + 采样（BSP_TOUCH_AVG_SAMPLES 次） ---- */
    for (i = 0U; i < BSP_TOUCH_AVG_SAMPLES; i++)
    {
        if (touch_detect() == 0U)
        {
            /* 中途松开就停止累积，但已采到的样本不丢 —— 快速滑动时这种
             * 瞬时抖动用已采均值更稳。 */
            break;
        }

        if (touch_pick_raw(&rx, &ry) != BSP_OK)
        {
            touch_int_clear();
            return BSP_ERR_HAL;
        }

        sum_x += (uint32_t)rx;
        sum_y += (uint32_t)ry;
        n++;
    }

    /* 🔴 无论有没有读到点都要清一次中断挂起位（电平中断，不清即风暴） */
    touch_int_clear();

    if (n == 0U)
    {
        state->x = s_last_x;
        state->y = s_last_y;
        return BSP_OK;
    }
    rx = (uint16_t)(sum_x / (uint32_t)n);
    ry = (uint16_t)(sum_y / (uint32_t)n);

#if BSP_TOUCH_LOG_RAW
    APP_Printf("[TOUCH] raw: x=%u y=%u\r\n", (unsigned)rx, (unsigned)ry);
#endif

    /* ② 换算成屏幕坐标 */
    touch_apply_cal(rx, ry, &px, &py);

    /* ③ 抖动过滤：位移太小就保持上次坐标。
     *   ⚠️ 用绝对差之和而非欧氏距离 —— 省一个开方，电阻屏精度只有 4~5 像素。 */
    {
        uint16_t dx = (px > s_last_x) ? (uint16_t)(px - s_last_x)
                                      : (uint16_t)(s_last_x - px);
        uint16_t dy = (py > s_last_y) ? (uint16_t)(py - s_last_y)
                                      : (uint16_t)(s_last_y - py);

        if ((uint16_t)(dx + dy) > (uint16_t)BSP_TOUCH_JITTER_PX)
        {
            s_last_x = px;
            s_last_y = py;
        }
        hit = 1U;
    }

    state->x       = s_last_x;
    state->y       = s_last_y;
    state->pressed = hit;

    return BSP_OK;
}

uint8_t BSP_Touch_IsReady(void)
{
    return s_ready;
}

/**
  * @brief  载入运行期校准系数
  *
  * @note   🔴 后四个参数不是可选项：方向由它们决定。本屏 X 反向，
  *         若固定把 raw 最小值映射到 0，整块屏会左右镜像。
  */
void BSP_Touch_SetCalibration(uint16_t x_raw_min, uint16_t x_raw_max,
                              uint16_t y_raw_min, uint16_t y_raw_max,
                              uint16_t x_at_min, uint16_t x_at_max,
                              uint16_t y_at_min, uint16_t y_at_max)
{
    uint32_t x_span;
    uint32_t y_span;

    if ((x_raw_min == x_raw_max) || (y_raw_min == y_raw_max))
    {
        BSP_LOG("TOUCH cal: rejected, min == max");
        return;
    }

    x_span = (uint32_t)((x_raw_max > x_raw_min) ?
                        (x_raw_max - x_raw_min) : (x_raw_min - x_raw_max));
    y_span = (uint32_t)((y_raw_max > y_raw_min) ?
                        (y_raw_max - y_raw_min) : (y_raw_min - y_raw_max));

    /* 跨度太小说明采点失败，强行接受会把整屏坐标压到几个像素内 */
    if ((x_span < 200U) || (y_span < 200U))
    {
        BSP_LOG("TOUCH cal: rejected, span too small (X=%lu Y=%lu, need >=200)",
                (unsigned long)x_span, (unsigned long)y_span);
        return;
    }

    s_cal_x_raw_min = x_raw_min;
    s_cal_x_raw_max = x_raw_max;
    s_cal_y_raw_min = y_raw_min;
    s_cal_y_raw_max = y_raw_max;
    s_cal_x_at_min  = x_at_min;
    s_cal_x_at_max  = x_at_max;
    s_cal_y_at_min  = y_at_min;
    s_cal_y_at_max  = y_at_max;
    s_cal_valid     = 1U;

    BSP_LOG("TOUCH cal: applied  X raw[%u..%u] -> screen[%u..%u], "
            "Y raw[%u..%u] -> screen[%u..%u]",
            (unsigned)x_raw_min, (unsigned)x_raw_max,
            (unsigned)x_at_min, (unsigned)x_at_max,
            (unsigned)y_raw_min, (unsigned)y_raw_max,
            (unsigned)y_at_min, (unsigned)y_at_max);
}

uint8_t BSP_Touch_IsCalibrated(void)
{
    return s_cal_valid;
}

uint8_t BSP_Touch_WaitEvent(uint32_t timeout_ms)
{
    TickType_t wait;

    if (s_ready == 0U)
    {
        return 0U;
    }

    /* 首次等待时建信号量并放行中断。本函数只在任务上下文调用，调度器已启动，
     * 进临界区是安全的（Init 里不能建，见 BSP_Touch_Init 的说明）。 */
    if (s_sem == NULL)
    {
        s_sem = xSemaphoreCreateBinaryStatic(&s_sem_obj);
        if (s_sem == NULL)
        {
            return 0U;
        }

        __HAL_GPIO_EXTI_CLEAR_IT(BSP_TOUCH_INT_PIN);
        HAL_NVIC_EnableIRQ(BSP_TOUCH_INT_EXTI_IRQn);
    }

    wait = (timeout_ms == 0xFFFFFFFFU) ? portMAX_DELAY
                                       : pdMS_TO_TICKS(timeout_ms);

    if (xSemaphoreTake(s_sem, wait) != pdTRUE)
    {
        return 0U;
    }


    while (xSemaphoreTake(s_sem, 0U) == pdTRUE)
    {
        /* 丢弃积压 token：它们只表示"曾经有过中断"，不代表"现在有触摸" */
    }

    return 1U;
}

void BSP_Touch_EXTI_Handler(void)
{
    BaseType_t woken = pdFALSE;

    if ((s_ready == 0U) || (s_sem == NULL))
    {
        return;
    }

    /* 清标志必须最先做：清晚了，清完瞬间来的新边沿会把标志重新置 1，
     * 退出后立刻再进 —— EXTI 经典中断风暴。 */
    __HAL_GPIO_EXTI_CLEAR_IT(BSP_TOUCH_INT_PIN);

    (void)xSemaphoreGiveFromISR(s_sem, &woken);
    portYIELD_FROM_ISR(woken);
}

/**
  * @brief  GPIO EXTI 统一分发（覆盖 HAL 的 __weak 版本）
  *
  * @note   ⚠️ 本函数是**全局唯一**的弱符号，整个工程只能有一份强定义。
  *         将来加第 3 个 EXTI 源（如 P1 的 MPU6050 INT）就在此处加分支，
  *         不要在新模块里再定义一次 —— 会 multiple definition。
  *
  * @note   运行在中断上下文，只能做极短的事情。
  */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == BSP_TOUCH_INT_PIN)
    {
        BSP_Touch_EXTI_Handler();
        return;
    }

    if (GPIO_Pin == BSP_KEY_B1_PIN)
    {
        BSP_KEY_EXTI_Handler();
        return;
    }

    /* 其余引脚不用：MEMS_INT1/INT2 走 EXTI 事件模式，不会进这里 */
}

/************************ (C) COPYRIGHT *****END OF FILE****/

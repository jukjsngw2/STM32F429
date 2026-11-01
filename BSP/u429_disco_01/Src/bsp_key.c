/**
  ******************************************************************************
  * @file    bsp_key.c
  * @brief   板载按键 B1（PA0）实现，含软件消抖状态机。
  ******************************************************************************
  *
  * 【消抖原理：为什么要"稳定一段时间才认"】
  *
  *   机械按键按下瞬间，金属触点会弹跳，电平在 5~20ms 内反复跳变：
  *
  *     理想:  ─────┐           ┌─────
  *                 └───────────┘
  *     实际:  ─────┐┌┐┌─┐┌──────┐┌─┐┌─────
  *                 └┘└┘ └┘      └┘ └┘
  *
  *   如果不处理，一次按下会被识别成 3~5 次。常见三种消抖方法：
  *
  *   ① 延时法：检测到变化后 delay(20)，再读一次确认
  *      缺点：**阻塞** 20ms，期间 CPU 什么都干不了。不推荐。
  *
  *   ② 状态机法（本实现）：每次调用比较当前电平与上次稳定值，
  *      只有"连续稳定超过 20ms"才认账。完全不阻塞。
  *
  *   ③ 定时器 + 中断：最精确，但要占一个 TIM。等 P2 有 RTOS 时再看。
  *
  *   本实现选 ②，因为它在裸机 while 循环和 RTOS 任务里都能用。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_key.h"

/* Private types -------------------------------------------------------------*/

/**
  * @brief  单个按键的消抖状态
  * @note   每个按键独立一份，将来加按键只需要扩数组。
  */
typedef struct
{
    uint8_t  stable_state;      /**< 已确认的稳定状态：1=按下，0=松开 */
    uint8_t  last_raw;          /**< 上次采样到的原始电平（1=按下） */
    uint32_t last_change_tick;  /**< 原始电平最后一次变化的时刻 */
    uint8_t  initialized;       /**< 防止未 Init 就用了随机值 */
} BSP_KEY_Ctx_t;

/* Private variables ---------------------------------------------------------*/

/** @brief 每个按键的上下文 */
static BSP_KEY_Ctx_t s_key_ctx[BSP_KEY_COUNT];

/* Private function prototypes -----------------------------------------------*/

/**
  * @brief  读按键原始电平（未消抖）
  * @retval 1 = 按下（低电平），0 = 松开
  */
static uint8_t key_read_raw(BSP_KEY_Id_t id)
{
    if (id != BSP_KEY_B1)
    {
        return 0U;
    }

    /* active-low：读回 RESET 表示按下 */
    return (HAL_GPIO_ReadPin(BSP_KEY_B1_PORT, BSP_KEY_B1_PIN) == BSP_KEY_LEVEL_PRESSED)
           ? 1U : 0U;
}

/**
  * @brief  把引脚重配为"输入 + 内部上拉"
  * @note   覆盖 CubeMX 的 `GPIO_MODE_EVT_RISING` + `GPIO_NOPULL`。
  *         详见 bsp_key.h 文件头的坑 1、坑 2。
  */
static void key_reconfigure_pin(void)
{
    GPIO_InitTypeDef init = {0};

    init.Pin   = BSP_KEY_B1_PIN;
    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_PULLUP;        /* 板上无外部上拉，必须用内部上拉 */
    init.Speed = GPIO_SPEED_FREQ_LOW;

    HAL_GPIO_Init(BSP_KEY_B1_PORT, &init);
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化按键
  * @retval BSP_OK
  */
BSP_Status_t BSP_KEY_Init(void)
{
    uint32_t i;

    /* ---- 关键：把 PA0 从事件模式改成普通输入 + 上拉 ----
     * CubeMX 生成的是 GPIO_MODE_EVT_RISING，那种模式读不到电平。
     * 本板 NVIC 里没有使能 EXTI0 中断，所以改掉它不会影响任何已有功能。 */
    key_reconfigure_pin();

    /* ---- 状态机初值 ----
     * 用当前真实电平作为初始稳定状态，否则上电瞬间如果按键正被按住，
     * 会被误判成一次"按下事件"。 */
    for (i = 0U; i < (uint32_t)BSP_KEY_COUNT; i++)
    {
        uint8_t raw = key_read_raw((BSP_KEY_Id_t)i);

        s_key_ctx[i].stable_state     = raw;
        s_key_ctx[i].last_raw         = raw;
        s_key_ctx[i].last_change_tick = HAL_GetTick();
        s_key_ctx[i].initialized      = 1U;
    }

    BSP_LOG("KEY init: B1(PA0) input+pullup, debounce %ums, now %s",
            (unsigned)BSP_KEY_DEBOUNCE_MS,
            s_key_ctx[BSP_KEY_B1].stable_state ? "PRESSED" : "RELEASED");

    return BSP_OK;
}

/**
  * @brief  读按键当前是否按下（已消抖）
  * @retval 1 = 按下，0 = 松开
  * @note   只读状态，不推进状态机。推进由 BSP_KEY_GetEvent 负责。
  */
uint8_t BSP_KEY_IsPressed(BSP_KEY_Id_t id)
{
    if ((id >= BSP_KEY_COUNT) || (!s_key_ctx[id].initialized))
    {
        return 0U;
    }

    return s_key_ctx[id].stable_state;
}

/**
  * @brief  取按键事件（推进消抖状态机）
  * @retval BSP_KEY_EVENT_NONE / PRESS / RELEASE
  *
  * 【状态机怎么走】
  *   每次调用：
  *     ① 采样原始电平 raw
  *     ② 如果 raw 与上次不同 → 记录变化时刻，更新 last_raw
  *     ③ 如果 raw 与 stable 不同，且已经稳定超过 DEBOUNCE_MS
  *        → 更新 stable，返回对应事件
  *     ④ 否则返回 NONE
  *
  *   举例（DEBOUNCE=20ms，每 10ms 调一次）：
  *     t=0    raw=0 stable=0            → NONE
  *     t=10   raw=1 stable=0 (刚变)     → NONE   （抖动中）
  *     t=20   raw=0 stable=0 (又变回)   → NONE   （抖动中）
  *     t=30   raw=1 stable=0 (稳定10ms)  → NONE   （还不够 20ms）
  *     t=40   raw=1 stable=0 (稳定20ms)  → PRESS  ✅
  */
BSP_KEY_Event_t BSP_KEY_GetEvent(BSP_KEY_Id_t id)
{
    BSP_KEY_Ctx_t *ctx;
    uint8_t  raw;
    uint32_t now;

    if ((id >= BSP_KEY_COUNT) || (!s_key_ctx[id].initialized))
    {
        return BSP_KEY_EVENT_NONE;
    }

    ctx = &s_key_ctx[id];
    raw = key_read_raw(id);
    now = HAL_GetTick();

    /* ② 原始电平发生变化：重置计时器 */
    if (raw != ctx->last_raw)
    {
        ctx->last_raw         = raw;
        ctx->last_change_tick = now;
        return BSP_KEY_EVENT_NONE;      /* 正在抖动，这次不算 */
    }

    /* ③ 电平已经稳定，但还没被"认账" */
    if (raw != ctx->stable_state)
    {
        if ((now - ctx->last_change_tick) >= BSP_KEY_DEBOUNCE_MS)
        {
            ctx->stable_state = raw;

            return (raw != 0U) ? BSP_KEY_EVENT_PRESS : BSP_KEY_EVENT_RELEASE;
        }
    }

    return BSP_KEY_EVENT_NONE;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

/**
  ******************************************************************************
  * @file    bsp_key.c
  * @brief   板载按键 B1（PA0）—— EXTI 唤醒 + 任务侧 20ms 采样消抖 + 静态队列。
  ******************************************************************************
  *
  * 【数据流】
  *   EXTI 双沿中断 → 清标志 → portYIELD_FROM_ISR 叫醒任务（就这 3 步）
  *        │
  *        ▼
  *   任务在 BSP_KEY_WaitEvent() 里每 2ms 采样一次：
  *   电平变了吗？→ 变了就重置计时 → 稳够 20ms？→ 和上次确认值不同？
  *        │
  *        ▼  是 → 确认"按下"，压一个事件进队列 → WaitEvent 返回
  *
  * 【为什么中断只负责叫醒，不做判断】
  *   B1 是 active-high，松手是下降沿。如果状态推进依赖"中断来过了"
  *   （旧版 if (pending == 0) return;），一旦某次边沿被丢掉，
  *   状态就永久卡死 —— 这正是"按一下就失效"的根因。
  *   现在中断开不开只影响响应快慢，不影响正确性。
  *
  * 【电路：高电平有效】 详见 bsp_key.h 的 BSP_KEY_LEVEL_PRESSED
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_key.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

/* Private types -------------------------------------------------------------*/

/**
  * @brief  单键运行时状态（只有任务侧读写，中断不碰）
  */
typedef struct
{
    uint8_t  last_raw;      /**< 上次采样到的原始电平 */
    uint8_t  stable;        /**< 已确认电平：1 = 按下 */
    uint32_t stable_tick;   /**< 电平最后一次变化的时刻 */
} BSP_KEY_Ctx_t;

/* Private variables ---------------------------------------------------------*/

static BSP_KEY_Ctx_t  s_key_ctx[BSP_KEY_COUNT];
static uint8_t        s_ready = 0U;

/* 静态队列：不消耗 configTOTAL_HEAP_SIZE，创建也不会因 heap 不足失败 */
static StaticQueue_t  s_queue_obj;
static uint8_t        s_queue_buf[BSP_KEY_QUEUE_SIZE * sizeof(uint8_t)];
static QueueHandle_t  s_queue = NULL;

/* Private functions ---------------------------------------------------------*/

/** @brief 读原始电平，1 = 按下 */
static uint8_t key_read_raw(BSP_KEY_Id_t id)
{
    (void)id;   /* 本板只有 B1；留参数是为了加键时不改函数体 */

    return (HAL_GPIO_ReadPin(BSP_KEY_B1_PORT, BSP_KEY_B1_PIN) == BSP_KEY_LEVEL_PRESSED)
           ? 1U : 0U;
}

/**
  * @brief  采样一次并推进状态机（必须在任务上下文调用）
  * @retval 1 = 本次确认了"按下"事件；0 = 无事件
  * @note   算法与经典写法一致：电平变化就重置计时，
  *         稳定超过 BSP_KEY_DEBOUNCE_MS 才认账。
  *
  *         ⚠️ 不能加"有边沿才推进"的门槛（旧版 if (pending == 0) return）。
  *         松手是下降沿，单上升沿配置下根本没有中断可等，
  *         一加就永久卡在"已按下"。
  */
static uint8_t key_settle(BSP_KEY_Id_t id)
{
    BSP_KEY_Ctx_t *ctx = &s_key_ctx[id];
    uint8_t        raw = key_read_raw(id);

    /* 电平还在跳：窗口重新计时，等它稳住 */
    if (raw != ctx->last_raw)
    {
        ctx->last_raw    = raw;
        ctx->stable_tick = HAL_GetTick();
        return 0U;
    }

    /* 稳住了，但还没稳够 20ms */
    if ((HAL_GetTick() - ctx->stable_tick) < BSP_KEY_DEBOUNCE_MS)
    {
        return 0U;
    }

    /* 稳够久：与已确认值比对，真变了才算数 */
    if (raw == ctx->stable)
    {
        return 0U;
    }

    ctx->stable = raw;

    return (raw != 0U) ? 1U : 0U;   /* 只在按下侧产生事件 */
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_KEY_Init(void)
{
    BSP_KEY_Ctx_t *ctx = &s_key_ctx[BSP_KEY_B1];

    s_ready = 0U;

    /* ① 清状态。stable 一律从 0 起：上电没按键就是松开态 */
    ctx->last_raw    = 0U;
    ctx->stable      = 0U;
    ctx->stable_tick = HAL_GetTick();

    /* ② 建静态队列（重复 Init 只清空，不重建） */
    if (s_queue == NULL)
    {
        s_queue = xQueueCreateStatic(BSP_KEY_QUEUE_SIZE, sizeof(uint8_t),
                                     s_queue_buf, &s_queue_obj);
        if (s_queue == NULL)
        {
            BSP_LOG("KEY: xQueueCreateStatic failed");
            return BSP_ERR_HAL;
        }
    }
    else
    {
        (void)xQueueReset(s_queue);
    }

    /* ③ 清挂起位，避免使能瞬间误触发一次 */
    __HAL_GPIO_EXTI_CLEAR_IT(BSP_KEY_B1_PIN);

    /* ④ 设优先级并开中断（唯一一处运行期写寄存器） */
    HAL_NVIC_SetPriority(BSP_KEY_B1_EXTI_IRQn, BSP_KEY_IRQ_PRIORITY, 0U);
    HAL_NVIC_EnableIRQ(BSP_KEY_B1_EXTI_IRQn);

    s_ready = 1U;

    return BSP_OK;
}

BSP_KEY_Event_t BSP_KEY_WaitEvent(BSP_KEY_Id_t id, uint32_t timeout_ms)
{
    uint8_t    dummy;
    uint32_t   elapsed  = 0U;
    uint8_t    infinite = (timeout_ms == 0xFFFFFFFFU) ? 1U : 0U;

    if ((s_ready == 0U) || (id >= BSP_KEY_COUNT))
    {
        return BSP_KEY_EVENT_NONE;
    }

    for (;;)
    {
        /* 先采样：中断只是让 xQueueReceive 早点返回，状态推进靠这一步 */
        if (key_settle(id) != 0U)
        {
            dummy = 1U;
            (void)xQueueSend(s_queue, &dummy, 0U);
        }

        /* 队列有货说明按下已确认 */
        if (xQueueReceive(s_queue, &dummy, pdMS_TO_TICKS(BSP_KEY_POLL_MS)) == pdPASS)
        {
            return BSP_KEY_EVENT_PRESS;
        }

        if (infinite != 0U)
        {
            continue;
        }

        elapsed += BSP_KEY_POLL_MS;
        if (elapsed >= timeout_ms)
        {
            return BSP_KEY_EVENT_NONE;
        }
    }
}

uint8_t BSP_KEY_IsPressed(BSP_KEY_Id_t id)
{
    if ((s_ready == 0U) || (id >= BSP_KEY_COUNT))
    {
        return 0U;
    }

    (void)key_settle(id);   /* 顺手采样，保证读到最新状态 */

    return s_key_ctx[id].stable;
}

void BSP_KEY_EXTI_Handler(void)
{
    if (s_ready == 0U)
    {
        return;
    }

    /* 清标志必须最先做：晚一步的话，清完瞬间来的新边沿会把标志重新置 1，
     * 退出后立刻再进 —— EXTI 经典中断风暴。 */
    __HAL_GPIO_EXTI_CLEAR_IT(BSP_KEY_B1_PIN);

    /* 叫醒任务去采样。不关中断、不读电平、不做判断。
     * 抖动期间多进几次也只是几条指令，代价可忽略。 */
    portYIELD_FROM_ISR(pdTRUE);
}

/************************ (C) COPYRIGHT *****END OF FILE****/

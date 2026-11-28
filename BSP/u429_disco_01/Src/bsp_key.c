/**
  ******************************************************************************
  * @file    bsp_key.c
  * @brief   板载按键 B1（PA0）—— EXTI 唤醒 + 任务侧 20ms 采样消抖 + 静态队列。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  * 🔴 中断只负责叫醒，不参与判断：B1 是 active-high，松手是下降沿。若状态推进
  *    依赖"中断来过了"，一旦某个边沿被丢掉状态就永久卡死 —— 这正是"按一下就
  *    失效"的根因。现在中断只影响响应快慢，不影响正确性。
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

/** @brief 按键 -> 端口/引脚。顺序必须与 BSP_KEY_Id_t 一致 */
typedef struct
{
    GPIO_TypeDef *port;
    uint16_t      pin;
} BSP_KEY_Hw_t;

/* Private variables ---------------------------------------------------------*/

static const BSP_KEY_Hw_t s_key_hw[BSP_KEY_COUNT] =
{
    { BSP_KEY_B1_PORT,    BSP_KEY_B1_PIN    },
    { BSP_KEY_UP_PORT,    BSP_KEY_UP_PIN    },
    { BSP_KEY_DOWN_PORT,  BSP_KEY_DOWN_PIN  },
    { BSP_KEY_LEFT_PORT,  BSP_KEY_LEFT_PIN  },
    { BSP_KEY_RIGHT_PORT, BSP_KEY_RIGHT_PIN },
    { BSP_KEY_OK_PORT,    BSP_KEY_OK_PIN    },
};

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
    return (HAL_GPIO_ReadPin(s_key_hw[id].port, s_key_hw[id].pin) == BSP_KEY_LEVEL_PRESSED)
           ? 1U : 0U;
}

/**
  * @brief  采样一次并推进状态机（必须在任务上下文调用）
  * @retval 1 = 本次确认了"按下"事件；0 = 无事件
  * @note   ⚠️ 不能加"有边沿才推进"的门槛：松手是下降沿，单上升沿配置下
  *         根本没有中断可等，一加就永久卡在"已按下"。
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
    uint32_t i;

    s_ready = 0U;

    /* ① 清状态。stable 一律从 0 起：上电没按键就是松开态 */
    for (i = 0U; i < (uint32_t)BSP_KEY_COUNT; i++)
    {
        s_key_ctx[i].last_raw    = 0U;
        s_key_ctx[i].stable      = 0U;
        s_key_ctx[i].stable_tick = HAL_GetTick();
    }

    /* ② 队列**不在这里建**。本函数可能在调度器启动前被调用，
     *    而 xQueueCreateStatic 内部要进 taskENTER_CRITICAL() —— 那时
     *    uxCriticalNesting 是 0xAAAAAAAA，退出后不恢复中断，BASEPRI 卡在 0x50，
     *    TIM6/HAL_Delay/I2C 超时全部失效。改由 WaitEvent 首次调用时懒创建。
     *    重复 Init 只清空已有队列。 */
    if (s_queue != NULL)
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
    /* 单键就是"mask 里只有它"的特例，实现走同一份 */
    if ((uint32_t)id >= (uint32_t)BSP_KEY_COUNT)
    {
        return BSP_KEY_EVENT_NONE;
    }

    return BSP_KEY_WaitAny(BSP_KEY_MASK(id), NULL, timeout_ms);
}

BSP_KEY_Event_t BSP_KEY_WaitAny(uint32_t mask, BSP_KEY_Id_t *out_id, uint32_t timeout_ms)
{
    uint8_t  id_byte;
    uint32_t elapsed  = 0U;
    uint8_t  infinite = (timeout_ms == 0xFFFFFFFFU) ? 1U : 0U;
    uint32_t i;

    if ((s_ready == 0U) || (mask == 0U))
    {
        return BSP_KEY_EVENT_NONE;
    }

    /* 队列懒创建：本函数只在任务上下文调用，此时调度器已启动，
     * 建队列进临界区是安全的（Init 里不能建，见 BSP_KEY_Init 的说明）。 */
    if (s_queue == NULL)
    {
        s_queue = xQueueCreateStatic(BSP_KEY_QUEUE_SIZE, sizeof(uint8_t),
                                     s_queue_buf, &s_queue_obj);
        if (s_queue == NULL)
        {
            BSP_LOG("KEY: xQueueCreateStatic failed");
            return BSP_KEY_EVENT_NONE;
        }
    }

    for (;;)
    {
        /* 把 mask 里所有键各采样一次。队列里存**键号**而不是"有事件"的哑元 ——
         * 只存 1 的话，多键共用队列时会把 A 键的事件当成 B 键的。 */
        for (i = 0U; i < (uint32_t)BSP_KEY_COUNT; i++)
        {
            if ((mask & BSP_KEY_MASK(i)) == 0U)
            {
                continue;
            }

            if (key_settle((BSP_KEY_Id_t)i) != 0U)
            {
                id_byte = (uint8_t)i;
                (void)xQueueSend(s_queue, &id_byte, 0U);
            }
        }

        /* 中断只是让 xQueueReceive 早点返回，状态推进靠上面这一步 */
        if (xQueueReceive(s_queue, &id_byte, pdMS_TO_TICKS(BSP_KEY_POLL_MS)) == pdPASS)
        {
            /* 正常只会取到 mask 内的键；万一另一路等待者留了别的，丢弃重等 */
            if (((uint32_t)id_byte < (uint32_t)BSP_KEY_COUNT) &&
                ((mask & BSP_KEY_MASK(id_byte)) != 0U))
            {
                if (out_id != NULL)
                {
                    *out_id = (BSP_KEY_Id_t)id_byte;
                }

                return BSP_KEY_EVENT_PRESS;
            }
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

const char *BSP_KEY_Name(BSP_KEY_Id_t id)
{
    static const char *const names[BSP_KEY_COUNT] =
    {
        "B1", "UP", "DOWN", "LEFT", "RIGHT", "OK"
    };

    if ((uint32_t)id >= (uint32_t)BSP_KEY_COUNT)
    {
        return "?";
    }

    return names[id];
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

uint8_t BSP_KEY_ReadRaw(BSP_KEY_Id_t id)
{
    if (id >= BSP_KEY_COUNT)
    {
        return 0U;
    }

    /* ⚠️ 这里**不检查 s_ready**，也**不碰状态机**：
     *    "按住 B1 上电进入校准"发生在 BSP_KEY_Init() 之前 ——
     *    那时 s_ready 还是 0，但 GPIO 早由 MX_GPIO_Init() 配好了，读得到。
     *    唯一的代价是没有消抖，调用方自己连采几次即可。 */
    return key_read_raw(id);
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
    portYIELD_FROM_ISR(pdTRUE);}

/************************ (C) COPYRIGHT *****END OF FILE****/

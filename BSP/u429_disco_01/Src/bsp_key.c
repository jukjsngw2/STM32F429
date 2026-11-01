/**
  ******************************************************************************
  * @file    bsp_key.c
  * @brief   板载按键 B1（PA0）实现 —— EXTI 中断 + 时间戳消抖 + 环形队列。
  ******************************************************************************
  *
  * 【整体数据流】
  *
  *   按键抖动 ──> EXTI 边沿中断 ──> 记录时刻、关自身中断、置"待确认"标志
  *                                        │
  *   (20ms 后) 第一次 GetEvent 调用 ─────> 读稳定电平，与上次确认值比对
  *                                        │
  *                              变了 ──> 写入环形队列 ──> 重新开 EXTI 中断
  *
  * 【为什么中断里不做消抖，而是关中断等 20ms】
  *
  *   中断里不能 delay —— 会阻塞所有同级及更低优先级中断，20ms 对系统是灾难。
  *   所以中断只做三件事：记录时间戳、关掉自己的 EXTI 中断、置标志，然后立刻返回。
  *
  *   关掉 EXTI 中断的妙处：这 20ms 内无论怎么抖都不会再进中断，
  *   等于用"关闭中断"代替了"延时等待"，CPU 一秒都不浪费。
  *
  *   代价是要有人在 20ms 后来"收尾"。这一步放在 GetEvent 里 ——
  *   反正上层本来就要定期取事件，顺手就把收尾做了，不需要额外定时器。
  *
  * 【队列为什么用环形数组而不是 FreeRTOS Queue】
  *
  *   B0.2 阶段 App_Main() 跑在 osKernelStart() 之前，调度器还没启动，
  *   此时调 xQueueSendFromISR 行为未定义。用纯 C 环形数组没有这个约束，
  *   裸机和 RTOS 下都能跑。等 B0.4 迁移到真正的任务后，
  *   可以把这个队列换成 osMessageQueue，但接口不用变。
  *
  *   注意：环形数组在"中断写、主循环读"模式下，只需保证写指针
  *   和读指针各自只被一方修改，就是无锁安全的。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_key.h"

/* Private types -------------------------------------------------------------*/

/**
  * @brief  单个按键的运行时状态
  */
typedef struct
{
    /* ---- 中断侧写入（volatile，因为 ISR 和主循环都碰）---- */
    volatile uint8_t  pending;         /**< 1 = 有边沿待确认 */
    volatile uint32_t pending_tick;    /**< 边沿发生时刻 */

    /* ---- 仅主循环侧访问 ---- */
    uint8_t  stable_state;             /**< 已确认状态：1=按下，0=松开 */
    uint8_t  initialized;              /**< 防止未 Init 就用了随机值 */
} BSP_KEY_Ctx_t;

/**
  * @brief  环形事件队列
  */
typedef struct
{
    BSP_KEY_Event_t buf[BSP_KEY_QUEUE_SIZE];
    volatile uint8_t head;             /**< 写位置，只在中断/收尾路径写 */
    volatile uint8_t tail;             /**< 读位置，只在 GetEvent 里写 */
} BSP_KEY_Queue_t;

/* Private variables ---------------------------------------------------------*/

static BSP_KEY_Ctx_t   s_key_ctx[BSP_KEY_COUNT];
static BSP_KEY_Queue_t s_queue;

/** @brief 队列溢出计数，用于诊断。溢出说明上层取事件太慢 */
static volatile uint32_t s_overflow_count = 0U;

/* Private function prototypes -----------------------------------------------*/

/**
  * @brief  读按键原始电平（未消抖）
  * @retval 1 = 按下（低电平），0 = 松开
  */
static uint8_t key_read_raw(BSP_KEY_Id_t id)
{
    uint16_t pin;

    switch (id)
    {
        case BSP_KEY_B1: pin = BSP_KEY_B1_PIN; break;
        default:         return 0U;
    }

    /* active-low：读回 RESET 表示按下 */
    return (HAL_GPIO_ReadPin(BSP_KEY_B1_PORT, pin) == BSP_KEY_LEVEL_PRESSED) ? 1U : 0U;
}

/**
  * @brief  压入一个事件到队列（在中断上下文里也可能被调用）
  */
static void queue_push(BSP_KEY_Event_t ev)
{
    uint8_t next = (uint8_t)((s_queue.head + 1U) % BSP_KEY_QUEUE_SIZE);

    if (next == s_queue.tail)
    {
        /* 队列满了。丢新事件还是丢旧事件？
         * 这里选"丢新事件"：已有的按下/松开配对更有价值，
         * 丢掉最新的只是少一次响应，不会让状态错乱。 */
        s_overflow_count++;
        return;
    }

    s_queue.buf[s_queue.head] = ev;
    s_queue.head = next;
}

/**
  * @brief  从队列弹一个事件
  * @retval BSP_KEY_EVENT_NONE 队列空
  */
static BSP_KEY_Event_t queue_pop(void)
{
    BSP_KEY_Event_t ev;

    if (s_queue.head == s_queue.tail)
    {
        return BSP_KEY_EVENT_NONE;
    }

    ev = s_queue.buf[s_queue.tail];
    s_queue.tail = (uint8_t)((s_queue.tail + 1U) % BSP_KEY_QUEUE_SIZE);

    return ev;
}

/**
  * @brief  收尾：如果消抖时间已到，确认电平并（必要时）产生事件
  * @note   从 GetEvent 里调用。这是整个驱动唯一"推进状态"的地方。
  */
static void key_settle_if_due(BSP_KEY_Id_t id)
{
    BSP_KEY_Ctx_t *ctx = &s_key_ctx[id];
    uint8_t  now_raw;
    uint32_t edge_tick;

    if (ctx->pending == 0U)
    {
        return;                             /* 没有待确认的边沿 */
    }

    /* 消抖窗口还没满，继续等 */
    if ((HAL_GetTick() - ctx->pending_tick) < BSP_KEY_DEBOUNCE_MS)
    {
        return;
    }

    /* ---- 先取走时刻，再清标志 ----
     * 为什么要先取 edge_tick？
     * 因为清掉 pending 之后，如果正好有新边沿进来，中断会写入
     * 新的 pending_tick。此时我们手上这份 edge_tick 是"旧"的，
     * 后面用它判断"是否还有新边沿"才不会误判。
     *
     * 为什么不用 __disable_irq() 保护？
     *  ① ctx->pending 是单字节/单字变量，Cortex-M4 上对齐访问天然原子
     *  ② __enable_irq() 会**无条件重新开中断**，如果本函数被从
     *     已关中断的上下文（比如另一个 ISR）调用，会意外提前开中断，
     *     反而制造新问题
     *  ③ 即使这个瞬间来了新边沿，也只是把 pending 重新置 1，
     *     下一轮会再处理一次，不丢事件
     * 所以老老实实"读-清-读"就够了，反而更安全。 */
    edge_tick = ctx->pending_tick;
    ctx->pending = 0U;

    now_raw = key_read_raw(id);

    if (now_raw != ctx->stable_state)
    {
        ctx->stable_state = now_raw;
        queue_push((now_raw != 0U) ? BSP_KEY_EVENT_PRESS : BSP_KEY_EVENT_RELEASE);
    }

    /* ---- 重新打开 EXTI 中断 ----
     * 中断里把它关了，这里必须开回来，否则按键"只灵一次"。
     *
     * 但如果刚才（清标志之后）又有新边沿进来，pending 已经是 1 了，
     * 那就不该开中断 —— 让下一轮把这新边沿处理完再开，
     * 否则会在抖动未定时又进中断，白费一次。 */
    if (ctx->pending == 0U)
    {
        HAL_NVIC_EnableIRQ(BSP_KEY_B1_EXTI_IRQn);
    }
    else
    {
        /* 有新边沿插队：刷新时刻，让它的消抖窗口从这里重新计 */
        ctx->pending_tick = edge_tick;
    }
}

/**
  * @brief  校验引脚配置（不修改，只报警）
  * @note   CubeMX 已经配对了（PA0 = GPIO_Input + GPIO_PULLUP）。
  *         这里只确认它没被改坏，发现问题就让人去改 .ioc，
  *         而不是在运行期偷偷覆盖 —— 那样会掩盖真实错误。
  */
static void key_check_pin_config(void)
{
    uint32_t moder = (BSP_KEY_B1_PORT->MODER >> 0U) & 0x3U;
    uint32_t pupdr = (BSP_KEY_B1_PORT->PUPDR >> 0U) & 0x3U;

    if (moder != 0x0U)      /* 00 = INPUT */
    {
        BSP_LOG("KEY: PA0 MODER=%lu, expect 0 (INPUT). Fix it in .ioc!",
                (unsigned long)moder);
    }
    if (pupdr != 0x1U)      /* 01 = PULLUP */
    {
        BSP_LOG("KEY: PA0 PUPDR=%lu, expect 1 (PULLUP). Fix it in .ioc!",
                (unsigned long)pupdr);
    }
}

/**
  * @brief  把 PA0 配成"双沿触发中断"并打开 NVIC
  * @note   为什么是双沿？
  *         只配上升沿的话，松开检测不到；只配下降沿的话，只能测按下。
  *         我们要的是"按下 + 松开"两个事件，所以两沿都要。
  *
  *         ⚠️ 注意 CubeMX 默认的 `GPIO_EXTI0` 是"单沿"，本函数改成双沿。
  *            这是运行期修改**中断触发方式**，不是改引脚模式，
  *            属于必要的补充配置（CubeMX 不提供双沿选项时只能这么做）。
  */
static void key_config_exti(void)
{
    GPIO_InitTypeDef init = {0};

    init.Pin   = BSP_KEY_B1_PIN;
    init.Mode  = GPIO_MODE_IT_RISING_FALLING;   /* 双沿 */
    init.Pull  = GPIO_PULLUP;
    init.Speed = GPIO_SPEED_FREQ_LOW;

    HAL_GPIO_Init(BSP_KEY_B1_PORT, &init);

    /* 清掉可能残留的挂起标志，否则一开中断就立刻误触发一次 */
    __HAL_GPIO_EXTI_CLEAR_IT(BSP_KEY_B1_PIN);

    HAL_NVIC_SetPriority(BSP_KEY_B1_EXTI_IRQn, BSP_KEY_IRQ_PRIORITY, 0U);
    HAL_NVIC_EnableIRQ(BSP_KEY_B1_EXTI_IRQn);
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_KEY_Init(void)
{
    uint32_t i;
    uint32_t settle_start;
    uint8_t  idle_raw;

    /* ---- 队列清空 ----
     * 必须做！否则静态变量虽然初值为 0，但重新初始化（比如软复位）后
     * 可能残留旧事件，导致上电就冒出一个莫名的 PRESS。 */
    s_queue.head = 0U;
    s_queue.tail = 0U;
    s_overflow_count = 0U;

    /* ---- 校验 CubeMX 的配置有没有被改坏 ---- */
    key_check_pin_config();

    /* ---- 等电平建立 ----
     * 刚上电时引脚内部电容要几个周期才被上拉充满，立刻读会读到 0。
     * 这正是第一版误判成"上电就按着"的原因。等 2ms 足够。 */
    settle_start = HAL_GetTick();
    while ((HAL_GetTick() - settle_start) < 2U)
    {
        /* 空等。此刻 TIM6 时基已在跑（HAL_Init 里启动的），HAL_GetTick 有效。 */
    }

    /* ---- 自检：静止时必须读到高电平 ----
     * 读到低电平说明极性假设错了（板上按键可能是 active-high），
     * 或者上拉根本没生效。这种时候不报错，后面就表现为"按键没反应"，
     * 白白浪费大量时间排查。 */
    idle_raw = key_read_raw(BSP_KEY_B1);

    /* ---- 初始化上下文 ----
     * ⚠️ stable_state 一律置为"静止时的实际电平"。
     *    此时已经等过 2ms，电平是可信的。
     *    如果静止就是松开（正常情况），stable_state = 0，正确。
     *    如果静止读到按下，说明极性有问题，下面会报错返回。 */
    for (i = 0U; i < (uint32_t)BSP_KEY_COUNT; i++)
    {
        s_key_ctx[i].pending      = 0U;
        s_key_ctx[i].pending_tick = 0U;
        s_key_ctx[i].stable_state = 0U;    /* 这个循环里只有 1 个键，下面单独处理 */
        s_key_ctx[i].initialized  = 1U;
    }

    if (idle_raw != 0U)
    {
        BSP_LOG("KEY: PA0 reads LOW at rest -> polarity/pull-up problem");
        BSP_LOG("KEY: check if B1 connects to VCC (active-high) instead of GND");
        /* 注意：不返回错误！这样上层还能跑，只是按键无效。
         * 但要把 initialized 清掉，让 GetEvent 恒返回 NONE。 */
        s_key_ctx[BSP_KEY_B1].initialized = 0U;
        return BSP_ERR_ID;
    }

    /* ---- 配置 EXTI 双沿中断 ---- */
    key_config_exti();

    BSP_LOG("KEY init: B1(PA0) EXTI dual-edge, priority %u, debounce %ums, idle=RELEASED",
            (unsigned)BSP_KEY_IRQ_PRIORITY,
            (unsigned)BSP_KEY_DEBOUNCE_MS);

    return BSP_OK;
}

BSP_KEY_Event_t BSP_KEY_GetEvent(BSP_KEY_Id_t id)
{
    BSP_KEY_Event_t ev;

    if ((id >= BSP_KEY_COUNT) || (!s_key_ctx[id].initialized))
    {
        return BSP_KEY_EVENT_NONE;
    }

    /* ---- 先做消抖收尾（可能是这次调用刚好满了 20ms）----
     * 顺序不能反：必须先收尾，再弹队列。
     * 否则刚确认的事件要等到下一次调用才能拿到，凭空多 10ms 延迟。 */
    key_settle_if_due(id);

    ev = queue_pop();

    return ev;
}

uint8_t BSP_KEY_IsPressed(BSP_KEY_Id_t id)
{
    if ((id >= BSP_KEY_COUNT) || (!s_key_ctx[id].initialized))
    {
        return 0U;
    }

    /* 也顺手收尾一次，保证读到的是最新确认状态 */
    key_settle_if_due(id);

    return s_key_ctx[id].stable_state;
}

void BSP_KEY_EXTI_Handler(void)
{
    BSP_KEY_Ctx_t *ctx = &s_key_ctx[BSP_KEY_B1];

    if (ctx->initialized == 0U)
    {
        return;
    }

    /* ---- 中断里只做三件事，尽快返回 ----
     *   ① 记录边沿时刻
     *   ② 置"待确认"标志
     *   ③ 关掉自己的 EXTI 中断，屏蔽接下来 20ms 的抖动
     *
     * 真正的电平确认留到 GetEvent 里做（那里可以安全读电平，
     * 中断里读也无所谓，但确认逻辑放一起更清晰）。 */
    ctx->pending_tick = HAL_GetTick();
    ctx->pending      = 1U;

    HAL_NVIC_DisableIRQ(BSP_KEY_B1_EXTI_IRQn);

    /* 清掉 EXTI 挂起位。不清的话退出中断后立刻会再进一次，
     * 变成无限中断风暴 —— 这是 EXTI 最经典的坑。 */
    __HAL_GPIO_EXTI_CLEAR_IT(BSP_KEY_B1_PIN);
}

/**
  * @brief  队列溢出次数（诊断用）
  * @retval 累加值
  * @note   正常应为 0。持续增长说明上层取事件太慢，需要调大
  *         BSP_KEY_QUEUE_SIZE 或加快轮询。
  */
uint32_t BSP_KEY_GetOverflowCount(void)
{
    return s_overflow_count;
}

/**
  * @brief  HAL 的 EXTI 回调（覆盖 hal_gpio.c 里的 __weak 版本）
  * @param  GPIO_Pin 触发中断的引脚（可能来自任意 GPIO 口）
  * @note   调用链：
  *           EXTI0_IRQHandler (stm32f4xx_it.c)
  *             → HAL_GPIO_EXTI_IRQHandler()   ← 已清 EXTI 标志
  *               → HAL_GPIO_EXTI_Callback()   ← 就是这里
  *
  *         注意标志已经在 HAL_GPIO_EXTI_IRQHandler 里清过了，
  *         这里不需要再清一次。但 BSP_KEY_EXTI_Handler 里清了一次也无害
  *         （重复清是安全的，只是多余）。保留是为了让 BSP 层自洽：
  *         即使有人绕过 HAL 直接调 BSP_KEY_EXTI_Handler，也不会中断风暴。
  */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == BSP_KEY_B1_PIN)
    {
        BSP_KEY_EXTI_Handler();
    }
}

/************************ (C) COPYRIGHT *****END OF FILE****/

/**
  ******************************************************************************
  * @file    app_tasks.c
  * @brief   App 任务函数体 + 静态创建。
  ******************************************************************************
  *
  * 任务的创建 → App_TasksCreate()，由 freertos.c 的 USER CODE BEGIN RTOS_THREADS
  * 段调用；参数在 app_tasks.h。⚠️ 不登记到 .ioc 任务表（CubeMX 私有格式，手改会坏）。
  *
  * 静态分配的理由：CubeMX 给 defaultTask 的栈占掉 heap 一大块，App 的任务走
  * xTaskCreateStatic 把 TCB 和栈放进 .bss，不抢 heap，创建也不会失败。
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>
#include "app_tasks.h"
#include "app_retarget.h"       /* APP_Printf —— 带锁的 printf */
#include "bsp_key.h"
#include "bsp_led.h"
#include "bsp_lcd.h"
#include "bsp_touch.h"
#include "bsp_gyro.h"
#include "app_lvgl.h"           /* App_LVGL_Process / APP_UI_TICK_MS */
#include "cmsis_os.h"

/* 任务句柄。CubeMX 只保留 defaultTaskHandle，这三个归 App 层 */
osThreadId AppKeyTaskHandle   = NULL;
osThreadId AppHeartTaskHandle = NULL;
osThreadId AppTouchTaskHandle = NULL;

/** @brief 触摸任务写给 LVGL 的当前触点（详见 app_tasks.h 的说明） */
App_TouchPoint_t g_touch_point = { 0U, 0U, 0U };

/* Private define ------------------------------------------------------------*/

/**
  * @brief UI 任务的基础节拍（ms）
  * @note  🔴 B0.7 起从 100ms 降到 10ms：本任务现在同时驱动 LVGL。
  *        LVGL 的刷新周期 LV_DISP_DEF_REFR_PERIOD = 16ms，
  *        10ms 的轮询能保证"该刷新的时刻"最多晚一个节拍被发现。
  *
  *        为什么不取 5ms：lv_timer_handler() 内部自己比较时间戳决定
  *        要不要刷新，5ms 轮询只是多出无意义的函数调用开销。
  *
  *        ⚠️ 所有周期都由本宏分频得到（见下面三个 TICKS 宏），
  *           改这里就够，不要再去逐条改 if 里的取模常数。
  */
#define HEART_TICK_MS           APP_UI_TICK_MS

#define HEARTBEAT_TICKS         (APP_HEARTBEAT_MS / HEART_TICK_MS)  /* 50 → 500ms */
#define ALIVE_TICKS             (APP_ALIVE_LOG_MS / HEART_TICK_MS)  /* 1000 → 10s */
#define GYRO_LOG_TICKS          (1000U / HEART_TICK_MS)             /* 100 → 1s */

/**
  * @brief 触摸指示方块的边长（像素）
  * @note  取奇数 9 是为了让触点落在方块正中心（-4 ~ +4）。
  *        ⚠️ 仅 app_touch_draw_mark() 使用，该函数 B0.7c 起已不再调用，
  *           保留这段是为了随时能把画点逻辑接回去。
  */
#define TOUCH_MARK_SIZE         9U

/** @brief 触摸指示方块颜色 */
#define TOUCH_MARK_COLOR        BSP_COLOR_YELLOW

/* Private variables ---------------------------------------------------------*/

/** @brief 静态 TCB 与栈（放 .bss，不消耗 heap） */
static StaticTask_t s_key_tcb;
static StaticTask_t s_heart_tcb;
static StaticTask_t s_touch_tcb;

static StackType_t  s_key_stack[APP_TASK_STACK_KEY_WORDS];
static StackType_t  s_heart_stack[APP_TASK_STACK_HEART_WORDS];
static StackType_t  s_touch_stack[APP_TASK_STACK_TOUCH_WORDS];

/* Private function prototypes -----------------------------------------------*/

static uint8_t app_task_is_ready(osThreadId id, const char *name);
static void    app_key_on_press(void);

/* B0.7c 起不再调用，保留备用。unused 属性只为压掉 -Wunused-function，
 * 不接回去时不能删——删了就等于把"绕开 LVGL 单独验证触摸"的手段丢了。 */
static void    app_touch_draw_mark(uint16_t x, uint16_t y) __attribute__((unused));
static void    app_touch_erase_mark(uint16_t x, uint16_t y) __attribute__((unused));

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  按键任务：阻塞等事件，来了就处理
  * @note   函数名与签名不要改 —— app_tasks.h 里有声明，改成 static 会链接失败。
  */
void StartAppKeyTask(void const *argument)
{
    (void)argument;

    APP_Printf("[TASK] %s started (prio %u, stack %u B)\r\n",
           APP_TASK_NAME_KEY,
           (unsigned)APP_TASK_PRIO_KEY,
           (unsigned)APP_TASK_STACK_KEY_BYTES);

    for (;;)
    {
        /* 永久阻塞：没按键时本任务不占 CPU。内部每 2ms 醒一次做消抖采样。 */
        if (BSP_KEY_WaitEvent(BSP_KEY_B1, 0xFFFFFFFFU) != BSP_KEY_EVENT_NONE)
        {
            app_key_on_press();
        }
    }
}

/**
  * @brief  触摸任务：EXTI 信号量唤醒 → 读点 → 在触点上画方块
  *
  * @note   🔴 按住期间靠 osDelay 轮询而非信号量驱动：手指按住不动时
  *         STMPE811 不产生新边沿（PA15 是边沿输出），只等信号量会
  *         "按住不动就再也不刷新"。松开后回到等信号量的零开销状态。
  *
  * @note   ⚠️ `BSP_Touch_Read()` 不可重入（内部有 static last_x/last_y），
  *         所以**只能这一个任务调**。将来 LVGL 也要读触摸时，应由本任务
  *         把坐标塞给 LVGL 的输入设备回调，而不是各读各的。
  */
void StartAppTouchTask(void const *argument)
{
    BSP_Touch_State_t ts;
    uint32_t read_cnt = 0U;      /* 读到点的次数，用于误唤醒判定 */

    (void)argument;

    APP_Printf("[TASK] %s started (prio %u, stack %u B)\r\n",
           APP_TASK_NAME_TOUCH,
           (unsigned)APP_TASK_PRIO_TOUCH,
           (unsigned)APP_TASK_STACK_TOUCH_BYTES);

    for (;;)
    {
        if (BSP_Touch_WaitEvent(0xFFFFFFFFU) == 0U)
        {
            continue;
        }

        read_cnt = 0U;

        /* 按住期间连续读点，只更新 g_touch_point，不再直接写显存。
         *
         * 🔴 必须重试，不能一次读不到就 break：EXTI 在手指接触瞬间触发，
         *    但 TSC_CFG=0x9A（4 次平均 + 500µs 建立 + 500µs 转换）意味着
         *    一组数据要 2~3ms 才落进 FIFO。边沿刚到时 FIFO 必然是空的。
         *
         *    ⚠️ 每轮 `BSP_Touch_Read()` 内含最多 4ms 的卡死检测忙等
         *       （STMPE811 硅缺陷规避），所以 3 轮 ≈ 57ms，抬手判定滞后
         *       同样约 57ms。接 LVGL 若发现"快速连点丢第一次"，优先把
         *       APP_TOUCH_READ_RETRY 降到 2 —— 那个 4ms 是防芯片死锁的，不能删。 */
        for (;;)
        {
            uint8_t got = 0U;
            uint8_t retry = 0U;

            for (retry = 0U; retry < APP_TOUCH_READ_RETRY; retry++)
            {
                if ((BSP_Touch_Read(&ts) == BSP_OK) && (ts.pressed != 0U))
                {
                    got = 1U;
                    break;
                }
                osDelay(APP_TOUCH_POLL_MS);
            }

            if (got == 0U)
            {
                break;      /* 连续多次无点 = 真的松开了 */
            }

            read_cnt++;     /* 不能用坐标变化判：按住不动时坐标不变，
                             * 第一次后就不再增长，会被误判成误唤醒 */

            /* 🔴 先写坐标、最后写 pressed：read_cb 可能在任何时刻被调用，
             *    这个顺序保证它看到 pressed=1 时 x/y 已经是新值。 */
            g_touch_point.x       = ts.x;
            g_touch_point.y       = ts.y;
            g_touch_point.pressed = 1U;

            /* 必须让出 CPU，否则同级任务（心跳）永远轮不上 */
            osDelay(APP_TOUCH_POLL_MS);
        }

        /* ---- 松开 ---- */
        g_touch_point.pressed = 0U;

        /* 一个点都没读到 = 这次唤醒没有对应的真实触摸，静默丢弃。
         * ⚠️ 不要用 osDelay 补"确认窗口"，那只会把抬手判定拖得更长。 */
        if (read_cnt == 0U)
        {
            continue;
        }

        APP_Printf("[APP] touch up (%lu reads, last %u,%u)\r\n",
                   (unsigned long)read_cnt,
                   (unsigned)g_touch_point.x, (unsigned)g_touch_point.y);
    }
}

/**
  * @brief  UI 任务：驱动 LVGL 渲染节拍 + 心跳灯 + 存活/陀螺仪日志
  * @note   原名为「心跳任务」，B0.7 起兼管 LVGL。
  *
  * 🔴 为什么把 lv_timer_handler() 放在这里而不是新开一个任务：
  *    ① 已有 2080B 栈，再加一个任务要多一份 TCB + 栈，得不偿失；
  *    ② "界面节拍"与"心跳节拍"本质是同一件事——固定周期驱动；
  *    ③ 本任务优先级 2，低于 defaultTask(3)，printf 不会被截断，
  *       而 LVGL 渲染是纯 CPU 计算，让出一点给别人没有副作用。
  *
  * ⚠️ 栈警告：社区有大量"FreeRTOS 下 LVGL 栈不够直接 HardFault"的案例
  *    （不是栈溢出检测报错，而是跑飞）。本任务 2080B 是估算值，
  *    **第一次实测必须看 alive 日志里 heart 的剩余字节**，
  *    低于 512B 就加大 APP_TASK_STACK_HEART_BYTES，不要犹豫。
  */
void StartAppHeartTask(void const *argument)
{
    uint32_t beat        = 0U;
    uint32_t green_state = 0U;

    (void)argument;

    APP_Printf("[TASK] %s started (prio %u, stack %u B, tick %u ms)\r\n",
           APP_TASK_NAME_HEART,
           (unsigned)APP_TASK_PRIO_HEART,
           (unsigned)APP_TASK_STACK_HEART_BYTES,
           (unsigned)HEART_TICK_MS);

    for (;;)
    {
        /* ⚠️ 相对延时，周期允许漂移。做严格采样节拍（P1 陀螺仪 100Hz）
         *    时必须换 vTaskDelayUntil，别照抄这里。 */
        osDelay(HEART_TICK_MS);
        beat++;

        /* LVGL 节拍：每拍都调（10ms），内部自己判断该不该真刷新。
         * 返回值是"建议距离下次调用的毫秒数"，本设计不依赖它，
         * 因为 osDelay 已经提供了固定节拍。 */
        (void)App_LVGL_Process();

        /* 冒烟测试的统计行，内部按 1s 节流。
         * ⚠️ 用 xTaskGetTickCount() 而不是 osKernelGetTickCount()：
         *    CMSIS-RTOS 包装层里后者被 #if 包住（要求 osKernelInitialize
         *    走 CMSIS 路径），本工程由 CubeMX 直接调 xTaskCreate，
         *    该符号不存在 → implicit declaration。两者语义完全相同。 */
        App_LVGL_UpdateStat((uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS));

        if ((beat % HEARTBEAT_TICKS) == 0U)                 /* 绿灯 500ms 翻转 */
        {
            green_state = (green_state == 0U) ? 1U : 0U;
            (void)BSP_LED_Set(BSP_LED_GREEN,
                              (green_state != 0U) ? BSP_LED_ON : BSP_LED_OFF);
        }

        /* 陀螺仪 1s 一行。带 + 号便于转板子时看方向是否符合右手系。
         * 读一次约 12μs，占用可忽略，不值得为它单开任务。
         *
         * 🔴 B0.7 起改为 GYRO_LOG_TICKS（100 拍）而不是原来的 10 拍：
         *    10 拍在 100ms 节拍下是 1s，但在 10ms 节拍下会变成 100ms 一行，
         *    串口每秒 10 行会挤占 printf 缓冲，还可能让 UI 帧率抖动。
         *    这是"改节拍必查所有取模常数"的典型例子。 */
        if ((beat % GYRO_LOG_TICKS) == 0U)
        {
            BSP_Gyro_Data_t g;

            if (BSP_Gyro_Read(&g) == BSP_OK)
            {
                APP_Printf("[GYRO] %+8.2f %+8.2f %+8.2f dps\r\n",
                           (double)g.x_dps, (double)g.y_dps,
                           (double)g.z_dps);
            }
        }

        if ((beat % ALIVE_TICKS) == 0U)                     /* 存活日志 10s 一行 */
        {
            /* free = 栈高水位剩余字节；持续变小就要加大 APP_TASK_STACK_*_WORDS */
            APP_Printf("[APP] alive: beat=%lu | free key %lu B / heart %lu B / "
                   "touch %lu B\r\n",
                   (unsigned long)beat,
                   (unsigned long)(uxTaskGetStackHighWaterMark(
                                       (TaskHandle_t)AppKeyTaskHandle)
                                   * sizeof(StackType_t)),
                   (unsigned long)(uxTaskGetStackHighWaterMark(
                                       (TaskHandle_t)AppHeartTaskHandle)
                                   * sizeof(StackType_t)),
                   (unsigned long)(uxTaskGetStackHighWaterMark(
                                       (TaskHandle_t)AppTouchTaskHandle)
                                   * sizeof(StackType_t)));
        }
    }
}

/**
  * @brief  创建 App 的三个任务
  * @retval 0 = 成功；1 = 有任务创建失败
  * @note   ⚠️ 栈大小参数是 **word 数**，不是字节。
  */
uint8_t App_TasksCreate(void)
{
    /* 按键优先级最高档(5)：人机输入要灵敏。
     * ⚠️ 不要填 3 —— 那是 defaultTask 的值，占了就变时间片互抢。 */
    AppKeyTaskHandle = (osThreadId)xTaskCreateStatic(
        (TaskFunction_t)StartAppKeyTask,
        APP_TASK_NAME_KEY,
        APP_TASK_STACK_KEY_WORDS,
        NULL,
        (UBaseType_t)APP_TASK_PRIO_KEY,
        s_key_stack,
        &s_key_tcb);

    if (AppKeyTaskHandle == NULL)
    {
        APP_Printf("[TASK] FATAL: create %s failed\r\n", APP_TASK_NAME_KEY);
        return 1U;
    }

    /* 心跳刻意压到 2，**低于 defaultTask 的 3**：它要 printf（一次几百字节），
     * 低于 all 才不会中途被截断。⚠️ 以前填 3，日志会被切碎。 */
    AppHeartTaskHandle = (osThreadId)xTaskCreateStatic(
        (TaskFunction_t)StartAppHeartTask,
        APP_TASK_NAME_HEART,
        APP_TASK_STACK_HEART_WORDS,
        NULL,
        (UBaseType_t)APP_TASK_PRIO_HEART,
        s_heart_stack,
        &s_heart_tcb);

    if (AppHeartTaskHandle == NULL)
    {
        APP_Printf("[TASK] FATAL: create %s failed\r\n", APP_TASK_NAME_HEART);
        (void)vTaskDelete((TaskHandle_t)AppKeyTaskHandle);   /* 回滚已建的那个 */
        AppKeyTaskHandle = NULL;
        return 1U;
    }

    /* 触摸与按键同级：都是对人机输入的响应，且平时都阻塞着不占 CPU */
    AppTouchTaskHandle = (osThreadId)xTaskCreateStatic(
        (TaskFunction_t)StartAppTouchTask,
        APP_TASK_NAME_TOUCH,
        APP_TASK_STACK_TOUCH_WORDS,
        NULL,
        (UBaseType_t)APP_TASK_PRIO_TOUCH,
        s_touch_stack,
        &s_touch_tcb);

    if (AppTouchTaskHandle == NULL)
    {
        APP_Printf("[TASK] FATAL: create %s failed\r\n", APP_TASK_NAME_TOUCH);
        /* 回滚前两个，避免"半创建"状态 */
        (void)vTaskDelete((TaskHandle_t)AppHeartTaskHandle);
        (void)vTaskDelete((TaskHandle_t)AppKeyTaskHandle);
        AppHeartTaskHandle = NULL;
        AppKeyTaskHandle   = NULL;
        return 1U;
    }

    APP_Printf("[TASK] created (static): %s prio=%u stack=%uB, "
           "%s prio=%u stack=%uB, %s prio=%u stack=%uB, heap free %u B\r\n",
           APP_TASK_NAME_KEY,   (unsigned)APP_TASK_PRIO_KEY,
           (unsigned)APP_TASK_STACK_KEY_BYTES,
           APP_TASK_NAME_HEART, (unsigned)APP_TASK_PRIO_HEART,
           (unsigned)APP_TASK_STACK_HEART_BYTES,
           APP_TASK_NAME_TOUCH, (unsigned)APP_TASK_PRIO_TOUCH,
           (unsigned)APP_TASK_STACK_TOUCH_BYTES,
           (unsigned)xPortGetFreeHeapSize());

    return 0U;
}

/**
  * @brief  任务句柄检查 —— 抓"freertos.c 里 App_TasksCreate() 那行被删了"
  * @retval App_Status_t
  */
App_Status_t App_StartTasks(void)
{
    if ((app_task_is_ready(AppKeyTaskHandle,   APP_TASK_NAME_KEY)   == 0U) ||
        (app_task_is_ready(AppHeartTaskHandle, APP_TASK_NAME_HEART) == 0U) ||
        (app_task_is_ready(AppTouchTaskHandle, APP_TASK_NAME_TOUCH) == 0U))
    {
        return APP_ERR_INIT;
    }

    APP_Printf("[APP] task prio: %s=%u, %s=%u, %s=%u (expect %u / %u / %u)\r\n",
           APP_TASK_NAME_KEY,
           (unsigned)uxTaskPriorityGet((TaskHandle_t)AppKeyTaskHandle),
           APP_TASK_NAME_HEART,
           (unsigned)uxTaskPriorityGet((TaskHandle_t)AppHeartTaskHandle),
           APP_TASK_NAME_TOUCH,
           (unsigned)uxTaskPriorityGet((TaskHandle_t)AppTouchTaskHandle),
           (unsigned)APP_TASK_PRIO_KEY,
           (unsigned)APP_TASK_PRIO_HEART,
           (unsigned)APP_TASK_PRIO_TOUCH);

    return APP_OK;
}

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  B1 按下时做的事
  * @note   翻转而不是"按住亮、松开灭"：后者不亮时分不清是按键没读到
  *         还是 LED 坏了。每次按都明确翻转，配合串口打印能立刻分清
  *         是输入问题还是输出问题。
  */
static void app_key_on_press(void)
{
    (void)BSP_LED_Toggle(BSP_LED_RED);

    APP_Printf("[APP] B1 pressed\r\n");
}

/**
  * @brief  在触点画一个方块
  * @param  x,y  触点
  * @note   边界夹紧由 BSP_LCD_FillSquare() 负责，触点靠近边缘也不会越界。
  *
  * @note   🔴 B0.7c 起**不再调用**，保留仅作备用手段。
  *         它直接写帧缓冲，与 LVGL 的局部刷新相冲突：LVGL 下一帧会把它
  *         覆盖掉，同时和 DMA2D 抢 FMC 总线。触摸点位现在走
  *         `g_touch_point` 交给 LVGL 的 read_cb。
  *         只在 LVGL 出问题、需要绕开它单独验证"触摸读点通不通"时
  *         临时在 StartAppTouchTask 里接回去。
  */
static void app_touch_draw_mark(uint16_t x, uint16_t y)
{
    (void)BSP_LCD_FillSquare(x, y, TOUCH_MARK_SIZE, TOUCH_MARK_COLOR);
}

/**
  * @brief  擦掉触点方块（画成黑色）
  * @note   同 app_touch_draw_mark：B0.7c 起不再调用，保留备用。
  *         ⚠️ 依赖"背景纯黑"这个前提，铺了背景图后会留下黑方块。
  */
static void app_touch_erase_mark(uint16_t x, uint16_t y)
{
    (void)BSP_LCD_FillSquare(x, y, TOUCH_MARK_SIZE, BSP_COLOR_BLACK);
}

/**
  * @brief  单个句柄的可用性检查
  * @retval 1 = 可用
  */
static uint8_t app_task_is_ready(osThreadId id, const char *name)
{
    if (id == NULL)
    {
        APP_Printf("[APP] FATAL: task '%s' was not created.\r\n", name);
        APP_Printf("[APP] Check: Core/Src/freertos.c -> USER CODE BEGIN RTOS_THREADS "
               "must call App_TasksCreate().\r\n");
        return 0U;
    }
    return 1U;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

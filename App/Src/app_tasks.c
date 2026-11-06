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
#include "app_ui.h"             /* App_UI_Update / g_gyro_sample */
#include "app_sd_card.h"        /* App_SDCard_SelfTest（比赛任务③） */
#include "cmsis_os.h"

/* 任务句柄。CubeMX 只保留 defaultTaskHandle，这三个归 App 层 */
osThreadId AppKeyTaskHandle   = NULL;
osThreadId AppHeartTaskHandle = NULL;
osThreadId AppTouchTaskHandle = NULL;
osThreadId AppSdTaskHandle    = NULL;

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

/**
  * @brief 陀螺仪采样 + 串口日志的节拍分频
  * @note  B0.7d 起采样频率由 UI 需求决定：每 30ms 一次（≈33Hz），
  *        正好卡在下限 95Hz 的 ODR 之下，每次读到的都是新样本。
  *        🔴 10ms 一拍时不能整除，会用 (beat * TICK) % SAMPLE_MS 判断，
  *           不能用取模分频（100 拍 = 1s 那套在这里不成立）。
  *
  *        ⚠️ ODR 只有 95Hz，**采样不能比 10.5ms 更快**，否则同一帧被读两次，
  *           曲线会出现周期性平台。UI 端 APP_UI_SAMPLE_MS 也是 30 的约束。
  */
#define GYRO_SAMPLE_TICKS       (APP_UI_SAMPLE_MS / HEART_TICK_MS)  /* 3 → 30ms */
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

/* SD 自检任务的栈和 TCB 跟着开关一起编译，关掉时不占 .bss（省 1116 B） */
#if APP_SD_SELFTEST_ENABLE
static StaticTask_t s_sd_tcb;
static StackType_t  s_sd_stack[APP_TASK_STACK_SD_WORDS];
#endif

/**
  * @brief 零偏（原始 LSB），开机标定后取一次，之后只读
  * @note  🔴 **必须有这一份缓存**，不能每拍去调 BSP_Gyro_GetBiasLsb：
  *        B0.7d 的 bug 正是出在这里 —— 当时直接把 g.raw_* 存进 g_gyro_sample，
  *        raw 是"芯片输出了什么"，**没有扣零偏**，于是界面标题写着 CAL、
  *        显示的数字却是 RAW。零偏标定本身一直是对的（BSP_Gyro_Read 的 *_dps
  *        确实扣了），只是 UI 那条路径拿的是 raw，把标定结果整个绕过去了。
  *
  *        B0.7e 之前的版本看不出这个错，因为那时零偏恒为 0，raw 与扣过的值相等。
  */
static int32_t s_bias_lsb[3] = { 0, 0, 0 };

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
    uint32_t now_ms      = 0U;

    /* 节拍的时间账本：下一次该醒的时刻（tick），逐次累加而非"从现在起延时" */
    TickType_t next_wake = xTaskGetTickCount();

    (void)argument;

    APP_Printf("[TASK] %s started (prio %u, stack %u B, tick %u ms)\r\n",
           APP_TASK_NAME_HEART,
           (unsigned)APP_TASK_PRIO_HEART,
           (unsigned)APP_TASK_STACK_HEART_BYTES,
           (unsigned)HEART_TICK_MS);

    for (;;)
    {
        /* 🔴 B0.7d 起改成"绝对节拍"：本任务现在给 chart 喂数据，chart 的横轴
         *    默认把每次 set_next_value 当成等间隔采样。用相对延时 osDelay 的话，
         *    每拍都会叠加 lv_timer_handler 的耗时（几百 µs 到几 ms 不等），
         *    10ms 的实际周期会漂成 11~13ms，曲线时间轴越跑越偏，
         *    而且 beat 与真实时间脱钩，下面 (beat * HEART_TICK_MS) 算出的
         *    "现在几毫秒"就不准了。
         *
         * 🔴 这里**不能直接用 vTaskDelayUntil**：本工程的 FreeRTOSConfig.h
         *    （CubeMX 生成，不手改）里 INCLUDE_vTaskDelayUntil = 0，
         *    那个函数根本不会编进库里，链接报 undefined reference。
         *    下面用 osDelay(剩余时间) 补足到 next_wake，效果等价：
         *      · 正常时 剩余 ≈ 10ms，与 osDelay(10) 一样；
         *      · 本拍超时了（比如一次长刷新）剩余为 0，立刻进下一拍而不补偿，
         *        避免"补拍"造成连续空转。 */
        {
            TickType_t now_t = xTaskGetTickCount();

            next_wake += pdMS_TO_TICKS(HEART_TICK_MS);

            if ((int32_t)(next_wake - now_t) > 0)
            {
                osDelay((uint32_t)((next_wake - now_t) * portTICK_PERIOD_MS));
            }
            else
            {
                next_wake = now_t;      /* 已经落后，从当前时刻重新起算 */
            }
        }

        beat++;
        now_ms = (uint32_t)beat * HEART_TICK_MS;

        /* LVGL 节拍：每拍都调（10ms），内部自己判断该不该真刷新。
         * 返回值是"建议距离下次调用的毫秒数"，本设计不依赖它，
         * 因为上面已经用手写的绝对节拍保证了严格周期。 */
        (void)App_LVGL_Process();

        /* 冒烟测试的 flush 统计行。界面里没有这个 label 时函数内部会直接返回，
         * 保留调用是为了随时能把冒烟测试切回来观察刷新耗时。 */
        App_LVGL_UpdateStat(now_ms);

        /* ---- 陀螺仪采样：每 30ms 一次，读到 → 推给界面 ----
         * 🅿️ 应用化预留：加上 g_app_foreground 判断。
         *    现在它恒为 APP_FG_GYRO，所以这段行为和 B0.7d 完全一致；
         *    将来加了 Launcher，回到主屏时下面整块采样自然停掉 ——
         *    不用再去改这里，由切屏逻辑改 g_app_foreground 即可。 */
        if ((g_app_foreground == APP_FG_GYRO) &&
            ((now_ms % APP_UI_SAMPLE_MS) < HEART_TICK_MS))
        {
            BSP_Gyro_Data_t g;

            if (BSP_Gyro_Read(&g) == BSP_OK)
            {
                /* 🔴 存**扣过零偏**的 LSB，不是 raw_*。
                 *    这一点踩过坑：B0.7d 存的是 raw_*，导致界面上的 bar/chart/数值
                 *    全部是未扣零偏的原始值，标定结果根本没进 UI（标题却显示 CAL）。
                 *    现在减一次整数零偏，raw_* 仍然留在 BSP_Gyro_Data_t 里作诊断凭证。 */
                g_gyro_sample.x     = (int16_t)((int32_t)g.raw_x - s_bias_lsb[0]);
                g_gyro_sample.y     = (int16_t)((int32_t)g.raw_y - s_bias_lsb[1]);
                g_gyro_sample.z     = (int16_t)((int32_t)g.raw_z - s_bias_lsb[2]);
                g_gyro_sample.valid = 1U;
            }
            else
            {
                /* 🔴 失败时刻意**不写** raw：保持上一次的值（曲线看不出断点），
                 *    只把 valid 清 0，让 App_UI_Update 整帧跳过。
                 *    如果这里清零，SPI 偶尔一次失败就会在曲线上留一个尖刺，
                 *    而 300 点的窗口要 9 秒才冲掉它。 */
                g_gyro_sample.valid = 0U;
            }

            /* 🔴 必须在同一拍里立刻推：中间若隔着 lv_timer_handler，
             *    g_gyro_sample 会被下一次采样覆盖，界面拿到的就是跳帧的数据。
             *    App_UI_Update 内部自己按 APP_UI_SAMPLE_MS 节流，
             *    这里每 30ms 调一次，正好每次都放行。 */
            App_UI_Update();
        }

        if ((beat % HEARTBEAT_TICKS) == 0U)                 /* 绿灯 500ms 翻转 */
        {
            green_state = (green_state == 0U) ? 1U : 0U;
            (void)BSP_LED_Set(BSP_LED_GREEN,
                              (green_state != 0U) ? BSP_LED_ON : BSP_LED_OFF);
        }

        /* 陀螺仪串口日志 1s 一行。带 + 号便于转板子时看方向是否符合右手系。
         * 🅿️ 同样受前台状态约束：不在陀螺仪应用里就别刷这行日志，
         *    否则将来加了别的应用，串口会被无关数据淹掉。
         * 🔴 打印的是 g_gyro_sample（**已扣零偏**），与界面显示同源。
         *    B0.7e 之前这里打的是 raw，静止时能看到 -0.6 dps 之类的固定偏移，
         *    容易被误判成"标定失效"，其实只是这一行没扣零偏。 */
        if ((g_app_foreground == APP_FG_GYRO) && ((beat % GYRO_LOG_TICKS) == 0U))
        {
            APP_Printf("[GYRO] %+8.2f %+8.2f %+8.2f dps\r\n",
                       (double)g_gyro_sample.x * BSP_GYRO_SENSITIVITY,
                       (double)g_gyro_sample.y * BSP_GYRO_SENSITIVITY,
                       (double)g_gyro_sample.z * BSP_GYRO_SENSITIVITY);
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

#if APP_SD_SELFTEST_ENABLE
/**
  * @brief  SD 卡读写自检任务（比赛任务③）
  * @note   **一次性任务**：跑完自检就 vTaskDelete(NULL) 自杀，之后不再占 CPU。
  *
  *         🔴 为什么必须单开一个任务，而不是在 App_Init() 里调：
  *            `f_mount()` 会走到 `USER_initialize()` → `BSP_SD_Init()` →
  *            `HAL_Delay()`。调度器启动前 uwTick 是冻的，HAL_Delay 不返回，
  *            主流程会永久卡死在那儿，连任务都创建不出来。
  *
  *         🔴 为什么优先级最低（1）：
  *            自检含 SD 初始化（10~300ms）+ 若干文件操作，全程几十万次
  *            SPI 轮询。放到高优先级会让界面卡顿。慢一点没人在意，
  *            屏幕卡一下用户立刻能感觉到。
  */
void StartAppSdTask(void const *argument)
{
    App_SDCard_Info_t info;
    BSP_Status_t      ret;

    (void)argument;

    APP_Printf("[TASK] %s started (prio %u, stack %u B)\r\n",
               APP_TASK_NAME_SD,
               (unsigned)APP_TASK_PRIO_SD,
               (unsigned)APP_TASK_STACK_SD_BYTES);

    ret = App_SDCard_SelfTest(&info);

    if (ret == BSP_OK)
    {
        APP_Printf("[SD] RESULT: PASS | %lu MB | mount %lu ms | "
                   "write %lu ms | read %lu ms | %u entries\r\n",
                   (unsigned long)info.capacity_mb,
                   (unsigned long)info.mount_ms,
                   (unsigned long)info.write_ms,
                   (unsigned long)info.read_ms,
                   (unsigned)info.entries);
    }
    else
    {
        /* 失败原因在 App_SDCard_SelfTest 内部已经逐条打过了，
         * 这里只补一行汇总结论，方便日志里一眼扫到。 */
        APP_Printf("[SD] RESULT: FAIL (%s)\r\n", BSP_StatusToStr(ret));
    }

    /* 自杀前把句柄置空，避免别处误用已删除的任务 */
    AppSdTaskHandle = NULL;

    /* 一次性任务，跑完就退。静态分配的栈和 TCB 不会回收，但也不再调度。 */
    vTaskDelete(NULL);
}
#endif /* APP_SD_SELFTEST_ENABLE */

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

#if APP_SD_SELFTEST_ENABLE
    /* SD 自检任务：优先级最低，一次性，跑完自杀。
     * ⚠️ 创建失败不算致命 —— 存储功能缺失不应该让整机起不来，
     *    打个警告继续走（用户至少还能看到陀螺仪界面）。 */
    AppSdTaskHandle = (osThreadId)xTaskCreateStatic(
        (TaskFunction_t)StartAppSdTask,
        APP_TASK_NAME_SD,
        APP_TASK_STACK_SD_WORDS,
        NULL,
        (UBaseType_t)APP_TASK_PRIO_SD,
        s_sd_stack,
        &s_sd_tcb);

    if (AppSdTaskHandle == NULL)
    {
        APP_Printf("[TASK] WARN: create %s failed (SD check skipped)\r\n",
                   APP_TASK_NAME_SD);
    }
#endif /* APP_SD_SELFTEST_ENABLE */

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
    /* ---- 取一次零偏缓存（此时标定已完成，见 app_main 的调用顺序）----
     * 🔴 位置必须在这里而不是任务里：任务启动后 s_bias_lsb 只读，
     *    放在任务第一句也能工作，但那时采样可能已经跑过一拍，
     *    会出现"第一帧还没扣零偏"的瞬间。放在这最干净。
     * ⚠️ 取不到（陀螺仪没初始化）不报错：零偏保持全 0，行为等同未标定。 */
    (void)BSP_Gyro_GetBiasLsb(s_bias_lsb);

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

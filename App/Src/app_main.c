/**
  ******************************************************************************
  * @file    app_main.c
  * @brief   应用层总入口：BSP 初始化编排 + RTOS 任务启动。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  *
  * 【职责边界】只做编排，不写业务：
  *   ✓ 按顺序初始化 BSP 模块并记录结果
  *   ✓ 启动前自检（时基 / 任务句柄）+ 故障停机灯效
  *   ✗ 按键业务 → app_tasks.c；任务划分/优先级 → app_tasks.h + .ioc
  *
  * 【灯效约定】绿慢闪 500ms = 心跳 | 两灯同亮 200ms 一次 = 上电自检
  *             两灯同步快闪 = 故障停机 | 红绿交替 = Error_Handler
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>
#include "app_main.h"
#include "app_tasks.h"
#include "app_touch_cal.h"   /* 触摸四点校准（按住 B1 上电进入） */
#include "main.h"       /* CubeMX 生成的引脚宏 */
#include "bsp_common.h" /* BSP_Status_t / BSP_StatusToStr */
#include "bsp_led.h"
#include "bsp_key.h"
#include "bsp_sdram.h"
#include "bsp_lcd.h"
#include "bsp_touch.h"
#include "bsp_gyro.h"
#include "fps_probe.h"   /* G2 帧率基准，测完把 APP_FPS_PROBE 改回 0 */
#include "app_lvgl.h"    /* B0.7：LVGL 初始化与显示/输入驱动 */
#include "app_ui.h"      /* B0.7d：陀螺仪界面 */
#include "app_lcd_img.h"  /* 比赛任务①：图片取模直显 */
#include "app_lcd_anim.h" /* 比赛任务①：字符动画 */

/* Private types -------------------------------------------------------------*/

/** @brief 一个 BSP 初始化项：表驱动代替五段重复的"调用 + 打印 + 判错" */
typedef struct
{
    const char   *name;
    BSP_Status_t (*init)(void);
    uint8_t       fatal;        /**< 1 = 失败即中止启动；0 = 只警告 */
} AppBspInitItem_t;

/* Private variables ---------------------------------------------------------*/

/**
  * @brief BSP 初始化顺序表
  *
  * @note  顺序有依赖，不能随意调换：
  *          - LED 只依赖 GPIO，最先（后面所有模块失败都要靠它报信）
  *          - 🔴 **SDRAM 必须排在 KEY 之前**：KEY_Init 里的 xQueueCreateStatic()
  *            是 FreeRTOS API，调用后中断被故意关闭直到首个任务运行，
  *            此时依赖 tick 的延时（SDRAM 上电序列要等 100ms）会永久死等。
  *          - SDRAM 必须在 LCD 之前（帧缓冲放在 SDRAM 里）
  *
  *        fatal 语义：LED/SDRAM/LCD 失败 → 致命（没灯没屏等于瞎子）；
  *        KEY/TOUCH/GYRO 失败 → 非致命，任务侧会跳过，不会崩。
  *        ⚠️ 触摸接不上（ERR_ID）先量 I2C3 的 SCL/SDA 上拉，地址是 0x41
  *           （不是官方文档写的 0x82）。
  *        GYRO 目前是占位实现（返回 ERR_NOT_INIT），B0.6 实现后改回 1。
  *
  * 【为什么表里没有 MAX30100 / AHT20 / BMP280 / 编码器】
  *   它们是**外接模块**，不是板上焊死的。四个都可能没接、可能接错脚，
  *   而启动流程不该因为一个可选模块就多花时间（I2C 无应答每个要等 50ms
  *   超时）或者打一堆红字。
  *
  *   这几个的初始化统一由 `app_test_*` 在自检时完成 —— 自检本来就要
  *   Init 一次，启动阶段再 Init 等于重复劳动，而且没人用那个状态。
  *
  *   本表只放**板上固有、缺了就开不了机**的东西（灯、内存、屏、按键、触摸）。
  *   将来某个传感器变成业务必需（比如心率界面），它的 Init 也应该落在
  *   对应任务里，而不是这里 —— 否则会重蹈"开机等它超时"的覆辙。
  */
static const AppBspInitItem_t s_bsp_init_table[] =
{
    { "LED  ", BSP_LED_Init,        1U },
    { "SDRAM", BSP_SDRAM_Init,      1U },
    { "KEY  ", BSP_KEY_Init,        0U },
    { "LCD  ", BSP_LCD_Init,        1U },
    { "TOUCH", BSP_Touch_Init,      0U },
    { "GYRO ", BSP_Gyro_Init,       0U },
};

#define APP_BSP_INIT_COUNT  (sizeof(s_bsp_init_table) / sizeof(s_bsp_init_table[0]))

/** @brief 开机自检里两灯同亮的时长（ms） */
#define APP_SELFTEST_MS     200U

/**
  * @brief 自检判据的下限（ms）—— 低于它视为"tick 没在走"
  * @note  延时由 DWT 保证，理论值 200.00ms；留 1ms 容差给串联的几条指令。
  *        ⚠️ 这个判据同时是**唯一的 tick 存活断言**：elapsed 恒为 0 就说明
  *           TIM6 中断没起来（HAL_Delay 在这种情况下会永久死等）。
  */
#define APP_SELFTEST_MIN_MS 199U

/**
  * @brief 是否在上电时跑 SDRAM 全片自测
  * @note  B0.3 已在实物上验证通过，故默认关闭，免得每次上电多等两三秒。
  *        怀疑 SDRAM 出问题时临时改回 1。
  *
  *        🔴 打开前必须知道：它写满全部 8MB，而 s_bsp_init_table 里
  *           BSP_LCD_Init 排在 BSP_SDRAM_Init 之后 —— 也就是说跑自测时
  *           LTDC 已经在扫描 FB0 了。全片自测会把正在显示的帧缓冲冲掉，
  *           屏幕闪花屏 2~3 秒。不致命，但会吓一跳。
  *           只想验证某个区间（如 LVGL 内存池）请用下面的 APP_SDRAM_POOL_TEST。
  */
#define APP_SDRAM_SELFTEST  0

/**
  * @brief 是否在上电时验证 LVGL 内存池区间（0xD0200000 起 512KB）
  * @note  与全片自测的区别：只动那 512KB，不碰帧缓冲，屏幕不受影响，
  *        耗时约 300ms。用途是回答"P1 阶段能否把 LVGL 池放回 SDRAM"。
  *
  *        ✅ 2026-11-02 已验证通过：4 种图案 × 512KB 全部读写正确，
  *           随即把 LV_MEM_ADR 改回 0xD0200000、LV_MEM_SIZE 改回 512KB。
  *           默认关闭。以后再怀疑 SDRAM 池（界面随机乱码、控件分配失败）
  *           时临时改回 1，比跑全片自测快且不影响屏幕。
  *
  *        ⚠️ 打开时必须在 App_LVGL_Init() **之前**跑：它会覆盖池内容。
  *           当前顺序已满足（测试块在 app_bsp_init_all 之后、LVGL 之前）。
  */
#define APP_SDRAM_POOL_TEST  0

/** @brief LVGL 内存池的规划地址与大小（与 lv_conf.h 的 LV_MEM_ADR/SIZE 对应） */
#define APP_LVGL_POOL_ADDR   0xD0200000UL
#define APP_LVGL_POOL_SIZE   (512UL * 1024UL)

/**
  * @brief 是否在上电时跑帧率基准（G2 判据）
  * @note  跑一次约 70 秒（8 模式 × 10 秒），串口打出结果表。
  *        **测量手段不是功能**，拿到数据填进 docs/projects/B0-bsp.md §6.3
  *        之后就改回 0，免得每次上电白等一分钟。
  *        ⚠️ 只在调度器启动前跑（此时独占 CPU，测出的数字才干净）。
  */
#define APP_FPS_PROBE       0   /* 已实测完成，结果见 docs/projects/B0-bsp.md §6.3 */

/**
  * @brief 是否在上电时故意触发一次 HardFault（G1 判据 5）
  * @note  用途只有一个：验证 BSP_Fault_Handler 能把现场打出来。
  *        改回 1 烧一次，看串口有没有 `*** HARDFAULT ***` 和 PC/CFSR，
  *        确认后就改回 0。
  *
  *        ⚠️ 打开后**永远到不了主循环** —— 一触发就停在死循环里，
  *           必须复位或重新烧录才能继续。这是故意的：复位会丢现场。
  *        ⚠️ 注入点选在 BSP 初始化之后、LVGL 之前：此时串口已就绪
  *           （能打印），但还没建 UI（不会因为界面没刷而误判成"卡在界面"）。
  */
#define APP_FAULT_INJECT    0   /* 判据 5 已验证通过，现场见 B0-bsp.md §8.3 */

/**
  * @brief 比赛任务①：中秋图 + 字符动画**常驻显示**
  * @note  🔴 打开后进死循环，陀螺仪界面不再显示 —— 这就是"一直显示中秋画面"。
  *        优先级高于下面的 APP_LCD_IMG_DEMO，两个都开时本项胜出。
  *        ⚠️ 比赛已结束，默认关闭，恢复正常启动流程。要重看动画改回 1。
  */
#define APP_LCD_ANIM_DEMO   0

/**
  * @brief 比赛任务①：只刷一张静态图然后交回 LVGL（旧方案，默认关）
  * @note  与 APP_LCD_ANIM_DEMO 二选一。留着是为了对比"静态直显"和
  *        "动画直显"两条路径，写文档时两边的耗时数据都要用。
  */
#define APP_LCD_IMG_DEMO    0

/** @brief 图片停留时长（ms）。只影响多张图之间的间隔，单张图时无意义 */
#define APP_LCD_IMG_HOLD    2000U

/**
  * @brief HardFault 注入：执行一条 UDF（未定义指令）
  * @note  🔴 为什么不用"往野地址写" —— 实测踩了两次，都不报错：
  *        ① 0x00000004：Code 区别名窗口，只读，写它确实会总线错…
  *           但 Boot 引脚映射不同时行为不一致，不可靠；
  *        ② 0x20040000：超出 F429ZI 的 192KB SRAM，本以为必崩，
  *           实际**静默丢弃、程序照常往下跑**。
  *
  *        根因在 Cortex-M 的总线互联：**同一个地址区内的空洞**由
  *        "默认从设备"兜住 —— 读回 0、写忽略，不产生任何 fault。
  *        所以"挑一个看着离谱的地址"这条路本身就是不可靠的。
  *
  *        🔴 改用 __builtin_trap()：编译器生成一条 `udf` 指令，
  *        CPU 取指解码时**必然**产生 UNDEFINSTR（UFSR bit0），
  *        与内存映射完全无关。这是唯一不依赖芯片拓扑的触发方式。
  */
#define APP_FAULT_TRIGGER()      __builtin_trap()

/**
  * @brief 故障闪灯的半周期空转次数。168MHz 下约 100~200ms
  * @note  ⚠️ 用空转而非 BSP_DelayUs：本函数存在的场景就是"连内核计数器都
  *        可疑"。DWT 要靠 DEMCR.TRCENA + CTRL.CYCCNTENA 才能开，万一开不起来，
  *        BSP_DelayUs 会退化成空转 —— 那不如这里直接用空转，少一层依赖。
  *        volatile 必须有，否则编译器会把空循环优化掉。
  */
#define APP_HALT_SPIN       500000U

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  打印版本与外设时钟，烧录后能从串口确认跑的是哪一版
  */
static void app_print_banner(void)
{
    BSP_ClockInfo_t clk;

    printf("\r\n[APP] STM32F429 B0.6 (static tasks) v%d.%d.%d\r\n",
           APP_VERSION_MAJOR, APP_VERSION_MINOR, APP_VERSION_PATCH);

    if (BSP_GetClockInfo(&clk) == BSP_OK)
    {
        printf("[APP] SYSCLK = %lu Hz, HCLK = %lu Hz, PCLK2 = %lu Hz\r\n",
               (unsigned long)clk.sysclk_hz,
               (unsigned long)clk.hclk_hz,
               (unsigned long)clk.pclk2_hz);
    }
    else
    {
        printf("[APP] clock info unavailable\r\n");
    }
}

/**
  * @brief  按表依次初始化 BSP 模块
  * @retval APP_OK / APP_ERR_BSP（遇到 fatal 项失败）
  */
static App_Status_t app_bsp_init_all(void)
{
    uint32_t i;

    printf("\r\n[APP] ---- BSP init ----\r\n");

    for (i = 0U; i < APP_BSP_INIT_COUNT; i++)
    {
        const AppBspInitItem_t *item = &s_bsp_init_table[i];
        BSP_Status_t ret = item->init();

        printf("[APP] %s : %s\r\n", item->name, BSP_StatusToStr(ret));

        if ((ret != BSP_OK) && (item->fatal != 0U))
        {
            printf("[APP] %s : !! fatal, aborting init\r\n", item->name);
            return APP_ERR_BSP;
        }
    }

    return APP_OK;
}

/**
  * @brief  开机自检：两灯同亮 200ms 再灭，同时验证时基在走
  * @note   一箭双雕：灯亮不亮 → LED 硬件/极性；延时能返回 → 时基可用。
  *
  *         ⚠️⚠️ **必须在任何 FreeRTOS API 之前调用**：调过 FreeRTOS API 后中断
  *            被故意关闭直到首个任务运行，此时 HAL_Delay 会永久死等。
  *
  *         🔴 延时用 BSP_DelayUs（DWT 周期计数器），不用 HAL_Delay：
  *            本函数存在的意义就是"验证时基到底死没死"，它自己再依赖
  *            uwTick 就成了自证循环 —— 一旦 tick 冻住，这里先死给你看。
  *            精度从 ±30% 提到 ±0%，检测阈值也就敢收紧到 199ms
  *            （原来的空转延时偏快，200ms 可能只跑 150ms，只能放宽判据）。
  */
static uint8_t app_led_selftest(void)
{
    uint32_t t0;
    uint32_t elapsed;

    printf("[APP] LED self-test: both on 200ms\r\n");

    (void)BSP_LED_SetAll(1U);

    t0 = BSP_GetTick();
    BSP_DelayUs(APP_SELFTEST_MS * 1000U);
    elapsed = BSP_GetTick() - t0;

    (void)BSP_LED_SetAll(0U);

    printf("[APP] LED self-test done, elapsed = %lu ms\r\n",
           (unsigned long)elapsed);

    return (elapsed >= APP_SELFTEST_MIN_MS) ? 1U : 0U;
}

/**
  * @brief  故障停机：两灯同步快闪，永不返回
  * @note   ⚠️ 不依赖 tick / 中断 / 串口 —— 时基死了、中断全关了也能跑。
  *         别顺手改成 BSP_DelayMs 或 HAL_Delay。
  *         ⚠️ 只能用在调度器启动之前：死循环不让出 CPU。
  */
static void app_halt_blink(void)
{
    for (;;)
    {
        (void)BSP_LED_SetAll(1U);
        for (volatile uint32_t i = 0U; i < APP_HALT_SPIN; i++) { __NOP(); }

        (void)BSP_LED_SetAll(0U);
        for (volatile uint32_t i = 0U; i < APP_HALT_SPIN; i++) { __NOP(); }
    }
}

/* Exported functions --------------------------------------------------------*/

App_Status_t App_Init(void)
{
    app_print_banner();

    /* ⚠️⚠️ 时基检查必须放在 BSP 初始化**之前**
     *
     * FreeRTOS 规则：任何 API 一旦在调度器启动前被调用，中断就被故意关掉，
     * 直到第一个任务开始执行才恢复。本工程 BSP_KEY_Init() 内部要
     * xQueueCreateStatic()，所以它之后 HAL 时基（uwTick / HAL_Delay）会冻住。
     *
     * 两条纪律：
     *   ① 所有需要"等真实时间"的动作，必须排在第一次 FreeRTOS API 之前
     *   ② 第一次 FreeRTOS API 之后、osKernelStart() 之前，一个字都不要多写
     *
     * 🔴 现在的自检不依赖 tick 也能跑（延时走 DWT），但**放这里依然是对的**：
     *    它是唯一能在 tick 尚未被冻住时确认"TIM6 起来了吗"的地方。 */
    if (app_led_selftest() == 0U)
    {
        printf("[APP] FATAL: HAL tick did not advance during self-test!\r\n");
        app_halt_blink();           /* 两灯同步快闪，永不返回 */
    }

    if (app_bsp_init_all() != APP_OK)
    {
        return APP_ERR_BSP;
    }

    /* ---- 比赛任务①：中秋图 + 字符动画，常驻显示（默认关闭） ----
     * 🔴 位置：**紧跟 BSP 初始化之后**，而不是流程末尾。
     *    App_LCDAnim_RunForever() 一旦进去就永不返回，排在它后面的
     *    陀螺仪标定（1200ms）、LVGL、UI 全都不可能显示出来，纯白耗。
     *    挪到最前面，黑屏只剩 BSP 初始化那 ~490ms。
     *
     * ⚠️ 这是死循环。比赛已结束，开关默认改成 0，恢复正常启动。
     *    要重看动画把 APP_LCD_ANIM_DEMO 改回 1。 */
#if APP_LCD_ANIM_DEMO
    printf("[APP] LCD ANIM: entering forever loop (bypassing gyro/LVGL)\r\n");
    App_LCDAnim_RunForever();

    /* 正常情况下永远到不了这里 */
    printf("[APP] LCD ANIM: stopped\r\n");
#endif

    /* SDRAM 全片自测（默认关闭）。⚠️ 会覆盖全部 8MB，若将来打开，
     * 必须确保它仍排在 BSP_LCD_Init 之前，否则会把帧缓冲冲掉。
     * 不判致命：自测失败日志里有失败的项和地址，比直接停机好排查。 */
#if APP_SDRAM_SELFTEST
    {
        BSP_SDRAM_TestResult_t sdram_ret;

        (void)BSP_SDRAM_SelfTest(&sdram_ret);
    }
#endif

#if APP_SDRAM_POOL_TEST
    {
        BSP_SDRAM_TestResult_t pool_ret;
        BSP_Status_t t0_ret;

        printf("[APP] SDRAM pool test: 0x%08lX + %lu KB\r\n",
               (unsigned long)APP_LVGL_POOL_ADDR,
               (unsigned long)(APP_LVGL_POOL_SIZE / 1024UL));

        t0_ret = BSP_SDRAM_TestRange(APP_LVGL_POOL_ADDR, APP_LVGL_POOL_SIZE,
                                     &pool_ret);
        if (t0_ret == BSP_OK)
        {
            printf("[APP] SDRAM pool: OK (4 patterns x %lu KB)\r\n",
                   (unsigned long)(APP_LVGL_POOL_SIZE / 1024UL));
        }
        else
        {
            printf("[APP] SDRAM pool: FAIL @0x%08lX expect=0x%08lX got=0x%08lX\r\n",
                   (unsigned long)pool_ret.fail_addr,
                   (unsigned long)pool_ret.expected,
                   (unsigned long)pool_ret.actual);
        }
    }
#endif

    /* 触摸校准（可选，上电时按住 B1 触发）。
     * 必须放在任务创建之前：校准期间独占 CPU，且 BSP_Touch_Read() 不可重入。
     * 此处调度器未启动，所以用 BSP_DelayMs（纯空转）而不是 osDelay。 */
    if (APP_TouchCal_CheckBootRequest() != 0U)
    {
        printf("[APP] calibration finished, continuing boot\r\n");
        (void)BSP_LCD_Clear(BSP_COLOR_BLACK);
    }

    /* 帧率基准（G2 判据）。
     * ⚠️ 放在校准之后：校准会画角标，跑基准会把它冲掉。
     * ⚠️ 必须放在任务创建之前：测量期间要求独占 CPU 且无人改 LTDC 地址。 */
#if APP_FPS_PROBE
    FPS_Probe_RunAll();
    (void)BSP_LCD_Clear(BSP_COLOR_BLACK);
#endif

    /* ---- HardFault 注入测试（G1 判据 5，默认关闭）----
     * 位置选在触摸校准之后、零偏标定之前：串口已就绪（能打印现场），
     * 但标定还没跑（不会多等 1.2 秒才发现崩了）。 */
#if APP_FAULT_INJECT
    printf("[APP] FAULT : injecting hard fault now...\r\n");
    APP_FAULT_TRIGGER();
    printf("[APP] FAULT : !! not reached (injection failed)\r\n");
#endif

    /* ---- 陀螺仪零偏标定（B0.7e）----
     * 🔴 位置：LVGL 之前、触摸校准之后。
     *
     *    【为什么在 LVGL 之前】标定阻塞约 1.2 秒。屏还黑着时用户只会觉得
     *    "开机慢一点"；屏亮着而数字不动，看起来就是死机。曾试过挪到界面建好
     *    之后并配一个 "CALIBRATING..." 提示，结论是**做不到**：
     *    lv_label_set_text 只标脏区，真正出图靠 lv_timer_handler() →
     *    refr 定时器 → flush_cb，而这三步跑在 AppHeartTask 里；
     *    调度器要等 App_Main() 返回才启动，标定却在 App_Main() 内部阻塞。
     *    于是 CALIBRATING 存在的时间是 0 微秒 —— 第一次刷新时已经变成 CAL。
     *    要做真进度提示，得把标定拆成分段非阻塞状态机（P1 的事）。
     *
     *    【为什么之前的"温漂"结论是错的】曾把三轴残余 0.3dps 归因于
     *    标定与工作时刻的芯片温差，其实根因是 app_tasks.c 把 raw_* 直接
     *    当 UI 数据用（没扣零偏），零偏标定从没生效过。修掉那个 bug 后，
     *    静置均值三轴归零（X +0.003 / Y +0.023 / Z +0.035，95%CI 全部跨 0），
     *    **与标定放在哪一步无关**。
     *
     * 🔴 顺序约束：
     *   ① 必须在 BSP_Gyro_Init 之后 —— 寄存器没配好，读出来的是垃圾；
     *   ② 必须在调度器启动之前 —— 内部用 BSP_DelayMs 阻塞延时；
     *   ③ 必须在触摸校准之后 —— 校准要独占 CPU 和触摸，不能和标定抢。
     *
     * ⚠️ 失败不中断开机（BSP_ERR_VERIFY 时零偏置 0，姿态会稍漂）：
     *    宁可漂一点，也不要上电停在黑屏上。
     * ⚠️ 标定期间板子必须静止 —— 屏黑着，用户不会去晃，反而是天然的静置窗口。 */
    {
        BSP_Gyro_Bias_t bias;
        float probe[3];

        if (BSP_Gyro_Calibrate(&bias) == BSP_OK)
        {
            printf("[APP] GYRO  : bias calibrated (round %u)\r\n",
                   (unsigned)bias.rounds);

            /* ---- 标定后立刻复测一次（0.6s / 100 点），**只做诊断，不修正** ----
             * 🔴 这里有个反直觉的结论，是被实测数据逼出来的：
             *    复测值会**等于零偏本身**（实测差 6 mdps，小于 1 个 LSB），
             *    因为 BSP_Gyro_SampleRaw 返回的是**原始**均值，不减零偏。
             *    曾经据此判断"标定没扣干净"，于是把复测值叠进零偏做二次修正 ——
             *    这是错的：叠完零偏正好翻倍（Y 轴 -0.639 → -1.278），
             *    因为那个值本来就是零偏，减两次。
             *
             *    正确的读法是：复测值 ≈ 标定值 恰恰**证明标定可信** ——
             *    零偏在秒级尺度上稳定可重复，一次标定就够，不需要反复校。
             *
             * ⚠️ 若复测值与标定值差得远（比如差 1+ dps），才说明标定期板子被碰了，
             *    或者 SPI 读取有问题。这是一个"标定可信度"指标，不是残余量。 */
            if (BSP_Gyro_SampleRaw(100U, probe) == BSP_OK)
            {
                printf("[APP] GYRO  : re-probe %+.3f %+.3f %+.3f dps "
                       "(expect ~= bias, diff = trust)\r\n",
                       (double)probe[0], (double)probe[1], (double)probe[2]);
            }
        }
        else
        {
            printf("[APP] GYRO  : bias calibration failed, using 0\r\n");
        }
    }

    /* ---- LVGL 初始化（B0.7）----
     * 顺序约束（三条都是硬要求）：
     *   ① 在 BSP_LCD_Init 之后 —— draw_buf 虽在内部 SRAM，但 LVGL 堆
     *      (0xD0200000) 与帧缓冲都在 SDRAM，SDRAM 没起来会 BusFault；
     *   ② 在触摸校准之后 —— 校准用裸 BSP 画角标，LVGL 界面盖上去会冲突；
     *   ③ 在调度器启动之前 —— lv_init() 只做内存池与对象链表初始化，
     *      不碰 tick（LV_TICK_CUSTOM 只在 lv_timer_handler 里被读取）。 */
    if (App_LVGL_Init() != APP_OK)
    {
        printf("[APP] LVGL  : !! fatal, aborting init\r\n");
        return APP_ERR_INIT;
    }
    printf("[APP] LVGL  : OK\r\n");

    /* ---- B0.7b 冒烟测试（默认停用，**保留作触摸/刷屏诊断工具**）----
     * 三色块 + 版本号 + flush 统计 + TAP ME 按钮。确认 flush 通路、颜色通道、
     * 坐标偏移都用它。B0.7d 起正式界面顶替它，日常出图问题用新界面验证即可。
     *
     * 🔴 为什么不删：TAP ME 按钮是**最快的触摸链路自检手段**——画一个按钮、
     *    点一下变绿，一次就排除了 I2C 地址、EXTI 边沿、indev read_cb 三处。
     *    接到 P1 之后触摸会参与更多交互，这个工具留着比重新写划算。
     *
     * ⚠️ 要切回冒烟测试：把下面那行取消注释，同时注释掉 App_UI_Create()。
     *    两者不能同时建 —— 它们都往 lv_scr_act() 上挂对象，会叠在一起。
     * ⚠️ 这里只是建对象树，真正画到屏上要等第一个 lv_timer_handler()
     *    （在 UI 任务里），所以建完不延时也不清屏，交给调度器。 */
    /* App_LVGL_SmokeTest(); */

    /* ---- B0.7d 正式界面：陀螺仪三轴数值条 + 三轴曲线 ---- */
    if (App_UI_Create() != 0U)
    {
        printf("[APP] UI     : !! create failed (LVGL not ready)\r\n");
        return APP_ERR_INIT;
    }
    printf("[APP] UI     : OK (gyro bars + chart)\r\n");

    /* ---- 把标定结果显示到标题行 ----
     * ⚠️ 必须在 App_UI_Create() 之后 —— 标题 label 是那时才建出来的。
     * ⚠️ 必须在调度器启动之前 —— 靠主上下文独占 LVGL（此时无并发）。
     * 标定本身早在 LVGL 之前就做完了，这里只是把结果抄到屏幕上。
     * 没有这一步，标题会一直显示 App_UI_Create 里预置的 "RAW"，
     * 而实际上零偏可能已经扣好了 —— 屏幕在骗人。 */
    {
        BSP_Gyro_Bias_t bias;

        (void)BSP_Gyro_GetBias(&bias);
        App_UI_SetCalibState((bias.valid != 0U) ? APP_UI_CAL_DONE
                                                : APP_UI_CAL_FAILED);
    }

#if APP_LCD_IMG_DEMO
    App_LCDImg_PlayAll(APP_LCD_IMG_HOLD);

    /* 把整屏标脏，让 LVGL 在调度器启动后的第一次 lv_timer_handler 里
     * 重画自己。不标脏的话，LVGL 认为屏幕上还是它上次画的内容
     * （它不知道我们用 DMA2D 直接改了帧缓冲），于是什么也不刷，
     * 结果是图片一直留在屏上、界面永远不回来。 */
    lv_obj_invalidate(lv_scr_act());
#endif

    printf("[APP] ---- init done ----\r\n");

    printf("[APP] ready. green=heartbeat, red=toggle by B1\r\n\r\n");

    return APP_OK;
}

App_Status_t App_Main(void)
{
    printf("[APP] startup self-check\r\n");

    /* ⚠️ 到这里已调过 FreeRTOS API（任务创建），中断处于关闭状态。
     *    本函数及之后到 osKernelStart() 之间，禁止任何 HAL_Delay / 阻塞等待。 */
    if (App_StartTasks() != APP_OK)
    {
        return APP_ERR_INIT;
    }

    printf("[APP] App_Main returned, handing over to scheduler\r\n\r\n");

    return APP_OK;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

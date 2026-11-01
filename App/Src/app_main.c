/**
  ******************************************************************************
  * @file    app_main.c
  * @brief   应用层实现（B0.2：LED + 按键，非阻塞主循环）。
  ******************************************************************************
  *
  * 【本阶段的验证目标】
  *   在 B0.1 骨架之上，加两个"看得见"和"摸得到"的东西，
  *   用来验证 BSP 抽象是否可用、GPIO 配置是否正确、中断链路是否通。
  *
  *   - 绿灯 LD3（PG13）：500ms 心跳 —— 证明主循环在跑
  *   - 红灯 LD4（PG14）：按 B1 切换 —— 证明输入中断 + 输出都通
  *   - 串口：每次按键打印一行 —— 证明交互链路完整
  *
  * 【三个设计决策及理由】
  *
  *  ① 按键用"切换"而不是"按住亮、松开灭"
  *     按住亮太容易被误解：LED 不亮时分不清是"按键没读到"还是"LED 坏了"。
  *     切换式每次按都有明确状态翻转，配合串口打印能立刻定位是输入还是输出问题。
  *
  *  ② 主循环用 tick 差值比较，不用 HAL_Delay
  *     HAL_Delay(500) 会卡住整个循环 500ms，期间按键完全无响应。
  *     改成"记录上次时刻，到了才做事"后，每轮循环只花几微秒，
  *     按键响应不受闪灯周期影响。这是嵌入式主循环的标准写法。
  *
  *  ③ ⚠️ 本函数必须在 osKernelStart() 之前调用
  *     这是本项目排查时间最长的一个坑，详见 app_main.h 里 App_Main() 的说明。
  *     简要说：忙等待不让出 CPU，FreeRTOS 接管 SysTick 后 tick 会被饿死，
  *     导致 HAL_GetTick() 冻住，所有基于 tick 的超时全部失效。
  *     App_Main() 开头有 app_check_tick_alive() 做自检，冻住会直接报错。
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>      /* printf —— 必须显式包含，HAL 头文件里不带它 */
#include "app_main.h"
#include "main.h"       /* CubeMX 生成的引脚宏（LED 等）都在这里 */
#include "usart.h"      /* VCP 串口：printf 重定向在 App/Src/app_retarget.c */
#include "bsp_common.h" /* BSP_Status_t / BSP_StatusToStr */
#include "bsp_led.h"    /* BSP_LED_* */
#include "bsp_key.h"    /* BSP_KEY_* */
#include "bsp_sdram.h"
#include "bsp_lcd.h"
#include "bsp_gyro.h"


/* Private define ------------------------------------------------------------*/

/* Private variables ---------------------------------------------------------*/

/** @brief 按键按下累计次数，用于串口打印和"每次按下都变"的验证 */
static uint32_t s_key_press_count = 0U;

/* Private function prototypes -----------------------------------------------*/

/**
  * @brief  自检：确认 HAL_GetTick() 真的在走
  * @retval 1 = tick 正常推进，0 = tick 冻住了
  * @note   ⚠️ 这个检查是为了抓 2026-11-01 踩到的那个坑：
  *         `App_Main()` 被放在 `osKernelStart()` 之后调用，
  *         结果 FreeRTOS 接管 SysTick、忙等待又不让出 CPU，
  *         `HAL_GetTick()` 冻住 → 按键消抖永远等不到 20ms → 按键完全没反应。
  *
  *         加了这道自检后，一旦再发生，串口会直接骂出来：
  *           "[APP] FATAL: HAL_GetTick() is frozen!"
  *         不用再靠猜。
  */
static uint8_t app_check_tick_alive(void)
{
    uint32_t t0 = HAL_GetTick();
    uint32_t spin = 0U;

    /* 自旋等 tick 变化。TIM6 时基是 1ms，正常情况下几十个循环就能越过。
     *
     * 上限 200000 次：在 168MHz 下约 2~5ms（每次循环几条指令）。
     * 这个值要 > 1ms 才可能跨过时基边界，又不能太大 ——
     * 太大了在 tick 真冻住时要空转很久才报错，看起来像"卡住不动"。
     *
     * ⚠️ 不要设成几百万。之前设 2000000 会空转约 50ms，
     *    虽然能报错，但启动明显变慢，容易误以为卡死。 */
    while (HAL_GetTick() == t0)
    {
        spin++;
        if (spin > 200000U)
        {
            return 0U;      /* tick 冻住 */
        }
    }

    return 1U;
}

/**
  * @brief  处理按键事件（从队列里取，取干净为止）
  * @note   新驱动是**中断驱动**的，不需要"每 10ms 扫一次"。
  *         但主循环还是得有人来把队列搬走，否则队列满了会丢事件。
  *         所以这个函数仍然周期性调用，只是节奏可以很松 ——
  *         调得慢只会让事件排队，不会漏（前提是队列够大）。
  *
  *         用 while 把队列一次取空，避免事件积压导致响应延迟。
  */
static void app_key_poll(void)
{
    BSP_KEY_Event_t ev;

    while ((ev = BSP_KEY_GetEvent(BSP_KEY_B1)) != BSP_KEY_EVENT_NONE)
    {
        if (ev == BSP_KEY_EVENT_PRESS)
        {
            s_key_press_count++;

            /* 红灯翻转：每次按下改变一次状态，视觉反馈最明确 */
            (void)BSP_LED_Toggle(BSP_LED_RED);

            printf("[APP] B1 pressed  (#%lu)  -> red LED %s\r\n",
                   (unsigned long)s_key_press_count,
                   (BSP_LED_Get(BSP_LED_RED) == BSP_LED_ON) ? "ON" : "OFF");
        }
        else if (ev == BSP_KEY_EVENT_RELEASE)
        {
            printf("[APP] B1 released\r\n");
        }
    }
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  应用层初始化
  * @retval APP_OK
  * @note   BSP 初始化顺序有依赖：LED/KEY 只依赖 GPIO，可以先来；
  *         SDRAM 必须在 LCD 之前（帧存在 SDRAM 里）。
  */
App_Status_t App_Init(void)
{
    BSP_Status_t bsp_ret = BSP_OK;

    /* ---- 版本打印：烧录后能从串口确认跑的是哪一版 ---- */
    printf("\r\n[APP] STM32F429 B0.2 (LED+KEY) v%d.%d.%d\r\n",
           APP_VERSION_MAJOR, APP_VERSION_MINOR, APP_VERSION_PATCH);
    printf("[APP] SYSCLK = %lu Hz, HCLK = %lu Hz, PCLK2 = %lu Hz\r\n",
           (unsigned long)HAL_RCC_GetSysClockFreq(),
           (unsigned long)HAL_RCC_GetHCLKFreq(),
           (unsigned long)HAL_RCC_GetPCLK2Freq());

    printf("\r\n[APP] ---- BSP init ----\r\n");

    /* ---- LED：已完整实现，失败要当作真错误 ---- */
    bsp_ret = BSP_LED_Init();
    printf("[APP] LED   : %s\r\n", BSP_StatusToStr(bsp_ret));
    if (bsp_ret != BSP_OK)
    {
        return APP_ERR_BSP;
    }

    /* ---- 按键 ----
     * 注意：按键初始化失败**不再**当作致命错误。
     * 理由：按键只是交互输入，坏了不该让整个板子停在 Error_Handler 里，
     * 否则连"心脏还在跳"的诊断信息都看不到。改成打印警告后继续跑，
     * 后面 BSP_KEY_GetEvent() 会一直返回 NONE，行为退化但不崩。 */
    bsp_ret = BSP_KEY_Init();
    printf("[APP] KEY   : %s\r\n", BSP_StatusToStr(bsp_ret));
    if (bsp_ret != BSP_OK)
    {
        printf("[APP] KEY   : !! key disabled, see [BSP] log above\r\n");
    }

    /* ---- 以下三个仍为占位，只打印不当作失败 ----
     * 等 B0.3/B0.6 实现后，把判断加上。 */
    bsp_ret = BSP_SDRAM_Init();
    printf("[APP] SDRAM : %s\r\n", BSP_StatusToStr(bsp_ret));

    bsp_ret = BSP_LCD_Init();
    printf("[APP] LCD   : %s\r\n", BSP_StatusToStr(bsp_ret));

    bsp_ret = BSP_Gyro_Init();
    printf("[APP] GYRO  : %s\r\n", BSP_StatusToStr(bsp_ret));

    printf("[APP] ---- init done ----\r\n\r\n");

    /* ---- 开机自检：两个灯各亮 200ms 再灭 ----
     * 这一步的意义：如果闪灯看不见，说明 LED 硬件或极性有问题，
     * 不用等到主循环里去猜。 */
    printf("[APP] LED self-test: both on 200ms\r\n");
    (void)BSP_LED_SetAll(1U);
    HAL_Delay(200U);
    (void)BSP_LED_SetAll(0U);

    printf("[APP] ready. green=heartbeat, red=toggle by B1\r\n\r\n");

    return APP_OK;
}

/**
  * @brief  应用层主入口（B0.2 非阻塞主循环）
  * @retval APP_OK —— 目前不会返回
  */
App_Status_t App_Main(void)
{
    uint32_t last_led_tick = 0U;
    uint32_t last_key_tick = 0U;
    uint32_t last_alive_tick = 0U;
    uint32_t now;
    uint32_t loop_count = 0U;
    uint8_t  green_state = 0U;

    printf("[APP] entering main loop\r\n");

    /* ---- 第一件事：确认 HAL_GetTick() 活着 ----
     * 这一行是关键防御。如果 App_Main() 被误放到 osKernelStart() 之后，
     * 这里会立刻发现 tick 冻住并报错，而不是让人对着"按键没反应"瞎猜半天。 */
    if (app_check_tick_alive() == 0U)
    {
        printf("\r\n[APP] FATAL: HAL_GetTick() is frozen!\r\n");
        printf("[APP] Cause: App_Main() must be called BEFORE osKernelStart().\r\n");
        printf("[APP] FreeRTOS took over SysTick and the busy-wait loop never yields,\r\n");
        printf("[APP] so uwTick never increments -> all timeouts are broken.\r\n");
        printf("[APP] Fix: move (void)App_Main(); into USER CODE 2 in main.c,\r\n");
        printf("[APP]      i.e. before osKernelStart().\r\n\r\n");

        /* ⚠️ 这里**不能用** HAL_Delay —— tick 已经冻住了，HAL_Delay 会永久死等。
         *    用纯空转循环做延时，只依赖 CPU 主频，不依赖任何中断。 */
        for (;;)
        {
            (void)BSP_LED_SetAll(1U);
            for (volatile uint32_t i = 0U; i < 500000U; i++) { __NOP(); }
            (void)BSP_LED_SetAll(0U);
            for (volatile uint32_t i = 0U; i < 500000U; i++) { __NOP(); }
        }
    }

    for (;;)
    {
        now = HAL_GetTick();
        loop_count++;

        /* ---- 按键事件搬运：每 10ms 一次 ----
         * 注意：按键本身是**中断驱动**的，20ms 消抖也在驱动内部完成。
         * 这里调用的目的只是"把队列里的事件搬出来处理"，不是"检测按键"。
         * 所以即使这里调得慢（比如改成 50ms），按键也不会失灵，
         * 只是事件会在队列里多待一会儿。 */
        if ((now - last_key_tick) >= APP_KEY_SCAN_MS)
        {
            last_key_tick = now;
            app_key_poll();
        }

        /* ---- 绿灯心跳：每 500ms 翻转一次 ----
         * 500ms 翻转 = 1Hz 闪烁（亮 500ms 灭 500ms）。
         * 想改成 2Hz 就改成 250。 */
        if ((now - last_led_tick) >= APP_HEARTBEAT_MS)
        {
            last_led_tick = now;
            green_state = (green_state != 0U) ? 0U : 1U;
            (void)BSP_LED_Set(BSP_LED_GREEN,
                              (green_state != 0U) ? BSP_LED_ON : BSP_LED_OFF);
        }

        /* ---- 幸存者自检：每 10 秒打一次心跳行 ----
         * 目的不是监控，是给"长时间运行后是否还活着"留个痕迹。
         * 如果串口每 10 秒还有这行，说明主循环和 tick 都健康。 */
        if ((now - last_alive_tick) >= APP_ALIVE_LOG_MS)
        {
            last_alive_tick = now;
            printf("[APP] alive: tick=%lu, loops=%lu\r\n",
                   (unsigned long)now, (unsigned long)loop_count);
        }

        /* ---- 循环体到此结束 ----
         * 下一轮立刻重跑，两轮之间只有几个指令的时间。
         * 没有任何 HAL_Delay，所以按键响应不受闪灯周期影响。
         *
         * ⚠️ 注意：这是**忙等待**（busy polling），CPU 一直满载。
         *    对 B0 无所谓，但接电池设备会很耗电。
         *
         *    ⚠️⚠️ 也正因为是忙等待，这段代码**必须在 osKernelStart() 之前**运行。
         *       一旦 FreeRTOS 开始调度，忙等待不让出 CPU 会把 tick 拖死。
         *       详见 app_main.h 里 App_Main() 的说明。
         *
         *    B0.4 改成真正的 FreeRTOS 任务后，这里换成：
         *        osDelay(pdMS_TO_TICKS(5));
         *    届时让出 CPU，tick 由内核维护，就不再有这个约束。 */
    }

    return APP_OK;
}

/* Private functions ---------------------------------------------------------*/

/************************ (C) COPYRIGHT *****END OF FILE****/

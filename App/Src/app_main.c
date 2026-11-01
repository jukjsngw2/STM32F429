/**
  ******************************************************************************
  * @file    app_main.c
  * @brief   应用层实现（B0.2：LED + 按键）。
  ******************************************************************************
  *
  * 【当前阶段：B0.2 LED 与按键】
  *   在 B0.1 骨架基础上，加了两个能"看见"和"摸到"的东西，
  *   用来验证 BSP 层抽象是否真的可用，以及 GPIO 配置是否正确。
  *
  * 【行为设计】
  *   - 绿灯 LD3（PG13）：500ms 心跳闪烁 —— 证明主循环在跑
  *   - 红灯 LD4（PG14）：按 B1 切换 —— 证明输入能读、输出能控
  *   - 串口：每次按键打印一行，带按下次数 —— 证明交互链路完整
  *
  *   为什么用"按键切换"而不是"按住亮、松开灭"？
  *   因为按住亮太容易被误解：LED 不亮时你分不清是"按键没读到"
  *   还是"LED 坏了"。切换式每次按都有明确的状态翻转，
  *   配合串口打印能立刻定位是输入问题还是输出问题。
  *
  * 【为什么主循环用 non-blocking 的 tick 比较，而不是 HAL_Delay】
  *   B0.1 用 HAL_Delay(500) 是图省事，但它会**卡住整个循环 500ms**，
  *   期间按键完全无响应。现在要同时处理 500ms 闪灯和 10ms 按键扫描，
  *   必须改成"记录上次时刻，到了才做事"的非阻塞写法：
  *
  *       每轮循环：很快跑完（微秒级），然后 continue
  *       靠 tick 差值决定这一轮该不该闪灯 / 扫按键
  *
  *   这是嵌入式主循环的标准写法，后面接 RTOS 前一直沿用。
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>      /* printf —— 必须显式包含，HAL 头文件里不带它 */
#include "app_main.h"
#include "main.h"       /* CubeMX 生成的引脚宏（LED 等）都在这里 */
#include "usart.h"      /* VCP 串口：printf 的重定向在 App/Src/app_retarget.c */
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
  * @brief  处理按键事件（每 10ms 调一次）
  * @note   把事件处理单独拎出来，主循环保持清爽。
  *         以后加第二个按键、加长按，都在这里扩展。
  */
static void app_key_poll(void)
{
    BSP_KEY_Event_t ev = BSP_KEY_GetEvent(BSP_KEY_B1);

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
        /* 松开事件暂时不用，但保留打印方便确认消抖是否正常。
         * 正常表现：每次按下只出现一对 pressed / released，不多不少。 */
        printf("[APP] B1 released\r\n");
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

    /* ---- 按键：已完整实现 ---- */
    bsp_ret = BSP_KEY_Init();
    printf("[APP] KEY   : %s\r\n", BSP_StatusToStr(bsp_ret));
    if (bsp_ret != BSP_OK)
    {
        return APP_ERR_BSP;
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
    uint32_t now;
    uint8_t  green_state = 0U;

    printf("[APP] entering main loop\r\n");

    for (;;)
    {
        now = HAL_GetTick();

        /* ---- 按键扫描：每 10ms 一次 ----
         * 放在最前面，保证输入响应优先。 */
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

        /* ---- 循环体到此结束 ----
         * 下一轮立刻重跑，两轮之间只有几个指令的时间。
         * 没有任何 HAL_Delay，所以按键响应不受闪灯周期影响。
         *
         * ⚠️ 注意：这是**忙等待**（busy polling），CPU 一直满载。
         *    对 B0 无所谓，但接电池设备会很耗电。
         *    B0.4 接 FreeRTOS 后，改成：
         *        osDelay(pdMS_TO_TICKS(5));
         *    让空闲任务有机会进低功耗模式。 */
    }

    return APP_OK;
}

/* Private functions ---------------------------------------------------------*/

/************************ (C) COPYRIGHT *****END OF FILE****/

/**
  ******************************************************************************
  * @file    app_main.c
  * @brief   应用层总入口：BSP 初始化编排 + RTOS 任务启动。
  ******************************************************************************
  *
  * 【B0.5 任务归属 —— 本文件不再创建任务】
  *
  *   任务的定义（名字/优先级/栈/分配方式）→ STM32F429.ioc 的 FREERTOS.TasksNN
  *   任务的创建                            → Core/Src/freertos.c 的
  *                                           `USER CODE BEGIN RTOS_THREADS`
  *                                           （调用 App_TasksCreate）
  *   任务的函数体                          → App/Src/app_tasks.c
  *
  *   本文件里 `App_Main()` 只检查任务句柄。
  *   然后返回，交给 main.c 继续 osKernelStart()。
  *
  * 【本文件的职责边界 —— 只做"编排"，不做"业务"】
  *
  *   ✓ 按顺序初始化各 BSP 模块并记录结果
  *   ✓ 启动前自检（时基 / 任务句柄）+ 故障停机灯效
  *   ✗ 不写"按下按键要翻哪个灯"      → app_tasks.c 的 app_key_on_press()
  *   ✗ 不写"任务怎么划分、优先级多少" → app_tasks.c + .ioc
  *
  * 【灯效约定 —— 肉眼可分辨】
  *   仅绿灯慢闪 500ms    正常运行（心跳）
  *   两灯同亮 200ms 后灭  上电自检（只出现一次）
  *   两灯同步快闪         故障停机（app_halt_blink）
  *   红绿交替闪           Error_Handler（main.c）
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>
#include "app_main.h"
#include "app_tasks.h"
#include "main.h"       /* CubeMX 生成的引脚宏 */
#include "bsp_common.h" /* BSP_Status_t / BSP_StatusToStr */
#include "bsp_led.h"
#include "bsp_key.h"
#include "bsp_sdram.h"
#include "bsp_lcd.h"
#include "bsp_gyro.h"

/* Private types -------------------------------------------------------------*/

/**
  * @brief  一个 BSP 初始化项的描述
  * @note   用表驱动代替五段重复的"调用 + 打印 + 判错"，
  *         新增模块只需往表里加一行，不用复制代码块。
  */
typedef struct
{
    const char   *name;                 /**< 日志里显示的名字 */
    BSP_Status_t (*init)(void);         /**< 初始化函数 */
    uint8_t       fatal;                /**< 1 = 失败即中止启动；0 = 只警告 */
} AppBspInitItem_t;

/* Private variables ---------------------------------------------------------*/

/**
  * @brief BSP 初始化顺序表
  * @note  顺序有依赖，不能随意调换：
  *          - LED / KEY 只依赖 GPIO，最先
  *          - SDRAM 必须在 LCD 之前（帧缓冲放在 SDRAM 里）
  *
  *        fatal 语义：
  *          - LED 失败 → 致命。灯是最基本的反馈，坏了后面什么都看不到
  *          - KEY 失败 → 非致命。按键只是交互输入，坏了不该让板子停住
  *          - SDRAM/LCD/GYRO 当前是占位实现（返回 ERR_NOT_INIT），
  *            所以暂设为非致命；等 B0.3/B0.6 实现后逐个改回 1
  */
static const AppBspInitItem_t s_bsp_init_table[] =
{
    { "LED  ", BSP_LED_Init,   1U },
    { "KEY  ", BSP_KEY_Init,   0U },
    { "SDRAM", BSP_SDRAM_Init, 0U },
    { "LCD  ", BSP_LCD_Init,   0U },
    { "GYRO ", BSP_Gyro_Init,  0U },
};

#define APP_BSP_INIT_COUNT  (sizeof(s_bsp_init_table) / sizeof(s_bsp_init_table[0]))

/** @brief 开机自检里两灯同亮的时长（ms）。改它只影响观感，不影响逻辑 */
#define APP_SELFTEST_MS     200U

/**
  * @brief 故障闪灯的半周期空转次数。168MHz 下约 100~200ms
  * @note  用空转而非 HAL_Delay：本函数存在的场景就是"时基已经不可信"，
  *        再依赖 tick 会永久死等，连灯都闪不出来。
  *        volatile 必须有，否则编译器会把空循环优化掉。
  */
#define APP_HALT_SPIN       500000U

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  打印版本与外设时钟，烧录后能从串口确认跑的是哪一版
  */
static void app_print_banner(void)
{
    printf("\r\n[APP] STM32F429 B0.6 (static tasks) v%d.%d.%d\r\n",
           APP_VERSION_MAJOR, APP_VERSION_MINOR, APP_VERSION_PATCH);
    printf("[APP] SYSCLK = %lu Hz, HCLK = %lu Hz, PCLK2 = %lu Hz\r\n",
           (unsigned long)HAL_RCC_GetSysClockFreq(),
           (unsigned long)HAL_RCC_GetHCLKFreq(),
           (unsigned long)HAL_RCC_GetPCLK2Freq());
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
  * @brief  开机自检：两灯同亮 200ms 再灭，同时验证 HAL 时基在走
  * @note   这一项同时验证两件事：
  *           ① 灯亮不亮    —— 看不见说明 LED 硬件或极性有问题
  *           ② tick 走不走 —— HAL_Delay 能返回，就证明 TIM6 在递增
  *
  *         ⚠️⚠️ **本函数必须在任何 FreeRTOS API 之前调用**。
  *            原因见 App_Init() 里的说明：调过 FreeRTOS API 之后中断会被
  *            故意关掉，直到第一个任务跑起来，此时 HAL_Delay 会永久死等。
  *
  *         这里用 HAL_Delay 而不是 osDelay：调度器还没启动，osDelay 会死等。
  */
static uint8_t app_led_selftest(void)
{
    uint32_t t0;
    uint32_t elapsed;

    printf("[APP] LED self-test: both on 200ms\r\n");

    (void)BSP_LED_SetAll(1U);

    t0 = HAL_GetTick();
    HAL_Delay(APP_SELFTEST_MS);
    elapsed = HAL_GetTick() - t0;

    (void)BSP_LED_SetAll(0U);

    printf("[APP] LED self-test done, elapsed = %lu ms\r\n",
           (unsigned long)elapsed);

    return (elapsed >= APP_SELFTEST_MS) ? 1U : 0U;
}

/**
  * @brief  故障停机：两灯同步快闪，永不返回
  * @note   ⚠️ 不依赖 tick / 中断 / 串口 —— 时基死了、中断全关了也能跑。
  *         这是它和普通闪灯的唯一区别，别顺手改成 HAL_Delay。
  *
  *         ⚠️ 只能用在调度器启动之前：死循环不让出 CPU，
  *            调度器起来后再调会饿死所有任务。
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

    /* ======================================================================
     *  ⚠️⚠️ 时基检查必须放在 BSP 初始化**之前**
     * ======================================================================
     *
     *  FreeRTOS 的规则（官方 FAQ「中断启用标志设置不正确」）：
     *  **任何 FreeRTOS API 一旦在调度器启动前被调用，中断就会被故意关掉，
     *    直到第一个任务开始执行才恢复。**
     *
     *  本工程里 BSP_KEY_Init() 内部要 xQueueCreateStatic() —— 那是 FreeRTOS API。
     *  所以它之后 HAL_Delay() 会永久死等（uwTick 冻住）。
     *
     *  两条纪律：
     *    ① 所有需要 HAL_Delay 的动作，必须排在第一次 FreeRTOS API 之前
     *    ② 第一次 FreeRTOS API 之后、osKernelStart() 之前，**一个字都不要多写**
     *
     *  这也是 app_led_selftest() 放在这里的唯一理由 —— 不只是"顺手先点个灯"。
     * ====================================================================== */
    if (app_led_selftest() == 0U)
    {
        printf("[APP] FATAL: HAL tick did not advance during self-test!\r\n");
        app_halt_blink();           /* 两灯同步快闪，永不返回 */
    }

    if (app_bsp_init_all() != APP_OK)
    {
        return APP_ERR_BSP;
    }

    printf("[APP] ---- init done ----\r\n");

    printf("[APP] ready. green=heartbeat, red=toggle by B1\r\n\r\n");

    return APP_OK;
}

App_Status_t App_Main(void)
{
    printf("[APP] startup self-check\r\n");

    /* ⚠️ 到这里已经调过 FreeRTOS API（任务创建），中断处于关闭状态。
     *    **本函数及之后到 osKernelStart() 之间，禁止任何 HAL_Delay。** */
    if (App_StartTasks() != APP_OK)
    {
        return APP_ERR_INIT;
    }

    printf("[APP] App_Main returned, handing over to scheduler\r\n\r\n");

    return APP_OK;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

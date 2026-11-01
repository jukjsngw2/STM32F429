/**
  ******************************************************************************
  * @file    app_tasks.c
  * @brief   App 任务函数体 + 静态创建。
  ******************************************************************************
  *
  * 【划分】
  *   任务的创建    → 本文件 App_TasksCreate()，由 freertos.c 的
  *                   USER CODE BEGIN RTOS_THREADS 段调用
  *   任务的参数    → App/Inc/app_tasks.h 的 APP_TASK_* 宏
  *   任务的函数体  → 本文件
  *
  *   ⚠️ 任务不登记在 .ioc 的任务表里（.ioc 是 CubeMX 私有格式，手改会坏）。
  *
  * 【为什么用静态分配】
  *   CubeMX 给 defaultTask 的栈占掉 heap 的一大块，App 的两个任务走
  *   xTaskCreateStatic 把 TCB 和栈放进 .bss，不抢 heap，创建也不会失败。
  *
  * 【两个任务的等待方式】
  *   AppKeyTask   —— 阻塞在 FreeRTOS 队列上，平时 CPU 占用 0
  *   AppHeartTask —— osDelay(100ms) 固定节拍 + 分频
  *
  *   心跳不分两个任务、也不用软件定时器：100ms 统一节拍 + 计数器最简单，
  *   想改心跳/日志周期只改两个宏。软件定时器回调里 printf 会阻塞整个
  *   服务任务，所以不用。
  *
  * 【按键动作为什么直接写在本文件】
  *   目前只有"翻红灯 + 打印"两个动作，单开一个模块是过度设计。
  *   等动作多到需要独立管理（进菜单、长按、双击）时再拆。
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>
#include "app_tasks.h"
#include "bsp_key.h"
#include "bsp_led.h"
#include "cmsis_os.h"

/* 任务句柄。CubeMX 只保留 defaultTaskHandle，这两个归 App 层 */
osThreadId AppKeyTaskHandle   = NULL;
osThreadId AppHeartTaskHandle = NULL;

/* Private define ------------------------------------------------------------*/

/** @brief 心跳任务的基准节拍（ms）。所有周期都由它分频得到 */
#define HEART_TICK_MS           100U

#define HEARTBEAT_TICKS         (APP_HEARTBEAT_MS / HEART_TICK_MS)  /* 5 → 500ms */
#define ALIVE_TICKS             (APP_ALIVE_LOG_MS / HEART_TICK_MS)  /* 100 → 10s */

/* Private variables ---------------------------------------------------------*/

/** @brief 静态 TCB 与栈（放 .bss，不消耗 heap） */
static StaticTask_t s_key_tcb;
static StaticTask_t s_heart_tcb;

static StackType_t  s_key_stack[APP_TASK_STACK_KEY_WORDS];
static StackType_t  s_heart_stack[APP_TASK_STACK_HEART_WORDS];

/* Private function prototypes -----------------------------------------------*/

static uint8_t app_task_is_ready(osThreadId id, const char *name);
static void    app_key_on_press(void);

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  按键任务：阻塞等事件，来了就处理
  * @note   函数名与签名不要改 —— app_tasks.h 里有声明，改成 static 会链接失败。
  */
void StartAppKeyTask(void const *argument)
{
    (void)argument;

    printf("[TASK] %s started (prio %u, stack %u B)\r\n",
           APP_TASK_NAME_KEY,
           (unsigned)APP_TASK_PRIO_KEY,
           (unsigned)APP_TASK_STACK_KEY_BYTES);

    for (;;)
    {
        /* 永久阻塞：没有按键时本任务不占 CPU。
         * 内部每 BSP_KEY_POLL_MS(2ms) 醒一次做消抖采样，感知不到延迟。 */
        if (BSP_KEY_WaitEvent(BSP_KEY_B1, 0xFFFFFFFFU) != BSP_KEY_EVENT_NONE)
        {
            app_key_on_press();
        }
    }
}

/**
  * @brief  心跳任务：固定节拍驱动绿灯与存活日志
  */
void StartAppHeartTask(void const *argument)
{
    uint32_t beat        = 0U;
    uint32_t green_state = 0U;

    (void)argument;

    printf("[TASK] %s started (prio %u, stack %u B)\r\n",
           APP_TASK_NAME_HEART,
           (unsigned)APP_TASK_PRIO_HEART,
           (unsigned)APP_TASK_STACK_HEART_BYTES);

    for (;;)
    {
        /* ⚠️ 这里用相对延时 osDelay：周期允许漂移。
         *    将来做严格采样节拍（P1 陀螺仪 100Hz）时必须换
         *    vTaskDelayUntil，别照抄这里。 */
        osDelay(HEART_TICK_MS);
        beat++;

        if ((beat % HEARTBEAT_TICKS) == 0U)                 /* 绿灯 500ms 翻转 */
        {
            green_state = (green_state == 0U) ? 1U : 0U;
            (void)BSP_LED_Set(BSP_LED_GREEN,
                              (green_state != 0U) ? BSP_LED_ON : BSP_LED_OFF);
        }

        if ((beat % ALIVE_TICKS) == 0U)                     /* 存活日志 10s 一行 */
        {
            /* free = 栈高水位剩余字节；持续变小就要加大 APP_TASK_STACK_*_WORDS */
            printf("[APP] alive: beat=%lu | free key %lu B / heart %lu B\r\n",
                   (unsigned long)beat,
                   (unsigned long)(uxTaskGetStackHighWaterMark(
                                       (TaskHandle_t)AppKeyTaskHandle)
                                   * sizeof(StackType_t)),
                   (unsigned long)(uxTaskGetStackHighWaterMark(
                                       (TaskHandle_t)AppHeartTaskHandle)
                                   * sizeof(StackType_t)));
        }
    }
}

/**
  * @brief  创建 App 的两个任务
  * @retval 0 = 成功；1 = 有任务创建失败
  * @note   ⚠️ 栈大小参数是 **word 数**，不是字节。
  */
uint8_t App_TasksCreate(void)
{
    /* 按键优先级高于心跳：按键是对人的响应，要灵敏；平时它阻塞，占不到 CPU */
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
        printf("[TASK] FATAL: create %s failed\r\n", APP_TASK_NAME_KEY);
        return 1U;
    }

    /* 心跳优先级低于按键：它要 printf（占栈多），抢占按键没有意义 */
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
        printf("[TASK] FATAL: create %s failed\r\n", APP_TASK_NAME_HEART);
        (void)vTaskDelete((TaskHandle_t)AppKeyTaskHandle);   /* 回滚已建的那个 */
        AppKeyTaskHandle = NULL;
        return 1U;
    }

    printf("[TASK] created (static): %s prio=%u stack=%uB, "
           "%s prio=%u stack=%uB, heap free %u B\r\n",
           APP_TASK_NAME_KEY,   (unsigned)APP_TASK_PRIO_KEY,
           (unsigned)APP_TASK_STACK_KEY_BYTES,
           APP_TASK_NAME_HEART, (unsigned)APP_TASK_PRIO_HEART,
           (unsigned)APP_TASK_STACK_HEART_BYTES,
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
        (app_task_is_ready(AppHeartTaskHandle, APP_TASK_NAME_HEART) == 0U))
    {
        return APP_ERR_INIT;
    }

    printf("[APP] task prio: %s=%u, %s=%u (expect %u / %u)\r\n",
           APP_TASK_NAME_KEY,
           (unsigned)uxTaskPriorityGet((TaskHandle_t)AppKeyTaskHandle),
           APP_TASK_NAME_HEART,
           (unsigned)uxTaskPriorityGet((TaskHandle_t)AppHeartTaskHandle),
           (unsigned)APP_TASK_PRIO_KEY,
           (unsigned)APP_TASK_PRIO_HEART);

    return APP_OK;
}

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  B1 按下时做的事
  * @note   翻红灯而不是"按住亮、松开灭"：后者不亮时分不清是按键没读到
  *         还是 LED 坏了。每次按都明确翻转，配合串口打印能立刻分清
  *         是输入问题还是输出问题。
  *
  *         将来动作变多（进菜单、长按进设置）再拆成独立模块。
  */
static void app_key_on_press(void)
{
    (void)BSP_LED_Toggle(BSP_LED_RED);

    printf("[APP] B1 pressed\r\n");
}

/**
  * @brief  单个句柄的可用性检查
  * @retval 1 = 可用
  */
static uint8_t app_task_is_ready(osThreadId id, const char *name)
{
    if (id == NULL)
    {
        printf("[APP] FATAL: task '%s' was not created.\r\n", name);
        printf("[APP] Check: Core/Src/freertos.c -> USER CODE BEGIN RTOS_THREADS "
               "must call App_TasksCreate().\r\n");
        return 0U;
    }
    return 1U;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

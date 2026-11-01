/**
  ******************************************************************************
  * @file    app_main.c
  * @brief   应用层实现（B0 骨架版）。
  ******************************************************************************
  *
  * 【当前阶段：B0.1 骨架】
  *   目标只有一个：**证明 App -> BSP -> CMake 这条链路是通的**。
  *   所以这里的行为刻意保持最小：不依赖任何 BSP 源文件，只用 HAL 闪灯。
  *
  * 【为什么先用 HAL_Delay 而不是 FreeRTOS 的 osDelay】
  *   因为 App_Main() 是在 osKernelStart() **之前**被调用的（见 main.c 的
  *   USER CODE BEGIN 2 段）。此时调度器还没启动，调用 osDelay 会直接卡死。
  *   等 B0 后期把 App_Main 改成"创建任务后返回"，才能用 osDelay。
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
#include "bsp_sdram.h"
#include "bsp_lcd.h"
#include "bsp_gyro.h"

/* Private typedef -----------------------------------------------------------*/

/* Private define ------------------------------------------------------------*/

/* Private macro -------------------------------------------------------------*/

/* Private variables ---------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  应用层初始化
  * @retval APP_OK
  * @note   现在是空的。B0 后续会在这里依次调用：
  *           BSP_SDRAM_Init()
  *           BSP_LCD_Init()
  *           BSP_Gyro_Init()
  *         全部成功才返回 APP_OK，任何一步失败直接报错退出，
  *         避免"带病运行"导致的诡异现象。
  */
App_Status_t App_Init(void)
{
    BSP_Status_t bsp_ret = BSP_OK;

    /* ---- 版本打印：烧录后能从串口确认跑的是哪一版 ---- */
    printf("\r\n[APP] STM32F429 B0 skeleton v%d.%d.%d\r\n",
           APP_VERSION_MAJOR, APP_VERSION_MINOR, APP_VERSION_PATCH);
    printf("[APP] SYSCLK = %lu Hz, HCLK = %lu Hz, PCLK2 = %lu Hz\r\n",
           (unsigned long)HAL_RCC_GetSysClockFreq(),
           (unsigned long)HAL_RCC_GetHCLKFreq(),
           (unsigned long)HAL_RCC_GetPCLK2Freq());

    /* ---- BSP 自检 ----
     * ⚠️ 注意：当前三个 BSP 模块都还是空骨架，会返回 BSP_ERR_NOT_INIT。
     *    所以这里**只打印结果，不当作失败**，否则板子会卡在 Error_Handler 里。
     *    等各模块真正实现后，把 "不当作失败" 改成 "失败就 return APP_ERR_BSP"。
     *
     *    留着这段调用的意义：让链接器保留这些函数，能立刻发现链接错误，
     *    而不是等到 B0.3 写实现时才发现 CMake 里路径写错了。 */
    printf("\r\n[APP] ---- BSP probe ----\r\n");

    bsp_ret = BSP_SDRAM_Init();
    printf("[APP] SDRAM : %s\r\n", BSP_StatusToStr(bsp_ret));

    bsp_ret = BSP_LCD_Init();
    printf("[APP] LCD   : %s\r\n", BSP_StatusToStr(bsp_ret));

    bsp_ret = BSP_Gyro_Init();
    printf("[APP] GYRO  : %s\r\n", BSP_StatusToStr(bsp_ret));

    printf("[APP] ---- probe done ----\r\n\r\n");

    return APP_OK;
}

/**
  * @brief  应用层主入口（B0 骨架版）
  * @retval APP_OK —— 目前不会返回
  * @note   心跳闪灯。用最小依赖验证整条链路。
  */
App_Status_t App_Main(void)
{
    static uint32_t tick = 0U;

    printf("[APP] entering main loop\r\n");

    for (;;)
    {
        /* 心跳：先只做一个计数打印，证明 CPU 和串口都在跑。
         * 灯的控制留到 B0.2（确认 LED 引脚和极性后）再加。 */
        tick++;
        printf("[APP] heartbeat %lu, uptime %lu ms\r\n",
               (unsigned long)tick,
               (unsigned long)HAL_GetTick());

        HAL_Delay(APP_HEARTBEAT_MS);

        /* ⚠️ 注意：App_Main 目前卡在这个循环里，下面的 osKernelStart()
         *   永远不会被执行到。这是 B0.1 的预期行为。
         *   B0.4 会把这里改成创建 FreeRTOS 任务后 return，让调度器接管。 */
    }

    /* 理论不可达，保留以消除编译器的 "no return" 警告 */
    return APP_OK;
}

/* Private functions ---------------------------------------------------------*/

/************************ (C) COPYRIGHT *****END OF FILE****/

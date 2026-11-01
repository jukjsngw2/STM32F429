/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "cmsis_os.h"
#include "crc.h"
#include "dma2d.h"
#include "i2c.h"
#include "ltdc.h"
#include "spi.h"
#include "tim.h"
#include "usart.h"
#include "usb_host.h"
#include "gpio.h"
#include "fmc.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "app_main.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
void MX_FREERTOS_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_CRC_Init();
  MX_DMA2D_Init();
  MX_FMC_Init();
  MX_I2C3_Init();
  MX_LTDC_Init();
  MX_SPI5_Init();
  MX_TIM1_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */

  /* ---- 应用层初始化 ----
   * 此时外设（GPIO/FMC/SPI5/LTDC/UART）都已就绪，但 FreeRTOS 调度器还没启动。
   * 所以这里**不能**用 osDelay / osMessageQueue 之类的 RTOS API。
   *
   * 返回值检查是刻意的：初始化失败就别往下走，停在错误里比带病运行好排查。 */
  if (App_Init() != APP_OK)
  {
    /* 初始化失败：停在这里等调试器，同时绿灯常亮作为视觉信号 */
    Error_Handler();
  }

  /* ---- 应用层主循环 ----
   * ⚠️⚠️⚠️ 必须在 osKernelStart() **之前**调用！原因见 app_main.h 里的详细说明：
   *
   *    osKernelStart() 会接管 SysTick，此后 HAL_GetTick() 依赖 FreeRTOS 的
   *    tick 递增。但 App_Main() 是**忙等待主循环**，它不让出 CPU，
   *    导致空闲任务、tick 处理都得不到执行 → HAL_GetTick() 冻住不变
   *    → 按键消抖永远等不到 20ms → 表现为"按键完全没反应"。
   *
   * App_Main() 内部是 while(1)，正常情况下永远不会返回。 */
  (void)App_Main();

  /* USER CODE END 2 */

  /* Call init function for freertos objects (in cmsis_os2.c) */
  MX_FREERTOS_Init();


  /* Start scheduler */
  osKernelStart();

  /* We should never get here as control is now taken by the scheduler */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  /* ==========================================================================
   *  ⚠️ 这里**不要**再调 App_Main()
   * ==========================================================================
   *
   *  历史：这个调用点被删过两次
   *    1. 写在 MX_FREERTOS_Init() 与 osKernelStart() 之间（USER CODE 段外）
   *       → CubeMX 重新生成时删掉
   *    2. 用自定义段名 USER CODE BEGIN RTOS_MAIN_INVOKE 包住
   *       → **依然被删**。CubeMX 只认它模板里预置的标准段名，
   *         手写的新段名它不认识，当成普通代码清理。
   *
   *  但更重要的是**功能原因**：即使这段代码能保留，放在这里也是错的。
   *  osKernelStart() 之后 HAL_GetTick() 依赖 FreeRTOS tick，
   *  而 App_Main() 是忙等待不让出 CPU → tick 冻住 → 按键消抖失效。
   *  正确位置是上面的 USER CODE 2（osKernelStart() 之前）。
   *
   *  安全的标准段名（CubeMX 模板预置）：USER CODE BEGIN 0/1/2/3/4/5、
   *  WHILE、Init、SysInit、Error_Handler_Debug、CallBack 0/1 等。
   * ======================================================================== */

  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 7;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM6 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM6)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

  /* USER CODE END Callback 1 */
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  /* ⚠️ 注意：这里不能调 printf！
   * 下面的 __disable_irq() 会关掉所有中断，而 printf 走 HAL_UART_Transmit
   * 是**阻塞轮询**发送（不依赖中断），理论上还能发出去。但此刻系统状态
   * 已经不可信，且 Error_Handler 可能在中断上下文里被调用。
   * 所以改成"用 LED 报错"，不依赖串口：
   *   两个灯快闪（100ms）表示进了 Error_Handler。 */
  __disable_irq();

  for (;;)
  {
    /* 红灯亮、绿灯灭 → 交换，这是 Error_Handler 的专属信号，
     * 和正常心跳（只有绿灯慢闪）明显不同，肉眼可分辨。 */
    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_13 | GPIO_PIN_14, GPIO_PIN_RESET);
    for (volatile uint32_t i = 0U; i < 400000U; i++) { __NOP(); }
    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_13 | GPIO_PIN_14, GPIO_PIN_SET);
    for (volatile uint32_t i = 0U; i < 400000U; i++) { __NOP(); }
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */

/**
  ******************************************************************************
  * @file    bsp_lcd.c
  * @brief   ILI9341 LCD 板级驱动实现 —— 【B0.3 / B0.5 待实现】
  ******************************************************************************
  *
  * @attention 当前是空骨架，三个函数都返回 BSP_ERR_NOT_INIT。
  *
  * 【实现要点】
  *
  * 1. LTDC 已在 Core/Src/ltdc.c 里由 CubeMX 配好并 MX_LTDC_Init()。
  *    本文件不需要重新配置 LTDC，只需要：
  *      - 确认图层已使能（HAL_LTDC_EnableLayers）
  *      - 提供清屏 / 切帧存 这两个上层常用动作
  *
  * 2. ⚠️ 已知问题：当前 LTDC 像素时钟 25MHz → 刷新率约 271Hz，
  *    远超 ILI9341 规格。用户已决定先不动。如果屏出现花屏/闪烁，
  *    按 docs/01-myboard.md 第 2 节改 PLLSAI：
  *      PLLSAIN=28, PLLSAIR=5, PLLSAIDivR=2  →  5.60MHz  →  60.6Hz
  *
  * 3. 清屏（BSP_LCD_Clear）两种实现，B0 先写简单的：
  *
  *    【CPU 版】直接 for 循环写 uint16_t
  *        for (i = 0; i < BSP_LCD_WIDTH * BSP_LCD_HEIGHT; i++)
  *            fb[i] = color;
  *      实测约 20~30ms（SDRAM 带宽 168MB/s，153KB 理论上 0.9ms，
  *      但 CPU 单字节写有开销）。够用但浪费。
  *
  *    【DMA2D 版】B0.5 用这个
  *        HAL_DMA2D_Start(&hdma2d, color, fb_addr, W, H);
  *        HAL_DMA2D_PollForTransfer(&hdma2d, 100);
  *      CPU 只发一条命令，剩下的硬件搬运，接近 SDRAM 带宽上限。
  *
  * 4. 切帧存（双缓冲）注意顺序，否则会撕裂：
  *      ① 往"后台缓冲"画完
  *      ② HAL_LTDC_SetAddress(&hltdc, 后台地址, 0)  切过去
  *      ③ 等一帧（约 16.7ms @60Hz）
  *      ④ 原来那个缓冲现在变成后台，可以画下一帧
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_lcd.h"

/* Private variables ---------------------------------------------------------*/

/** @brief 记录初始化状态，防止未 Init 就调其他函数 */
static uint8_t s_lcd_ready = 0U;

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化 LCD
  * @retval BSP_ERR_NOT_INIT —— 尚未实现
  */
BSP_Status_t BSP_LCD_Init(void)
{
    BSP_LOG("LCD init: not implemented yet (B0.3)");
    return BSP_ERR_NOT_INIT;
}

/**
  * @brief  单色填充整屏
  * @retval BSP_ERR_NOT_INIT —— 尚未实现
  */
BSP_Status_t BSP_LCD_Clear(uint16_t color)
{
    (void)color;

    if (!s_lcd_ready)
    {
        return BSP_ERR_NOT_INIT;
    }

    BSP_LOG("LCD clear: not implemented yet (B0.5)");
    return BSP_ERR_NOT_INIT;
}

/**
  * @brief  切换当前帧缓冲地址
  * @retval BSP_ERR_NOT_INIT —— 尚未实现
  */
BSP_Status_t BSP_LCD_SetFrameBuffer(uint32_t fb_addr)
{
    (void)fb_addr;

    if (!s_lcd_ready)
    {
        return BSP_ERR_NOT_INIT;
    }

    BSP_LOG("LCD set framebuffer: not implemented yet (P2)");
    return BSP_ERR_NOT_INIT;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

/**
  ******************************************************************************
  * @file    app_lcd_img.c
  * @brief   比赛任务① 图片显示：RGB565 数组 → DMA2D → SDRAM 帧缓冲
  ******************************************************************************
  * @attention 本文件不做取模。取模在 PC 上跑 tools/img2rgb565.py 完成，
  *            产物是 App/Src/lcd_img_*.c 里的 const 数组。这里只负责搬运。
  *
  * 【为什么不用 LVGL 的 lv_img】
  *   ① 内存：一张 240×320 RGB565 = 150KB，LVGL 池只有 512KB，占 30%；
  *      而 BSP 路径是 const 数组直接躺在 FLASH 里，DMA2D 从 FLASH 读、
  *      写到 SDRAM，全程**不占 RAM**。
  *   ② 职责：LVGL 管 UI 控件与事件，图片直刷是"把内存送到屏上"，
  *      按 BSP 分层注释的说法，这类硬件搬运就该归 BSP。
  *   ③ 速度：省掉 LVGL 的 draw buffer 中转，一次 DMA2D 传输到底。
  ******************************************************************************
  */

#include "app_lcd_img.h"
#include "bsp_lcd.h"
#include "bsp_sdram.h"

#include <stdio.h>

/* Includes ------------------------------------------------------------------*/
#include "lcd_img_moon.h"

/* Private types -------------------------------------------------------------*/

/** @brief 图片描述。加新图只需在 s_imgs[] 里加一行 + CMake 加一个源文件 */
typedef struct
{
    const uint16_t *px;     /**< 像素数组 */
    uint16_t        w;      /**< 宽 */
    uint16_t        h;      /**< 高 */
    const char     *name;   /**< 串口打印用的名字（调试） */
} LCD_ImgDesc_t;

/* Private variables ---------------------------------------------------------*/

static const LCD_ImgDesc_t s_imgs[] =
{
    { g_lcd_img_moon, LCD_IMG_MOON_W, LCD_IMG_MOON_H, "moon" },
};

#define LCD_IMG_NUM     (sizeof(s_imgs) / sizeof(s_imgs[0]))

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  把一张图刷到当前活动帧缓冲
  * @note   🔴 用 CopyTo(活动帧缓冲) 而不是直接写死 BSP_SDRAM_FB0_ADDR：
  *         将来接双缓冲时 GetActiveFramebuffer() 会返回后台缓冲，
  *         这里一行都不用改。写死 FB0 就会和 LTDC 抢同一块内存，
  *         表现为画面撕裂 + 撕裂线上下颜色不同。
  */
static BSP_Status_t lcd_img_draw(uint32_t idx)
{
    if (idx >= LCD_IMG_NUM)
    {
        return BSP_ERR_PARAM;
    }

    const LCD_ImgDesc_t *d = &s_imgs[idx];
    uint32_t fb = BSP_LCD_GetActiveFramebuffer();

    if (fb == 0U)
    {
        return BSP_ERR_NOT_INIT;    /* LCD 没初始化，SDRAM 也没好 */
    }

    /* 整屏图用 CopyTo(0,0,w,h)；图片尺寸等于屏尺寸时才允许这样干，
     * 比屏小的图会留在旧内容上（不做清屏），要局部刷新得自己调
     * BSP_LCD_FillRectTo 先铺底色。 */
    return BSP_LCD_CopyTo(fb, d->px, 0U, 0U, d->w, d->h);
}

/* Exported functions --------------------------------------------------------*/

uint32_t App_LCDImg_Count(void)
{
    return (uint32_t)LCD_IMG_NUM;
}

BSP_Status_t App_LCDImg_Show(uint32_t idx)
{
    return lcd_img_draw(idx);
}

void App_LCDImg_PlayAll(uint32_t dwell_ms)
{
    if (LCD_IMG_NUM == 0U)
    {
        return;
    }

    for (uint32_t i = 0U; i < LCD_IMG_NUM; i++)
    {
        int ret = lcd_img_draw(i);
        if (ret != BSP_OK)
        {
            printf("[IMG] %s failed: %d\r\n", s_imgs[i].name, ret);
            continue;
        }
        printf("[IMG] %s %ux%u ok\r\n", s_imgs[i].name, s_imgs[i].w, s_imgs[i].h);

        if (dwell_ms > 0U && (i + 1U) < LCD_IMG_NUM)
        {
            HAL_Delay(dwell_ms);
        }
    }
}

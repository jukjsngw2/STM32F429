/**
  ******************************************************************************
  * @file    app_touch_cal.c
  * @brief   触摸屏四点交互校准实现。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "app_touch_cal.h"
#include "app_retarget.h"
#include "bsp_touch.h"
#include "bsp_lcd.h"
#include "bsp_key.h"

/* Private variables ---------------------------------------------------------*/

/** @brief 四个角的屏幕坐标（按提示顺序：左上、右上、左下、右下） */
static const uint16_t s_corner_x[4] =
{
    APP_TOUCH_CAL_INSET,
    BSP_LCD_WIDTH  - 1U - APP_TOUCH_CAL_INSET,
    APP_TOUCH_CAL_INSET,
    BSP_LCD_WIDTH  - 1U - APP_TOUCH_CAL_INSET
};

static const uint16_t s_corner_y[4] =
{
    APP_TOUCH_CAL_INSET,
    APP_TOUCH_CAL_INSET,
    BSP_LCD_HEIGHT - 1U - APP_TOUCH_CAL_INSET,
    BSP_LCD_HEIGHT - 1U - APP_TOUCH_CAL_INSET
};

static const char * const s_corner_name[4] =
{
    "TOP-LEFT (red)",
    "TOP-RIGHT (green)",
    "BOTTOM-LEFT (blue)",
    "BOTTOM-RIGHT (yellow)"
};

static const uint16_t s_corner_color[4] =
{
    APP_TOUCH_CAL_COLOR_1,
    APP_TOUCH_CAL_COLOR_2,
    APP_TOUCH_CAL_COLOR_3,
    APP_TOUCH_CAL_COLOR_4
};

/** @brief 采到的四个角 raw 值 */
static uint16_t s_raw_x[4] = { 0U, 0U, 0U, 0U };
static uint16_t s_raw_y[4] = { 0U, 0U, 0U, 0U };

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  在指定位置画一个校准角标方块（以坐标为中心）
  * @note   边界夹紧交给 BSP_LCD_FillSquare()，它内部先夹左上角再裁剪宽高。
  */
static void cal_draw_mark(uint16_t cx, uint16_t cy, uint16_t color)
{
    (void)BSP_LCD_FillSquare(cx, cy, APP_TOUCH_CAL_MARK_SIZE, color);
}

/**
  * @brief  擦除一个校准角标（画成黑色）
  * @note   🔴 校准期间屏幕上**只能有一个方块**：四角同时显示时用户分不清该按
  *         哪个（实测会按错），四角数据整体错位、校准全废。
  */
static void cal_erase_mark(uint16_t cx, uint16_t cy)
{
    cal_draw_mark(cx, cy, BSP_COLOR_BLACK);
}

/**
  * @brief  过滤 0 后做原地插入排序，返回中位数
  * @retval 中位数；全部槽位都是 0 时返回 0
  *
  * @note   n=15 时插入排序 105 次比较，比 qsort 的函数指针开销还小，且不引入
  *         stdlib 依赖。中位数对离群值免疫，平均值会被个别离谱值拉偏。
  */
static uint16_t cal_median(uint16_t *buf, uint16_t n)
{
    uint16_t i;
    uint16_t j;
    uint16_t key;
    uint16_t m = 0U;    /* 有效样本数 */

    /* 把非 0 值前移，压掉失败槽位 */
    for (i = 0U; i < n; i++)
    {
        if (buf[i] != 0U)
        {
            buf[m] = buf[i];
            m++;
        }
    }
    if (m == 0U)
    {
        return 0U;
    }

    /* 只对前 m 个做插入排序 */
    for (i = 1U; i < m; i++)
    {
        key = buf[i];
        j = i;

        while ((j > 0U) && (buf[j - 1U] > key))
        {
            buf[j] = buf[j - 1U];
            j--;
        }
        buf[j] = key;
    }

    return buf[m / 2U];
}

/**
  * @brief  等待触摸按下并在同一点连续采样，取中位数
  * @retval BSP_OK / BSP_ERR_HAL
  *
  * @note   🔴 必须用 `BSP_Touch_Read()` 看 `pressed` 判"有没有按"，不能只看返回值：
  *         `BSP_Touch_ReadRaw()` 没触摸时也返回 BSP_OK（raw 保持原样）。
  *
  * @note   采样窗口刻意**不检测抬手**，一旦开始就采满 15 次：中途检测抬手会
  *         因"手指轻微抬起被判结束"而采到一半残值。
  */
static BSP_Status_t cal_sample_point(uint16_t *out_x, uint16_t *out_y)
{
    uint16_t bx[APP_TOUCH_CAL_SAMPLES];
    uint16_t by[APP_TOUCH_CAL_SAMPLES];
    BSP_Touch_State_t st;
    BSP_Touch_Raw_t   raw;
    uint16_t i;
    uint16_t ok_cnt = 0U;
    uint32_t guard  = 0U;
    uint16_t mx;
    uint16_t my;

    if ((out_x == NULL) || (out_y == NULL))
    {
        return BSP_ERR_PARAM;
    }

    *out_x = 0U;
    *out_y = 0U;

    /* ① 等到有触摸（最多 30 秒，防止用户走开导致永久阻塞） */
    for (guard = 0U; guard < 3000U; guard++)
    {
        if ((BSP_Touch_Read(&st) == BSP_OK) && (st.pressed != 0U))
        {
            break;
        }
        BSP_DelayMs(10U);
    }

    if (guard >= 3000U)
    {
        APP_Printf("[CAL] timeout waiting for touch\r\n");
        return BSP_ERR_HAL;
    }

    /* ② 连续采样。采不到就留 0，不中断 */
    for (i = 0U; i < APP_TOUCH_CAL_SAMPLES; i++)
    {
        uint16_t retry;

        bx[i] = 0U;
        by[i] = 0U;

        for (retry = 0U; retry < APP_TOUCH_CAL_SLOT_RETRY; retry++)
        {
            if ((BSP_Touch_Read(&st) == BSP_OK) &&
                (st.pressed != 0U) &&
                (BSP_Touch_ReadRaw(&raw) == BSP_OK))
            {
                bx[i] = raw.raw_x;
                by[i] = raw.raw_y;
                ok_cnt++;
                break;
            }
            BSP_DelayMs(3U);
        }

        /* 相邻采样之间必须留够 FIFO 蓄满的时间，见头文件说明 */
        BSP_DelayMs(APP_TOUCH_CAL_SAMPLE_GAP_MS);
    }

    /* ③ 有效样本数够门槛才作数 */
    if (ok_cnt < APP_TOUCH_CAL_MIN_OK_SAMPLES)
    {
        APP_Printf("[CAL] only %u/%u samples ok, point rejected\r\n",
                   (unsigned)ok_cnt, (unsigned)APP_TOUCH_CAL_SAMPLES);
        return BSP_ERR_HAL;
    }

    /* 🔴 cal_median 会原地排序并破坏数组，所以每个数组只算一次、存变量 */
    mx = cal_median(bx, APP_TOUCH_CAL_SAMPLES);
    my = cal_median(by, APP_TOUCH_CAL_SAMPLES);

    if ((mx == 0U) || (my == 0U))
    {
        APP_Printf("[CAL] median is zero, point rejected\r\n");
        return BSP_ERR_HAL;
    }

    APP_Printf("[CAL]   point ok: %u/%u samples, raw=(%u,%u)\r\n",
               (unsigned)ok_cnt, (unsigned)APP_TOUCH_CAL_SAMPLES,
               (unsigned)mx, (unsigned)my);

    *out_x = mx;
    *out_y = my;

    return BSP_OK;
}

/**
  * @brief  等待手指抬起
  * @note   连续 3 次 pressed==0 才认定抬起，避免单次读空被误判成抬手。
  */
static void cal_wait_release(void)
{
    uint8_t miss = 0U;
    BSP_Touch_State_t st;

    while (miss < 3U)
    {
        if ((BSP_Touch_Read(&st) == BSP_OK) && (st.pressed != 0U))
        {
            miss = 0U;
        }
        else
        {
            miss++;
        }
        BSP_DelayMs(20U);
    }
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t APP_TouchCal_Run(void)
{
    uint16_t x_min;
    uint16_t x_max;
    uint16_t y_min;
    uint16_t y_max;
    uint16_t x_at_min;
    uint16_t x_at_max;
    uint16_t y_at_min;
    uint16_t y_at_max;
    uint8_t  i;

    if (BSP_Touch_IsReady() == 0U)
    {
        APP_Printf("[CAL] touch not ready, abort\r\n");
        return BSP_ERR_NOT_INIT;
    }

    APP_Printf("\r\n");
    APP_Printf("================================================\r\n");
    APP_Printf("  TOUCH CALIBRATION - 4 points\r\n");
    APP_Printf("  Touch each colored square and HOLD STILL\r\n");
    APP_Printf("  until the prompt moves to the next one.\r\n");
    APP_Printf("================================================\r\n\r\n");

    (void)BSP_LCD_Clear(BSP_COLOR_BLACK);
    BSP_DelayMs(300U);      /* 给屏幕刷新留时间，让用户看清"开始校准了" */

    /* 依次采四个角：一次只亮一个 */
    for (i = 0U; i < 4U; i++)
    {
        uint8_t       attempt;
        BSP_Status_t  r = BSP_ERR_HAL;

        cal_draw_mark(s_corner_x[i], s_corner_y[i], s_corner_color[i]);
        BSP_DelayMs(150U);

        APP_Printf("[CAL] %u/4  please touch %s at (%u,%u)\r\n",
                   (unsigned)(i + 1U),
                   s_corner_name[i],
                   (unsigned)s_corner_x[i],
                   (unsigned)s_corner_y[i]);

        /* 整点重试：某角有效样本不够（手指抖了 / 压在边框死区）不该让整轮白跑 */
        for (attempt = 0U; attempt < APP_TOUCH_CAL_POINT_RETRY; attempt++)
        {
            r = cal_sample_point(&s_raw_x[i], &s_raw_y[i]);
            if (r == BSP_OK)
            {
                break;
            }

            if ((attempt + 1U) < APP_TOUCH_CAL_POINT_RETRY)
            {
                APP_Printf("[CAL] retry point %u (%u/%u) - lift and touch again\r\n",
                           (unsigned)(i + 1U),
                           (unsigned)(attempt + 1U),
                           (unsigned)APP_TOUCH_CAL_POINT_RETRY);
            }
        }

        if (r != BSP_OK)
        {
            APP_Printf("[CAL] sample failed at point %u, abort\r\n",
                       (unsigned)(i + 1U));
            (void)BSP_LCD_Clear(BSP_COLOR_BLACK);
            return BSP_ERR_HAL;
        }

        /* 采到了 → 变白，给"这个已收下"的即时反馈 */
        cal_draw_mark(s_corner_x[i], s_corner_y[i], BSP_COLOR_WHITE);

        APP_Printf("[CAL]   ok: raw_x=%u raw_y=%u\r\n",
                   (unsigned)s_raw_x[i], (unsigned)s_raw_y[i]);

        /* 等抬手，否则同一个按压会被当成下一次的起点 */
        cal_wait_release();
        BSP_DelayMs(200U);  /* 防抖：抬手瞬间可能有残留数据 */

        /* 🔴 擦除放在等抬手之后，否则手指下面突然变黑很怪 */
        cal_erase_mark(s_corner_x[i], s_corner_y[i]);
        BSP_DelayMs(150U);
    }

    x_min = s_raw_x[0];
    x_max = s_raw_x[0];
    y_min = s_raw_y[0];
    y_max = s_raw_y[0];
    x_at_min = s_corner_x[0];
    x_at_max = s_corner_x[0];
    y_at_min = s_corner_y[0];
    y_at_max = s_corner_y[0];

    for (i = 1U; i < 4U; i++)
    {
        if (s_raw_x[i] < x_min)
        {
            x_min    = s_raw_x[i];
            x_at_min = s_corner_x[i];
        }
        if (s_raw_x[i] > x_max)
        {
            x_max    = s_raw_x[i];
            x_at_max = s_corner_x[i];
        }
        if (s_raw_y[i] < y_min)
        {
            y_min    = s_raw_y[i];
            y_at_min = s_corner_y[i];
        }
        if (s_raw_y[i] > y_max)
        {
            y_max    = s_raw_y[i];
            y_at_max = s_corner_y[i];
        }
    }

    APP_Printf("\r\n[CAL] raw ranges: X[%u..%u] span=%u, Y[%u..%u] span=%u\r\n",
               (unsigned)x_min, (unsigned)x_max,
               (unsigned)(x_max - x_min),
               (unsigned)y_min, (unsigned)y_max,
               (unsigned)(y_max - y_min));

    /* 打印方向判定结果，便于人工核对是否镜像 */
    APP_Printf("[CAL] X: raw_min=%u at screen_x=%u | raw_max=%u at screen_x=%u\r\n",
               (unsigned)x_min, (unsigned)x_at_min,
               (unsigned)x_max, (unsigned)x_at_max);
    APP_Printf("[CAL] Y: raw_min=%u at screen_y=%u | raw_max=%u at screen_y=%u\r\n",
               (unsigned)y_min, (unsigned)y_at_min,
               (unsigned)y_max, (unsigned)y_at_max);

    if ((x_at_min == x_at_max) || (y_at_min == y_at_max))
    {
        APP_Printf("\r\n[CAL] *** FATAL: axis collapsed ***\r\n");
        APP_Printf("[CAL]   X: screen[%u..%u]  Y: screen[%u..%u]\r\n",
                   (unsigned)x_at_min, (unsigned)x_at_max,
                   (unsigned)y_at_min, (unsigned)y_at_max);
        APP_Printf("[CAL]   Two raw extrema came from the same screen edge.\r\n");
        APP_Printf("[CAL]   This means the touched corners did not match the\r\n");
        APP_Printf("[CAL]   prompted corners. Check LCD display orientation\r\n");
        APP_Printf("[CAL]   vs touch panel orientation (possible 180 deg flip).\r\n");
        APP_Printf("[CAL]   Calibration NOT applied.\r\n\r\n");
        (void)BSP_LCD_Clear(BSP_COLOR_BLACK);
        return BSP_ERR_HAL;
    }

    BSP_Touch_SetCalibration(x_min, x_max, y_min, y_max,
                             x_at_min, x_at_max, y_at_min, y_at_max);

    if (BSP_Touch_IsCalibrated() == 0U)
    {
        APP_Printf("[CAL] FAILED - span too small, is the panel connected?\r\n");
        (void)BSP_LCD_Clear(BSP_COLOR_BLACK);
        return BSP_ERR_HAL;
    }

    /* 打印可直接写进代码的宏（给要固化到固件的场景） */
    APP_Printf("\r\n");
    APP_Printf("---- paste into bsp_touch.h to persist ----\r\n");
    APP_Printf("#define BSP_TOUCH_CAL_X_RAW_MIN   %uU\r\n", (unsigned)x_min);
    APP_Printf("#define BSP_TOUCH_CAL_X_RAW_MAX   %uU\r\n", (unsigned)x_max);
    APP_Printf("#define BSP_TOUCH_CAL_Y_RAW_MIN   %uU\r\n", (unsigned)y_min);
    APP_Printf("#define BSP_TOUCH_CAL_Y_RAW_MAX   %uU\r\n", (unsigned)y_max);
    APP_Printf("-------------------------------------------\r\n");
    APP_Printf("[CAL] done. Touch anywhere to test.\r\n\r\n");

    (void)BSP_LCD_Clear(BSP_COLOR_BLACK);

    return BSP_OK;
}

uint8_t APP_TouchCal_CheckBootRequest(void)
{
    uint8_t  pressed = 0U;
    uint32_t i;

    for (i = 0U; i < 10U; i++)
    {
        /* ⚠️ 必须用 BSP_KEY_ReadRaw 而不是 BSP_KEY_IsPressed：
         *    本函数在调度器启动前调用，此时 uwTick 已冻住（调过 FreeRTOS API
         *    后中断被关），IsPressed 内部的 20ms 消抖永远走不完，
         *    结果恒定返回 0 —— 表现为"怎么按住上电都不进校准"。
         *    消抖在这里由 10 次 × 10ms 的外层循环完成。 */
        if (BSP_KEY_ReadRaw(BSP_KEY_B1) == 0U)
        {
            return 0U;      /* 只要有一次不是按下，就认定没按住 */
        }
        BSP_DelayMs(10U);
        pressed = 1U;
    }

    if (pressed == 0U)
    {
        return 0U;
    }

    APP_Printf("[CAL] B1 held at boot -> entering touch calibration\r\n");

    (void)APP_TouchCal_Run();

    /* 无论校准成功失败都返回 1：调用方应把校准当成独立的启动分支处理 */
    return 1U;
}

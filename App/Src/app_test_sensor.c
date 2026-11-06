/**
  ******************************************************************************
  * @file    app_test_sensor.c
  * @brief   编码器 / AHT20 / BMP280 三项自检实现
  ******************************************************************************
  *
  * 【共同的打印格式】
  *   每项都是三段：init 结果 → 采样明细 → 一行结论。
  *   这样 `app_selftest.c` 汇总时只要看最后那行 RESULT，
  *   中间明细留给排障用。
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "app_test.h"
#include "app_retarget.h"
#include "bsp_encoder.h"
#include "bsp_aht20.h"
#include "bsp_bmp280.h"
#include "cmsis_os.h"

#include <math.h>

/* Private define ------------------------------------------------------------*/

/** @brief 每个传感器采几次 */
#define SENSOR_TEST_ROUNDS      3U

/** @brief 两次采样之间等多久（ms）。AHT20 转换要 80ms，200ms 留足了 */
#define SENSOR_TEST_GAP_MS      200U

/** @brief 编码器观察时长（ms） */
#define ENCODER_TEST_MS         3000U

/** @brief 编码器采样间隔（ms） */
#define ENCODER_TEST_POLL_MS    100U

/* Exported functions --------------------------------------------------------*/

BSP_Status_t App_Test_Encoder(void)
{
    int32_t  start;
    int32_t  now;
    int32_t  delta_total = 0;
    int32_t  d;
    uint32_t t0;
    uint32_t elapsed;
    uint32_t next_poll;

    APP_Printf("[ENCODER] ==== self test ====\r\n");

    if (BSP_Encoder_Init() != BSP_OK)
    {
        APP_Printf("[ENCODER] init failed\r\n");
        APP_Printf("[ENCODER] RESULT: FAIL\r\n\r\n");
        return BSP_ERR_HAL;
    }

    APP_Printf("[ENCODER] rotate the knob for %u s (both directions)\r\n",
           (unsigned)(ENCODER_TEST_MS / 1000U));

    /* 归零，让日志里的数字从 0 起算，方便人对照"转了几格" */
    BSP_Encoder_SetCount(0);
    start = BSP_Encoder_GetCount();

    t0        = HAL_GetTick();
    next_poll = ENCODER_TEST_POLL_MS;
    elapsed   = 0U;

    while (elapsed < ENCODER_TEST_MS)
    {
        /* GetDelta 会清掉本次增量，所以累加起来才是总变化 */
        d = BSP_Encoder_GetDelta();

        if (d != 0)
        {
            delta_total += d;
            APP_Printf("[ENCODER] delta=%+ld total=%+ld\r\n",
                       (long)d, (long)delta_total);
        }

        if (elapsed >= next_poll)
        {
            /* 每 500ms 打一次当前值，即使没动也打，方便看"是不是完全没反应" */
            if ((elapsed % 500U) < ENCODER_TEST_POLL_MS)
            {
                APP_Printf("[ENCODER] t=%4lu ms count=%ld\r\n",
                           (unsigned long)elapsed,
                           (long)BSP_Encoder_GetCount());
            }
            next_poll += ENCODER_TEST_POLL_MS;
        }

        osDelay(ENCODER_TEST_POLL_MS);
        elapsed = HAL_GetTick() - t0;
    }

    now = BSP_Encoder_GetCount();

    APP_Printf("[ENCODER] start=%ld end=%ld delta_total=%+ld\r\n",
               (long)start, (long)now, (long)delta_total);

    if (delta_total == 0)
    {
        /* 不算失败：可能人就没转。但要把可能性列清楚，省得来回猜 */
        APP_Printf("[ENCODER] NOTE: no movement detected. if you did rotate, check:\r\n");
        APP_Printf("[ENCODER]   1) PB3 is JTDO by default -> Debug must be Serial Wire\r\n");
        APP_Printf("[ENCODER]   2) A/B phase wiring (PA5 / PB3)\r\n");
        APP_Printf("[ENCODER]   3) encoder VCC/GND\r\n");
        APP_Printf("[ENCODER] RESULT: SKIP (no rotation)\r\n\r\n");
        return BSP_OK;
    }

    APP_Printf("[ENCODER] direction: %s\r\n",
               (delta_total > 0) ? "CW (+)" : "CCW (-)");
    APP_Printf("[ENCODER] RESULT: PASS\r\n\r\n");
    return BSP_OK;
}

BSP_Status_t App_Test_AHT20(void)
{
    BSP_Status_t ret;
    uint8_t round;
    uint8_t ok_count = 0U;

    APP_Printf("[AHT20] ==== self test ====\r\n");

    ret = BSP_AHT20_Init();
    if (ret != BSP_OK)
    {
        APP_Printf("[AHT20] init failed: %s\r\n", BSP_StatusToStr(ret));
        APP_Printf("[AHT20] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    for (round = 0U; round < SENSOR_TEST_ROUNDS; round++)
    {
        float t = 0.0f;
        float h = 0.0f;

        ret = BSP_AHT20_Read(&t, &h);

        if (ret == BSP_OK)
        {
            APP_Printf("[AHT20] #%u temp=%.2f C humi=%.2f %%\r\n",
                       (unsigned)(round + 1U), (double)t, (double)h);
            ok_count++;
        }
        else
        {
            APP_Printf("[AHT20] #%u failed: %s\r\n",
                       (unsigned)(round + 1U), BSP_StatusToStr(ret));
        }

        if ((round + 1U) < SENSOR_TEST_ROUNDS)
        {
            osDelay(SENSOR_TEST_GAP_MS);
        }
    }

    if (ok_count == 0U)
    {
        APP_Printf("[AHT20] RESULT: FAIL\r\n\r\n");
        return BSP_ERR_HAL;
    }

    if (ok_count < SENSOR_TEST_ROUNDS)
    {
        /* 偶发失败多半是总线被别的设备占着，不算器件坏 */
        APP_Printf("[AHT20] RESULT: WARN (%u/%u ok)\r\n\r\n",
                   (unsigned)ok_count, (unsigned)SENSOR_TEST_ROUNDS);
        return BSP_OK;
    }

    APP_Printf("[AHT20] RESULT: PASS\r\n\r\n");
    return BSP_OK;
}

BSP_Status_t App_Test_BMP280(void)
{
    BSP_Status_t ret;
    uint8_t round;
    uint8_t ok_count = 0U;

    APP_Printf("[BMP280] ==== self test ====\r\n");

    ret = BSP_BMP280_Init();
    if (ret != BSP_OK)
    {
        APP_Printf("[BMP280] init failed: %s\r\n", BSP_StatusToStr(ret));

        if (ret == BSP_ERR_ID)
        {
            APP_Printf("[BMP280] CHIP_ID mismatch -> BME280 is 0x60, BMP280 is 0x58\r\n");
        }

        APP_Printf("[BMP280] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    for (round = 0U; round < SENSOR_TEST_ROUNDS; round++)
    {
        float t = 0.0f;
        float p = 0.0f;

        ret = BSP_BMP280_Read(&t, &p);

        if (ret == BSP_OK)
        {
            /* 海平面基准用标准大气压，海拔只用于"相对变化"参考 */
            float alt = 44330.0f * (1.0f - powf(p / 101325.0f, 0.1903f));

            APP_Printf("[BMP280] #%u temp=%.2f C press=%.1f Pa (%.2f hPa) alt=%.1f m\r\n",
                       (unsigned)(round + 1U), (double)t, (double)p,
                       (double)(p / 100.0f), (double)alt);

            /* 气压合理范围：珠峰顶 ~33000 Pa，死海 ~108000 Pa，留了余量 */
            if ((p < 30000.0f) || (p > 110000.0f))
            {
                APP_Printf("[BMP280] #%u pressure out of range\r\n",
                           (unsigned)(round + 1U));
            }
            else
            {
                ok_count++;
            }
        }
        else
        {
            APP_Printf("[BMP280] #%u failed: %s\r\n",
                       (unsigned)(round + 1U), BSP_StatusToStr(ret));
        }

        if ((round + 1U) < SENSOR_TEST_ROUNDS)
        {
            osDelay(SENSOR_TEST_GAP_MS);
        }
    }

    if (ok_count == 0U)
    {
        APP_Printf("[BMP280] RESULT: FAIL\r\n\r\n");
        return BSP_ERR_HAL;
    }

    if (ok_count < SENSOR_TEST_ROUNDS)
    {
        APP_Printf("[BMP280] RESULT: WARN (%u/%u ok)\r\n\r\n",
                   (unsigned)ok_count, (unsigned)SENSOR_TEST_ROUNDS);
        return BSP_OK;
    }

    APP_Printf("[BMP280] RESULT: PASS\r\n\r\n");
    return BSP_OK;
}

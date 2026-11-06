/**
  ******************************************************************************
  * @file    app_test_jy901s.c
  * @brief   JY901S 姿态模块自检：收 2 秒帧，打印姿态并判断通信质量
  ******************************************************************************
  *
  * 【判 PASS 的标准不是"收到数据"，而是"收到什么类型的数据"】
  *   JY901S 默认按固定顺序轮发四类帧（0x51~0x54）。只收到 0x51 收不到 0x53，
  *   说明模块配置被改过（比如关掉了角度输出），不是接线问题。
  *   所以结论里要打 valid 掩码，让人一眼看出缺哪类。
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "app_test.h"
#include "app_retarget.h"
#include "bsp_jy901s.h"
#include "cmsis_os.h"

#include <math.h>

/* Private define ------------------------------------------------------------*/

/** @brief 采样总时长 */
#define JY_TEST_MS          2000U

/** @brief 打印间隔 */
#define JY_TEST_LOG_MS      500U

/* Private functions ---------------------------------------------------------*/

/** @brief 把 valid 掩码翻成 "A G Y M" 这种可读串（缺的位显示 '-'） */
static const char *jy_valid_str(uint8_t valid)
{
    static char s[8];

    s[0] = (valid & BSP_JY901S_HAS_ACC)   ? 'A' : '-';
    s[1] = (valid & BSP_JY901S_HAS_GYRO)  ? 'G' : '-';
    s[2] = (valid & BSP_JY901S_HAS_ANGLE) ? 'Y' : '-';
    s[3] = (valid & BSP_JY901S_HAS_MAG)   ? 'M' : '-';
    s[4] = '\0';

    return s;
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t App_Test_JY901S(void)
{
    BSP_JY901S_Data_t d;
    BSP_JY901S_Stat_t st;
    uint32_t t0;
    uint32_t next_log;
    float acc_norm;

    APP_Printf("[JY901S] ==== self test ====\r\n");

    if (BSP_JY901S_Init() != BSP_OK)
    {
        APP_Printf("[JY901S] init failed (UART5 RX IT)\r\n");
        APP_Printf("[JY901S] RESULT: FAIL\r\n\r\n");
        return BSP_ERR_HAL;
    }

    BSP_JY901S_Reset();
    APP_Printf("[JY901S] sampling %u ms @ 115200\r\n", (unsigned)JY_TEST_MS);

    t0       = HAL_GetTick();
    next_log = JY_TEST_LOG_MS;

    while ((HAL_GetTick() - t0) < JY_TEST_MS)
    {
        if ((HAL_GetTick() - t0) >= next_log)
        {
            BSP_JY901S_Get(&d);
            BSP_JY901S_GetStat(&st);

            acc_norm = sqrtf((d.acc_g[0] * d.acc_g[0]) +
                             (d.acc_g[1] * d.acc_g[1]) +
                             (d.acc_g[2] * d.acc_g[2]));

            APP_Printf("[JY901S] t=%4lu ms frames=%lu | "
                       "roll %6.1f pitch %6.1f yaw %6.1f | |a| %.2f g | %s\r\n",
                       (unsigned long)(HAL_GetTick() - t0),
                       (unsigned long)st.frames,
                       (double)d.angle_deg[0],
                       (double)d.angle_deg[1],
                       (double)d.angle_deg[2],
                       (double)acc_norm,
                       jy_valid_str(d.valid));

            next_log += JY_TEST_LOG_MS;
        }

        osDelay(20U);
    }

    BSP_JY901S_GetStat(&st);
    BSP_JY901S_Get(&d);

    APP_Printf("[JY901S] frames=%lu bad_sum=%lu rx_err=%lu types=%s\r\n",
               (unsigned long)st.frames,
               (unsigned long)st.bad_sum,
               (unsigned long)st.rx_error,
               jy_valid_str(d.valid));

    /* ---- 结论 ---- */

    if (st.frames == 0U)
    {
        /* 一帧都没收对。按可能性从高到低列出来，省得来回猜 */
        APP_Printf("[JY901S] NOTE: no valid frame. check:\r\n");
        APP_Printf("[JY901S]   1) TX/RX crossed (module TX -> PD2, module RX -> PC12)\r\n");
        APP_Printf("[JY901S]   2) baud is 115200 8N1 on UART5\r\n");
        APP_Printf("[JY901S]   3) module VCC/GND (JY901S needs 3.3~5V, 5V preferred)\r\n");
        APP_Printf("[JY901S]   4) module still in config mode / output disabled\r\n");
        APP_Printf("[JY901S] RESULT: FAIL\r\n\r\n");
        return BSP_ERR_TIMEOUT;
    }

    if ((d.valid & BSP_JY901S_HAS_ANGLE) == 0U)
    {
        /* 有帧但没有姿态角：多半是模块被配置成只输出某几类 */
        APP_Printf("[JY901S] WARN: frames arrive but no 0x53 (angle) frame\r\n");
        APP_Printf("[JY901S] RESULT: WARN\r\n\r\n");
        return BSP_OK;
    }

    /* 静止时 |a| 应该接近 1g。差得远说明模块装歪、量程被改过，或者根本不是静止的 */
    acc_norm = sqrtf((d.acc_g[0] * d.acc_g[0]) +
                     (d.acc_g[1] * d.acc_g[1]) +
                     (d.acc_g[2] * d.acc_g[2]));

    if ((acc_norm < 0.8f) || (acc_norm > 1.2f))
    {
        APP_Printf("[JY901S] NOTE: |a| = %.2f g, expected ~1.0 at rest\r\n",
                   (double)acc_norm);
    }

    /* 校验失败多说明有丢字节，但既然收到了有效帧，功能算通 */
    if (st.bad_sum > st.frames)
    {
        APP_Printf("[JY901S] NOTE: bad_sum(%lu) > frames(%lu), check wiring/shielding\r\n",
                   (unsigned long)st.bad_sum, (unsigned long)st.frames);
    }

    APP_Printf("[JY901S] RESULT: PASS\r\n\r\n");
    return BSP_OK;
}

/**
  ******************************************************************************
  * @file    app_test_max30100.c
  * @brief   MAX30100 心率血氧自检 —— 采 8 秒，每秒打一行状态，最后给结论
  ******************************************************************************
  *
  * 【为什么不用 BSP_Max30100_Poll()，而是自己 ReadRaw + Process】
  *   Poll 只返回"处理了几个样本"，拿不到原始波形。
  *   自检的价值恰恰在于**看到原始值**：
  *     · ir 一直是 0        → LED 没亮 / 模式配错
  *     · ir 忽大忽小无规律  → 接触不良
  *     · dc_ir 稳在某个值   → 这一路是通的
  *   自己拆开读，既能喂算法又能把中间量打出来，多写 5 行很值。
  *
  * 【打印节流】
  *   50Hz × 8 秒 = 400 个样本。每样本打一行会把串口淹掉，
  *   所以按"每满 1 秒"打一次，8 行足够看出趋势。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "app_test.h"
#include "app_retarget.h"
#include "bsp_max30100.h"
#include "cmsis_os.h"

#include <string.h>

/* Private define ------------------------------------------------------------*/

/** @brief 单次最多取多少个样本（等于 FIFO 深度） */
#define TEST_MAX_PER_POLL       16U

/** @brief 打印间隔（ms） */
#define TEST_LOG_INTERVAL_MS    1000U

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  采样并处理一批样本
  * @param  res 结果统计，累加进去
  * @retval 本次处理的样本数
  */
static uint8_t test_pump(App_Test_VitalInfo_t *res)
{
    uint16_t red[TEST_MAX_PER_POLL];
    uint16_t ir[TEST_MAX_PER_POLL];
    uint8_t  n = 0U;
    uint8_t  i;

    if (BSP_Max30100_ReadRaw(red, ir, TEST_MAX_PER_POLL, &n) != BSP_OK)
    {
        return 0U;
    }

    res->polls++;

    /* 一次就读回满 FIFO，说明轮询间隔太长了，下一拍可能溢出 */
    if (n >= TEST_MAX_PER_POLL)
    {
        res->fifo_overrun++;
    }

    for (i = 0U; i < n; i++)
    {
        BSP_Max30100_Process(red[i], ir[i]);
    }

    if (n > 0U)
    {
        res->samples      += n;
        res->raw_ir_last   = ir[n - 1U];
    }

    return n;
}

/** @brief 打一行实时状态 */
static void test_log_line(uint32_t elapsed_ms, const App_Test_VitalInfo_t *res)
{
    BSP_Max30100_Vital_t vital;

    BSP_Max30100_GetVital(&vital);

    if (vital.valid != 0U)
    {
        APP_Printf("[MAX30100] t=%5lu ms samples=%3lu ir=%5u hr=%3u bpm spo2=%5.1f %% finger=%c\r\n",
                   (unsigned long)elapsed_ms,
                   (unsigned long)res->samples,
                   (unsigned)res->raw_ir_last,
                   (unsigned)vital.heart_rate,
                   (double)vital.spo2,
                   (res->finger != 0U) ? 'Y' : 'N');
    }
    else
    {
        APP_Printf("[MAX30100] t=%5lu ms samples=%3lu ir=%5u hr=  --      spo2=  --   finger=%c\r\n",
                   (unsigned long)elapsed_ms,
                   (unsigned long)res->samples,
                   (unsigned)res->raw_ir_last,
                   (res->finger != 0U) ? 'Y' : 'N');
    }
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t App_Test_MAX30100_Sample(uint32_t duration_ms, App_Test_VitalInfo_t *result)
{
    App_Test_VitalInfo_t local;
    BSP_Status_t          ret;
    uint32_t              t0;
    uint32_t              elapsed;
    uint32_t              next_log;
    uint8_t               got_any = 0U;

    if (result != NULL)
    {
        (void)memset(result, 0, sizeof(*result));
    }

    (void)memset(&local, 0, sizeof(local));

    if (duration_ms == 0U)
    {
        duration_ms = APP_TEST_VITAL_MS;
    }

    APP_Printf("\r\n[MAX30100] ==== self test ====\r\n");

    /* ---- ① 重新初始化，让 FIFO 和算法状态都干净 ----
     * 启动流程里已经 Init 过一次了，这里再调是为了"自检可以单独跑"：
     * 如果有人在别处已经跑了一段，算法状态是脏的，结果会飘。 */
    ret = BSP_Max30100_Init();

    if (ret != BSP_OK)
    {
        APP_Printf("[MAX30100] init failed: %s\r\n", BSP_StatusToStr(ret));

        if (ret == BSP_ERR_ID)
        {
            /* 最常见的情况：买的是 MAX30102（PART_ID 0x15），寄存器不兼容 */
            APP_Printf("[MAX30100] PART_ID mismatch -> check module is MAX30100, "
                       "not MAX30102\r\n");
        }

        APP_Printf("[MAX30100] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    APP_Printf("[MAX30100] init ok, sampling %lu ms @ %u ms/poll\r\n",
               (unsigned long)duration_ms, (unsigned)APP_TEST_VITAL_POLL_MS);
    APP_Printf("[MAX30100] put your finger on the sensor now\r\n");

    t0       = HAL_GetTick();
    next_log = TEST_LOG_INTERVAL_MS;
    elapsed  = 0U;

    /* ---- ② 采样循环 ---- */
    while (elapsed < duration_ms)
    {
        if (test_pump(&local) > 0U)
        {
            got_any = 1U;

            /* 手指判断用最新一次的 IR 原始值。阈值见头文件的说明 */
            local.finger = (local.raw_ir_last > APP_TEST_FINGER_MIN) ? 1U : 0U;
        }

        if (elapsed >= next_log)
        {
            test_log_line(elapsed, &local);
            next_log += TEST_LOG_INTERVAL_MS;
        }

        osDelay(APP_TEST_VITAL_POLL_MS);
        elapsed = HAL_GetTick() - t0;
    }

    /* ---- ③ 汇总 ---- */
    {
        BSP_Max30100_Vital_t vital;

        BSP_Max30100_GetVital(&vital);

        local.heart_rate  = vital.heart_rate;
        local.spo2        = vital.spo2;
        local.vital_valid = vital.valid;

        APP_Printf("[MAX30100] ==== summary ====\r\n");
        APP_Printf("[MAX30100] samples=%lu polls=%lu fifo_full_hits=%lu\r\n",
                   (unsigned long)local.samples,
                   (unsigned long)local.polls,
                   (unsigned long)local.fifo_overrun);

        if (local.vital_valid != 0U)
        {
            APP_Printf("[MAX30100] hr=%u bpm spo2=%.1f %%\r\n",
                       (unsigned)local.heart_rate, (double)local.spo2);
        }

        if (local.fifo_overrun > 0U)
        {
            APP_Printf("[MAX30100] WARN: FIFO hit full %lu times, "
                       "poll interval may be too long\r\n",
                       (unsigned long)local.fifo_overrun);
        }
    }

    /* ---- ④ 结论 ---- */
    if (got_any == 0U)
    {
        /* 一个样本都没读到：要么卡在 shutdown（MODE_CONFIG 配错）、
         * 要么 LED 没供电、要么根本没接模块。 */
        APP_Printf("[MAX30100] no sample at all -> check MODE_CONFIG / LED power\r\n");
        APP_Printf("[MAX30100] RESULT: FAIL (no data)\r\n\r\n");
        ret = BSP_ERR_TIMEOUT;
    }
    else if (local.vital_valid == 0U)
    {
        /* 有数据但算法没收敛：多半是手指没贴好或光太弱 */
        APP_Printf("[MAX30100] data present but vital not ready "
                   "(finger off or signal too weak)\r\n");
        APP_Printf("[MAX30100] RESULT: SKIP (need finger contact)\r\n\r\n");
        ret = BSP_OK;
    }
    else
    {
        APP_Printf("[MAX30100] RESULT: PASS\r\n\r\n");
        ret = BSP_OK;
    }

    if (result != NULL)
    {
        *result = local;
    }

    return ret;
}

/* Exported functions ---- 表驱动入口 --------------------------------------- */

/**
  * @brief  MAX30100 自检（统一签名，供 app_test_runner 的表调用）
  * @note   采样明细已在内部按秒打印，这里不往外传。
  *         要拿明细请调 `App_Test_MAX30100_Sample(0U, &info)`。
  */
BSP_Status_t App_Test_MAX30100(void)
{
    return App_Test_MAX30100_Sample(0U, NULL);
}

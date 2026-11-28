/**
  ******************************************************************************
  * @file    app_test_runner.c
  * @brief   自检统一调度 —— 函数表 + 顺序执行 + 汇总
  ******************************************************************************
  *
  * 【表的设计】
  *   每一项是 `{ 名字, 入口函数 }`。名字会出现在汇总表里，
  *   所以统一 8 字符宽，打印出来对齐好看。
  *
  * 【五项现在是完全对称的】
  *   每一项都统一成 `BSP_Status_t App_Test_Xxx(void)`，
  *   需要明细/时长的版本另开了 `_Sample` 后缀的接口
  *   （SD 卡的 `App_Test_SDCard_Sample`、MAX30100 的 `App_Test_MAX30100_Sample`）。
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "app_test.h"
#include "app_retarget.h"




#include <string.h>

/* Private types -------------------------------------------------------------*/

/** @brief 一个测试项 */
typedef struct
{
    const char   *name;     /**< 汇总表里显示的名字，8 字符内 */
    BSP_Status_t (*run)(void);
} AppTestItem_t;

/* Private variables ---------------------------------------------------------*/

/**
  * @brief 测试项表（执行顺序 = 表序）
  * @note  🔴 顺序有讲究：把快的、不依赖人的放前面。
  *        编码器放第一是因为它需要人转动，早开始早有机会转；
  *        MAX30100 放最后是因为要 8 秒，而且手指要一直按着。
  *
  *        ⚠️ 加新项时注意：SD 和 MAX30100 都会改写外设状态
  *           （SD 会挂载/卸载卷），别把依赖它们的项排在后面。
  */
static const AppTestItem_t s_test_table[] =
{
    { "ENCODER", App_Test_Encoder   },
    { "AHT20  ", App_Test_AHT20     },
    { "BMP280 ", App_Test_BMP280    },
    { "EEPROM ", App_Test_EEPROM    },
    { "W25Q64 ", App_Test_Flash     },
    { "JY901S ", App_Test_JY901S    },
    { "SDCARD ", App_Test_SDCard    },
    { "MAX3010", App_Test_MAX30100  },
};

#define APP_TEST_COUNT  (sizeof(s_test_table) / sizeof(s_test_table[0]))

/* Exported functions --------------------------------------------------------*/

void App_Test_RunAll(App_Test_Summary_t *summary)
{
    App_Test_Summary_t local;
    uint32_t t_all;

    (void)memset(&local, 0, sizeof(local));

    t_all = HAL_GetTick();

    APP_Printf("\r\n[TEST] ######## self test start (%u items) ########\r\n",
               (unsigned)APP_TEST_COUNT);

    for (uint32_t i = 0U; i < APP_TEST_COUNT; i++)
    {
        const AppTestItem_t *item = &s_test_table[i];
        BSP_Status_t ret;
        uint32_t t_item = HAL_GetTick();

        ret = item->run();

        APP_Printf("[TEST] %s : %-20s (%lu ms)\r\n",
                   item->name,
                   BSP_StatusToStr(ret),
                   (unsigned long)(HAL_GetTick() - t_item));

        local.total++;

        if (ret == BSP_OK)
        {
            local.pass++;
        }
        else
        {
            local.fail++;
        }
    }

    /* ---- 汇总表。单独打一遍，方便在滚屏日志里一眼找到 ---- */
    APP_Printf("[TEST] ---------------- summary ----------------\r\n");
    APP_Printf("[TEST] total %u | PASS %u | FAIL %u | %lu ms\r\n",
               (unsigned)local.total,
               (unsigned)local.pass,
               (unsigned)local.fail,
               (unsigned long)(HAL_GetTick() - t_all));

    if (local.fail == 0U)
    {
        APP_Printf("[TEST] ######## ALL PASS ########\r\n\r\n");
    }
    else
    {
        /* 不中断执行，只提示"往上翻看哪项红了" */
        APP_Printf("[TEST] ######## %u FAILED - scroll up for detail ########\r\n\r\n",
                   (unsigned)local.fail);
    }

    if (summary != NULL)
    {
        *summary = local;
    }
}

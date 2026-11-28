/**
  ******************************************************************************
  * @file    app_test_eeprom.c
  * @brief   AT24C64 读写自检：跨页写入 + 回读比对 + 还原原内容
  ******************************************************************************
  *
  * 【为什么测试地址要故意跨页】
  *   0x1C 起写 12 字节 → 越过 0x20 这条页边界。
  *   如果不跨页，`BSP_AT24C64_Write` 里那段拆分逻辑根本不会被执行到，
  *   测了等于没测。跨页写错的现象是"后 8 个字节回卷到页首，把开头的
  *   东西覆盖了"，只有真跨过去才看得见。
  *
  * 【为什么要备份 / 还原】
  *   EEPROM 里可能有别人存的东西（标定参数、序列号）。自检不该是破坏性的，
  *   所以顺序是：读原值 → 写图案 → 比对 → 写回原值 → 再比对。
  *   顺带把"写"和"读"各跑了两遍，比只跑一遍更容易暴露偶发问题。
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "app_test.h"
#include "app_retarget.h"
#include "bsp_at24c64.h"

#include <string.h>

/* Private define ------------------------------------------------------------*/

/** @brief 测试起始地址。0x1C + 12 = 0x28，跨过 0x20 页边界 */
#define EEPROM_TEST_ADDR    0x001CU

/** @brief 测试字节数 */
#define EEPROM_TEST_LEN     12U

/* Private variables ---------------------------------------------------------*/

/**
  * @brief 三个缓冲都放 .bss
  * @note  不能合成两个：备份必须一直保留到"还原"那一步，
  *        而回读缓冲在还原之后还要再用一次。用两个会互相覆盖。
  */
static uint8_t s_backup[EEPROM_TEST_LEN];     /**< 原内容 */
static uint8_t s_pattern[EEPROM_TEST_LEN];    /**< 待写入的图案 */
static uint8_t s_readback[EEPROM_TEST_LEN];   /**< 回读结果 */

/* Private functions ---------------------------------------------------------*/

/** @brief 打一行十六进制，失败时用来对比
  * @note  🔴 必须拼成一行再一次性输出。逐字节调 APP_Printf 时锁是**每次释放**的，
  *        别的任务能插进来把这一行劈成两半（日志里出现过
  *        `[BSP] AT24C64: ready [EEPROM] original: ...` 这种串行）。
  */
static void eeprom_dump(const char *tag, const uint8_t *p, uint16_t len)
{
    char     line[128];
    size_t   pos;
    uint16_t i;

    pos = (size_t)snprintf(line, sizeof(line), "[EEPROM] %s:", tag);

    for (i = 0U; (i < len) && (pos < sizeof(line)); i++)
    {
        int w = snprintf(line + pos, sizeof(line) - pos, " %02X", (unsigned)p[i]);

        if (w <= 0)
        {
            break;
        }

        pos += (size_t)w;
    }

    APP_Printf("%s\r\n", line);
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t App_Test_EEPROM(void)
{
    BSP_Status_t ret;
    uint8_t i;

    APP_Printf("[EEPROM] ==== self test ====\r\n");

    ret = BSP_AT24C64_Init();
    if (ret != BSP_OK)
    {
        APP_Printf("[EEPROM] init failed: %s\r\n", BSP_StatusToStr(ret));
        APP_Printf("[EEPROM] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    /* ---- ① 备份原内容 ---- */
    ret = BSP_AT24C64_Read(EEPROM_TEST_ADDR, s_backup, EEPROM_TEST_LEN);
    if (ret != BSP_OK)
    {
        APP_Printf("[EEPROM] read original failed: %s\r\n", BSP_StatusToStr(ret));
        APP_Printf("[EEPROM] RESULT: FAIL\r\n\r\n");
        return ret;
    }
    eeprom_dump("original", s_backup, EEPROM_TEST_LEN);

    /* ---- ② 写测试图案（跨页，内部应被拆成两次）---- */
    for (i = 0U; i < EEPROM_TEST_LEN; i++)
    {
        s_pattern[i] = (uint8_t)(0xA5U ^ (uint8_t)(i * 0x11U));
    }

    ret = BSP_AT24C64_Write(EEPROM_TEST_ADDR, s_pattern, EEPROM_TEST_LEN);
    if (ret != BSP_OK)
    {
        APP_Printf("[EEPROM] write failed: %s\r\n", BSP_StatusToStr(ret));
        (void)BSP_AT24C64_Write(EEPROM_TEST_ADDR, s_backup, EEPROM_TEST_LEN);
        APP_Printf("[EEPROM] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    /* ---- ③ 回读比对 ---- */
    ret = BSP_AT24C64_Read(EEPROM_TEST_ADDR, s_readback, EEPROM_TEST_LEN);
    if (ret != BSP_OK)
    {
        APP_Printf("[EEPROM] read back failed: %s\r\n", BSP_StatusToStr(ret));
        (void)BSP_AT24C64_Write(EEPROM_TEST_ADDR, s_backup, EEPROM_TEST_LEN);
        APP_Printf("[EEPROM] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    if (memcmp(s_readback, s_pattern, EEPROM_TEST_LEN) != 0)
    {
        eeprom_dump("expect  ", s_pattern, EEPROM_TEST_LEN);
        eeprom_dump("read    ", s_readback, EEPROM_TEST_LEN);
        APP_Printf("[EEPROM] verify FAILED (page split broken?)\r\n");
        (void)BSP_AT24C64_Write(EEPROM_TEST_ADDR, s_backup, EEPROM_TEST_LEN);
        APP_Printf("[EEPROM] RESULT: FAIL\r\n\r\n");
        return BSP_ERR_VERIFY;
    }
    APP_Printf("[EEPROM] write+verify ok (%u B, crossed page boundary)\r\n",
               (unsigned)EEPROM_TEST_LEN);

    /* ---- ④ 还原原内容并确认 ---- */
    ret = BSP_AT24C64_Write(EEPROM_TEST_ADDR, s_backup, EEPROM_TEST_LEN);
    if (ret != BSP_OK)
    {
        APP_Printf("[EEPROM] restore failed: %s (original lost!)\r\n",
                   BSP_StatusToStr(ret));
        APP_Printf("[EEPROM] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    ret = BSP_AT24C64_Read(EEPROM_TEST_ADDR, s_readback, EEPROM_TEST_LEN);
    if ((ret != BSP_OK) || (memcmp(s_readback, s_backup, EEPROM_TEST_LEN) != 0))
    {
        APP_Printf("[EEPROM] restore verify FAILED\r\n");
        APP_Printf("[EEPROM] RESULT: FAIL\r\n\r\n");
        return BSP_ERR_VERIFY;
    }
    APP_Printf("[EEPROM] restored original content\r\n");

    APP_Printf("[EEPROM] RESULT: PASS\r\n\r\n");
    return BSP_OK;
}

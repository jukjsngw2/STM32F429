/**
  ******************************************************************************
  * @file    app_test_flash.c
  * @brief   W25Q64 自检：擦扇区 → 校验全 0xFF → 跨页写 → 回读比对 → 清空
  ******************************************************************************
  *
  * 【为什么测最后一个扇区】
  *   前 4KB 通常留给"将来的配置/资源索引"，末尾一般空着。
  *   但 NOR 没有"局部擦除"，测哪个扇区就会把那个扇区清掉 ——
  *   所以固定用 **0x7FF000（最后 4KB）**，跑完再擦一次，不留下垃圾。
  *
  * 【为什么写 512 字节】
  *   256 字节正好一页，测不到分页拆分；512 字节跨两页，
  *   `BSP_W25Q64_Write()` 里那段 room 计算才会真正被执行到。
  *
  * 【为什么要先读一次 0xFF】
  *   擦除成功的标志就是读出全 0xFF。这一步同时验证了"擦"和"读"两条路径，
  *   比只测"写进去读出来一样"更能定位问题：
  *   读不是 FF → 擦没生效（或被写保护）；写回读不一致 → 页编程有问题。
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "app_test.h"
#include "app_retarget.h"
#include "bsp_w25q64.h"

#include <string.h>

/* Private define ------------------------------------------------------------*/

/** @brief 测试扇区：最后一个 4KB。🔴 会擦掉这个扇区里的所有内容 */
#define FLASH_TEST_ADDR     0x7FF000UL

/** @brief 测试长度：跨两个 256B 页 */
#define FLASH_TEST_LEN      512U

/* Private variables ---------------------------------------------------------*/

/** @brief 写入图案与回读缓冲，放 .bss 不占任务栈 */
static uint8_t s_flash_pat[FLASH_TEST_LEN];
static uint8_t s_flash_buf[FLASH_TEST_LEN];

/* Private functions ---------------------------------------------------------*/

/** @brief 检查一段数据是否全为 0xFF（擦除后的状态） */
static uint8_t flash_all_ff(const uint8_t *p, uint32_t len)
{
    uint32_t i;

    for (i = 0U; i < len; i++)
    {
        if (p[i] != 0xFFU)
        {
            return 0U;
        }
    }
    return 1U;
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t App_Test_Flash(void)
{
    BSP_Status_t ret;
    uint32_t t0;
    uint32_t t_erase;
    uint32_t t_write;
    uint32_t t_read;
    uint32_t i;

    APP_Printf("[W25Q64] ==== self test ====\r\n");

    ret = BSP_W25Q64_Init();
    if (ret != BSP_OK)
    {
        APP_Printf("[W25Q64] init failed: %s\r\n", BSP_StatusToStr(ret));
        APP_Printf("[W25Q64] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    APP_Printf("[W25Q64] test sector 0x%06lX (will be erased, %u B from 0x%06lX)\r\n",
               (unsigned long)FLASH_TEST_ADDR,
               (unsigned)FLASH_TEST_LEN,
               (unsigned long)FLASH_TEST_ADDR);

    /* ---- ① 擦除扇区 ---- */
    t0 = HAL_GetTick();
    ret = BSP_W25Q64_EraseSector(FLASH_TEST_ADDR);
    t_erase = HAL_GetTick() - t0;

    if (ret != BSP_OK)
    {
        APP_Printf("[W25Q64] erase failed: %s (%lu ms)\r\n",
                   BSP_StatusToStr(ret), (unsigned long)t_erase);
        APP_Printf("[W25Q64] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    /* ---- ② 确认真的擦干净了（应全 0xFF）---- */
    t0 = HAL_GetTick();
    ret = BSP_W25Q64_Read(FLASH_TEST_ADDR, s_flash_buf, FLASH_TEST_LEN);
    t_read = HAL_GetTick() - t0;

    if (ret != BSP_OK)
    {
        APP_Printf("[W25Q64] read after erase failed: %s\r\n", BSP_StatusToStr(ret));
        APP_Printf("[W25Q64] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    if (flash_all_ff(s_flash_buf, FLASH_TEST_LEN) == 0U)
    {
        APP_Printf("[W25Q64] erase did NOT clear the sector (not 0xFF)\r\n");
        APP_Printf("[W25Q64]   -> check /WP(3) and /HOLD(7) are pulled to VCC\r\n");
        APP_Printf("[W25Q64] RESULT: FAIL\r\n\r\n");
        return BSP_ERR_VERIFY;
    }

    /* ---- ③ 写 512 B（跨两页）---- */
    for (i = 0U; i < FLASH_TEST_LEN; i++)
    {
        s_flash_pat[i] = (uint8_t)(0x5AU ^ (i * 0x1DU));
    }

    t0 = HAL_GetTick();
    ret = BSP_W25Q64_Write(FLASH_TEST_ADDR, s_flash_pat, FLASH_TEST_LEN);
    t_write = HAL_GetTick() - t0;

    if (ret != BSP_OK)
    {
        APP_Printf("[W25Q64] write failed: %s (%lu ms)\r\n",
                   BSP_StatusToStr(ret), (unsigned long)t_write);
        (void)BSP_W25Q64_EraseSector(FLASH_TEST_ADDR);
        APP_Printf("[W25Q64] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    /* ---- ④ 回读比对 ---- */
    t0 = HAL_GetTick();
    ret = BSP_W25Q64_Read(FLASH_TEST_ADDR, s_flash_buf, FLASH_TEST_LEN);
    t_read = HAL_GetTick() - t0;

    if (ret != BSP_OK)
    {
        APP_Printf("[W25Q64] read back failed: %s\r\n", BSP_StatusToStr(ret));
        (void)BSP_W25Q64_EraseSector(FLASH_TEST_ADDR);
        APP_Printf("[W25Q64] RESULT: FAIL\r\n\r\n");
        return ret;
    }

    if (memcmp(s_flash_buf, s_flash_pat, FLASH_TEST_LEN) != 0)
    {
        for (i = 0U; i < FLASH_TEST_LEN; i++)
        {
            if (s_flash_buf[i] != s_flash_pat[i])
            {
                APP_Printf("[W25Q64] first mismatch at +%lu: expect %02X got %02X\r\n",
                           (unsigned long)i,
                           (unsigned)s_flash_pat[i], (unsigned)s_flash_buf[i]);
                break;
            }
        }
        APP_Printf("[W25Q64] write+verify FAILED (page split broken?)\r\n");
        (void)BSP_W25Q64_EraseSector(FLASH_TEST_ADDR);
        APP_Printf("[W25Q64] RESULT: FAIL\r\n\r\n");
        return BSP_ERR_VERIFY;
    }

    /* ---- ⑤ 擦掉测试数据 ---- */
    (void)BSP_W25Q64_EraseSector(FLASH_TEST_ADDR);

    APP_Printf("[W25Q64] erase %lu ms | write %lu ms | read %lu ms\r\n",
               (unsigned long)t_erase, (unsigned long)t_write, (unsigned long)t_read);
    APP_Printf("[W25Q64] RESULT: PASS\r\n\r\n");
    return BSP_OK;
}

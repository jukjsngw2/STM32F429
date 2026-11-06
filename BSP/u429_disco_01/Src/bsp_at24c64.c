/**
  ******************************************************************************
  * @file    bsp_at24c64.c
  * @brief   EEPROM AT24C64 读写（I2C3 / 0x50 / 8KB / 32 字节页）
  ******************************************************************************
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_at24c64.h"
#include "i2c.h"            /* hi2c3（CubeMX 生成） */

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_AT24C64_WaitReady(uint32_t timeout_ms)
{
    uint32_t t0 = HAL_GetTick();

    for (;;)
    {
        /* Trials 给 2 次：第一次可能正好落在编程窗口里，立刻重试一次能少等一轮 */
        if (HAL_I2C_IsDeviceReady(&BSP_AT24C64_I2C_HANDLE,
                                  (uint16_t)(BSP_AT24C64_I2C_ADDR << 1),
                                  2U,
                                  BSP_AT24C64_I2C_TIMEOUT_MS) == HAL_OK)
        {
            return BSP_OK;
        }

        if ((HAL_GetTick() - t0) >= timeout_ms)
        {
            return BSP_ERR_TIMEOUT;
        }
    }
}

BSP_Status_t BSP_AT24C64_Init(void)
{
    /* 🔴 EEPROM 没有 WHO_AM_I，"在线"只能靠地址应答来证明。
     *    顺带这一步也把"上一轮复位前没写完的编程周期"等过去了。 */
    if (BSP_AT24C64_WaitReady(BSP_AT24C64_WRITE_TIMEOUT_MS) != BSP_OK)
    {
        BSP_LOG("AT24C64: no ACK at 0x%02X", (unsigned)BSP_AT24C64_I2C_ADDR);
        return BSP_ERR_HAL;
    }

    BSP_LOG("AT24C64: ready at 0x%02X (%u B, page %u)",
            (unsigned)BSP_AT24C64_I2C_ADDR,
            (unsigned)BSP_AT24C64_SIZE,
            (unsigned)BSP_AT24C64_PAGE_SIZE);
    return BSP_OK;
}

BSP_Status_t BSP_AT24C64_Read(uint16_t addr, void *buf, uint16_t len)
{
    if ((buf == NULL) || (len == 0U))
    {
        return BSP_ERR_PARAM;
    }

    if (((uint32_t)addr + (uint32_t)len) > BSP_AT24C64_SIZE)
    {
        return BSP_ERR_PARAM;
    }

    /* 顺序读不拆页：芯片自己递增地址，到 0x1FFF 会回卷到 0x0000 */
    if (HAL_I2C_Mem_Read(&BSP_AT24C64_I2C_HANDLE,
                         (uint16_t)(BSP_AT24C64_I2C_ADDR << 1),
                         addr,
                         I2C_MEMADD_SIZE_16BIT,
                         (uint8_t *)buf,
                         len,
                         BSP_AT24C64_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

BSP_Status_t BSP_AT24C64_Write(uint16_t addr, const void *buf, uint16_t len)
{
    const uint8_t *src = (const uint8_t *)buf;
    uint16_t cur  = addr;
    uint16_t left = len;

    if ((buf == NULL) || (len == 0U))
    {
        return BSP_ERR_PARAM;
    }

    if (((uint32_t)addr + (uint32_t)len) > BSP_AT24C64_SIZE)
    {
        return BSP_ERR_PARAM;
    }

    while (left > 0U)
    {
        /* 本页剩余空间。写跨过页边界会回卷到页首覆盖旧数据，所以必须在这里切断 */
        uint16_t room  = (uint16_t)(BSP_AT24C64_PAGE_SIZE - (cur % BSP_AT24C64_PAGE_SIZE));
        uint16_t chunk = (left < room) ? left : room;

        if (HAL_I2C_Mem_Write(&BSP_AT24C64_I2C_HANDLE,
                              (uint16_t)(BSP_AT24C64_I2C_ADDR << 1),
                              cur,
                              I2C_MEMADD_SIZE_16BIT,
                              (uint8_t *)src,
                              chunk,
                              BSP_AT24C64_I2C_TIMEOUT_MS) != HAL_OK)
        {
            return BSP_ERR_HAL;
        }

        /* 🔴 必须等内部编程完成。这段时间芯片对所有地址都不应答，
         *    直接发下一页的 START 会拿到 NAK —— 现象是"只有第一页写得进去"。 */
        if (BSP_AT24C64_WaitReady(BSP_AT24C64_WRITE_TIMEOUT_MS) != BSP_OK)
        {
            BSP_LOG("AT24C64: write cycle timeout at 0x%04X", (unsigned)cur);
            return BSP_ERR_TIMEOUT;
        }

        cur  = (uint16_t)(cur + chunk);
        src += chunk;
        left = (uint16_t)(left - chunk);
    }

    return BSP_OK;
}

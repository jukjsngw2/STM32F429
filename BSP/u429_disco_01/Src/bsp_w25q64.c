/**
  ******************************************************************************
  * @file    bsp_w25q64.c
  * @brief   W25Q64 SPI NOR Flash 驱动（8MB，与 TF 卡共用 SPI4 / 片选 PE3）
  ******************************************************************************
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_w25q64.h"
#include "spi.h"            /* hspi4（CubeMX 生成） */

/* Private define ------------------------------------------------------------*/

/** @brief 指令集（只用到 6 条，其余的 QSPI/安全区指令本工程不需要） */
#define W25Q_CMD_PAGE_PROGRAM   0x02U   /**< 页编程，跟 24 位地址 + 数据 */
#define W25Q_CMD_READ_DATA      0x03U   /**< 读数据，跟 24 位地址 */
#define W25Q_CMD_READ_STATUS1   0x05U   /**< 状态寄存器 1（bit0 = BUSY） */
#define W25Q_CMD_WRITE_ENABLE   0x06U   /**< 写使能，每次写/擦前都要发 */
#define W25Q_CMD_SECTOR_ERASE   0x20U   /**< 4KB 扇区擦除 */
#define W25Q_CMD_JEDEC_ID       0x9FU   /**< 读 ID，返回 3 字节 */

/** @brief 单字节/单次传输的 HAL 超时（ms） */
#define W25Q_SPI_TIMEOUT_MS     100U

/** @brief 页编程最长等待（手册 typ 0.7ms / max 3ms，给足余量） */
#define W25Q_PAGE_TIMEOUT_MS    20U

/** @brief 扇区擦除最长等待（手册 typ 45ms / max 400ms） */
#define W25Q_ERASE_TIMEOUT_MS   500U

/** @brief 状态寄存器 BUSY 位 */
#define W25Q_SR_BUSY            0x01U

/* Private variables ---------------------------------------------------------*/

static uint8_t s_inited = 0U;

/* Private functions ---- 底层收发 ------------------------------------------- */

/** @brief 片选有效（低） */
static void w25q_select(void)
{
    HAL_GPIO_WritePin(BSP_W25Q64_CS_PORT, BSP_W25Q64_CS_PIN, GPIO_PIN_RESET);
}

/** @brief 片选释放（高）。每条指令结束必须拉高，芯片靠这个边沿执行 */
static void w25q_deselect(void)
{
    HAL_GPIO_WritePin(BSP_W25Q64_CS_PORT, BSP_W25Q64_CS_PIN, GPIO_PIN_SET);
}

/** @brief 发送一段数据（HAL 的 size 是 uint16，超过要分段） */
static BSP_Status_t w25q_send(const uint8_t *p, uint32_t len)
{
    while (len > 0U)
    {
        uint16_t chunk = (len > 0xFFFFUL) ? 0xFFFFU : (uint16_t)len;

        if (HAL_SPI_Transmit(&BSP_W25Q64_SPI_HANDLE, (uint8_t *)p, chunk,
                             W25Q_SPI_TIMEOUT_MS) != HAL_OK)
        {
            return BSP_ERR_HAL;
        }

        p   += chunk;
        len -= chunk;
    }
    return BSP_OK;
}

/** @brief 接收一段数据 */
static BSP_Status_t w25q_recv(uint8_t *p, uint32_t len)
{
    while (len > 0U)
    {
        uint16_t chunk = (len > 0xFFFFUL) ? 0xFFFFU : (uint16_t)len;

        if (HAL_SPI_Receive(&BSP_W25Q64_SPI_HANDLE, p, chunk,
                            W25Q_SPI_TIMEOUT_MS) != HAL_OK)
        {
            return BSP_ERR_HAL;
        }

        p   += chunk;
        len -= chunk;
    }
    return BSP_OK;
}

/** @brief 发一条"命令 + 24 位地址"（CS 保持低，调用方接着收发数据） */
static BSP_Status_t w25q_cmd_addr(uint8_t cmd, uint32_t addr)
{
    uint8_t hdr[4];

    hdr[0] = cmd;
    hdr[1] = (uint8_t)((addr >> 16) & 0xFFU);   /* 24 位地址，高字节先 */
    hdr[2] = (uint8_t)((addr >> 8)  & 0xFFU);
    hdr[3] = (uint8_t)( addr        & 0xFFU);

    return w25q_send(hdr, sizeof(hdr));
}

/** @brief 发写使能。必须单独一次 CS 拉低-拉高，芯片才会认 */
static BSP_Status_t w25q_write_enable(void)
{
    uint8_t cmd = W25Q_CMD_WRITE_ENABLE;
    BSP_Status_t ret;

    w25q_select();
    ret = w25q_send(&cmd, 1U);
    w25q_deselect();

    return ret;
}

/** @brief 读状态寄存器 1 */
static BSP_Status_t w25q_read_status(uint8_t *sr)
{
    uint8_t cmd = W25Q_CMD_READ_STATUS1;
    BSP_Status_t ret;

    w25q_select();
    ret = w25q_send(&cmd, 1U);
    if (ret == BSP_OK)
    {
        ret = w25q_recv(sr, 1U);
    }
    w25q_deselect();

    return ret;
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_W25Q64_Init(void)
{
    uint8_t id[3] = {0U, 0U, 0U};
    BSP_Status_t ret;

    s_inited = 0U;

    /* ---- ① 让片选处于空闲态 ----
     * 引脚本身已由 CubeMX 配好（PE3 = SPI_CS，上电即高），这里只是再确保一次，
     * 万一调用顺序变了也不会让芯片停在"被选中"状态上。 */
    w25q_deselect();

    /* ---- ② 验 ID ---- */
    ret = BSP_W25Q64_ReadJedecId(id);
    if (ret != BSP_OK)
    {
        return ret;
    }

    if ((id[0] != BSP_W25Q64_JEDEC_MFR) || (id[2] != BSP_W25Q64_JEDEC_CAPACITY))
    {
        BSP_LOG("W25Q64: JEDEC = %02X %02X %02X (expect EF 40 17)",
                (unsigned)id[0], (unsigned)id[1], (unsigned)id[2]);

        if ((id[0] == 0xFFU) && (id[1] == 0xFFU) && (id[2] == 0xFFU))
        {
            BSP_LOG("  MISO all HIGH -> no power, no CS, or chip absent");
        }
        else if (id[0] == 0xEFU)
        {
            BSP_LOG("  Winbond but other capacity -> not W25Q64");
        }
        return BSP_ERR_ID;
    }

    /* ---- ③ 等上电稳定 ---- */
    if (BSP_W25Q64_WaitReady(W25Q_PAGE_TIMEOUT_MS) != BSP_OK)
    {
        BSP_LOG("W25Q64: still busy after power-up");
        return BSP_ERR_TIMEOUT;
    }

    s_inited = 1U;
    BSP_LOG("W25Q64: ok, %lu MB at PE3", (unsigned long)(BSP_W25Q64_SIZE / 1024UL / 1024UL));
    return BSP_OK;
}

BSP_Status_t BSP_W25Q64_ReadJedecId(uint8_t id[3])
{
    uint8_t cmd = W25Q_CMD_JEDEC_ID;
    BSP_Status_t ret;

    if (id == NULL)
    {
        return BSP_ERR_PARAM;
    }

    w25q_select();
    ret = w25q_send(&cmd, 1U);
    if (ret == BSP_OK)
    {
        ret = w25q_recv(id, 3U);
    }
    w25q_deselect();

    return ret;
}

BSP_Status_t BSP_W25Q64_WaitReady(uint32_t timeout_ms)
{
    uint32_t t0 = HAL_GetTick();
    uint8_t  sr = 0U;

    for (;;)
    {
        if (w25q_read_status(&sr) != BSP_OK)
        {
            return BSP_ERR_HAL;
        }

        if ((sr & W25Q_SR_BUSY) == 0U)
        {
            return BSP_OK;
        }

        if ((HAL_GetTick() - t0) >= timeout_ms)
        {
            return BSP_ERR_TIMEOUT;
        }
    }
}

BSP_Status_t BSP_W25Q64_Read(uint32_t addr, void *buf, uint32_t len)
{
    BSP_Status_t ret;

    if ((buf == NULL) || (len == 0U) || (addr >= BSP_W25Q64_SIZE) ||
        ((addr + len) > BSP_W25Q64_SIZE))
    {
        return BSP_ERR_PARAM;
    }

    if (s_inited == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    w25q_select();
    ret = w25q_cmd_addr(W25Q_CMD_READ_DATA, addr);
    if (ret == BSP_OK)
    {
        ret = w25q_recv((uint8_t *)buf, len);
    }
    w25q_deselect();

    return ret;
}

BSP_Status_t BSP_W25Q64_Write(uint32_t addr, const void *buf, uint32_t len)
{
    const uint8_t *src = (const uint8_t *)buf;
    uint32_t cur  = addr;
    uint32_t left = len;
    BSP_Status_t ret;

    if ((buf == NULL) || (len == 0U) || (addr >= BSP_W25Q64_SIZE) ||
        ((addr + len) > BSP_W25Q64_SIZE))
    {
        return BSP_ERR_PARAM;
    }

    if (s_inited == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    while (left > 0U)
    {
        /* 页内剩余空间。跨页会回卷到页首覆盖，必须在这里切开 */
        uint32_t room  = BSP_W25Q64_PAGE_SIZE - (cur % BSP_W25Q64_PAGE_SIZE);
        uint16_t chunk = (left < room) ? (uint16_t)left : (uint16_t)room;

        /* 🔴 每次页编程前都要单独发 WREN。漏了这一步，芯片收到指令但不动，
         *    而且不会返回任何错误 —— 现象是"写完之后读回来还是旧值"。 */
        ret = w25q_write_enable();
        if (ret != BSP_OK)
        {
            return ret;
        }

        w25q_select();
        ret = w25q_cmd_addr(W25Q_CMD_PAGE_PROGRAM, cur);
        if (ret == BSP_OK)
        {
            ret = w25q_send(src, chunk);
        }
        w25q_deselect();

        if (ret != BSP_OK)
        {
            return ret;
        }

        ret = BSP_W25Q64_WaitReady(W25Q_PAGE_TIMEOUT_MS);
        if (ret != BSP_OK)
        {
            BSP_LOG("W25Q64: page program timeout at 0x%06lX", (unsigned long)cur);
            return ret;
        }

        cur  += chunk;
        src  += chunk;
        left -= chunk;
    }

    return BSP_OK;
}

BSP_Status_t BSP_W25Q64_EraseSector(uint32_t addr)
{
    BSP_Status_t ret;

    if (addr >= BSP_W25Q64_SIZE)
    {
        return BSP_ERR_PARAM;
    }

    if (s_inited == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    /* 擦除指令只认扇区边界，传进来的地址先向下对齐 */
    addr &= ~(uint32_t)(BSP_W25Q64_SECTOR_SIZE - 1U);

    ret = w25q_write_enable();
    if (ret != BSP_OK)
    {
        return ret;
    }

    w25q_select();
    ret = w25q_cmd_addr(W25Q_CMD_SECTOR_ERASE, addr);
    w25q_deselect();

    if (ret != BSP_OK)
    {
        return ret;
    }

    ret = BSP_W25Q64_WaitReady(W25Q_ERASE_TIMEOUT_MS);
    if (ret != BSP_OK)
    {
        BSP_LOG("W25Q64: sector erase timeout at 0x%06lX", (unsigned long)addr);
    }

    return ret;
}

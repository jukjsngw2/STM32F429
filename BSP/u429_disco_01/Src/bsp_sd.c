/**
  ******************************************************************************
  * @file    bsp_sd.c
  * @brief   TF 卡（SPI4 + PE4）的板级适配：实现 sd_spi 协议驱动要求的 4 个 IO 回调
  ******************************************************************************
  *
  * 【本文件的职责只有一件事】
  *   Components/sd_spi 的协议驱动不认识 HAL，它要 4 个函数：
  *     SD_IO_Init / SD_IO_CSState / SD_IO_WriteReadData / SD_IO_WriteByte
  *   本文件把它们实现出来，绑到 SPI4 和 PE4。协议那 1000 行一个字不用动。
  *
  * 【🔴 三个必须做对的地方，任何一个错了都表现为"初始化超时"】
  *
  *   ① 上电时钟：CS 保持高电平的情况下先发 80 个时钟（10 个 0xFF）。
  *      SD 卡上电后需要这段时间完成内部复位并识别 SPI 模式。漏了这一步，
  *      CMD0 永远等不到应答 —— 而现象和"没插卡"完全一样，很难区分。
  *
  *   ② 初始化速率：100~400 kHz。本板 SPI4 在 APB2 = 84MHz，CubeMX 默认配的
  *      2 分频是 42MHz，直接拿来跑 CMD0 卡根本不认。所以 SD_IO_Init() 第一件事
  *      就是降到 256 分频（328kHz）。
  *
  *   ③ 初始化完成后才提速：本板用 4 分频（21MHz）。不提速也能用，但 512B 块
  *      传输会慢十倍，挂 FatFs 之后读写文件会明显卡顿。
  *
  * 【为什么不用 SPI 的硬件 NSS】
  *   CubeMX 里配的是 `SPI_NSS_SOFT`。SD 卡要求片选在命令之间保持时序可控
  *   （有些命令之间必须把 CS 拉高再拉低），硬件 NSS 在字节边界自动翻转，
  *   反而不好用。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_sd.h"
#include "spi.h"            /* hspi4（CubeMX 生成） */

/* Private define ------------------------------------------------------------*/

/**
  * @brief 上电时钟数：10 个字节 = 80 个时钟
  * @note  规范要求至少 74 个。发整字节最省事，多几个无妨。
  */
#define SD_POWER_ON_CLOCKS      10U

/**
  * @brief 强制复位序列：CS 拉低发 8 字节、拉高再发 8 字节，重复 2 轮
  * @note  针对"按复位键后卡不应答"。详见 SD_IO_Init() 里的说明。
  */
#define SD_RESET_CYCLES         2U
#define SD_RESET_CLOCKS         8U

/** @brief 初始化最多试几次。热复位时第一次握手常失败，重试比直接判死划算 */
#define SD_INIT_TRIES           3U

/** @brief 两次尝试之间的间隔（ms），给卡一点时间退出上次事务 */
#define SD_RETRY_GAP_MS         10U

/** @brief 单字节/单次 SPI 传输的 HAL 超时（ms）。1 字节而已，给足 100ms 很宽裕 */
#define SD_SPI_TIMEOUT_MS       100U

/** @brief 哑元字节。SPI 全双工，要读一个字节必须先发一个字节 */
#define SD_DUMMY_BYTE           0xFFU

/* Private variables ---------------------------------------------------------*/

/** @brief 初始化成功后置 1，防止未初始化就调读写 */
static uint8_t s_sd_inited = 0U;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  切换 SPI4 的波特率预分频
  * @param  prescaler  SPI_BAUDRATEPRESCALER_x
  * @note   走 HAL_SPI_Init() 而不是直接改 CR1 的 BR 位：HAL 会先关 SPE 再配置
  *         再开，避免运行中改分频产生的半个时钟。代价是多几微秒，无所谓。
  *         ⚠️ hspi4 的其余字段（Mode/DataSize/CPOL/CPHA）保持 CubeMX 的值不动。
  */
static void sd_set_prescaler(uint32_t prescaler)
{
    BSP_SD_SPI_HANDLE.Init.BaudRatePrescaler = prescaler;
    (void)HAL_SPI_Init(&BSP_SD_SPI_HANDLE);
}

/**
  * @brief  把 HAL 的分频宏翻成"分频倍数"
  * @param  prescaler  SPI_BAUDRATEPRESCALER_x
  * @retval 倍数（2/4/8/.../256），未知返回 0
  * @note   为什么要这一步：HAL 的宏值是**寄存器位值**，不是倍数。
  *         `SPI_BAUDRATEPRESCALER_8` 的宏值是 0x10 = **16**，
  *         直接打印出来会让人以为用了 16 分频 —— 实测日志里就出现过
  *         "prescaler fast=16" 而实际是 8 分频，白费了一次排查。
  */
static uint32_t sd_prescaler_to_div(uint32_t prescaler)
{
    switch (prescaler)
    {
    case SPI_BAUDRATEPRESCALER_2:   return 2U;
    case SPI_BAUDRATEPRESCALER_4:   return 4U;
    case SPI_BAUDRATEPRESCALER_8:   return 8U;
    case SPI_BAUDRATEPRESCALER_16:  return 16U;
    case SPI_BAUDRATEPRESCALER_32:  return 32U;
    case SPI_BAUDRATEPRESCALER_64:  return 64U;
    case SPI_BAUDRATEPRESCALER_128: return 128U;
    case SPI_BAUDRATEPRESCALER_256: return 256U;
    default:                        return 0U;
    }
}

/* Exported functions ---- 协议驱动要求的 4 个 IO 回调 -----------------------*/

/**
  * @brief  板级 IO 初始化：降速 + MISO 上拉 + CS 翻转复位 + 上电时钟
  * @note   由 SD_Proto_Init() 在开头调用，不要手动调。
  */
void SD_IO_Init(void)
{
    uint32_t i;
    uint32_t j;

    /* ① 先降速。此时 SPI 可能还停在 CubeMX 配的 42MHz 上，
     *    不先降下来的话，下面发的哑元字节就可能被卡当成非法时序。 */
    sd_set_prescaler(BSP_SD_PRESCALER_SLOW);

    /* ② 🔴 MISO 补上拉。
     *    CubeMX 把 PE5 配成了 GPIO_NOPULL，理由是"复用推挽不需要上下拉"。
     *    但 SD 卡在两次传输之间会把 MISO 释放成高阻态，此时引脚电平
     *    完全由外部决定：没上拉就是浮空，读到的第一位可能是 0 也可能是 1。
     *
     *    症状：初始化（低速）能过，但切高速后读数据错位 —— 因为高速下
     *    浮空时间被压缩得更短，边沿更容易采错。
     *    这也是为什么首版 21MHz 读 MBR 会返回 FR_DISK_ERR。
     *
     *    C64 这类模块通常板载 10k 上拉，但如果线长或者模块省略了，
     *    片内这种弱上拉（约 40k）也聊胜于无。
     *
     *    ⚠️ 这段必须在 sd_set_prescaler 之后 —— HAL_SPI_Init 在
     *       State==RESET 时会调 MspInit 覆盖 GPIO 配置。 */
    {
        GPIO_InitTypeDef g = {0};

        g.Pin       = BSP_SD_MISO_PIN;
        g.Mode      = GPIO_MODE_AF_PP;
        g.Pull      = GPIO_PULLUP;
        g.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
        g.Alternate = GPIO_AF5_SPI4;
        HAL_GPIO_Init(BSP_SD_MISO_PORT, &g);
    }

    /* ③ 片选释放（高）。上电时钟必须在"未选中"状态下发，否则会被
     *    卡当成命令的第一个字节。 */
    HAL_GPIO_WritePin(BSP_SD_CS_PORT, BSP_SD_CS_PIN, GPIO_PIN_SET);

    /* ④ 🔴 强制复位序列：CS 拉低/拉高各发 8 字节，重复 2 轮。
     *
     *   只发 80 个时钟只够应付"刚上电"。按复位键时 SD 卡 VDD 一直没断，
     *   卡可能停在上一次被中断的事务里，把后续字节当数据继续吃下去，
     *   光靠 80 个时钟拉不回来 —— 现象是 CMD0 重试 100 次全失败（约 233ms），
     *   必须整机断电才能恢复。CS 翻转能让卡结束当前事务。 */
    for (i = 0U; i < SD_RESET_CYCLES; i++)
    {
        HAL_GPIO_WritePin(BSP_SD_CS_PORT, BSP_SD_CS_PIN, GPIO_PIN_RESET);
        for (j = 0U; j < SD_RESET_CLOCKS; j++)
        {
            (void)SD_IO_WriteByte(SD_DUMMY_BYTE);
        }

        HAL_GPIO_WritePin(BSP_SD_CS_PORT, BSP_SD_CS_PIN, GPIO_PIN_SET);
        for (j = 0U; j < SD_RESET_CLOCKS; j++)
        {
            (void)SD_IO_WriteByte(SD_DUMMY_BYTE);
        }
    }

    /* ⑤ 再补 80 个时钟（CS 高），满足规范的上电时钟要求 */
    for (i = 0U; i < SD_POWER_ON_CLOCKS; i++)
    {
        (void)SD_IO_WriteByte(SD_DUMMY_BYTE);
    }
}

/**
  * @brief  片选控制
  * @param  state  0 = 选中（拉低），非 0 = 释放（拉高）
  * @note   注意方向是反的：参数是"状态 0/1"，不是"电平高/低"。
  *         协议驱动里 `SD_IO_CSState(0)` 表示开始一条命令，
  *         `SD_IO_CSState(1)` 表示结束。
  */
void SD_IO_CSState(uint8_t state)
{
    HAL_GPIO_WritePin(BSP_SD_CS_PORT, BSP_SD_CS_PIN,
                      (state == 0U) ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

/**
  * @brief  全双工批量收发
  * @param  DataIn     发送缓冲，长度 DataLength
  * @param  DataOut    接收缓冲，长度 DataLength
  * @param  DataLength 字节数
  * @note   两个缓冲都不会是 NULL（协议驱动里始终成对传入），所以不做判空。
  *         语义是"边发边收"：发出去的是时钟+数据，收进来的是卡在同一位
  *         移出的数据。读卡时 DataIn 通常是 0xFF 哑元。
  */
void SD_IO_WriteReadData(const uint8_t *DataIn, uint8_t *DataOut, uint16_t DataLength)
{
    if ((DataIn == 0) || (DataOut == 0) || (DataLength == 0U))
    {
        return;
    }

    (void)HAL_SPI_TransmitReceive(&BSP_SD_SPI_HANDLE,
                                  (uint8_t *)DataIn,     /* HAL 签名非 const，实际不写 */
                                  DataOut,
                                  DataLength,
                                  SD_SPI_TIMEOUT_MS);
}

/**
  * @brief  收发单个字节，返回同时收到的字节
  * @param  Data 要发送的字节
  * @retval 同一时刻从 MISO 收到的字节
  * @note   失败时返回 0xFF 而不是 0x00 —— 0xFF 在 SD 协议里表示"总线空闲"，
  *         与"读失败"在大多数判据下同义，比返回 0 更不容易被误判成有效数据。
  */
uint8_t SD_IO_WriteByte(uint8_t Data)
{
    uint8_t rx = SD_DUMMY_BYTE;

    if (HAL_SPI_TransmitReceive(&BSP_SD_SPI_HANDLE, &Data, &rx, 1U,
                                SD_SPI_TIMEOUT_MS) != HAL_OK)
    {
        return SD_DUMMY_BYTE;
    }

    return rx;
}

/* Exported functions ---- 板级封装 ------------------------------------------*/

BSP_Status_t BSP_SD_Init(void)
{
    uint32_t      t0;
    uint32_t      tries;
    uint8_t       proto_ret;

    s_sd_inited = 0U;

    t0 = HAL_GetTick();

    /* 🔴 最多试 3 次。每次都会重走 SD_IO_Init（降速 + CS 翻转复位 + 上电时钟），
     *    再走完整的 CMD0/CMD8/ACMD41。热复位时第一次握手失败很常见，
     *    而失败一次要 233ms、成功只要几 ms，重试比直接判死划算。 */
    proto_ret = BSP_SD_ERROR;

    for (tries = 1U; tries <= SD_INIT_TRIES; tries++)
    {
        proto_ret = SD_Proto_Init();

        if (proto_ret == MSD_OK)
        {
            break;
        }

        BSP_LOG("SD: proto init try %lu/%lu failed (ret=%u)",
                (unsigned long)tries, (unsigned long)SD_INIT_TRIES,
                (unsigned)proto_ret);

        if (tries < SD_INIT_TRIES)
        {
            BSP_DelayMs(SD_RETRY_GAP_MS);
        }
    }

    if (proto_ret != MSD_OK)
    {
        /* 打耗时很重要：卡没插时几次就返回（<50ms），
         * 卡应答但握手失败会拖到几百 ms，SPI 完全不通则每次 HAL 超时
         * 100ms 累加。三种情况的耗时区间不重叠，一眼能分清。 */
        BSP_LOG("SD: proto init FAILED (ret=%u) after %lu tries, %lu ms",
                (unsigned)proto_ret,
                (unsigned long)SD_INIT_TRIES,
                (unsigned long)(HAL_GetTick() - t0));
        return BSP_ERR_HAL;
    }

    /* 初始化成功，切到工作速率。失败也无所谓 —— 低速照样能读写，
     * 只是慢，不应该因此判定卡不可用。 */
    sd_set_prescaler(BSP_SD_PRESCALER_FAST);

    s_sd_inited = 1U;

    {
        /* 打印实际频率而不是寄存器位值，见 sd_prescaler_to_div 的注释 */
        uint32_t div  = sd_prescaler_to_div(BSP_SD_PRESCALER_FAST);
        uint32_t pclk = HAL_RCC_GetPCLK2Freq();

        BSP_LOG("SD: init OK in %lu ms, SPI %lu kHz (PCLK2 %lu MHz / %lu)",
                (unsigned long)(HAL_GetTick() - t0),
                (unsigned long)((div != 0U) ? (pclk / div / 1000U) : 0U),
                (unsigned long)(pclk / 1000000U),
                (unsigned long)div);
    }

    return BSP_OK;
}

BSP_Status_t BSP_SD_ReadBlocks(uint8_t *buf, uint32_t sector, uint32_t count)
{
    if ((buf == 0) || (count == 0U))
    {
        return BSP_ERR_PARAM;
    }

    if (s_sd_inited == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    /* 协议驱动的签名用 uint32_t*，这里强转。块内按字节偏移由它自己处理，
     * 与 4 字节对齐无关，所以 uint8_t* 传进去是安全的。 */
    if (SD_Proto_ReadBlocks((uint32_t *)buf, sector, count, BSP_SD_TIMEOUT_MS) != MSD_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

BSP_Status_t BSP_SD_WriteBlocks(const uint8_t *buf, uint32_t sector, uint32_t count)
{
    if ((buf == 0) || (count == 0U))
    {
        return BSP_ERR_PARAM;
    }

    if (s_sd_inited == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    if (SD_Proto_WriteBlocks((uint32_t *)buf, sector, count, BSP_SD_TIMEOUT_MS) != MSD_OK)
    {
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

BSP_Status_t BSP_SD_GetCapacity(uint32_t *block_count, uint16_t *block_size)
{
    SD_CardInfo info;

    if (block_count == 0)
    {
        return BSP_ERR_PARAM;
    }

    if (s_sd_inited == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    if (SD_Proto_GetCardInfo(&info) != MSD_OK)
    {
        return BSP_ERR_HAL;
    }

    *block_count = (uint32_t)info.LogBlockNbr;

    if (block_size != 0)
    {
        *block_size = (uint16_t)info.LogBlockSize;
    }

    return BSP_OK;
}

uint8_t BSP_SD_IsReady(void)
{
    if (s_sd_inited == 0U)
    {
        return 0U;
    }

    return (SD_Proto_GetCardState() == MSD_OK) ? 1U : 0U;
}

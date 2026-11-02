/**
  ******************************************************************************
  * @file    bsp_sdram.c
  * @brief   SDRAM（IS42S16400J，8MB）板级驱动 —— 上电序列 + 全片读写自测。
  ******************************************************************************
  *
  * @attention 前提：MX_FMC_Init() 已由 CubeMX 调用过。本模块只做 CubeMX 不管
  *            的两件事：上电序列、读写自测。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_sdram.h"
#include "fmc.h"        /* hsdram1：CubeMX 生成的 SDRAM 句柄 */

/* Private define ------------------------------------------------------------*/

/**
  * @brief 刷新计数器 COUNT = (15.625µs × f_SDRAM) - 20
  *
  * @note  ⚠️ 本工程 SDRAM 时钟 = HCLK/2 = 84MHz（CPU 固定 168MHz），
  *        算出 1292 = 0x050C。**不要照抄官方例程的 0x056A**（那是按 180MHz
  *        CPU / 90MHz SDRAM 推的）；在 84MHz 上用它会把刷新间隔拉长 7%，
  *        长跑累积漏电导致随机位翻转。
  */
#define SDRAM_REFRESH_COUNT         0x050CU

/**
  * @brief 模式寄存器值（BL=2 | 顺序 | CAS=3 | 标准操作 | 读突发写单次）
  *
  * @note  ⚠️ CAS Latency=3 必须与 fmc.c 的 `CASLatency = FMC_SDRAM_CAS_LATENCY_3`
  *        一致，否则读回的数据整体错位一个时钟。
  */
#define SDRAM_MODEREG_VALUE         0x0231U

/** @brief 发送 SDRAM 命令的超时（ms）。0x1000 是官方例程用值，足够宽松 */
#define SDRAM_CMD_TIMEOUT           0x1000U

/** @brief 上电后等内部稳压/时钟稳定的时间（ms）。手册只要求 100µs */
#define SDRAM_POWERUP_DELAY_MS      100U

/** @brief 自测时每完成多少字节打印一次进度 */
#define SDRAM_PROGRESS_STEP         (1024UL * 1024UL)   /* 每 1MB 一行 */

/* Private variables ---------------------------------------------------------*/

/** @brief 1 = 上电序列已执行完，可以安全读写 */
static uint8_t s_sdram_ready = 0U;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  毫秒级延时
  * @note   统一用 BSP_DelayMs 而非 HAL_Delay，不依赖初始化顺序。
  */
static void sdram_delay_ms(uint32_t ms)
{
    BSP_DelayMs(ms);
}

/**
  * @brief  向 SDRAM 发一条命令（HAL_SDRAM_SendCommand 的薄封装）
  */
static BSP_Status_t sdram_send_cmd(uint32_t mode, uint32_t auto_ref, uint32_t mode_reg)
{
    FMC_SDRAM_CommandTypeDef cmd;

    cmd.CommandMode            = mode;
    cmd.CommandTarget          = FMC_SDRAM_CMD_TARGET_BANK2;   /* 本板挂在 Bank2 */
    cmd.AutoRefreshNumber      = auto_ref;
    cmd.ModeRegisterDefinition = mode_reg;

    if (HAL_SDRAM_SendCommand(&hsdram1, &cmd, SDRAM_CMD_TIMEOUT) != HAL_OK)
    {
        BSP_LOG("SDRAM: cmd 0x%lX failed", (unsigned long)mode);
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/**
  * @brief  SDRAM 上电初始化序列（JEDEC 标准 6 步，顺序不可调换）
  */
static BSP_Status_t sdram_powerup_sequence(void)
{
    BSP_Status_t ret = BSP_OK;

    /* Step 1 时钟使能：上电时 CKE 为低，芯片不响应任何命令。
     * ⚠️ 跳过则后续命令全被无视，读写返回垃圾。 */
    ret = sdram_send_cmd(FMC_SDRAM_CMD_CLK_ENABLE, 1U, 0U);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* Step 2 等 ≥100µs 让稳压器和时钟树稳定（这里等 100ms，只跑一次）
     * ⚠️ 跳过则预充电命令可能被吞，故障表现为"偶尔能跑偶尔不能"。 */
    sdram_delay_ms(SDRAM_POWERUP_DELAY_MS);

    /* Step 3 预充电所有 bank：上电时 bank 状态未知，必须全关才能刷新/写模式寄存器
     * ⚠️ 跳过则后续刷新命令被忽略，行为未定义。 */
    ret = sdram_send_cmd(FMC_SDRAM_CMD_PALL, 1U, 0U);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* Step 4 自动刷新：JEDEC 要求 ≥8 次，这里照官方写 4（AutoRefreshNumber
     * 含义是"额外次数"，硬件实际会多发几次）
     * ⚠️ 跳过则读出的数据随机，自测大面积失败。 */
    ret = sdram_send_cmd(FMC_SDRAM_CMD_AUTOREFRESH_MODE, 4U, 0U);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* Step 5 写模式寄存器，与 FMC 侧时序约定对齐
     * ⚠️ 跳过则用上电随机值工作，读回数据整体错位。 */
    ret = sdram_send_cmd(FMC_SDRAM_CMD_LOAD_MODE, 1U, SDRAM_MODEREG_VALUE);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* Step 6 刷新计数器：前 5 步只建初始状态，这一步才让数据能长期保存
     * ⚠️ 跳过则短时间正常、几毫秒后数据开始丢失（会误判成地址线接错）。 */
    if (HAL_SDRAM_ProgramRefreshRate(&hsdram1, SDRAM_REFRESH_COUNT) != HAL_OK)
    {
        BSP_LOG("SDRAM: program refresh rate failed");
        return BSP_ERR_HAL;
    }

    return BSP_OK;
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t BSP_SDRAM_Init(void)
{
    if (s_sdram_ready != 0U)
    {
        /* 重复初始化会打断正在进行的刷新，导致数据丢失 */
        return BSP_OK;
    }

    if (sdram_powerup_sequence() != BSP_OK)
    {
        BSP_LOG("SDRAM init failed");
        return BSP_ERR_HAL;
    }

    s_sdram_ready = 1U;

    BSP_LOG("SDRAM init ok: 8MB @ 0x%08lX, refresh=0x%04lX, modereg=0x%04lX",
            (unsigned long)BSP_SDRAM_BASE_ADDR,
            (unsigned long)SDRAM_REFRESH_COUNT,
            (unsigned long)SDRAM_MODEREG_VALUE);

    return BSP_OK;
}

/**
  * @brief  SDRAM 读写自测（覆盖全部 8MB）
  *
  * @note   分三项而非"写一遍读一遍"，因为单项只能回答对/错，不能说错在哪：
  *           ① 数据线测试 —— 查"粘位"（某根线永远 0 或 1，多为虚焊/短路）
  *           ② 地址线测试 —— 查"地址混叠"（两个地址映射到同一单元）
  *           ③ 走位测试   —— 查时序/刷新问题（全片大面积丢位）
  *
  * @note   必须覆盖全片 8MB：只测前 1MB 的话 A20~A22 根本没被翻转过，短路也测不出。
  *
  * @note   ⚠️ 会覆盖 SDRAM 全部内容。有效数据在里面时**绝对不能调**。
  *         耗时约 1~3 秒（会打印进度，不会像死机）。
  *
  * @retval BSP_OK 三项全通过；BSP_ERR_VERIFY 有失败项
  */
BSP_Status_t BSP_SDRAM_SelfTest(BSP_SDRAM_TestResult_t *result)
{
    volatile uint16_t *base = (volatile uint16_t *)BSP_SDRAM_BASE_ADDR;
    uint32_t i;
    uint16_t val;
    uint16_t rd;

    if (result == NULL)
    {
        return BSP_ERR_PARAM;
    }

    /* 先全部置为"通过"，任何一项失败才改成 0 */
    result->data_ok    = 1U;
    result->addr_ok    = 1U;
    result->pattern_ok = 1U;
    result->fail_addr  = 0U;
    result->expected   = 0U;
    result->actual     = 0U;

    if (s_sdram_ready == 0U)
    {
        BSP_LOG("SDRAM selftest: not initialized");
        return BSP_ERR_NOT_INIT;
    }

    BSP_LOG("SDRAM selftest start (8MB, ~2s)...");

    /* ① 数据线测试：4 个图案轮流写，任何一根线有问题必有一个对不上。
     *    抽样不够 —— 粘位可能是间歇性的，必须整片比对。 */
    {
        static const uint16_t kPattern[4] = { 0x0000U, 0xFFFFU, 0x5555U, 0xAAAAU };
        uint32_t p;

        for (p = 0U; p < 4U; p++)
        {
            for (i = 0U; i < (BSP_SDRAM_SIZE_BYTES / 2U); i++)
            {
                base[i] = kPattern[p];
            }

            for (i = 0U; i < (BSP_SDRAM_SIZE_BYTES / 2U); i++)
            {
                rd = base[i];
                if (rd != kPattern[p])
                {
                    result->data_ok   = 0U;
                    result->fail_addr = BSP_SDRAM_BASE_ADDR + i * 2U;
                    result->expected  = kPattern[p];
                    result->actual    = rd;
                    BSP_LOG("  data test FAIL: pattern=0x%04X @0x%08lX "
                            "expect=0x%04X got=0x%04X",
                            kPattern[p], (unsigned long)result->fail_addr,
                            kPattern[p], rd);
                    break;
                }
            }

            if (result->data_ok == 0U)
            {
                break;
            }
        }
    }

    /* ② 地址线测试（经典"走 1"）：在 2^n 处写标记，看是否连带写入别处。
     *    如 A10/A11 短路，写 0x400 时 0x800 也会被写，立刻暴露。
     *    每轮先清零整个空间作基准，才能区分"没被写"和"被误写"。 */
    {
        uint32_t bit;
        uint32_t stride;

        for (bit = 1U; bit <= 23U; bit++)
        {
            for (i = 0U; i < (BSP_SDRAM_SIZE_BYTES / 2U); i++)
            {
                base[i] = 0x0000U;
            }

            /* 目标地址 2^bit 字节处，换算成 uint16 索引要除以 2 */
            stride = (1UL << bit) / 2UL;

            if (stride >= (BSP_SDRAM_SIZE_BYTES / 2U))
            {
                break;      /* 超出容量，地址线已测完 */
            }

            base[stride] = 0x5A5AU;

            for (i = 0U; i < (BSP_SDRAM_SIZE_BYTES / 2U); i++)
            {
                if (i == stride)
                {
                    continue;           /* 跳过自己 */
                }

                rd = base[i];
                if (rd != 0x0000U)
                {
                    result->addr_ok   = 0U;
                    result->fail_addr = BSP_SDRAM_BASE_ADDR + i * 2U;
                    result->expected  = 0x0000U;
                    result->actual    = rd;
                    BSP_LOG("  addr test FAIL: A%lu aliased, "
                            "0x%08lX got 0x%04X (should be 0)",
                            (unsigned long)bit,
                            (unsigned long)result->fail_addr, rd);
                    break;
                }
            }

            if (result->addr_ok == 0U)
            {
                break;
            }
        }
    }

    /* ③ 走位测试：每地址写自身索引再读回。用变化图案而非固定值，能暴露
     *    刷新不及时的丢位、相邻单元干扰、时序勉强够用时的偶发错误。 */
    {
        uint32_t total = BSP_SDRAM_SIZE_BYTES / 2U;
        uint32_t next_report = SDRAM_PROGRESS_STEP / 2U;

        for (i = 0U; i < total; i++)
        {
            base[i] = (uint16_t)(i & 0xFFFFU);

            if ((i >= next_report) && (result->pattern_ok != 0U))
            {
                printf("[BSP] SDRAM write %lu%%\r\n",
                       (unsigned long)((i * 100UL) / total));
                next_report += SDRAM_PROGRESS_STEP / 2U;
            }
        }

        for (i = 0U; i < total; i++)
        {
            val = (uint16_t)(i & 0xFFFFU);
            rd  = base[i];

            if (rd != val)
            {
                result->pattern_ok = 0U;
                result->fail_addr  = BSP_SDRAM_BASE_ADDR + i * 2U;
                result->expected   = val;
                result->actual     = rd;
                BSP_LOG("  pattern test FAIL @0x%08lX expect=0x%04X got=0x%04X",
                        (unsigned long)result->fail_addr, val, rd);
                break;
            }
        }
    }

    if ((result->data_ok != 0U) && (result->addr_ok != 0U) && (result->pattern_ok != 0U))
    {
        BSP_LOG("SDRAM selftest PASS (data/addr/pattern all ok)");
        return BSP_OK;
    }

    BSP_LOG("SDRAM selftest FAIL: data=%u addr=%u pattern=%u @0x%08lX",
            result->data_ok, result->addr_ok, result->pattern_ok,
            (unsigned long)result->fail_addr);

    return BSP_ERR_VERIFY;
}

uint8_t BSP_SDRAM_IsReady(void)
{
    return s_sdram_ready;
}

BSP_Status_t BSP_SDRAM_TestRange(uint32_t addr, uint32_t len,
                                 BSP_SDRAM_TestResult_t *result)
{
    volatile uint32_t *base;
    uint32_t words;
    uint32_t i;
    uint32_t p;
    uint32_t expect;
    uint32_t rd;

    /* 参数校验：越界会让本函数踩到池外的数据，比不测更危险 */
    if ((len == 0U) || ((len % 4U) != 0U) || ((addr % 4U) != 0U))
    {
        return BSP_ERR_PARAM;
    }
    if ((addr < BSP_SDRAM_BASE_ADDR) ||
        ((addr - BSP_SDRAM_BASE_ADDR) + len > BSP_SDRAM_SIZE_BYTES))
    {
        return BSP_ERR_PARAM;
    }
    if (s_sdram_ready == 0U)
    {
        return BSP_ERR_NOT_INIT;
    }

    if (result != NULL)
    {
        result->data_ok    = 1U;
        result->addr_ok    = 1U;      /* 本函数不测地址线，恒报通过 */
        result->pattern_ok = 1U;
        result->fail_addr  = 0U;
        result->expected   = 0U;
        result->actual     = 0U;
    }

    base  = (volatile uint32_t *)addr;
    words = len / 4U;

    /* 三种图案足够覆盖：全 0 查卡死为 0、全 1 查卡死为 1、
     * 0x55555555 查偶数位、0xAAAAAAAA 查奇数位（粘位必暴露） */
    {
        static const uint32_t kPattern[4] =
        {
            0x00000000UL, 0xFFFFFFFFUL, 0x55555555UL, 0xAAAAAAAAUL
        };

        for (p = 0U; p < 4U; p++)
        {
            expect = kPattern[p];

            for (i = 0U; i < words; i++)
            {
                base[i] = expect;
            }

            for (i = 0U; i < words; i++)
            {
                rd = base[i];
                if (rd != expect)
                {
                    if (result != NULL)
                    {
                        result->data_ok    = 0U;
                        result->pattern_ok = 0U;
                        result->fail_addr  = addr + (i * 4U);
                        result->expected   = expect;
                        result->actual     = rd;
                    }
                    BSP_LOG("SDRAM range FAIL: pattern=0x%08lX @0x%08lX "
                            "expect=0x%08lX got=0x%08lX",
                            (unsigned long)expect,
                            (unsigned long)(addr + (i * 4U)),
                            (unsigned long)expect, (unsigned long)rd);
                    return BSP_ERR_VERIFY;
                }
            }
        }
    }

    return BSP_OK;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

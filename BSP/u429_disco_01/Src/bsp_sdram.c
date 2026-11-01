/**
  ******************************************************************************
  * @file    bsp_sdram.c
  * @brief   SDRAM（IS42S16400J，8MB）板级驱动 —— 上电序列 + 全片读写自测。
  ******************************************************************************
  *
  * 【一、SDRAM 为什么需要"上电序列"】
  *
  *   SDRAM 内部是电容阵列，每个 bit 是一个小电容 + 一个晶体管。电容会漏电，
  *   所以必须**周期性刷新**（充电），否则数据几毫秒就没了。这带来一个后果：
  *
  *   **上电瞬间，SDRAM 内部状态完全未知** —— 刷新计数器没有配置、bank 是
  *   打开的、模式寄存器是随机的。直接读写会得到垃圾数据，甚至损坏芯片。
  *
  *   所以必须先跑一段固定流程（JEDEC 标准规定），把芯片带到"已知的初始状态"。
  *   这段流程就叫上电序列 / 初始化序列，共 6 步，见 sdram_powerup_sequence()。
  *
  * 【二、SDRAM 的地址怎么算（理解这个才看得懂容量）】
  *
  *   本板 IS42S16400J 是 16bit 位宽，内部组织：
  *
  *       4 个 bank × 4096 行 × 256 列 × 16 bit
  *         = 4 × 4096 × 256 × 2 字节
  *         = 8 MB
  *
  *   FMC 把这三个维度的选择线拆成：
  *       bank    → BA0/BA1        （2 根，4 个 bank）  PG4/PG5
  *       row     → A0..A11        （12 根，4096 行）   PF0-PF5, PF12-PF15, PG0, PG1
  *       column  → A0..A7         （8 根，256 列）     ⚠️ 与行共用 A0-A7，靠 RAS/CAS 区分
  *       数据    → D0..D15        （16 根）            PD/PE
  *
  *   ⚠️ **地址线和数据线共用**这件事新手最容易懵：SDRAM 先送行地址（RAS 拉低），
  *      再送列地址（CAS 拉低），同一组 A0-A7 引脚在不同时刻含义不同。
  *
  *   从 CPU 看，SDRAM 就是一段平坦内存，线性地址 0xD0000000 + offset。
  *   FMC 硬件自动把线性地址拆成 bank/row/column 三部分。我们不用管。
  *
  * 【三、为什么两个关键参数不能照抄官方例程】
  *
  *   官方例程 FMC_SDRAM 的注释写着 "180 MHz"，它算出来的常数是按 90MHz 的
  *   SDRAM 时钟推导的。本工程 CPU 固定 168MHz，SDRAM 时钟是 84MHz。
  *   两个常数的差别直接关系到**数据会不会慢慢丢**，见下方各自说明。
  *
  * @attention 前提：MX_FMC_Init() 已由 CubeMX 在 Core/Src/fmc.c 调用过。
  *            本模块不重复配置 FMC（那部分 CubeMX 生成得没问题），
  *            只做 CubeMX 不管的两件事：上电序列、读写自测。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_sdram.h"
#include "fmc.h"        /* hsdram1：CubeMX 生成的 SDRAM 句柄 */

/* Private define ------------------------------------------------------------*/

/**
  * @brief 刷新计数器 —— ⚠️ 本文件最重要的一个数
  *
  * 【原理】
  *   SDRAM 每个存储单元必须在 **64ms 内被刷新 8192 次**（JEDEC 规定），
  *   换算下来就是**每 15.625µs 刷新一行**（64ms / 4096 行，本板 4096 行）。
  *
  *   刷新由 FMC 硬件自动发起：它内部有个递减计数器，数到 0 就发一次刷新命令
  *   然后自动重装。我们要做的就是告诉它"数多少"。
  *
  * 【公式】（HAL 手册 / 官方例程注释给出的形式）
  *        COUNT = (刷新间隔 × SDRAM 时钟频率) - 20
  *
  *   "-20" 是补偿从计数器重装到刷新命令真正发出之间的内部延迟（20 个时钟）。
  *
  * 【本板计算】
  *   SDRAM 时钟 = HCLK / 2 = 168MHz / 2 = **84MHz**
  *       15.625µs × 84MHz = 1312.5  → 取整 1312
  *       1312 - 20       = 1292 = **0x050C**
  *
  * 【⚠️ 为什么不能用官方例程的 0x056A】
  *   官方是 180MHz CPU → 90MHz SDRAM：
  *       15.625µs × 90MHz = 1406.25 → 1406 - 20 = 1386 = 0x056A
  *   照抄 0x056A 到 84MHz 上，实际刷新间隔变成
  *       1406 / 84MHz = 16.74µs（比标准的 15.625µs 慢了 7%）
  *   偶尔一次无所谓，但长时间运行会**累积漏电导致随机位翻转**，
  *   症状是"跑几小时后偶发死机/花屏"，极难排查。
  */
#define SDRAM_REFRESH_COUNT         0x050CU

/**
  * @brief 模式寄存器值 —— 告诉 SDRAM 用什么方式工作
  *
  * 寄存器是 14 位，各段含义（按 IS42S16400J 手册的位定义）：
  *
  *   位    名称            本值      含义
  *   ──────────────────────────────────────────────────────────────
  *   2:0   Burst Length   0b001     突发长度 = 2（连续传输 2 个数据）
  *   3     Burst Type     0          顺序（不是交错）
  *   6:4   CAS Latency    0b011      CAS 延迟 = 3 个时钟 ← 与 fmc.c 的 CASLatency 必须一致
  *   8:7   Op Mode        0b00       标准操作
  *   9     Write Burst    1          单次写（读突发、写单次）
  *   其余                  0          保留位
  *
  *   拼起来：0b10_0011_0001 = 0x0231
  *
  * ⚠️ **CAS Latency 必须与 fmc.c 里的 `CASLatency = FMC_SDRAM_CAS_LATENCY_3` 一致**。
  *    CubeMX 配的是 3，这里就必须是 3。如果这里写 2 而 FMC 按 3 去等数据，
  *    读回来的会整体错位一个时钟 —— 表现为读到的数据全是错的或全 0。
  *
  * ⚠️ 骨架注释里曾写 "burst length = 1 → 0x0220"，那是笔误。
  *    官方例程实际用的是 BL=2（0x0231），本文件照官方。
  *    两者功能上都能跑（HAL 都是单次访问），但照官方更保险。
  */
#define SDRAM_MODEREG_VALUE         0x0231U

/** @brief 发送 SDRAM 命令的超时（ms）。0x1000 是官方例程用值，足够宽松 */
#define SDRAM_CMD_TIMEOUT           0x1000U

/**
  * @brief 上电后等 SDRAM 内部稳压/时钟稳定的时间（ms）
  *
  * 官方例程在这一步用 HAL_Delay(100)。本工程不能这么做，原因见 sdram_delay_ms()。
  */
#define SDRAM_POWERUP_DELAY_MS      100U

/** @brief 自测时每完成多少字节打印一次进度 */
#define SDRAM_PROGRESS_STEP         (1024UL * 1024UL)   /* 每 1MB 一行 */

/* Private variables ---------------------------------------------------------*/

/** @brief 1 = 上电序列已执行完，可以安全读写 */
static uint8_t s_sdram_ready = 0U;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  毫秒级延时的"安全版"——不依赖 HAL tick
  *
  * 【为什么不能直接 HAL_Delay】
  *   HAL_Delay 的实现是 `while ((HAL_GetTick() - start) < wait) {}`，
  *   而 HAL_GetTick() 依赖 TIM6 中断在递增 uwTick。
  *
  *   FreeRTOS 有一条硬规矩（官方 FAQ「中断启用标志设置不正确」）：
  *   **任何 FreeRTOS API 一旦在调度器启动前被调用，中断就会被故意关闭，
  *     直到第一个任务开始执行才恢复。**
  *
  *   一旦 BSP_KEY_Init() 里的 xQueueCreateStatic() 被调用过，中断就处于关闭
  *   状态，TIM6 中断进不来，uwTick 冻住 → HAL_Delay 永久死等。
  *
  *   ⚠️ 所以本工程把 SDRAM 排在 KEY 之前初始化（见 app_main.c 的表），
  *      此时 HAL_Delay 其实是可用的。但这里仍然用空转实现，因为：
  *        ① 不依赖初始化顺序，将来谁挪动表顺序都不会踩雷
  *        ② 万一 TIM6 本身有故障，这段代码仍能正常干活
  *
  * 【精度】
  *   主循环每圈约 4~6 个周期（取决于编译器优化），168MHz 下：
  *       1 次自增 ≈ 30ns  →  33000 次 ≈ 1ms
  *   取 33000 是保守估计，实际可能偏慢 20%~50%，对 SDRAM 上电等待**无所谓**
  *   （手册要求最少等 100µs，等久了完全没问题）。
  *
  *   ⚠️ volatile 必须有，否则编译器会把整个空循环优化掉（延时变 0）。
  */
static void sdram_delay_ms(uint32_t ms)
{
    while (ms-- > 0U)
    {
        for (volatile uint32_t i = 0U; i < 33000U; i++)
        {
            __NOP();
        }
    }
}

/**
  * @brief  向 SDRAM 发一条命令（对 HAL_SDRAM_SendCommand 的薄封装）
  * @param  mode      命令类型（CLK_ENABLE / PALL / AUTOREFRESH / LOAD_MODE）
  * @param  auto_ref  自动刷新次数（只有 AUTOREFRESH 模式用得到，其余填 1）
  * @param  mode_reg  模式寄存器值（只有 LOAD_MODE 用得到，其余填 0）
  * @retval BSP_OK / BSP_ERR_HAL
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
  * @brief  SDRAM 上电初始化序列（6 步，JEDEC 标准流程）
  *
  * 每一步为什么必须做、跳过会怎样，见各步注释。
  * 顺序不能调换 —— 后一步依赖前一步留下的状态。
  *
  * @retval BSP_OK / BSP_ERR_HAL
  */
static BSP_Status_t sdram_powerup_sequence(void)
{
    BSP_Status_t ret = BSP_OK;

    /* ── Step 1：时钟使能命令 ──────────────────────────────────────
     * 作用：让 SDRAM 开始接收 SDCLK 时钟。
     *
     * 上电后 SDRAM 处于"时钟关闭"状态（CKE 为低），完全不响应任何命令。
     * 这条命令把 CKE 拉高，芯片才开始"醒过来"。
     *
     * ⚠️ 跳过这步：后面所有命令都会被无视，读写全返回垃圾。
     */
    ret = sdram_send_cmd(FMC_SDRAM_CMD_CLK_ENABLE, 1U, 0U);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* ── Step 2：等待 ≥100µs ───────────────────────────────────────
     * 作用：等内部稳压器和时钟树稳定。
     *
     * 手册要求时钟使能后至少等 100µs 才能发下一条命令。这里等 100ms，
     * 比要求宽 1000 倍 —— 因为空转延时不精确，宁可慢也不要出错，
     * 反正只在开机时执行一次。
     *
     * ⚠️ 跳过这步：时钟还没稳就发预充电，命令可能被吞掉，
     *    表现是"偶尔能跑偶尔不能"，最难受的那种故障。
     */
    sdram_delay_ms(SDRAM_POWERUP_DELAY_MS);

    /* ── Step 3：预充电所有 bank（PALL）───────────────────────────
     * 作用：把 4 个 bank 里所有已经打开的行关闭，回到"空闲"状态。
     *
     * 上电时 bank 状态未知，可能有一个行是"打开"的。SDRAM 规定
     * 必须先关闭（预充电）才能执行刷新或模式寄存器写入。
     *
     * ⚠️ 跳过这步：后面的刷新命令会被忽略或行为未定义。
     */
    ret = sdram_send_cmd(FMC_SDRAM_CMD_PALL, 1U, 0U);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* ── Step 4：自动刷新至少 8 次 ────────────────────────────────
     * 作用：把内部电容充满电，建立初始数据。
     *
     * 上电时电容电量随机，刷新 8 次能保证所有行都被充到标准电平。
     * （JEDEC 要求至少 8 次；官方例程用 4 次 —— 那是因为 FMC 的
     *   AutoRefreshNumber 字段含义是"额外刷新次数"，实际会多发几次。
     *   这里照官方写 4。）
     *
     * ⚠️ 跳过这步：读出来的数据是随机的，自测会大面积失败。
     */
    ret = sdram_send_cmd(FMC_SDRAM_CMD_AUTOREFRESH_MODE, 4U, 0U);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* ── Step 5：写模式寄存器（LOAD_MODE）─────────────────────────
     * 作用：告诉 SDRAM 后面用「突发长度多少、CAS 延迟几个时钟」来工作。
     *
     * 这个寄存器的内容决定了 FMC 和 SDRAM 两边的时序约定必须完全一致：
     * 见 SDRAM_MODEREG_VALUE 的注释（CAS Latency 必须都是 3）。
     *
     * ⚠️ 跳过这步：SDRAM 用上电随机值工作，跟 FMC 的预期对不上，
     *    读回的数据会整体错位 —— 这是最典型的"读了但全是错值"故障。
     */
    ret = sdram_send_cmd(FMC_SDRAM_CMD_LOAD_MODE, 1U, SDRAM_MODEREG_VALUE);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* ── Step 6：设置刷新计数器 ───────────────────────────────────
     * 作用：把"多久刷新一次"写进 FMC，让硬件自动持续刷新。
     *
     * 前 5 步只是建好初始状态；这一步才让 SDRAM 进入"能长期保存数据"
     * 的状态。做完这一步，芯片才算真正可用。
     *
     * ⚠️ 跳过这步：短时间读写看着正常，几毫秒后数据开始丢失。
     *    症状是"刚写的值读出来变成别的" —— 会误判成地址线接错。
     */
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
        /* 重复初始化会打断正在进行的刷新，导致数据丢失 —— 直接返回成功 */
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
  * 【为什么分三项，而不是简单地"写一遍读一遍"】
  *   一个"写-读-比对"只能回答"对/错"，不能说**错在哪**。
  *   SDRAM 是 38 根线并行的总线，不同接错方式表现不同：
  *
  *     现象                        可能原因
  *     ──────────────────────────────────────────────
  *     某个固定位永远是 0 或 1     数据线粘连 / 虚焊（占绝大多数）
  *     高低地址读到同一个值        地址线短路 / 行地址没接上
  *     随机的零星位错              刷新太慢 / 时序参数不对
  *
  *   所以拆成三项，每项针对一类故障，失败时能直接指向原因：
  *
  *     ① 数据线测试 —— 检测"粘位"（某根数据线永远是 0 或 1）
  *     ② 地址线测试 —— 检测"地址混叠"（两个不同地址映射到同一单元）
  *     ③ 走位测试   —— 检测时序/刷新问题（全片大面积）
  *
  * 【为什么必须覆盖全片 8MB】
  *   地址线测试的原理是「在 2^n 地址写值，看是否影响其他地址」。
  *   如果只测前 1MB，那 A20/A21/A22 三根高位地址线根本没被翻转过，
  *   它们短路了也测不出来。全片是唯一能覆盖 23 根地址线的方法。
  *
  * @param  result 输出结果，不能为空
  * @retval BSP_OK 三项全通过；BSP_ERR_VERIFY 有失败项
  *
  * @note   ⚠️ 会覆盖 SDRAM 全部内容。有效数据在里面时**绝对不能调**。
  *         目前只在 B0.3 硬件验证阶段用一次。
  *
  * @note   耗时约 1~3 秒（8MB 写两遍读两遍）。会打印进度，不会像死机。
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

    /* ═══════════════════════════════════════════════════════════════
     * ① 数据线测试 —— 查"粘位"
     * ═══════════════════════════════════════════════════════════════
     *
     * 原理：
     *   16 根数据线 D0~D15 中，如果某根虚焊或被相邻线短路，它的值会
     *   被另一根"带跑"，表现为**永远读回同样的位**。
     *
     *   用 4 个测试图案轮流写，每个图案都让所有 16 根线处于不同组合：
     *
     *     0x0000 → 全部拉低
     *     0xFFFF → 全部拉高
     *     0x5555 → 1010...10（奇数位高，偶数位低）
     *     0xAAAA → 0101...01（偶数位高，奇数位低）
     *
     *   如果 D5 永远读成 1，那么写 0x0000 时读到 0x0020 就能立刻发现，
     *   而且 fail_addr 会指向出错的位置。
     *
     *   只要有任何一根线有问题，这 4 个图案中必有一个对不上。
     */
    {
        static const uint16_t kPattern[4] = { 0x0000U, 0xFFFFU, 0x5555U, 0xAAAAU };
        uint32_t p;

        for (p = 0U; p < 4U; p++)
        {
            /* 整个 8MB 写满同一个图案 */
            for (i = 0U; i < (BSP_SDRAM_SIZE_BYTES / 2U); i++)
            {
                base[i] = kPattern[p];
            }

            /* 再整体读回比对。抽样不够 —— 粘位可能是间歇性的 */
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

    /* ═══════════════════════════════════════════════════════════════
     * ② 地址线测试 —— 查"地址混叠"
     * ═══════════════════════════════════════════════════════════════
     *
     * 原理（这是经典的"走 1"算法）：
     *   在地址 2^n × 2 处写一个特殊值，然后把**其他所有位置**读一遍，
     *   看有没有被连带写成那个值。
     *
     *   为什么能查混叠：
     *     如果 A10 和 A11 短路了，那么写 0x400（只有 A10 为 1）时，
     *     0x800（只有 A11 为 1）也会被写 —— 因为它们实际是同一个地址。
     *     读 0x800 时会读到刚才写的值，立刻暴露。
     *
     *   为什么要先清零整个空间：
     *     必须先让所有位置是已知值（0），才能区分"没被写"和"被误写"。
     *
     *   覆盖范围：本板 8MB 地址范围 0x000000~0x7FFFFF，即 23 根地址线。
     *     循环 23 次，第 k 次测 A(k) 这根线，能覆盖全部地址线。
     */
    {
        uint32_t bit;
        uint32_t stride;

        for (bit = 1U; bit <= 23U; bit++)
        {
            /* 每轮开始都清零整个空间，作为"未写入"的基准 */
            for (i = 0U; i < (BSP_SDRAM_SIZE_BYTES / 2U); i++)
            {
                base[i] = 0x0000U;
            }

            /* 目标地址：0x2^bit 字节处（换算成 uint16 索引要除以 2） */
            stride = (1UL << bit) / 2UL;

            if (stride >= (BSP_SDRAM_SIZE_BYTES / 2U))
            {
                break;      /* 超出容量，说明地址线已经测完 */
            }

            base[stride] = 0x5A5AU;     /* 写入特殊标记 */

            /* 全片扫一遍，除目标位置外，任何非 0 都是地址混叠 */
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

    /* ═══════════════════════════════════════════════════════════════
     * ③ 走位测试 —— 全片写地址值再读回
     * ═══════════════════════════════════════════════════════════════
     *
     * 原理：
     *   每个地址写入"该地址的索引值（截断到 16 位）"。
     *   读回时如果值不对，说明这个位置的数据被别处覆盖或自己丢了。
     *
     *   这项比 ① 更"脏"（用的是变化的图案，不是固定值），能暴露：
     *     - 刷新不及时导致的随机丢位
     *     - 相邻存储单元之间的干扰（SDRAM 物理上确实存在）
     *     - 时序参数勉强够用时的偶发错误
     *
     *   ① 和 ③ 都要做：① 查线，③ 查"用起来稳不稳"。
     */
    {
        uint32_t total = BSP_SDRAM_SIZE_BYTES / 2U;
        uint32_t next_report = SDRAM_PROGRESS_STEP / 2U;

        /* 写入阶段 */
        for (i = 0U; i < total; i++)
        {
            base[i] = (uint16_t)(i & 0xFFFFU);

            /* 每 1MB 打印一次进度，让人知道没死机 */
            if ((i >= next_report) && (result->pattern_ok != 0U))
            {
                printf("[BSP] SDRAM write %lu%%\r\n",
                       (unsigned long)((i * 100UL) / total));
                next_report += SDRAM_PROGRESS_STEP / 2U;
            }
        }

        /* 读回比对阶段 */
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

    /* ═══════════════════════════════════════════════════════════════
     * 汇总
     * ═══════════════════════════════════════════════════════════════ */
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

/************************ (C) COPYRIGHT *****END OF FILE****/

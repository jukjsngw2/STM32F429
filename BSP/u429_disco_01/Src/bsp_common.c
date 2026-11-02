/**
  ******************************************************************************
  * @file    bsp_common.c
  * @brief   BSP 层公共实现：错误码字符串化 + 空转延时。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  把 BSP_Status_t 转成可读字符串
  * @retval 静态字符串指针，永不返回 NULL
  */
const char *BSP_StatusToStr(BSP_Status_t status)
{
    switch (status)
    {
        case BSP_OK:            return "OK";
        case BSP_ERR_PARAM:     return "ERR_PARAM";
        case BSP_ERR_HAL:       return "ERR_HAL";
        case BSP_ERR_TIMEOUT:   return "ERR_TIMEOUT";
        case BSP_ERR_ID:        return "ERR_ID";
        case BSP_ERR_VERIFY:    return "ERR_VERIFY";
        case BSP_ERR_NOT_INIT:  return "ERR_NOT_INIT";
        default:                return "ERR_UNKNOWN";
    }
}

/**
  * @brief  毫秒级空转延时
  * @note   ⚠️ volatile 必须加在循环变量上，否则 -Os 下整个循环会被优化掉，
  *         函数直接返回，延时为零。
  */
void BSP_DelayMs(uint32_t ms)
{
    while (ms-- > 0U)
    {
        for (volatile uint32_t i = 0U; i < BSP_DELAY_SPIN_PER_MS; i++)
        {
            __NOP();
        }
    }
}

/**
  * @brief  打开 DWT 周期计数器
  * @retval 1 = 可用；0 = 不可用（TRCENA 被锁或内核不支持）
  * @note   CYCCNT 默认是关的，且 CTRL.CYCCNTENA 只在 DEMCR.TRCENA=1 时才生效。
  *         调试器连着时会自己打开，脱机运行时必须由固件自己开。
  *         ⚠️ 结论缓存的写回要**排在硬件配置之后**：否则万一在写
  *            DEMCR/CTRL 的过程中被中断重入，第二层调用会读到还没定的 0xFF。
  */
static uint8_t bsp_dwt_init(void)
{
    static uint8_t s_dwt_state = 0xFFU;     /* 0xFF = 还没试过 */

    if (s_dwt_state != 0xFFU)
    {
        return s_dwt_state;
    }

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;

    s_dwt_state = ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) != 0U) ? 1U : 0U;

    return s_dwt_state;
}

/**
  * @brief  微秒级延时（DWT 优先）
  * @note   不支持嵌套——只在单线程的初始化路径里用，不做重入保护。
  *         差值用无符号减法，依赖 2^32 回绕特性，天然正确。
  */
void BSP_DelayUs(uint32_t us)
{
    uint32_t start;
    uint32_t ticks;

    if (us == 0U)
    {
        return;
    }

    if (bsp_dwt_init() == 0U)
    {
        /* DWT 不可用：按 1ms 向上取整退化。只影响精度，不影响功能。 */
        BSP_DelayMs((us + 999U) / 1000U);
        return;
    }

    /* ⚠️ us 上限保护：us * CYCLES_PER_US 会溢出 32 位。
     *    168MHz 下最大安全值约 25565µs（约 25ms），足够覆盖所有上电延时。
     *    超过就分段，分割后每段内部仍受 25.6s 回绕保护。 */
    while (us > 25000U)
    {
        BSP_DelayUs(25000U);
        us -= 25000U;
    }

    ticks = us * BSP_DWT_CYCLES_PER_US;
    start = DWT->CYCCNT;

    while ((DWT->CYCCNT - start) < ticks)
    {
        /* 空转等自然时间流逝 */
    }
}

uint32_t BSP_GetTick(void)
{
    return HAL_GetTick();
}

BSP_Status_t BSP_GetClockInfo(BSP_ClockInfo_t *info)
{
    if (info == NULL)
    {
        return BSP_ERR_PARAM;
    }

    info->sysclk_hz = HAL_RCC_GetSysClockFreq();
    info->hclk_hz   = HAL_RCC_GetHCLKFreq();
    info->pclk1_hz  = HAL_RCC_GetPCLK1Freq();
    info->pclk2_hz  = HAL_RCC_GetPCLK2Freq();

    return BSP_OK;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

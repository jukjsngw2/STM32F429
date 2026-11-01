/**
  ******************************************************************************
  * @file    bsp_sdram.c
  * @brief   SDRAM 板级驱动实现 —— 【B0.3 待实现】
  ******************************************************************************
  *
  * @attention 当前是空骨架，两个函数都直接返回 BSP_ERR_NOT_INIT。
  *            这样做的好处：App_Init() 调用它时不会崩，只会拿到一个明确的
  *            "还没实现"错误码，日志里一眼就能看出来。
  *            比留个空函数体导致后续访问非法地址触发 HardFault 好得多。
  *
  * 【实现要点（写之前先看这里）】
  *
  * 1. FMC 的基础配置已经在 Core/Src/fmc.c 里由 CubeMX 生成好了
  *    （MX_FMC_Init），本文件**不要重复配**。要做的是 SDRAM 的
  *    上电命令序列，这部分 CubeMX 不管：
  *
  *      ① 时钟使能命令      HAL_SDRAM_SendCommand(CLK_ENABLE, 无模式, 0xFFFF)
  *      ② 至少等 100μs      （IS42S16400J 手册要求 tRP 之后）
  *      ③ 预充电所有 bank   HAL_SDRAM_SendCommand(PALL, 无模式, 0xFFFF)
  *      ④ 至少 8 次自动刷新 HAL_SDRAM_SendCommand(AUTO_REFRESH, ..., 8)
  *      ⑤ 设置模式寄存器    HAL_SDRAM_SendCommand(LOAD_MOD_REG, MODE, ...)
  *      ⑥ 再刷新 8 次
  *
  * 2. 模式寄存器值的算法（IS42S16400J 手册）：
  *      burst length = 1, sequential, CAS latency = 3
  *      → 0x0220（对应 HAL 的 SDRAM_InitStructure 里的 CASLatency=3）
  *
  * 3. 自测方法（BSP_SDRAM_SelfTest）分三项，缺一不可：
  *      - 数据线：写 0x0000 / 0xFFFF / 0x5555 / 0xAAAA（防"粘位"）
  *      - 地址线：在 2^n 地址写递增值，检查有没有地址混叠
  *      - 走位：全片写地址值，再全片读回比对
  *    任何一项失败都要能报出 fail_addr，否则等于没测。
  *
  * 4. ⚠️ 访问 SDRAM 前必须确保 FMC 已初始化，否则写 0xD0000000
  *    会触发 BusFault。所以本函数开头要检查 FMC 状态。
  *
  * 5. 帧存地址规划：FB0 = 0xD0000000，FB1 = 0xD0025800（见 bsp_sdram.h）。
  *    CubeMX 里 LTDC 的 FBStartAdress 目前也是 0xD0000000，要保持一致。
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "bsp_sdram.h"

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  完成 SDRAM 上电初始化序列
  * @retval BSP_ERR_NOT_INIT —— 尚未实现
  */
BSP_Status_t BSP_SDRAM_Init(void)
{
    BSP_LOG("SDRAM init: not implemented yet (B0.3)");
    return BSP_ERR_NOT_INIT;
}

/**
  * @brief  SDRAM 读写自测
  * @retval BSP_ERR_NOT_INIT —— 尚未实现
  */
BSP_Status_t BSP_SDRAM_SelfTest(BSP_SDRAM_TestResult_t *result)
{
    if (result == NULL)
    {
        return BSP_ERR_PARAM;
    }

    /* 清零，避免调用者读到栈上的随机值误以为测试通过 */
    result->pattern_ok = 0U;
    result->addr_ok    = 0U;
    result->data_ok    = 0U;
    result->fail_addr  = 0U;
    result->expected   = 0U;
    result->actual     = 0U;

    BSP_LOG("SDRAM selftest: not implemented yet (B0.3)");
    return BSP_ERR_NOT_INIT;
}

/************************ (C) COPYRIGHT *****END OF FILE****/

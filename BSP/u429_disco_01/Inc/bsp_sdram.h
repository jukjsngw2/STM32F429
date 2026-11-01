/**
  ******************************************************************************
  * @file    bsp_sdram.h
  * @brief   SDRAM（IS42S16400J，8MB）板级驱动接口。
  ******************************************************************************
  *
  * 【本板 SDRAM 关键参数】（来自 docs/00-hardware.md，已核对 MY_BOARD 的 fmc.c）
  *   型号      IS42S16400J
  *   容量      8 MB（64Mbit）
  *   组织       4 bank × 8 列 × 12 行 × 16 bit
  *   挂载       FMC Bank2，基址 0xD0000000
  *   时钟       HCLK/2 = 84 MHz（FMC_SDRAM_CLOCK_PERIOD_2）
  *   带宽上限   16bit × 84MHz = 168 MB/s
  *
  * ⚠️ 注意：FMC 初始化（MX_FMC_Init）已由 CubeMX 在 Core/Src/fmc.c 生成。
  *   本模块**不重复配置 FMC**，只做 CubeMX 没做的事：
  *     1. SDRAM 命令序列（时钟使能 → 预充电 → 自动刷新 → 模式寄存器）
  *     2. 读写自测（验证每个 bank 都能正确存取）
  *   如果你在 CubeMX 里改了 FMC 参数，这里不用动。
  *
  * @attention B0.3 实现。当前为空接口，调用会返回 BSP_ERR_NOT_INIT。
  *
  ******************************************************************************
  */

#ifndef __BSP_SDRAM_H
#define __BSP_SDRAM_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/** @brief SDRAM 基址（FMC Bank2） */
#define BSP_SDRAM_BASE_ADDR         0xD0000000UL

/** @brief SDRAM 总容量：8 MB */
#define BSP_SDRAM_SIZE_BYTES        (8UL * 1024UL * 1024UL)

/** @brief 帧缓冲所需大小：240×320×2 字节 = 153600 (0x25800) */
#define BSP_SDRAM_FB_SIZE_BYTES     (240UL * 320UL * 2UL)

/**
  * @brief 单缓冲帧存起始地址
  * @note  与 CubeMX 里 LTDC 的 FBStartAdress 必须一致，否则画的和显示的不是同一块。
  */
#define BSP_SDRAM_FB0_ADDR          (BSP_SDRAM_BASE_ADDR)

/**
  * @brief 双缓冲第二块帧存起始地址
  * @note  紧接 FB0 之后。双缓冲总共占 300KB，SDRAM 有 8MB，绰绰有余。
  *        但注意：256KB 内部 SRAM 装不下双缓冲，所以只能用 SDRAM。
  */
#define BSP_SDRAM_FB1_ADDR          (BSP_SDRAM_BASE_ADDR + BSP_SDRAM_FB_SIZE_BYTES)

/* Exported types ------------------------------------------------------------*/

/**
  * @brief SDRAM 自测结果
  * @note  用结构体返回而不是只返回 bool，出问题时能知道坏在哪个 bank。
  */
typedef struct
{
    uint8_t  pattern_ok;      /**< 1 = 走位测试通过 */
    uint8_t  addr_ok;         /**< 1 = 地址总线测试通过（无短路/串扰） */
    uint8_t  data_ok;         /**< 1 = 数据总线测试通过（无粘位） */
    uint32_t fail_addr;       /**< 第一个出错的地址，0 表示全通过 */
    uint32_t expected;        /**< 该地址期望值 */
    uint32_t actual;          /**< 该地址实际读回值 */
} BSP_SDRAM_TestResult_t;

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  完成 SDRAM 上电初始化序列
  * @retval BSP_OK / BSP_ERR_HAL / BSP_ERR_TIMEOUT
  * @note   必须在 MX_FMC_Init() 之后调用。做过一次就不能重复做，
  *         重复执行会打断正在进行的刷新导致数据丢失。
  */
BSP_Status_t BSP_SDRAM_Init(void);

/**
  * @brief  SDRAM 读写自测
  * @param  result 输出结果，不能为空
  * @retval BSP_OK 表示三项测试全通过
  * @note   会覆盖 SDRAM 全部内容，**不要在有有效数据时调用**。
  *         首次上电验证硬件时用一次即可。
  */
BSP_Status_t BSP_SDRAM_SelfTest(BSP_SDRAM_TestResult_t *result);

/**
  * @brief  查询 SDRAM 是否已完成上电初始化
  * @retval 1 = 已就绪可以读写；0 = 未初始化
  * @note   给其他 BSP 模块做前置依赖检查用。
  *         比如 BSP_LCD_Init() 会先问一句，否则往 0xD0000000 写
  *         会直接触发 BusFault（访问未配置的 FMC 区域）。
  */
uint8_t BSP_SDRAM_IsReady(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_SDRAM_H */

/**
  ******************************************************************************
  * @file    bsp_sdram.h
  * @brief   SDRAM（IS42S16400J，8MB）板级驱动接口。
  ******************************************************************************
  *
  * 关键参数：4 bank × 8 列 × 12 行 × 16 bit，FMC Bank2 基址 0xD0000000，
  * 时钟 HCLK/2 = 84MHz，带宽上限 168 MB/s。
  *
  * ⚠️ FMC 初始化（MX_FMC_Init）已由 CubeMX 生成在 Core/Src/fmc.c，本模块
  *    **不重复配置 FMC**，只做 CubeMX 没做的事：上电命令序列 + 读写自测。
  *    在 CubeMX 里改了 FMC 参数这里不用动。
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
  * @note  紧接 FB0 之后，双缓冲共 300KB。⚠️ 内部 SRAM 只有 256KB 装不下
  *        双缓冲，所以只能用 SDRAM。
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
  * @note   ⚠️ 必须在 MX_FMC_Init() 之后调用；做过一次就不能重复做 ——
  *         重复执行会打断正在进行的刷新导致数据丢失。
  */
BSP_Status_t BSP_SDRAM_Init(void);

/**
  * @brief  SDRAM 读写自测
  * @param  result 输出结果，不能为空
  * @retval BSP_OK 表示三项测试全通过
  * @note   ⚠️ 会覆盖 SDRAM 全部内容，**不要在有有效数据时调用**。
  */
BSP_Status_t BSP_SDRAM_SelfTest(BSP_SDRAM_TestResult_t *result);

/**
  * @brief  查询 SDRAM 是否已完成上电初始化
  * @retval 1 = 已就绪可以读写；0 = 未初始化
  * @note   给其他 BSP 模块做前置依赖检查用。比如 BSP_LCD_Init() 会先问一句，
  *         否则往 0xD0000000 写会直接触发 BusFault（访问未配置的 FMC 区域）。
  */
uint8_t BSP_SDRAM_IsReady(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_SDRAM_H */

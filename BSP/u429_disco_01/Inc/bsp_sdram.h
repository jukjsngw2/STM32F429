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
  * @brief  只测指定区间的读写完整性（不做地址线走位，不碰区间外）
  * @param  addr  起始地址，必须 4 字节对齐且在 SDRAM 范围内
  * @param  len   字节数，必须是 4 的倍数
  * @param  result 输出结果，可为 NULL（此时只返回状态码）
  * @retval BSP_OK 全通过 / BSP_ERR_VERIFY 有错 / BSP_ERR_PARAM 参数越界
  *
  * @note   与 BSP_SDRAM_SelfTest() 的分工：
  *           全片自测会写满 8MB，必须在 BSP_LCD_Init 之前跑，否则冲掉帧缓冲；
  *           本函数只动给定区间，可以在**任何时候**调用 —— 用于验证
  *           "某块特定的池（如 LVGL 的 0xD0200000 + 512KB）能不能可靠读写"。
  *
  * @note   ⚠️ 会覆盖该区间原有内容。测 LVGL 池必须在 lv_init() 之前，
  *         或者接受池内容被清掉（LVGL 会重新初始化分配器，实际无影响）。
  *
  * @note   测试内容：3 种图案（0x00000000 / 0xFFFFFFFF / 0x55555555 与
  *         0xAAAAAAAA 交替）整段写入再整段读回比对。能查出粘位、断线、
  *         以及该地址段是否被 FMC 正确映射。
  *         不做"走 1"地址线测试 —— 那需要跨更大范围写标记，会越界。
  */
BSP_Status_t BSP_SDRAM_TestRange(uint32_t addr, uint32_t len,
                                 BSP_SDRAM_TestResult_t *result);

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

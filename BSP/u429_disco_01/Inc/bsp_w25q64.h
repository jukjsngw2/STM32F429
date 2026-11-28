/**
  ******************************************************************************
  * @file    bsp_w25q64.h
  * @brief   SPI NOR Flash W25Q64（8MB / 64Mbit，与 TF 卡共用 SPI4）
  ******************************************************************************
  * @attention 本文件属 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  *
  * 【接线】
  *   1 /CS   → PE3（独立片选，必须 10k 上拉）
  *   2 DO    → PE5（与 TF 卡共用 MISO）
  *   3 /WP   → VCC（10k 上拉，不能悬空）
  *   4 GND   → GND
  *   5 DI    → PE6（共用 MOSI）
  *   6 CLK   → PE2（共用 SCK）
  *   7 /HOLD → VCC（10k 上拉，不能悬空）
  *   8 VCC   → 3.3V（2.7~3.6V 均合规），就近 100nF
  *
  *   🔴 /WP 和 /HOLD 悬空会随机进入写保护/挂起状态，现象是"读正常、写不进去"。
  *
  * 【与 TF 卡共用 SPI4】
  *   两者都是模式 0（CPOL=0 / CPHA=1EDGE），可以直接挂在同一条总线上。
  *   片选各自独立（卡 PE4 / Flash PE3），互不干扰。
  *   ⚠️ 但 SPI4 是**独占资源**：别在两个任务里同时访问。当前所有访问都在
  *      自检任务里串行进行，没有并发。
  *
  * 【NOR 的写规则和 EEPROM 完全不同】
  *   NOR 只能 1→0，**擦除才能变回 1**。所以：
  *     写之前必须先擦除整个扇区（4KB），否则写进去的是"旧值 AND 新值"，
  *     表现为"写成功但读回来不对"，而且不会报任何错。
  *   本驱动不做读-改-写（要额外 4KB 缓冲），把顺序交给调用方。
  ******************************************************************************
  */

#ifndef __BSP_W25Q64_H
#define __BSP_W25Q64_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/** @brief SPI 句柄（与 TF 卡共用） */
#define BSP_W25Q64_SPI_HANDLE       hspi4

/**
  * @brief 片选引脚（CubeMX 里标号 SPI_CS = PE3，已配成推挽输出 + 上电高）
  * @note  这里写字面量而不引用 `main.h` 的 `SPI_CS_Pin`，是为了让 BSP 层不依赖
  *        CubeMX 的产物（同 bsp_gyro.h / bsp_sd.h 的做法）。改引脚时两处都要改。
  *
  *        ⚠️ 引脚配置本身归 CubeMX（`gpio.c` 里已设 `GPIO_PIN_SET` 再切输出）。
  *           本驱动不再重复配置 —— 两处都配，迟早会不一致。
  *           上电高电平很重要：片选悬空时芯片可能被干扰误选中，
  *           在总线上乱吐数据，把同一条 SPI4 上的 TF 卡也带崩。
  */
#define BSP_W25Q64_CS_PORT          GPIOE
#define BSP_W25Q64_CS_PIN           GPIO_PIN_3

/** @brief 容量：64Mbit = 8MB，地址 0x000000 ~ 0x7FFFFF */
#define BSP_W25Q64_SIZE             (8UL * 1024UL * 1024UL)

/** @brief 页大小。页编程不能跨页，跨了会回卷覆盖页首 */
#define BSP_W25Q64_PAGE_SIZE        256U

/** @brief 扇区大小。最小擦除单位 */
#define BSP_W25Q64_SECTOR_SIZE      4096U

/** @brief JEDEC ID 期望值（厂商 0xEF + 容量 0x17） */
#define BSP_W25Q64_JEDEC_MFR        0xEFU
#define BSP_W25Q64_JEDEC_CAPACITY   0x17U

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化：配置片选 + 读 JEDEC ID 验型号 + 等待就绪
  * @retval BSP_OK / BSP_ERR_ID（ID 不符）/ BSP_ERR_HAL / BSP_ERR_TIMEOUT
  * @note   ⚠️ 与 EEPROM 不同，这颗芯片**有 ID 可以验真**。
  *         读到 0xFFFFFF 说明 MISO 没数据（没焊 / 片选没接 / 供电缺失）。
  */
BSP_Status_t BSP_W25Q64_Init(void);

/**
  * @brief  读 JEDEC ID（3 字节：厂商 / 类型 / 容量）
  * @param  id 输出，至少 3 字节
  * @note   调试用。`BSP_W25Q64_Init()` 内部已校验一次。
  */
BSP_Status_t BSP_W25Q64_ReadJedecId(uint8_t id[3]);

/**
  * @brief  读数据（任意长度，可跨页跨扇区）
  * @param  addr 起始地址
  * @param  buf  输出缓冲
  * @param  len  字节数
  * @retval BSP_OK / BSP_ERR_PARAM（越界或空指针）/ BSP_ERR_HAL
  */
BSP_Status_t BSP_W25Q64_Read(uint32_t addr, void *buf, uint32_t len);

/**
  * @brief  页编程（自动按 256 字节页拆分）
  * @param  addr 起始地址
  * @param  buf  源数据
  * @param  len  字节数
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL / BSP_ERR_TIMEOUT
  *
  * @note   🔴 **调用前必须保证目标区域已擦除**。NOR 只能 1→0，
  *         在没擦的区域上写，结果是"旧值 AND 新值"，不报错但对不上。
  *
  * @note   ⚠️ 每页写完要等内部编程完成（典型 0.7ms，最大 3ms）。
  *         写满 8MB 大约 30 秒，别在中断或高频循环里调。
  */
BSP_Status_t BSP_W25Q64_Write(uint32_t addr, const void *buf, uint32_t len);

/**
  * @brief  擦除一个 4KB 扇区（地址会自动向下对齐到扇区边界）
  * @param  addr 扇区内任意地址
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL / BSP_ERR_TIMEOUT
  * @note   ⚠️ 典型 45ms，最大 400ms。这期间芯片不响应任何命令（除读状态）。
  */
BSP_Status_t BSP_W25Q64_EraseSector(uint32_t addr);

/**
  * @brief  轮询等待芯片空闲
  * @param  timeout_ms 最长等待
  * @retval BSP_OK / BSP_ERR_TIMEOUT / BSP_ERR_HAL
  * @note   读/写/擦内部已调用。只有自己拆页操作时才需要显式调。
  */
BSP_Status_t BSP_W25Q64_WaitReady(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_W25Q64_H */

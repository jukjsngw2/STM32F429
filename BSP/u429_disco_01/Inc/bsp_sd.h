/**
  ******************************************************************************
  * @file    bsp_sd.h
  * @brief   TF 卡（SPI4）的板级接口：把 Components/sd_spi 的协议驱动接到本板引脚
  ******************************************************************************
  *
  * 【为什么分两层】
  *   Components/sd_spi/ 只管 SD 卡协议（不知道引脚，换板也能用）；
  *   本层只管"接到哪"（SPI4 句柄 + PE4 片选 + 速率切换），把前者喂进去。
  *   换板只改本层，协议一个字不用动。
  *
  * 【硬件】
  *   SPI4：SCK=PE2，MISO=PE5，MOSI=PE6，CS=PE4（CubeMX 生成 SPI_NSS_Pin）
  *   模块是 C64（SPI 转 TF 卡座，板载 3.3V 稳压和电平转换）
  *
  *   ⚠️ PE4 必须上电即为高（空闲不选中）。`.ioc` 里已配，`gpio.c:58` 有
  *      HAL_GPIO_WritePin(...GPIO_PIN_SET)。改配置时别把这条丢了 ——
  *      片选悬空会让卡在启动期间被误触发，之后 SD 初始化卡死在 CMD0。
  *
  * 【🔴 速率必须两段式，这是最容易忽略的一点】
  *   SD 卡在 SPI 模式下的初始化阶段只接受 100~400kHz。上电就给高速，
  *   卡不会应答，现象是 CMD0 超时、`BSP_SD_Init()` 一直返回错误。
  *   初始化完成后才允许提速（本板取 ≤25MHz）。
  *
  *   本板 SPI4 挂 APB2 = 84MHz：
  *     初始化期  256 分频 → 328 kHz  ✅ 在 100~400k 窗口内
  *     正常读写    4 分频 →  21 MHz  ✅ 低于 SD SPI 模式上限 25MHz
  *
  *   ⚠️ CubeMX 里 SPI4 默认配的是 **2 分频 = 42MHz**，直接拿来初始化必失败。
  *      所以 `SD_IO_Init()` 第一件事就是降到 256 分频。
  *
  * 【用法】
  *   ```c
  *   if (BSP_SD_Init() == BSP_OK) { ... }   // 内部已处理速率切换
  *   BSP_SD_ReadBlocks(buf, sector, 1);      // 可直接用，也可经 user_diskio 挂 FatFs
  *   ```
  ******************************************************************************
  */

#ifndef __BSP_SD_H
#define __BSP_SD_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"
#include "sd_spi.h"

/* Exported constants --------------------------------------------------------*/

/**
  * @brief 片选引脚（`.ioc` 里标号 SPI_NSS = PE4），低电平有效
  * @note  这里写字面量而不是引用 `main.h` 的 `SPI_NSS_Pin`，是为了让 BSP 层
  *        不依赖 CubeMX 的产物（同 bsp_gyro.h 的做法）。改引脚时两处都要改。
  */
#define BSP_SD_CS_PORT          GPIOE
#define BSP_SD_CS_PIN           GPIO_PIN_4

/** @brief SPI 句柄（CubeMX 生成在 spi.c） */
#define BSP_SD_SPI_HANDLE       hspi4

/** @brief MISO 引脚。SD 卡未选中时 MISO 是高阻，必须上拉才有确定电平 */
#define BSP_SD_MISO_PORT        GPIOE
#define BSP_SD_MISO_PIN         GPIO_PIN_5

/**
  * @brief 初始化期与工作期的 SPI 分频
  * @note  🔴 两个都要改或都不改，别只动一个。
  *        低速是为了让卡认得上电时序，高速是为了不让 512B 块传输拖到几十 ms。
  *
  *        实测（本板 84MHz APB2）：
  *          256 分频 = 328 kHz   CMD0/CMD8/ACMD41 稳定应答
  *            8 分频 = 10.5 MHz  当前取值
  *            4 分频 =  21 MHz   首版用这个，实测初始化能过但读 MBR 失败
  *
  *        🔴 2026-11-06 上板结果：4 分频（21MHz）下 `f_mount` 返回
  *           FR_DISK_ERR(1)。这个错误码说明**卡初始化已经成功**
  *           （否则会是 FR_NOT_READY=3），是在读第 0 扇区时失败的。
  *           典型的"高速端撑不住"：杜邦线较长 + C64 模块带电平转换芯片，
  *           21MHz 下边沿已经钝化，MISO 采样错位。
  *
  *           判断方法：看错误码是 3 还是 1。
  *             3 (FR_NOT_READY) → 初始化没过，查片选/上电时钟/低速档
  *             1 (FR_DISK_ERR)  → 初始化过了，查高速档/信号完整性
  */
#define BSP_SD_PRESCALER_SLOW   SPI_BAUDRATEPRESCALER_256
#define BSP_SD_PRESCALER_FAST   SPI_BAUDRATEPRESCALER_8

/**
  * @brief 单次块操作的超时（ms）
  * @note  SD 卡内部写一页最坏能到 250ms（规格书允许），这里给 500ms 留余量。
  *        超时不代表卡坏了 —— 廉价卡写大块时确实慢。
  */
#define BSP_SD_TIMEOUT_MS       500U

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化 TF 卡（含速率切换）
  * @note   内部流程：SPI 降到 328kHz → 发 CMD0/CMD8/ACMD41 → 成功后切到 21MHz。
  *         耗时约 10~300ms，视卡而定。
  *
  * @retval BSP_OK        卡已就绪，可以读写
  * @retval BSP_ERR_HAL   协议层返回错误（没插卡、接触不良、速率不对）
  *
  * ⚠️ 内部用了 `HAL_Delay`，**必须在 FreeRTOS 调度器启动之后调用**。
  *    放在 `App_Init()` 里会永久卡死 —— 那时 tick 还没跑，HAL_Delay 不返回。
  */
BSP_Status_t BSP_SD_Init(void);

/**
  * @brief  读若干块（每块 512 B）
  * @param  buf    接收缓冲，长度 ≥ count*512
  * @param  sector 起始块号（LBA，不是字节地址）
  * @param  count  块数，≥1
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL / BSP_ERR_TIMEOUT
  */
BSP_Status_t BSP_SD_ReadBlocks(uint8_t *buf, uint32_t sector, uint32_t count);

/**
  * @brief  写若干块（每块 512 B）
  * @param  buf    源数据，长度 ≥ count*512
  * @param  sector 起始块号
  * @param  count  块数
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL / BSP_ERR_TIMEOUT
  * @note   ⚠️ 会真的改写卡上数据。FatFs 会自动管理，直接调用要自己保证不覆盖
  *         文件系统区域。
  */
BSP_Status_t BSP_SD_WriteBlocks(const uint8_t *buf, uint32_t sector, uint32_t count);

/**
  * @brief  卡容量与块数
  * @param  block_count 输出：总块数（512B/块）
  * @param  block_size  输出：块大小（固定 512，可传 NULL）
  * @retval BSP_OK / BSP_ERR_PARAM
  */
BSP_Status_t BSP_SD_GetCapacity(uint32_t *block_count, uint16_t *block_size);

/**
  * @brief  卡是否还在位并且空闲
  * @retval 1 = 就绪，0 = 不在/忙/出错
  * @note   热插拔检测可以用它，但注意拔出瞬间可能返回"忙"而不是"不在"。
  */
uint8_t BSP_SD_IsReady(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_SD_H */

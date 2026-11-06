/**
  ******************************************************************************
  * @file    bsp_at24c64.h
  * @brief   EEPROM AT24C64 板级驱动（I2C3，7 位地址 0x50，8 KB / 32 字节页）
  ******************************************************************************
  * @attention 本文件属 BSP 层，CubeMX 不会重新生成。
  ******************************************************************************
  *
  * 【为什么只支持 AT24C64，不做 libdriver 那种全系列】
  *   libdriver 的 `at24cxx` 要同时兼容 24C01~24C512，于是把"地址是 1 字节还是 2 字节"
  *   "页大小是 8/16/32"都做成了运行时参数，还要一层 interface 回调。
  *   本板只焊了一颗 C64，这些差异全都可以在编译期写死 —— 换来的是
  *   调用方少一个 handle、少一次注册、少一类参数填错的可能。
  *
  * 【三个必须记住的硬件事实】
  *   ① **内部地址是 2 字节，高字节先**。24C02 那类只有 1 字节，
  *      从 C02 换到 C64 最容易在这里出错：地址少发一个字节，
  *      数据会写到"高字节为 0"的地方，读回来对不上但不报错。
  *   ② **页 32 字节，写不能跨页**。从 0x1F 开始写 4 个字节，写满本页最后 1 字节后
  *      会**回卷到页首**覆盖旧数据。本文件的 Write 内部按页拆分，调用方不用管。
  *   ③ **每次写操作后芯片要 ~5ms 内部编程**，期间不响应任何 I2C（表现为 NAK）。
  *      所以写完必须轮询"是否应答"，不能只依赖固定延时。
  *
  * 【读不需要拆页】
  *   顺序读时芯片自己会从 0x7FF 回卷到 0x000，跨页是合法的。
  *   只有**写**有页边界约束。
  ******************************************************************************
  */

#ifndef __BSP_AT24C64_H
#define __BSP_AT24C64_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/**
  * @brief 7 位器件地址
  * @note  A2/A1/A0 全接地 → 0x50。网上常见 `0xA0`，那是含读写位的 8 位写法。
  *        与同总线的 MAX30100(0x57) / AHT20(0x38) / BMP280(0x76) 不冲突。
  */
#define BSP_AT24C64_I2C_ADDR        0x50U

/** @brief I2C 句柄（与触摸 / MAX30100 / AHT20 / BMP280 共用） */
#define BSP_AT24C64_I2C_HANDLE      hi2c3

/** @brief 容量（字节）。地址范围 0x0000 ~ 0x1FFF */
#define BSP_AT24C64_SIZE            8192U

/** @brief 页大小（字节）。写操作必须按这个边界拆分 */
#define BSP_AT24C64_PAGE_SIZE       32U

/**
  * @brief 单次 I2C 传输超时（ms）
  * @note  100kHz 下写满一页 32 B 约 3ms，给 20ms 足够。
  *        ⚠️ 这个超时只管"传输"，不管芯片内部编程 —— 那个靠轮询应答判断。
  */
#define BSP_AT24C64_I2C_TIMEOUT_MS  20U

/**
  * @brief 等待内部编程完成的总超时（ms）
  * @note  手册 tWR 最大 5ms。按 5ms 一轮询、最多 5 轮（25ms），
  *        给足老化芯片的余量。
  */
#define BSP_AT24C64_WRITE_TIMEOUT_MS 25U

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  探测器件是否应答（只做地址探测，不读写数据）
  * @retval BSP_OK        0x50 上有应答
  * @retval BSP_ERR_HAL   无应答（没焊 / 接错 / 上拉丢失）
  * @note   与其它 I2C 器件不同，EEPROM **没有 WHO_AM_I**，
  *         能做的唯一身份确认就是"这个地址有人应答"。
  */
BSP_Status_t BSP_AT24C64_Init(void);

/**
  * @brief  从指定地址读一段数据
  * @param  addr 起始地址 0x0000~0x1FFF
  * @param  buf  输出缓冲
  * @param  len  字节数，不可为 0
  * @retval BSP_OK / BSP_ERR_PARAM（越界或空指针）/ BSP_ERR_HAL
  * @note   跨页合法，芯片自动递增并在末尾回卷。
  */
BSP_Status_t BSP_AT24C64_Read(uint16_t addr, void *buf, uint16_t len);

/**
  * @brief  向指定地址写一段数据（**自动按 32 字节页拆分**）
  * @param  addr 起始地址 0x0000~0x1FFF
  * @param  buf  源数据
  * @param  len  字节数，不可为 0
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL / BSP_ERR_TIMEOUT
  *
  * @note  🔴 每写满一页都要等内部编程完成才继续。这是本函数唯一会阻塞的地方：
  *        写满 8KB 约 256 页 × ~5ms ≈ 1.3 秒。**不要在中断里调**。
  *
  * @note  ⚠️ 擦写寿命 100 万次。别把它当 RAM 用 ——
  *        每次写都是真实磨损，循环里反复写同一个字节会把那一页先写坏。
  */
BSP_Status_t BSP_AT24C64_Write(uint16_t addr, const void *buf, uint16_t len);

/**
  * @brief  轮询等待芯片从内部编程中恢复
  * @param  timeout_ms 最长等待时间
  * @retval BSP_OK / BSP_ERR_TIMEOUT
  * @note   `BSP_AT24C64_Write` 内部已调用。只有在你自己拆页写的时候才需要显式调。
  */
BSP_Status_t BSP_AT24C64_WaitReady(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_AT24C64_H */

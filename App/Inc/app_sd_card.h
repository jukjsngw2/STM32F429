/**
  ******************************************************************************
  * @file    app_sd_card.h
  * @brief   TF 卡 + FatFs 读写自检（比赛任务③）
  ******************************************************************************
  *
  * 【这个模块解决什么问题】
  *   验证"从 SPI 时序到文件系统"整条链路真的通了：
  *     挂载卷 → 列目录 → 建文件 → 写 → 关 → 重开 → 读 → 逐字节比对 → 删
  *   只看"能挂载"是不够的 —— 挂载成功但读不出文件，说明卡上的 FAT 表或
  *   扇区寻址有问题，这一类错误只有真读写了才暴露。
  *
  * 【为什么必须跑在任务里】
  *   `f_mount()` 会一路走到 `USER_initialize()` → `BSP_SD_Init()` → `HAL_Delay()`。
  *   FreeRTOS 调度器启动前 tick 是冻住的，`HAL_Delay` 不返回 → 永久卡死。
  *   所以本模块的函数**只能在任务上下文中调用**，不能放 `App_Init()`。
  *
  * ⚠️ 本模块会往卡上写文件（`SDTEST.TXT`），写完会删掉。
  *    如果卡里有同名文件会被覆盖 —— 别拿存了重要数据的卡来跑。
  ******************************************************************************
  */

#ifndef __APP_SD_CARD_H
#define __APP_SD_CARD_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/**
  * @brief 是否在开机时自动跑一次 SD 读写自检
  * @note  1 = 创建一个最低优先级的任务跑一遍（约 0.3~1 秒，不挡界面）
  *        0 = 不建任务，省下 1024 B 栈 + 92 B TCB
  *
  *        ⚠️ 改成 0 后 `App_SDCard_SelfTest()` 仍然可以手动调用，
  *           只是需要自己提供任务上下文（它内部有 HAL_Delay）。
  */
#ifndef APP_SD_SELFTEST_ENABLE
#define APP_SD_SELFTEST_ENABLE      1
#endif

/**
  * @brief 自检用的文件名
  * @note  🔴 必须是 8.3 格式（最多 8 字符主名 + 3 字符扩展名）。
  *        本工程 `ffconf.h` 里 `_USE_LFN = 0`，不支持长文件名，
  *        用 "sd_test_file.txt" 这种会直接返回 FR_INVALID_NAME。
  */
#define APP_SD_TEST_FILE        "SDTEST.TXT"

/** @brief 写入的测试内容。故意带换行，顺便验证文本模式没问题 */
#define APP_SD_TEST_TEXT        "STM32F429 TF card test\r\nFatFs + SPI4 OK\r\n"

/** @brief 自检里最多列多少个根目录条目 */
#define APP_SD_MAX_LIST         10U

/* Exported types ------------------------------------------------------------*/

/** @brief 自检结果统计，供日志和界面复用 */
typedef struct
{
    uint32_t capacity_mb;    /**< 卡容量（MB） */
    uint32_t mount_ms;       /**< 挂载耗时（含 SD 初始化） */
    uint32_t write_ms;       /**< 写文件的耗时 */
    uint32_t read_ms;        /**< 读文件的耗时 */
    uint16_t entries;        /**< 根目录条目数（最多 APP_SD_MAX_LIST） */
    uint8_t  fs_type;        /**< 0=FAT12 1=FAT16 2=FAT32 3=exFAT */
} App_SDCard_Info_t;

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  跑一遍完整读写自检
  * @param  info 输出统计信息，可为 NULL
  * @retval BSP_OK           全流程通过
  * @retval BSP_ERR_TIMEOUT  卡没应答（没插卡 / 接触不良 / 速率不对）
  * @retval BSP_ERR_VERIFY   读回来的内容和写进去的不一致
  * @retval BSP_ERR_HAL      FatFs 返回了错误（具体码见日志）
  *
  * @note   🔴 耗时可能到 500ms（含 SD 初始化 + 文件操作），不要在
  *         高优先级任务或中断里调用。
  */
BSP_Status_t App_SDCard_SelfTest(App_SDCard_Info_t *info);

/**
  * @brief  只挂载并列出根目录，不写任何东西
  * @param  info 输出统计信息，可为 NULL
  * @retval BSP_OK / BSP_ERR_TIMEOUT / BSP_ERR_HAL
  * @note   想确认卡是否可读但不希望改动卡内容时用这个。
  */
BSP_Status_t App_SDCard_ListRoot(App_SDCard_Info_t *info);

#ifdef __cplusplus
}
#endif

#endif /* __APP_SD_CARD_H */

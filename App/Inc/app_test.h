/**
  ******************************************************************************
  * @file    app_test.h
  * @brief   自检模块统一入口 —— 所有测试项的声明与调度
  ******************************************************************************
  *
  * 【文件组织】
  *   本模块统一用 `app_test_*` 前缀，避免和业务模块混在一起：
  *
  *     App/Inc/app_test.h             ← 唯一入口（本文件）
  *     App/Src/app_test_runner.c      ← 函数表 + 调度任务 + 汇总
  *     App/Src/app_test_sd.c          ← SD 卡（挂载/列目录/读写校验）
  *     App/Src/app_test_max30100.c    ← 心率血氧（采 8 秒）
  *     App/Src/app_test_sensor.c      ← 编码器 / AHT20 / BMP280
  *
  *   为什么不合成一个 .c：合计约 700 行，合起来找东西反而慢。
  *   为什么不分到子目录：项目现有 App/Src 是扁平的，为 4 个文件
  *   单独建一层 `test/` 会让 include 路径多一段，收益不大。
  *   用文件名前缀聚合，`ls App/Src/app_test_*` 就能看到全部。
  *
  * 【加一项新测试】
  *   ① 在对应 .c 里写 `BSP_Status_t App_Test_Xxx(void)`
  *   ② 本文件下面加一条声明
  *   ③ `app_test_runner.c` 的表里加一行
  *   完。不用碰任务、栈、优先级。
  ******************************************************************************
  */

#ifndef __APP_TEST_H
#define __APP_TEST_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/**
  * @brief 自检总开关
  * @note  1 = 建一个最低优先级任务，开机跑一遍全套后自杀
  *        0 = 不建任务，省 1536 B 栈 + 92 B TCB，开机直接进界面
  *
  *        ⚠️ 全套约 16 秒（编码器 3s + MAX30100 8s + JY901S 2s + 其余各 1s）。
  *           板子进入日常使用后默认关闭，要自检时改回 1 重新烧录。
  *
  *        ⚠️ 不要改成"按住 B1 上电触发" —— B1 已经是触摸校准的入口
  *           （`APP_TouchCal_CheckBootRequest()`），同一个动作会同时命中两套流程，
  *           结果是被校准拦在前面几十秒。要按键触发就等五键组落地后用 OK 键。
  */
#ifndef APP_TEST_ENABLE
#define APP_TEST_ENABLE             0
#endif

/** @brief SD 自检用的文件名。8.3 格式，因为 `_USE_LFN = 0` */
#define APP_TEST_SD_FILE            "SDTEST.TXT"

/** @brief SD 自检写入的内容 */
#define APP_TEST_SD_TEXT            "STM32F429 TF card test\r\nFatFs + SPI4 OK\r\n"

/** @brief SD 自检最多列多少个根目录条目 */
#define APP_TEST_SD_MAX_LIST        10U

/** @brief MAX30100 自检采样时长（ms）。算法窗口 4 秒，8 秒能出两轮结果 */
#define APP_TEST_VITAL_MS           8000U

/** @brief MAX30100 轮询间隔（ms）。50Hz 采样下一拍一个样本 */
#define APP_TEST_VITAL_POLL_MS      20U

/**
  * @brief MAX30100 判定"手指贴上"的原始 IR 下限
  * @note  🔴 与 LED 电流强相关。当前 `MAX30100_LED_CONFIG_VALUE = 0x33`（各 1.5mA），
  *        贴住时 IR 通常上万，空载只有几百。改 LED 电流后要跟着调。
  */
#define APP_TEST_FINGER_MIN         1000U

/* Exported types ------------------------------------------------------------*/

/** @brief 自检汇总统计 */
typedef struct
{
    uint16_t total;     /**< 表里一共几项 */
    uint16_t pass;      /**< 返回 BSP_OK 的项数 */
    uint16_t fail;      /**< 返回非 BSP_OK 的项数 */
} App_Test_Summary_t;

/** @brief SD 卡自检明细 */
typedef struct
{
    uint32_t capacity_mb;    /**< 卡容量（MB） */
    uint32_t mount_ms;       /**< 挂载耗时（含 SD 初始化） */
    uint32_t write_ms;       /**< 写文件耗时 */
    uint32_t read_ms;        /**< 读文件耗时 */
    uint16_t entries;        /**< 根目录条目数（最多 APP_TEST_SD_MAX_LIST） */
    uint8_t  fs_type;        /**< 0=FAT12 1=FAT16 2=FAT32 3=exFAT */
} App_Test_SDInfo_t;

/** @brief MAX30100 自检明细 */
typedef struct
{
    uint32_t samples;        /**< 实际处理的样本数 */
    uint32_t polls;          /**< 轮询次数 */
    uint32_t fifo_overrun;   /**< 单次读到满 16 个样本的次数 */
    uint16_t heart_rate;     /**< 心率 BPM，0 = 未稳定 */
    float    spo2;           /**< 血氧 %，0 = 未稳定 */
    uint16_t raw_ir_last;    /**< 最后一次 IR 原始值 */
    uint8_t  finger;         /**< 1 = 检测到手指 */
    uint8_t  vital_valid;    /**< 1 = 心率血氧已稳定 */
} App_Test_VitalInfo_t;

/* Exported functions ---- 调度 --------------------------------------------- */

/**
  * @brief  按表顺序跑完所有测试项并打印汇总
  * @param  summary 输出统计，可为 NULL
  * @note   🔴 阻塞约 14 秒，各项内部自己 osDelay 让出 CPU。
  *         **必须在调度器启动后调用**。
  *
  *         任一项失败都不中断后续 —— 自检的意义是一次把问题全暴露。
  */
void App_Test_RunAll(App_Test_Summary_t *summary);

/* Exported functions ---- 各测试项（统一签名，供表调用） ------------------- */

/**
  * @brief 编码器：转 3 秒，打印增量与方向
  * @note  无法自动判 PASS/FAIL（转不转是人的动作），返回值只代表驱动起来了。
  */
BSP_Status_t App_Test_Encoder(void);

/**
  * @brief AHT20：读 3 次，间隔 200ms
  * @retval BSP_OK / BSP_ERR_ID / BSP_ERR_HAL / BSP_ERR_VERIFY
  */
BSP_Status_t App_Test_AHT20(void);

/**
  * @brief BMP280：读 3 次，间隔 200ms
  * @retval BSP_OK / BSP_ERR_ID / BSP_ERR_HAL / BSP_ERR_VERIFY
  */
BSP_Status_t App_Test_BMP280(void);

/**
  * @brief EEPROM：备份 → 跨页写 12 B → 回读比对 → 还原
  * @retval BSP_OK / BSP_ERR_HAL / BSP_ERR_TIMEOUT / BSP_ERR_VERIFY
  * @note   地址 0x1C，故意越过 0x20 页边界，专门测 Write 的分页拆分。
  *         结束时会写回原内容，不破坏卡上已有的数据。
  */
BSP_Status_t App_Test_EEPROM(void);

/**
  * @brief W25Q64：擦最后一个扇区 → 校验 0xFF → 跨页写 512B → 回读比对
  * @retval BSP_OK / BSP_ERR_ID / BSP_ERR_HAL / BSP_ERR_TIMEOUT / BSP_ERR_VERIFY
  * @note   与 TF 卡共用 SPI4，片选 PE3。
  *         ⚠️ 会擦除 0x7FF000 这个 4KB 扇区（末尾，一般空着）。
  */
BSP_Status_t App_Test_Flash(void);

/**
  * @brief JY901S：收 2 秒串口帧，打姿态角 + 加速度模长
  * @retval BSP_OK（含"有帧但缺 0x53"的 WARN）/ BSP_ERR_HAL / BSP_ERR_TIMEOUT
  * @note   一帧都没收对时返回 BSP_ERR_TIMEOUT，并打印接线排查清单。
  */
BSP_Status_t App_Test_JY901S(void);

/**
  * @brief SD 卡：挂载 → 列目录 → 写 → 读 → 比对 → 删
  * @retval BSP_OK / BSP_ERR_TIMEOUT / BSP_ERR_HAL / BSP_ERR_VERIFY
  */
BSP_Status_t App_Test_SDCard(void);

/**
  * @brief MAX30100：采 8 秒，输出心率血氧
  * @retval BSP_OK（含"没贴手指"的情况）/ BSP_ERR_ID / BSP_ERR_TIMEOUT
  */
BSP_Status_t App_Test_MAX30100(void);

/* Exported functions ---- 细粒度调用（需要明细时用） ----------------------- */

/**
  * @brief  只挂载并列根目录，不写任何东西
  * @param  info 输出明细，可为 NULL
  * @note   想确认卡可读但不愿改动卡内容时用。
  */
BSP_Status_t App_Test_SDCard_ListOnly(App_Test_SDInfo_t *info);

/**
  * @brief  完整 SD 自检（挂载 + 列目录 + 写读校验），可带明细
  * @param  info 输出明细，可为 NULL
  * @note   `App_Test_SDCard()` 就是它传 NULL 的版本。
  */
BSP_Status_t App_Test_SDCard_Sample(App_Test_SDInfo_t *info);

/**
  * @brief  采指定时长的心率血氧
  * @param  duration_ms 采样时长，传 0 用 APP_TEST_VITAL_MS
  * @param  info        输出明细，可为 NULL
  */
BSP_Status_t App_Test_MAX30100_Sample(uint32_t duration_ms, App_Test_VitalInfo_t *info);

#ifdef __cplusplus
}
#endif

#endif /* __APP_TEST_H */

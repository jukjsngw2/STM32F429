/**
  ******************************************************************************
  * @file    app_test_sd.c
  * @brief   TF 卡 + FatFs 读写自检（比赛任务③）
  ******************************************************************************
  *
  * 【自检流程】
  *   f_mount → 读卡容量 → 列根目录 → 建文件写 → 关 → 重开读 → 逐字节比对 → 删
  *
  * 【为什么要做这么长，不只看 f_mount 返回 OK】
  *   `f_mount()` 返回 FR_OK 只说明"逻辑卷注册成功"，它**不读卡上任何一个扇区**。
  *   卡没格式化、FAT 表损坏、扇区寻址错，f_mount 全都是 OK。
  *   真正会失败的是第一次 f_opendir / f_open —— 那时才去读引导扇区。
  *   所以必须一路做到"写进去再读出来一样"，才算链路通了。
  *
  * 【内存配置的三个问题，都在这个模块里现形】
  *   ① `FIL` 结构体在 `_FS_TINY = 0` 时**内含 512 字节扇区缓冲**，
  *      一个局部 FIL 就把任务栈吃掉 550 B。放栈上很容易压穿。
  *      → 本模块把 FIL / 缓冲都做成 static（.bss），不占任务栈。
  *      代价是不可重入，但自检本来就是单次动作。
  *
  *   ② `_Min_Heap_Size = 0x200`（512 B）。SD 协议驱动原版要 malloc(512)，
  *      减掉 malloc 块头必然失败。已经在 sd_spi.c 里改成静态缓冲。
  *      → 教训：嵌入式里"刚好等于堆大小"的一次性分配，等于必然失败。
  *
  *   ③ `_USE_LFN = 0` 省掉了 1 KB 长文件名缓冲（`_MAX_LFN * 2`），
  *      但文件名只能用 8.3 格式。想用 "sd_test.txt" 会返回 FR_INVALID_NAME。
  *      → 要长文件名就得开 `_USE_LFN` 并把 `_MAX_LFN` 的缓冲算进 RAM 预算。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "app_test.h"
#include "app_retarget.h"
#include "bsp_sd.h"
#include "fatfs.h"          /* USERPath / USERFatFS / f_mount */

#include <string.h>

/* Private define ------------------------------------------------------------*/

/** @brief 读文件的缓冲大小（字节）。一次读满，顺便验证 512B 块对齐没问题 */
#define SD_BUF_SIZE             512U

/* Private variables ---------------------------------------------------------*/

/**
  * @brief 文件对象与读写缓冲，都放 .bss
  * @note  🔴 为什么不放栈上：`FIL` 在 `_FS_TINY=0` 时内含 512 B 扇区缓冲，
  *        加下面的 512 B 数据缓冲，一个调用就吃掉 1 KB 栈。
  *        本工程最小任务的栈才 1024 B —— 放栈上必爆。
  *        做成 static 后不占任务栈，代价是这套函数不可重入（自检够用）。
  */
static FIL     s_fil;
static uint8_t s_buf[SD_BUF_SIZE];

/** @brief 根目录遍历用的对象与条目信息 */
static DIR     s_dir;
static FILINFO s_fno;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  把 FatFs 返回码翻成可读原因
  * @note   🔴 全部用英文：串口是 8-bit 透传，中文 UTF-8 多字节在某些终端下
  *         会显示成乱码（实测出现过 "底层[?:e8]冯..." 这种）。
  *         排障日志一律 ASCII，避免歧义。
  */
static const char *sd_fr_str(FRESULT fr)
{
    switch (fr)
    {
    case FR_OK:              return "OK";
    case FR_DISK_ERR:        return "disk I/O error (SPI or card)";
    case FR_INT_ERR:         return "internal error (corrupted object)";
    case FR_NOT_READY:       return "not ready (no card / init failed)";
    case FR_NO_FILE:         return "file not found";
    case FR_NO_PATH:         return "path not found";
    case FR_INVALID_NAME:    return "invalid name (8.3 limit)";
    case FR_DENIED:          return "access denied (write protected)";
    case FR_EXIST:           return "file already exists";
    case FR_INVALID_OBJECT:  return "invalid object";
    case FR_WRITE_PROTECTED: return "write protected";
    case FR_INVALID_DRIVE:   return "invalid drive";
    case FR_NOT_ENABLED:     return "volume not mounted";
    case FR_NO_FILESYSTEM:   return "no FAT filesystem (need format)";
    case FR_MKFS_ABORTED:    return "format aborted";
    case FR_TIMEOUT:         return "timeout";
    case FR_LOCKED:          return "file locked";
    case FR_NOT_ENOUGH_CORE: return "not enough memory";
    case FR_TOO_MANY_OPEN_FILES: return "too many open files";
    case FR_INVALID_PARAMETER:   return "invalid parameter";
    default:                 return "unknown error";
    }
}

/**
  * @brief  遍历根目录并打印，最多 APP_TEST_SD_MAX_LIST 条
  * @retval 实际列出的条目数；失败返回 UINT16_MAX
  */
static uint16_t sd_list_root(void)
{
    FRESULT fr;
    uint16_t n = 0U;

    fr = f_opendir(&s_dir, "/");
    if (fr != FR_OK)
    {
        APP_Printf("[SD] opendir failed: %s (%d)\r\n", sd_fr_str(fr), (int)fr);
        return UINT16_MAX;
    }

    APP_Printf("[SD] --- root dir ---\r\n");

    for (;;)
    {
        fr = f_readdir(&s_dir, &s_fno);

        /* 返回 FR_OK 且 fname[0]==0 表示读完了 */
        if ((fr != FR_OK) || (s_fno.fname[0] == 0U))
        {
            break;
        }

        if (n < APP_TEST_SD_MAX_LIST)
        {
            /* fno.fattrib 的 bit0 是只读，bit4 是目录（AM_DIR） */
            APP_Printf("[SD]  %-12s %8lu B %s\r\n",
                       s_fno.fname,
                       (unsigned long)s_fno.fsize,
                       ((s_fno.fattrib & AM_DIR) != 0U) ? "<DIR>" : "");
            n++;
        }
    }

    (void)f_closedir(&s_dir);
    APP_Printf("[SD] --- end of list ---\r\n");

    return n;
}

/**
  * @brief  写测试文件并回读比对
  * @param  write_ms 输出写耗时
  * @param  read_ms  输出读耗时
  * @retval BSP_OK / BSP_ERR_HAL / BSP_ERR_VERIFY
  */
static BSP_Status_t sd_write_read_verify(uint32_t *write_ms, uint32_t *read_ms)
{
    FRESULT fr;
    UINT    bw = 0U;
    UINT    br = 0U;
    uint32_t t0;
    const UINT len = (UINT)strlen(APP_TEST_SD_TEXT);

    /* ---- 写 ---- */
    fr = f_open(&s_fil, APP_TEST_SD_FILE, FA_CREATE_ALWAYS | FA_WRITE);
    if (fr != FR_OK)
    {
        APP_Printf("[SD] open(write) failed: %s (%d)\r\n", sd_fr_str(fr), (int)fr);
        return BSP_ERR_HAL;
    }

    t0 = HAL_GetTick();

    fr = f_write(&s_fil, APP_TEST_SD_TEXT, len, &bw);

    /* 🔴 必须 f_close：f_write 只是写进 FatFs 的缓冲，
     *    不 close 的话目录项和数据都不落盘，后面重开读会是空文件。 */
    (void)f_close(&s_fil);

    if (write_ms != 0)
    {
        *write_ms = HAL_GetTick() - t0;
    }

    if ((fr != FR_OK) || (bw != len))
    {
        APP_Printf("[SD] write failed: %s (%d), wrote %u/%u\r\n",
                   sd_fr_str(fr), (int)fr, (unsigned)bw, (unsigned)len);
        return BSP_ERR_HAL;
    }

    APP_Printf("[SD] write ok: %u B in %lu ms\r\n",
               (unsigned)bw, (unsigned long)((write_ms != 0) ? *write_ms : 0U));

    /* ---- 读回 ---- */
    fr = f_open(&s_fil, APP_TEST_SD_FILE, FA_READ);
    if (fr != FR_OK)
    {
        APP_Printf("[SD] open(read) failed: %s (%d)\r\n", sd_fr_str(fr), (int)fr);
        return BSP_ERR_HAL;
    }

    t0 = HAL_GetTick();

    fr = f_read(&s_fil, s_buf, len, &br);

    if (read_ms != 0)
    {
        *read_ms = HAL_GetTick() - t0;
    }

    (void)f_close(&s_fil);

    if ((fr != FR_OK) || (br != len))
    {
        APP_Printf("[SD] read failed: %s (%d), read %u/%u\r\n",
                   sd_fr_str(fr), (int)fr, (unsigned)br, (unsigned)len);
        return BSP_ERR_HAL;
    }

    /* ---- 比对 ---- */
    if (memcmp(s_buf, APP_TEST_SD_TEXT, len) != 0)
    {
        APP_Printf("[SD] VERIFY FAILED: content mismatch\r\n");

        /* 只打前 16 字节，够看出是"全 0"还是"内容错位" */
        APP_Printf("[SD]   read : ");
        for (uint32_t i = 0U; (i < 16U) && (i < len); i++)
        {
            APP_Printf("%02X ", s_buf[i]);
        }
        APP_Printf("\r\n[SD]   write: ");
        for (uint32_t i = 0U; (i < 16U) && (i < len); i++)
        {
            APP_Printf("%02X ", (uint8_t)APP_TEST_SD_TEXT[i]);
        }
        APP_Printf("\r\n");

        return BSP_ERR_VERIFY;
    }

    APP_Printf("[SD] verify ok: %u B match\r\n", (unsigned)br);
    return BSP_OK;
}

/* Exported functions --------------------------------------------------------*/

BSP_Status_t App_Test_SDCard_ListOnly(App_Test_SDInfo_t *info)
{
    FRESULT fr;
    uint32_t t0;
    uint32_t blocks = 0U;
    uint16_t bsize = 0U;
    uint16_t entries;

    APP_Printf("\r\n[SD] ==== mount & list ====\r\n");

    if (info != 0)
    {
        (void)memset(info, 0, sizeof(*info));
    }

    /* ---- 挂载（内部会做 SD 卡初始化，10~300ms） ---- */
    t0 = HAL_GetTick();
    fr = f_mount(&USERFatFS, USERPath, 1);
    if (info != 0)
    {
        info->mount_ms = HAL_GetTick() - t0;
    }

    if (fr != FR_OK)
    {
        APP_Printf("[SD] mount failed: %s (%d), %lu ms\r\n",
                   sd_fr_str(fr), (int)fr,
                   (unsigned long)((info != 0) ? info->mount_ms : 0U));

        /* FR_NOT_READY 十有八九是卡没插好或 SPI 速率不对 */
        return (fr == FR_NOT_READY) ? BSP_ERR_TIMEOUT : BSP_ERR_HAL;
    }

    if (info != 0)
    {
        info->fs_type = (uint8_t)USERFatFS.fs_type;
    }

    /* ---- 卡容量（走 BSP 直接问，不经过 FatFs） ---- */
    if (BSP_SD_GetCapacity(&blocks, &bsize) == BSP_OK)
    {
        /* 512B/块 → MB */
        uint32_t mb = (uint32_t)(((uint64_t)blocks * (uint64_t)bsize) / (1024ULL * 1024ULL));

        if (info != 0)
        {
            info->capacity_mb = mb;
        }

        APP_Printf("[SD] capacity: %lu MB (%lu blocks x %u B), fs_type %u\r\n",
                   (unsigned long)mb, (unsigned long)blocks, (unsigned)bsize,
                   (unsigned)((info != 0) ? info->fs_type : 0U));
    }

    /* ---- 列目录。这里才第一次真正读卡上的扇区 ---- */
    entries = sd_list_root();
    if (entries == UINT16_MAX)
    {
        (void)f_mount(NULL, USERPath, 0);
        return BSP_ERR_HAL;
    }

    if (info != 0)
    {
        info->entries = entries;
    }

    (void)f_mount(NULL, USERPath, 0);
    APP_Printf("[SD] ==== done ====\r\n\r\n");

    return BSP_OK;
}

BSP_Status_t App_Test_SDCard_Sample(App_Test_SDInfo_t *info)
{
    BSP_Status_t ret;

    /* 前半段与 ListRoot 完全相同，复用，避免两处各写一份挂载逻辑 */
    ret = App_Test_SDCard_ListOnly(info);
    if (ret != BSP_OK)
    {
        return ret;
    }

    /* ListRoot 结束时已经卸载了，这里重新挂载做读写。
     * 第二次挂载会重新走一遍 SD 初始化 —— 多花几百毫秒，
     * 但能顺便验证"卸载后再次初始化"这条路径也是通的（热插拔会用到）。 */
    APP_Printf("[SD] ==== write / read / verify ====\r\n");

    if (f_mount(&USERFatFS, USERPath, 1) != FR_OK)
    {
        APP_Printf("[SD] remount failed\r\n");
        return BSP_ERR_HAL;
    }

    ret = sd_write_read_verify((info != 0) ? &info->write_ms : 0,
                               (info != 0) ? &info->read_ms  : 0);

    /* 不管成败都删掉测试文件，别在别人卡里留垃圾 */
    if (f_unlink(APP_TEST_SD_FILE) == FR_OK)
    {
        APP_Printf("[SD] cleanup: %s removed\r\n", APP_TEST_SD_FILE);
    }

    (void)f_mount(NULL, USERPath, 0);

    APP_Printf("[SD] ==== %s ====\r\n\r\n", (ret == BSP_OK) ? "PASS" : "FAIL");
    return ret;
}

/* Exported functions ---- 表驱动入口 --------------------------------------- */

/**
  * @brief  SD 卡自检（统一签名，供 app_test_runner 的表调用）
  * @note   明细统计在自检内部已经打到日志里了，这里不往外传 ——
  *         表里的项只需要一个 BSP_Status_t。要拿明细请调
  *         `App_Test_SDCard_Sample(&info)`。
  */
BSP_Status_t App_Test_SDCard(void)
{
    return App_Test_SDCard_Sample(NULL);
}

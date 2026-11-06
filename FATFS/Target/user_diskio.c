/* USER CODE BEGIN Header */
/**
 ******************************************************************************
  * @file    user_diskio.c
  * @brief   This file includes a diskio driver skeleton to be completed by the user.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
 /* USER CODE END Header */

#ifdef USE_OBSOLETE_USER_CODE_SECTION_0
/*
 * Warning: the user section 0 is no more in use (starting from CubeMx version 4.16.0)
 * To be suppressed in the future.
 * Kept to ensure backward compatibility with previous CubeMx versions when
 * migrating projects.
 * User code previously added there should be copied in the new user sections before
 * the section contents can be deleted.
 */
/* USER CODE BEGIN 0 */
/* USER CODE END 0 */
#endif

/* USER CODE BEGIN DECL */

/* Includes ------------------------------------------------------------------*/
#include <string.h>
#include "ff_gen_drv.h"

/**
  * @brief 本工程把 FatFs 的介质层接到 SPI4 上的 TF 卡
  * @note  为什么这里只调用 BSP_SD_*，不直接碰 SPI：
  *        协议在 Components/sd_spi，引脚绑定在 BSP/u429_disco_01/Src/bsp_sd.c，
  *        本文件只做"FatFs 的 diskio 接口 → 板级 SD 接口"的翻译。
  *        换存储介质（比如改成 SPI Flash）只改这一层。
  *
  *        ⚠️ BSP_SD_Init() 内部有 HAL_Delay，**不能在调度器启动前调用**。
  *           FatFs 的 f_mount() 会走到这里，所以 f_mount 必须放在任务里。
  */
#include "bsp_sd.h"

/* Private typedef -----------------------------------------------------------*/
/* Private define ------------------------------------------------------------*/

/**
  * @brief 擦除块大小（扇区数）
  * @note  FatFs 用它在格式化时对齐擦除边界。SD 卡内部擦除单位通常是
  *        8 个 512B 扇区（4KB），但这里必须填**块数**不是字节数。
  *        填 1 也能工作（只是格式化慢一点），填大了写错卡的风险更高，
  *        所以保守取 1。
  */
#define SD_ERASE_BLOCK_SECTORS      1U

/* Private variables ---------------------------------------------------------*/
/* Disk status */
static volatile DSTATUS Stat = STA_NOINIT;

/* USER CODE END DECL */

/* Private function prototypes -----------------------------------------------*/
DSTATUS USER_initialize (BYTE pdrv);
DSTATUS USER_status (BYTE pdrv);
DRESULT USER_read (BYTE pdrv, BYTE *buff, DWORD sector, UINT count);
#if _USE_WRITE == 1
  DRESULT USER_write (BYTE pdrv, const BYTE *buff, DWORD sector, UINT count);
#endif /* _USE_WRITE == 1 */
#if _USE_IOCTL == 1
  DRESULT USER_ioctl (BYTE pdrv, BYTE cmd, void *buff);
#endif /* _USE_IOCTL == 1 */

Diskio_drvTypeDef  USER_Driver =
{
  USER_initialize,
  USER_status,
  USER_read,
#if  _USE_WRITE
  USER_write,
#endif  /* _USE_WRITE == 1 */
#if  _USE_IOCTL == 1
  USER_ioctl,
#endif /* _USE_IOCTL == 1 */
};

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Initializes a Drive
  * @param  pdrv: Physical drive number (0..)
  * @retval DSTATUS: Operation status
  */
DSTATUS USER_initialize (
	BYTE pdrv           /* Physical drive nmuber to identify the drive */
)
{
  /* USER CODE BEGIN INIT */
    if (pdrv != 0U)
    {
        return STA_NOINIT;       /* 本工程只有一块卡，卷号只能是 0 */
    }

    /* 走完整的 SD 初始化（含速率切换）。耗时 10~300ms，视卡而定。
     * 失败时保留 STA_NOINIT，FatFs 的 f_mount 会返回 FR_NOT_READY。 */
    if (BSP_SD_Init() != BSP_OK)
    {
        Stat = STA_NOINIT;
        return Stat;
    }

    Stat = 0;                    /* 清掉 STA_NOINIT */
    return Stat;
  /* USER CODE END INIT */
}

/**
  * @brief  Gets Disk Status
  * @param  pdrv: Physical drive number (0..)
  * @retval DSTATUS: Operation status
  */
DSTATUS USER_status (
	BYTE pdrv       /* Physical drive number to identify the drive */
)
{
  /* USER CODE BEGIN STATUS */
    if (pdrv != 0U)
    {
        return STA_NOINIT;
    }

    /* 已经初始化过就顺手探一下卡还在不在。拔卡后 FatFs 会收到
     * STA_NODISK，后续操作返回 FR_NOT_READY，而不是傻等超时。 */
    if ((Stat & STA_NOINIT) == 0U)
    {
        if (BSP_SD_IsReady() == 0U)
        {
            Stat |= STA_NODISK;
        }
        else
        {
            Stat &= (DSTATUS)~STA_NODISK;
        }
    }

    return Stat;
  /* USER CODE END STATUS */
}

/**
  * @brief  Reads Sector(s)
  * @param  pdrv: Physical drive number (0..)
  * @param  *buff: Data buffer to store read data
  * @param  sector: Sector address (LBA)
  * @param  count: Number of sectors to read (1..128)
  * @retval DRESULT: Operation result
  */
DRESULT USER_read (
	BYTE pdrv,      /* Physical drive nmuber to identify the drive */
	BYTE *buff,     /* Data buffer to store read data */
	DWORD sector,   /* Sector address in LBA */
	UINT count      /* Number of sectors to read */
)
{
  /* USER CODE BEGIN READ */
    if ((pdrv != 0U) || (buff == 0) || (count == 0U))
    {
        return RES_PARERR;
    }

    switch (BSP_SD_ReadBlocks((uint8_t *)buff, (uint32_t)sector, (uint32_t)count))
    {
    case BSP_OK:
        return RES_OK;
    case BSP_ERR_NOT_INIT:
        return RES_NOTRDY;
    default:
        return RES_ERROR;
    }
  /* USER CODE END READ */
}

/**
  * @brief  Writes Sector(s)
  * @param  pdrv: Physical drive number (0..)
  * @param  *buff: Data to be written
  * @param  sector: Sector address (LBA)
  * @param  count: Number of sectors to write (1..128)
  * @retval DRESULT: Operation result
  */
#if _USE_WRITE == 1
DRESULT USER_write (
	BYTE pdrv,          /* Physical drive nmuber to identify the drive */
	const BYTE *buff,   /* Data to be written */
	DWORD sector,       /* Sector address in LBA */
	UINT count          /* Number of sectors to write */
)
{
  /* USER CODE BEGIN WRITE */
  /* USER CODE HERE */
    if ((pdrv != 0U) || (buff == 0) || (count == 0U))
    {
        return RES_PARERR;
    }

    switch (BSP_SD_WriteBlocks((const uint8_t *)buff, (uint32_t)sector, (uint32_t)count))
    {
    case BSP_OK:
        return RES_OK;
    case BSP_ERR_NOT_INIT:
        return RES_NOTRDY;
    default:
        return RES_ERROR;
    }
  /* USER CODE END WRITE */
}
#endif /* _USE_WRITE == 1 */

/**
  * @brief  I/O control operation
  * @param  pdrv: Physical drive number (0..)
  * @param  cmd: Control code
  * @param  *buff: Buffer to send/receive control data
  * @retval DRESULT: Operation result
  */
#if _USE_IOCTL == 1
DRESULT USER_ioctl (
	BYTE pdrv,      /* Physical drive nmuber (0..) */
	BYTE cmd,       /* Control code */
	void *buff      /* Buffer to send/receive control data */
)
{
  /* USER CODE BEGIN IOCTL */
    DRESULT res = RES_ERROR;
    uint32_t block_count = 0U;
    uint16_t block_size  = 0U;

    if (pdrv != 0U)
    {
        return RES_PARERR;
    }

    switch (cmd)
    {
    case CTRL_SYNC:
        /* 本驱动没有写缓存，写操作已经落到卡上，直接返回成功 */
        res = RES_OK;
        break;

    case GET_SECTOR_COUNT:
        /* FatFs 用这个确定卷容量。只有拿到真实的块数才能正确识别分区。 */
        if ((buff != 0) && (BSP_SD_GetCapacity(&block_count, &block_size) == BSP_OK))
        {
            *(DWORD *)buff = (DWORD)block_count;
            res = RES_OK;
        }
        break;

    case GET_SECTOR_SIZE:
        /* _MAX_SS = 512，固定值。仍走一次查询是为了将来换 4K 扇区的卡时
         * 这里能自动跟上，不用改两处。 */
        if (buff != 0)
        {
            if (BSP_SD_GetCapacity(&block_count, &block_size) == BSP_OK)
            {
                *(WORD *)buff = (WORD)block_size;
                res = RES_OK;
            }
            else
            {
                *(WORD *)buff = 512U;      /* 查询失败时退回标准值 */
                res = RES_OK;
            }
        }
        break;

    case GET_BLOCK_SIZE:
        /* 擦除块大小，单位是**扇区数**不是字节数 */
        if (buff != 0)
        {
            *(DWORD *)buff = SD_ERASE_BLOCK_SECTORS;
            res = RES_OK;
        }
        break;

    default:
        res = RES_PARERR;
        break;
    }

    return res;
  /* USER CODE END IOCTL */
}
#endif /* _USE_IOCTL == 1 */


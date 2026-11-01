/**
  ******************************************************************************
  * @file    bsp_common.h
  * @brief   BSP 层公共定义：统一的错误码、日志宏、编译期开关。
  ******************************************************************************
  *
  * 【为什么 BSP 要有一套自己的错误码】
  *   HAL 返回 HAL_StatusTypeDef（OK/ERROR/BUSY/TIMEOUT），但它表达不了
  *   "SDRAM 读写校验失败"和"陀螺仪 WHO_AM_I 不对"的区别。
  *   BSP 层自己定义一层，上层就能根据错误码决定是重试还是放弃。
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  ******************************************************************************
  */

#ifndef __BSP_COMMON_H
#define __BSP_COMMON_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include <stdio.h>
#include "main.h"

/* Exported types ------------------------------------------------------------*/

/**
  * @brief  BSP 层统一返回码
  * @note   全为正数（0 表示成功），方便直接当函数返回值用。
  */
typedef enum
{
    BSP_OK              = 0,    /**< 成功 */
    BSP_ERR_PARAM       = 1,    /**< 参数非法（空指针、越界） */
    BSP_ERR_HAL         = 2,    /**< HAL 返回了非 OK */
    BSP_ERR_TIMEOUT     = 3,    /**< 等待就绪超时 */
    BSP_ERR_ID          = 4,    /**< 器件 ID 不匹配（WHO_AM_I 不对） */
    BSP_ERR_VERIFY      = 5,    /**< 读写校验失败（写进去读出来不一样） */
    BSP_ERR_NOT_INIT    = 6,    /**< 未初始化就调用了功能函数 */
} BSP_Status_t;

/* Exported constants --------------------------------------------------------*/

/* BSP 层日志开关。调试时打开，发布时关掉以减少串口压力 */
#ifndef BSP_LOG_ENABLE
#define BSP_LOG_ENABLE      1
#endif

#if BSP_LOG_ENABLE
  #define BSP_LOG(fmt, ...)     printf("[BSP] " fmt "\r\n", ##__VA_ARGS__)
#else
  #define BSP_LOG(fmt, ...)     do { } while (0)
#endif

/** @brief 把 BSP_Status_t 转成可读字符串，日志用 */
const char *BSP_StatusToStr(BSP_Status_t status);

/* Exported macro ------------------------------------------------------------*/

/**
  * @brief  带错误检查的调用。失败时打印并跳到 cleanup。
  * @note   用法：BSP_CHECK(BSP_SDRAM_Init(), "SDRAM init");
  *         需要配合函数内的 `BSP_Status_t ret = BSP_OK;` 和一个 cleanup 标签。
  *         这是 B0 阶段推荐的写法——出错时能立刻知道是哪一步。
  */
#define BSP_CHECK(call, what)                                          \
    do {                                                               \
        ret = (call);                                                  \
        if (ret != BSP_OK) {                                           \
            BSP_LOG("%s failed: %s", (what), BSP_StatusToStr(ret));    \
            goto cleanup;                                              \
        }                                                              \
    } while (0)

/* Exported functions prototypes ---------------------------------------------*/

#ifdef __cplusplus
}
#endif

#endif /* __BSP_COMMON_H */

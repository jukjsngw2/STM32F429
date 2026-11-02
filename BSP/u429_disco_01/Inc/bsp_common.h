/**
  ******************************************************************************
  * @file    bsp_common.h
  * @brief   BSP 层公共定义：统一的错误码、日志宏、编译期开关。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  * 【为什么自建错误码】HAL 的 HAL_StatusTypeDef 表达不了
  *   "SDRAM 校验失败"和"WHO_AM_I 不对"的区别；有了自己的错误码，
  *   上层才能决定是重试还是放弃。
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

/**
  * @brief BSP 层日志开关。调试时打开，发布时关掉以减少串口压力
  */
#ifndef BSP_LOG_ENABLE
#define BSP_LOG_ENABLE      1
#endif

/**
  * @brief BSP 日志输出
  * @note  走 `APP_Printf` 而不是裸 printf —— newlib 的 printf 不可重入，
  *        多个任务同时输出会把格式串互相踩坏（实测踩过，见 app_retarget.h）。
  *
  *        ⚠️ 因此 **BSP_LOG 不能在中断上下文调用**（内部会拿互斥量）。
  *           B0 阶段 BSP 日志都只在初始化或任务里打，没有这个场景。
  */
#if BSP_LOG_ENABLE
  #include "app_retarget.h"
  #define BSP_LOG(fmt, ...)     APP_Printf("[BSP] " fmt "\r\n", ##__VA_ARGS__)
#else
  #define BSP_LOG(fmt, ...)     do { } while (0)
#endif

/** @brief 把 BSP_Status_t 转成可读字符串，日志用 */
const char *BSP_StatusToStr(BSP_Status_t status);

/**
  * @brief  系统时钟快照
  * @note   App 层不再直接问 HAL_RCC_*，启动 banner 打印这一个结构体就够了。
  *         字段都是 Hz。
  */
typedef struct
{
    uint32_t sysclk_hz;     /**< SYSCLK，本板 168 MHz */
    uint32_t hclk_hz;       /**< AHB = HCLK */
    uint32_t pclk1_hz;      /**< APB1（≤42 MHz） */
    uint32_t pclk2_hz;      /**< APB2（≤84 MHz） */
} BSP_ClockInfo_t;

/**
  * @brief  读取当前系统时钟
  * @param  info 输出结构体，不能为 NULL
  * @retval BSP_OK / BSP_ERR_PARAM
  * @note   纯查询，随时可调（含中断上下文）。内部读 HAL_RCC 缓存值，
  *         不触发任何外设访问 —— 时钟被改过（PLL 重配）时调用方需自己知道。
  */
BSP_Status_t BSP_GetClockInfo(BSP_ClockInfo_t *info);

/**
  * @brief 空转延时每毫秒的循环次数
  * @note  168MHz、-O0/-Os 下每次循环约 5~6 个周期，33000 次 ≈ 1ms。
  *        **只有 bsp_common.c 用得到它**，放头文件是为了让系数可见可调 ——
  *        将来换主频（比如 180MHz）只需要改这一处。
  *        如果哪天实测发现延时不符，改这个数字即可，不要去改循环体。
  */
#define BSP_DELAY_SPIN_PER_MS       33000U

/**
  * @brief  毫秒级空转延时 —— 不依赖 tick、不依赖任何中断
  * @param  ms 毫秒数
  * @note   【什么时候必须用它，而不是 HAL_Delay】
  *
  *     这是本工程踩过的坑，务必记住：
  *     只要代码里调用过**任何** FreeRTOS API（xQueueCreateStatic、
  *     xTaskCreate 等），调度器启动前 FreeRTOS 会故意关闭中断，
  *     直到第一个任务开始运行才恢复。窗口内 TIM6（HAL 时基）被屏蔽，
  *     uwTick 不再累加 → HAL_Delay 永久死等，板子卡在那里。
  *
  *     所以这几类场合一律用本函数：
  *       - BSP 初始化里的上电延时（SDRAM 100µs、LCD 复位 120ms）
  *       - BSP_KEY_Init 之后、osKernelStart 之前的所有延时
  *       - 故障停机灯效（时基本身就不可信了）
  *
  *   【精度】
  *     按 168MHz 估算，每次循环约 5~6 个周期，系数 33000 ≈ 1ms。
  *     实际误差 ±30%，只适合"停一下给人看"或"满足芯片手册最小值"，
  *     **不要用来做精确计时**（那是 TIM 或 tick 的事）。
  *
  *   【为什么参数是系数而不是微秒】
  *     只有"等够 X 毫秒"这一种需求，不提供微秒档 —— 微秒级延时应
  *     用 DWT 周期计数器或 TIM，空转做不到准确。
  */
void BSP_DelayMs(uint32_t ms);

/** @brief DWT 周期计数器每微秒的计数，由 BSP_DelayUs() 首次调用时算出 */
#define BSP_DWT_CYCLES_PER_US       (SystemCoreClock / 1000000U)

/**
  * @brief  微秒级空转延时 —— 同样不依赖 tick、不依赖中断
  * @param  us 微秒数
  * @note   【为什么不能用 BSP_DelayMs(0) 或 HAL_Delay 凑】
  *
  *     本项目里唯一需要微秒的地方是"开机自检测一个 200ms"
  *     （app_main.c）。那里偏偏处在 FreeRTOS 已关中断、uwTick 冻住的窗口内，
  *     用 HAL_Delay 会死等（见 BSP_DelayMs 的说明）。
  *
  *     解决靠内核自带的 DWT->CYCCNT —— 它由 CPU 时钟驱动，与中断无关，
  *     是"时基是否可信"这个问题唯一的可靠答案。副作用是它比 HAL_GetTick()
  *     准得多：空转延时按循环次数估算，误差 ±30%；DWT 是 ±0%。
  *
  *   【精度与限制】
  *     - 精度：168MHz 下 1 个计数 = 5.95ns，实际误差来自"进入/退出函数"的
  *       几个周期，微秒级以上可忽略。
  *     - DWT 32 位，168MHz 下 **25.6 秒回绕一次**。本函数只用差值，
  *       单次延时远小于 25.6s，无害；但**不要**拿 CYCCNT 累加做长时计时
  *       （要长时计时请参照 fps_probe.c 的 64 位展开写法）。
  *     - 若调试器把 TRCENA 关掉导致 DWT 不可用，退化为 BSP_DelayMs 近似。
  */
void BSP_DelayUs(uint32_t us);

/**
  * @brief  读一次毫秒计数器（**只读，不等待**）
  * @retval 上电以来的毫秒数；中断被关闭导致 tick 不前进时返回冻结值
  * @note   存在的意义是"探测 tick 到底有没有在走"，不是用来计时的：
  *         调度器启动前调过 FreeRTOS API 后 uwTick 会冻住，此时本函数
  *         返回恒定值 —— 调用方连读两次就能判断时基死活。
  *         ⚠️ 真正需要可靠时间差时用 BSP_DelayUs 或 DWT。
  */
uint32_t BSP_GetTick(void);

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

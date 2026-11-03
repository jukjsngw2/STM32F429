/**
  ******************************************************************************
  * @file    bsp_fault.c
  * @brief   HardFault 现场捕获：解析 CFSR/HFSR，打印出错 PC 与故障类型。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会碰它。
  *
  * 【故障时能不能用 printf】不能，也不该用：
  *   ① newlib 的 vfprintf 有静态缓冲区，故障前若正好在 printf 里崩了，
  *      再进 printf 会二次故障，现场丢失；
  *   ② printf 依赖 _write → BSP_UART1_Send，中间有 "s_ready" 判断和锁，
  *      故障上下文里不可信。
  *   所以这里自己写一个极简的整数转字符串，直接调 HAL_UART_Transmit。
  *
  * 【栈帧为什么在 msp/lr 里】Cortex-M 进异常时会自动把 R0-R3/R12/LR/PC/xPSR
  *   压到"当前正在用的栈"上。崩在中断里用 MSP，崩在线程里用 PSP。
  *   哪个栈由 EXC_RETURN（即 LR）的 bit2 决定：0=MSP，1=PSP。
  *   因此入口必须用汇编把这时的 MSP/LR 原样取出来 —— 一旦进了 C 函数，
  *   编译器随时可能改动它们。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include "bsp_fault.h"
#include "bsp_uart.h"

/* Private define ------------------------------------------------------------*/

/** @brief SCB 寄存器地址（内核外设，不经过外设总线，故障时可读） */
#define SCB_CFSR      (*(volatile uint32_t *)0xE000ED28UL)
#define SCB_HFSR      (*(volatile uint32_t *)0xE000ED2CUL)
#define SCB_MMFAR     (*(volatile uint32_t *)0xE000ED34UL)
#define SCB_BFAR      (*(volatile uint32_t *)0xE000ED38UL)

/** @brief CFSR 的三段字段（拼在一个寄存器里，各 8 位） */
#define CFSR_MMFSR(v)   ((uint8_t)((v) & 0xFFU))
#define CFSR_BFSR(v)    ((uint8_t)(((v) >> 8) & 0xFFU))
#define CFSR_UFSR(v)    ((uint8_t)(((v) >> 16) & 0xFFU))

/** @brief 单次打印缓冲。故障上下文不打算做流式输出，够用即可 */
#define FAULT_BUF_LEN   96U

/* Private variables ---------------------------------------------------------*/

/** @brief 简单的环形缓冲游标，避免每次打印都重新算字符串长度 */
static char     s_buf[FAULT_BUF_LEN];
static uint16_t s_len;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  清空输出缓冲
  * @note   故障上下文的"简洁"体现在这里：不做动态内存，不做格式化，只拼字符。
  */
static void fb_reset(void)
{
    s_len = 0U;
}

/**
  * @brief  往缓冲追加一个字符（满则静默丢弃，绝不越界）
  */
static void fb_putc(char c)
{
    if (s_len < (FAULT_BUF_LEN - 1U))
    {
        s_buf[s_len] = c;
        s_len++;
    }
}

/**
  * @brief  追加一个字符串
  */
static void fb_puts(const char *s)
{
    if (s == NULL)
    {
        return;
    }

    while (*s != '\0')
    {
        fb_putc(*s);
        s++;
    }
}

/**
  * @brief  追加一个 32 位无符号数（十六进制，定宽 8 位）
  * @note   地址和寄存器值必须定宽，否则位数不同时人眼比对极费劲。
  *
  * @note   ⚠️ 本文件只提供十六进制输出，**没有十进制版本**：
  *         故障现场里所有有价值的数值（PC、LR、CFSR、BFAR）都是地址或位域，
  *         看十六进制比看十进制直观得多。少一个函数也少一份故障上下文的代码。
  */
static void fb_puthex(uint32_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    int8_t i;

    fb_puts("0x");
    for (i = 7; i >= 0; i--)
    {
        fb_putc(hex[(v >> (uint8_t)(i * 4)) & 0x0FU]);
    }
}

/**
  * @brief  把缓冲发出去
  * @note   直接调阻塞式 HAL_UART_Transmit（内部 timeout 足够长），
  *         不经过 printf 那一层锁和初始化判断。
  */
static void fb_flush(void)
{
    fb_putc('\r');
    fb_putc('\n');

    (void)BSP_UART1_Send((const uint8_t *)s_buf, (uint32_t)s_len);
    fb_reset();
}

/**
  * @brief  打印一行 "标签: 0xXXXXXXXX"
  */
static void fb_kv_hex(const char *key, uint32_t v)
{
    fb_reset();
    fb_puts(key);
    fb_puthex(v);
    fb_flush();
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  读当前 PSP（Process Stack Pointer）
  * @note   线程模式（FreeRTOS 任务）下用的是 PSP，异常压栈也压到 PSP 指向的位置。
  *         所以崩在任务里时必须读 PSP 而不是 MSP，否则解析出来的是
  *         "进异常那一刻的栈帧"，那里的 R0-R3 是主循环的残值，不是出错现场。
  */
static uint32_t fault_get_psp(void)
{
    uint32_t psp;

    __asm volatile ("MRS %0, psp" : "=r" (psp));
    return psp;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  打印 HardFault 现场
  * @param  msp  异常入口时的 MSP
  * @param  lr   异常入口时的 LR（EXC_RETURN）
  *
  * @note   【栈帧布局】异常压栈顺序固定为 R0,R1,R2,R3,R12,LR,PC,xPSR，
  *         所以从栈顶算起偏移 0/4/8/12/16/20/24/28 字节。
  *
  * @note   🔴 用哪个栈由 EXC_RETURN 的 bit2 决定：
  *         bit2 = 0 → 异常前在用 MSP（主上下文 / 中断里）
  *         bit2 = 1 → 异常前在用 PSP（FreeRTOS 任务里）
  *         选错栈会解析出完全无关的数值，比不打印还误导。
  *
  * @note   ⚠️ 只解析前 7 个字（到 PC），xPSR 只取出来备用不展开 ——
  *         故障定位里最有价值的是 PC 和 CFSR，其余是佐证。
  *
  * @note   🔴 打印完进死循环。不做复位，因为复位会把现场丢掉，而现场
  *         恰恰是这次崩溃唯一的线索。
  */
void BSP_Fault_Handler(uint32_t *msp, uint32_t lr)
{
    uint32_t *frame;
    uint32_t  cfsr;
    uint32_t  hfsr;
    uint32_t  mmfsr;
    uint32_t  bfsr;
    uint32_t  ufsr;

    if ((lr & 0x04U) == 0U)
    {
        frame = msp;                                    /* 崩在 MSP 上 */
    }
    else
    {
        frame = (uint32_t *)fault_get_psp();            /* 崩在 PSP 上（任务里） */
    }

    cfsr = SCB_CFSR;
    hfsr = SCB_HFSR;

    fb_reset();
    fb_puts("\r\n*** HARDFAULT ***");
    fb_flush();
    fb_flush();     /* 多给一个换行，与正常日志拉开距离 */

    fb_reset();
    fb_puts(((lr & 0x04U) == 0U) ? "stack: MSP" : "stack: PSP");
    fb_flush();

    if (frame != NULL)
    {
        fb_kv_hex("PC   : ", frame[6]);
        fb_kv_hex("LR   : ", frame[5]);
        fb_kv_hex("R0   : ", frame[0]);
        fb_kv_hex("R1   : ", frame[1]);
        fb_kv_hex("R2   : ", frame[2]);
        fb_kv_hex("R3   : ", frame[3]);
        fb_kv_hex("R12  : ", frame[4]);
    }

    fb_kv_hex("LR(raw): ", lr);
    fb_kv_hex("CFSR : ", cfsr);
    fb_kv_hex("HFSR : ", hfsr);

    /* ---- CFSR 细分：这是真正能告诉你"为什么崩"的部分 ---- */
    mmfsr = (uint32_t)CFSR_MMFSR(cfsr);
    bfsr  = (uint32_t)CFSR_BFSR(cfsr);
    ufsr  = (uint32_t)CFSR_UFSR(cfsr);

    if (mmfsr != 0U)
    {
        fb_reset();
        fb_puts("MMFSR: ");
        if ((mmfsr & 0x01U) != 0U) { fb_puts("IACCVIOL "); }   /* 取指访问违规 */
        if ((mmfsr & 0x02U) != 0U) { fb_puts("DACCVIOL "); }   /* 数据访问违规 */
        if ((mmfsr & 0x08U) != 0U) { fb_puts("MUNSTKERR "); }  /* 出栈失败 */
        if ((mmfsr & 0x10U) != 0U) { fb_puts("MSTKERR "); }    /* 入栈失败 */
        if ((mmfsr & 0x80U) != 0U) { fb_puts("MMARVALID "); }  /* MMFAR 有效 */
        fb_flush();

        if ((mmfsr & 0x80U) != 0U)
        {
            fb_kv_hex("MMFAR: ", SCB_MMFAR);
        }
    }

    if (bfsr != 0U)
    {
        fb_reset();
        fb_puts("BFSR : ");
        if ((bfsr & 0x01U) != 0U) { fb_puts("IBUSERR "); }     /* 取指总线错 */
        if ((bfsr & 0x02U) != 0U) { fb_puts("PRECISERR "); }   /* 精确数据总线错 */
        if ((bfsr & 0x04U) != 0U) { fb_puts("IMPRECISERR "); } /* 不精确（写缓冲） */
        if ((bfsr & 0x08U) != 0U) { fb_puts("UNSTKERR "); }    /* 出栈总线错 */
        if ((bfsr & 0x10U) != 0U) { fb_puts("STKERR "); }      /* 入栈总线错 */
        if ((bfsr & 0x80U) != 0U) { fb_puts("BFARVALID "); }   /* BFAR 有效 */
        fb_flush();

        if ((bfsr & 0x80U) != 0U)
        {
            fb_kv_hex("BFAR : ", SCB_BFAR);
        }
    }

    if (ufsr != 0U)
    {
        fb_reset();
        fb_puts("UFSR : ");
        if ((ufsr & 0x01U) != 0U) { fb_puts("UNDEFINSTR "); }  /* 未定义指令 */
        if ((ufsr & 0x02U) != 0U) { fb_puts("INVSTATE "); }    /* 非法状态（如跳进非 Thumb） */
        if ((ufsr & 0x04U) != 0U) { fb_puts("INVPC "); }       /* 非法 PC */
        if ((ufsr & 0x08U) != 0U) { fb_puts("NOCP "); }        /* 协处理器不可用（多为 FPU 未开） */
        if ((ufsr & 0x10U) != 0U) { fb_puts("UNALIGNED "); }   /* 非对齐访问 */
        if ((ufsr & 0x20U) != 0U) { fb_puts("DIVBYZERO "); }   /* 除零 */
        fb_flush();
    }

    fb_reset();
    fb_puts("--- halted, reset to reboot ---");
    fb_flush();

    /* 停在死循环里。心跳 LED 会一起停，肉眼可见。 */
    for (;;)
    {
    }
}

/************************ (C) COPYRIGHT *****END OF FILE****/

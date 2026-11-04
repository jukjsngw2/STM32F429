/**
  ******************************************************************************
  * @file    bsp_lcd.h
  * @brief   板载 ILI9341 LCD（240×320）板级接口，基于 LTDC + DMA2D。
  ******************************************************************************
  *
  * @attention 本文件属于 BSP 层，CubeMX 不会重新生成它。
  *
  * 【关键参数】240×320 RGB565（一帧 153,600 B），LTDC 直驱 + SPI5 传命令
  *             （PF7/8/9，CS=PC2，D/C=PD13，RST=PD12），帧存在 SDRAM 0xD0000000。
  *
  * 【分层职责】BSP 只做"把内存里的像素送到屏上"这类硬件搬运。
  *            字形渲染/字体/抗锯齿属内容生成，归 LVGL。BSP 里塞点阵字库，
  *            等 LVGL 接进来就变成两套并存的烂摊子。
  *
  * 【为什么用 RGB565 而非官方 ARGB8888】官方一帧 300KB、双缓冲 600KB，
  *            本板 SRAM 只有 256KB 必须全放 SDRAM。RGB565 省一半空间和带宽，
  *            而 ILI9341 本身只有 18bit 色深，观感差异很小。
  ******************************************************************************
  */

#ifndef __BSP_LCD_H
#define __BSP_LCD_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/** @brief 屏幕宽高（像素） */
#define BSP_LCD_WIDTH               240U
#define BSP_LCD_HEIGHT              320U

/** @brief 一帧字节数（RGB565 = 2 字节/像素）= 153600 = 0x25800 */
#define BSP_LCD_FRAME_BYTES         (BSP_LCD_WIDTH * BSP_LCD_HEIGHT * 2U)

/**
  * @brief 帧缓冲起始地址必须 32 字节对齐
  * @note  DMA2D 和 LTDC 内部都按 32 字节突发访问 SDRAM，不对齐会让每次突发
  *        跨越两个行边界，带宽直接掉一半。
  *        BSP_LCD_FRAME_BYTES = 0x25800 是 32 的整数倍，连续排布天然对齐。
  */
#define BSP_LCD_FB_ALIGN            32U

/* -------- ILI9341 控制引脚（与 STM32F429.ioc 一致，勿手改）---------------- */
#define BSP_LCD_NCS_PORT            GPIOC   /**< 片选，低有效 */
#define BSP_LCD_NCS_PIN             GPIO_PIN_2

#define BSP_LCD_DC_PORT             GPIOD   /**< 数据/命令选择：0=命令 1=数据 */
#define BSP_LCD_DC_PIN              GPIO_PIN_13

#define BSP_LCD_RST_PORT            GPIOD   /**< 硬件复位，低有效 */
#define BSP_LCD_RST_PIN             GPIO_PIN_12

/** @brief SPI 传输超时（ms）。一条命令最多 2 字节，1ms 已经非常宽松 */
#define BSP_LCD_SPI_TIMEOUT_MS      10U

/* Exported types ------------------------------------------------------------*/

/** @brief 常用颜色（RGB565，位布局 RRRRR GGGGGG BBBBB） */
#define BSP_COLOR_BLACK             0x0000U
#define BSP_COLOR_WHITE             0xFFFFU
#define BSP_COLOR_RED               0xF800U
#define BSP_COLOR_GREEN             0x07E0U
#define BSP_COLOR_BLUE              0x001FU
#define BSP_COLOR_YELLOW            0xFFE0U
#define BSP_COLOR_CYAN              0x07FFU
#define BSP_COLOR_MAGENTA           0xF81FU
#define BSP_COLOR_GRAY              0x8410U
#define BSP_COLOR_ORANGE            0xFD20U

/** @brief RGB888 → RGB565 打包。放宏里方便编译期算常量 */
#define BSP_RGB565(r, g, b)         ((uint16_t)((((r) & 0xF8U) << 8) | \
                                                (((g) & 0xFCU) << 3) | \
                                                (((b) & 0xF8U) >> 3)))

/** @brief 帧缓冲描述（为双缓冲/三缓冲预留，加缓冲只需多划一块） */
typedef struct
{
    uint32_t addr;      /**< 帧存起始地址（必须 32 字节对齐） */
    uint32_t size;      /**< 字节数 */
} BSP_LCD_FrameBuf_t;

/** @brief 绘制上下文（预留：避免将来加局部刷新时改动所有绘制函数签名） */
typedef struct
{
    uint16_t x0;        /**< 左上角 X */
    uint16_t y0;        /**< 左上角 Y */
    uint16_t x1;        /**< 右下角 X（不含） */
    uint16_t y1;        /**< 右下角 Y（不含） */
} BSP_LCD_Area_t;

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  初始化 LCD：SPI5 上电序列 + 打开 LTDC 图层
  * @note   ⚠️ 前提：SDRAM 必须已初始化。LTDC 一使能就从 0xD0000000 取数，
  *         SDRAM 没好会直接 BusFault。
  */
BSP_Status_t BSP_LCD_Init(void);

/** @brief  用单色填满整屏（DMA2D 硬件搬运，CPU 零参与） */
BSP_Status_t BSP_LCD_Clear(uint16_t color);

/**
  * @brief  填充矩形区域（越界自动裁剪到屏内，不报错，上层不用自己算边界）
  */
BSP_Status_t BSP_LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                              uint16_t color);

/**
  * @brief  在**指定**帧缓冲上填充矩形（双缓冲的后台缓冲、离屏缓冲用）
  * @param  fb_addr 目标帧存起始地址，必须在 SDRAM 内且 32 字节对齐
  * @note   ⚠️ 与 BSP_LCD_FillRect() 的两点差别，都是故意的：
  *           ① 不检查 s_lcd_ready —— 离屏缓冲与屏幕是否初始化无关；
  *           ② 不裁剪 —— 调用者要自己保证区域在屏内。
  *         给 fps_probe 测双缓冲用；P1 的离屏渲染也会需要它。
  */
BSP_Status_t BSP_LCD_FillRectTo(uint32_t fb_addr, uint16_t x, uint16_t y,
                                uint16_t w, uint16_t h, uint16_t color);

/**
  * @brief  把一块 RGB565 像素数据搬到**指定**帧缓冲的矩形区域（DMA2D M2M）
  * @param  fb_addr 目标帧存起始地址
  * @param  src     源像素缓冲区首地址（RGB565，行优先，紧密排列无 padding）
  * @param  x,y,w,h 目标矩形（不裁剪，调用者保证在屏内）
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_HAL / BSP_ERR_TIMEOUT
  *
  * @note   🔴 这是 LVGL flush_cb 的唯一落点，也是本文件最容易写错的地方：
  *
  *   ① **M2M 模式，不是 R2M**。R2M 的 pdata 是"颜色值"（每像素都一样），
  *      M2M 的 pdata 是"源地址指针"（每像素不同）。用错模式的结果是：
  *      颜色值被当成指针 → 从地址 0x0000xxxx 取数据 → BusFault 或花屏。
  *
  *   ② **OOR 不是 0**。OOR = Output Offset = 每写完一行要跳过的像素数
  *      = 屏宽 - w。漏设会让图像斜切（第 n 行左移 n×w 个像素）。
  *      实测：240×32 横条 stride=0 vs 24×320 竖条 stride=216，
  *      同样 7680 像素只差 1.20 倍耗时（docs/projects/B0-bsp.md §6.4），
  *      说明 OOR 本身的开销很小，但**漏设就是错位，不是效率问题**。
  *
  *   ③ NLR 高 16 位是列数、低 16 位是行数。写反会只画一个像素或越界。
  *
  *   ④ src 必须是 32 字节对齐才不掉带宽（同 BSP_LCD_FB_ALIGN 的理由）。
  *      LVGL 的 draw buffer 用静态数组 + __attribute__((aligned(32))) 保证。
  *
  * @note   ⚠️ 同步阻塞：内部轮询 DMA2D 直到完成才返回。
  *         240×40 约 131µs，相对 16ms 刷新周期可忽略，不要急着改异步 ——
  *         异步要处理 DMA2D 中断与 LVGL 的 lv_disp_flush_ready 时机，
  *         出错时表现为"偶发花屏"，比同步难查一个数量级。
  */
BSP_Status_t BSP_LCD_CopyTo(uint32_t fb_addr, const void *src,
                            uint16_t x, uint16_t y, uint16_t w, uint16_t h);

/**
  * @brief  取当前 LTDC 正在扫描的帧缓冲地址
  * @retval SDRAM 内的地址；LCD 未初始化返回 0
  * @note   单缓冲下恒等于 BSP_SDRAM_FB0_ADDR。
  *         LVGL 的 flush_cb 用它决定"往哪块写"，将来做双缓冲切换时
  *         只需在这里返回后台缓冲，调用方不用改。
  */
uint32_t BSP_LCD_GetActiveFramebuffer(void);


/** @brief  以 (cx,cy) 为中心画实心方块（触点标记、校准角标用） */
BSP_Status_t BSP_LCD_FillSquare(uint16_t cx, uint16_t cy, uint16_t size,
                                uint16_t color);

/** @brief  画单个像素（CPU 直写，DMA2D 启动开销比写一个点还大） */
BSP_Status_t BSP_LCD_DrawPixel(uint16_t x, uint16_t y, uint16_t color);

/** @brief  取帧缓冲指针，供 LVGL 等需要自己写像素的模块用；未初始化返回 NULL */
uint16_t *BSP_LCD_GetFrameBuffer(void);

/**
  * @brief  把带色键的 RGB565 图片叠到当前帧缓冲（色键像素不覆盖原内容）
  * @param  x,y    左上角坐标
  * @param  w,h    图片尺寸（不裁剪，调用者保证在屏内）
  * @param  src    RGB565 像素，行优先紧密排列
  * @param  key    代表"透明"的 RGB565 值，源图该颜色的像素会被跳过
  * @retval BSP_OK / BSP_ERR_PARAM / BSP_ERR_NOT_INIT / BSP_ERR_HAL / BSP_ERR_TIMEOUT
  *
  * @note   🔴 走 DMA2D 的 M2M_BLEND + Color Mode（色键），**不是**软抠。
  *         RGB565 没有 alpha 通道，所以透明只能用"某个颜色值代表透明"实现，
  *         取模时要把被抠掉的区域填一个画面里绝不会出现的颜色。
  *
  * @note   ⚠️ 与 BSP_LCD_CopyTo 的区别只有一处：相同位置的源像素如果是
  *         key 色，就**保留屏幕原内容**。其他像素行为一样（整块覆盖）。
  */
BSP_Status_t BSP_LCD_BlitColorKey(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                  const void *src, uint16_t key);

/**
  * @brief  画一个 A8 点阵字形（每像素 8 位覆盖度，已自带抗锯齿）
  * @param  x,y    左上角坐标
  * @param  w,h    字框尺寸（不裁剪，调用者保证在屏内）
  * @param  bm     A8 点阵，行优先，w*h 字节
  * @param  color  字色 RGB565
  * @param  cov    整体覆盖度 0..255，0 表示不画。做淡入淡出时用它
  *
  * @note   🔴 这个函数走 **CPU 直写，不用 DMA2D**，是故意的：
  *         16px 汉字只有 256 像素，DMA2D 的配置+轮询开销（几十 µs）
  *         比循环本身还大。小面积搬运 DMA2D 反而更慢。
  *         判据：< 约 2KB 的块用 CPU，更大的才值得上 DMA2D。
  */
BSP_Status_t BSP_LCD_DrawGlyphA8(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                 const uint8_t *bm, uint16_t color, uint8_t cov);

/** @brief  返回屏幕宽度（像素）。写成函数而非宏，将来换屏上层代码不用改 */
uint16_t BSP_LCD_GetWidth(void);

/** @brief  返回屏幕高度（像素） */
uint16_t BSP_LCD_GetHeight(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_LCD_H */

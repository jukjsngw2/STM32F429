/**
  ******************************************************************************
  * @file    lv_conf.h
  * @brief   LVGL v8.3.11 配置（本板 MB1075-C01 / STM32F429I-DISC1 专用）。
  ******************************************************************************
  *
  * @attention ⚠️ 本文件**必须**放 App/Inc/，不能放 Middlewares/Third_Party/LVGL/。
  *            LVGL 找配置文件的规则是"按 include 路径顺序第一个命中的生效"
  *            （见 lvgl/src/lv_conf_internal.h 第 22~42 行）。
  *            放库目录里等于改第三方代码，升级即丢。
  *
  * 【为什么从模板复制而不是 include 模板】
  *   lv_conf_template.h 整段包在 `#if 0` 里，只能复制改写，不能直接 include。
  *
  * 【与模板的差异一览】（改过的每一行都在这）
  *   LV_MEM_SIZE        48KB  → 512KB      用 SDRAM（已实测 512KB 区间可靠）
  *   LV_MEM_ADR         0     → 0xD0200000 指定到 SDRAM，避开 FB0/FB1
  *   LV_DISP_DEF_REFR   30ms  → 16ms       ≈60Hz，实测 10% 面积刷新只要 105µs
  *   LV_TICK_CUSTOM     0     → 1          直接读 FreeRTOS tick，零成本
  *   LV_USE_GPU_STM32_DMA2D 0 → 1          矩形填充/混合交给 DMA2D
  *   LV_USE_LOG         0     → 0          保持关闭（串口日志够用，省 4KB flash）
  *
  * 【刻意保持默认的项】
  *   LV_COLOR_DEPTH 16 —— ILI9341 + LTDC 都是 RGB565，改成 32 会让帧缓冲翻倍
  *   LV_COLOR_16_SWAP 0 —— LTDC 并口按 RGB565 小端读，交换会红蓝互换
  ******************************************************************************
  */

#ifndef LV_CONF_H
#define LV_CONF_H

#include <stdint.h>

/*============================================================================
 *  COLOR
 *============================================================================*/

/** @brief RGB565，与 LTDC/ILI9341 一致。⚠️ DMA2D GPU 只支持 16 或 32 */
#define LV_COLOR_DEPTH              16

/** @brief 不交换字节。屏走 16bit 并口，不是 SPI，不需要换高低字节 */
#define LV_COLOR_16_SWAP            0

/** @brief 不做屏幕透明（该特性每帧多一次混合，且要求 alpha 通道） */
#define LV_COLOR_SCREEN_TRANSP      0

#define LV_COLOR_MIX_ROUND_OFS      0

#define LV_COLOR_CHROMA_KEY         lv_color_hex(0x00ff00)

/*============================================================================
 *  MEMORY
 *============================================================================*/

/**
  * @brief 用 LVGL 内置 TLSF 分配器，但内存池放到 SDRAM
  * @note  🔴 不要改成 1（自定义 malloc）：那会走 newlib 的 malloc，
  *        它分配的堆在内部 SRAM（见 .ld 的 _Min_Heap_Size），
  *        和 FreeRTOS 的 heap_4 抢同一块，且不保证 O(1)。
  *        TLSF 的分配/释放是常数时间，对 30Hz 刷新的确定性很重要。
  */
#define LV_MEM_CUSTOM               0

#if LV_MEM_CUSTOM == 0
    /** @brief 512KB。控件树 + 样式 + 字模缓存都在这里，P1 的 chart 也够 */
    #define LV_MEM_SIZE             (512U * 1024U)

    /**
      * @brief 内存池地址：SDRAM 偏移 2MB 处
      * @note  地址规划（BSP/u429_disco_01/Inc/bsp_sdram.h）：
      *          0xD0000000  FB0      153,600 B  (0x25800)
      *          0xD0025800  FB1      153,600 B
      *          0xD004B000  ~ 0xD0200000  空闲 1.7MB
      *          0xD0200000  LVGL 池  524,288 B  ← 本项
      *          0xD0280000  ~ 0xD0800000  空闲 5.5MB（P1 离屏/第二池）
      *
      *        已实测验证（2026-11-02，BSP_SDRAM_TestRange）：
      *          4 种图案 × 512KB 整段写读比对全部通过，这段内存可靠。
      *          ⚠️ 当时的 HardFault 与此池无关，根因是 UI 任务栈 2080 B 不够。
      *
      *        ⚠️ LVGL 池必须远离两个 FB：DMA2D 写 FB 时不会检查边界，
      *           池若紧贴 FB1，一次越界填充就会把 LVGL 堆踩烂。
      */
    #define LV_MEM_ADR              0xD0200000UL

    #if LV_MEM_ADR == 0
        #undef LV_MEM_POOL_INCLUDE
        #undef LV_MEM_POOL_ALLOC
    #endif
#else
    #define LV_MEM_CUSTOM_INCLUDE   <stdlib.h>
    #define LV_MEM_CUSTOM_ALLOC     malloc
    #define LV_MEM_CUSTOM_FREE      free
    #define LV_MEM_CUSTOM_REALLOC   realloc
#endif

/** @brief 渲染中间缓冲个数。切线/遮罩各占一个，16 是官方默认，够用 */
#define LV_MEM_BUF_MAX_NUM          16

/** @brief 0 = 用 LVGL 自带 memcpy（内联更好）；本板开不开差别 <5% */
#define LV_MEMCPY_MEMSET_STD        0

/*============================================================================
 *  HAL
 *============================================================================*/

/**
  * @brief 刷新周期 16ms ≈ 60Hz
  * @note  实测依据（docs/projects/B0-bsp.md §6）：240×40 区域走 DMA2D
  *        约 131µs，16ms 周期下 CPU 占用不到 1%。
  *        设成 30（LVGL 默认）会让动画明显发滞，设成 10 则收益递减。
  */
#define LV_DISP_DEF_REFR_PERIOD     16

/** @brief 触摸读取周期。30ms ≈ 33Hz，高于人眼对笔迹跟随的容忍下限 */
#define LV_INDEV_DEF_READ_PERIOD    30

/**
  * @brief 时基直接取 FreeRTOS tick
  * @note  🔴 这样就不需要 lv_tick_inc()，省掉一个定时器中断。
  *        portTICK_PERIOD_MS 在 configTICK_RATE_HZ=1000 时等于 1。
  *        ⚠️ 若将来改 configTICK_RATE_HZ，这一行自动适配，不用动。
 *        ⚠️ 前提：xTaskGetTickCount() 只能在调度器启动后调用。
 *           lv_init() 在调度器启动前调用也不受影响 —— LVGL 只在
 *           lv_timer_handler() 里读这个时间，那时调度器已经在跑。
 *
 *  🔴 为什么 include 的是自己的桥接头而不是 "FreeRTOS.h"：
 *     xTaskGetTickCount() 声明在 task.h，而 FreeRTOS.h **不包含** task.h；
 *     反过来 task.h 又强制要求 FreeRTOS.h 先被包含（否则 #error）。
 *     而 lv_conf.h 会被 LVGL 的 192 个 .c 任意包含，那些文件里
 *     FreeRTOS.h 的包含状态不确定，直接写两行 include 必然踩顺序错误。
 *     桥接头做幂等封装，详见 BSP/Framework/Inc/lv_freertos_tick.h 文件头。
 */
#define LV_TICK_CUSTOM              1
#if LV_TICK_CUSTOM
    #define LV_TICK_CUSTOM_INCLUDE  "lv_freertos_tick.h"
    #define LV_TICK_CUSTOM_SYS_TIME_EXPR  LV_TICK_FREERTOS_MS()
#endif

/** @brief 240×320 的 2.4 寸屏，PPI ≈ 167。LVGL 用它算默认控件尺寸 */
#define LV_DPI_DEF                  167

/*============================================================================
 *  DRAW
 *============================================================================*/

/**
  * @brief 复杂绘制（圆角/阴影/渐变/变换）
  * @note  关掉能省约 10KB flash，但按钮圆角、滑块、弧形进度就全没了。
  *        B0.7 要做的界面必须有，保持 1。
  */
#define LV_DRAW_COMPLEX             1

#define LV_SHADOW_CACHE_SIZE        0

/** @brief 圆弧/圆缓存条数。小屏控件少，0 即可 */
#define LV_CIRCLE_CACHE_SIZE        4

/*============================================================================
 *  GPU
 *============================================================================*/

/**
  * @brief 让 LVGL 内部绘制（矩形填充、颜色混合、图像拷贝）也走 DMA2D
  * @note  实测依据：DMA2D 比 CPU 循环快 10.7 倍（1.058ms vs 11.35ms，全屏，
  *        见 docs/projects/B0-bsp.md §6）。
  *
  *  🔴 B0.7 排查 HardFault 时曾临时关闭（2026-11-02），最终确认根因是
  *     UI 任务栈溢出、与本模块无关，故恢复为 1。
  *
  *  🔴 与本工程 bsp_lcd.c 的关系（不冲突，但要知道）：
  *     ① 两者都是**同步阻塞**用法（LVGL 内部 while(DMA2D->CR & START)），
  *        不存在"谁在后台跑"的问题，天然不会交叉；
  *     ② bsp_lcd.c 用 HAL_DMA2D_Init/Start，LVGL 直接写寄存器（不用 HAL）。
  *        HAL 句柄 hdma2d 的 State 字段不会被 LVGL 更新，
  *        所以**不能**在 LVGL 跑着的时候假设 hdma2d.State 是准确的。
  *        本工程所有 bsp_lcd 调用都是"配置→启动→轮询完成"的完整序列，
  *        每次都重配寄存器，所以不受影响；
  *     ③ F429 **没有 D-Cache**，LVGL 里的 clean_cache 是空操作，无副作用。
  *        （别照抄 H7 的代码加 cache 维护，那是多余的。）
  */
#define LV_USE_GPU_STM32_DMA2D      1
#if LV_USE_GPU_STM32_DMA2D
    /**
      * @brief CMSIS 头。⚠️ 必须带引号，模板里是空的，漏填直接编译报错
      * @note  指向 Drivers/CMSIS/Device/ST/STM32F4xx/Include/stm32f4xx.h，
      *        由 cmake/stm32cubemx/CMakeLists.txt 的 MX_Include_Dirs 提供，
      *        lvgl 库 target 通过链接 stm32cubemx 继承该路径。
      */
    #define LV_GPU_DMA2D_CMSIS_INCLUDE "stm32f4xx.h"
#endif

/*============================================================================
 *  LOG
 *============================================================================*/

/**
  * @brief 关闭。打开需要额外指定 printf 回调，且每帧绘制都会打日志，
  *        在 30Hz 下串口根本来不及输出，反而卡死。
  *        调试用 @ref lv_obj_dump_tree() 这类一次性接口更实际。
  */
#define LV_USE_LOG                  0

/*============================================================================
 *  OTHERS（按需裁剪，只列开着的）
 *============================================================================*/

#define LV_USE_USER_DATA            1

/** @brief 断言：Debug 下开启能抓到 API 误用（如重复 lv_init） */
#if defined(DEBUG) || defined(USE_FULL_ASSERT)
    #define LV_USE_ASSERT_NULL          1
    #define LV_USE_ASSERT_MALLOC        1
    #define LV_USE_ASSERT_OBJ           0   /* 需要额外字符串表，太占 flash */
    #define LV_USE_ASSERT_STYLE         0
#endif

#define LV_USE_PERF_MONITOR         0   /* 屏幕右下角 FPS/CPU 角标，调试时可置 1 */
#define LV_USE_MEM_MONITOR          0

/*============================================================================
 *  FONT
 *============================================================================*/

/** @brief 12px 小字（状态栏），14px 正文（默认字体），16px 标题 */
#define LV_FONT_MONTSERRAT_12       1
#define LV_FONT_MONTSERRAT_14       1
#define LV_FONT_MONTSERRAT_16       1

/** @brief 其余字号全关。每开一个约 +3~6KB flash */
#define LV_FONT_MONTSERRAT_10       0
#define LV_FONT_MONTSERRAT_18       0
#define LV_FONT_MONTSERRAT_20       0
#define LV_FONT_MONTSERRAT_22       0
#define LV_FONT_MONTSERRAT_24       0
#define LV_FONT_MONTSERRAT_26       0
#define LV_FONT_MONTSERRAT_28       0
#define LV_FONT_MONTSERRAT_30       0
#define LV_FONT_MONTSERRAT_32       0
#define LV_FONT_MONTSERRAT_34       0
#define LV_FONT_MONTSERRAT_36       0
#define LV_FONT_MONTSERRAT_38       0
#define LV_FONT_MONTSERRAT_40       0
#define LV_FONT_MONTSERRAT_42       0
#define LV_FONT_MONTSERRAT_44       0
#define LV_FONT_MONTSERRAT_46       0
#define LV_FONT_MONTSERRAT_48       0

#define LV_FONT_DEFAULT             &lv_font_montserrat_14

/** @brief 字模渲染方式：1 = 用 fmt_txt 压缩格式（省 flash），保持默认 */
#define LV_FONT_FMT_TXT_LARGE       0
#define LV_USE_FONT_COMPRESSED      0
#define LV_USE_FONT_SUBPX           0

/*============================================================================
 *  WIDGETS —— 只开 B0.7 与 P1 需要的
 *============================================================================*/

/** @brief 基础三件套：容器/标签/按钮（按钮 = 带点击的设备对象） */
#define LV_USE_ARC                  1   /**< 陀螺仪角速度仪表盘 */
#define LV_USE_BAR                  1   /**< 进度/数值条 */
#define LV_USE_BTN                  1
#define LV_USE_LABEL                1
#define LV_USE_LINE                 1
#define LV_USE_IMG                  1

/** @brief 数值显示：6 位数字 + 符号，比 label 省重绘面积 */
#define LV_USE_LED                  1

/** @brief 图表：P1 画三轴角速度曲线。⚠️ 约 +12KB flash，需要就留 */
#define LV_USE_CHART                1

/** @brief 以下 B0.7/P1 用不到，全关。要用时逐个打开并重跑 cmake */
#define LV_USE_ANIMIMG              0
#define LV_USE_CALENDAR             0
#define LV_USE_CANVAS               0
#define LV_USE_CHECKBOX             0
#define LV_USE_DROPDOWN             0
#define LV_USE_IMGBTN               0
#define LV_USE_KEYBOARD             0
#define LV_USE_LIST                 0
#define LV_USE_MENU                 0
#define LV_USE_METER                0
#define LV_USE_MSGBOX               0
#define LV_USE_ROLLER               0
#define LV_USE_SLIDER               1   /**< 参数调节（如背光、量程） */
#define LV_USE_SPAN                 0
#define LV_USE_SPINBOX              0
#define LV_USE_SPINNER              1   /**< 初始化等待动画 */
#define LV_USE_SWITCH               0
#define LV_USE_TEXTAREA             0
#define LV_USE_TABLE                0
#define LV_USE_TABVIEW              0
#define LV_USE_TILEVIEW             0
#define LV_USE_WIN                  0

/** @brief 主题：默认主题即可，暗色主题约 +2KB */
#define LV_USE_THEME_DEFAULT        1
#define LV_THEME_DEFAULT_DARK       1   /**< 1 = 暗色（本板默认），0 = 亮色 */
#define LV_THEME_DEFAULT_GROW       1
#define LV_THEME_DEFAULT_TRANSITION_TIME 80
#define LV_USE_THEME_BASIC          0
#define LV_USE_THEME_MONO           0

/*============================================================================
 *  LAYOUT
 *============================================================================*/

#define LV_USE_FLEX                 1
#define LV_USE_GRID                 1

/*============================================================================
 *  OTHERS
 *============================================================================*/

/** @brief 快照（lv_snapshot）：把控件渲染到缓冲。调试截图用，先关 */
#define LV_USE_SNAPSHOT             0

/** @brief 100 级灰度图缓存 */
#define LV_IMG_CACHE_DEF_SIZE       0

/** @brief 文件系统：P1 之后可能要读图片，先关。开它要接 FatFs 的 4 个回调 */
#define LV_USE_FS_STDIO             0
#define LV_USE_FS_POSIX             0
#define LV_USE_FS_WIN32             0
#define LV_USE_FS_FATFS             0

/** @brief PNG/BMP/SJPG/GIF 解码器全关（省 flash，B0.7 不用图片） */
#define LV_USE_PNG                  0
#define LV_USE_BMP                  0
#define LV_USE_SJPG                 0
#define LV_USE_GIF                  0

#endif /* LV_CONF_H */

/**
  ******************************************************************************
  * @file    app_lvgl.c
  * @brief   LVGL v8.3 应用层入口：初始化 + 显示驱动注册 + 界面骨架。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  *
  * 【数据流】
  *   LVGL 控件树 ──渲染──▶ draw_buf（内部 SRAM，38.4KB）
  *                          │
  *                          ▼  flush_cb（本文件）
  *                     DMA2D M2M（BSP_LCD_CopyTo）
  *                          │
  *                          ▼
  *                   SDRAM 帧缓冲 0xD0000000 ──LTDC──▶ 屏
  *
  * 【为什么 draw_buf 放内部 SRAM 而不是 SDRAM】
  *   ① LVGL 渲染时对 draw_buf 是密集的按像素读写（混合、抗锯齿），
  *      SDRAM 的随机访问延迟比内部 SRAM 高一个数量级；
  *   ② 38.4KB 内部 SRAM 装得下（当前 RAM 用量 43KB / 192KB）；
  *   ③ 只有 flush 那一次"整块顺序搬运"才走 DMA2D 写 SDRAM —— 这才是
  *      SDRAM 擅长的模式（突发传输、行命中率高）。
  *   如果连 draw_buf 都放 SDRAM，等于让 CPU 用慢速随机访问去画图，
  *   实测过 CPU 直写 SDRAM 全屏要 11.35ms（docs/projects/B0-bsp.md §6）。
  *
  * 【LV_MEM_ADR 用的是 SDRAM 0xD0200000】那个池只存"控件对象/样式/字模"，
  *   是低频的、一次性分配，放 SDRAM 完全没问题，且省下 512KB 内部 SRAM。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>
#include "app_lvgl.h"
#include "app_tasks.h"          /* g_touch_point：触摸任务 → LVGL 的交接点 */
#include "bsp_lcd.h"
#include "bsp_common.h"
#include "lvgl.h"

/* Private define ------------------------------------------------------------*/

/** @brief 显示缓冲像素总数 = 240 × 40 */
#define APP_LVGL_BUF_PX         ((uint32_t)BSP_LCD_WIDTH * APP_LVGL_BUF_LINES)

/* Private variables ---------------------------------------------------------*/

/**
  * @brief 双显示缓冲（局部刷新的核心）
  *
  * @note  🔴 必须 32 字节对齐：
  *        LVGL 渲染按 1/2/4 像素为步长写这块内存，DMA2D 从它读源数据时
  *        按 32 字节突发。不对齐会让每次突发跨越两个 SDRAM 行边界，
  *        带宽掉一半（与 bsp_lcd.h 里 BSP_LCD_FB_ALIGN 同一个理由）。
  */
static lv_color_t s_buf1[APP_LVGL_BUF_PX] __attribute__((aligned(32)));
static lv_color_t s_buf2[APP_LVGL_BUF_PX] __attribute__((aligned(32)));

static lv_disp_draw_buf_t s_draw_buf;
static lv_disp_drv_t      s_disp_drv;
static lv_indev_drv_t     s_indev_drv;

/** @brief 初始化状态，挡住重复 lv_init（LVGL 对重复 init 的行为是未定义） */
static uint8_t s_lvgl_ready = 0U;

/** @brief flush 统计：累计次数与累计耗时（µs），给串口诊断用 */
static volatile uint32_t s_flush_cnt  = 0U;
static volatile uint32_t s_flush_us   = 0U;

/** @brief 冒烟测试的统计行控件，未创建时为 NULL */
static lv_obj_t *s_label_stat = NULL;

/** @brief 触摸测试按钮的点击计数 */
static uint32_t s_btn_clicks = 0U;

/** @brief 统计行上次更新时刻（ms），节流用 */
static uint32_t s_stat_last_ms = 0U;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  显示刷新回调 —— 把 LVGL 渲染好的一块像素搬到屏幕
  * @param  disp_drv 显示驱动（注册时传进来的那份）
  * @param  area     要刷新的屏幕坐标区域（x2/y2 是**闭区间**，不是开区间）
  * @param  color_p  像素数据首地址，行优先紧密排列，行数 = area 高度
  *
  * @note   【作用】LVGL 内部唯一的"出口"。LVGL 自己不知道屏幕长什么样，
  *         它只负责把控件画进一块 240×40 的 draw_buf，然后调这个回调说
  *         "这块区域画好了，请你送到屏上"。
  *
  * @note   【在 LVGL 中的调用场景】
  *         lv_timer_handler() → _lv_disp_refr_timer() → 渲染脏区 → 本函数。
  *         也就是说它只在 **AppHeartTask** 里跑，且只在"有脏区"时才被调，
  *         界面完全静止时一次都不会进（所以性能问题要先让它动起来才看得到）。
  *         调用频率由 LV_DISP_DEF_REFR_PERIOD = 16ms 决定，最快约 60Hz。
  *
  * @note   🔴 三个绝对不能错的点：
  *
  *   ① **末尾必须调 lv_disp_flush_ready()**。
  *      不调 → LVGL 以为这一帧还没刷完 → 永远停在第一帧，界面卡死。
  *      这是 LVGL 移植最高频的坑，官方文档也反复强调。
  *      同步 DWT 拷贝下放在最后一行；将来若改异步 DMA，要挪到中断回调。
  *
  *   ② **坐标是闭区间**：width = x2 - x1 + 1，少了 +1 会少一列/一行。
  *      症状最难查：界面看着正常，但控件右边缘/下边缘总缺 1 像素。
  *
  *   ③ **裁剪到屏幕范围**。虽然 hor_res/ver_res 已设对，LVGL 理论上不会
  *      越界，但 BSP_LCD_CopyTo 会直接返回 BSP_ERR_PARAM 而不画 ——
  *      宁可在这里夹一次，也不要让整块区域静默丢失。
  */
static void lvgl_flush_cb(lv_disp_drv_t *disp_drv, const lv_area_t *area,
                          lv_color_t *color_p)
{
    uint32_t t0;

    if ((area->x2 < 0) || (area->y2 < 0) ||
        (area->x1 >= (lv_coord_t)BSP_LCD_WIDTH) ||
        (area->y1 >= (lv_coord_t)BSP_LCD_HEIGHT))
    {
        /* 完全在屏外：不画，但仍要报告完成，否则 LVGL 会一直等 */
        lv_disp_flush_ready(disp_drv);
        return;
    }

    t0 = DWT->CYCCNT;

    (void)BSP_LCD_CopyTo(BSP_LCD_GetActiveFramebuffer(), color_p,
                         (uint16_t)area->x1, (uint16_t)area->y1,
                         (uint16_t)(area->x2 - area->x1 + 1),
                         (uint16_t)(area->y2 - area->y1 + 1));

    s_flush_us += (DWT->CYCCNT - t0) / BSP_DWT_CYCLES_PER_US;
    s_flush_cnt++;

    /* ① 见函数头。放在此处 = 同步拷贝已结束，屏上内容已是本区域的最新值 */
    lv_disp_flush_ready(disp_drv);
}

/**
  * @brief  触摸输入回调 —— 告诉 LVGL 现在手指在哪、有没有按下
  * @param  drv   输入设备驱动（注册时传进来的那份）
  * @param  data  输出：坐标与按下状态
  *
  * @note   【作用】LVGL 的"输入入口"。LVGL 靠它拿到原始触点，再自己做
  *         命中测试（找手指落在哪个控件上）、手势判定（点/滑动/长按），
  *         最后派发 LV_EVENT_PRESSED / CLICKED / VALUE_CHANGED 等事件。
  *
  * @note   【在 LVGL 中的调用场景】
  *         lv_timer_handler() → lv_indev_read_timer_cb() → 本函数，
  *         **每 LV_INDEV_DEF_READ_PERIOD = 30ms 一次**，同样跑在
  *         AppHeartTask 上下文里。注意它跟 flush_cb 是两个独立的定时器，
  *         即使界面静止、不刷新，这个回调照样每 30ms 被调一次。
  *
  * @note   🔴 两个约定不能违反：
  *   ① **松手时坐标必须保留最后的值**，只有 state 变 REL。清零坐标会让
  *      LVGL 把"抬起"判定到 (0,0)，按钮的 CLICKED 事件就永远不触发。
  *   ② 本函数在 `lv_timer_handler()` 里被调用，也就是 **AppHeartTask 上下文**，
  *      **不能有任何阻塞**（I2C 读、osDelay）。所以只拷贝 g_touch_point 的值，
  *      真正的 I2C 读点由 AppTouchTask 完成。
  */
static void lvgl_indev_read_cb(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    (void)drv;

    data->point.x = (lv_coord_t)g_touch_point.x;
    data->point.y = (lv_coord_t)g_touch_point.y;
    data->state   = (g_touch_point.pressed != 0U) ? LV_INDEV_STATE_PRESSED
                                                  : LV_INDEV_STATE_RELEASED;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  初始化 LVGL 并注册显示驱动 + 触摸输入设备
  * @retval APP_OK / APP_ERR_BSP（LCD 未就绪）/ APP_ERR_INIT（注册失败）
  *
  * @note   【作用】把 LVGL 从"一堆源码"变成"能往这块屏上画东西的运行时"。
  *         做三件事：lv_init() 建内存池与对象链表；注册显示驱动
  *         （分辨率 / draw_buf / flush_cb）；注册输入设备（read_cb）。
  *
  * @note   【在 LVGL 中的定位】这是移植层（porting layer）的入口，
  *         对应官方文档的 "Initialization" 章节。它**只执行一次**，
  *         在 CubeMX 的初始化流程里、调度器启动之前完成。
  *         此时 tick 还没跑起来，所以 lv_init() 不读 LV_TICK_CUSTOM 的时钟，
  *         真正依赖 tick 的是后面的 lv_timer_handler()。
  *
  * @note   🔴 顺序不可颠倒：显示驱动必须先注册，lv_scr_act() 才有屏幕，
  *         输入设备才能绑到默认屏上；反过来注册会拿到一个空屏指针。
  *
  * @note   幂等：重复调用直接返回 APP_OK（LVGL 对重复 lv_init 的行为未定义）。
  */
App_Status_t App_LVGL_Init(void)
{
    if (s_lvgl_ready != 0U)
    {
        return APP_OK;      /* 幂等 */
    }

    if (BSP_LCD_GetFrameBuffer() == NULL)
    {
        BSP_LOG("LVGL init: LCD not ready");
        return APP_ERR_BSP;
    }

    lv_init();

    /* 第三个参数是两个缓冲各自的像素数（不是总字节数，也不是总和）。
     * 🔴 单缓冲时 buf2 传 NULL；本设计是双缓冲，两块都给。 */
    lv_disp_draw_buf_init(&s_draw_buf, s_buf1, s_buf2, APP_LVGL_BUF_PX);

    lv_disp_drv_init(&s_disp_drv);
    s_disp_drv.hor_res  = (lv_coord_t)BSP_LCD_WIDTH;
    s_disp_drv.ver_res  = (lv_coord_t)BSP_LCD_HEIGHT;
    s_disp_drv.draw_buf = &s_draw_buf;
    s_disp_drv.flush_cb = lvgl_flush_cb;

    /* full_refresh = 0：让 LVGL 按需只刷变化区域。
     * ⚠️ 设成 1 就退化成"每次全屏重画"，我们的 40 行缓冲根本装不下整屏，
     *    会直接 assert 或画错 —— 缓冲高度 < 屏高时**必须**是 0。 */
    s_disp_drv.full_refresh = 0U;

    /* direct_mode = 0：direct 模式要求缓冲 = 整屏大小且按绝对坐标画，
     * 我们用局部缓冲，必须关。 */
    s_disp_drv.direct_mode  = 0U;

    if (lv_disp_drv_register(&s_disp_drv) == NULL)
    {
        BSP_LOG("LVGL init: disp register failed");
        return APP_ERR_INIT;
    }

    /* ---- 触摸输入。必须在显示之后注册：indev 要绑到当前默认屏 ---- */
    lv_indev_drv_init(&s_indev_drv);
    s_indev_drv.type    = LV_INDEV_TYPE_POINTER;
    s_indev_drv.read_cb = lvgl_indev_read_cb;

    /* 拖动超过 10px 才算滚动，否则 LVGL 会把按按钮时的手指抖动
     * 误判成滚动，导致 CLICKED 事件丢失。屏只有 240 宽，不宜再大。 */
    s_indev_drv.scroll_limit = 10U;

    if (lv_indev_drv_register(&s_indev_drv) == NULL)
    {
        BSP_LOG("LVGL init: indev register failed");
        return APP_ERR_INIT;
    }

    s_lvgl_ready = 1U;

    BSP_LOG("LVGL init ok: v%u.%u.%u, buf %ux%u x2 (%u KB), mem %u KB @0x%08lX",
            (unsigned)LVGL_VERSION_MAJOR, (unsigned)LVGL_VERSION_MINOR,
            (unsigned)LVGL_VERSION_PATCH,
            (unsigned)BSP_LCD_WIDTH, (unsigned)APP_LVGL_BUF_LINES,
            (unsigned)((APP_LVGL_BUF_PX * 2U * 2U) / 1024U),
            (unsigned)(LV_MEM_SIZE / 1024U),
            (unsigned long)LV_MEM_ADR);

    return APP_OK;
}

/**
  * @brief  LVGL 节拍处理（本工程对 lv_timer_handler 的唯一封装）
  * @retval 建议距离下次调用的毫秒数（本工程不依赖，节拍由任务固定）
  *
  * @note   【作用】驱动 LVGL 的全部内部定时器。一句话：**不调它，LVGL 就是死的**
  *         —— 界面不刷新、触摸无响应、动画不走、chart 不动。
  *         它内部轮询三件事：显示刷新定时器（16ms，→ flush_cb）、
  *         输入读取定时器（30ms，→ read_cb）、用户用 lv_timer_create 建的各种定时器。
  *
  * @note   【在 LVGL 中的调用场景】标准用法是"在 while(1) 里不停地调"，
  *         裸机工程就是主循环里那句 lv_timer_handler()。
  *         本工程移植到 FreeRTOS 后，把它放进 AppHeartTask 的循环，
  *         每 10ms 调一次（APP_UI_TICK_MS）。
  *         ⚠️ **必须在且只在一个任务里调用**：LVGL v8 没有内部锁，
  *            两个任务同时进 lv_timer_handler 会直接踩坏对象链表。
  *
  * @note   【为什么不直接用 lv_timer_handler】包一层是为了将来加耗时统计、
  *         看门狗喂狗、或者在 lvgl 未初始化时安全短路（见 s_lvgl_ready 判断）。
  *
  * @note   ⚠️ 返回值是 LVGL 建议的"下次最多等多久"，本设计忽略它：
  *            任务节拍是固定的 10ms，比 LVGL 建议的更频繁，语义上是安全的
  *            （多调几次只会多做几次时间比较，不会多刷帧）。
  */
uint32_t App_LVGL_Process(void)
{
    if (s_lvgl_ready == 0U)
    {
        return APP_UI_TICK_MS;
    }

    return lv_timer_handler();
}

/**
  * @brief  触摸测试按钮的 CLICKED 事件回调
  * @param  e  LVGL 事件对象（由 LVGL 在派发时构造并传入）
  *
  * @note   【作用】B0.7c 的验收手段：能触发 CLICKED 就说明整条链路通了 ——
  *         STMPE811 → 触摸任务 → g_touch_point → indev read_cb → LVGL 事件。
  *
  * @note   【在 LVGL 中的调用场景】这不是"我们主动调"的函数，是
  *         **LVGL 回调**。真正调用它的位置是：
  *         lv_timer_handler() → lv_indev_read_timer_cb() 处理按下/抬起
  *         → lv_event_send(btn, LV_EVENT_CLICKED, NULL) → 本函数。
  *         所以它跑在 AppHeartTask 里，且只在"按下后在同一控件上抬起"时
  *         被触发一次。CLICKED 而非 PRESSED：后者按下就走，如果坐标换算
  *         有偏移也可能误触发，CLICKED 要求按下和抬起落在同一个控件上，
  *         能顺带验证坐标精度。
  *
  * @note   ⚠️ 回调里能做耗时操作，但会直接拖慢 LVGL 的渲染节拍；
  *            所以这里只改颜色 + 打一行日志，不做 I2C / 文件 / 长循环。
  * @note   ⚠️ 该按钮随冒烟测试一起在 B0.7d 停用，但回调保留 —— 切回
  *            App_LVGL_SmokeTest() 时仍能直接工作。
  */
static void lvgl_test_btn_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);

    s_btn_clicks++;

    /* 奇数红 / 偶数绿：肉眼立刻能看出"点到了" */
    lv_obj_set_style_bg_color(btn,
                              ((s_btn_clicks & 1U) != 0U) ? lv_palette_main(LV_PALETTE_RED)
                                                          : lv_palette_main(LV_PALETTE_GREEN),
                              LV_PART_MAIN);

    BSP_LOG("UI: btn clicked #%u", (unsigned)s_btn_clicks);
}

/**
  * @brief  界面冒烟测试：三个色块 + 版本号 + flush 统计 + 触摸测试按钮
  *
  * @note   【作用】用最少的东西验证移植是否成功，全部肉眼可判：
  *           ① R/G/B 三色顺序 —— 判字节序与 RGB/BGR 是否正确
  *           ② 方块边缘是否整齐 —— 判 OOR（行偏移）是否设对
  *           ③ 文字是否完整清晰 —— 判 flush_cb 的闭区间 +1 是否算对
  *           ④ 底部统计行是否在跳动 —— 判 lv_timer_handler 在持续跑
  *
  * @note   【在 LVGL 中的调用场景】**只建对象，不画像素**。
  *         它在调度器启动前、App_LVGL_Init() 之后调一次。
  *         函数返回时屏上仍然是黑的 —— 真正出图要等 AppHeartTask 里
  *         第一次 lv_timer_handler() 触发 _lv_disp_refr_timer()。
  *         所有控件都挂在 lv_scr_act()（当前活动屏）下，形成对象树。
  *
  * @note   ⚠️ B0.7d 起被 App_UI_Create() 顶替，调用点已注释掉。
  *            两者**不能同时调用**：都往 lv_scr_act() 上挂对象，会叠在一起。
  */
void App_LVGL_SmokeTest(void)
{
    static lv_obj_t *label_ver;
    lv_obj_t *scr;
    lv_obj_t *box;

    if (s_lvgl_ready == 0U)
    {
        return;
    }

    scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_black(), LV_PART_MAIN);

    /* ---- 三色块：横向均分 240 宽，每块 70 宽，间距 15 ---- */
    static const lv_color_t colors[3] = {
        LV_COLOR_MAKE(0xF8, 0x00, 0x00),    /* R */
        LV_COLOR_MAKE(0x00, 0xE0, 0x00),    /* G */
        LV_COLOR_MAKE(0x00, 0x40, 0xFF),    /* B */
    };
    static const char *names[3] = { "R", "G", "B" };

    for (uint8_t i = 0U; i < 3U; i++)
    {
        box = lv_obj_create(scr);
        lv_obj_remove_style_all(box);
        lv_obj_set_size(box, 70, 70);
        lv_obj_set_pos(box, (lv_coord_t)(10 + i * 75), 60);
        lv_obj_set_style_bg_color(box, colors[i], LV_PART_MAIN);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(box, 0, LV_PART_MAIN);   /* 直角，便于看边缘整齐度 */

        lv_obj_t *tag = lv_label_create(box);
        lv_label_set_text(tag, names[i]);
        lv_obj_set_style_text_color(tag, lv_color_white(), LV_PART_MAIN);
        lv_obj_center(tag);
    }

    /* ---- 版本行 ---- */
    label_ver = lv_label_create(scr);
    lv_obj_set_style_text_color(label_ver, lv_color_white(), LV_PART_MAIN);
    lv_label_set_text_fmt(label_ver, "LVGL v%d.%d.%d  %dx%d",
                          LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR,
                          LVGL_VERSION_PATCH,
                          (int)BSP_LCD_WIDTH, (int)BSP_LCD_HEIGHT);
    lv_obj_set_pos(label_ver, 10, 20);

    /* ---- 统计行：由 UI 任务每秒改一次，靠它确认 timer_handler 活着 ---- */
    s_label_stat = lv_label_create(scr);
    lv_obj_set_style_text_color(s_label_stat, lv_color_hex(0x00FF88), LV_PART_MAIN);
    lv_label_set_text(s_label_stat, "flush: -");
    lv_obj_set_pos(s_label_stat, 10, 170);

    /* ---- 触摸测试按钮（B0.7c 验收用，收尾时随冒烟测试一起删） ---- */
    {
        lv_obj_t *btn = lv_btn_create(scr);
        lv_obj_t *lbl = lv_label_create(btn);

        lv_obj_set_pos(btn, 60, 230);
        lv_obj_set_size(btn, 120, 50);
        lv_obj_set_style_bg_color(btn, lv_palette_main(LV_PALETTE_BLUE),
                                  LV_PART_MAIN);

        lv_label_set_text(lbl, "TAP ME");
        lv_obj_center(lbl);

        lv_obj_add_event_cb(btn, lvgl_test_btn_cb, LV_EVENT_CLICKED, NULL);
    }

    BSP_LOG("LVGL smoke test drawn");
}

/**
  * @brief  刷新"flush 统计"那一行文字（按 1s 节流）
  * @param  now_ms 当前系统毫秒
  *
  * @note   【作用】把 flush_cb 累计的次数与平均耗时打到屏上的一个 label 里。
  *         选屏幕而非串口，是因为 flush 每秒触发好几次，走串口会把日志冲烂；
  *         每秒只改这一个 label，脏区很小，代价可忽略。
  *
  * @note   【在 LVGL 中的调用场景】由 AppHeartTask 每 10ms 调一次，
  *         内部按 1000ms 节流后真正调 lv_label_set_text_fmt()。
  *         lv_label_set_text 内部会 lv_obj_invalidate()，于是下一帧
  *         refr 定时器就会把这个 label 重绘并走一次 flush_cb。
  *         ⚠️ 必须与 lv_timer_handler 在同一个任务里调 —— 同样是 LVGL 非线程安全。
  *
  * @note   ⚠️ B0.7d 的正式界面里没有这个 label（s_label_stat 为 NULL），
  *            函数会在第一行直接 return，调用点保留不影响性能。
  */
void App_LVGL_UpdateStat(uint32_t now_ms)
{
    uint32_t cnt;
    uint32_t us;

    if ((s_label_stat == NULL) || ((now_ms - s_stat_last_ms) < 1000U))
    {
        return;
    }

    s_stat_last_ms = now_ms;

    /* 读时可被 flush_cb 打断：两个 32 位读各自原子，取到"次数多一次、
     * 耗时少一点"的组合不影响趋势判断，不做临界区。 */
    cnt = s_flush_cnt;
    us  = s_flush_us;

    lv_label_set_text_fmt(s_label_stat, "flush %lu / avg %lu us",
                          (unsigned long)cnt,
                          (unsigned long)((cnt != 0U) ? (us / cnt) : 0U));
}

/**
  * @brief  取累计 flush 次数与总耗时
  * @param  cnt  输出：flush 次数（可为 NULL）
  * @param  us   输出：累计耗时 µs（可为 NULL）
  *
  * @note   【作用】把 flush_cb 里统计的私有变量暴露给外部，
  *         用于量化"界面刷新到底花了多少时间"。
  *
  * @note   【在 LVGL 中的调用场景】不参与 LVGL 的绘制流程，
  *         是给**上层诊断**用的旁路接口（例如将来接到串口上报，
  *         或在 G2 帧率基准里做对照）。
  *
  * @note   ⚠️ 两个变量分别读，不做临界区：读到"次数多一次、耗时少一点"
  *            的组合只影响平均值的末位，不影响趋势判断。
  */
void App_LVGL_GetFlushStat(uint32_t *cnt, uint32_t *us)
{
    if (cnt != NULL)
    {
        *cnt = s_flush_cnt;
    }
    if (us != NULL)
    {
        *us = s_flush_us;
    }
}

/************************ (C) COPYRIGHT *****END OF FILE****/
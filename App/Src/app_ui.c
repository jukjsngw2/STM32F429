/**
  ******************************************************************************
  * @file    app_ui.c
  * @brief   B0.7d 陀螺仪界面：三轴数值条 + 三轴曲线（方案 B）。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  *
  * 【为什么选"三轴并列的 bar"而不是 arc 表盘】
  *   ① bar 的指示灯是纯矩形填充，走 DMA2D 的寄存器到内存填充，
  *      三根条刷新只花几十 µs；arc 是描边 + 抗锯齿，每次重画整条弧，
  *      开销高一个量级。
  *   ② 不用追加字库：数值标签用现成的 16px，arc 那种大数字要开
  *      MONTSERRAT_32/34（+6~8KB flash）。
  *   ③ 三个轴等权、同量程，肉眼直接比长短。
  *
  * 【标签约定】全部 ASCII：轴名字母 + 数字 + "dps"。
  *   字体只有 montserrat 12/14/16 三档，没有 ω / °/s 之类的符号，
  *   写 "dps" 是最省事且不会出豆腐块（□）的写法。
  *
  * 【坐标是硬编码的】240×320 屏，不用 flex/grid：
  *   布局固定，flex 每次重排都要算一遍，还会让"哪个元素在哪"无法从
  *   代码一眼读出。硬编码数字配合头部布局表最直观。
  *   （用 SquareLine 拖出坐标后抄进这里，正是它唯一有价值的用法。）
  *
  * 【本文件的函数与 LVGL 调用时机】
  *   App_UI_Create   —— 上电一次，调度器启动前建对象树
  *   App_UI_Update   —— 每 30ms 一次，在 AppHeartTask 里跟着 LVGL 节拍跑
  *   ui_make_card    —— 被 App_UI_Create 调三次（X/Y/Z 各一次）
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>
#include "app_ui.h"
#include "lvgl.h"
#include "bsp_common.h"
#include "bsp_gyro.h"       /* BSP_GYRO_FS_DPS / BSP_GYRO_SENSITIVITY：量程必须同源 */
#include "FreeRTOS.h"       /* xTaskGetTickCount：节流与 LVGL 共用同一时基 */
#include "task.h"

/* Private define ------------------------------------------------------------*/

/** @brief 屏几何 */
#define UI_W                240
#define UI_H                320

/** @brief 三轴卡片的纵向排布：首张 y、卡高、步距 */
#define UI_CARD_Y0          22
#define UI_CARD_H           48
#define UI_CARD_STEP        50
#define UI_CARD_X           8
#define UI_CARD_W           (UI_W - 2 * UI_CARD_X)

/** @brief 卡片内部横条的 y 与高度 */
#define UI_BAR_Y            30
#define UI_BAR_H            8

/** @brief 曲线区原点与高度（144 行 = 3 个整块 draw_buf） */
#define UI_CHART_Y          172
#define UI_CHART_H          144

/**
  * @brief bar 的量程 = 传感器满量程对应的原始 LSB
  * @note  🔴 必须与 bsp_gyro.h 的 BSP_GYRO_FS_DPS / BSP_GYRO_SENSITIVITY 一致。
  *        250 / 0.00875 = 28571。
  *        bar 的 range 是 ±值，中点是 0。
  *        chart 用同一套原始值，纵轴设成 ±(满量程 × 260/250) 留一点余量，
  *        这样两处比例一致，看条和看曲线不会打架。
  */
#define UI_RAW_FULL_SCALE   ((int32_t)((float)BSP_GYRO_FS_DPS / BSP_GYRO_SENSITIVITY))
#define UI_RAW_CHART_RANGE  ((int32_t)((UI_RAW_FULL_SCALE * APP_UI_CHART_RANGE) / BSP_GYRO_FS_DPS))

/** @brief 配色：深底 + 三轴各一色，兼顾对比度与"深色仪表"观感 */
#define UI_COL_X            0x378ADD    /* 蓝 */
#define UI_COL_Y            0x26A69A    /* 青 */
#define UI_COL_Z            0xEF9F27    /* 琥珀 */
#define UI_COL_BG           0x101418
#define UI_COL_CARD         0x1B2229
#define UI_COL_TRACK        0x2A323B
#define UI_COL_TEXT         0xF2F5F8
#define UI_COL_DIM          0x8B949E

/** @brief 轴索引，同时用作数组下标 */
#define UI_AXIS_X           0U
#define UI_AXIS_Y           1U
#define UI_AXIS_Z           2U
#define UI_AXIS_NUM         3U

/* Private variables ---------------------------------------------------------*/

App_GyroSample_t g_gyro_sample = { 0, 0, 0, 0U };

/**
  * @brief 当前前台应用
  * @note  🅿️ 应用化预留。现在恒为 APP_FG_GYRO，且**没有代码**改它。
  *        加 Launcher 后由屏幕切换逻辑写入，AppHeartTask 据此决定是否采样。
  */
App_Foreground_t g_app_foreground = APP_FG_GYRO;

/**
  * @brief 本应用的根屏幕
  * @note  🅿️ 应用化预留的接缝点。
  *        现在为 NULL，表示"就用默认屏"（lv_scr_act()）；
  *        将来加 Launcher 时，在 App_UI_Create 里改成
  *        `s_screen = lv_obj_create(NULL);`（独立屏），其余代码一行不用动。
  */
static lv_obj_t *s_screen = NULL;

/** @brief 三根数值条 + 三个数值标签，下标即轴索引 */
static lv_obj_t *s_bar[UI_AXIS_NUM];
static lv_obj_t *s_val[UI_AXIS_NUM];

/** @brief 标题行 label。单独存起来，因为它是**唯一**在界面建好之后还会变文字的控件 */
static lv_obj_t *s_title = NULL;

/** @brief 曲线对象与它的三条数据序列 */
static lv_obj_t          *s_chart;
static lv_chart_series_t *s_ser[UI_AXIS_NUM];

/** @brief 上次喂 UI 的时刻（ms），节流用 */
static uint32_t s_last_ms = 0U;

/** @brief 建好标志。0 时 App_UI_Update 直接返回，避免空指针 */
static uint8_t s_ui_ready = 0U;

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  取本应用的根屏幕
  * @retval 屏幕对象；LVGL 尚未初始化时返回 NULL
  *
  * @note   【作用】🅿️ 应用化的接缝：外部（Launcher / 屏幕切换逻辑）
  *         只通过这一个函数拿"陀螺仪应用在哪块屏上"，不必知道它是默认屏还是独立屏。
  *
  * @note   【为什么要包一层，而不是让外部直接调 lv_scr_act()】
  *         加 Launcher 后 App_UI_Create 会改用独立 screen，届时所有直接写
  *         lv_scr_act() 的地方都得逐个改；走这个函数则只改 s_screen 一处。
  *         这类"把即将变化的实现细节收进单一出口"的做法，成本几行代码，
  *         收益是将来不用满仓库搜 lv_scr_act。
  *
  * @note   ⚠️ s_screen 为 NULL 时返回 lv_scr_act()，这是**过渡行为**，
  *            保证当前单屏版本行为完全不变。
  */
lv_obj_t *App_UI_GetScreen(void)
{
    return (s_screen != NULL) ? s_screen : lv_scr_act();
}

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  建一张轴卡片：卡片底 + 轴名 + 数值标签 + 横条
  * @param  idx  轴索引（UI_AXIS_X/Y/Z），同时决定纵向位置
  * @param  name 轴名字符串，只用于显示
  * @param  col  该轴主色，用于轴名与横条指示灯
  *
  * @note   【作用】把一个轴需要的四个对象摆好并挂到屏幕上：
  *         lv_obj_create 卡片容器 → lv_label 轴名 → lv_label 数值 → lv_bar 横条。
  *
  * @note   【在 LVGL 中的调用场景】只被 App_UI_Create() 调三次（X/Y/Z），
  *         时机是上电初始化阶段、调度器启动前。
  *         这里全是 lv_xxx_create / lv_obj_set_style_xxx，属于**建树阶段**的
  *         API —— 它们只在对象内存里写属性，不画任何像素，也不触发 flush。
  *         运行期**不会**再建对象：LVGL 的对象从 SDRAM 池里分配，反复建删会留碎片。
  *
  * @note   ⚠️ 卡片用 lv_obj_create 后立刻 lv_obj_remove_style_all：
  *         LVGL 默认的 obj 样式带边框、内边距、可滚动标志。不改的话子对象
  *         位置会被内边距整体推偏，看上去"坐标对了但元素全挤在中间"。
  */
static void ui_make_card(uint8_t idx, const char *name, uint32_t col)
{
    lv_obj_t *card = lv_obj_create(App_UI_GetScreen());
    lv_obj_t *tag;
    lv_coord_t y = (lv_coord_t)(UI_CARD_Y0 + (lv_coord_t)idx * UI_CARD_STEP);

    /* ---- 卡片底 ---- */
    lv_obj_remove_style_all(card);
    lv_obj_set_pos(card, UI_CARD_X, y);
    lv_obj_set_size(card, UI_CARD_W, UI_CARD_H);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_COL_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(card, 6, LV_PART_MAIN);

    /* ---- 轴名：12px 小字，与 16px 数值拉开层次 ---- */
    tag = lv_label_create(card);
    lv_obj_set_style_text_font(tag, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(tag, lv_color_hex(col), LV_PART_MAIN);
    lv_label_set_text(tag, name);
    lv_obj_set_pos(tag, 10, 6);

    /* ---- 数值：16px 是已开的字库里最大的"大字" ---- */
    s_val[idx] = lv_label_create(card);
    lv_obj_set_style_text_font(s_val[idx], &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_val[idx], lv_color_hex(UI_COL_TEXT), LV_PART_MAIN);
    lv_label_set_text(s_val[idx], "0.00");
    lv_obj_align(s_val[idx], LV_ALIGN_TOP_RIGHT, -10, 2);

    /* ---- 横条：range 设成 ±满量程 LSB，中点是 0 ---- */
    s_bar[idx] = lv_bar_create(card);
    lv_obj_set_pos(s_bar[idx], 10, UI_BAR_Y);
    lv_obj_set_size(s_bar[idx], UI_CARD_W - 20, UI_BAR_H);
    lv_bar_set_range(s_bar[idx], -UI_RAW_FULL_SCALE, UI_RAW_FULL_SCALE);
    lv_bar_set_value(s_bar[idx], 0, LV_ANIM_OFF);

    lv_obj_set_style_bg_color(s_bar[idx], lv_color_hex(UI_COL_TRACK), LV_PART_MAIN);
    lv_obj_set_style_radius(s_bar[idx], UI_BAR_H / 2, LV_PART_MAIN);

    /* 指示灯（已填充部分）。
     * 🔴 这里绝不能设渐变，也不能用非 NORMAL 的混合模式：
     *    LV_USE_GPU_STM32_DMA2D 对 blend_mode != NORMAL 的分支会静默
     *    回退到软件逐像素混合，没有日志，只表现为"界面突然变慢"。 */
    lv_obj_set_style_bg_color(s_bar[idx], lv_color_hex(col), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_bar[idx], UI_BAR_H / 2, LV_PART_INDICATOR);
}

/**
  * @brief  把一个 LSB 值格式化成 "+1.41" / "-0.52" 这样的定宽字符串
  * @param  buf  输出缓冲，至少 10 字节
  * @param  lsb  角速度（LSB）。⚠️ 是 g_gyro_sample 里的值，**已扣零偏**
  *
  * @note   【作用】整数域拆位格式化，产出立刻可以喂给 lv_label_set_text。
  *
  * @note   【为什么不直接用 lv_label_set_text_fmt(..., "%+.2f", dps)】
  *         ① newlib-nano 的 %f 依赖链接时 -u _printf_float 拉进来的浮点格式化，
  *            虽然本工程开了，但每 30ms × 3 轴调一次仍然比整数拆位慢一个量级；
  *         ② LVGL 的 fmt 版本会走内部 vsnprintf，格式串还得常驻 flash。
  *         这里只在被 App_UI_Update 每 30ms 调三次时用到，暂无性能问题，
  *         但改成整数是为了和 chart 的整数数据流保持一致（全程不出现 float）。
  *
  * @note   ⚠️ 负数取模在 C 里是"向 0 截断"：-0.575 × 100 → -57，
  *         -57 % 100 = -57，直接打印会变成 "-0.-57"。
  *         所以符号单独处理：整数部分负责 "-"，小数部分永远取绝对值。
  */
static void ui_fmt_dps(char *buf, int16_t lsb)
{
    int32_t m = (int32_t)((float)lsb * BSP_GYRO_SENSITIVITY * 100.0f);
    int32_t a;
    const char *sign;

    if (m < 0)
    {
        /* -5 表示 -0.05：四舍五入后整数部分为 0，但符号必须保留 */
        sign = "-";
        a    = -m;
    }
    else
    {
        sign = "+";
        a    = m;
    }

    (void)lv_snprintf(buf, 10U, "%s%ld.%02ld", sign,
                      (long)(a / 100), (long)(a % 100));
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  建整个陀螺仪界面（只建对象树，不画像素）
  * @retval 0 = 成功或已建过；1 = LVGL 还没初始化
  *
  * @note   【作用】一次性创建标题、三张轴卡片、三轴曲线，并把控件指针存进
  *         本文件的静态数组，供 App_UI_Update 后续修改。
  *
  * @note   【在 LVGL 中的调用场景】app_main.c 里 App_LVGL_Init() 之后、
  *         调度器启动之前，调**一次**。用到的全是"建树类"API：
  *         lv_obj_create / lv_label_create / lv_bar_create / lv_chart_create
  *         + 一系列 lv_obj_set_style_xxx 和 lv_xxx_set_xxx。
  *         这些调用只改对象内存，不产生任何 flush_cb 调用。
  *         函数返回时屏上仍是黑的，出图要等 AppHeartTask 第一次
  *         lv_timer_handler() → _lv_disp_refr_timer()。
  *
  * @note   🔴 不要放进任务里反复调：LVGL 对象从 SDRAM 池分配，
  *         重复建会泄漏且留下碎片，最终表现为"用一段时间后分配失败"。
  *
  * @note   幂等：重复调用直接返回 0，配合 s_ui_ready 挡住 App_UI_Update
  *         访问尚未创建的对象。
  */
uint8_t App_UI_Create(void)
{
    lv_obj_t *chart;
    lv_obj_t *root;         /* 🅿️ 本应用的根屏幕，由 App_UI_GetScreen 决定 */
    uint8_t  i;

    if (s_ui_ready != 0U)
    {
        return 0U;      /* 已经建过，幂等返回 */
    }

    if (lv_scr_act() == NULL)
    {
        return 1U;      /* LVGL 没初始化就调了，调用点顺序有误 */
    }

    root = App_UI_GetScreen();

    /* 📌 应用化改造点（将来只改这一行）：把下面这行换成
     *    s_screen = lv_obj_create(NULL);
     *    root     = s_screen;
     *    就得到一块独立的 scr_gyro，Launcher 用 lv_scr_load_anim 切入切出。
     *    本函数其余代码、以及 App_UI_Update 全都不用动，
     *    因为它们只引用 root / s_bar / s_val / s_chart，从不直接碰 lv_scr_act()。 */

    /* ---- 屏幕底色 ---- */
    lv_obj_set_style_bg_color(root, lv_color_hex(UI_COL_BG), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, LV_PART_MAIN);

    /* 关掉屏幕滚动：屏只有 240 宽，默认滚动会把手势从条形条上抢走，
     * 表现为在 card 上拖动时整个界面跟着晃。 */
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* ---- 标题行：量程 + 采样周期 + 零偏标定状态 ----
     * 🔴 标定状态必须显示出来，否则"标定到底生效了没有"只能靠串口日志判断，
     *    而串口在拔掉 VCP 时就看不见了。显示 "CAL" 表示零偏已扣除，
     *    "RAW" 表示标定失败、读数是原始值（静止时数值不会归零）。
     *
     * ⚠️ 这里先写 "RAW" 是**占位**：标定其实早在 LVGL 初始化之前就做完了
     *    （见 app_main 的调用顺序），但那时还没有 label 可写。
     *    所以 App_UI_Create 建完标题后，app_main 立刻调一次
     *    App_UI_SetCalibState() 把真实结果填进去。
     *    占位值在第一次 flush 之前就会被覆盖，屏幕不会闪一下 RAW ——
     *    但若哪天忘了调 SetCalibState，屏幕就会**一直显示 RAW**，
     *    明明零偏已经扣好了。这是个会骗人的默认值，改代码时留意。 */
    s_title = lv_label_create(root);
    lv_obj_set_style_text_font(s_title, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_title, lv_color_hex(UI_COL_DIM), LV_PART_MAIN);
    lv_label_set_text_fmt(s_title, "GYRO  +/-%ddps  %dms  %s",
                          (int)BSP_GYRO_FS_DPS, (int)APP_UI_SAMPLE_MS,
                          "RAW");
    lv_obj_set_pos(s_title, UI_CARD_X, 4);

    /* ---- 三张轴卡片 ---- */
    ui_make_card(UI_AXIS_X, "X", UI_COL_X);
    ui_make_card(UI_AXIS_Y, "Y", UI_COL_Y);
    ui_make_card(UI_AXIS_Z, "Z", UI_COL_Z);

    /* ---- 曲线区 ---- */
    chart = lv_chart_create(root);
    lv_obj_set_pos(chart, 0, UI_CHART_Y);
    lv_obj_set_size(chart, UI_W, UI_CHART_H);
    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart, APP_UI_CHART_POINTS);
    lv_chart_set_range(chart, LV_CHART_AXIS_PRIMARY_Y,
                       -UI_RAW_CHART_RANGE, UI_RAW_CHART_RANGE);

    /* 网格只留横线（5 格 ≈ 每格 104dps）；竖线在 240 宽的屏上是纯噪音 */
    lv_chart_set_div_line_count(chart, 5, 0);

    lv_obj_set_style_bg_color(chart, lv_color_hex(UI_COL_BG), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(chart, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(chart, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(chart, 2, LV_PART_MAIN);
    lv_obj_set_style_line_color(chart, lv_color_hex(UI_COL_TRACK), LV_PART_MAIN);

    /* 数据点半径为 0 = 只画折线。有圆点时 LVGL 每个点都要画一次圆，
     * 300 点 × 3 轴 = 900 次弧绘制，是不必要的开销。
     * ⚠️ v8.3 的签名是 (obj, value, selector) —— 没有 w/h 两个参数。 */
    lv_obj_set_style_size(chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(chart, 2, LV_PART_ITEMS);

    /* 三条序列共用左纵轴，颜色与上面对应轴的条形条一致 */
    s_ser[UI_AXIS_X] = lv_chart_add_series(chart, lv_color_hex(UI_COL_X), LV_CHART_AXIS_PRIMARY_Y);
    s_ser[UI_AXIS_Y] = lv_chart_add_series(chart, lv_color_hex(UI_COL_Y), LV_CHART_AXIS_PRIMARY_Y);
    s_ser[UI_AXIS_Z] = lv_chart_add_series(chart, lv_color_hex(UI_COL_Z), LV_CHART_AXIS_PRIMARY_Y);

    /* 全部预填 0：新 chart 的内部缓冲是未初始化的，
     * 不填会看到从屏幕左上角拉过来的莫名折线。 */
    for (i = 0U; i < UI_AXIS_NUM; i++)
    {
        lv_chart_set_all_value(chart, s_ser[i], 0);
    }

    s_chart    = chart;
    s_last_ms  = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    s_ui_ready = 1U;

    BSP_LOG("UI: gyro screen built (bar x3 + chart %u pts, +/-%d LSB)",
            (unsigned)APP_UI_CHART_POINTS, (int)UI_RAW_CHART_RANGE);

    return 0U;
}

/**
  * @brief  更新标题行末尾的标定状态文字
  * @param  state  APP_UI_CAL_DONE / APP_UI_CAL_FAILED
  *
  * @note   【作用】把标题改成 "CAL"（零偏已生效）或 "RAW"（标定失败，读原始值）。
  *         只重写一个 label 的文字，不动对象树、不动其它控件。
  *
  * @note   【在 LVGL 中的调用场景】app_main.c 里标定完成后调一次，
  *         都在调度器启动之前 —— 此时屏虽已建好但**一帧都还没刷**，
  *         所以严格说这次调用改的是"第一次显示出来时就是什么"。
  *         真正让改后的文字出现在屏上，是之后 AppHeartTask 里的
  *         lv_timer_handler() → refr 定时器 → flush_cb 那一条链路。
  *
  * @note   🔴 不要试图在这里做"标定中"的进度提示：标定是阻塞调用，
  *         期间不会有 lv_timer_handler，屏幕上什么都不会变（详见 app_ui.h 的说明）。
  *
  * @note   ⚠️ 必须在 LVGL 所在任务之外调用时保证 LVGL 已被独占 ——
  *         调度器未启动时天然满足（只有主上下文在跑）。
  */
void App_UI_SetCalibState(App_UI_CalState_t state)
{
    const char *tag;

    if ((s_ui_ready == 0U) || (s_title == NULL))
    {
        return;         /* 界面没建（LVGL 初始化失败），静默退出 */
    }

    tag = (state == APP_UI_CAL_DONE) ? "CAL" : "RAW";

    lv_label_set_text_fmt(s_title, "GYRO  +/-%ddps  %dms  %s",
                          (int)BSP_GYRO_FS_DPS, (int)APP_UI_SAMPLE_MS, tag);
}

/**
  * @brief  把最近一次陀螺仪采样推给界面（内部按 APP_UI_SAMPLE_MS 节流）
  *
  * @note   【作用】三根 bar → 三行数值 label → 曲线各推一个点。只改值不建对象。
  *
  * @note   【在 LVGL 中的调用场景】AppHeartTask 循环里，每 30ms 一次。
  *         这里用的全是"改值类"API：
  *           lv_bar_set_value     → 改 bar 的 cur_value → invalidate 指示灯区域
  *           lv_label_set_text    → 拷贝字符串 → invalidate 整个 label
  *           lv_chart_set_next_value → 写 series 数组 + invalidate 绘图区
  *         三者都只调 lv_obj_invalidate() 标记脏区，**不直接画**。
  *         真正画是在同一任务里下一次 lv_timer_handler() 的 refr 定时器里，
  *         由 flush_cb 把结果送到屏上。所以本函数极快（微秒级）。
  *
  * @note   🔴 必须在 **LVGL 所在的那个任务** 里调用。LVGL v8 全库没有内部锁，
  *         lv_obj_invalidate 会改对象树，跨任务调用就是数据竞争，
  *         现象是随机 HardFault 或界面错乱。
  *
  * @note   节流用"距上次 >=30ms"而不是取模：本任务虽是绝对节拍，但
  *         lv_timer_handler 耗时有抖动，取模会让实际间隔在 20~40ms 间跳。
  *
  * @note   读失败（valid=0）时**整帧跳过**：把 0 打进曲线会留一个尖刺，
  *         而 300 点的窗口要 9 秒才把它冲出去。
  */
void App_UI_Update(void)
{
    char    buf[10];
    uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);

    if (s_ui_ready == 0U)
    {
        return;         /* 界面还没建（初始化失败），静默退出 */
    }

    if ((now - s_last_ms) < APP_UI_SAMPLE_MS)
    {
        return;
    }

    s_last_ms = now;

    if (g_gyro_sample.valid == 0U)
    {
        return;         /* SPI 读失败，保持上一帧 */
    }

    /* ---- 三根条：直接喂原始 LSB，省一次除法 ---- */
    lv_bar_set_value(s_bar[UI_AXIS_X], g_gyro_sample.x, LV_ANIM_OFF);
    lv_bar_set_value(s_bar[UI_AXIS_Y], g_gyro_sample.y, LV_ANIM_OFF);
    lv_bar_set_value(s_bar[UI_AXIS_Z], g_gyro_sample.z, LV_ANIM_OFF);

    /* ---- 三行数值 ---- */
    ui_fmt_dps(buf, g_gyro_sample.x);
    lv_label_set_text(s_val[UI_AXIS_X], buf);

    ui_fmt_dps(buf, g_gyro_sample.y);
    lv_label_set_text(s_val[UI_AXIS_Y], buf);

    ui_fmt_dps(buf, g_gyro_sample.z);
    lv_label_set_text(s_val[UI_AXIS_Z], buf);

    /* ---- 曲线：一次推三轴各一个点 ---- */
    lv_chart_set_next_value(s_chart, s_ser[UI_AXIS_X], g_gyro_sample.x);
    lv_chart_set_next_value(s_chart, s_ser[UI_AXIS_Y], g_gyro_sample.y);
    lv_chart_set_next_value(s_chart, s_ser[UI_AXIS_Z], g_gyro_sample.z);
}

/************************ (C) COPYRIGHT *****END OF FILE****/

/**
  ******************************************************************************
  * @file    app_ui.h
  * @brief   B0.7d 陀螺仪界面：三轴数值条 + 三轴曲线。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会碰它。
  *
  * 【布局（240×320 竖屏，全部英文标签）】
  *   y   0..20    标题行 "GYRO  +/-250 dps"
  *   y  22..70    X 轴卡片：名 + 数值 + 横条
  *   y  72..120   Y 轴卡片
  *   y 122..170   Z 轴卡片
  *   y 172..316   曲线区（240×124，300 点 ≈ 9s @30ms）
  *
  * 【数据流】与触摸同构：单生产者单消费者
  *   AppHeartTask ──写──▶ g_gyro_sample ──读──▶ App_UI_Update（同一任务内）
  *   写和读都在 AppHeartTask 里，是**顺序执行**，所以严格说连"全局变量"都
  *   不必，这里保留 extern 是为了将来把采样拆到独立任务时不用改接口。
  ******************************************************************************
  */

#ifndef __APP_UI_H
#define __APP_UI_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include "lvgl.h"           /* lv_obj_t：App_UI_GetScreen 的返回类型 */

/* Exported constants --------------------------------------------------------*/

/**
  * @brief LVGL 每 30ms 读走一个采样点，写入 chart
  * @note  🔴 不能更小：L3GD20 CTRL_REG1 = 0x0F 的 ODR 只有 95Hz（10.5ms/样本），
  *        比它更快的节拍会因为反复读到同一帧而让曲线出现"平台期"。
  *        也不能更大：下拉到 50ms 后曲线会明显卡顿，且 300 点的窗口拉长到 15s，
  *        快速转动看不清细节。
  *        30ms 恰好等于 LV_INDEV_DEF_READ_PERIOD，两条节拍同频不打架。
  */
#define APP_UI_SAMPLE_MS            30U

/**
  * @brief 曲线点数
  * @note  300 × 30ms = 9 秒窗口。
  *        内存代价：chart 内部按 point_cnt 分配 3 条 series × 300 个 lv_point_t，
  *        lv_point_t = 2×lv_coord_t = 4B → 3600B，从 LVGL 池（SDRAM 512KB）出。
  */
#define APP_UI_CHART_POINTS         300U

/**
  * @brief 曲线纵轴量程（±dps）
  * @note  比 250dps 的传感器满量程略留余量，超出的点会被 chart 夹到边界，
  *        表现为"贴顶的平线"—— 看到就知道打到量程了。
  */
#define APP_UI_CHART_RANGE          260

/* Exported types ------------------------------------------------------------*/

/**
  * @brief 一次陀螺仪采样，供 UI 绘制
  * @note  🔴 用 int16 存 **LSB**，不存 dps 浮点：
  *        ① chart 只吃整数，没必要走浮点再转回来；
  *        ② bar 的 range 直接设成 ±满量程 LSB（250dps / 0.00875 = 28571），
  *           省掉一次除法；
  *        ③ 结构体 8 字节，写入是两次 32 位存储，不会有撕裂。
  *
  * @note  🔴 三个字段是**已扣零偏**的值（B0.7e 修正）。
  *        在 B0.7d 里这里存的是 raw_*，结果就是"界面标题写着 CAL，
  *        显示的却是未扣零偏的原始数据"。那个错当时看不出来，因为零偏恒为 0。
  */
typedef struct
{
    int16_t x;          /**< 角速度 LSB（已扣零偏），1 LSB = 0.00875 dps @250dps */
    int16_t y;
    int16_t z;
    uint8_t valid;      /**< 1 = 本次读成功；0 = SPI 失败，UI 保持上一帧 */
} App_GyroSample_t;

/* Exported types ------------------------------------------------------------*/

/**
  * @brief 零偏标定结果的两态，只用于标题行显示
  * @note  ⚠️ 与 BSP_Gyro_Bias_t.valid 不是一回事：这里表达的是"UI 该说什么"，
  *        不是"标定算法的判定结果"。分开定义是为了让 UI 层不依赖 BSP 的错误码。
  *
  * @note  🔴 曾经有一个 APP_UI_CAL_RUNNING（标定中）状态，已删除：
  *        标定是 App_Main() 内的阻塞调用，此时调度器还没启动、屏幕一帧都没刷过，
  *        而真正的出图链路（lv_timer_handler → refr → flush_cb）跑在
  *        AppHeartTask 里。所以设成 RUNNING 之后到设成 DONE 之间**没有任何刷新**，
  *        用户永远看不到那行字 —— 第一次上屏时它已经是 CAL 了。
  *        要做真进度提示，得把标定拆成分段非阻塞状态机（P1）。
  */
typedef enum
{
    APP_UI_CAL_DONE    = 0,     /**< 标定成功，显示 "CAL" */
    APP_UI_CAL_FAILED  = 1,     /**< 标定失败，显示 "RAW"（读数是原始值） */
} App_UI_CalState_t;

/* Exported variables --------------------------------------------------------*/

/** @brief 最近一次采样，由 AppHeartTask 写、App_UI_Update 读 */
extern App_GyroSample_t g_gyro_sample;

/* Exported types ------------------------------------------------------------*/

/**
  * @brief 前台应用标识 —— 为「应用化」预留的前台状态
  * @note  🅿️ B0.7d 时界面是独占全屏的，所以只有 GYRO 一项（恒为前台）。
  *        将来加 Launcher 后，AppHeartTask 靠它决定"要不要读陀螺仪、要不要喂 UI"：
  *        回到主屏就停止采样，省下 SPI 事务和 chart 重绘。
  *
  * @note  ⚠️ 现在**没有任何代码**切到 LAUNCHER，值恒为 APP_FG_GYRO。
  *        加 Launcher 时只改"谁写这个变量"，采样和绘制的判断逻辑不用动。
  */
typedef enum
{
    APP_FG_LAUNCHER = 0,    /**< 主屏（预留，当前不会出现） */
    APP_FG_GYRO     = 1,    /**< 陀螺仪应用（当前唯一取值） */
} App_Foreground_t;

/* Exported variables --------------------------------------------------------*/

/** @brief 当前前台应用。加 Launcher 前恒为 APP_FG_GYRO */
extern App_Foreground_t g_app_foreground;

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  建整个陀螺仪界面（只建对象树，不画像素）
  * @retval 0 = 成功或已建过；1 = LVGL 还没初始化
  *
  * @note   【作用】一次性创建标题、三张轴卡片（bar + 数值 label）、三轴曲线，
  *         并把控件指针存进静态数组，供 App_UI_Update 后续改值。
  *
  * @note   【在 LVGL 中的调用场景】app_main.c 里 App_LVGL_Init() 之后、
  *         调度器启动之前，调**一次**。所有控件挂在 `App_UI_GetScreen()`
  *         返回的那块屏上 —— 现在它就是 lv_scr_act()，将来是独立的
  *         scr_gyro，调用点无需改动。
  *         返回时屏上仍是黑的 —— 出图要等 AppHeartTask 第一次 lv_timer_handler()。
  *         ⚠️ 不能放进任务里反复调：会重复建对象并泄漏 SDRAM 池。
  */
uint8_t App_UI_Create(void);

/**
  * @brief  取陀螺仪应用的屏幕对象
  * @retval 屏幕对象；界面未创建时为 NULL
  *
  * @note   【作用】🅿️ 应用化预留的**唯一接缝**：把"这个应用画在哪块屏上"
  *         从实现细节提升成显式接口。
  *
  * @note   【现状 vs 将来】
  *         · 现在：返回 lv_scr_act()，所有控件直接挂在默认屏上；
  *         · 将来：新建一个独立 screen 并挂在它下面，Launcher 用
  *           `lv_scr_load_anim(App_UI_GetScreen(), LV_SCR_LOAD_ANIM_MOVE_LEFT, ...)` 切入，
  *           `lv_scr_load_anim(App_Launcher_GetScreen(), ...)` 退出。
  *         两种实现都保持"调用点只写 App_UI_GetScreen()"不变。
  *
  * @note   ⚠️ 返回的是 LVGL 内部对象，**不要对返回值调 lv_obj_del**
  *            （除非走"销毁重建"路线，那需要同时把 App_UI_Create 改成可重入）。
  */
lv_obj_t *App_UI_GetScreen(void);

/**
  * @brief  更新标题行末尾的标定状态文字
  * @param  state APP_UI_CAL_DONE / APP_UI_CAL_FAILED
  *
  * @note   【作用】只改标题那个 label 的文字（"CAL" / "RAW"），
  *         让"零偏到底扣了没有"在不接串口时也能看出来。
  *
  * @note   【LVGL 调用场景】app_main.c 里标定完成后调一次，此时调度器未启动、
  *         一帧都还没刷。lv_label_set_text_fmt 内部会 lv_obj_invalidate 标脏，
  *         真正出现在屏上要等 AppHeartTask 第一次 lv_timer_handler()。
  *         所以这个调用**必须在 App_UI_Create() 之后**，否则 s_title 还是 NULL。
  *
  * @note   ⚠️ 界面未创建时静默返回，不报错 —— 开机路径上不值得为
  *            一个纯装饰性更新增加失败分支。
  */
void App_UI_SetCalibState(App_UI_CalState_t state);

/**
  * @brief  把最近一次陀螺仪采样推给界面（内部按 APP_UI_SAMPLE_MS 节流）
  *
  * @note   【作用】三根 bar → 三行数值 label → 曲线各推一个点。只改值不建对象。
  * @note   【LVGL 调用场景】AppHeartTask 里紧跟 App_LVGL_Process() 之后，
  *         每 30ms 一次。lv_bar_set_value / lv_label_set_text /
  *         lv_chart_set_next_value 内部都会 lv_obj_invalidate()，
  *         于是下一帧 refr 定时器会重绘这些控件并走 flush_cb。
  * @note   🔴 必须在 LVGL 所在的那个任务里调用，不能跨任务（LVGL v8 无锁）。
  */
void App_UI_Update(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_UI_H */

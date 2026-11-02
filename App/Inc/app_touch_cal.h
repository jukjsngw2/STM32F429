/**
  ******************************************************************************
  * @file    app_touch_cal.h
  * @brief   触摸屏四点校准（交互式）—— 屏幕画角标，用户按提示点，自动算系数。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会重新生成它。
  *
  * 电阻屏 raw 值与像素**不是**线性对应（引线电阻、方阻公差、装配偏移），
  * `bsp_touch.h` 里的 `BSP_TOUCH_CAL_*` 宏只是 ST 给**他们那块屏**标定的
  * 值，换屏就不准（实测误差可达几十像素）。
  *
  * 算法：四点取极值 + 线性两点映射。不做旋转/斜切校正 —— 屏和面板装歪得
  * 厉害要上仿射矩阵，那是 LVGL 阶段的事。
  *
  * ⚠️ 系数**不持久化**，掉电丢失；要掉电保持需接 Flash/EEPROM。
  ******************************************************************************
  */

#ifndef __APP_TOUCH_CAL_H
#define __APP_TOUCH_CAL_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "bsp_common.h"

/* Exported constants --------------------------------------------------------*/

/**
  * @brief 校准点距屏幕边缘的内缩像素
  * @note  电阻屏**最外圈 10~20 像素线性度最差**（电场不均 + 边框压合公差），
  *        在真角落采点等于把最不可信的数据当基准，反而让中间区域全偏。
  *        ⚠️ 改这个值必须重新校准（基准点变了）。
  */
#define APP_TOUCH_CAL_INSET             20U

/**
  * @brief 单个校准点连续采样次数
  * @note  取**中位数**而非平均值：对离群值免疫。次数必须是**奇数**，
  *        中位数才有唯一定义。15 次约 15ms，几乎无感。
  */
#define APP_TOUCH_CAL_SAMPLES           15U

/**
  * @brief 相邻两次采样之间的间隔（毫秒）
  * @note  🔴 不能设小。`touch_pick_raw()` 每取一点都要 reset FIFO → 重开 TSC_EN
  *        → 回读确认，一套 3~5ms，STMPE811 重新蓄满一帧又要几毫秒。
  *        设 2ms 时后 8 次全部读到空 FIFO；12ms 后成功率接近 100%。
  */
#define APP_TOUCH_CAL_SAMPLE_GAP_MS     12U

/** @brief 单个采样槽位内的重试次数（步进 3ms，8 次 = 最坏再等 24ms） */
#define APP_TOUCH_CAL_SLOT_RETRY        8U

/**
  * @brief 一个校准点最少需要几个有效样本才作数
  * @note  🔴 这块屏单轮读空是**常态**（硅缺陷 + FIFO reset 副作用），不是故障。
  *        要求 100% 成功率只会让校准永远跑不完。15 取 8 中位数依然稳健。
  */
#define APP_TOUCH_CAL_MIN_OK_SAMPLES    8U

/** @brief 单个校准点最多重试整点几次（手指抖或压在边框死区时不该整轮白跑） */
#define APP_TOUCH_CAL_POINT_RETRY       3U

/** @brief 校准角标方块边长（像素） */
#define APP_TOUCH_CAL_MARK_SIZE         24U

/** @brief 校准界面各角标的颜色（与提示语顺序一致） */
#define APP_TOUCH_CAL_COLOR_1           0xF800U  /* 红 —— 左上 */
#define APP_TOUCH_CAL_COLOR_2           0x07E0U  /* 绿 —— 右上 */
#define APP_TOUCH_CAL_COLOR_3           0x001FU  /* 蓝 —— 左下 */
#define APP_TOUCH_CAL_COLOR_4           0xFFE0U  /* 黄 —— 右下 */

/* Exported functions prototypes ---------------------------------------------*/

/**
  * @brief  执行四点交互校准（**阻塞式，会占用调用任务十几秒**）
  * @retval BSP_OK            校准完成并已通过 `BSP_Touch_SetCalibration()` 生效
  * @retval BSP_ERR_NOT_INIT  触摸未初始化
  * @retval BSP_ERR_HAL       采集失败（某点始终读不到数据）
  *
  * @note   ⚠️ **只能在任务上下文调用**，内部会阻塞等待触摸；调用期间不要有
  *         别的任务同时读触摸（`BSP_Touch_Read` 不可重入）。必须在 LCD 与
  *         触摸都初始化完成之后调用。
  */
BSP_Status_t APP_TouchCal_Run(void);

/**
  * @brief  上电自检：若 B1 按住则自动进入校准
  * @retval 1 = 执行了校准；0 = 未按键，正常启动
  *
  * @note   建议在 LCD 与触摸都初始化之后、任务创建之前调用。
  */
uint8_t APP_TouchCal_CheckBootRequest(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_TOUCH_CAL_H */

/**
  ******************************************************************************
  * @file    app_retarget.h
  * @brief   带锁的 printf 接口 —— 多任务环境下的唯一输出入口。
  ******************************************************************************
  *
  * @attention 本文件属于 App 层，CubeMX 不会碰它。
  ******************************************************************************
  */

#ifndef __APP_RETARGET_H
#define __APP_RETARGET_H

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief  带锁的 printf —— **多任务环境下一律用它，不要直接调 printf**
  * @retval 同 printf
  *
  * @note   🔴 newlib-nano 的 printf **不可重入**（静态 FILE 结构 + 全局格式化
  *         缓冲区），多任务同时格式化会互相踩。实测输出过
  *         `AppTouTask started (prio 5, stack 768 B)`，实际应为
  *         `AppTouchTask` / `1024 B`。
  *
  * @note   调度器启动前会退化成直接 printf（单上下文，无并发）。
  *         ⚠️ 不要在中断上下文调用 —— 内部会拿互斥量。
  */
int APP_Printf(const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* __APP_RETARGET_H */

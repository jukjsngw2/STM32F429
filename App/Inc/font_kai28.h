/**
  ******************************************************************************
  * @file    font_kai28.h
  * @brief   28px 中文点阵（A8 抗锯齿）— 由 tools/font2bitmap.py 生成，勿手改
  ******************************************************************************
  * 字体   : STKAITI.TTF @ 28px
  * 字框   : 32x32，每字 1024 B
  * 字符   : 中秋快乐花好月圆玉兔呈祥
  * 总量   : 12,288 B
  ******************************************************************************
  */

#ifndef __FONT_KAI28_H
#define __FONT_KAI28_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/** @brief 单字形描述 */
typedef struct
{
    uint32_t       code;   /**< Unicode 码点（UTF-32） */
    const uint8_t *data;   /**< A8 点阵，行优先，w*h 字节 */
    uint8_t        w;      /**< 宽 */
    uint8_t        h;      /**< 高 */
} Font_kai28_Glyph_t;

#define FONT_KAI28_NUM   12U
#define FONT_KAI28_CELL  32U

extern const Font_kai28_Glyph_t g_font_kai28[FONT_KAI28_NUM];

/** @brief 按码点查字形，找不到返回 NULL */
const Font_kai28_Glyph_t *Font_kai28_Find(uint32_t code);

#ifdef __cplusplus
}
#endif

#endif /* __FONT_KAI28_H */

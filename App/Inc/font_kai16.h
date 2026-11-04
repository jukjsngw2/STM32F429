/**
  ******************************************************************************
  * @file    font_kai16.h
  * @brief   16px 中文点阵（A8 抗锯齿）— 由 tools/font2bitmap.py 生成，勿手改
  ******************************************************************************
  * 字体   : STKAITI.TTF @ 16px
  * 字框   : 20x20，每字 400 B
  * 字符   : 中秋快乐花好月圆玉兔呈祥阖家团
  * 总量   : 6,000 B
  ******************************************************************************
  */

#ifndef __FONT_KAI16_H
#define __FONT_KAI16_H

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
} Font_kai16_Glyph_t;

#define FONT_KAI16_NUM   15U
#define FONT_KAI16_CELL  20U

extern const Font_kai16_Glyph_t g_font_kai16[FONT_KAI16_NUM];

/** @brief 按码点查字形，找不到返回 NULL */
const Font_kai16_Glyph_t *Font_kai16_Find(uint32_t code);

#ifdef __cplusplus
}
#endif

#endif /* __FONT_KAI16_H */

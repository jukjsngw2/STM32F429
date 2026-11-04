#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""font2bitmap.py — 中文 TTF → 抗锯齿 A8 点阵 C 数组（裸机直接画字用）

为什么不用 LVGL 的字体：
    LVGL 的 lv_font_conv 产出的是 lv_font_t 结构，只能在 LVGL 内部用。
    本任务的字符动画是"LVGL 之外、直接往帧缓冲上画"，所以要一份
    独立的最小实现：每字一块 A8（8 位覆盖度）点阵 + 逐字宽高表。

    A8 而不是 1bpp：楷体笔画有粗细过渡，1bpp 会变成锯齿。A8 每字
    16×16 = 256 B，20 个字才 5KB，完全付得起。

用法：
    python tools/font2bitmap.py --font C:/Windows/Fonts/STKAITI.TTF \\
        --size 16 --chars "中秋快乐花好月圆玉兔呈祥" --name kai16

输出：
    App/Inc/font_kai16.h / App/Src/font_kai16.c
"""

import argparse
import os
import sys

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    sys.exit("缺少 Pillow：pip install pillow")


def main():
    ap = argparse.ArgumentParser(description="中文 TTF → A8 点阵")
    ap.add_argument("--font", required=True, help="TTF/TTC 路径")
    ap.add_argument("--size", type=int, default=16, help="字号（像素），默认 16")
    ap.add_argument("--chars", required=True, help="要取模的字符序列")
    ap.add_argument("--name", required=True, help="输出名，如 kai16")
    ap.add_argument("--cell", type=int, default=0,
                    help="字框边长，0=按字号取 size+4")
    ap.add_argument("--bold", type=int, default=0,
                    help="描边宽度（像素），0=不描边。加粗能显著提高"
                         "笔画中心的覆盖度，细笔画的楷体在深色背景上读数会好很多")
    ap.add_argument("--out-inc", default="App/Inc")
    ap.add_argument("--out-src", default="App/Src")
    args = ap.parse_args()

    name = args.name
    if not all(c.islower() or c.isdigit() or c == "_" for c in name):
        sys.exit(f"--name 只能用小写字母、数字、下划线：{name!r}")

    chars = list(dict.fromkeys(args.chars))   # 去重且保序
    cell = args.cell or (args.size + 4)

    font = ImageFont.truetype(args.font, args.size)

    # ---- 逐字渲染 ----
    glyphs = []
    for ch in chars:
        img = Image.new("L", (cell, cell), 0)
        d = ImageDraw.Draw(img)
        # 用 anchor="mm" 以字框中心对齐，避免不同字符基线不一致导致高低不齐
        #
        # 🔴 为什么可以加 stroke：不加描边时，PIL 抗锯齿会让**笔画中心**也
        #    到不了 255 —— 实测 28px 楷体"中"字只有 15/1024 个像素是满格，
        #    平均覆盖度 156。这意味着上屏后字色永远到不了指定的金色，
        #    永远是"掺了背景色的暗金"。stroke_width=1 后满格像素 15→147，
        #    平均覆盖度 156→205，字才立得住。
        if args.bold > 0:
            d.text((cell / 2, cell / 2), ch, font=font, fill=255, anchor="mm",
                   stroke_width=args.bold, stroke_fill=255)
        else:
            d.text((cell / 2, cell / 2), ch, font=font, fill=255, anchor="mm")
        glyphs.append((ch, cell, cell, img.tobytes()))

    total = sum(w * h for _, w, h, _ in glyphs)

    print(f"字体    : {args.font} @ {args.size}px")
    print(f"字框    : {cell}x{cell}  A8")
    print(f"字符数  : {len(glyphs)}  ({''.join(c for c, *_ in glyphs)})")
    print(f"点阵总量: {total:,} B = {total/1024:.1f} KiB")

    # ---- 生成代码 ----
    def arr(data, per=16):
        out = []
        for i in range(0, len(data), per):
            out.append("        " + ", ".join("0x%02X" % b for b in data[i:i + per]) + ",")
        return "\n".join(out)

    hdr = f"""/**
  ******************************************************************************
  * @file    font_{name}.h
  * @brief   {args.size}px 中文点阵（A8 抗锯齿）— 由 tools/font2bitmap.py 生成，勿手改
  ******************************************************************************
  * 字体   : {os.path.basename(args.font)} @ {args.size}px
  * 字框   : {cell}x{cell}，每字 {cell*cell} B
  * 字符   : {''.join(c for c, *_ in glyphs)}
  * 总量   : {total:,} B
  ******************************************************************************
  */

#ifndef __FONT_{name.upper()}_H
#define __FONT_{name.upper()}_H

#ifdef __cplusplus
extern "C" {{
#endif

#include <stdint.h>

/** @brief 单字形描述 */
typedef struct
{{
    uint32_t       code;   /**< Unicode 码点（UTF-32） */
    const uint8_t *data;   /**< A8 点阵，行优先，w*h 字节 */
    uint8_t        w;      /**< 宽 */
    uint8_t        h;      /**< 高 */
}} Font_{name}_Glyph_t;

#define FONT_{name.upper()}_NUM   {len(glyphs)}U
#define FONT_{name.upper()}_CELL  {cell}U

extern const Font_{name}_Glyph_t g_font_{name}[FONT_{name.upper()}_NUM];

/** @brief 按码点查字形，找不到返回 NULL */
const Font_{name}_Glyph_t *Font_{name}_Find(uint32_t code);

#ifdef __cplusplus
}}
#endif

#endif /* __FONT_{name.upper()}_H */
"""

    body = [f"""/**
  ******************************************************************************
  * @file    font_{name}.c
  * @brief   {args.size}px 中文点阵（A8 抗锯齿）— 由 tools/font2bitmap.py 生成，勿手改
  ******************************************************************************
  */

#include "font_{name}.h"

/* ---- 点阵数据 ---- */
"""]

    for i, (ch, w, h, data) in enumerate(glyphs):
        body.append(f"static const uint8_t s_g{i}_{ord(ch):04X}[{w*h}] =\n{{\n{arr(data)}\n}};\n")

    body.append(f"\n/* ---- 字形表 ---- */\nconst Font_{name}_Glyph_t g_font_{name}[FONT_{name.upper()}_NUM] =\n{{")
    for i, (ch, w, h, data) in enumerate(glyphs):
        body.append(f"    {{ 0x{ord(ch):04X}U, s_g{i}_{ord(ch):04X}, {w}U, {h}U }},   /* {ch} */")
    body.append("};\n")

    body.append(f"""/**
  * @brief  按码点查字形
  * @note   线性查找。字符集只有几十个，二分是过度设计。
  */
const Font_{name}_Glyph_t *Font_{name}_Find(uint32_t code)
{{
    for (uint32_t i = 0U; i < FONT_{name.upper()}_NUM; i++)
    {{
        if (g_font_{name}[i].code == code)
        {{
            return &g_font_{name}[i];
        }}
    }}
    return 0;
}}
""")

    os.makedirs(args.out_inc, exist_ok=True)
    os.makedirs(args.out_src, exist_ok=True)
    hp = os.path.join(args.out_inc, f"font_{name}.h")
    cp = os.path.join(args.out_src, f"font_{name}.c")

    with open(hp, "w", encoding="utf-8", newline="\n") as f:
        f.write(hdr)
    with open(cp, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(body))

    print(f"已生成  : {hp}")
    print(f"          {cp}")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""img2rgb565.py — 图片转 RGB565 C 数组（STM32F429 LTDC 直显用）

用法:
    python tools/img2rgb565.py --help

示例:
    # 标准用法：裁成 240x320 满屏，抖动开启
    python tools/img2rgb565.py assets/images/moon.png --name moon

    # 只取图片的一部分（左上角 480x640 区域）再缩放
    python tools/img2rgb565.py assets/images/moon.png --name moon --crop 0,0,480,640

    # 关抖动看色带（对比用）
    python tools/img2rgb565.py assets/images/moon.png --name moon_nodither --no-dither

输出:
    App/Inc/lcd_img_<name>.h     宽高宏 + 数组 extern 声明
    App/Src/lcd_img_<name>.c     uint16_t 数组（32 字节对齐）

为什么这么设计，见 docs/projects/contest-lcd-image.md
"""

import argparse
import os
import sys
import textwrap

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    sys.exit("缺少 Pillow：pip install pillow")

# 屏幕尺寸默认值，与 BSP_LCD_WIDTH / BSP_LCD_HEIGHT 保持一致
SCR_W, SCR_H = 240, 320


# ---------------------------------------------------------------- 像素转换

def rgb888_to_rgb565(r, g, b):
    """标准 RGB565 打包：RRRRR GGGGGG BBBBB

    注意：这里**不做**字节交换。本板 LTDC 配的是 LTDC_PIXEL_FORMAT_RGB565
    （Core/Src/ltdc.c，不是 _SWAPPED），按小端 uint16_t 存储时内存里是
    低字节在前，正好是 LTDC 期望的顺序。若将来改成 _SWAPPED，需要在这里
    把结果按字节翻一下。
    """
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def add_text_keyed(img, text, font_path, font_size, key_rgb, y_frac=0.38):
    """在图片中央叠加一行美术字，然后把字体像素替换成色键（代表透明）

    为什么要"把字做成色键"而不是"画进图里"：
        画进图里 = 字是静态的、不可动。做成色键后，DMA2D 把这块图叠到屏上时
        会**跳过**色键像素，于是露出屏幕原来的内容 —— 这就是叠加层。
        后续动画可以在这块区域反复重绘，图的其他部分不受影响。

    key_rgb 必须是一个画面里绝不出现的颜色，否则那些背景像素会被误抠掉。
    """
    from PIL import ImageDraw

    font = ImageFont.truetype(font_path, font_size)
    layer = Image.new("L", img.size, 0)
    d = ImageDraw.Draw(layer)

    # 居中放，纵向按 y_frac 定位
    cx = img.width // 2
    cy = int(img.height * y_frac)
    d.text((cx, cy), text, font=font, fill=255, anchor="mm")

    # 把字覆盖成纯色键
    img.paste(key_rgb, mask=layer)
    return img, layer


def bayer8(x, y):
    """8x8 Bayer 有序抖动矩阵，返回 0..63。

    为什么用有序抖动而不是 Floyd-Steinberg：有序抖动是**逐像素无状态**的，
    同一个像素永远得到同一个值，不会因为邻域而漂移。FS 抖动虽然有更好的
    主观效果，但会在纯色区产生"虫子纹"，而中秋图的夜空是大片纯色，正
    是 FS 最容易翻车的场景。
    """
    m = (
        (0, 32,  8, 40,  2, 34, 10, 42),
        (48, 16, 56, 24, 50, 18, 58, 26),
        (12, 44,  4, 36, 14, 46,  6, 38),
        (60, 28, 52, 20, 62, 30, 54, 22),
        (3, 35, 11, 43,  1, 33,  9, 41),
        (51, 19, 59, 27, 49, 17, 57, 25),
        (15, 47,  7, 39, 13, 45,  5, 37),
        (63, 31, 55, 23, 61, 29, 53, 21),
    )
    return m[y & 7][x & 7]


def quantize(img, dither=True, key_rgb=None):
    """RGB 图 → RGB565 像素列表

    抖动的做法：在量化前给每个通道加一个 [-1/2, +1/2] LSB 的偏移，
    偏移量由 Bayer 矩阵决定。这样本来是 0.5 个 LSB 的渐变就会被拆成
    一半像素往上一半往下的棋盘，眼睛积分后看到中间色。

    🔴 key_rgb 指定的色键像素**不参与抖动**，原样输出。
       理由：抖动会改变像素值，如果色键被抖成邻近色，DMA2D 就认不出来了，
       抠图失效 —— 表现为"该透的地方糊了一层品红"。
       品红 (255,0,255) 恰好落在 RGB565 的量化格上，抖完还是 0xF81F，
       但这是**运气**，换个色键值就未必了。显式跳过才可靠。
    """
    px = img.load()
    w, h = img.size
    out = bytearray(w * h * 2)

    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y][:3]

            if key_rgb is not None and (r, g, b) == key_rgb:
                v = rgb888_to_rgb565(r, g, b)      # 原样，不抖
            else:
                if dither:
                    # 三个通道共用同一个抖动值，避免出现彩色噪点
                    d = (bayer8(x, y) / 64.0 - 0.5)
                    r = min(255, max(0, int(r + d * 8)))    # R 量化步长 8
                    g = min(255, max(0, int(g + d * 4)))    # G 量化步长 4
                    b = min(255, max(0, int(b + d * 8)))    # B 量化步长 8
                v = rgb888_to_rgb565(r, g, b)

            i = (y * w + x) * 2
            out[i] = v & 0xFF        # 小端：低字节在前
            out[i + 1] = v >> 8
    return bytes(out)


# ---------------------------------------------------------------- 图片预处理

def load_prepared(path, size, crop=None, fit="cover"):
    """读图 + 裁剪 + 缩放，返回 RGB 模式 Image"""
    img = Image.open(path)
    # 统一成 RGB：PNG 可能是 RGBA / P / L，不统一后面取 px[x,y][:3] 会出错
    if img.mode != "RGB":
        if img.mode in ("RGBA", "LA", "P"):
            # 带透明的贴到白底上，否则 alpha=0 的区域会变黑
            bg = Image.new("RGB", img.size, (255, 255, 255))
            rgba = img.convert("RGBA")
            bg.paste(rgba, mask=rgba.split()[-1])
            img = bg
        else:
            img = img.convert("RGB")

    if crop:
        img = img.crop(crop)

    tw, th = size
    if fit == "stretch":
        return img.resize((tw, th), Image.LANCZOS)

    # cover: 等比放大到能盖满目标框，再居中裁掉多余部分
    # 这样不变形，代价是边缘会被切掉
    sx = tw / img.width
    sy = th / img.height
    s = max(sx, sy) if fit == "cover" else min(sx, sy)
    nw, nh = max(1, round(img.width * s)), max(1, round(img.height * s))
    img = img.resize((nw, nh), Image.LANCZOS)
    left = (nw - tw) // 2
    top = (nh - th) // 2
    return img.crop((left, top, left + tw, top + th))


# ---------------------------------------------------------------- 代码生成

def fmt_array(data, name, per_line=12):
    """把 bytes 格式化成 uint16_t 初始化列表，每行 per_line 个"""
    lines = []
    vals = []
    for i in range(0, len(data), 2):
        vals.append("0x%04X" % (data[i] | (data[i + 1] << 8)))

    for i in range(0, len(vals), per_line):
        lines.append("    " + ", ".join(vals[i:i + per_line]) + ",")
    return "\n".join(lines)


HEADER_TPL = """\
/**
  ******************************************************************************
  * @file    lcd_img_{name}.h
  * @brief   {title}（{w}x{h} RGB565）— 由 tools/img2rgb565.py 自动生成，勿手改
  ******************************************************************************
  * 源图      : {src}
  * 生成参数  : size={w}x{h} fit={fit} dither={dither}
  * 数据大小  : {kib:.1f} KiB（{nbytes:,} 字节）
  ******************************************************************************
  */

#ifndef __LCD_IMG_{NAME}_H
#define __LCD_IMG_{NAME}_H

#ifdef __cplusplus
extern "C" {{
#endif

#include <stdint.h>

#define LCD_IMG_{NAME}_W    {w}U
#define LCD_IMG_{NAME}_H    {h}U

/**
  * @brief  色键（代表"透明"的 RGB565 值）
  * @note   交给 BSP_LCD_BlitColorKey() 使用。取模时该颜色的像素会被
  *         DMA2D 跳过，露出屏幕原有内容。若本图不做抠图，此值为 0xFFFF
  *         且 keyed=0，此时应该用 BSP_LCD_CopyTo()。
  */
#define LCD_IMG_{NAME}_KEY      0x{key565:04X}U
#define LCD_IMG_{NAME}_KEYED    {keyed}U

/**
  * @brief  像素数据，行优先紧密排列，无 padding
  * @note   __attribute__((aligned(32))) 是给 DMA2D 用的：BSP_LCD_CopyTo
  *         内部走 DMA2D M2M，源地址不 32 字节对齐会让每次突发跨行，
  *         带宽掉一半（见 BSP/u429_disco_01/Inc/bsp_lcd.h 注释 ④）。
  */
extern const uint16_t g_lcd_img_{name}[LCD_IMG_{NAME}_W * LCD_IMG_{NAME}_H];

#ifdef __cplusplus
}}
#endif

#endif /* __LCD_IMG_{NAME}_H */
"""

SOURCE_TPL = """\
/**
  ******************************************************************************
  * @file    lcd_img_{name}.c
  * @brief   {title}（{w}x{h} RGB565）— 由 tools/img2rgb565.py 自动生成，勿手改
  ******************************************************************************
  * 重新生成:
  *   python tools/img2rgb565.py {src} --name {name} --size {w},{h} --fit {fit}{dither_flag}
  ******************************************************************************
  */

#include "lcd_img_{name}.h"

const uint16_t g_lcd_img_{name}[LCD_IMG_{NAME}_W * LCD_IMG_{NAME}_H]
    __attribute__((aligned(32))) =
{{
{array}
}};
"""


def main():
    ap = argparse.ArgumentParser(
        description="图片 → RGB565 C 数组（STM32F429 LTDC 直显）",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=textwrap.dedent("""\
            输出位置：
              App/Inc/lcd_img_<name>.h
              App/Src/lcd_img_<name>.c
            接进工程：在 CMakeLists.txt 的 App/Src 列表里加一行（见 tools/README.md）
            """),
    )
    ap.add_argument("src", help="源图片（png/jpg/bmp）")
    ap.add_argument("--name", required=True,
                    help="生成的文件名与变量名后缀，只用小写字母数字下划线")
    ap.add_argument("--title", default=None,
                    help="头文件里的中文标题，默认用 name")
    ap.add_argument("--size", default=f"{SCR_W},{SCR_H}",
                    help=f"输出尺寸 W,H，默认 {SCR_W},{SCR_H}（整屏）")
    ap.add_argument("--fit", default="cover", choices=["cover", "contain", "stretch"],
                    help="缩放策略：cover 裁切填满(默认) / contain 留白 / stretch 拉伸变形")
    ap.add_argument("--crop", default=None,
                    help="先裁剪源图，格式 x,y,w,h")
    ap.add_argument("--no-dither", action="store_true",
                    help="关闭有序抖动（会产生明显色带，只用于对比演示）")
    ap.add_argument("--text", default=None,
                    help="在图上叠加一行美术字（会被做成色键，屏上表现为透明）")
    ap.add_argument("--text-font", default="C:/Windows/Fonts/STKAITI.TTF",
                    help="叠加文字的字体，默认华文楷体")
    ap.add_argument("--text-size", type=int, default=64,
                    help="叠加文字字号（按源图尺寸算，不是屏幕尺寸）")
    ap.add_argument("--text-y", type=float, default=0.38,
                    help="文字纵向位置占图高的比例，默认 0.38")
    ap.add_argument("--key", default="FF00FF",
                    help="色键颜色 RRGGBB（十六进制），默认品红 FF00FF，"
                         "画面里绝不能出现")
    ap.add_argument("--no-key", action="store_true",
                    help="不做色键抠图（整块不透明覆盖）")
    ap.add_argument("--out-inc", default="App/Inc", help="头文件输出目录")
    ap.add_argument("--out-src", default="App/Src", help="源文件输出目录")
    args = ap.parse_args()

    # --- 参数校验 ---
    name = args.name
    if not all(c.islower() or c.isdigit() or c == "_" for c in name):
        sys.exit(f"--name 只能用小写字母、数字、下划线：{name!r}")

    if not os.path.isfile(args.src):
        sys.exit(f"源图片不存在：{args.src}")

    try:
        tw, th = (int(v) for v in args.size.split(","))
    except ValueError:
        sys.exit(f"--size 格式应为 W,H：{args.size!r}")

    crop = None
    if args.crop:
        try:
            crop = tuple(int(v) for v in args.crop.split(","))
            assert len(crop) == 4
        except (ValueError, AssertionError):
            sys.exit(f"--crop 格式应为 x,y,w,h：{args.crop!r}")

    # --- 处理 ---
    img = load_prepared(args.src, (tw, th), crop=crop, fit=args.fit)

    # 色键：默认开启。--no-key 时整块不透明。
    use_key = not args.no_key
    key_rgb = None
    key565 = 0
    if use_key:
        try:
            key_rgb = tuple(int(args.key[i:i + 2], 16) for i in (0, 2, 4))
        except (ValueError, IndexError):
            sys.exit(f"--key 格式应为 RRGGBB：{args.key!r}")
        key565 = rgb888_to_rgb565(*key_rgb)

        # 叠加文字（如果要求的话），字也会变成色键
        if args.text:
            # 🔴 字号是"源图坐标"下的字号，最终屏上高度 = 字号 × 缩放比。
            #    用户容易搞混，所以这里自动兜一道：四字总宽超过源图 88%
            #    就自动缩小，避免左右被裁（实测 96px 会裁掉首尾两字）。
            probe = ImageFont.truetype(args.text_font, args.text_size)
            bb = probe.getbbox(args.text)
            text_w = bb[2] - bb[0]
            limit = img.width * 0.88
            if text_w > limit:
                old = args.text_size
                args.text_size = int(old * limit / text_w)
                print(f"文字过宽（{text_w}px > {limit:.0f}px），"
                      f"字号 {old} → {args.text_size}")

            img, _mask = add_text_keyed(img, args.text, args.text_font,
                                        args.text_size, key_rgb,
                                        y_frac=args.text_y)

    dither = not args.no_dither
    data = quantize(img, dither=dither, key_rgb=key_rgb if use_key else None)

    nbytes = len(data)
    kib = nbytes / 1024
    title = args.title or name

    print(f"源图    : {args.src}  ({Image.open(args.src).size[0]}x{Image.open(args.src).size[1]})")
    print(f"输出    : {tw}x{th}  fit={args.fit}  dither={'on' if dither else 'off'}")
    print(f"体积    : {nbytes:,} B = {kib:.1f} KiB   (FLASH 占用，2MB 的 {kib/2048*100:.1f}%)")

    # --- 生成 ---
    fmt = dict(
        name=name, NAME=name.upper(), title=title, w=tw, h=th,
        src=args.src.replace("\\", "/"), fit=args.fit,
        dither="on" if dither else "off", nbytes=nbytes, kib=kib,
        array=fmt_array(data, name),
        dither_flag="" if dither else " --no-dither",
        key565=key565, keyed=("1" if use_key else "0"),
    )

    os.makedirs(args.out_inc, exist_ok=True)
    os.makedirs(args.out_src, exist_ok=True)

    h_path = os.path.join(args.out_inc, f"lcd_img_{name}.h")
    c_path = os.path.join(args.out_src, f"lcd_img_{name}.c")

    with open(h_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(HEADER_TPL.format(**fmt))
    with open(c_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(SOURCE_TPL.format(**fmt))

    print(f"已生成  : {h_path}")
    print(f"          {c_path}")
    print()
    print("别忘了在 CMakeLists.txt 的 App/Src 列表里加一行：")
    print(f"    ${{CMAKE_CURRENT_SOURCE_DIR}}/App/Src/lcd_img_{name}.c")


if __name__ == "__main__":
    main()

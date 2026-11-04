# 辅助脚本

**不是产品代码，是给自己省时间的工具。** 可以随便改，写崩了重写就行。

---

## 计划中的脚本

| 脚本 | 用途 | 用在 | 状态 |
|---|---|---|---|
| `img2rgb565.py` | 图片 → RGB565 C 数组（LTDC 直刷，带有序抖动 + 色键抠图） | 比赛①、P1、P2 | ✅ 已写 |
| `font2bitmap.py` | 中文 TTF → A8 抗锯齿点阵（裸机直画） | 比赛①、P2 | ✅ 已写 |
| `serial_plot.py` | 串口 CSV 实时画图（不用装 SerialPlot） | P1 调四元数 | 待写 |
| `usb_frame_view.py` | P3 上位机：收 Bulk 帧显示画面 | P3 | 待写 |
| `flash.sh` | 一键编译 + 烧录（命令行） | 全部 | 待写 |
| `memtest_log.py` | 解析 SDRAM MemTest 的串口输出 | B0.3 | 待写 |

> **不要提前写这些脚本。** 到需要的时候再写，5 分钟的事。提前写的通常用不上。

---

## 依赖（一次性）

```bash
C:/Users/26696/.workbuddy/binaries/python/envs/default/Scripts/pip.exe install pillow
```

---

## img2rgb565.py 用法

```bash
PY=C:/Users/26696/.workbuddy/binaries/python/envs/default/Scripts/python.exe

# 生成满屏图 + 色键（默认开）
$PY tools/img2rgb565.py assets/images/moon_768x1152.png --name moon --title "中秋 · 玉兔望月"

# 只要图的一部分（先裁再缩放，避免整图缩小后主体太小）
$PY tools/img2rgb565.py src.png --name moon --crop 100,200,800,1066

# 关抖动，看色带有多难看（写文档对比用）
$PY tools/img2rgb565.py src.png --name moon_nodither --no-dither

# 关色键（整块不透明覆盖，用 BSP_LCD_CopyTo 而不是 BlitColorKey）
$PY tools/img2rgb565.py src.png --name moon --no-key
```

输出到 `App/Inc/lcd_img_<name>.h` + `App/Src/lcd_img_<name>.c`。

**加一张新图要做三件事**（顺序别乱）：

1. 跑脚本生成文件
2. `CMakeLists.txt` 的 App/Src 列表里加一行 `lcd_img_<name>.c`
3. `App/Src/app_lcd_img.c` 的 `s_imgs[]` 数组里加一行

⚠️ 步骤 2 漏了会报 `undefined reference to g_lcd_img_xxx`；
⚠️ 步骤 3 漏了不会报错，只是图不显示 —— **这个更难发现**。

### 色键（抠图）是什么

RGB565 没有 alpha 通道，透明只能用"某个颜色值代表透明"实现。
脚本默认用**品红 0xF81F** 作为色键，生成的 `.h` 里有：

```c
#define LCD_IMG_MOON_KEY     0xF81Fu
#define LCD_IMG_MOON_KEYED   1U
```

屏上用 `BSP_LCD_BlitColorKey(x, y, w, h, px, LCD_IMG_MOON_KEY)`，
DMA2D 会跳过品红像素，露出屏幕原有内容。

⚠️ **色键颜色必须在画面里绝不出现**。品红在自然照片里很少见，
但如果你的图本身有品红，换 `--key RRGGBB`。

---

## font2bitmap.py 用法

```bash
PY=C:/Users/26696/.workbuddy/binaries/python/envs/default/Scripts/python.exe

# 28px 大标题字（带 1px 描边，深色背景上更立得住）
$PY tools/font2bitmap.py --font C:/Windows/Fonts/STKAITI.TTF \
    --size 28 --bold 1 --chars "中秋快乐花好月圆玉兔呈祥" --name kai28

# 16px 正文
$PY tools/font2bitmap.py --font C:/Windows/Fonts/STKAITI.TTF \
    --size 16 --bold 1 --chars "中秋快乐花好月圆玉兔呈祥阖家团圆" --name kai16
```

输出 A8 点阵（每像素 1 字节覆盖度 0..255），体积 = 字数 × 字框边长²。
20 个字约 8KB，**比 LVGL 整套中文字库小两个数量级**——
因为只取了用到的字。

### 🔴 为什么要加描边（--bold 1）

实测不加描边时，PIL 抗锯齿会让**笔画中心也到不了 255**：

| | 满格像素 | 平均覆盖度 |
|---|---|---|
| 不描边 | 15 / 1024 (1.5%) | 156 |
| 描边 1px | 147 / 1024 (14%) | 205 |

后果是上屏后字色永远是"掺了背景色的暗金"，到不了你指定的纯金色。
细笔画的楷体尤其明显。

### 屏上怎么画

```c
BSP_LCD_DrawGlyphA8(x, y, w, h, bm, color, cov);
```

`cov` 是整体覆盖度 0..255，做淡入淡出就靠它。
**CPU 直写，不走 DMA2D** —— 16px 汉字才 256 像素，
DMA2D 的配置+轮询开销比循环本身还大。

---

## 关于 RGB565 字节序

两个脚本输出的都是**标准 RGB565 值**（`0xF800` = 红），按小端存进 FLASH。
这与 `Core/Src/ltdc.c` 里的 `LTDC_PIXEL_FORMAT_RGB565` 匹配。

**如果将来改成 `LTDC_PIXEL_FORMAT_RGB565_SWAPPED`，脚本必须跟着改**，
否则颜色全反（红变蓝、白不变白）。

---

## 约定

| 项 | 规则 |
|---|---|
| 语言 | Python 3（`pip install pyserial pillow matplotlib`） |
| 依赖 | 尽量只用标准库 + 上述三个，别引入重依赖 |
| 目录 | 只读 `../assets/`，输出到 `../BSP/` 或 `../projects/*/App/Src/` |
| 路径 | 用相对路径或命令行参数，**不要硬编码绝对路径** |
| 中文 | 脚本里注释可以写中文，但**输出文件路径不要用中文** |

---

## 运行环境

```bash
# 用托管 Python
C:/Users/26696/.workbuddy/binaries/python/versions/3.13.12/python.exe tools/img2c.py --help

# 或系统 Python（如果装了依赖）
python tools/img2c.py --help
```

---

## 补丁目录

如果不得不给 `Middlewares/Third_Party/` 或 `Drivers/CMSIS/DSP` 里的库打补丁：

```
tools/patches/
├─ lvgl-fix-xxx.patch
└─ README.md          说明每个补丁解决什么问题、对应库版本
```

打补丁的方式：

```bash
cd Middlewares/Third_Party/LVGL
patch -p1 < ../../../tools/patches/lvgl-fix-xxx.patch
```

这样下次升级库时，你知道要重新打哪些补丁。

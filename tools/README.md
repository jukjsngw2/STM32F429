# 辅助脚本

**不是产品代码，是给自己省时间的工具。** 可以随便改，写崩了重写就行。

---

## 计划中的脚本

| 脚本 | 用途 | 用在 | 状态 |
|---|---|---|---|
| `img2c.py` | PNG → LVGL C 数组（批量、可指定格式） | P1、P2 | 待写 |
| `serial_plot.py` | 串口 CSV 实时画图（不用装 SerialPlot） | P1 调四元数 | 待写 |
| `usb_frame_view.py` | P3 上位机：收 Bulk 帧显示画面 | P3 | 待写 |
| `flash.sh` | 一键编译 + 烧录（命令行） | 全部 | 待写 |
| `memtest_log.py` | 解析 SDRAM MemTest 的串口输出 | B0.3 | 待写 |

> **不要提前写这些脚本。** 到需要的时候再写，5 分钟的事。提前写的通常用不上。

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

# 工程目录

**这里放每个能独立编译的 CubeMX 工程。一个子目录 = 一个可以烧进板子的固件。**

---

## 结构

| 目录 | 对应项目 | 状态 | 建它的时机（`[5h]` 节奏） |
|---|---|---|---|
| **仓库根（本目录的上一级）** | **B0 基建验证** | ✅ 已生成、已编译 | — |
| `P1_attitude/` | 3D 体感姿态仪 | 未开始 | 第 8 周 |
| `P2_game/` | 掌上游戏机 | 未开始 | 第 17 周 |
| `P3_usb/` | USB 复合设备 | 未开始 | 第 27 周 |
| `P4_scope/` | 微型示波器 | 未开始 | 第 34 周 |

> **B0 就是仓库根本身。** `STM32F429.ioc`、`CMakeLists.txt`、`Core/`、`Drivers/` 全在最顶层，不在任何子目录里。
>
> P1–P4 建在 `projects/` 下，共享上一级的 `../BSP/`。这样每个新工程到共享层都是**固定的一级距离**：
>
> ```
> projects/P1_attitude/CMakeLists.txt  →  ../../BSP/...   （退两级）
> CMakeLists.txt（B0，仓库根）         →  ../BSP/...      （退一级）
> ```
>
> ⚠️ **注意这个不对称**：B0 在根，退一级；P1–P4 在 `projects/` 下，退两级。抄 CMake 配置时别抄错 —— 这是搬迁后最容易踩的坑。

> **不要一次建完。** 提前建空目录只会让你产生"已经开始了"的错觉。到那一步再建。

---

## 新建工程：用 CubeMX 建，不要 `cp -r`

**这是个反直觉但很重要的结论。**

| 做法 | 结果 |
|---|---|
| `cp -r 仓库根 P1_attitude` | 工程名、`.ioc` 名、生成的**宏前缀 `STM32F429_`**、链接脚本名、`main.c` 里所有引用全要手工改。漏一处就编译错误 |
| **CubeMX 新建** | 从零生成，名字全对。之后只做 3 件事：加 `App/`、改 `CMakeLists.txt`、建业务代码 |

### 标准 9 步

| # | 动作 | 关键点 |
|---|---|---|
| 1 | CubeMX → New Project → 搜 `STM32F429ZITx` | — |
| 2 | **Project Manager → Project 页** | 见下方"两个必查项" |
| 3 | 配时钟树 **168MHz** + 本项目的外设 | **用什么配什么** |
| 4 | **Code Generator 页** | ✅ `Keep User Code` ✅ `Generate peripheral init as pair of .c/.h` |
| 5 | **GENERATE CODE** | — |
| 6 | 建 `App/Inc`、`App/Src`，写 `app_main()` | `main.c` 的 `USER CODE BEGIN 2` 里调一行 |
| 7 | 改 `CMakeLists.txt` 加 `App/` 与 `BSP/` | 见 [docs/03-repo-layout.md](../docs/03-repo-layout.md) 第 5 节 |
| 8 | 编译 → 烧录 → 点灯 | `cmake --preset Debug` → `cmake --build build/Debug` |
| 9 | **commit** | 空工程跑通再写业务 |

### ⚠️ 第 2 步的两个必查项

| 选项 | 必须选 | 不选的后果 |
|---|---|---|
| **Application Structure** | **`Advanced`** | 选 `Basic` 时多个中间件全平铺同级，P2 的 FreeRTOS + FatFs 会分不清谁是谁 |
| **Generate Under Root** | ✅ **勾上** | 不勾代码会生成到 CubeMX 安装目录下的同名文件夹，不是你指定的路径。有人原话："I did not, which wasted me 3 days" |

另外确认 **Toolchain / IDE = `CMake`**（你的 `MY_BOARD` 工程就是 CMake，配 VS Code 扩展用）。

### 第 4 步那个 `pair of .c/.h` 值得单独说

勾上后每个外设生成独立的 `spi.c`/`spi.h`、`fmc.c`/`fmc.h`，函数体从 `main.c` 里搬走。好处：

- `main.c` 不会长成 800 行垃圾场
- BSP 里可以 `#include "fmc.h"` 然后调 `MX_FMC_Init()`，比在 `.c` 里写 `extern void MX_FMC_Init(void);` 干净
- 想单独看"SPI5 怎么配的"直接开 `spi.c`，不用在 `main.c` 里翻

---

## 每个工程的内部结构（CubeMX Advanced 原样）

**四个工程结构完全一致。你在 P1 学的操作，到 P4 直接套。**

```
P1_attitude/
├─ P1_attitude.ioc                       ★ CubeMX 配置，工程的唯一源头，必须提交
├─ .mxproject                            CubeMX 缓存，也提交
├─ CMakeLists.txt / CMakePresets.json    CMake 构建配置，必须提交（要改）
├─ .vscode/                              clangd 索引配置，必须提交
├─ STM32F429ZITX_FLASH.ld                链接脚本，必须提交
├─ README.md                             这个项目：做什么、怎么编译、当前状态 ★ 必须写
│
├─ Core/                                 ┐ CubeMX 拥有
│  ├─ Inc/                               │
│  │  ├─ main.h                          │ **不要在这里放自己的代码**
│  │  ├─ stm32f4xx_hal_conf.h            │
│  │  ├─ stm32f4xx_it.h                  │
│  │  └─ FreeRTOSConfig.h（开了 RTOS 才有）│
│  ├─ Src/                               │
│  │  ├─ main.c                           │
│  │  ├─ stm32f4xx_it.c                   │
│  │  ├─ stm32f4xx_hal_msp.c              │
│  │  ├─ system_stm32f4xx.c               │
│  │  └─ fmc.c spi.c ltdc.c dma2d.c …     │（勾了 pair 才有）
│  └─ Startup/                            │
│     └─ startup_stm32f429zitx.s          │
│                                         ┘
├─ Drivers/                              ┐
│  ├─ CMSIS/                             │ CubeMX 拥有
│  │  ├─ Device/ST/STM32F4xx/            │
│  │  ├─ Include/                        │
│  │  └─ DSP/                            │（用 CMSIS-DSP 时才有）
│  ├─ STM32F4xx_HAL_Driver/              │
│  └─ BSP  ⟶ 链接到 ../../BSP             ← ★ 链接，不是副本
│                                         ┘
├─ Middlewares/                          ┐ CubeMX 拥有
│  └─ Third_Party/                       │
│     ├─ FreeRTOS/                       │（P2 开）
│     ├─ FatFs/                          │（P2 开）
│     └─ LVGL  ⟶ 链接到 ../../Middlewares/Third_Party/LVGL
│                                         ┘
├─ App/                                  ★ 你的业务代码，唯一该写功能的地方
│  ├─ Inc/
│  │  ├─ app_main.h
│  │  ├─ app_config.h
│  │  └─ lv_conf.h                      （P1/P2 用 LVGL 时放这里）
│  └─ Src/
│     ├─ app_main.c                      入口：初始化模块、创建任务
│     ├─ attitude.c                      姿态解算
│     ├─ render3d.c                      3D 渲染
│     └─ task_sensor.c                   采集任务
│
└─ build/ 或 Debug/                      ★ 编译产物，不提交
```

### 三条不容违反的规则

| 规则 | 违反后果 |
|---|---|
| **`Core/` 里不新建文件** | CubeMX 重生成会清掉，可能丢一周代码 |
| **`Core/` 里除 `USER CODE` 段外不改一行** | 同上（`USER CODE` 只保护"行"，不保护"文件"） |
| **`Drivers/BSP` 是链接不是副本** | 副本 = 四份要同步，改 bug 改四遍 |

### 验证分层真的扛住了

新建工程后**必做一次**：

1. `git commit`（先留个后路）
2. 回 CubeMX 改一个无关引脚 → GENERATE CODE
3. 检查 `App/` 里的文件一个都没少、`Drivers/BSP` 链接还在
4. 编译通过

这一步通过，说明你的结构是真的对的。不通过，趁现在只有 3 个文件，赶紧调。

---

## 每个项目的 README 写什么

不要省略。半年后回来，你一定会需要它。

```markdown
# P1 体感姿态仪

**状态**：进行中 / 已完成 / 已归档
**最后更新**：2026-11-15

## 功能
一句话说明这个固件做什么。

## 编译与烧录
- 工具链：VS Code + CMake + Ninja（cube-cmake）
- 编译：`cmake --preset Debug && cmake --build build/Debug`
- 直接 Build → Run，无需额外配置
- 上位机：tools/serial_plot.py（可选）

## 硬件依赖
- 板载：L3GD20（SPI5，CS=PC1）、LTDC 屏、SDRAM（FMC Bank2）
- 外接：MPU6050（I2C1，地址 0x68）

## 复现步骤（换电脑重建时看这个）
1. CubeMX 打开 P1_attitude.ioc
2. GENERATE CODE（Advanced + Generate Under Root 已固化在 .ioc 里）
3. 确认 Drivers/BSP 链接指向 ../../BSP
4. 编译

## 当前指标
- 采样率 200Hz，显示 42fps
- 静止漂移 0.4°/min

## 已知问题
- 快速甩动时有 1 帧延迟

## 入口
app_main() → task_sensor / task_render
```

---

## 归档规则

项目做完了、或者半途放弃了，**不要删**，移到 `archive/`：

```bash
mv projects/P2_game archive/2027-01-P2-game-abandoned
```

并在 `archive/` 的 README 里记一行为什么停。理由：

- 里面的代码是资产，可能以后要用
- "我做了一半放弃的项目"本身就是有用的经验
- 删了就再也想不起来当时卡在哪

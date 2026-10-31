# STM32F429 Discovery · 四大进阶项目路线图

> **当前状态**：CubeMX 工程已生成并编译通过，**本目录即仓库根**，CPU 定在 **168MHz**，工具链 **VS Code + CMake**。

---

## 0. 从哪读起

| 你的状态 | 打开这个文件 |
|---|---|
| 想知道板上有什么、引脚怎么接 | [docs/00-hardware.md](docs/00-hardware.md) |
| 想知道这个工程配得对不对 | [docs/01-myboard.md](docs/01-myboard.md) |
| 要开始写 B0 基建 | [docs/projects/B0-bsp.md](docs/projects/B0-bsp.md) |
| 想规划四个项目的顺序和工期 | [docs/02-roadmap.md](docs/02-roadmap.md) |
| 不知道文件该放哪个目录 | [docs/03-repo-layout.md](docs/03-repo-layout.md) |
| 不知道 Git 该怎么用 | [docs/04-git-workflow.md](docs/04-git-workflow.md) |
| 卡住了想放弃 | [docs/appendix/C-risk-exit.md](docs/appendix/C-risk-exit.md) |
| 要做简历 | [docs/appendix/D-glossary-rubric.md](docs/appendix/D-glossary-rubric.md) |

---

## 1. 已确定的三个前提

这三条是**已经定死的**，后面所有文档都基于它们，不再讨论"要不要改"：

| 项 | 决定 | 影响 |
|---|---|---|
| **CPU 频率** | **168 MHz** | 所有性能基准、SDRAM 带宽（84MB/s）、定时器参数都按 168 算 |
| **工具链** | **VS Code + CMake + Ninja**（`cube-cmake`） | 编译产物在 `build/Debug/`，用 `.vscode` 里的配置 |
| **工程位置** | 仓库根（`D:/workbuddytemp/STM32F429DISCOVERY/MY_BOARD/STM32F429/`） | 工程直接在最顶层，`BSP/`、`docs/` 与 `CMakeLists.txt` 同级 |

### 为什么 168MHz 也没有问题

168MHz 是 **F407 的标准频率**，F429 标称 180MHz。差 7% 影响很小：

| 项 | 168MHz | 180MHz | 差异 |
|---|---|---|---|
| SDRAM 带宽（FMC=HCLK/2） | 84 MB/s | 90 MB/s | -7% |
| 全屏刷新理论上限 | 约 550 fps | 约 590 fps | 都远超 60fps 需求 |
| USB 48MHz 时钟 | ✅ `PLLQ=7` 正好得出 | ❌ 需要额外配 PLLSAI | **168 反而更省事** |

> **168MHz 的一个额外好处**：`PLLQ=7` 直接给出 48.00MHz，USB 时钟天然正确。想跑 180MHz 反而要额外折腾 PLLSAI。**所以这个选择是合理的，不是妥协。**

---

## 2. 仓库结构

```
STM32F429/                      ★ 本目录 = 仓库根 = B0 工程
├─ STM32F429.ioc                CubeMX 工程源头
├─ Core/  Drivers/  Middlewares/  ⛔ CubeMX 拥有，不写自己的代码
├─ CMakeLists.txt / CMakePresets.json / .vscode/ / .clangd
├─ App/                         ★ 你的业务代码（要自己建）
├─ BSP/                         ★ 共享代码（B0 + P1–P4 都用这一份）
├─ docs/                        文档
├─ projects/                    未来的 P1 / P2 / P3 / P4
├─ assets/                      图片、字库、手册
├─ tools/                       脚本
├─ archive/                     归档（含 2026-11-01 的文档备份）
└─ build/                       编译产物，不提交
```

> **注意**：`BSP/` 和 `CMakeLists.txt` 同级，所以 CMake 里引用共享层是 `../BSP/...`（退一级）。P1–P4 建在 `projects/` 下，则要退两级 `../../BSP/...`。

判断文件该放哪 → [docs/03-repo-layout.md](docs/03-repo-layout.md)

---

## 3. 项目顺序与理由

```
B0 基建 ──→ P1 姿态仪 ──→ P2 游戏机 ──→ P3 USB 复合 ──→ P4 示波器
(SDRAM/LCD/LVGL)  (SPI+四元数)  (双缓冲+状态机)  (HID/CDC)   (ADC+DSP)
```

**为什么这个顺序**：B0 是所有项目的共同地基（P1/P2/P4 都要 LCD 和 SDRAM）；P1 最便宜、最快出画面，用来验证 B0 是否有用；P4 放最后因为它复用前面全部成果，且有烧板风险。

每个项目的详细拆解见 `docs/projects/`。

---

## 4. 板卡事实卡

| 项 | 值 |
|---|---|
| 板子 | **MB1075-C01** / STM32F429I-DISC1 |
| MCU | STM32F429ZITx，Cortex-M4F，168MHz（本工程），2MB Flash，256KB SRAM，**有 FPU、无 D-Cache** |
| **陀螺仪** | **L3GD20**（WHO_AM_I = `0xD4`）—— 板上**只有陀螺仪，没有加速度计、没有磁力计** |
| 显示屏 | 2.4" 240×320，ILI9341，**LTDC 并口 RGB**（不是 SPI 屏） |
| SDRAM | 8MB IS42S16400J，FMC Bank2 @ `0xD0000000` |
| ST-LINK | V2-B，带虚拟串口（VCP）→ printf 直接用 VCP，不用买 USB-TTL |

> **引脚分配已验证**：86 个引脚全部核对过，见 [docs/01-myboard.md](docs/01-myboard.md) 第 1 节。

---

## 5. 硬规矩（三条）

| # | 规矩 | 违反后果 |
|---|---|---|
| 1 | **`Core/` `Drivers/STM32F4xx_HAL_Driver/` `Middlewares/Third_Party/` 只点 CubeMX 界面，不写代码** | 重新生成时文件被覆盖/删除，可能丢一周工作 |
| 2 | **业务代码只在 `App/`，共享代码只在 `BSP/`** | 分层崩塌，后面换项目全部重写 |
| 3 | **第三方库（LVGL、CMSIS-DSP）只读，一个字不改** | 升级时修改全丢，且没人记得改过什么 |

详细原因和操作见 [docs/03-repo-layout.md](docs/03-repo-layout.md)。

---

## 6. 目录索引

| 文件 | 内容 |
|---|---|
| [docs/00-hardware.md](docs/00-hardware.md) | 板卡身份、引脚表、三个必须实测的数、官方例程清单 |
| [docs/01-myboard.md](docs/01-myboard.md) | **MY_BOARD 工程核查**：引脚逐个核对、时钟配置、已知问题 |
| [docs/02-roadmap.md](docs/02-roadmap.md) | 四项目路线、Gate 判据、双节奏工期 |
| [docs/03-repo-layout.md](docs/03-repo-layout.md) | 目录分工、CMake 加共享代码、`.gitignore` |
| [docs/04-git-workflow.md](docs/04-git-workflow.md) | Git 命令：初始化、日常三连、分支、tag、回退、五个专属坑 |
| [docs/projects/B0-bsp.md](docs/projects/B0-bsp.md) | 基建：SDRAM / LTDC / DMA2D / 帧率基准 / LVGL |
| [docs/projects/P1-imu-attitude.md](docs/projects/P1-imu-attitude.md) | 3D 姿态仪：SPI + 四元数 + Mahony |
| [docs/projects/P2-handheld-game.md](docs/projects/P2-handheld-game.md) | 掌上游戏机：双缓冲 + 状态机 + FatFS |
| [docs/projects/P3-usb-composite.md](docs/projects/P3-usb-composite.md) | USB 复合设备：HID + CDC |
| [docs/projects/P4-mini-scope.md](docs/projects/P4-mini-scope.md) | 微型示波器：ADC + DMA + CMSIS-DSP FFT |
| [docs/appendix/A-bom.md](docs/appendix/A-bom.md) | 需要买的东西（三档预算） |
| [docs/appendix/B-resources.md](docs/appendix/B-resources.md) | 参考手册章节、固件包路径 |
| [docs/appendix/C-risk-exit.md](docs/appendix/C-risk-exit.md) | 时间盒、降级路径 |
| [docs/appendix/D-glossary-rubric.md](docs/appendix/D-glossary-rubric.md) | 术语、指标测量方法、简历模板 |

---

## 7. 下一步

1. 读 [docs/01-myboard.md](docs/01-myboard.md) —— 了解你现在的工程状态和一个**待处理的 LTDC 时钟问题**
2. 想清楚 P1 要"画面动起来"需要什么 → [docs/projects/B0-bsp.md](docs/projects/B0-bsp.md)
3. 在仓库根建 `App/`，开始写第一行业务代码 → [docs/03-repo-layout.md](docs/03-repo-layout.md) 第 4 节

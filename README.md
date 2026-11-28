# STM32F429 Discovery · 四大进阶项目路线图

> **当前状态**：**B0 基建已完成**（B0.8，commit `de19875`），**G1 判据 9/9 全部通过**。CPU 定在 **168MHz**，工具链 **VS Code + CMake + Ninja**。
> 陀螺仪界面已上板运行：三轴 bar + 300 点 chart，零偏开机自动标定，静置三轴均值归零；HardFault 现场捕获已验证。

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
| 要画扩展底板（电源怎么分、线怎么接） | [docs/05-shield-pcb.md](docs/05-shield-pcb.md) |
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

## 5. 版本基线

| 项 | 值 | 备注 |
|---|---|---|
| 最新里程碑 | **B0.8**（commit `de19875`） | HardFault 捕获验证 + **G1 判据 9/9 通过** |
| CPU | 168 MHz | PLLM=4 / PLLN=168 / PLLP=2 / **PLLQ=7** → USB 48.000 MHz |
| LVGL | v8.3.11 | 池 512 KB @ `0xD0200000`（SDRAM），draw_buf 2×240×40 |
| LTDC 像素时钟 | 6.00 MHz | 271 Hz 刷新，远超 ILI9341 规格，暂不动 |
| L3GD20 | FS=250 dps，**ODR=190 Hz**，BW=12.5 Hz | `CTRL_REG4=0x00` / `CTRL_REG1=0x4F` |
| **FLASH** | **378,428 B (18.04%)** | 零警告（含 HardFault 现场捕获模块） |
| **RAM** | **85,472 B (43.47%)** | 含两块 draw_buf（各 19,200 B） |
| 栈余量 | key **548 B** / heart **1512 B** / touch **504 B** | heart 含 LVGL，1512 B 是 chart 绘制后的实测 |
| flush 耗时 | **80 µs**（DMA2D M2M，240×40） | CPU memcpy 需 100+ µs |

**陀螺仪标定实测**（2026-11-03，本板）：

| 项 | 值 |
|---|---|
| 标定耗时 | 1.2 s（200 点 × 6 ms） |
| 典型零偏 | `+0.026 -0.805 -0.228 dps`（3 / -92 / -26 LSB） |
| 标定可重复性 | `re-probe` 与 `bias` 差 < 0.02 dps（< 1 LSB） |
| 静置残余均值 | X `+0.003` / Y `+0.023` / Z `+0.035` dps，95%CI 全跨 0 |
| 静置噪声标准差 | X 0.160 / Y 0.178 / Z 0.256 dps（**物理底噪，扣不掉**） |

> 🔴 **零偏消除的是"均值"，消不掉"抖动"。** 判据不能写"静止输出 < 0.2 dps"（物理上做不到），
> 正确判据是"静置 30 秒角度变化 < 1°"。详见 [docs/projects/B0-bsp.md](docs/projects/B0-bsp.md) §7.11。

---

## 6. 硬规矩（三条）

| # | 规矩 | 违反后果 |
|---|---|---|
| 1 | **`Core/` `Drivers/STM32F4xx_HAL_Driver/` `Middlewares/Third_Party/` 只点 CubeMX 界面，不写代码** | 重新生成时文件被覆盖/删除，可能丢一周工作 |
| 2 | **业务代码只在 `App/`，共享代码只在 `BSP/`** | 分层崩塌，后面换项目全部重写 |
| 3 | **第三方库（LVGL、CMSIS-DSP）只读，一个字不改** | 升级时修改全丢，且没人记得改过什么 |

详细原因和操作见 [docs/03-repo-layout.md](docs/03-repo-layout.md)。

---

## 7. 目录索引

| 文件 | 内容 |
|---|---|
| [docs/00-hardware.md](docs/00-hardware.md) | 板卡身份、引脚表、三个必须实测的数、官方例程清单 |
| [docs/01-myboard.md](docs/01-myboard.md) | **MY_BOARD 工程核查**：引脚逐个核对、时钟配置、已知问题 |
| [docs/02-roadmap.md](docs/02-roadmap.md) | 四项目路线、Gate 判据、双节奏工期 |
| [docs/03-repo-layout.md](docs/03-repo-layout.md) | 目录分工、CMake 加共享代码、`.gitignore` |
| [docs/04-git-workflow.md](docs/04-git-workflow.md) | Git 命令：初始化、日常三连、分支、tag、回退、五个专属坑 |
| [docs/05-shield-pcb.md](docs/05-shield-pcb.md) | **扩展底板**：实测电压、供电分配、连接器引脚、布局与分级装配 |
| [docs/projects/B0-bsp.md](docs/projects/B0-bsp.md) | 基建：SDRAM / LTDC / DMA2D / 帧率基准 / LVGL |
| [docs/projects/P1-imu-attitude.md](docs/projects/P1-imu-attitude.md) | 3D 姿态仪：SPI + 四元数 + Mahony |
| [docs/projects/P2-handheld-game.md](docs/projects/P2-handheld-game.md) | 掌上游戏机：双缓冲 + 状态机 + FatFS |
| [docs/projects/P3-usb-composite.md](docs/projects/P3-usb-composite.md) | USB 复合设备：HID + CDC |
| [docs/projects/P4-mini-scope.md](docs/projects/P4-mini-scope.md) | 微型示波器：ADC + DMA + CMSIS-DSP FFT |
| [docs/projects/C1-lcd-image-anim.md](docs/projects/C1-lcd-image-anim.md) | 比赛①：图片取模 + 色键叠加 + 30fps 动画 + 黑屏优化 |
| [docs/projects/C2-freertos.md](docs/projects/C2-freertos.md) | 比赛②：FreeRTOS 移植 + 多任务 + 优先级与栈调校 |
| [docs/projects/C3-sdcard-fatfs.md](docs/projects/C3-sdcard-fatfs.md) | 比赛③：SPI TF 卡 + FatFs 文件读写 + 内存配置 |
| [docs/appendix/A-bom.md](docs/appendix/A-bom.md) | 需要买的东西（三档预算） |
| [docs/appendix/B-resources.md](docs/appendix/B-resources.md) | 参考手册章节、固件包路径 |
| [docs/appendix/C-risk-exit.md](docs/appendix/C-risk-exit.md) | 时间盒、降级路径 |
| [docs/appendix/D-glossary-rubric.md](docs/appendix/D-glossary-rubric.md) | 术语、指标测量方法、简历模板 |

---

## 8. 下一步

**B0 已全部闭合**（G1 判据 9/9），当前是 P1 的起点。两条可选路线：

| 路线 | 内容 | 说明 |
|---|---|---|
| **① 进 P1**（推荐） | TIM6 200Hz 硬采样 + 角度积分 + 零速检测 | 第一个能看出漂移的阶段，滤波器参数第一次有客观判据 |
| ② 应用化 Launcher | 主屏图标 + 多屏切换 | 三个接缝已预留（`App_UI_GetScreen` / `g_app_foreground` / 独立 screen 改造点） |

**P1 的首个决策点**：采样用**中断**还是 **DMA**。当前 190Hz、每帧 6 字节（1.2 KB/s），
两种都够用；倾向中断（实现简单、时间戳准），等接 MPU6050 做融合、需要更高采样率时再上 DMA。

P1 的细节 → [docs/projects/P1-imu-attitude.md](docs/projects/P1-imu-attitude.md)
零偏标定怎么做的、踩过哪些坑 → [docs/projects/B0-bsp.md](docs/projects/B0-bsp.md) §7.11
HardFault 现场捕获与 G1 判据 → [docs/projects/B0-bsp.md](docs/projects/B0-bsp.md) §8.3 / §11

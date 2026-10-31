# STM32F429 Discovery · 四大进阶项目路线图

> **一句话结论**：先花 1 周把环境验证干净，再用 2~4 周搭一个共用的 BSP 地基，然后按 **P1 姿态仪 → P2 游戏机 → P3 USB 复合设备 → P4 示波器** 推进。
> 不是四个都做到"深"——**P1、P3 深做**（面试能被追问 20 分钟），**P2 完整做**，**P4 分档做**（画 PCB 可选）。

---

## 0. 从哪读起

| 你的状态 | 打开这个文件 |
|---|---|
| 第一次来，想知道整体怎么走 | 本文件往下读完「路线图」和「Gate 速查」即可，5 分钟 |
| 马上要动手，不知道下周干什么 | [docs/02-schedule.md](docs/02-schedule.md) 找到你所在周次 |
| 板子刚到手，想确认硬件没毛病 | [docs/00-hardware.md](docs/00-hardware.md) 的第 2 节「三个必须实测的数」 |
| 环境还没验证过 | [docs/01-env-setup.md](docs/01-env-setup.md) 五关验证 |
| **已经用 CubeMX 生成了工程，想知道配得对不对** | [docs/MY_BOARD-配置核查.md](docs/MY_BOARD-配置核查.md) 核查报告 + 行动清单 |
| 要建代码目录，不知道文件放哪 | [docs/00-repo-layout.md](docs/00-repo-layout.md) 仓库结构 |
| 卡住了，想放弃 | [docs/appendix/C-risk-exit.md](docs/appendix/C-risk-exit.md) 降级路径 |
| 要做简历 | [docs/appendix/D-glossary-rubric.md](docs/appendix/D-glossary-rubric.md) 简历模板 |

**开工第一件事（今天就做）**：打开官方固件包 `STM32Cube_FW_F4_Vx.x.x/Projects/STM32F429I-Discovery/Applications/`，找到 `FreeRTOS_LCD` 那个工程，编译烧录，看屏幕动起来。这一下同时验证了工具链、下载器、LCD、SDRAM、RTOS 五条链路。

---

## 0.1 仓库结构一览（CubeMX 原生风格）

工程用 CubeMX 生成，所以目录按 CubeMX 的规矩来。**核心只有一条**：CubeMX 拥有 `Core/` `Drivers/STM32F4xx_HAL_Driver/` `Middlewares/`，你自己的代码一行都不能进这三个地方。

```
STM32F429DISCOVERY/
├─ README.md              本文件：总入口
├─ progress.md            进度记录
├─ .gitignore             ★ 已配好，挡住编译产物和中文"副本"文件
│
├─ docs/                  【文档】路线图、实操、附录（你正在看的这些）
│
├─ projects/              【工程】一个子目录 = 一个 CubeMX 工程（Advanced 结构）
│  ├─ B0_base/            CubeMX 生成，B0 的宿主工程
│  ├─ P1_attitude/        ┐
│  ├─ P2_game/            │ 四个项目，内部结构完全一致
│  ├─ P3_usb/             │
│  └─ P4_scope/           ┘
│     └─ 每个工程内部：Core/{Inc,Src,Startup} + Drivers/ + Middlewares/ + App/
│
├─ BSP/                   ★ 共享代码，四个工程链接同一份（改一次全生效）
│  ├─ u429_disco_01/      板级驱动（绑引脚）
│  ├─ Components/         芯片级驱动，一个芯片一个文件夹（l3gd20/、ili9341/）
│  └─ Framework/          日志、帧率、内存池、事件、HardFault、LVGL 移植层
│
├─ Middlewares/Third_Party/LVGL/   ★ 仓库级中间件（15MB，共用一份）
│
├─ assets/                【资料】图片、字库、数据手册、原理图、3D 模型
├─ tools/                 【脚本】img2c.py、上位机等
└─ archive/               【归档】不维护但不想删的代码
```

**一张表分清归属**：

| 目录 | 归属 | 你能做什么 |
|---|---|---|
| `Core/` `Drivers/CMSIS/` `Drivers/STM32F4xx_HAL_Driver/` `Middlewares/Third_Party/{FreeRTOS,FatFs}` | **CubeMX** | 只点界面，改配置后重新生成。⚠️ **不新建文件、不改其他行** |
| `App/` | **你（工程私有）** | 随便写业务、算法 |
| `BSP/` | **你（跨工程共享）** | 随便写驱动、工具 |
| `Middlewares/Third_Party/LVGL/` `Drivers/CMSIS/DSP/` | **别人** | 只读，一个字不改 |

**一句话记忆**：**CubeMX 的地盘只点界面；`App` 写业务；`BSP` 写能力；第三方库只读；`archive` 不删。**

为什么叫 `BSP/` 而不是 `shared/`、`Advanced` 结构怎么选、链接文件夹怎么建、`.ioc` 为什么必须提交——全部见 [docs/00-repo-layout.md](docs/00-repo-layout.md)。

> 目录现在只有 `docs/` 是真有内容的，其余是**空骨架 + 说明文件**。按路线图到点再建，别一次建完。哪个阶段该建什么见 repo-layout 第 8 节。
>
> ⚠️ **建第一个工程时必查两项**：Application Structure 选 **`Advanced`**；勾上 **"Generate Under Root"**（不勾会生成到 CubeMX 安装目录下）。

---

## 1. 路线图总览

```mermaid
graph LR
    G0["G0 环境验证<br/>1 周"] --> B0["B0 基建 BSP<br/>SDRAM/LTDC/DMA2D/LVGL"]
    B0 --> P1["P1 3D 姿态仪<br/>SPI + 四元数"]
    P1 --> P2["P2 掌上游戏机<br/>双缓冲 + 状态机"]
    P1 --> P3["P3 USB 复合设备<br/>HID + CDC"]
    P2 --> P4["P4 微型示波器<br/>ADC+DMA + FFT"]
    B0 -.复用: 帧缓冲/帧率/输入.-> P4
    P1 -.复用: 零偏/滤波.-> P3
    P1 -.复用: 编码器输入.-> P4
```

**为什么是这个顺序（和大多数人想的不一样）**

1. **B0 必须在最前面**。SDRAM、LTDC、DMA2D、帧率基准是 P1/P2/P4 三个项目共用的地基。地基不先打，后面每个项目都要重写一遍驱动。
2. **P1 第二个**。它硬件零成本，是用最小代价把 B0 打磨稳定的"试金石"——一个项目就能跑通整条显示链路。而且它的滤波成果能直接复用到 P3。
3. **P2 第三个**。它是纯"系统集成"型项目，工作量大但没有全新知识点，等 BSP 稳定后再上，避免边写游戏边改驱动。
4. **P3 第四个**。USB 相对独立，放在这里可以换换脑子，也避免 USB 调试和 SDRAM 带宽问题叠加成一团乱麻。
5. **P4 最后**。难度最高、要买硬件、有烧板风险，而且它复用前面所有成果（帧缓冲、帧率经验、编码器输入）。

> 想过早点看到 USB 效果？可以改成 B0 → P1 → P3 → P2 → P4。代价是 P2 的跨度拉长，且 SDRAM 经验没巩固就去做 P4。

---

## 2. Gate 速查表（打勾推进）

判据全部是数字，每项都能在 10 分钟内复现。**不满足就不往下走**，否则后面会在错误的假设上越走越深。

| Gate | 判据（全部满足才算过） | 5h/周累计 | 25h/周累计 | 通过 |
|---|---|---|:---:|
| **G0** 环境 | ① Build+Download 无错；② 官方 FreeRTOS_LCD Demo 连跑 5min 不花屏不死机；③ printf 每秒 ≥1 行；④ 能断点暂停 + Watch 变量；⑤ 工具链版本号已抄进本文件第 5 节 | 第 1 周 | 第 1 周 | ☐ |
| **G1** BSP | ① SDRAM 全片 8MB MemTest 通过；② 色条/棋盘格/坐标点三张测试图全对；③ `fps_probe` 测出三组 fps 并落表；④ LVGL 一个页面 ≥30fps；⑤ 人为触发 HardFault 能被日志抓到；⑥ app 层代码里搜不到 `HAL_` 直调 | 第 8 周 | 第 3 周 | ☐ |
| **P1-MVP** | 陀螺仪 WHO_AM_I 与板型匹配；能积分出角度；3D 线框立方体转向方向正确；≥30fps；连跑 10min 不宕 | 第 13 周 | 第 5 周 | ☐ |
| **P1-优秀** | 接入外部 IMU 做四元数融合；静止 5min 欧拉角漂移 <2°；静止时角速率输出 <0.5°/s；200Hz 采样 + CSV 记录可导出 | 第 16 周 | 第 6 周 | ☐ |
| **P2-MVP** | 一个完整可玩小游戏（有开始/结束界面）；快速移动元素时无撕裂；按键和编码器都能操作；≥30fps | 第 23 周 | 第 8 周 | ☐ |
| **P2-优秀** | SD 卡存档断电可恢复；状态机无卡死；所有任务栈余量 ≥20%；SD 热插拔不崩 | 第 26 周 | 第 9 周 | ☐ |
| **P3-MVP** | 同一根 USB 线枚举出 HID 鼠标 + COM 口；倾斜板子光标能移动、静止不漂；CDC 回环通 | 第 31 周 | 第 11 周 | ☐ |
| **P3-优秀** | `USBView` 检查描述符合法；Bulk 连传 10min 零丢包；Python 上位机显示画面 ≥5fps；双线供电实测记录 | 第 33 周 | 第 12 周 | ☐ |
| **P4-MVP** | 板上 PWM 出 1kHz 方波，屏幕波形稳定不抖不滚；频率读数误差 <2%；零丢点 | 第 38 周 | 第 13 周 | ☐ |
| **P4-优秀** | ≥500kSps 零丢点；FFT 频谱 1kHz 峰值位置正确；峰峰值误差 <3%；编码器可调时基 | 第 41 周 | 第 14 周 | ☐ |
| **G-Final** | 四个项目各一段 ≤2 分钟演示视频 + 一篇 500 字技术总结；简历里每句话都有数字 | — | — | ☐ |

依赖关系：`G0 → G1 → P1-MVP`；`P3` 需要 `P1-MVP`（复用滤波）；`P4` 需要 `G1 + P2-MVP`（复用输入和帧率经验）。

---

## 3. 本周任务模板（每周日晚上填一次）

| 项 | 内容 |
|---|---|
| 当前阶段 | 例：B0.3 SDRAM 驱动 |
| 本周目标（一句话） | 例：SDRAM 全片 MemTest 通过 |
| 具体任务 | 1. …　2. …　3. … |
| 验收（怎么算完成） | 例：串口打印 `MemTest PASS, 8MB @0xD0000000` |
| 预计 / 实际工时 | 6h / 7.5h |

历史记录写到 `progress.md`。

---

## 4. 技术事实速查卡（不用翻手册）

| 项 | 事实 |
|---|---|
| MCU | STM32F429ZIT6，Cortex-M4F，180MHz，2MB Flash，256KB SRAM，**无 D-Cache** |
| 陀螺仪 | **你的板（MB1075-C01）= L3GD20**，WHO_AM_I = **`0xD4`**。E01 版才是 I3G4250D（`0xD3`）——照抄新版教程会校验失败 |
| 陀螺仪接口 | **SPI5**：SCK=PF7、MISO=PF8、MOSI=PF9、CS=PC1（软件片选）、INT1=PA1、INT2=PA2 |
| 陀螺仪量程 | ±245 / ±500 / ±2000 dps，对应灵敏度 8.75 / 17.5 / 70 LSB·dps⁻¹ |
| **关键限制** | 板上**只有陀螺仪，没有加速度计**。纯积分必然漂移，这是物理，不是调参能解决的 |
| LCD | 2.4" 240×320，ILI9341 控制器 + **RGB 并口，由 LTDC 驱动**（不是 SPI 屏！） |
| SDRAM | 8MB IS42S16400J，**FMC Bank2，基址 `0xD0000000`** |
| 帧缓冲算账 | 240×320×2B = **150KB**/帧；双缓冲 300KB **塞不进 256KB SRAM** → 必须放 SDRAM |
| USB | CN6 micro-AB，USB OTG **全速 FS**，内建 PHY。**FS 没有等时端点**，所以"副屏"只能走 Bulk |
| USB 接线 | 板上只有一个 micro-AB 给设备用，**调试另需一根线接 ST-LINK 口**（两个口都要插） |
| ST-LINK | MB1075-C01 上是 **V2-B**，带**虚拟串口（VCP）** → G0 的 printf 直接用 VCP，不用买 USB-TTL |
| 板载输入 | 只有 1 个 User 按键 + 1 个复位键（**无触摸**）→ 做游戏机必须外接输入 |
| ADC | 12-bit，ADCCLK ≤ 36MHz；靠 TIM 触发 + **DMA2 双缓冲**才可能零丢点；输入**严禁超 3.3V** |
| 数学库 | CMSIS-DSP：FFT 用 `arm_rfft_fast_f32` → `arm_cmplx_mag_f32`；FPU 编译选项 `-mfpu=fpv4-sp-d16 -mfloat-abi=hard` |

---

## 5. 我的版本基线（填完别删，所有坑都和版本强相关）

| 项 | 版本号 | 填写日期 |
|---|---|---|
| 开发板型号（丝印） | **MB1075-C01** / STM32F429I-DISC1 | 2026-10-31 |
| STM32CubeIDE 或 Keil MDK | | |
| STM32CubeMX | | |
| STM32Cube_FW_F4 固件包 | 例：V1.28.0 | |
| ST-LINK 固件版本 | | |
| LVGL（选定 v8 或 v9，只选一个） | | |
| FreeRTOS 内核版本 | | |
| CMSIS-DSP 版本 | | |

---

## 6. 目录索引

| 文件 | 内容 |
|---|---|
| [docs/MY_BOARD-配置核查.md](docs/MY_BOARD-配置核查.md) | ★ **已有工程核查报告**：引脚全对、时钟两处必改（168→180MHz、LTDC 271Hz→60Hz）、行动清单 |
| [docs/00-repo-layout.md](docs/00-repo-layout.md) | **仓库结构与工程分类（CubeMX 风格）**：谁拥有哪个目录、`App`/`BSP` 怎么分、链接文件夹怎么建、`.gitignore` |
| [docs/00-hardware.md](docs/00-hardware.md) | 板卡身份核对、三个必须实测的数、引脚对照表、官方例程清单 |
| [docs/01-env-setup.md](docs/01-env-setup.md) | G0 五关验证、失败模式排查表 |
| [docs/02-schedule.md](docs/02-schedule.md) | 双节奏工期矩阵、节奏切换规则 |
| [docs/projects/B0-bsp.md](docs/projects/B0-bsp.md) | 基建工程 B0.1–B0.10，帧率基准，LVGL 移植 |
| [docs/projects/P1-imu-attitude.md](docs/projects/P1-imu-attitude.md) | 3D 体感姿态仪 |
| [docs/projects/P2-handheld-game.md](docs/projects/P2-handheld-game.md) | 掌上游戏机 |
| [docs/projects/P3-usb-composite.md](docs/projects/P3-usb-composite.md) | USB 复合设备（空中鼠标 + 副屏） |
| [docs/projects/P4-mini-scope.md](docs/projects/P4-mini-scope.md) | 微型数字示波器 |
| [docs/appendix/A-bom.md](docs/appendix/A-bom.md) | 采购清单与预算档位 |
| [docs/appendix/B-resources.md](docs/appendix/B-resources.md) | 手册章节、官方例程路径、开源库 |
| [docs/appendix/C-risk-exit.md](docs/appendix/C-risk-exit.md) | 风险退出、降级路径、原表勘误对照 |
| [docs/appendix/D-glossary-rubric.md](docs/appendix/D-glossary-rubric.md) | 术语表、验收口径、简历模板 |
| [progress.md](progress.md) | 已完成的 Gate 与耗时记录 |

---

## 7. 三条硬规矩

1. **每完成一个 Gate 就提交一次 Git**，并在 `progress.md` 记一行。代码写崩能回退，比什么都重要。
2. **不要跳过 B0 直接写项目**。省下的两天，会在后面用两周还回来。
3. **不要同时看两个版本的教程**。LVGL v8 和 v9、F429 和 F407、HAL 库和标准库——混着看是新手最大的时间黑洞。选定一个，遇到不符的先怀疑版本。

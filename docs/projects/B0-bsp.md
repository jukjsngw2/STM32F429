# B0 · 基建工程（最关键的一章）

**本章解决你的什么问题**：保证后面四个项目"只写业务逻辑，不重写驱动"。B0 做完一次，P1/P2/P4 全部站在上面。

- **B0-min**（必做，B0.1–B0.6）：骨架、时钟、SDRAM、LCD、DMA2D、帧率基准 → 满足 G1 判据
- **B0-full**（B0.7–B0.10）：LVGL、日志、输入、RTOS 基线 → 与 P1 并行补全

> 为什么分两档：如果一开始就要求做完 10 个子模块才看到东西，`[5h]` 节奏下要 7 周。人在第 3 周就会怀疑人生。先 6 周多出画面，剩下的边用边补。

---

## 1. 工程分层（B0.1）

### 1.1 目录结构

> **完整仓库结构与 CubeMX 规则见 [03-repo-layout.md](../03-repo-layout.md)**。这里只展开 B0 负责创建的部分。
>
> 一句话分工：**CubeMX 的地盘只点界面；`App` 写业务；`BSP` 写能力；第三方库只读。**

B0 的第一步不是写代码，是**建 `projects/B0_base/` 这个 CubeMX 工程**，然后往外长出共享层：

```
STM32F429DISCOVERY/
├─ projects/B0_base/                     ← CubeMX 生成（Advanced 结构），B0 的宿主工程
│  ├─ B0_base.ioc  .mxproject  .project  .cproject  *.ld
│  ├─ Core/Inc/  Core/Src/  Core/Startup/       ← CubeMX 拥有，不写代码
│  ├─ Drivers/
│  │  ├─ CMSIS/  STM32F4xx_HAL_Driver/         ← CubeMX 拥有
│  │  └─ BSP  ⟶ 链接到 ../../BSP               ← 不复制，链接
│  ├─ Middlewares/Third_Party/                 ← CubeMX 拥有（FreeRTOS 等）
│  └─ App/Inc/  App/Src/                       ← 只放 B0 的验证代码（main 里的测试本身）
│
├─ BSP/                                  ★ B0 的主要产出（共享，四个工程都用）
│  ├─ u429_disco_01/                     ← 板级驱动：绑定本板引脚（板名与丝印一致）
│  │  ├─ Inc/  bsp.h  bsp_err.h  bsp_clock.h  bsp_sdram.h  bsp_lcd.h
│  │  │        bsp_dma2d.h  bsp_gyro.h  bsp_key.h  bsp_encoder.h  bsp_sd.h  bsp_usb.h
│  │  └─ Src/  对应的 .c
│  ├─ Components/                        芯片级驱动：与引脚无关（仿 ST 官方 BSP 布局）
│  │  ├─ l3gd20/inc/ src/              只依赖 SPI 读写回调（C01 板就是它）
│  │  └─ ili9341/inc/ src/
│  └─ Framework/                         通用工具，跨项目复用
│     ├─ Inc/  log.h  fps_probe.h  mem_pool.h  event.h  fault.h
│     ├─ Src/
│     └─ Src/port/                       lv_port_disp.c  lv_port_indev.c  diskio.c
│
└─ Middlewares/Third_Party/LVGL/         ★ 仓库级（共用一份，链接进各工程）
```

**为什么 `BSP/` 在仓库根、不在工程里**：四个工程引用同一份源码，改一次全部生效。本工程用 **CMake**，所以接法就是在 `CMakeLists.txt` 的 `target_sources()` / `target_include_directories()` 里加相对路径——纯文本，比 IDE 的链接文件夹更透明、更好版本控制。具体写法见 [03-repo-layout.md 第 5 节](../03-repo-layout.md)。

**为什么叫 `BSP/` 不叫 `shared/`**：CubeMX / ST 官方就叫这个。固件包里每块官方板都有 `Drivers/BSP/STM32F429I-Discovery/`，芯片驱动都在 `Drivers/BSP/Components/<chip>/`。照抄名字，等于免费继承整条 ST 生态的命名约定，你以后看任何 ST 文档都能对上号。

### 1.2 分层铁律

| 规则 | 为什么 |
|---|---|
| **`Core/` 里除 `USER CODE` 段外一个字不写** | CubeMX 重生成会覆盖，这是铁律（见 repo-layout 第 1 节） |
| **`App/` 里不允许出现 `HAL_` 直调** | 换芯片/换库时只改 `BSP/`，App 不动 |
| **`BSP/Components/` 不引用 HAL，只依赖回调** | 同一颗陀螺仪换到 F1 上也能用 |
| **`BSP/<板名>/` 可以直调 HAL** | 这一层就是绑硬件的 |
| **所有函数返回统一错误码 `bsp_err_t`** | 避免 `void` 函数静默失败 |

```c
// BSP/u429_disco_01/Inc/bsp_err.h
typedef enum {
    BSP_OK          =  0,
    BSP_ERR_PARAM   = -1,
    BSP_ERR_IO      = -2,
    BSP_ERR_TIMEOUT = -3,
    BSP_ERR_BUSY    = -4,
} bsp_err_t;
```

> G1 判据里的"app 层搜不到 `HAL_`"就是用这条规则检查的。在第 6 周跑一次：
> ```bash
> grep -r "HAL_" projects/P1_attitude/App/     # 应该 0 结果
> grep -r "stm32f4xx" BSP/Components/          # 应该 0 结果
> ```

### 1.3 新建一个项目时的标准动作

**不要 `cp -r` 复制旧工程**——工程名、`.ioc` 名、生成的宏前缀（`B0_BASE_`）、链接脚本名全要手工改，漏一个就编译错误。

**用 CubeMX 新建，只做 3 件事接上共享层。** 完整清单：

| # | 动作 | 说明 |
|---|---|---|
| 1 | CubeMX → New Project → `STM32F429ZITX` | 不要从别的工程复制 |
| 2 | Project Manager → Project 页：<br>· Project Name = `P1_attitude`<br>· Location = `…/projects`<br>· **Application Structure = `Advanced`**<br>· Toolchain = `CMake`<br>· ✅ **Generate Under Root** | Advanced 才能在多中间件时理清目录；Generate Under Root 不勾会生成到 CubeMX 安装目录下（有人为此浪费 3 天）；Toolchain 必须选 **CMake**，与 B0 工程保持一致 |
| 3 | 配时钟树 **168MHz** + 本项目要用的外设 | **用什么配什么**，别把四个项目的外设全配上 |
| 4 | Code Generator 页：<br>✅ `Keep User Code when re-generating`<br>✅ `Generate peripheral init as pair of .c/.h` | 第二个选项让 `main.c` 不长成 800 行垃圾场 |
| 5 | **GENERATE CODE** | — |
| 6 | 编辑 `CMakeLists.txt`，用 `target_sources()` 挂进 `../../BSP` | 见 [03-repo-layout.md 第 5 节](../03-repo-layout.md)，已给完整模板 |
| 7 | 重跑 `cmake --preset Debug` | 改了 CMakeLists 必须重配置，不能只 build |
| 8 | 建 `App/Inc`、`App/Src`，写 `app_main()` | 在 `main.c` 的 `USER CODE BEGIN 2` 里调一行 |
| 9 | 编译 → 烧录 → 点灯 → **commit** | 空工程跑通再写业务 |

**第 3 步的常见错误**：在 P1 工程里把 SPI/I2C/ADC/USB/SD 全配上"以后可能用得到"。结果是 CubeMX 生成了几百行用不到的初始化代码，编译变慢，引脚冲突排查变难。**用什么配什么。**

**第 6 步之后必须验一次**：回 CubeMX 改个引脚 → 重新生成 → 看 `App/` 里的文件是不是一个都没少。这是"分层真的扛住了"的唯一实证（对应 repo-layout 第 10 节验收第 6 项）。

### 1.4 B0 里哪些代码放哪

B0 会写不少文件，放错地方后面很麻烦。对照这张表：

| B0 子模块 | 产出文件 | 放哪 |
|---|---|---|
| B0.2 时钟 | `bsp_clock.c/h`（验证函数）+ `MX_*_Clock_Config`（CubeMX 生成） | `BSP/u429_disco_01/` + `Core/Src/main.c` |
| B0.3 SDRAM | `bsp_sdram.c/h`（含 `memtest`）；`MX_FMC_Init()` | `BSP/u429_disco_01/` + `Core/Src/*.c` |
| B0.4 LTDC | `bsp_lcd.c/h`；`MX_LTDC_Init()` | 同上 |
| B0.5 DMA2D | `bsp_dma2d.c/h` | `BSP/u429_disco_01/` |
| B0.6 帧率 | `fps_probe.c/h` | `BSP/Framework/` |
| B0.7 LVGL | `lv_port_disp.c`、`lv_port_indev.c`、`lv_conf.h` | `BSP/Framework/Src/port/` + `lv_conf.h` 放 `App/Inc/` |
| B0.8 日志 | `log.c/h`、`fault.c/h` | `BSP/Framework/` |
| B0.9 输入 | `bsp_key.c/h` | `BSP/u429_disco_01/` |
| B0.10 RTOS 基线 | `app_main.c`（任务骨架） | `App/Src/` |

**注意 B0.2 和 B0.3 的"两半"**：外设初始化 `MX_FMC_Init()` 必然在 `Core/Src` 里（CubeMX 生成的），而你的封装 `bsp_sdram_init()` / `bsp_sdram_memtest()` 在 `BSP/` 里。**`bsp_sdram_init()` 内部调用 `MX_FMC_Init()`**——这是唯一允许的跨层方式，别把 `MX_*_Init()` 抄一份到 BSP 里。

---

## 2. 时钟基线（B0.2）

**目标**：SYSCLK = **168MHz**（已确定，见 [README](../../README.md) 第 1 节），确认各总线不超上限。

| 时钟 | 上限 | 本工程值 | 说明 |
|---|---|---|---|
| SYSCLK | 180MHz | **168MHz** | HSE 8MHz → PLL：**M=4, N=168, P=2** |
| AHB (HCLK) | 180MHz | **168MHz** | AHB 分频 = 1 |
| APB1 (PCLK1) | 45MHz | **42MHz** | 分频 = 4（168/4），**有 3MHz 裕量** |
| APB2 (PCLK2) | 90MHz | **84MHz** | 分频 = 2 |
| APB1 定时器 | 90MHz | **84MHz** | 定时器时钟 = PCLK1 × 2 |
| APB2 定时器 | 180MHz | **168MHz** | 定时器时钟 = PCLK2 × 2 |
| **SDRAM (FMC)** | — | **84MHz** | FMC 时钟 = HCLK/2 |
| **USB 48MHz** | — | **48.00MHz** | `PLLQ=7` → 336/7，精确 |
| LTDC 像素时钟 | — | **待修** | 当前 25MHz(271Hz)，应为 ~5.5MHz(60Hz)，见 [01-myboard.md](../01-myboard.md) 第 3 节 |

**验收**：串口打印 `HAL_RCC_GetSysClockFreq()`，读回 **168000000**。

> **为什么 168 而不是 180**：USB 时钟用主 PLL 的 `PLLQ=7` 直接得 48.00MHz，跑 180MHz 反而要额外配 PLLSAI。差异只有 7%，且所有 ST 官方 F429I-Discovery 例程都基于 168MHz，抄参数时不会对不上。

**常见坑**：

| 现象 | 原因 | 处理 |
|---|---|---|
| 打印出 16000000 | HSE 没启用，跑在 HSI 上 | CubeMX 的 RCC 里选 Crystal/Ceramic Resonator |
| 打印出 180000000 | 改成了 F429 标称频率 | 本项目定的是 168MHz，改回 PLLN=168 |
| 系统卡死在 `HAL_RCC_OscConfig` | HSE 起振失败（晶振虚焊 / 负载电容问题） | 先用 HSI 绕过，或换板 |
| SPI/ADC 速度不对 | 忘了 APB 分频对定时器是 ×2 | 查参考手册对应外设的时钟源表 |
| USB 不识别 | `PLLQ` 不是 7 | 168MHz 下 PLLQ=7 恰好 48MHz，别改 |

---

## 3. SDRAM 驱动与自检（B0.3）

### 3.1 参数（IS42S16400J，8MB）

| 参数 | 值 | 说明 |
|---|---|---|
| 基址 | `0xD0000000` | FMC Bank2 |
| 容量 | 8 MB (64Mbit) | = 1M × 16bit × 4 bank |
| 数据宽度 | **16 bit** | `FMC_SDCR_MWID_0` |
| 行地址位宽 | **12 bit** (4096 行) | `FMC_SDCR_NR_0` |
| 列地址位宽 | 8 bit (256 列) | |
| Bank 数 | **4** | `FMC_SDCR_NB` |
| CAS 延迟 | **3** | `FMC_SDCR_CAS_2`（84MHz 下用 3） |
| 芯片实际速度等级 | **-7（143MHz）** | 丝印可能是 `-7` 或 `-7E`；跑 84MHz 有充足裕量 |

> **地址范围只有一个标准**：`0xD0000000` 起，连续 **8MB**（到 `0xD07FFFFF`）。不用去推导行/列/bank 怎么组合——跑 MemTest 全片通过就是唯一判据，算错了会立刻表现为"后半段出错"。

> **不要自己算时序**。直接打开固件包 `Examples/FMC/FMC_SDRAM`，抄它的 `MX_FMC_Init()` 和初始化序列。这是本章唯一值得"抄"的地方——时序参数算错会让你花两天排查随机位翻转。

### 3.1.1 先理解 SDRAM 是什么（不看这段，后面全是背参数）

SDRAM 内部每个 bit 是**一个小电容 + 一个晶体管**。电容会漏电，几毫秒就漏光。
所以它必须**周期性刷新**（重新充电）——这是 SDRAM 与 SRAM/Flash 最本质的区别。

这带来两个直接后果，也是所有坑的来源：

| 后果 | 表现 |
|---|---|
| **上电状态完全未知** | 刷新计数器没配、bank 可能是打开的、模式寄存器是随机值 → 必须先跑一段固定流程把它带到已知状态（见 3.2） |
| **不刷新就丢数据** | 刷新太慢 → 数据慢慢烂掉 → 表现为"跑几小时后偶发死机"，极难排查（见下方刷新计数器） |

**地址怎么组织**（理解这个才看得懂为什么容量是 8MB）：

```
4 个 bank × 4096 行 × 256 列 × 16 bit
= 4 × 4096 × 256 × 2 字节
= 8 MB
```

FMC 把三个维度拆成不同的引脚：

| 维度 | 引脚 | 数量 | 说明 |
|---|---|---|---|
| bank | BA0 / BA1 | 2 根 | PG4 / PG5 |
| 行 (row) | A0~A11 | 12 根 | PF0-PF5, PF12-PF15, PG0, PG1 |
| 列 (col) | A0~A7 | 8 根 | ⚠️ **与行共用引脚**，靠 RAS/CAS 信号区分 |
| 数据 | D0~D15 | 16 根 | PD / PE |

> ⚠️ **行和列共用 A0~A7** 这件事新手最容易懵：SDRAM 先送行地址（RAS 拉低）锁存，
> 再送列地址（CAS 拉低）——同一组引脚在不同时刻含义不同。这是 SDRAM 为了省引脚
> 做的时分复用。**从 CPU 看它就是一段平坦内存**，FMC 硬件自动拆分，我们不用管。

### 3.2 初始化序列（6 步，顺序不能乱）

每一步为什么必须做、跳过会怎样，见 `bsp_sdram.c` 里 `sdram_powerup_sequence()` 的逐行注释。

| 步 | 命令 | 作用 | 跳过会怎样 |
|---|---|---|---|
| 0 | `MX_FMC_Init()` | 配 GPIO 复用 + SDCR/SDTR 时序寄存器 | 根本没有 SDRAM 外设，全 0 或 BusFault |
| 1 | `CLK_ENABLE` | 输出 SDCLK，把 CKE 拉高让芯片"醒过来" | 后面所有命令被无视 |
| 2 | **等 ≥100µs** | 等内部稳压器和时钟树稳定 | 刚才那条命令可能被吞掉，表现为"偶尔能跑偶尔不能" |
| 3 | `PALL` | 预充电所有 bank，关闭所有打开的行 | 刷新命令被忽略或行为未定义 |
| 4 | `AUTOREFRESH` ×4 | 把电容充满，建立初始数据 | 读出来是随机值，自测大面积失败 |
| 5 | `LOAD_MODE` | 写模式寄存器（突发长度 / CAS 延迟） | SDRAM 用随机值工作，跟 FMC 预期对不上，**读回数据整体错位** |
| 6 | `ProgramRefreshRate` | 设置刷新计数器，让硬件自动持续刷新 | 短时间看着正常，几毫秒后数据开始丢失 |

> ⚠️ **顺序不能调换**。后一步依赖前一步留下的状态：
> 没关门（PALL）就不能刷新；没刷新就不能写模式寄存器。

#### 🔴 刷新计数器：本章最容易照抄翻车的地方

刷新间隔由 JEDEC 规定：**64ms 内刷新 8192 次** → 本板 4096 行 → **每 15.625µs 刷新一行**。

HAL 的计算公式：

```
COUNT = (刷新间隔 × SDRAM 时钟频率) - 20
```

`-20` 补偿从计数器重装到刷新命令真正发出的内部延迟（20 个时钟）。

| | 官方例程 | **本工程** |
|---|---|---|
| CPU 主频 | 180 MHz | **168 MHz** |
| SDRAM 时钟（HCLK/2） | 90 MHz | **84 MHz** |
| 计算 | 15.625µs × 90M - 20 | 15.625µs × 84M - 20 |
| | = 1406 - 20 = **1386** | = 1312 - 20 = **1292** |
| 十六进制 | `0x056A` | **`0x050C`** |

**如果照抄 `0x056A`**：实际刷新间隔变成 `1406 / 84MHz = 16.74µs`，比标准慢 **7%**。
短时间没事，长时间运行会累积漏电导致**随机位翻转**——症状是"跑几小时后偶发死机/花屏"。

#### 模式寄存器值：`0x0231`（照官方）

| 位 | 名称 | 值 | 含义 |
|---|---|---|---|
| 2:0 | Burst Length | `0b001` | 突发长度 2 |
| 3 | Burst Type | 0 | 顺序（非交错） |
| 6:4 | **CAS Latency** | `0b011` | **3 个时钟** |
| 8:7 | Op Mode | `0b00` | 标准操作 |
| 9 | Write Burst | 1 | 单次写（读突发、写单次） |

拼起来 `0b10_0011_0001 = 0x0231`。

> 🔴 **CAS Latency 必须与 `fmc.c` 里的 `CASLatency = FMC_SDRAM_CAS_LATENCY_3` 一致**。
> 这里写 2 而 FMC 按 3 去等数据，读回来会整体错位一个时钟——表现为数据全错或全 0。

### 3.3 MemTest（验收关键）

分**三项**，不是简单地"写一遍读一遍"。原因：一个"写-读-比对"只能回答对/错，
说不出**错在哪**。SDRAM 是 38 根线并行的总线，不同接错方式表现完全不同：

| 现象 | 可能原因 | 对应测试 |
|---|---|---|
| 某个固定位永远是 0 或 1 | 数据线粘连 / 虚焊（占绝大多数） | ① 数据线 |
| 高低地址读到同一个值 | 地址线短路 / 行地址没接上 | ② 地址线 |
| 随机的零星位错 | 刷新太慢 / 时序参数不对 | ③ 走位 |

**① 数据线测试 —— 查"粘位"**

用 4 个图案轮流写满全片再读回：`0x0000` / `0xFFFF` / `0x5555` / `0xAAAA`。
每个图案让 16 根线处于不同组合，任何一根线焊死，4 个图案中必有一个对不上。

**② 地址线测试 —— 查"地址混叠"（经典"走 1"算法）**

在地址 `2^n` 处写标记值，然后扫全片看有没有被连带写入：

```
如果 A10 和 A11 短路 → 写 0x400（A10=1）时，0x800（A11=1）也被写
                      → 读 0x800 读到标记值，立刻暴露
```

必须先清零全片作为基准，否则区分不出"没被写"和"被误写"。
本板 8MB = 23 根地址线，循环 23 次覆盖全部。

**③ 走位测试 —— 查时序/刷新**

每个地址写入自己的索引值（截断到 16 位），全片读回比对。
用变化的图案而非固定值，能暴露刷新不及时导致的随机丢位、相邻单元干扰。

**判据**：三项全过，串口打印 `SDRAM selftest PASS (data/addr/pattern all ok)`。

**耗时参考**：8MB 全片，实际约 **1~3 秒**。代码里每 1MB 打印一次进度，
不会让人误以为死机。

> ⚠️ **必须覆盖全片 8MB**。只测前 1MB 的话，A20/A21/A22 三根高位地址线
> 根本没被翻转过，它们短路了也测不出来。

> ⚠️ **自测会覆盖全部内容**。有有效数据时绝对不能调。
> `app_main.c` 里的 `APP_SDRAM_SELFTEST` 宏控制开关，B0.3 验证完就改成 0。

### 3.3.1 本工程的两个实现约束

**约束一：`HAL_Delay(100)` 不能直接用**

官方例程是裸机，第 2 步 `HAL_Delay(100)` 随便用。本工程不行：

`HAL_Delay` 靠 `HAL_GetTick()` 判超时，而它依赖 TIM6 中断递增 `uwTick`。
FreeRTOS 有一条硬规矩——**任何 FreeRTOS API 在调度器启动前被调用后，
中断会被故意关闭，直到第一个任务开始运行**。`BSP_KEY_Init()` 里的
`xQueueCreateStatic()` 就是 FreeRTOS API，它之后中断全关，`uwTick` 冻住，
`HAL_Delay` 永久死等。

**处理**：`app_main.c` 的初始化表把 **SDRAM 排在 KEY 之前**，
并且 `sdram_delay_ms()` 用空转循环实现（不依赖 tick，也就不受顺序影响）。

**约束二：链接脚本不能把变量放到 `0xD0000000`**

`STM32F429XX_FLASH.ld` 里 `MEMORY` 段只有 `RAM : ORIGIN = 0x20000000, LENGTH = 192K`，
**没有任何段指向 `0xD0000000`** —— 这是对的。SDRAM 靠裸指针直接访问，
如果链接脚本把 `.data`/`.bss` 放进去，编译器初始化和我们的读写会互相踩。

### 3.4 帧缓冲布局规划

```
0xD0000000 ─┬─ FrameBuffer 0   150,000 B  (240×320×2)
0xD0024A00 ─┼─ FrameBuffer 1   150,000 B
0xD0049400 ─┼─ LVGL 内存池     约 1 MB
0xD00FDA00 ─┼─ 精灵/贴图区     约 2 MB
0xD02FDA00 ─┼─ 其它应用内存    剩余 ~5 MB
```

**对齐要求**：帧缓冲起始地址必须 **32 字节对齐**（DMA2D 性能）。用 `__attribute__((aligned(32)))`。

> **150KB 的账**：240 × 320 × 2 字节（RGB565）= 153,600 字节。双缓冲 = 307,200 字节。F429 的 SRAM 只有 256KB，而且还要放栈、堆、RTOS 的 TCB、LVGL 的对象树——所以**双缓冲只能放 SDRAM**。这不是选择，是必然。

---

## 4. LCD / LTDC 驱动（B0.4）

### 4.1 关键参数

| 参数 | 值 |
|---|---|
| 分辨率 | 240 (H) × 320 (V) |
| 像素格式 | **RGB565**（2 字节/像素） |
| 帧缓冲步长 (pitch) | 240 × 2 = **480 字节** |
| 像素时钟 | ~9–10 MHz（按 60Hz 反算） |

### 4.2 三张测试图（一定要做）

不要跳过这三个测试图。它们是后面所有显示问题的"分诊台"：

| 测试图 | 验证什么 | 怎么判断异常 |
|---|---|---|
| **纯色全屏**（红/绿/蓝/白/黑） | 显存写入、像素格式 | 颜色不对 = BGR/RGB 配反；有残留 = 只刷了部分区域 |
| **彩色竖条**（8 色） | 行步长（pitch） | 条带倾斜/错位 = pitch 不等于 480 |
| **棋盘格**（1像素间隔） | 像素时钟、时序 | 局部抖动/闪烁 = LTDC 时序参数不准 |
| **坐标点**（四角 + 中心画小方块） | 坐标映射 | 点不在正确位置 = 宽高配反 |

### 4.3 LTDC 常见配置错误

| 现象 | 原因 |
|---|---|
| 画面偏左/偏右/顶部黑边 | HBP/VBP（前后沿）配错 |
| 画面撕裂/滚动 | 时序参数使像素时钟与屏不匹配 |
| 只显示左半边 | `LTDC_LayerCfg.ImageWidth` 或 `ActiveW` 配错 |
| 色块错位 | `PixelFormat` 与显存实际格式不符 |
| 闪烁 | 刷新率不是 60Hz 或帧缓冲未对齐 |

---

## 5. DMA2D 封装（B0.5）

DMA2D 是 F429 最被低估的外设。它不是普通 DMA，而是**2D 图形专用搬运器**：填充、拷贝、格式转换、Alpha 混合，全硬件完成，CPU 只需配置一次就撒手。

### 5.1 需要的三个操作

| 操作 | 用途 | 用在哪个项目 |
|---|---|---|
| `dma2d_fill(区域, 颜色)` | 清屏、画纯色矩形 | P1/P2/P4 全部 |
| `dma2d_copy(源, 目标, 尺寸)` | 精灵贴图、区域拷贝 | P2 游戏机 |
| `dma2d_convert_argb8888(源, 目标)` | PNG 转 RGB565 | P2/P3 图片显示 |

### 5.2 必须提供的等待函数

```c
// DMA2D 是异步的！配置完立刻返回
bsp_err_t bsp_dma2d_fill(uint32_t *dst, uint16_t w, uint16_t h,
                         uint16_t color, uint32_t dst_pitch);
// 内部最后调用：
void bsp_dma2d_wait_done(void);   // 轮询或等中断
```

> **最大的坑**：配置了 DMA2D 但没等它完成，立刻去改目标缓冲区——结果是画面一半新一半旧。所有 `dma2d_xxx` 函数内部必须等到完成再返回（或者明确返回"未完成"让调用者处理）。

### 5.3 性能参考

| 操作 | 面积 | LTDC 10MHz 下耗时（量级） |
|---|---|---|
| 全屏填充 | 240×320 | 约 1~2 ms |
| 32×32 精灵拷贝 | 32×32 | 约 10~20 μs |
| 全屏 ARGB→RGB565 转换 | 240×320 | 约 3~5 ms |

> 这些数字在本章只作参考，**真实值由 B0.6 的 `fps_probe` 测出来**，写在下面的表里。

---

## 6. 帧率基准工具 `fps_probe`（B0.6）

**这是 B0 最重要的一步**。没有基线，后面所有性能优化都是盲猜。

### 6.1 测什么

| 场景 | 说明 |
|---|---|
| **A. CPU 直写单缓冲** | `for` 循环直接写显存像素 |
| **B. CPU 直写双缓冲 + 交换** | 写后台 → 等 VSYNC → 切地址 |
| **C. DMA2D 填充 + 双缓冲** | 全硬件路径 |
| **D. LVGL 局部刷新** | 脏矩形 + DMA2D flush |

### 6.2 怎么测

```c
// 在 flush 回调或帧循环末尾
static uint32_t t_last = 0, frames = 0;
uint32_t now = HAL_GetTick();
frames++;
if (now - t_last >= 1000) {
    log_info("fps=%lu", frames * 1000 / (now - t_last));
    frames = 0; t_last = now;
}
```

> **测量口径**：连续统计 10 秒，取中间 8 秒的平均值（丢掉开头和结尾）。单次 `HAL_GetTick()` 差值精度只有 1ms，测 1 秒不够准。

### 6.3 结果表（测完填进来）

| 场景 | 全屏刷 | 局部刷 (64×64) | 备注 |
|---|---|---|---|
| A. CPU 单缓冲 | | | 基准线 |
| B. CPU 双缓冲 | | | |
| C. DMA2D 双缓冲 | | | |
| D. LVGL 局部 | | | |

**经验值参考**（不同板/版本会有差异，以你实测为准）：

- 240×320 RGB565 全屏 CPU 直写：约 15–25 fps
- 全屏 DMA2D 填充：约 40–60 fps
- 只刷 1/10 面积的局部刷新：轻松 60+ fps

**结论会指导后面三个项目**：
- 全屏动画 → 只能做到 30fps 左右（P1 姿态仪的 3D 渲染要按这个预算设计）
- 局部更新 → 60fps 可期（P2 游戏机、P4 示波器都用局部刷新）

### 6.4 带宽账（理解为什么慢）

```
一路 LTDC 连续读显存：240 × 320 × 2B × 60Hz = 9.2 MB/s
一路 DMA2D 写入显存：                         9.2 MB/s
两路并发                                      18.4 MB/s
SDRAM 理论带宽（16bit @ 84MHz）            = 168 MB/s
```

> **带宽怎么算的**：数据宽度 16 bit = 2 字节，时钟 84MHz（168MHz 的 HCLK/2）。
> 2 × 84,000,000 = **168 MB/s**。
> ⚠️ 常见错误是乘 2 得出 360MB/s——那是把"16bit 转成 2 字节"和"双沿传输"搞混了。SDR SDRAM 是**单沿**，没有 DDR 的双倍速率。

理论带宽绰绰有余（18.4 / 168 = 11%），但**实际必须交替访问**：LTDC 是最高优先级（否则屏幕出画面），DMA2D 要排队。加上 SDRAM 行命中率、刷新开销，实际可用带宽可能只剩 40–50%。这就是实测 fps 远低于理论的原因。

---

## 7. LVGL 移植（B0.7）

### 7.1 版本选择：v8 还是 v9？

**只选一个，不要混**。两版 API 差异很大：

| 项 | LVGL v8 | LVGL v9 |
|---|---|---|
| 显示驱动结构 | `lv_disp_drv_t` + `flush_cb` | `lv_display_t` + `lv_display_set_flush_cb` |
| 输入驱动 | `lv_indev_drv_t` | `lv_indev_create()` + 回调 |
| 像素格式 | `LV_COLOR_DEPTH 16` | 同，但新增 `LV_COLOR_FORMAT_RGB565` |
| 缓冲配置 | `lv_disp_draw_buf_init()` | `lv_display_set_buffers()` |
| 文档成熟度 | 中文教程极多 | 官方主推，但中文资料少 |

**推荐**：`[5h]` 节奏选 **v8**（中文资料多，卡住好查）；`[25h]` 节奏可以选 **v9**（更前沿，简历上不那么"旧"）。

### 7.2 移植三件套

| 要移植的 | 关键点 |
|---|---|
| **显示** | `flush_cb` 里用 **DMA2D 拷贝**到帧缓冲，然后 `lv_disp_flush_ready()` |
| **输入** | 触摸/按键/编码器转成 LVGL 输入事件 |
| **Tick** | 提供 `lv_tick_inc()` 的调用源（SysTick 或 TIM） |

### 7.3 双缓冲 + DMA2D 的 flush 写法

```c
static void disp_flush(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p) {
    uint32_t w = area->x2 - area->x1 + 1;
    uint32_t h = area->y2 - area->y1 + 1;
    uint32_t *dst = fb_active + area->y1 * 240 + area->x1;

    bsp_dma2d_copy(color_p, dst, w, h, w * 2, 480);   // 源 pitch = w*2

    lv_disp_flush_ready(drv);   // ★ DMA2D 完成后必须调用，否则 LVGL 卡住
}
```

> **最容易卡住的地方**：忘了调 `lv_disp_flush_ready()`。现象是画面刷了第一帧就不动了，`lv_timer_handler` 一直以为上一次 flush 还没完。

### 7.4 内存配置

| 配置项 | 建议值 | 原因 |
|---|---|---|
| LVGL 显示缓冲 | 放在 SDRAM，每块 240×40×2 = 19.2KB | 太小则 flush 次数多，太大则双缓冲浪费 |
| `LV_MEM_SIZE` | 64KB 以上，放 SDRAM | 对象多时容易溢出 |
| `LV_COLOR_DEPTH` | 16 | RGB565，省带宽 |

---

## 8. 日志与诊断（B0.8）

### 8.1 分级日志

| 等级 | 用途 | 发布时 |
|---|---|---|
| `ERROR` | 错误，必须看 | 保留 |
| `WARN` | 异常但可继续 | 保留 |
| `INFO` | 状态变化 | 可关 |
| `DEBUG` | 调试细节 | 关 |

### 8.2 用法

```c
log_info("SDRAM %lu MB, MemTest %s", 8, "PASS");
log_error("SPI5 timeout @ %s", __func__);
```

### 8.3 HardFault 现场保存（强烈推荐）

HardFault 发生时，把下面内容存到一个**不会被覆盖的内存区**（建议放 SDRAM 开头 + 加 magic number）：

| 字段 | 来源 |
|---|---|
| R0–R3, R12, LR, PC, xPSR | 异常栈帧 |
| CFSR | `SCB->CFSR` |
| HFSR | `SCB->HFSR` |
| BFAR | `SCB->BFAR`（总线错误地址） |

重启后先检查 magic number，有值就把现场打出来。**这个功能在 P2 内存出错时救了不知道多少次**。

---

## 9. 输入抽象（B0.9）

### 9.1 按键

| 要点 | 做法 |
|---|---|
| 去抖 | 20ms 轮询判定，或 EXTI + 定时器确认 |
| 事件 | 单机 / 长按 / 双击 → 转成统一事件码 |
| 抽象 | `bsp_key_scan()` 返回事件队列 |

### 9.2 旋转编码器（P2/P4 都要用）

| 要点 | 做法 |
|---|---|
| 读取 | **EXTI 双沿中断**，别轮询（会丢步） |
| 方向 | 标准正交解码：`A` 与 `B` 的相位关系 |
| 去抖 | 机械编码器抖动严重，加状态机或硬件 RC 滤波 |
| 输出 | 累计计数 + 按下事件 |

```c
// 编码器状态机核心（放在 EXTI 回调里）
static const int8_t table[4][4] = {
    { 0, -1,  1,  0}, {-1, 0,  0,  1},
    { 1,  0,  0, -1}, { 0,  1, -1,  0},
};
// prev_state, curr_state → 方向
```

> **踩坑**：廉价机械编码器一次旋转可能产生几十次抖动。如果发现"转一格跳好几格"，先加硬件 RC（10kΩ + 100nF），软件去抖治不好硬件抖动。

---

## 10. FreeRTOS 基线（B0.10）

### 10.1 任务划分

| 任务 | 优先级 | 栈大小 | 周期 | 职责 |
|---|---|---|---|---|
| `TaskSensor` | 高 | 512B | 5ms | 读陀螺/ADC，投递到队列 |
| `TaskUI` | 中 | 2KB | 事件驱动 | LVGL 刷新（`lv_timer_handler`） |
| `TaskApp` | 中 | 2KB | 事件驱动 | 业务逻辑 |
| `TaskComm` | 低 | 1KB | 空闲 | USB 传输、日志输出 |

### 10.2 与中断共存的三条规矩

| 规矩 | 说明 |
|---|---|
| 中断里只调 `xxxFromISR` 版本 | `xQueueSendFromISR`，不能用 `xQueueSend` |
| 退出前调 `portYIELD_FROM_ISR(xHigherPriorityTaskWoken)` | 否则任务要等到下个 tick 才切换，延迟 1ms |
| 中断优先级数值必须 ≥ `configMAX_SYSCALL_INTERRUPT_PRIORITY` | 数值越大优先级越低。优先级数字比这个值小的中断，**不能调任何 FreeRTOS API** |

> **P1/P4 的关键坑**：ADC DMA 中断和 LTDC 行中断如果优先级配得太高（数字太小），一调 FreeRTOS API 就 HardFault。建议：所有会调 RTOS API 的中断，优先级数值都设 ≥ 5。

### 10.3 栈溢出检测（必开）

```c
// FreeRTOSConfig.h
#define configCHECK_FOR_STACK_OVERFLOW    2
#define configUSE_MALLOC_FAILED_HOOK      1
```

然后实现 `vApplicationStackOverflowHook()`，在里面打个死循环 + 点亮 LED。**别指望它优雅恢复，能告诉你"哪个任务爆了"就够了。**

### 10.4 定期检查栈余量

```c
// 每个任务跑一段时间后调用
UBaseType_t remain = uxTaskGetStackHighWaterMark(NULL);
log_info("stack remain: %u words", remain);   // 应 > 栈大小的 20%
```

---

## 11. G1 判据

| # | 判据 | 怎么验 | 通过 |
|---|---|---|:---:|
| 1 | SDRAM 8MB 全片 MemTest 通过 | 上电自动跑，串口打印 PASS | ☐ |
| 2 | 三张测试图全对（纯色/竖条/棋盘/坐标点） | 肉眼比对 | ☐ |
| 3 | `fps_probe` 三组数据落表 | 填满第 6.3 节的表 | ☐ |
| 4 | LVGL 一个页面 ≥30fps | 界面滑动流畅、`fps_probe` 读数 | ☐ |
| 5 | HardFault 注入能被捕获并打印现场 | 故意写非法地址 | ☐ |
| 6 | `grep -r "HAL_" app/` 返回空 | 命令行检查 | ☐ |

**10 分钟复现**：上电 → 看自检打印 → 看测试图 → 看 fps 数字 → 触发一次 HardFault。

---

## 12. 简历表述模板（B0 阶段）

> 因为 B0 是"基建"，简历上通常作为项目背景一句带过，但面试时是加分项：

```
自建 STM32F429 板级支持包（BSP），完成 FMC SDRAM（8MB）驱动与全片自检、
LTDC 帧缓冲管理与 DMA2D 硬件加速封装，建立帧率基准工具测得全屏填充
XX fps、局部刷新 XX fps，将上层应用与硬件解耦为 bsp/drv/app 三层结构。
```

关键点：**有分层**、**有加速**、**有量化数字**。这三样比"会点灯"值钱得多。

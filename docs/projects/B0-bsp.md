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

> ⚠️ **编号冲突提醒**：本章节标题里的 B0.6 指「帧率基准」，是 `02-roadmap.md` 拆分的
> B0.1~B0.10 里的第 6 项。但实际工程里 **B0.6 这个号被陀螺仪驱动占用了**
> （tag `G-B06-gyro`）。读文档时按「章节名」理解，别按编号对。
>
> 本节内容已按 **2026-11-02 实测**重写，与初版的预估数字有多处冲突，以实测为准。
> 其中 **6.4 结论 3 有过一轮更正**：初版判断「横向长条快 18 倍」，
> 补测后实测只有 **~20%**，原因与修正过程写在结论 3 里。

---

### 6.0 实现位置与启用方式

| 项 | 值 |
|---|---|
| 接口 | `BSP/Framework/Inc/fps_probe.h` |
| 实现 | `BSP/Framework/Src/fps_probe.c` |
| CMake | `CMakeLists.txt` 的「BSP 工具层」段 |
| 启用开关 | `App/Src/app_main.c` 的 `APP_FPS_PROBE` |
| 调用点 | `App_Init()` 内，触摸校准之后、任务创建之前 |

**为什么放在那个位置**（三条约束，少一条数据就不可信）：

1. **必须在 `BSP_LCD_Init()` 之后** —— 没屏可测
2. **必须在任何任务运行之前** —— 测量期间要求独占 CPU 且无人改 LTDC 地址
3. **必须在触摸校准之后** —— 校准会画角标，跑基准会把它冲掉

**⚠️ 默认关闭**（`APP_FPS_PROBE = 0`）。它是**测量手段不是功能**，
跑一次约 70 秒。只有改了渲染路径或换了屏才需要重跑。

---

### 6.1 测什么

| 枚举 | 名称 | 一帧的定义 |
|---|---|---|
| `FPS_MODE_CPU_SINGLE` | CPU single | CPU 逐像素写满 240×320 单缓冲 |
| `FPS_MODE_CPU_DOUBLE` | CPU double | 同上，写后台缓冲 + VSYNC 交换 |
| `FPS_MODE_DMA2D_SINGLE` | DMA2D single | 一次 `HAL_DMA2D_Start` 填满屏 |
| `FPS_MODE_DMA2D_DOUBLE` | DMA2D double | 同上 + VSYNC 交换 |
| `FPS_MODE_DMA2D_BLOCKS_64` | DMA2D 20blk | **切 20 块 64×64 全部刷一遍**算一帧 |
| `FPS_MODE_DMA2D_LOCAL_TENTH` | DMA2D 10% V | 刷一块 24×320 竖条（7680 px）算一帧 |
| `FPS_MODE_DMA2D_LOCAL_HBAR` | DMA2D 10% H | 刷一块 240×32 横条（同样 7680 px）算一帧 |
| `FPS_MODE_DMA2D_OVERHEAD` | overhead | 不测 fps，拆分单次调用的三段耗时 |

**全部用纯色填充，刻意不加计算量**。基准要可比较，掺进绘图逻辑就变成
测 CPU 而不是测显存带宽了。

#### 为什么 `10% V` 和 `10% H` 要同时存在

这两项的**像素数完全相同**（7680 px），唯一区别是形状：

| 模式 | 尺寸 | OutputOffset | stride 性质 |
|---|---|---|---|
| `10% V` | 24×320 | 216 | 每写 24 px 跳 216 px |
| `10% H` | 240×32 | **0** | 行间完全连续 |

它们是**对照组**：只有像素数、调用次数、DMA2D 配置全都一致，才能把
"形状带来的差异"单独隔离出来。这是验证结论 3 的直接手段
（原计划的 `240×64` 与 `64×64` 面积不同，不是严格对照）。

#### 🔴 为什么 `20blk` 要「刷满一屏」而不是「刷一块」

初版曾用「刷一块 64×64 = 一帧」，测出 **15378 fps**。这个数字没有工程意义：

- 真实场景不会一帧只刷一块就结束，UI 还要跑逻辑、处理触摸
- 「一帧刷 N 块」才对应「这一屏多久更新完」这个真正要回答的问题

---

### 6.2 测量方法（含三次踩坑修正）

#### 6.2.1 计时：必须用 DWT，不能用 `HAL_GetTick()`

🔴 **这是本项目踩得最深的一个坑**。

`uwTick` 的递增写在 **TIM6 中断**里（`main.c` 的 `HAL_TIM_PeriodElapsedCallback()`）。
而在 `App_Init()` 里，`BSP_KEY_Init()` 会调 `xQueueCreateStatic()` —— 一旦在调度器
启动前调用了 FreeRTOS API，**中断就被故意关闭，直到第一个任务运行才恢复**。

后果：此后 `HAL_GetTick()` 返回值**永远不变**，所有基于它的超时判断恒为假。

初版就死在这里：串口只打出两行 `[FPS] ...`，然后卡在第一个模式几分钟不退出。

**修法**：改用 `DWT->CYCCNT`（Cortex-M4 内核自带的周期计数器，**不依赖任何中断**）：

```c
CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
DWT->CYCCNT = 0U;
DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
```

`FPS_Probe_RunAll()` 开头会自检并打印实际用的时基：

```
[FPS] timebase: DWT CYCCNT
[FPS] uwTick FROZEN (IRQ off before scheduler) -> DWT used
```

第二行是**正常现象**，不是错误。看到它说明我们确实处在「中断已关」的阶段，
DWT 兜住了。

#### 6.2.2 DWT 是 32 位，25.6 秒回绕

168MHz 下 `CYCCNT` 每 **25.6 秒**回绕一次。10 秒窗口看似安全，但 DMA2D 单帧只要
1.06ms，10 秒能跑 7562 帧，**必然跨过回绕点**。

初版直接 `t_now - t_start` 赋给 `uint32_t`，溢出成 `4294946793ms`，fps 算成 0.0。

**修法**：`fps_now_us()` 返回 **64 位微秒**，内部展开回绕：

```c
static uint32_t s_last_cnt; static uint64_t s_high;
if (now < s_last_cnt) { s_high += (1ULL << 32); }   /* 低 32 位翻圈 */
s_last_cnt = now;
return (s_high + now) / (SystemCoreClock / 1000000U);
```

顺带好处：精度从 1ms 提到 **1μs**。

#### 6.2.3 三段硬超时保护

| 保护 | 位置 | 作用 |
|---|---|---|
| `FPS_VSYNC_TIMEOUT_MS = 50` | `FPS_Probe_WaitVSync` | VSYNC 不来时不会死等（65Hz 一帧 15.4ms，留 3 倍） |
| `FPS_HARD_TIMEOUT_MS = 5000` | `fps_measure` | 窗口跑完后 5 秒还不退出就 `abort` |
| `fps_tick_alive()` 空转上限 | 自检 | 探测 `uwTick` 时本身也不会死循环 |

中止时结果标记 `abort = 1`，串口打 `!! ABORT(not reliable)`，
**且不做丢头尾的按比例折算**——样本本就不可信，原样报出来更诚实。

#### 6.2.4 统计口径

跑满 **10 秒**，丢掉**头 1 秒**（暖机）和**尾 1 秒**，取中间 **8 秒**。

帧数按比例折算：`res->frames = frames * keep / total`，误差 < 1 帧。

> 为什么不测 1 秒：`HAL_GetTick()` 精度只有 1ms，1 秒窗口误差可达 0.1%。
> 换成 DWT 后其实短窗口也能测，但 10 秒能覆盖 SDRAM 行预充、分支预测的稳定过程，
> 且单次跑完不易受偶发中断干扰。

#### 6.2.5 VSYNC 怎么等（STM32F429 没有 VSYNC 标志）

🔴 **常见误解**：以为 `LTDC->CDSR` 有 VSYNC 标志位。

实际 `LTDC_CDSR` 只有 4 位，**全是"当前状态"不是"事件"**：

```c
LTDC_CDSR_VDES     /* 垂直数据使能状态（正在显示区） */
LTDC_CDSR_HDES     /* 水平数据使能状态 */
LTDC_CDSR_VSYNCS   /* 垂直同步状态（正处在 VSYNC 脉冲内） */
LTDC_CDSR_HSYNCS   /* 水平同步状态 */
```

`LTDC_ISR` 只有 `LIF / FUIF / TERRIF / RRIF` 四种，**没有 VSYNC 中断标志**。

**实际做法**：轮询 `LTDC->CPSR.CYPOS`（当前扫描行号，0~328）的**回绕沿**：

```c
uint16_t prev = LTDC->CPSR & LTDC_CPSR_CYPOS_Msk;
while (未超时) {
    uint16_t now = LTDC->CPSR & LTDC_CPSR_CYPOS_Msk;
    if (now < prev) return 1;    /* 行号由大变小 = 跨过帧边界 */
    prev = now;
}
```

一帧 329 行，回绕必然发生且只发生一次。这是忙等，但测量期间无所谓。

#### 6.2.6 双缓冲切换：必须用 `_NoReload` + VBR

```c
(void)HAL_LTDC_SetAddress_NoReload(&hltdc, new_fb, 0U);
__HAL_LTDC_VERTICAL_BLANKING_RELOAD_CONFIG(&hltdc);   /* VBR，落在下个 VBlank */
```

🔴 不能用普通的 `HAL_LTDC_SetAddress()` —— 它是**立即重载**，会在扫描中途换帧，
造成上半屏旧图、下半屏新图的撕裂。

---

### 6.3 实测结果（2026-11-02，本板）

**硬件**：STM32F429ZIT6 @ 168MHz，IS42S16400J SDRAM @ 84MHz，
ILI9341 240×320 RGB565，LTDC 像素时钟 6.00MHz，刷新 **65.1 Hz**。

**测量条件**：`APP_FPS_PROBE=1`，输出 `[FPS] timebase: DWT CYCCNT`，
输出 `[FPS] uwTick FROZEN (IRQ off before scheduler) -> DWT used`（正常现象）。

| 模式 | frames | 有效窗口 | 帧率 | 单帧耗时 | 备注 |
|---|---:|---:|---:|---:|---|
| CPU single | 706 | 8006 ms | **88.1 fps** | **11.35 ms** | 76800 次 `volatile` 写 |
| CPU double | 522 | 8000 ms | **65.2 fps** | 15.33 ms | 🔴 卡在刷新率 |
| DMA2D single | 7562 | 8000 ms | **945.2 fps** | **1.058 ms** | 一次 `Start` 填满屏 |
| DMA2D double | 523 | 8001 ms | **65.3 fps** | 15.31 ms | 🔴 卡在刷新率 |
| DMA2D 20blk | 6668 | 8001 ms | **833.3 fps** | **1.200 ms** | 20 次调用填满屏 |
| DMA2D 10% V（24×320） | 58440 | 8000 ms | **7305.0 fps** | **0.137 ms** | 竖条，stride 216 |
| DMA2D 10% H（240×32） | 71722 | 8000 ms | **8965.2 fps** | **0.112 ms** | 横条，stride 0 |

> 两次实跑的抖动极小：CPU single 706 帧两次完全一致，DMA2D double 522/523 帧。
> 说明 DWT 时基和 8 秒统计窗口的重复性是够的。

#### 单次调用开销拆分（C 项）

| 面积 | 像素 | Init | Start | Poll（搬运） | 合计 | ns/px |
|---|---:|---:|---:|---:|---:|---:|
| 64×64 | 4096 | 2.1 μs | 2.7 μs | **59.6 μs** | 64.4 μs | 14.5 |
| 240×32（横条） | 7680 | 2.1 μs | 2.7 μs | **105.3 μs** | 110.1 μs | **13.7** |
| 24×320（竖条） | 7680 | 2.1 μs | 2.7 μs | **126.3 μs** | 131.1 μs | **16.4** |
| 240×320 | 76800 | 2.1 μs | 2.7 μs | **1051.9 μs** | 1056.7 μs | **13.7** |

**关键读法**：

- `Init + Start = 4.8 μs` 是**固定开销**，四个尺寸上完全一致，与面积无关
- `Poll` 才是真实搬运时间。**除竖条外全部落在 13.7 ns/px**
- 横条与全屏的 ns/px **完全相同（13.7）** —— 说明横条已经跑在纯搬运速度上
- 竖条 16.4 ns/px，比横条慢 **20%**（126.3 vs 105.3 μs）

---

### 6.4 结论（这四条直接约束 P1/P2/P4 的设计）

#### 结论 1：🔴 双缓冲天花板 = 65 Hz，不可超越

```
CPU double   65.2 fps
DMA2D double 65.3 fps
```

两条**完全不同**的渲染路径（CPU 逐像素 vs DMA2D 硬件搬运）撞到同一个数字，
只能是**屏在限制**：每帧必须等一次 VSYNC，而 VSYNC 就是 65.1Hz。

> **P1 的 3D 立方体、P2 的游戏机，预算都按 65fps 算。**
> 想更快只有两条路：改 LTDC 时序提刷新率（要重新验屏），或降分辨率。

#### 结论 2：DMA2D 比 CPU 快 10.7 倍

| | 单帧 | 比值 |
|---|---:|---:|
| CPU single 全屏 | 11.35 ms | 1× |
| DMA2D single 全屏 | **1.058 ms** | **10.7×** |

全屏动画**必须走 DMA2D**。CPU 直写只在极小块（画一个点、一个小方块）时有优势，
因为 DMA2D 启动一次要 4.8μs 固定开销。

实测带宽：153600 B ÷ 1051.9 μs = **146 MB/s**，达到理论 168 MB/s 的 **87%**。

> ⚠️ 这个 146 MB/s 是**用 poll 段算的**（纯搬运时间）。若用含 HAL 调用的
> 总耗时 1056.7 μs 算，是 145 MB/s，差别可忽略 —— 因为全屏时固定开销只占 0.45%。

#### 结论 3：局部刷新用横条比竖条快约 20%，但**不是数量级差异**

🔴 **这条初版判断错了，2026-11-02 补测后修正。**

初版的说法是「局部刷新要横向长条，等效带宽差 18 倍，因为
`OutputOffset` 打断 SDRAM 行激活」。补测 `240×32` 横条后，结论要改写：

| 对照 | 像素 | Poll | ns/px | 相对横条 |
|---|---:|---:|---:|---:|
| 240×32 横条（stride 0） | 7680 | 105.3 μs | **13.7** | 1.00× |
| 24×320 竖条（stride 216） | 7680 | 126.3 μs | **16.4** | **1.20×** |

**同样的像素数、同样的调用次数，横条快 20%。**

那么初版的「18 倍」是怎么来的？是**统计口径错配**：

```
初版：64×64 的 ns/px 来自 poll 段（59.6μs / 4096px = 14.5）
      全屏的「带宽」来自 poll 段（146 MB/s）
      —— 这两个口径一致，算出来其实只差 6%
但中间还混进了一次 fps 换算（137ns/样本，含全套 HAL 调用）
      与 poll 段的比值相乘，被放大成了一个数量级的假象
```

**修正后的正确表述**：

- `OutputOffset ≠ 0` 确实有代价，但代价是 **~20%**，不是 10~18 倍
- 横条并不"更快"，它只是**没有额外损失**——13.7 ns/px 就是这块 SDRAM
  在纯连续访问下的极限（全屏也是 13.7）
- SDRAM 的行激活开销被控制器（含 bank 交错、预取）吸收得很好，
  远没有我初版假设的那么致命

> **P2 游戏机、P4 示波器的局部刷新，优先用横向长条**
> （如 `240×64`）而不是竖条 / 方块。**但别指望这一项带来数量级提升**，
> 它只是省掉 20% 的随机访问惩罚。真正的大头是结论 4 的固定开销和结论 1 的刷新率。

> 📌 仍未直接验证的部分：`64×64`（stride 176）实测 14.5 ns/px，
> 比横条慢 6%。这个差异比竖条的 20% 小，因为 64 行的跳行次数
> （64 次）少于竖条的 320 次。趋势与"跳行越多越慢"一致，
> 但 6% 已在测量噪声边缘，**不作为结论依据**。

#### 结论 4：分块调用有固定开销，块数越多越亏

```
DMA2D single (1 次调用)  : 1056.7 μs
DMA2D 20blk  (20 次调用): 1200.0 μs
差值 143.3 μs ÷ 20 块    = 7.2 μs/块   ≈ Init(2.1) + Start(2.7) + 循环开销
```

**分块本身不省钱，只是必要的功能需求**（局部刷新不可能一次填满屏）。
设计 UI 时块数要尽量少、块要尽量大。

> 换算成直观数字：如果一个 UI 帧需要刷 20 个局部区域，
> 光 HAL 调用开销就是 **143 μs**，占 15.4ms 帧预算的 **0.9%**。
> 不痛，但别开成 200 个小块（1.4ms，占 9%）。

---

### 6.5 待办与已知局限

| 项 | 说明 | 优先级 |
|---|---|---|
| ~~`240×64` 横向长条实测~~ | ✅ 已由 `240×32` vs `24×320` 严格对照完成，见 6.4 结论 3 | — |
| **LVGL 局部刷新（D 项）** | 要等 B0.7 移植完才能测 | 🟡 中 |
| **带计算量的渲染** | 当前全是纯色，测不出 shader/纹理开销 | 🟢 低（P1 时补） |
| **DMA2D 中断 + 双流水** | 当前 `PollForTransfer` 是忙等，理论上可与 CPU 并行 | 🟢 低（P2 若卡顿再考虑） |
| **A8/ARGB8888 格式** | 当前只有 RGB565 R2M，LVGL 可能要 A8 混合 | 🟢 低（B0.7 再说） |

**`FPS_Probe_MeasureDma2dOverhead()` 的实现注意事项**：
它**刻意绕开了 `BSP_LCD_FillRectTo()`**（因为那个函数把三段包在一起拆不开），
直接调 HAL 并复制配置逻辑。**这是双份配置**，若 `bsp_lcd.c` 改了 DMA2D 参数
（比如加 `AlphaMode`、改 `OutputOffset` 算法），这里要同步改。

**已知的统计口径陷阱**（踩过一次，写下来免得再犯）：
`fps` 是从「帧数 / 窗口时长」算出来的，分母含**全部** HAL 调用开销；
而 `MeasureDma2dOverhead` 的 `poll_us` 只含**纯搬运**。两者不能直接相除比较。
要比形状差异，只能在**同一张表内**比 `ns/px`。

---

### 6.6 怎么用

```c
/* App/Src/app_main.c */
#define APP_FPS_PROBE   1       /* 打开，上电跑一遍，约 70 秒 */
```

或者单独调用：

```c
FPS_Probe_RunAll();                                  /* 全套 8 项（含 overhead 诊断） */
FPS_ProbeResult_t r = FPS_Probe_Run(FPS_MODE_DMA2D_SINGLE);   /* 单项 */
FPS_Probe_MeasureDma2dOverhead(240, 64, 500);         /* 只测开销拆分 */
uint8_t ok = FPS_Probe_WaitVSync(50);                 /* P1 可直接复用等帧 */
uint32_t hz = FPS_Probe_GetRefreshHz();               /* 65 */
```

`FPS_Probe_RunAll()` 一次跑完的串口输出（2026-11-02 实测，可直接对照）：

```
[FPS] ===== benchmark start (8 modes x 10s) =====
[FPS] timebase: DWT CYCCNT
[FPS] uwTick FROZEN (IRQ off before scheduler) -> DWT used
[FPS] LTDC refresh = 65 Hz, frame budget = 15384 us
[FPS] CPU   single  frames=706   8006ms   88.1 fps
[FPS] CPU   double  frames=522   8000ms   65.2 fps
[FPS] DMA2D single  frames=7562  8000ms   945.2 fps
[FPS] DMA2D double  frames=523   8001ms   65.3 fps
[FPS] DMA2D 20blk   frames=6668  8001ms   833.3 fps
[FPS] DMA2D 10% V   frames=58440 8000ms   7305.0 fps
[FPS] DMA2D 10% H   frames=71722 8000ms   8965.2 fps
[FPS] overhead  64x64 : init 2.1  start 2.7  poll 59.6  us (total 64.4 us, 1000 samples)
[FPS] overhead 240x320: init 2.1  start 2.7  poll 1051.9 us (total 1056.7 us, 200 samples)
[FPS] overhead 240x32 : init 2.1  start 2.7  poll 105.3 us (total 110.1 us, 1000 samples)
[FPS] overhead  24x320: init 2.1  start 2.7  poll 126.3 us (total 131.1 us, 1000 samples)
[FPS] shape ratio H/V = 1.2 x  (same 7680 px, stride 0 vs 216)
```

**`FPS_Probe_WaitVSync()` 是给 P1/P2 复用的公共接口**，不是测试专用。
`FPS_Probe_GetRefreshHz()` 返回的 65Hz 可以用来算帧预算（15.38ms）。

---

## 7. LVGL 移植（B0.7）

> **状态**：B0.7a / B0.7b 已完成（2026-11-02），编译零警告。B0.7c/d 待上板实测。
> 下面 §7.1 是选型记录，§7.5 起是**实际实施**，与规划阶段的想法有出入时以 §7.5 为准。

### 7.1 版本选择：v8 还是 v9？

**只选一个，不要混**。两版 API 差异很大：

| 项 | LVGL v8 | LVGL v9 |
|---|---|---|
| 显示驱动结构 | `lv_disp_drv_t` + `flush_cb` | `lv_display_t` + `lv_display_set_flush_cb` |
| 输入驱动 | `lv_indev_drv_t` | `lv_indev_create()` + 回调 |
| 像素格式 | `LV_COLOR_DEPTH 16` | 同，但新增 `LV_COLOR_FORMAT_RGB565` |
| 缓冲配置 | `lv_disp_draw_buf_init()` | `lv_display_set_buffers()` |
| 文档成熟度 | 中文教程极多 | 官方主推，但中文资料少 |

**决定：v8.3.11**（v8.3 LTS 末版）。理由：中文资料覆盖到 v8.3，LTS 分支 bug 收敛，且 v8 的 `lv_disp_drv_t` 风格与 BSP 层「配置结构体 + 回调」的写法更一致。

### 7.2 移植三件套

| 要移植的 | 关键点 | 本项目做法 |
|---|---|---|
| **显示** | `flush_cb` 里用 **DMA2D 拷贝**到帧缓冲，然后 `lv_disp_flush_ready()` | `BSP_LCD_CopyTo()`（DMA2D **M2M**），见 §7.6 |
| **输入** | 触摸/按键/编码器转成 LVGL 输入事件 | B0.7c 待做 |
| **Tick** | 提供 `lv_tick_inc()` 的调用源（SysTick 或 TIM） | ❌ 不用。改用 `LV_TICK_CUSTOM` 直读 FreeRTOS tick，见 §7.5 |

### 7.3 双缓冲 + DMA2D 的 flush 写法

实际实现见 `App/Src/app_lvgl.c` 的 `lvgl_flush_cb()`。核心三行：

```c
BSP_LCD_CopyTo(BSP_LCD_GetActiveFramebuffer(), color_p,
               area->x1, area->y1,
               (uint16_t)(area->x2 - area->x1 + 1),   /* ★ +1，闭区间 */
               (uint16_t)(area->y2 - area->y1 + 1));
lv_disp_flush_ready(disp_drv);                         /* ★ 漏了就卡第一帧 */
```

> **最容易卡住的地方**：忘了调 `lv_disp_flush_ready()`。现象是画面刷了第一帧就不动了，`lv_timer_handler` 一直以为上一次 flush 还没完。

### 7.4 内存配置

| 配置项 | 建议值 | 实际值 | 原因 |
|---|---|---|---|
| LVGL 显示缓冲 | ~~放 SDRAM~~ → **放内部 SRAM** | `s_buf1/s_buf2` = 240×40×2 = 19.2KB ×2 | 🔴 见下方更正 |
| `LV_MEM_ADR` | — | `0xD0200000`（SDRAM，512KB） | 控件对象是低频分配，放 SDRAM 无妨，省内部 SRAM |
| `LV_COLOR_DEPTH` | 16 | 16 | RGB565，省带宽 |

> 🔴 **更正规划期的判断：draw_buf 不该放 SDRAM。**
>
> 规划时写的"显示缓冲放 SDRAM"是错的。LVGL 渲染对 draw_buf 是**密集按像素随机读写**（混合、抗锯齿、遮罩），而 SDRAM 的随机访问延迟比内部 SRAM 高一个数量级。实测 CPU 直写 SDRAM 全屏要 11.35 ms（§6.3），比 DMA2D 慢 10.7 倍——虽然那是顺序写，但已足以说明 SDRAM 不适合 CPU 密集访问。
>
> 正确的分工是：**draw_buf 放内部 SRAM（CPU 画）→ flush 时 DMA2D 顺序搬去 SDRAM 帧缓冲**。SDRAM 只承担"突发传输"这种它擅长的活。
>
> 38.4KB 内部 SRAM 装得下（当前 RAM 83.2KB / 192KB）。

### 7.5 `lv_conf.h` 实际配置（与模板的全部差异）

配置文件在 **`App/Inc/lv_conf.h`**（不是库目录，否则升级即丢）。

| 宏 | 模板值 | 实际值 | 理由 |
|---|---|---|---|
| `LV_MEM_SIZE` | 48KB | **512KB** | 内部 SRAM 只有 192KB，必须用 SDRAM |
| `LV_MEM_ADR` | 0 | **0xD0200000** | 见下方地址规划 |
| `LV_DISP_DEF_REFR_PERIOD` | 30 | **16** | ≈60Hz；实测 240×32 刷新仅 105µs |
| `LV_TICK_CUSTOM` | 0 | **1** | 直读 FreeRTOS tick，省一个定时器 |
| `LV_USE_GPU_STM32_DMA2D` | 0 | **1** | 矩形填充/混合走硬件 |
| `LV_GPU_DMA2D_CMSIS_INCLUDE` | 空 | **`"stm32f4xx.h"`** | 模板留空，不填直接编译报错 |
| `LV_DPI_DEF` | 130 | **167** | 2.4 寸 240×320 屏的实际 PPI |
| 字体 | 只开 14 | **12 / 14 / 16** | 状态栏小字 + 正文 + 标题 |
| widget | 全开 | **只开 9 个** | arc/bar/btn/label/line/img/led/chart/slider/spinner |

**SDRAM 地址规划**（与 `bsp_sdram.h` 对齐）：

| 区域 | 地址 | 大小 |
|---|---|---|
| FB0 | `0xD0000000` | 153,600 B (0x25800) |
| FB1 | `0xD0025800` | 153,600 B |
| 空闲 | `0xD004B000` ~ `0xD0200000` | 1.7 MB |
| **LVGL 堆** | **`0xD0200000`** | **524,288 B** |
| 空闲 | `0xD0280000` ~ `0xD0800000` | 5.5 MB |

> ⚠️ LVGL 堆必须**远离**两个 FB。DMA2D 写 FB 时不做边界检查，池若紧贴 FB1，一次越界填充就把 LVGL 堆踩烂，表现为随机 HardFault 或控件乱码，极难定位。

### 7.6 踩坑记录（前三个是"照文档写必踩"，第四个是上板实测才暴露）

#### 坑 4：UI 任务栈 2080 B 不够，`lv_timer_handler()` 的栈帧被冲掉

**现象**：上板后串口停在 `[TASK] AppHeartTask started`，屏幕背光亮但全黑，HardFault。
调试器显示 `CFSR = 0x00020000`（只有 `UNDEFINSTR`）、`HFSR = 0x40000000`（`FORCED`），
**没有任何访存错误位** —— 这个组合本身就排除了"野指针读写"，指向"跳到了非法地址执行"。

**定案的证据不在 PC，在局部变量**。单步进 `lv_timer_handler()` 后发现：

```c
idle_period_time = 2779096485 = 0xA5A5A5A5   // FreeRTOS 的 tskSTACK_FILL_BYTE
time_till_next   = 536911216  = 0x20001C70   // 一个栈地址
```

两个都是 `lv_timer_handler()` 的局部变量，一个读出了**栈填充值**，一个读出了**地址**。
**局部变量被改写成"填充值"和"指针"，是栈帧被覆盖的典型特征** —— 栈溢出把变量本身冲掉了。

**处理**：`APP_TASK_STACK_HEART_BYTES` 从 `2080` 改成 `4096`，立即正常出图。

**余量实测**：`[APP] alive: beat=1000 | free key 556 B / heart 1664 B / touch 496 B`
→ heart 实际用掉 **2432 B**，4096 B 只剩 40.6%。**P1 加 chart 曲线前必须再测一次高水位。**

| 如果这么加栈 | 结果 |
|---|---|
| 2080 B | 崩。栈帧被冲，`UNDEFINSTR` |
| 3072 B | 未实测，按 2432 B 用量推算余量只剩 20%，太紧 |
| **4096 B** | ✅ 稳定，余量 40% |

#### 坑 1：`LV_TICK_CUSTOM_INCLUDE "FreeRTOS.h"` 编译不过

LVGL 官方文档给的写法是：

```c
#define LV_TICK_CUSTOM_INCLUDE "FreeRTOS.h"
#define LV_TICK_CUSTOM_SYS_TIME_EXPR (xTaskGetTickCount() * portTICK_PERIOD_MS)
```

实际编译报两个错，且顺序互为死锁：

| 报错 | 根因 |
|---|---|
| `implicit declaration of 'xTaskGetTickCount'` | 该函数声明在 `task.h`，**`FreeRTOS.h` 不包含 `task.h`** |
| `#error "include FreeRTOS.h must appear in source files before include task.h"` | 想 include `task.h`，必须先 include `FreeRTOS.h` |

**处理**：加一层桥接头 `BSP/Framework/Inc/lv_freertos_tick.h`，内部按正确顺序 include 并做幂等保护，`lv_conf.h` 指向它：

```c
/* lv_freertos_tick.h */
#include "FreeRTOS.h"
#include "task.h"
#define LV_TICK_FREERTOS_MS()  ((uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS))

/* lv_conf.h */
#define LV_TICK_CUSTOM_INCLUDE "lv_freertos_tick.h"
#define LV_TICK_CUSTOM_SYS_TIME_EXPR  LV_TICK_FREERTOS_MS()
```

为什么不能直接在 `lv_conf.h` 里写两行 include：`lv_conf.h` 会被 LVGL 的 192 个 `.c` 任意包含，那些文件里 `FreeRTOS.h` 的包含状态不确定。

#### 坑 2：`lv_disp_draw_buf_init` 的第三个参数是**单块**像素数

```c
lv_disp_draw_buf_init(&draw_buf, buf1, buf2, size_px);
//                                             ↑ 每块各自的像素数
//                                             不是总字节数，也不是两块之和
```

单缓冲时 `buf2` 必须传 **NULL**，不能把同一个 `buf1` 传两次（会导致 HardFault）。

#### 坑 3：DMA2D M2M 的 `FGMAR` 是**源地址指针**，不是颜色值

`HAL_DMA2D_Init()` 不碰 `FGOR`，`DMA2D_SetConfig()` 的 M2M 分支也只写 `FGMAR`。所以：

```c
hdma2d.Init.Mode = DMA2D_M2M;              /* ← M2M，不是 R2M */
WRITE_REG(hdma2d.Instance->FGOR, 0U);      /* ← 必须显式清，否则残留旧值 */
HAL_DMA2D_Start(&hdma2d, (uint32_t)src, dst, w, h);
//                       ↑ 指针
```

| 写错的地方 | 症状 |
|---|---|
| 用 R2M 传颜色值 | 全屏纯色，或 BusFault |
| `FGOR` 没清 | 图像斜切。**只在"先 FillRect 再 CopyTo"的顺序下出现**，单独测 CopyTo 永远正常 |
| `OOR` 没设 | 逐行累进错位 |
| `NLR` 高低位写反 | 只画一个像素或越界 |

#### 坑 5：`LV_USE_GPU_STM32_DMA2D=1` 会让 `blend_mode != NORMAL` 悄悄掉回 CPU

打开 DMA2D 后，LVGL 会接管整个绘制上下文（`lv_hal_disp.c:104`）：

```c
#elif LV_USE_GPU_STM32_DMA2D
    driver->draw_ctx_init = lv_draw_stm32_dma2d_ctx_init;
```

这个模块把 `draw_ctx->blend` 换成 DMA2D 版本，但第一行就是一个**静默回退**：

```c
/* lv_gpu_stm32_dma2d.c:143 */
if(dsc->blend_mode != LV_BLEND_MODE_NORMAL) {
    lv_draw_sw_blend_basic(draw_ctx, dsc);   /* ← 掉回 CPU，没有任何日志 */
    return;
}
```

**好消息**：`draw_ctx->buf` 仍指向 `s_buf1/s_buf2`，不是直接写帧缓冲，**双缓冲没被打穿**。

**要记住的**：P1/P2 做辉光、叠加曲线之类用到 `LV_BLEND_MODE_ADDITIVE` 的效果时，那部分完全不享受 DMA2D。**如果发现某个控件特别慢，先查它的 `blend_mode`**，别去怀疑 SDRAM 带宽。

#### 坑 6：flush 的 `avg` 平均值会骗人，要看分块逻辑

`flush_cb` 拿到的区域高度不是固定的 40 行，而是由 `lv_refr.c` 现算：

```c
/* lv_refr.c:663 -> get_max_row() */
int32_t max_row = (uint32_t)disp->driver->draw_buf->size / area_w;
```

`draw_buf->size` 是**单块像素数**（本工程 240×40 = 9600），所以：

| 失效区宽度 | `max_row` | 单次实际搬运 | DMA2D 理论耗时 |
|---:|---:|---:|---:|
| 240（整行） | 40 | 9600 px | 136 µs |
| 120 | 80 → 截到区高 | 4800 px | 71 µs |
| 60 | 160 → 截到区高 | 2400 px | 38 µs |

`avg` 是所有 flush 的算术平均，**混合了不同大小的块**。所以它既不能代表最坏情况，也不能拿来和别的工程横向比。

> **正确用法**：`avg` 只看趋势（改配置前后对比），要算实际带宽必须分块统计像素数。本工程 `s_flush_cnt/s_flush_us` 只累计了次数和总时长，**没累计像素数** —— P1 若要精确定量，需再加一个 `s_flush_px` 计数器。

### 7.7 引入 LVGL 后的资源占用

| 项 | 引入前 | 引入后 | 增量 |
|---|---:|---:|---:|
| FLASH | 94,772 B (4.5%) | **330,392 B (15.8%)** | +235.6 KB |
| RAM (bss+data) | 43,512 B (22.1%) | **83,204 B (42.3%)** | +39.7 KB |
| 其中显示缓冲 | — | 38,400 B | 两块 240×40 |

RAM 增量主要是两块 draw_buf（各 19,200 B），与设计吻合。**内部 SRAM 还剩 108KB**，够 P1 阶段用。

**B0.7b 配置回正后的最终数字**（池移 SDRAM + DMA2D 开，commit `4605d99`）：

| 项 | 排查期临时配置 | **最终配置** | 变化 |
|---|---:|---:|---:|
| FLASH | 328,288 B | **330,480 B (15.76%)** | +2.2 KB（DMA2D 模块） |
| RAM | 150,776 B | **85,240 B (43.36%)** | **−65,536 B** |
| LVGL 池位置 | 内部 SRAM 64KB | **SDRAM 512KB @ `0xD0200000`** | 容量 ×8 |
| `LV_USE_GPU_STM32_DMA2D` | 0 | **1** | — |

RAM 减少的 65,536 B 正好等于原来内部 SRAM 里那块 64KB 静态池数组，**一个字节不差**，可作为"池确实搬走"的间接验证。
池改用 SDRAM 后 heart 栈余量从 1664 B 升到 **1740 B**（+76 B），这是 SDRAM 读写正确的第二重证据 —— 池若读回垃圾，`lv_timer_handler` 遍历对象树时必然崩栈。

**flush 实测**（240×40 双缓冲，DMA2D M2M）：

| 配置 | flush `avg` |
|---|---:|
| CPU `memcpy` 搬运（排查期） | 100 多 µs |
| **DMA2D M2M（最终）** | **80 µs** |

> ⚠️ 这 80 µs **不能**直接除以 9600 px 算带宽。原因见 §7.6 坑 6：实际单次搬运的像素数由失效区宽度决定，`avg` 是混合平均。

### 7.8 剩余工作

| 步骤 | 内容 | 验收 |
|---|---|---|
| ~~B0.7c~~ | ✅ 触摸输入驱动（`lv_indev_drv_t` + `read_cb`），见 §7.9 | 点 TAP ME 按钮变红/绿 + 串口 `UI: btn clicked #n` |
| ~~B0.7d~~ | ✅ 陀螺仪界面（三轴 bar + 300 点 chart），见 §7.10 | 转动板子条形与曲线跟动 |
| ~~B0.7e~~ | ✅ L3GD20 零偏标定 + raw 直通 bug 修复，见 §7.11 | 静置三轴均值归零 |
| ~~上板实测~~ | ✅ 已完成：栈余 key 548 / heart **1512** / touch 504 B；flush avg **80 µs** | 全部达标 |
| 收尾 | 关掉 `App_LVGL_SmokeTest()`（代码保留，调用点已注释） | — |

> 🔴 **上板第一件事看 `alive` 日志里 heart 栈余量。**
> 社区有大量"FreeRTOS 下 LVGL 栈不够直接 HardFault"的案例，而且不是栈溢出检测能报出来的，是直接跑飞。本任务 2080B 是估算值，低于 512B 就加大 `APP_TASK_STACK_HEART_BYTES`。
> **B0.7d 加 chart 曲线后已复测**：heart 栈余从 1740 B 降到 **1512 B**（−228 B），仍在安全区，**无需加栈**。这是 chart 绘制栈开销的实测值，P1 若再加控件要以这个为基线。

### 7.9 触摸接入 LVGL：为什么要经过一个全局变量中转

**架构**（三段分离，缺一不可）：

```
STMPE811 ──I2C3──▶ AppTouchTask ──▶ g_touch_point ──▶ lvgl_indev_read_cb ──▶ LVGL
                    （BSP_Touch_Read）   全局结构体       （AppHeartTask 里跑）
```

**为什么不直接在 `read_cb` 里读 I2C**：

`read_cb` 由 `lv_timer_handler()` 调用，也就是**跑在 AppHeartTask 上下文**里。而 `BSP_Touch_Read()` 单次约 1ms，内含最多 4ms 的卡死检测忙等。放进去等于每 30ms 卡住渲染任务 1~5ms，界面帧率直接塌掉。

**为什么不用队列/信号量**：

单生产者单消费者，且三个字段分别是 8/16 位，读写天然原子。中途可能会读到"x 已更新、pressed 还没变"的组合，LVGL 会当成一次坐标抖动吞掉，最多错一帧。

> ⚠️ **写入顺序有讲究**：必须先写 `x`/`y`，**最后**写 `pressed = 1`。反过来会出现"pressed=1 但坐标还是上一次的值"，按钮会闪一下旧位置。

**🔴 `read_cb` 的两个硬约定**：

| 约定 | 违反的后果 |
|---|---|
| 松手时**坐标必须保留最后值**，只把 `state` 改成 `LV_INDEV_STATE_RELEASED` | 清零坐标会让 LVGL 把抬起判定到 (0,0)，`LV_EVENT_CLICKED` 永远不触发 |
| `read_cb` 里**不能有任何阻塞** | 见上，会拖垮帧率 |

**`scroll_limit = 10` 的理由**：LVGL 默认 10。屏只有 240 宽，设大了一般的短拖动就滚不动列表；设小了按按钮时的手指抖动会被误判成滚动，`CLICKED` 丢失。

**旧的画点函数保留但不调用**：`app_touch_draw_mark()` / `app_touch_erase_mark()` 直接写帧缓冲，与 LVGL 局部刷新冲突（LVGL 下一帧就覆盖掉，还和 DMA2D 抢 FMC 总线）。留着是为了在 LVGL 出问题时能绕开它单独验证触摸读点。加了 `__attribute__((unused))` 压掉 `-Wunused-function`。

### 7.10 陀螺仪界面（B0.7d，commit `ee3b362`）

**布局**（240×320，全部 ASCII 标签，不用 `°/s`）：

```
y   0..20    标题行 "GYRO  +/-250dps  30ms  CAL"
y  22..70    X 轴卡片：轴名 + 数值 + 横条
y  72..120   Y 轴卡片
y 122..170   Z 轴卡片
y 172..316   曲线区（240×144，300 点 ≈ 9s @30ms）
```

**为什么选 bar 而不是 arc 表盘**：

| 方案 | 每个轴的刷新开销 | 是否需要追加字库 |
|---|---|---|
| `lv_bar` 横条 | 纯矩形填充，走 DMA2D 寄存器到内存，几十 µs | 否，复用 16px |
| `lv_arc` 表盘 | 描边 + 抗锯齿，每次重画整条弧 | **要**开 MONTSERRAT_32/34（+6~8KB flash） |

三个轴等权、同量程，肉眼直接比长短即可；arc 的"表盘"视觉收益抵不上开销和字库。

**内存代价**：chart 内部按 `point_cnt` 分配 3 条 series × 300 个 `lv_point_t`，`lv_point_t = 4B` → **3600 B**，从 LVGL 池（SDRAM 512KB）出，不占内部 SRAM。

**🔴 三个 LVGL v8 陷阱（都踩过）**：

| 陷阱 | 现象 | 正确写法 |
|---|---|---|
| `lv_obj_set_style_size` 参数个数 | `too many arguments` | v8.3 是 **3 参数** `(obj, value, selector)`，不是 v9 的 4 参数 |
| 新建 chart 的缓冲**未初始化** | 首帧拉出一条莫名的斜折线 | 必须 `lv_chart_set_all_value(chart, ser, 0)` 预填 |
| `lv_obj_create` 带默认样式 | 子对象位置被内边距整体推偏 | 卡片建完立刻 `lv_obj_remove_style_all()` |

**数值格式化不用 `%f`**：`ui_fmt_dps()` 在整数域拆位（`m = raw × 0.00875 × 100`，再取符号 + 整数部分 + 小数部分）。理由：
- newlib-nano 的 `%f` 走 `_printf_float`，每 30ms × 3 轴调用开销大一个量级
- 全程不出现 float，与 chart 的整数数据流一致

**🔴 负数取模的坑**：C 里 `-0.575 × 100 → -57`，`-57 % 100 = -57`，直接打印会变成 `-0.-57`。必须把符号单独取出来，小数部分永远取绝对值。

**配色**（深色仪表观感）：

| 用途 | 值 |
|---|---|
| X / Y / Z | `0x378ADD` 蓝 / `0x26A69A` 青 / `0xEF9F27` 琥珀 |
| 背景 / 卡片 / 轨道 | `0x101418` / `0x1B2229` / `0x2A323B` |
| 主文字 / 次要文字 | `0xF2F5F8` / `0x8B949E` |

**🔴 bar 的指示灯绝不能设渐变或非 NORMAL 混合模式**：`LV_USE_GPU_STM32_DMA2D` 对 `blend_mode != NORMAL` 的分支会**静默**回退到软件逐像素混合，没有日志，只表现为"界面突然变慢"。见 §7.6 坑 5。

### 7.11 L3GD20 零偏标定（B0.7e，commit `ffa1d69`）

#### 为什么必须做

任何真实陀螺仪静止输出都不是 0，而是 **0.1~2 dps 的固定偏差**。这个偏差积分一次就变成角度漂移，P1 的姿态会在几分钟内歪掉。**这是物理规律，调参解决不了。**

#### 🔴 零偏只能消"均值"，消不掉"抖动"

这一条最容易搞错，也是本阶段绕了三圈才认清的：

| 量 | 性质 | 能不能靠零偏扣掉 |
|---|---|---|
| 零偏（均值） | **确定性**偏差，秒级尺度上稳定可重复 | ✅ 能，正是标定做的事 |
| 噪声（标准差） | **随机**抖动，逐样本变化 | ❌ 不能，只能靠滤波 |

`P1-imu-attitude.md` 早期写的"静止时扣除后输出 < 0.2 °/s"**物理上做不到**。正确判据是该文档另一条：**静置 30 秒角度变化 < 1°**。

> 本工程有 `BSP/u429_disco_01/Inc/bsp_gyro.h:73` 和 `BSP/u429_disco_01/Src/bsp_gyro.c` 两处相关注释，都写明了这个区分。

#### 配置

| 项 | 值 | 理由 |
|---|---|---|
| 量程 FS | 250 dps，`CTRL_REG4 = 0x00` | 灵敏度 8.75 mdps/LSB，满量程 28571 LSB |
| ODR | **190 Hz**，`CTRL_REG1 = 0x4F` | P1 要求 200Hz 采样能力；95Hz 连"每样本唯一"都保证不了 |
| 带宽 BW | **12.5 Hz**（`BW=00`，不是笔误） | 带宽越低噪声越小，对"静止稳定"有利 |
| 采样点数 | 200 点 ≈ 1.05 s | 单次噪声 ±0.5 dps ÷ √200 ≈ 0.035 dps，够用 |

> ⚠️ **量程和灵敏度必须成对改**。改成 500dps 却不改系数，读数正好差 2 倍，而且看起来"转得挺正常，只是慢了一半"——极难发现。

`CTRL_REG1` 的 DR/BW 组合对照：

| DR | BW | ODR | 带宽 | `CTRL_REG1` |
|---|---|---|---|---|
| 00 | 00 | 95 Hz | 12.5 Hz | `0x0F`（B0.7d 及以前） |
| **01** | **00** | **190 Hz** | **12.5 Hz** | **`0x4F`（当前）** |
| 01 | 01 | 190 Hz | 20 Hz | `0x5F`（快速动作用） |
| 10 | 01 | 380 Hz | 20 Hz | `0x9F` |

#### 抖动检测：用极差，不用标准差

每轮记录三轴的 `vmin` / `vmax`，`max(vmax - vmin) > 3.0 dps` 即判这一轮板子被动了，重试（最多 3 轮）。

**为什么不用标准差**：
- 极差对"整段被缓慢转动"最敏感（标准差会被斜坡摊平）
- 不需要浮点、不需要第二遍遍历，代价只是两个 int16 比较

**为什么阈值 3.0 dps**：静止噪声 ±0.5 dps，留 6 倍余量。正常手持的轻微抖动不会误判，明显转动一定抓得住。

**全轮失败时零偏置 0 并继续开机**，不中断启动——宁可姿态漂一点，也不要上电黑屏。这是可用性优先的取舍。

#### 🔴 四个难点（四段式）

**难点 1：标定放在哪一步**

| 尝试 | 结果 |
|---|---|
| LVGL 之前、触摸校准之后 | ✅ **最终方案**。屏黑着，用户只觉得"开机慢 1.2 秒" |
| 界面建好之后（想显示"标定中"） | ❌ 做不到，见难点 2 |

**难点 2：`CALIBRATING...` 提示为什么显示不出来**

- **现象**：在标定前后调 `App_UI_SetCalibState(RUNNING/DONE)`，屏幕上从未出现 `CALIBRATING...`
- **原因**：`lv_label_set_text()` 只做 `lv_obj_invalidate()` **标脏区**，不画像素。真正出图是
  `lv_timer_handler() → _lv_disp_refr_timer() → flush_cb`，而这三步跑在 `AppHeartTask` 里；
  调度器要等 `App_Main()` 返回才启动，标定却在 `App_Main()` 内部阻塞。
  **于是 `CALIBRATING` 的存在时间是 0 微秒——第一次刷新时它已经变成 `CAL` 了。**
- **验证**：在 `SetCalibState(RUNNING)` 之后加一句 `BSP_LCD_Clear()`，屏幕立刻变黑——证明主上下文能直接操作屏，只是 LVGL 的那条链路没跑
- **处理**：把标定挪回 LVGL 之前，删掉 `APP_UI_CAL_RUNNING` 状态。要做真进度提示，得把标定拆成分段非阻塞状态机（P1 的事）

> 🔴 **通用教训**：任何"在调度器启动前设置的 LVGL 文字"，用户都看不到中间态，只看到第一次 `lv_timer_handler()` 时刻的最终值。

**难点 3：标定了但界面数字不离零（raw 直通 bug）**

- **现象**：界面标题显示 `CAL`，但静置时数字固定偏 `-0.6 ~ -0.8 dps`
- **原因**：`app_tasks.c` 把 `raw_*` 直接当 UI 数据用：
  ```c
  g_gyro_sample.x = g.raw_x;   // raw = 芯片输出了什么，没扣零偏
  ```
  `BSP_Gyro_Read()` 的 `*_dps` **确实扣了**零偏，代码没错。但 UI 和 `[GYRO]` 日志都走
  `g_gyro_sample`，它存的是 raw → **标定结果被整条链路绕过去了**。
  **B0.7d 时看不出来**，因为那时 `s_bias_lsb` 恒为 `{0,0,0}`，`raw - 0 == raw`。
  **是 B0.7e 加了标定，才把这个潜伏 bug 激活的。**
- **验证**：静置 33 点统计，看均值是否等于零偏本身
- **处理**：新增 `BSP_Gyro_GetBiasLsb()`，采样时减一次整数零偏；`raw_*` 保持不动（它是诊断凭证）

**难点 4：怎么判断"零偏扣干净了没有"**

这一条是整个阶段最容易出错的地方，**前后误判了三次**：

| 判断方式 | 为什么错 |
|---|---|
| 看瞬时值离不离零 | 噪声 ±0.5 dps 远大于待测的信号 |
| 用 6 个点算均值 | 置信区间 ±0.07，与待测信号同量级，判断天然无效 |
| 用 `SampleRaw` 的返回值当"残余" | 它返回**原始**均值不减零偏，必然 ≈ 零偏本身 |

**正确的做法**：静置 ≥30 点，算**均值 + 标准差 + 95% 置信区间**，看区间是否跨 0。

实测数据（n=33，修复前 / 修复后对比）：

| 轴 | bias | 修复前均值 | 修复后均值 | 修复后 95% CI |
|---|---|---|---|---|
| X | +0.026 | -0.026 | **+0.003** | [-0.055, +0.062] |
| Y | -0.805 | **-0.656** | **+0.023** | [-0.042, +0.088] |
| Z | -0.228 | **-0.274** | **+0.035** | [-0.058, +0.128] |

**修复前 Y/Z 的均值 ≈ bias 本身**，这是 raw 直通的铁证。修复后三轴置信区间**全部跨 0**。

**残余标准差**：X 0.160 / Y 0.178 / Z 0.256 dps——这是 L3GD20 的物理底噪，**属噪声不属偏差**，留给 P1 滤波处理。

#### 新增 API

| 函数 | 用途 |
|---|---|
| `BSP_Gyro_Calibrate(BSP_Gyro_Bias_t *out)` | 标定：200 点 × 3 轮，极差判抖动 |
| `BSP_Gyro_GetBias(BSP_Gyro_Bias_t *bias)` | 取零偏（dps），供 UI 显示 `CAL`/`RAW` |
| `BSP_Gyro_GetBiasLsb(int32_t out[3])` | 取零偏（LSB），供 `app_tasks` 做整数减法 |
| `BSP_Gyro_SampleRaw(uint16_t n, float dps[3])` | 短窗原始均值，**诊断用**，不减零偏 |

#### 零偏不落盘

不保存到 Flash / RTC 备份寄存器。理由：L3GD20 的零偏**随温度漂**，存下来的旧值往往比"这次不标"更差。每次上电重标才是最准的，而且省掉写 Flash 那一套复杂度。

#### 上电日志（正常形态）

```
[BSP] GYRO init ok: WHO_AM_I=0xD4, FS=250dps, ODR=190Hz
[BSP] GYRO calib: 3 x 200 samples (1200 ms)...
[BSP] GYRO calib: ok (round 1, range 1.08 dps)
[BSP] GYRO bias: +0.026 -0.805 -0.228 dps (3 -92 -26 LSB)
[APP] GYRO  : bias calibrated (round 1)
[APP] GYRO  : re-probe +0.045 -0.796 -0.245 dps (expect ~= bias, diff = trust)
[BSP] LVGL init ok: ...
```

**`re-probe` 与 `bias` 应该几乎相等**（实测差 < 0.02 dps，小于 1 个 LSB）。这不是 bug，恰恰**证明标定可信**——零偏在秒级尺度上稳定可重复，一次标定就够。

> ⚠️ 若两者差 1+ dps，才说明标定期板子被碰了，或 SPI 读取有问题。这是一个"标定可信度"指标，不是残余量。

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

### 8.3 HardFault 现场保存

**✅ 已实现**（`BSP/u429_disco_01/{Inc,Src}/bsp_fault.{h,c}` + `Core/Src/stm32f4xx_it.c` 的 USER CODE 段）。

**本工程的实现选择了"直接打印"而不是"存到内存 + 重启后打印"**：

| 方案 | 优点 | 缺点 |
|---|---|---|
| 存内存 + 重启打印 | 能自动恢复（看门狗场景必需） | 需要预留 RAM 区 + magic number + 启动时检查 |
| **直接打印（当前）** | 实现简单，现场不丢 | 停住不恢复，必须手动复位 |

选直接打印的理由：**本项目目前不做无人值守运行**，崩了人在旁边，看到串口就够。等 P3（USB 复合设备）需要长时间挂机时再补存内存那一套。

**打印内容**：

| 字段 | 来源 | 用途 |
|---|---|---|
| R0–R3 / R12 | 异常栈帧 | 函数参数残留，能反推"崩在哪个调用" |
| **PC** | 异常栈帧 | **直接指向出错的那条指令**，最有价值 |
| LR | 异常栈帧 | 返回地址，定位调用者 |
| CFSR / HFSR | `SCB->CFSR` / `SCB->HFSR` | 故障分类 |
| MMFAR / BFAR | 有效时打印 | 出错的内存地址 |

CFSR 会被进一步拆成人话：`IBUSERR` / `PRECISERR` / `UNALIGNED` / `DIVBYZERO` / `INVSTATE` 等。

#### 🔴 三个坑（都是上板前用反汇编发现的）

**坑 1：函数必须 `__attribute__((naked))`**

GCC 默认在函数最前面插 `push {r7}` 建栈帧。但进 HardFault 时**栈指针本身可能已经坏了**（栈溢出、野指针写穿），这句 push 会引发二次故障，现象是"崩了但串口一个字都没打出来"——恰好把这个调试手段废掉。

反汇编对比：

```asm
; 不加 naked —— 多了两句
0800fe04 <HardFault_Handler>:
 800fe04:  b480        push  {r7}          ← 🔴 危险
 800fe06:  af00        add   r7, sp, #0    ← 🔴 危险
 800fe08:  f3ef 8008   mrs   r0, MSP
 ...
; 加 naked —— 只剩三条
0800fe04 <HardFault_Handler>:
 800fe04:  f3ef 8008   mrs   r0, MSP
 800fe08:  4671        mov   r1, lr
 800fe0a:  f004 bae5   b.w   BSP_Fault_Handler
```

naked 函数体内不能有 C 语句（编译器不生成序言/收尾），所以原来的 `while(1)` 也得挪进汇编——不过这里本来就"不返回"，由 `BSP_Fault_Handler` 结尾的死循环负责。

**坑 2：栈帧要从 MSP 还是 PSP 取**

Cortex-M 进异常时把 R0-R3/R12/LR/PC/xPSR 压到**异常前正在用的那个栈**上。哪个栈由 `EXC_RETURN`（即 LR）的 **bit2** 决定：

| LR bit2 | 用的栈 | 场景 |
|:---:|---|---|
| 0 | MSP | 主上下文 / 中断里 |
| 1 | PSP | FreeRTOS 任务里 |

**选错栈会解析出完全无关的数值，比不打印还误导。** 所以入口汇编必须把 MSP 和 LR 都传进去。

**坑 3：故障上下文里不能用 `printf`**

- newlib 的 `vfprintf` 有静态缓冲区和 FILE 结构，故障前若正好在 printf 里崩，再进 printf 会二次故障
- printf 还依赖 `_write` → `BSP_UART1_Send` 里的 `s_ready` 判断和互斥量

所以 `bsp_fault.c` 自己实现了 `fb_putc/fb_puts/fb_puthex`，最后直接调**阻塞式** `HAL_UART_Transmit`。
没有十进制转换函数：现场里有价值的数值（PC/CDSR/BFAR）都是地址或位域，十六进制更直观。

#### 怎么验证（G1 判据 5）

`App/Src/app_main.c` 里有个开关：

```c
#define APP_FAULT_INJECT    0   /* 改成 1 烧一次 */
```

触发方式用的是 `__builtin_trap()`（编译器生成 `udf` 指令），**不是**往野地址写——原因见下面"坑 4"。

#### 🔴 坑 4：注入手段选错，两次都不报错

这个坑值得单独记，因为它反过来解释了"为什么有的野指针 bug 一声不响"。

**现象**：第一次用 `*(volatile uint32_t *)0x00000004 = 0xDEADBEEF`，第二次改用 `0x20040000`（自认为超出 192KB SRAM，必崩）。两次都是：串口打印了 `injecting hard fault now...`，紧接着打印了 `not reached (injection failed)`，程序照常跑完整个初始化，界面正常，心跳正常。**一个字都没进故障处理器。**

**原因**：Cortex-M 的总线互联对**同一地址区内的空洞**采用"默认从设备（default slave）"行为——读回 0、写丢弃，**不产生任何 fault**。

| 地址 | 落在哪个区 | 实际行为 |
|---|---|---|
| `0x00000004` | Code 区（别名窗口，只读） | 行为随 Boot 引脚映射变化，不可靠 |
| `0x20040000` | SRAM 区（`0x20000000+`）内，但超出 192KB 实体 | **静默丢弃，不报错** |

`0x20040000` 这一条是最反直觉的：地址"看着离谱"，但它仍在 SRAM 区内，所以总线互联按"这块没接器件"处理，而不是按"非法访问"处理。

**验证方法**：反汇编确认 `str r2, [r3]` 指令确实存在（不是被优化掉了），再用一行裸串口标记区分"没执行到"和"执行了没崩"：

```c
printf("[APP] FAULT : injecting hard fault now...\r\n");
{ const char m[] = "POINT-A\r\n"; (void)BSP_UART1_Send((const uint8_t *)m, sizeof(m) - 1U); }
APP_FAULT_TRIGGER();
printf("[APP] FAULT : !! not reached (injection failed)\r\n");
```

**处理**：改用 `__builtin_trap()`。它生成的 `udf` 是**指令解码阶段**的故障，与内存映射完全无关，这是唯一不依赖芯片拓扑的触发方式。

```c
#define APP_FAULT_TRIGGER()      __builtin_trap()
```

反汇编验证：

```asm
0801033c:  bl    puts
08010340:  deff  udf   #255        ← 注入点
```

#### 实测记录（2026-11-03，G1 判据 5 通过）

```
[APP] FAULT : injecting hard fault now...
*** HARDFAULT ***
stack: MSP
PC   : 0x08010340
LR   : 0x0801BCBF
R0   : 0x0000000A
R1   : 0x00000040
R2   : 0x00000000
R3   : 0x22400000
R12  : 0x0000000A
LR(raw): 0xFFFFFFF9
CFSR : 0x00010000
HFSR : 0x40000000
UFSR : UNDEFINSTR
--- halted, reset to reboot ---
```

逐项判读：

| 字段 | 值 | 含义 |
|---|---|---|
| `PC` | `0x08010340` | **精确等于 `udf #255` 的地址**，指到出错指令本体 |
| `CFSR` | `0x00010000` | UFSR bit0 = `UNDEFINSTR`，与预期故障类型一致 |
| `UFSR` | `UNDEFINSTR` | 位域解析分支正确（没打印成 MMFSR/BFSR） |
| `HFSR` | `0x40000000` | **`FORCED` 位**：UNDEFINSTR 未使能，被强制升级成 HardFault |
| `LR(raw)` | `0xFFFFFFF9` | `bit2=0` → MSP；`bit3=1`（M4 非安全态固定）；`bit4=1`（Handler 模式） |
| `stack` | `MSP` | 栈选择分支走对（`(lr & 0x04) == 0`） |
| `LR` | `0x0801BCBF` | 落在 `main()` 附近 —— **不是 `PC+2+1`**，见下 |

两个容易误判的点：

**① `HFSR = 0x40000000` 不是"又出了个问题"。** 它是 `FORCED` 位，说明 CFSR 里那个故障**本该走独立异常但没使能**（F429 复位后 `SHCSR.USGFAULTENA` 默认关闭），于是被提级。所以看到 `FORCED` + CFSR 有内容，恰恰是正常形态；反过来 `FORCED=1` 而 CFSR 全 0 才说明栈帧取错了。

**② `LR` 不等于 `PC+3` 是正常的。** `udf` 前面是 `bl puts`，进 `puts` 时 LR 被改成了返回地址；`udf` 在中断/异常发生时不更新 LR，所以现场里的 LR 是**上一层调用者（`App_Init` 的调用方）的返回地址**，不是 `udf` 的下一条。反汇编里紧跟 `udf` 的 `mov r0, r3` 是编译器排布的其他分支，不是返回点。

这也正好说明了 PC 和 LR 各自的价值：**PC 定位"死在哪"，LR 定位"谁叫来的"**，两个都要才够。

**噪声提示**：`R0/R1/R2/R12` 在这个例子里都是残值（`#10`、`#64`、0），没有诊断意义。故障现场真正有信息量的只有 **PC / CFSR / HFSR / BFAR（或 MMFAR）**，R0–R3 只在极少数场景（刚好是长度或指针参数）有用。

⚠️ 打开注入后永远到不了主循环，必须复位才能继续。验证完改回 `0`。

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
| 1 | SDRAM 8MB 全片 MemTest 通过 | 上电自动跑，串口打印 PASS | ☑ |
| 2 | 三张测试图全对（纯色/竖条/棋盘/坐标点） | 肉眼比对 | ☑ |
| 3 | `fps_probe` 三组数据落表 | 填满第 6.3 节的表 | ☑ |
| 4 | LVGL 一个页面 ≥30fps | 界面滑动流畅、`fps_probe` 读数 | ☑ |
| 5 | HardFault 注入能被捕获并打印现场 | `APP_FAULT_INJECT=1` 烧一次，看 `PC` 是否等于 `udf` 地址、`CFSR` 是否为 `0x00010000` | ☑ |
| 6 | `grep -r "HAL_" App/` 返回空 | 命令行检查（已查：仅注释中出现，无实际调用） | ☑ |
| 7 | **陀螺仪静置三轴均值归零（95%CI 跨 0）** | 静置 ≥30 点，统计均值+标准差 | ☑ |
| 8 | **界面标题显示 `CAL`** | 肉眼，不接串口也能判断标定生效 | ☑ |
| 9 | **heart 栈余量 > 512 B** | `alive` 日志，实测 1512 B | ☑ |

**10 分钟复现**：上电 → 看自检打印 → 看测试图 → 看 fps 数字 → 看陀螺仪静止归零 → 触发一次 HardFault。

> **判据 7 的注意点**：不能用瞬时值或少数几个点判断，必须做统计。理由见 §7.11 难点 4。
>
> **判据 5 的注意点**：判据是 `PC` 指到 `udf` 地址 + `CFSR = 0x00010000`，**不是**看 `BFAR`——因为用 `udf` 触发时不产生总线错，`BFAR` 无效（`BFARVALID` 为 0）。早期文档写的"BFAR 等于注入地址"已作废，原因见 §8.3 坑 4。

---

## 12. 简历表述模板（B0 阶段）

> 因为 B0 是"基建"，简历上通常作为项目背景一句带过，但面试时是加分项：

```
自建 STM32F429 板级支持包（BSP），完成 FMC SDRAM（8MB）驱动与全片自检、
LTDC 帧缓冲管理与 DMA2D 硬件加速封装，建立帧率基准工具测得全屏填充
XX fps、局部刷新 XX fps，将上层应用与硬件解耦为 bsp/drv/app 三层结构。
```

关键点：**有分层**、**有加速**、**有量化数字**。这三样比"会点灯"值钱得多。

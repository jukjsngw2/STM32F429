# MY_BOARD 默认配置核查报告

**核查对象**：`MY_BOARD/STM32F429/`（CubeMX 生成，2026-10-31）
**结论**：**引脚层 100% 正确，可以直接用**；但**时钟和工程结构有 2 个必须改的问题**，另外有 3 处配置超前于路线图。

---

## 0. 一句话总结

| 维度 | 评价 |
|---|---|
| 引脚分配（86 个引脚） | ✅ **全对**，与 MB1075-C01 原理图完全一致，连 `L3GD20_` 的标签都对 |
| 外设配置（FMC/SPI5/DMA2D） | ✅ 关键参数正确（0xD0000000、CAS3、SDCLK=HCLK/2、5.25Mbit/s） |
| **CPU 时钟** | ❌ **168MHz，应该是 180MHz**（这是 F407 的参数） |
| **LTDC 像素时钟** | ❌ **25MHz → 271Hz 刷新率**，严重超 ILI9341 规格，可能直接黑屏 |
| **工程结构** | ⚠️ `UnderRoot=false`、`ProjectStructure` 为空 |
| 配置范围 | ⚠️ 配了 USB **Host** + CRC + I2C3，超出 B0 需要，且 USB 方向与 P3 相反 |
| 工具链 | ⚠️ **CMake**，不是 CubeIDE 原生工程 |
| FreeRTOS 参数 | ✅ **配得很专业**（栈溢出检测=2、malloc 失败钩子、idle 钩子全开） |

---

## 1. 引脚层：全部正确（这是最难的部分，你已经做完了）

### 1.1 LTDC（22 个引脚）

| 信号 | 引脚 | | 信号 | 引脚 |
|---|---|---|---|---|
| LTDC_R2 | PC10 | | LTDC_G2 | PA6 |
| LTDC_R3 | PB0 | | LTDC_G3 | PG10 |
| LTDC_R4 | PA11 | | LTDC_G4 | PB10 |
| LTDC_R5 | PA12 | | LTDC_G5 | PB11 |
| LTDC_R6 | PB1 | | LTDC_G6 | PC7 |
| LTDC_R7 | PG6 | | LTDC_G7 | PD3 |
| LTDC_B2 | PD6 | | LTDC_HSYNC | PC6 |
| LTDC_B3 | PG11 | | LTDC_VSYNC | PA4 |
| LTDC_B4 | PG12 | | LTDC_CLK | PG7 |
| LTDC_B5 | PA3 | | LTDC_DE | PF10 |
| LTDC_B6 | PB8 | | | |
| LTDC_B7 | PB9 | | | |

**RGB565 用 R2–R7 / G2–G7 / B2–B7 共 18 根数据线**，这是正确的 6-6-6 → 取高 5-6-5 接法（R/B 各丢 1 位）。引脚表和 `docs/00-hardware.md` 完全一致。

### 1.2 FMC SDRAM（38 个引脚）

38 个 `FMC_` 信号，覆盖 `A0–A11`（12 位行地址）、`D0–D15`（16 位数据）、`BA0/BA1`、`SDCKE/SDNE/SDCLK/SDNWE/SDCAS/SDRAS`，以及 4 个 `NBL`。**与 IS42S16400J 的 12 行 × 8 列 × 4 bank × 16 位完全匹配。**

### 1.3 陀螺仪（关键确认）

| 引脚 | 标签 | 信号 |
|---|---|---|
| PC1 | `NCS_MEMS_SPI [L3GD20_CS_I2C/SPI]` | GPIO 输出（软片选） |
| PF7 | `SPI5_SCK [L3GD20_SCL/SPC]` | SPI5_SCK |
| PF8 | `SPI5_MISO [L3GD20_SDO]` | SPI5_MISO |
| PF9 | `SPI5_MOSI [L3GD20_SDA/SDI/SDO]` | SPI5_MOSI |
| PA1 | `MEMS_INT1 [L3GD20_INT1]` | EXTI |
| PA2 | `MEMS_INT2 [L3GD20_INT2]` | EXTI |

> **这是最有力的证据**：CubeMX 的引脚标签直接写着 **`L3GD20`**，不是 `I3G4250D`。所以"你的板子是 MB1075-C01、陀螺仪是 L3GD20、WHO_AM_I = 0xD4"这条结论**被你自己的工程验证了**。之前基于丝印的推断，现在有第二重证据。

SPI5 波特率 **5.25 MBits/s**（APB2 84MHz / 16）。L3GD20 最高支持 10MHz，5.25MHz 完全够用且有裕量。

---

## 2. ❌ 必须改：CPU 跑在 168MHz，不是 180MHz

```
RCC.SYSCLKFreq_VALUE=168000000
RCC.HCLKFreq_Value=168000000
RCC.PLLM=4   RCC.PLLN=168   RCC.PLLQ=7
RCC.APB1Freq_Value=42000000
RCC.APB2Freq_Value=84000000
```

**这是 F407 的参数，不是 F429 的。** 8MHz / 4 × 168 / 2 = 168MHz。

### 为什么必须改

| 影响 | 具体后果 |
|---|---|
| **SDRAM 只有 84MHz** | `SDClockPeriod=2` 表示 FMC = HCLK/2 = 42MHz……等等，看清楚：HCLK 168 → FMC 84MHz。改到 180 后变 90MHz。**带宽差 7%**，且 `docs/projects/B0-bsp.md` 里所有"SDRAM 180MB/s"的基准数据全部要重算 |
| **fps_probe 基线失效** | 你的帧率基准表是在 180MHz 下测的，跑在 168MHz 上会偏低约 7%，后面优化时对不上账 |
| **APB1 只有 42MHz** | F429 的 APB1 上限是 **45MHz**，用 42 是浪费。改到 180 后 APB1 = 45MHz 正好顶满 |
| **LTDC 像素时钟算出来不对** | 你现在的时序参数（HSync 10 / HBP 20 / HFP 10 / VSync 2 / VBP 4 / VFP 4）是按某个像素时钟算的，HCLK 一变，`PLLSAIN=50` 推出的 LTDC 时钟也变，画面可能偏移或抖动 |

### 怎么改（CubeMX 里 4 步）

1. **Clock Configuration** 页
2. `PLLM` 保持 **4**（HSE 8MHz / 4 = 2MHz 参考）
3. `PLLN` 从 **168** 改成 **180**（VCO = 2MHz × 180 = **360MHz**，在 100–432MHz 合法区间内）
4. `PLLP` 设为 **2**（360 / 2 = **180MHz**）
5. 确认右侧显示 **SYSCLK = 180 MHz**

改完回来看这几个值应该变成：

| 项 | 改前 | 改后 |
|---|---|---|
| SYSCLK | 168 MHz | **180 MHz** |
| HCLK | 168 MHz | **180 MHz** |
| APB1 (PCLK1) | 42 MHz | **45 MHz**（上限，正好顶满） |
| APB1 Timer | 84 MHz | **90 MHz** |
| APB2 (PCLK2) | 84 MHz | **90 MHz** |
| APB2 Timer | 168 MHz | **180 MHz** |
| FMC / SDRAM | 84 MHz | **90 MHz** |
| **PLLQ（USB 48MHz）** | `PLLQ=7` → 48MHz ✅ | `PLLQ=7` → **51.43MHz ❌** |

> ⚠️ **最后一行是连锁反应，必须理解**：
> - **168MHz** 时：VCO = 2 × 168 = 336MHz，`Q=7` → 336/7 = **48.00MHz** ✅ 正好给 USB
> - **180MHz** 时：VCO = 2 × 180 = 360MHz，`Q=7` → 360/7 = **51.43MHz** ❌ USB 不工作
>
> 而且 `Q` 只能取整数，`360/48 = 7.5` 取不到。**180MHz 和 USB 48MHz 在主 PLL 上无解。**

### 2.0 180MHz 与 USB 48MHz 的冲突，两个解法

| 方案 | 做法 | 适合 |
|---|---|---|
| **A. B0 阶段关掉 USB**（推荐） | 改 180MHz，`.ioc` 里不勾 USB_HOST。等 P3 再回来处理 | ✅ **现在选这个**。B0 完全不需要 USB |
| **B. 用 PLLSAI Q 分频产生 48MHz** | 保持 SYSCLK=180，配置 PLLSAI：`PLLSAIN=72` → VCO=144MHz，`PLLSAIQ=3` → **48.00MHz** | P3 阶段用。CubeMX 的 Clock Configuration 页下部有 PLLSAI 配置框 |

> ⚠️ **方案 B 是 ST 官方对 F429 的标准解法**。F429 有独立的 PLLSAI，专门给 LTDC 和 USB 供时钟。

### 2.1 LTDC 像素时钟：**25MHz → 271Hz，严重超规格**

**先看真实代码**（`.ioc` 里只记了 `PLLSAIN=50`，另外两个参数要看生成结果）：

```c
// Core/Src/ltdc.c:91-104
RCC_PeriphCLKInitTypeDef PeriphClkInitStruct = {0};
PeriphClkInitStruct.PeriphClockSelection = RCC_PERIPHCLK_LTDC;
PeriphClkInitStruct.PLLSAI.PLLSAIN = 50;
PeriphClkInitStruct.PLLSAI.PLLSAIR = 2;
PeriphClkInitStruct.PLLSAIDivR = RCC_PLLSAIDIVR_2;
```

**LTDC 时钟的完整公式**（注意有**三个**分频器，容易漏）：

```
PLLSAI VCO = (HSE / PLLM) × PLLSAIN = (8M / 4) × 50 = 100 MHz
LTDC 像素时钟 = VCO / PLLSAIR / PLLSAIDivR = 100 / 2 / 2 = 25.00 MHz
```

这和 `.ioc` 里的 `RCC.LCDTFTFreq_Value=25000000` 完全吻合。

**刷新率算一下**（你的时序：HSync 10 / HBP 20 / HFP 10 / VSync 2 / VBP 4 / VFP 4）：

```
水平总长 = 240 + 10 + 20 + 10 = 280
垂直总长 = 320 + 2 + 4 + 4    = 330
总像素   = 280 × 330 = 92,400
刷新率   = 25,000,000 / 92,400 = 270.6 Hz
```

**270Hz 对 ILI9341（2.4" 240×320）严重超规格。** 这块屏典型规格是 **60Hz**，多数模组最高认到 ~70–120Hz。后果：

| 现象 | 原因 |
|---|---|
| 画面抖动 / 闪烁 / 局部错位 | 屏的源极驱动跟不上这么快行扫描 |
| **完全黑屏但代码不报错** | 屏内部时序锁不上，直接不工作 |
| 偶发花屏（尤其温度变化时） | 时序裕量被吃光 |

> **这是本报告里第二个必须改的地方，而且可能比时钟更紧急**——不改的话，B0.4 一上电就可能什么都不显示，然后你会花两天怀疑 SDRAM。

**240×320@60Hz 需要多少像素时钟**：

```
92,400 × 60 = 5.54 MHz
```

即 `LCDTFTFreq_Value` 应在 **5.5 MHz 左右**。（ST 官方 F429I-DISCOVERY 例程用 5.25MHz，与此吻合。）

#### 改法：调 PLLSAI 三个参数（能精确命中 60Hz）

穷举 `PLLSAIN` × `PLLSAIR(2–7)` × `PLLSAIDivR(2/4/8/16)`，找 55–70Hz 区间的组合：

| PLLSAIN | PLLSAIR | PLLSAIDivR | 像素时钟 | 刷新率 | 评价 |
|---|---|---|---|---|---|
| **50（当前）** | **2** | **2** | **25.00 MHz** | **270.6 Hz** | ❌ 严重超规格 |
| 50 | 2 | 8 | 6.25 MHz | 67.6 Hz | ✅ 可用 |
| 50 | 5 | 4 | 5.00 MHz | 54.1 Hz | ✅ 略低但安全 |
| **28** | **5** | **2** | **5.60 MHz** | **60.6 Hz** | ✅✅ **最接近 60Hz** |
| **22** | **4** | **2** | **5.50 MHz** | **59.5 Hz** | ✅✅ **也几乎正中** |
| 23 | 4 | 2 | 5.75 MHz | 62.2 Hz | ✅ 可用 |

> **推荐 `PLLSAIN=28, PLLSAIR=5, PLLSAIDivR=2`** → **5.60MHz / 60.6Hz**。这是全表里最贴近 60Hz 的整数组合，且 VCO=56MHz 在合法区间（50–432MHz）内。

**CubeMX 里怎么改**：

Clock Configuration 页下半部分有 **PLLSAI Configuration** 区域：

| 参数 | 当前 | 改成 |
|---|---|---|
| PLLSAIN | 50 | **28** |
| PLLSAIR | 2 | **5** |
| PLLSAIDivR | `RCC_PLLSAIDIVR_2` | **保持 2**（就是下拉框的 `/2`） |

改完右侧 `LCD-TFT clocks` 应显示 **5.6 MHz**。

#### 备选：只动 `PLLSAIDivR`（最小改动）

如果不想记三个数，**只把 `PLLSAIDivR` 从 `/2` 改成 `/8`**：

```
100 / 2 / 8 = 6.25 MHz → 67.6 Hz
```

67.6Hz 略高于 60，但在 ILI9341 的容忍范围内，**而且只改一个下拉框，最不容易记错**。这是"能跑就行"的最短路径。

#### ⚠️ 一处自我更正

我前面分析时先按 `PLLSAIR=4` 推过 25MHz，那个是**巧合**——真实值是 `R=2, DivR=2`，两者刚好都等于 4。**结论（25MHz / 271Hz）没错，但推导路径错了**，现在以 `ltdc.c` 里的代码为准。

另外我在更早一版里写过"改 180MHz 后要重新核 PLLSAI 确认 LTDC 像素时钟"——**这句也是错的**。PLLSAI **完全独立于主 PLL**，输入只取 `HSE/PLLM`，改主 PLL 的 N 不会动到它。LTDC 的 25MHz 问题是独立的、本来就错的，跟 168/180 无关。

### 2.2 三个时钟的独立性（这张表要记住）

| 时钟 | 来源 | 改主 PLL 时会变吗 |
|---|---|---|
| SYSCLK / HCLK / APBx | 主 PLL（PLLM/N/P） | ✅ 会变 |
| **USB 48MHz** | **主 PLL 的 PLLQ** | ✅ **会变**（这就是 180MHz 下 USB 坏掉的原因） |
| **LTDC 像素时钟** | **PLLSAIR**（独立 PLL） | ❌ 不会变 |
| SAI 音频时钟 | PLLSAIQ | ❌ 不会变 |

**所以 168→180 只影响两件事：所有 APB 外设（变快 7%）和 USB（从 48MHz 变 51.43MHz 而失效）。** LTDC 的 25MHz 问题是独立的、本来就错的，跟 168/180 无关。

---

## 3. ⚠️ 必须改：工程结构两项

```
ProjectManager.UnderRoot=false
ProjectManager.ProjectStructure=（空）
```

### 3.1 `UnderRoot=false`

这就是上一轮我特意警告的那个坑。**现在 CubeMX 会把代码生成到你 `.ioc` 所在的目录下**——你目前 `.ioc` 就在 `MY_BOARD/STM32F429/`，所以内容是对的，但如果你哪天把 `.ioc` 换位置或者用 CubeMX 打开后点生成，行为可能不符合预期。

**改法**：Project Manager → Project → ✅ 勾上 **Generate Under Root**。

### 3.2 `ProjectStructure` 为空

空值 = **Basic 结构**。但你的目录看起来是 Advanced 的样子（`Core/Inc`、`Core/Src`）……实际上 Basic 也会有 `Core/`，区别在于**中间件怎么放**。

你现在有 `Middlewares/Third_Party/FreeRTOS/` 和 `Middlewares/ST/STM32_USB_Host_Library/`，这已经是 Advanced 的排布了。**空值可能是 CubeMX 版本差异**（较新版本把 Basic/Advanced 合并成了一个多选项，用其他字段表达）。

**建议**：打开 CubeMX 看 Project Manager 页，如果能看到 Application Structure 选择器，**显式选 Advanced**；如果看不到这个选项（新版已移除），那就不用管，因为你现在生成的已经是正确结构。

---

## 4. ⚠️ 工具链是 CMake，不是 CubeIDE 原生工程

```
ProjectManager.TargetToolchain=CMake
```

目录里有 `CMakeLists.txt`、`CMakePresets.json`、`cmake/stm32cubemx/`，而**没有 `.project` / `.cproject`**。

### 这意味着什么

| 方面 | 影响 |
|---|---|
| 编译方式 | 命令行 `cmake --preset Debug && cmake --build build/Debug`，或用 VS Code + STM32 扩展 |
| 调试 | 需要手动配 `launch.json`，或用 STM32CubeProgrammer 单独烧 |
| **和你前面的文档不一致** | `docs/00-repo-layout.md` 第 4 节写的"New → Folder → Advanced → Link to alternate location"是 **CubeIDE 的操作**，CMake 工程里没有这个菜单 |
| 但 | **CMake 其实更好管共享代码**——在 `CMakeLists.txt` 的 `target_sources()` / `target_include_directories()` 里加路径就行，纯文本，比 IDE 的链接文件夹更透明、更好版本控制 |

### 我的建议

**保留 CMake，别改。** 理由：

1. 你已经生成了，改工具链要重来一遍
2. CMake 加共享代码比 CubeIDE 更简单（见下面第 5 节）
3. VS Code + STM32 扩展的体验现在很好了

**但要把 `docs/00-repo-layout.md` 第 4 节补一个 CMake 版本的操作说明。** 这件事我来做。

---

## 5. 配置超出 B0 范围（不算错，但建议砍）

你配了这些，**B0 阶段用不到**：

| 已配 | B0 需要吗 | 建议 |
|---|---|---|
| **USB_OTG_HS + USB_HOST (CDC)** | ❌ 不需要，那是 P3 | **关掉**。理由见 2 节的 PLLQ 冲突，留着会逼你在时钟上让步 |
| **FreeRTOS**（defaultTask，4096 栈，32KB 堆） | ⏳ B0.10 才需要 | **可以留**，这是 B0.10 的基线，且配得合理 |
| **CRC** | ❌ | 关掉（CubeMX 默认会勾，没坏处也没用） |
| **I2C3**（PA8/PC9，标签写 `ACP/RF_SCL`） | ❌ B0 不需要 | 关掉，P1 接 MPU6050 时才需要 |
| **TIM1**（ClockSourceINT） | ⏳ 用作了 HAL timebase | **留**，`stm32f4xx_hal_timebase_tim.c` 说明它在给 HAL 提供 1ms 心跳，这是 FreeRTOS 下的标准做法（SysTick 归 RTOS） |
| **USART1** | ✅ G0 的 printf 要用 | **留** |
| **DMA2D / FMC / LTDC / SPI5** | ✅ 都是 B0 核心 | **留** |

### 为什么建议关掉 USB Host

看你实际配的是什么：

```
USB_HOST.VirtualModeHS=Cdc
USB_OTG_HS.VirtualMode-Host_FS=Host_FS
PB13=VBUS_HS, PB14=OTG_HS_DM, PB15=OTG_HS_DP
```

这是 **USB Host，CDC 类**，接在 **HS 控制器跑 FS 速度**上。而你的 P3 项目需要的是 **USB Device（复合设备：HID + CDC）**。

**方向是反的**——Host 是"板子去识别 U 盘/鼠标"，Device 是"板子被电脑识别成鼠标/串口"。P3 要的是后者。

所以这份配置的 USB 部分**不是 P3 的起点**，留着只会干扰。**建议先关掉，P3 时重新配 Device 模式。**

---

## 6. 一处值得表扬的细节

```
FREERTOS.configCHECK_FOR_STACK_OVERFLOW=2
FREERTOS.configUSE_MALLOC_FAILED_HOOK=1
FREERTOS.configUSE_IDLE_HOOK=1
FREERTOS.configUSE_APPLICATION_TASK_TAG=1
FREERTOS.configUSE_COUNTING_SEMAPHORES=1
FREERTOS.configUSE_RECURSIVE_MUTEXES=1
```

**这 6 个选项全开，是懂行的人才会配的。**

- `CHECK_FOR_STACK_OVERFLOW=2`：栈溢出检测用"填魔数"方式（比方法 1 更可靠），配合 `uxTaskGetStackHighWaterMark()` 能提前发现栈不够
- `MALLOC_FAILED_HOOK`：堆耗尽时能抓到，否则表现为随机死机
- `IDLE_HOOK`：低功耗钩子预留位

**这几个默认值是 CubeMX 不勾的**，说明你（或模板）认真调过。保持。

---

## 7. 行动清单（按优先级）

### P0 · 现在就改（5 分钟）

**时钟页（Clock Configuration）两处：**

- [ ] **主 PLL 改 180MHz**：`PLLN` 168→**180**，`PLLP=2` → SYSCLK=180MHz
- [ ] **PLLSAI 改 LTDC 时钟**：`PLLSAIN` 50→**28**，`PLLSAIR` 2→**5**，`PLLSAIDivR` 保持 **/2** → **5.60MHz / 60.6Hz**（当前 25MHz / **271Hz**，会黑屏）

**Project Manager 页一处：**

- [ ] 勾上 **Generate Under Root**

**外设页两处：**

- [ ] **关掉 USB_HOST**（避开 PLLQ=7 在 180MHz 下只能出 51.43MHz；且方向与 P3 相反）
- [ ] 关掉 **CRC**、**I2C3**（B0 用不到）

### P1 · 重新生成后验证（5 分钟）

- [ ] GENERATE CODE，编译 0 error
- [ ] 串口打印 `HAL_RCC_GetSysClockFreq()` → 应为 **180000000**
- [ ] 打印 `HAL_RCC_GetPCLK1Freq()` → 应为 **45000000**
- [ ] 打印 `HAL_RCC_GetPCLK2Freq()` → 应为 **90000000**
- [ ] 屏能点亮（B0.4 的测试图）
- [ ] 确认 `stm32f4xx_hal_timebase_tim.c` 还在（TIM1 作 HAL 心跳，FreeRTOS 下必须有）

> ⚠️ **如果 B0.4 上电还是黑屏**：第一个怀疑对象不是 SDRAM，而是 LTDC 像素时钟/时序。用 `docs/projects/B0-bsp.md` 4.2 节的四种测试图分诊（纯色 → 竖条 → 棋盘 → 角点），能定位是"根本没出图"还是"出了但错位"。

### P2 · 结构落地（30 分钟）

- [ ] 建 `App/Inc`、`App/Src`，写空 `app_main()`
- [ ] 改 `CMakeLists.txt` 加 `App/` 的源文件和 include（见第 8 节模板）
- [ ] 把 `MY_BOARD/STM32F429/` 移到 `projects/B0_base/`，**或**保留 `MY_BOARD` 但明确写进约定文档
- [ ] 引用 `BSP/`（CMake 版，见第 8 节）
- [ ] 点灯验证 → git commit

### P3 · 文档同步（我来做）

- [ ] `docs/00-repo-layout.md` 第 4 节补 **CMake 版**的共享代码接法（原来只有 CubeIDE 版）
- [ ] `docs/00-hardware.md` 补一句"引脚分配已由 MY_BOARD 工程验证"
- [ ] `docs/projects/B0-bsp.md` 的 SDRAM 带宽数字改为 180MHz 基准（90MHz FMC）

---

## 8. CMake 加共享代码的模板

放在 `CMakeLists.txt` 的对应注释位置：

```cmake
# ---- 用户源码：App/ ----
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_main.c
    # 以后每个新文件加一行
)

# ---- 用户头文件 ----
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Inc
    # 共享层：BSP
    ${CMAKE_CURRENT_SOURCE_DIR}/../../BSP/u429_disco_01/Inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../../BSP/Components/l3gd20/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../../BSP/Components/ili9341/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../../BSP/Framework/Inc
)

# ---- 共享层源码（用 GLOB 省事，或者一个个列）----
file(GLOB BSP_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/../../BSP/u429_disco_01/Src/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../BSP/Components/*/src/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../BSP/Framework/Src/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../BSP/Framework/Src/port/*.c
)
target_sources(${CMAKE_PROJECT_NAME} PRIVATE ${BSP_SOURCES})
```

> **`file(GLOB)` 的坑**：新增 `.c` 文件后 CMake 不会自动感知，要重新跑一次 `cmake --preset Debug`（不是只 `--build`）。如果嫌烦，就老实一个个列出来——**列出来反而更安全**，因为漏了会编译报错，而 GLOB 漏了可能悄悄少编译一个文件。

---

## 9. 帧缓冲与 SDRAM 的地址冲突（B0.3 要处理）

这是**不能忘的一条**，因为你现在的配置里两者指向同一个地址：

```c
// Core/Src/ltdc.c:71
pLayerCfg.FBStartAdress = 0xD0000000;

// Core/Src/fmc.c:47,51
hsdram1.Init.SDBank = FMC_SDRAM_BANK2;              // 基址 0xD0000000
hsdram1.Init.InternalBankNumber = FMC_SDRAM_INTERN_BANKS_NUM_4;
```

| 项 | 地址 |
|---|---|
| SDRAM 物理起始 | `0xD0000000`（FMC Bank2，8MB 到 `0xD07FFFFF`） |
| LTDC 帧缓冲 Layer0 起始 | `0xD0000000` ← **同一个地址** |

**现在能工作**（单缓冲直接铺在 SDRAM 开头），但 `docs/projects/B0-bsp.md` 要求的是**双缓冲 + LVGL 内存池 + 贴图区**，必须重新规划：

```
0xD0000000 ─┬─ FrameBuffer 0   153,600 B   (240×320×2)
0xD0025800 ─┼─ FrameBuffer 1   153,600 B
0xD004B000 ─┼─ LVGL 内存池      约 1 MB
0xD014B000 ─┼─ 精灵/贴图区      约 2 MB
0xD034B000 ─┼─ 其它应用内存     剩余 ~4.8 MB
0xD0800000 ─┘ (8MB 边界)
```

> 算一下：153,600 B = `0x25800`。所以 FB0 = `0xD0000000`，FB1 = `0xD0000000 + 0x25800 = 0xD0025800`。**两个帧缓冲都要 32 字节对齐**（DMA2D 性能），`0x25800` 是 32 的整数倍（0x25800/32 = 3072），天然满足。

**改哪里**：`pLayerCfg.FBStartAdress` 是 CubeMX 生成的，你**不能直接改**（会被覆盖）。正确做法：

1. CubeMX 里保持 `FBStartAdress = 0xD0000000`
2. 在 `BSP/u429_disco_01/Src/bsp_lcd.c` 里写 `bsp_lcd_set_framebuffer(uint32_t addr)`，内部调 `HAL_LTDC_SetAddress()`
3. 双缓冲切换时调它

---

## 附：完整配置清单（供核对）

| 项 | 值 |
|---|---|
| MCU | STM32F429ZITx |
| 固件包 | STM32Cube FW_F4 V1.28.3 |
| 工具链 | CMake |
| 优化等级 | `-O2`（CompilerOptimize=6） |
| 堆 / 栈 | 0x200 / 0x400 |
| KeepUserCode | ✅ true |
| CoupleFile | ✅ true（= 每个外设独立 .c/.h） |
| 引脚总数 | 86 |
| **SYSCLK** | **168 MHz**（PLLM=4, PLLN=168, PLLP=2）❌ 应为 180 |
| **PLLQ / USB** | **48.00 MHz**（336/7）✅ 但改 180 后会变 51.43 ❌ |
| **PLLSAI** | `PLLSAIN=50, PLLSAIR=2, PLLSAIDivR=2` |
| **LTDC 像素时钟** | **25.00 MHz → 271 Hz** ❌ 应为 ~5.5MHz / 60Hz |
| LTDC 时序 | HSync 10 / HBP 20 / HFP 10 / VSync 2 / VBP 4 / VFP 4 |
| LTDC 像素格式 | RGB565 |
| LTDC 分辨率 | 240 × 320 |
| LTDC 帧缓冲 | `0xD0000000`（⚠️ 与 SDRAM 基址重合，见第 9 节） |
| SDRAM Bank | **FMC_SDRAM_BANK2**，内部 4 bank |
| SDRAM 基址 | `0xD0000000` |
| SDRAM CAS | 3 |
| SDRAM 时钟 | `FMC_SDRAM_CLOCK_PERIOD_2` = HCLK/2（168MHz 下 84MHz，180MHz 下 90MHz） |
| SPI5 | Master，5.25 Mbit/s（APB2/16） |
| FreeRTOS | defaultTask 4096 字栈，堆 32KB，栈溢出检测=2 |
| TIM1 | HAL timebase（`stm32f4xx_hal_timebase_tim.c`） |
| USART1 | Async（VCP printf） |
| I2C3 | PA8/PC9 ❌ B0 不需要 |
| USB | OTG_HS + Host CDC ❌ 方向与 P3 相反，建议关 |

# 01 · MY_BOARD 工程核查

**工程**：仓库根目录（`D:/workbuddytemp/STM32F429DISCOVERY/MY_BOARD/STM32F429/`，CubeMX 生成 + VS Code 编译通过）
**核查日期**：2026-11-01
**当前决定**：CPU **168MHz**（不变），工具链 **CMake + Ninja**

---

## 1. 引脚层：86 个引脚全部正确

这是四个项目里最容易配错的部分，**已经做对了**。

### 1.1 LTDC（22 引脚）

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

RGB565 用 R2–R7 / G2–G7 / B2–B7 共 18 根数据线，是正确的 6-6-6 接法（取高 5-6-5）。

### 1.2 FMC SDRAM（38 引脚）

`A0–A11`（12 位行地址）、`D0–D15`（16 位数据）、`BA0/BA1`、`SDCKE/SDNE/SDCLK/SDNWE/SDCAS/SDRAS`、4 个 `NBL`。

与 IS42S16400J 的 **12 行 × 8 列 × 4 bank × 16 位** 完全匹配。

### 1.3 陀螺仪

| 引脚 | 标签 | 信号 |
|---|---|---|
| PC1 | `NCS_MEMS_SPI [L3GD20_CS_I2C/SPI]` | GPIO 输出（软片选） |
| PF7 | `SPI5_SCK [L3GD20_SCL/SPC]` | SPI5_SCK |
| PF8 | `SPI5_MISO [L3GD20_SDO]` | SPI5_MISO |
| PF9 | `SPI5_MOSI [L3GD20_SDA/SDI/SDO]` | SPI5_MOSI |
| PA1 | `MEMS_INT1 [L3GD20_INT1]` | EXTI |
| PA2 | `MEMS_INT2 [L3GD20_INT2]` | EXTI |

> **硬件身份的第二重证据**：CubeMX 的引脚标签直接写着 **`L3GD20`**，不是 I3G4250D。所以"MB1075-C01 + L3GD20 + WHO_AM_I=0xD4"这条结论，除了丝印之外现在有了工程层面的确认。

SPI5 = 5.25 Mbit/s（APB2 84MHz / 16）。L3GD20 最高 10MHz，够用且有裕量。

---

## 2. 时钟配置（168MHz，已定）

```
HSE 8MHz → PLLM=4 (2MHz 参考) → PLLN=168 (VCO=336MHz) → PLLP=2 → SYSCLK=168MHz
```

| 时钟 | 值 | 说明 |
|---|---|---|
| SYSCLK | **168 MHz** | ✅ 已确定，不改 |
| HCLK | 168 MHz | AHB 分频 =1 |
| APB1 (PCLK1) | **42 MHz** | 上限 45MHz，有裕量 |
| APB1 Timer | 84 MHz | = PCLK1 × 2 |
| APB2 (PCLK2) | **84 MHz** | 上限 90MHz |
| APB2 Timer | 168 MHz | = PCLK2 × 2 |
| FMC (SDRAM) | **84 MHz** | HCLK / 2 |
| **USB 48MHz** | **48.00 MHz** | ✅ `PLLQ=7` → 336/7 = 48 正好 |

### 2.1 为什么 168MHz 是个好选择

| 对比项 | 168MHz | 180MHz |
|---|---|---|
| SDRAM 带宽 | 84 MB/s | 90 MB/s |
| 全屏 240×320 理论刷新上限 | ~550 fps | ~590 fps |
| **USB 48MHz 时钟** | ✅ 主 PLL 直接得出 | ❌ 必须额外配 PLLSAI |
| 与 ST 官方 F429I-Discovery 例程一致 | ✅ 是 | 否 |

> **结论**：168MHz 少 7% 性能，但 USB 时钟天然正确、和所有官方例程对得上、参考手册里的时序例子也基于此。**这不是妥协，是更省事的选择。** 后面所有文档的性能基准都按 168MHz / 84MB/s 写。

### 2.2 时钟来源独立性（改代码前必须看懂）

| 时钟 | 来源 | 改主 PLL 会变吗 |
|---|---|---|
| SYSCLK / HCLK / APBx | 主 PLL（M/N/P） | ✅ 会变 |
| USB 48MHz | **主 PLL 的 PLLQ** | ✅ 会变 |
| **LTDC 像素时钟** | **PLLSAIR**（独立的第二个 PLL） | ❌ **不会变** |

**LTDC 时钟的完整公式有三个分频器**，容易漏最后一个：

```
LTDC 像素时钟 = PLLSAI_VCO / PLLSAIR / PLLSAIDivR
其中 PLLSAI_VCO = (HSE / PLLM) × PLLSAIN
```

---

## 3. ⚠️ 一个待处理的问题：LTDC 刷新率 271Hz

**这条不影响编译，但 B0.4 点亮屏幕时很可能出问题。**

### 3.1 当前配置

```c
// Core/Src/ltdc.c:101-103
PeriphClkInitStruct.PLLSAI.PLLSAIN = 50;
PeriphClkInitStruct.PLLSAI.PLLSAIR = 2;
PeriphClkInitStruct.PLLSAIDivR = RCC_PLLSAIDIVR_2;
```

代入公式：

```
VCO = (8/4) × 50 = 100 MHz
LTDC 像素时钟 = 100 / 2 / 2 = 25 MHz
```

### 3.2 实际刷新率

时序参数（CubeMX 里配的）：

```
HSync=10, HBP=20, HFP=10  →  水平总长 = 240+10+20+10 = 280
VSync=2,  VBP=4,  VFP=4   →  垂直总长 = 320+2+4+4    = 330
```

```
总像素 = 280 × 330 = 92,400
刷新率 = 25,000,000 / 92,400 = 270.6 Hz
```

### 3.3 为什么 271Hz 危险

ILI9341（2.4" 240×320）的典型工作频率是 **60Hz**，多数模组最高认到 **~100-120Hz**。

| 现象 | 原因 |
|---|---|
| 画面抖动 / 闪烁 | 源极驱动跟不上行扫描速度 |
| **完全黑屏但不报错** | 屏内部时序锁不上，直接罢工 |
| 偶发花屏（温度变化时更明显） | 时序裕量被吃光 |

**风险点**：如果不改，B0.4 第一次点亮时可能什么都不显示。这时候人本能会去查 SDRAM、查 DMA2D、查 framebuffer 地址——**全都不是原因**，白花两天。

### 3.4 改法（等真出问题时再做）

**240×320 @ 60Hz 需要像素时钟 = 92,400 × 60 = 5.54 MHz**

穷举 `PLLSAIN × PLLSAIR(2–7) × PLLSAIDivR(2/4/8/16)`，最贴近 60Hz 的组合：

| PLLSAIN | PLLSAIR | PLLSAIDivR | 像素时钟 | 刷新率 |
|---|---|---|---|---|
| 50（当前） | 2 | 2 | 25.00 MHz | **270.6 Hz** ❌ |
| **28** | **5** | **2** | **5.60 MHz** | **60.6 Hz** ✅ |
| 22 | 4 | 2 | 5.50 MHz | 59.5 Hz ✅ |
| 50 | 2 | 8 | 6.25 MHz | 67.6 Hz ✅（只改这一项） |

> **最小改动方案**：只把 `PLLSAIDivR` 从 `/2` 改成 `/8`。一个下拉框，67.6Hz 也能跑。

### 3.5 判断流程（B0.4 上电时用）

```
屏幕不亮？
│
├─ 背光亮但全黑  → 先查 LTDC 像素时钟（本节）
│                  用四种测试图分诊，见 B0-bsp.md 4.2
│
├─ 背光也不亮    → 查背光引脚 / 供电
│
└─ 能显示但错位  → 查 HBP/VBP/HFP/VFP 时序参数
```

---

## 4. 工程结构现状

```
STM32F429/                        ← 仓库根即在这里
├─ STM32F429.ioc                  ★ 工程源头，必须提交
├─ .mxproject                     CubeMX 缓存，也提交
├─ CMakeLists.txt / CMakePresets.json
├─ .vscode/                       VS Code 配置（c_cpp_properties + settings）
├─ .clangd                        clangd 指向 build/Debug
├─ .settings/                     STM32 扩展的 bundle 记录
├─ STM32F429XX_FLASH.ld           链接脚本
├─ Core/Inc/  Core/Src/           ✅ CubeMX 拥有
│  └─ 已勾选 "pair of .c/.h"，每个外设独立文件
│     （crc/dma2d/fmc/gpio/i2c/ltdc/spi/tim/usart 各一对）
├─ Drivers/CMSIS/ + STM32F4xx_HAL_Driver/   ✅ CubeMX 拥有
├─ Middlewares/Third_Party/FreeRTOS/        ✅ CubeMX 拥有
├─ Middlewares/ST/STM32_USB_Host_Library/
├─ USB_HOST/App + Target/         USB Host CDC 应用层
├─ BSP/                           共享代码（与 CMakeLists 同级）
├─ docs/  projects/  assets/  tools/  archive/
└─ build/                         编译产物（.gitignore 已挡）
```

### 4.1 已开启的 CubeMX 选项

| 选项 | 值 | 评价 |
|---|---|---|
| `KeepUserCode` | ✅ true | 重新生成时保留 USER CODE 段 |
| `CoupleFile` | ✅ true | 每外设独立 `.c/.h`，`main.c` 不会变垃圾场 |
| `UnderRoot` | ❌ **false** | ⚠️ 见 4.2 |
| 优化等级 | `-O2` | 合适 |
| 堆 / 栈 | 0x200 / 0x400 | HAL 用的，跟 FreeRTOS 堆是两回事 |

### 4.2 `UnderRoot=false` 的含义

`.ioc` 里的 `ProjectManager.UnderRoot=false` 表示"不强制生成在根目录"。

**你现在的实际结果是对的**（代码就在 `.ioc` 同级的 `Core/` 下），所以暂时不用改。但如果以后 CubeMX 提示"生成到别处"或者你移动了 `.ioc` 的位置，就要把 Project Manager → **Generate Under Root** 勾上。

### 4.3 FreeRTOS 配置（配得很专业）

```
configCHECK_FOR_STACK_OVERFLOW = 2      栈溢出用魔数检测（比方法 1 可靠）
configUSE_MALLOC_FAILED_HOOK   = 1      堆耗尽能抓到
configUSE_IDLE_HOOK            = 1      低功耗钩子预留
configUSE_APPLICATION_TASK_TAG = 1      任务标签
configUSE_COUNTING_SEMAPHORES  = 1      计数信号量
configUSE_RECURSIVE_MUTEXES    = 1      递归互斥量
configTOTAL_HEAP_SIZE          = 32768  32KB
defaultTask 栈                 = 4096 字
```

**这 6 个默认都不勾，全开说明是认真配的。** 配合 `uxTaskGetStackHighWaterMark()` 能提前发现栈不够，保持。

> `configTOTAL_HEAP_SIZE = 32KB` 要留意：LVGL 的对象树如果用动态分配会吃这个堆。B0.7 接 LVGL 时建议给 LVGL 单独的静态内存池，不要和 RTOS 堆混用。

---

## 5. 配置超出 B0 范围的部分

| 已配 | B0 需要吗 | 建议 |
|---|---|---|
| **USB_OTG_HS + USB_HOST(CDC)** | ❌ | **关掉**。见 5.1 |
| CRC | ❌ | 关掉（CubeMX 默认勾，无用） |
| I2C3（PA8/PC9） | ❌ | 关掉，P1 接 MPU6050 时再开 |
| TIM1 | ⏳ | **保留** —— 它给 HAL 提供 1ms timebase（`stm32f4xx_hal_timebase_tim.c`），FreeRTOS 下 SysTick 归 RTOS，必须这样 |
| USART1 | ✅ | 保留，G0 的 printf 用 |
| DMA2D / FMC / LTDC / SPI5 | ✅ | 保留，都是核心 |

### 5.1 为什么建议关掉 USB Host

当前配置是 **USB Host + CDC 类**，跑在 HS 控制器的 FS 模式：

```
USB_HOST.VirtualModeHS = Cdc
USB_OTG_HS.VirtualMode-Host_FS = Host_FS
PB13=VBUS_HS, PB14=OTG_HS_DM, PB15=OTG_HS_DP
```

**Host 是"板子去识别外设"（读 U 盘、接鼠标）。**
**而 P3 需要的是 Device（"板子被电脑识别成鼠标/串口"）——方向相反。**

所以这份 USB 配置**不是 P3 的起点**。留着它有三个坏处：

1. 占用 HS 控制器和 PB13/14/15
2. CubeMX 会生成一堆用不到的 Host 中间件代码，编译变慢
3. 容易让人误以为"USB 已经配好了"

**建议**：现在关掉，做到 P3 时从 Device 模式重新配。

---

## 6. 已编译验证

```
build/Debug/STM32F429.elf    1,782,008 字节
```

**编译通过**，说明：工具链（cube-cmake + arm-none-eabi-gcc）已就绪、所有源文件能找到、链接脚本正确。

> `build/` 目录约 72MB，是编译中间产物。已在 `.gitignore` 里挡住，不提交。

---

## 7. 下一步

| # | 动作 | 说明 |
|---|---|---|
| 1 | 关掉 USB_HOST / CRC / I2C3 | 减少无用代码，编译变快 |
| 2 | 建 `App/` 目录 | 见 [03-repo-layout.md](03-repo-layout.md) 第 4 节 |
| 3 | 改 `CMakeLists.txt` 加 `App/` 源文件 | 模板见 03-repo-layout 第 5 节 |
| 4 | 写一个空的 `app_main()`，从 `main.c` 调用 | 验证分层通路打通 |
| 5 | 进 B0.2 时钟验证 | 串口打印 `HAL_RCC_GetSysClockFreq()`，应为 168000000 |

**暂时不用管 LTDC 的 271Hz**，等 B0.4 真正点屏时如果黑屏，再回来看第 3.4 节。

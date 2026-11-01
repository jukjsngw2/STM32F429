# 00 · 板卡事实

**这一章只讲"板上到底有什么"。** 任何和这里矛盾的说法，以这里为准，或者先实测再改这里。

---

## 1. 板子身份

| 项 | 值 |
|---|---|
| 型号（丝印） | **MB1075-C01** |
| 对应官方板 | STM32F429I-DISC1 |
| MCU | STM32F429ZITx |
| 内核 | Cortex-M4F @ **168MHz**（本工程，标称 180MHz） |
| Flash | 2 MB |
| SRAM | 256 KB（192+64+64 分块） |
| FPU | ✅ 有（单精度） |
| **D-Cache** | ❌ **没有**（F429 无 D-Cache，别抄 F7/H7 的 cache 维护代码） |

### 1.1 板子版本差异（重要）

F429I-DISCOVERY 有过多个版本，**陀螺仪型号不同**：

| 板子丝印 | 陀螺仪 | WHO_AM_I（寄存器 0x0F） |
|---|---|---|
| **MB1075-C01** | **L3GD20** | **`0xD4`** ← **你的板子** |
| MB1075-E01 | I3G4250D | `0xD3` |

**两颗芯片寄存器完全兼容**，所以驱动代码通用，只有 WHO_AM_I 的判断值不同。

> **怎么确认**：读 0x0F 寄存器。读到 `0xD4` = L3GD20，`0xD3` = I3G4250D，其它 = 通信有问题。
>
> **你的工程已经提供了第二重证据**：CubeMX 的引脚标签写的是 `L3GD20_CS_I2C/SPI`、`L3GD20_SCL/SPC` 等，见 [01-myboard.md](01-myboard.md) 1.3 节。

---

## 2. 三个必须实测的数

**动手写代码之前，先拿到这三个数。** 它们决定了后面所有驱动参数，猜错会浪费大量时间。

| # | 测什么 | 怎么测 | 期望值 |
|---|---|---|---|
| 1 | **陀螺仪 WHO_AM_I** | 读寄存器 0x0F | `0xD4`（L3GD20） |
| 2 | **SDRAM 全片可读写** | 写 4 种模式扫 8MB | 全通过 |
| 3 | **SYSCLK 实际频率** | 串口打印 `HAL_RCC_GetSysClockFreq()` | `168000000` |

> 第 2 条尤其重要：SDRAM 时序参数一旦配错，表现是"随机位翻转"——看起来像软件 bug，实际是硬件时序问题。**MemTest 通过是唯一判据。**

---

## 3. 外设与引脚

### 3.1 陀螺仪 L3GD20

| 项 | 值 |
|---|---|
| 接口 | SPI5（也可用 I2C，本工程用 SPI） |
| 片选 | PC1（软件控制） |
| 量程 | ±245 / ±500 / ±2000 dps（`CTRL_REG4` 配置） |
| 灵敏度 | 8.75 / 17.5 / 70 LSB·dps⁻¹ |
| 最大 SPI 时钟 | 10 MHz（本工程 5.25MHz） |

**寄存器速查**：

| 寄存器 | 地址 | 作用 |
|---|---|---|
| WHO_AM_I | 0x0F | 器件 ID（只读）= 0xD4 |
| CTRL_REG1 | 0x20 | 数据率 + 三轴使能 |
| CTRL_REG2 | 0x21 | 高通滤波 |
| CTRL_REG3 | 0x22 | 中断配置 |
| CTRL_REG4 | 0x23 | **量程 + 字节序** |
| CTRL_REG5 | 0x24 | FIFO / 高通使能 |
| OUT_X_L ~ OUT_Z_H | 0x28–0x2D | 三轴数据（低字节在前） |

**SPI 读时序**：

```
CS 拉低
发 [0x80 | 0x40 | 地址]    // 读=1, 多字节=1
循环读 N 字节
CS 拉高
```

### 3.2 显示屏

| 项 | 值 |
|---|---|
| 尺寸 | 2.4" |
| 分辨率 | 240 (H) × 320 (V) |
| 控制器 | ILI9341 |
| **驱动方式** | **LTDC 并口 RGB**（不是 SPI 屏） |
| 像素格式 | RGB565（2 字节/像素） |
| 数据线 | R2–R7 / G2–G7 / B2–B7 共 18 根 |

> **最常见的误解**："2.4 寸 SPI 屏"。这块是 **LTDC 并口**，所以能用 DMA2D 加速、能跑双缓冲。完整的 22 引脚分配见 [01-myboard.md](01-myboard.md) 1.1 节。

### 3.3 SDRAM

| 参数 | 值 |
|---|---|
| 型号 | IS42S16400J |
| 容量 | 8 MB（64 Mbit） |
| 组织 | 1M × 16bit × 4 bank |
| 数据宽度 | 16 bit |
| 行地址 | 12 bit（4096 行） |
| 列地址 | 8 bit（256 列） |
| Bank 数 | 4 |
| FMC Bank | **Bank2** |
| 基址 | **`0xD0000000`** |
| 地址范围 | `0xD0000000` – `0xD07FFFFF` |
| 时钟 | HCLK/2 = **84MHz**（168MHz 下） |
| 理论带宽 | 16bit × 84MHz = **168 MB/s** |
| CAS 延迟 | 3 |

> **别自己算时序参数。** 直接抄固件包 `Examples/FMC/FMC_SDRAM` 的初始化序列。算错的表现是随机位翻转，排查要花好几天。

**帧缓冲的账**：

```
240 × 320 × 2 字节 = 153,600 字节 = 150 KB（单帧）
双缓冲 = 307,200 字节 = 300 KB
F429 SRAM 只有 256 KB，还要放栈、堆、RTOS TCB、LVGL 对象树
→ 双缓冲只能放 SDRAM，这不是选择，是必然
```

### 3.4 USB

| 项 | 值 |
|---|---|
| 控制器 | OTG_FS（CN6，micro-AB）+ OTG_HS |
| 端点 | FS 无等时端点 |
| 引脚 | PA11/PA12（FS）或 PB14/PB15（HS） |

> **现实约束**：OTG_FS **没有等时端点**，所以"把板子当第二显示器播放视频"做不到。P3 的"副屏"功能只能用 **Bulk** 传输，实测约 128×96 灰度 @ 5–10fps。
>
> 另外：**需要两根 USB 线**——一根给 OTG（设备功能），一根给 ST-LINK（调试/供电）。

### 3.5 调试串口

| 项 | 值 |
|---|---|
| ST-LINK | V2-B，**带虚拟串口（VCP）** |
| 对应外设 | USART1 |
| 用途 | printf 直接输出到 PC，**不需要买 USB-TTL 模块** |

### 3.6 用户 LED 与按键

**这是最容易搞错极性的两个东西，参数必须记牢。**

| 名称 | 引脚 | 颜色 / 类型 | CubeMX 标签 | 有效电平 |
|---|---|---|---|---|
| **LD3** | **PG13** | 绿色 LED | `LD3 [Green Led]` | **低电平点亮** |
| **LD4** | **PG14** | 红色 LED | `LD4 [Red Led]` | **低电平点亮** |
| **B1** | **PA0** | 蓝色按钮 | `B1 [Blue PushButton]` | **低电平按下** |

**LED 为什么是低电平点亮**

板上 LED 阳极接 3.3V，阴极串限流电阻接 GPIO。所以：

```
GPIO 输出低  →  LED 两端有压差  →  亮
GPIO 输出高  →  两端等电位      →  灭
```

这跟"高电平点亮"的常见教程相反。**上电时如果 LED 常亮，恰恰证明它是 active-low** ——
因为 CubeMX 生成的 `gpio.c` 里初值是 `GPIO_PIN_RESET`（输出低）。

BSP 层已把这件事封装掉：调用 `BSP_LED_Set(BSP_LED_GREEN, BSP_LED_ON)`
内部会翻译成低电平，上层不用关心。

**PA0 的两个坑（实测确认）**

1. **CubeMX 把它配成了 `GPIO_MODE_EVT_RISING`（事件模式）**
   这种模式只用于 EXTI 事件触发，**不把引脚状态同步到 IDR**。
   直接 `HAL_GPIO_ReadPin` 永远返回 0，按键怎么按都读不到。

   已确认 `.ioc` 的 NVIC 段里**没有使能 `EXTI0_IRQn`**，所以 PA0 实际没被任何功能占用，
   可以安全重配。`BSP_KEY_Init()` 里用 `HAL_GPIO_Init` 改成 `GPIO_MODE_INPUT + GPIO_PULLUP`。

2. **板上没有外部上拉电阻**（`.ioc` 里是 `GPIO_NOPULL`）
   不配上拉引脚浮空，读值随机跳变，表现为"按键自己乱触发"。必须开内部上拉。

> ⚠️ 如果以后在 CubeMX 里主动给 PA0 配了 EXTI0 中断，要回来重新评估这个重配是否冲突。
> 当前不需要，因为 `BSP_KEY_GetEvent()` 用轮询 + 软件消抖，不占中断。

**关于 B5 / PA3 —— 它不是按键**

CubeMX 里 `PA3` 的标签是 `B5`，很容易误以为是"Button 5"。实际上：
- `PA3.Mode=RGB565`、`PA3.Signal=LTDC_B5`
- 它是 **LTDC 的蓝色 B5 数据线**，标签 B5 指的是颜色位（Blue bit 5）

**所以本板只有 B1 一个用户按键。**

**引脚配置速查**

| 引脚 | Mode | Pull | 初值 |
|---|---|---|---|
| PG13 (LD3) | `GPIO_MODE_OUTPUT_PP` | NOPULL | RESET（低=亮，所以上电亮一下） |
| PG14 (LD4) | `GPIO_MODE_OUTPUT_PP` | NOPULL | RESET |
| PA0 (B1) | CubeMX: `EVT_RISING`<br>**BSP 覆盖为: `INPUT`** | CubeMX: NOPULL<br>**BSP 覆盖为: PULLUP** | — |

---

## 4. 官方固件包里的资源

固件包路径：`STM32Cube_FW_F4_V1.28.3/`

| 想找什么 | 路径 |
|---|---|
| **SDRAM 初始化代码（抄这个）** | `Projects/STM32F429I-Discovery/Examples/FMC/FMC_SDRAM/` |
| **LTDC 配置示例（抄这个）** | `Projects/STM32F429I-Discovery/Examples/LTDC/LTDC_Display_2Layers/` |
| **DMA2D 示例** | `Projects/STM32F429I-Discovery/Examples/DMA2D/DMA2D_AlphaBlending/` |
| **完整 Demo（G0 验证用）** | `Projects/STM32F429I-Discovery/Applications/FreeRTOS/FreeRTOS_LCD/` |
| 板级 BSP（引脚定义参考） | `Drivers/BSP/STM32F429I-Discovery/` |
| 陀螺仪驱动 | `Drivers/BSP/Components/l3gd20/` |
| CMSIS-DSP | `Drivers/CMSIS/DSP/` |

> **G0 阶段的第一个验证**：编译烧录 `FreeRTOS_LCD`。一次同时验证工具链、下载器、LCD、SDRAM、RTOS 五条链路。

---

## 5. 参考手册

RM0090（STM32F4 参考手册）关键章节：

| 章节 | 内容 | 什么时候看 |
|---|---|---|
| Ch 5 | RCC 时钟配置 | B0.2 |
| Ch 30 | LTDC | B0.4 |
| Ch 33 | DMA2D | B0.5 |
| Ch 35 | FMC（含 SDRAM） | B0.3 |
| Ch 28 | SPI | P1 |
| Ch 13 | ADC | P4 |
| Ch 43 | USB OTG | P3 |

**勘误手册（Errata）也要看**——F429 的硅片有几个已知 bug，踩上了会以为是自己的问题。见 [appendix/C-risk-exit.md](appendix/C-risk-exit.md)。

---

## 6. 本章验收

| 检查项 | 通过 |
|---|:---:|
| 能说出自己板上陀螺仪的型号和 WHO_AM_I | ☐ |
| 实测读到 WHO_AM_I = 0xD4 | ☐ |
| 知道 LCD 是 LTDC 并口，不是 SPI 屏 | ☐ |
| 知道 SDRAM 基址 = 0xD0000000，容量 8MB | ☐ |
| 能算清"为什么双缓冲必须放 SDRAM" | ☐ |
| 知道 ST-LINK 带 VCP，printf 不用买模块 | ☐ |

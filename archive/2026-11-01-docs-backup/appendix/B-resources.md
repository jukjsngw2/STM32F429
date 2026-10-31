# 附录 B · 资源索引

**本章解决你的什么问题**：不用在几十个 PDF、上百个例程里瞎找。每个资源后面都标了"读多少"。

---

## 1. 芯片与板卡文档

| 文档 | 编号 | 内容 | 读多少 |
|---|---|---|---|
| **参考手册**（最重要） | **RM0090** | 所有外设的寄存器级说明 | 按需查，见第 2 节 |
| 数据手册 | DS9405（STM32F427xx/429xx） | 引脚定义、电气参数、封装 | 只查引脚表和时钟树 |
| **勘误表** | **ES0233**（STM32F42x/43x） | 已知硅片 bug | **开工前扫一遍标题**，重点看 FMC/USB/ADC |
| 板卡用户手册 | UM1670（32F429IDISCOVERY） | 板子原理图说明、跳线、LED 定义 | 全读（只有 30 页） |
| 板卡快速上手 | UM1662 | 固件包结构、烧录方法 | 全读（只有 10 页） |
| 编程手册 | PM0214（Cortex-M4 / M4F） | 内核指令、异常模型、**FPU** | 只读异常/中断那章（调试 HardFault 时）+ FPU 那节 |
| **L3GD20 数据手册** | ST 官网搜 "L3GD20 datasheet" | 你的板（MB1075-C01）上的陀螺仪 | 只读寄存器表（第 5 章左右）+ 量程配置 |
| L3GD20 应用笔记 | AN4506 等 | 陀螺仪标定、零偏补偿方法 | 做零偏标定时读 |
| 旧版固件包 | **STSW-STM32138** | STM32F429 Discovery 的**标准库版** Demo（含 MEMS_Example） | 只在想看老例程时用，**别和 Cube 混** |

> **编号提醒**：ST 的文档编号偶尔会更新（同一文档不同 rev）。用编号搜到后核对版本，内容差异不大但章节号可能偏移。
>
> **固件包的选择**：`STM32CubeF4` 是 HAL 库版（本文档全程用这个）；`STSW-STM32138` 是标准库版，里面的 MEMS 例程正好是 L3GD20 的。两者代码风格完全不同，**不要混着抄**。如果你只是想看"官方怎么读 L3GD20"，看一眼 STSW-STM32138 的 MEMS 例程是值得的。

---

## 2. RM0090 章节导航

| 外设 | 章节（参考值） | 只读哪几节 | 用在 |
|---|---|---|---|
| 系统架构 / 存储器映射 | 第 2 章 | 存储映射表（查 `0xD0000000`） | 全部 |
| 中断与事件 | 第 4 章 | NVIC 优先级分组 | P1/P4 |
| RCC 复位与时钟 | 第 6 章 | 时钟树图 + PLL 配置 + 各外设时钟使能位 | B0.2 |
| GPIO | 第 8 章 | 复用功能映射表（查 AF5） | 全部 |
| DMA 控制器 | 第 10 章 | 双缓冲模式（Double-buffer mode）一节 | P4 |
| **DMA2D** | **第 9 章** | **全章**（不长，很值） | B0.5/P1/P2 |
| ADC | 第 13 章 | 转换时间公式 + 采样时间表 + 注入/规则通道 | P4 |
| **LTDC** | **第 15 章** | 分层配置 + 像素格式 + 时序参数 | B0.4/P2 |
| TIM | 第 18 章 | 时基单元 + 输出比较 + 触发输出（TRGO） | P1/P4 |
| I2C | 第 27 章 | 主机发送序列 | P1b |
| SPI | 第 28 章 | 主机配置 + 数据帧格式 + 全双工读写 | P1/P3 |
| USART | 第 30 章 | 波特率计算 | G0 打印 |
| **USB OTG FS** | **第 35 章** | 端点 FIFO 分配 + 设备模式初始化 | P3 |
| **FMC** | **第 36 章** | **SDRAM 控制器**（时序参数、初始化序列） | B0.3 |

> 章节号以你手上的 RM0090 rev 为准，误差 ±2 章是正常的。按目录搜关键词比按章节号可靠。

---

## 3. 官方固件包

### 3.1 获取

| 方式 | 说明 |
|---|---|
| ST 官网 | 搜 `STM32CubeF4`，下载 ZIP（约 1GB） |
| GitHub | `STMicroelectronics/STM32CubeF4` 仓库，可只 clone 需要的部分 |
| CubeIDE 内 | 新建工程时会自动下载对应芯片的支持包（但**不含完整例程**） |

> **建议直接下完整 ZIP**。例程是最大价值，只装支持包会找不到 `Projects/` 目录。

### 3.2 关键路径

```
STM32Cube_FW_F4_Vx.x.x/
├─ Drivers/
│  ├─ STM32F4xx_HAL_Driver/       HAL 库源码（出问题要能读）
│  ├─ CMSIS/
│  │  ├─ Device/ST/STM32F4xx/     启动文件、system_stm32f4xx.c
│  │  └─ DSP/                     ★ CMSIS-DSP（P4 的 FFT）
│  └─ BSP/                        板级驱动（LCD、陀螺仪等）
├─ Middlewares/
│  ├─ Third_Party/
│  │  ├─ FreeRTOS/                RTOS 源码
│  │  ├─ FatFs/                   ★ P2 存档
│  │  └─ LibJPEG/                 图片解码（可选）
│  └─ ST/
│     ├─ STM32_USB_Device_Library/   ★ P3 核心
│     ├─ STM32_USB_Host_Library/
│     └─ STM32_TouchGFX/
└─ Projects/
   └─ STM32F429I-Discovery/
      ├─ Applications/            ★ 完整 Demo
      ├─ Examples/                ★ 单外设例程
      └─ Templates/
```

### 3.3 必看例程

| 例程 | 解决什么 | 什么时候看 |
|---|---|---|
| `Applications/FreeRTOS_LCD` | LCD + SDRAM + LTDC + RTOS 全链路 | **G0 立刻** |
| `Examples/FMC/FMC_SDRAM` | **SDRAM 初始化参数**（别自己算） | B0.3 |
| `Examples/LCD/LCD_*` | LTDC 基础配置 | B0.4 |
| `Examples/DMA/DMA2D_*` | DMA2D 三种模式 | B0.5 |
| `Examples/SPI/SPI_FullDuplex_*` | SPI5 配置模板 | P1.1 |
| `Examples/I2C/I2C_TwoBoards_*` | I2C 主机读写 | P1b |
| `Examples/ADC/ADC_DMA_*` | ADC + DMA 连续采样 | P4.2 |
| `Examples/TIM/TIM_*` | 定时器触发、PWM 输出 | P1.2/P4.2 |
| `Examples/DSP/DSP_*` | CMSIS-DSP FFT 调用示例 | P4.5 |
| `Applications/USB_Device/CDC_Standalone` | **最简 USB 起点** | P3.1 |
| `Applications/USB_Device/HID_Standalone` | HID 鼠标 | P3.2 |

> **使用建议**：不要通读例程（动辄几千行）。做法是——自己用 CubeMX 建工程，**配不出来的那个外设，去看对应例程的 `MX_xxx_Init()` 那几十行，抄过来**。

---

## 4. 第三方库

| 库 | 用途 | 获取 | 关键文档 |
|---|---|---|---|
| **LVGL** | 图形界面 | `lvgl/lvgl` on GitHub，选 v8.3 或 v9.x release | 官方 docs 的 "Porting" 章节；`lv_port_disp_template.c` |
| **CMSIS-DSP** | FFT、滤波、矩阵 | 固件包自带 `Drivers/CMSIS/DSP` | `arm_math.h` 注释 + 官方 DSP 示例 |
| **FreeRTOS** | RTOS | 固件包自带 `Middlewares/Third_Party/FreeRTOS` | 官网 "Mastering the FreeRTOS Kernel" 前 5 章 |
| **FatFS** | 文件系统 | 固件包自带 | `ffconf.h` 注释 + `doc/en/` 下的 PDF |
| **TinyUSB**（替代） | 跨平台 USB 栈 | GitHub `hathach/tinyusb` | 比 ST 的库现代，但对 F4 支持不如官方库完善，**不建议新手用** |

### 4.1 LVGL 版本选择

| 版本 | 中文资料 | API 稳定性 | 推荐 |
|---|---|---|---|
| v8.3 LTS | **很多** | 稳定，长期维护 | ✅ `[5h]` 节奏首选 |
| v9.x | 较少 | 较新，API 有变化 | `[25h]` 或做过一次后 |

> **绝对不要混用**。看到教程写 `lv_disp_drv_t` 就是 v8，写 `lv_display_set_flush_cb` 就是 v9。混着抄一定编译不过。

### 4.2 FatFS 关键配置（`ffconf.h`）

| 宏 | 值 | 说明 |
|---|---|---|
| `_FS_READONLY` | 0 | 允许写 |
| `_FS_MINIMIZE` | 0 | 不裁剪 |
| `_USE_MKFS` | 1 | 允许格式化 |
| `_USE_STRFUNC` | 1 | 允许 `f_puts` |
| `_FS_TINY` | 1 | 省 RAM（单缓冲区） |
| `_MAX_SS` | 512 | 扇区大小 |
| `_USE_LFN` | 0 | 不启用长文件名（省 RAM） |

---

## 5. 上位机与工具

| 工具 | 平台 | 用途 | 哪里下 |
|---|---|---|---|
| **USBView** | Windows | 查看 USB 设备描述符树 | Windows SDK 自带，或搜 "USB Device Tree Viewer"（更好用） |
| `lsusb -v` | Linux | 同上 | 系统自带 |
| **PulseView / Sigrok** | 全平台 | 逻辑分析仪上位机 | `sigrok.org` |
| **PySerial** | Python | 串口通信 | `pip install pyserial` |
| **Matplotlib** | Python | 画波形对比图 | `pip install matplotlib` |
| **STM32CubeProgrammer** | 全平台 | 独立烧录、读保护、选项字节 | ST 官网 |
| **STM32CubeMonitor** | 全平台 | 实时变量监控/波形（比调试器直观） | ST 官网 |
| **Git + VS Code** | 全平台 | 版本控制 + 编辑 | 系统自带 / 官网 |
| **SerialPlot** | 全平台 | 串口数据实时绘图（P1 调试神器） | GitHub `hyOzd/serialplot` |

> **SerialPlot 特别推荐**：P1 调四元数时，把欧拉角用 CSV 格式打到串口，SerialPlot 直接出实时曲线。比写 Python 快得多。

---

## 6. 阅读顺序建议

| 阶段 | 读什么 | 时长 |
|---|---|---|
| G0 | UM1670 + UM1662 | 1 小时 |
| G0 | ES0233 扫标题 | 30 分钟 |
| B0 | RM0090 第 6 章（RCC）+ 第 36 章（FMC SDRAM） | 3 小时 |
| B0 | RM0090 第 15 章（LTDC）+ 第 9 章（DMA2D） | 3 小时 |
| P1 | RM0090 第 28 章（SPI）+ **L3GD20 数据手册**的寄存器表 | 2 小时 |
| P1 | Mahony 原始论文或任意一篇讲互补滤波的教程 | 1 小时 |
| P2 | FreeRTOS 手册前 3 章 + FatFS 文档的 API 部分 | 2 小时 |
| P3 | **USB 2.0 规范第 9 章（描述符）+ USB CDC 类规范** | **4 小时（值得）** |
| P4 | RM0090 第 13 章（ADC）+ 第 10 章（DMA 双缓冲） | 2 小时 |
| P4 | 任意一本《数字信号处理》的 FFT 章节（只读概念部分） | 2 小时 |

> **总阅读时间约 20 小时**，分散在 34 周里，每周不到 40 分钟。不算多。

---

## 7. 找答案的方法（比资源清单更重要）

遇到问题时，按这个顺序找：

| 顺序 | 渠道 | 适合什么问题 |
|---|---|---|
| 1 | **RM0090 对应章节** | 寄存器怎么配、位含义 |
| 2 | **官方例程** | 这个外设的标准初始化长什么样 |
| 3 | **HAL 库源码**（`stm32f4xx_hal_xxx.c`） | 这个 `HAL_xxx()` 内部到底做了什么 |
| 4 | **勘误表** | "文档说可以但实际不行" |
| 5 | ST 社区 / Stack Overflow | 别人也遇到过 |
| 6 | 中文论坛/CSDN | 注意版本，很多是 F1/F407 的旧内容 |

> **优先级很重要**。很多人在第 5、6 步花几小时，其实答案就在第 1、2 步。养成"先查手册"的习惯，是嵌入式能力的分水岭。

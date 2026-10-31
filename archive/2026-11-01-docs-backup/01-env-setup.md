# 01 · G0 环境验证（五关）

**本章解决你的什么问题**：你已经会建工程了，所以这里不教安装。这一章只做一件事——用 5 个关卡把"工具链、下载器、LCD、SDRAM、调试打印"全部验证一遍，让后面所有调试都不再怀疑环境。

> 跳过这一章的代价：在 P1 写了三天代码后发现屏幕不亮，你会在"算法写错了"和"驱动坏了"之间反复怀疑，浪费一周。

---

## 1. 工具链选型

| 方案 | 优点 | 缺点 | 推荐场景 |
|---|---|---|---|
| **STM32CubeIDE**（推荐） | 免费、内置 CubeMX、GCC 工具链开箱可用、调试器集成度高 | 编译比 Keil 慢一点、界面略重 | 绝大多数人 |
| Keil MDK + 独立 CubeMX | 编译快、老项目兼容好、社区教程多 | **收费**（个人版有代码大小限制）、需另装 Pack | 学校/公司已有授权 |

> 如果你两个都装了，**选一个，删掉另一个的教程书签**。混着看是新手最大的时间黑洞。

**调试方式**：

| 方式 | 用途 | 优点 |
|---|---|---|
| SWD + 断点 | 主调试手段 | 能看变量、能单步 |
| **ST-LINK VCP**（板载） | printf 输出 | 零配置，插上就有 COM 口 |
| **SWO / ITM** | printf 的高阶替代 | 不占用 UART，速度高，**实时性极好**（不卡系统） |

> `[5h]` 节奏建议先用 VCP，简单。`[25h]` 节奏建议直接上 SWO——后面 P4 高采样率时，VCP 打印会严重干扰时序。

---

## 2. 五关验证

### V1 · 点亮（最简单的闭环）

**做什么**：CubeMX 新建工程，选 `STM32F429ZITX` → 配置系统时钟 → 配一个 LED 引脚为输出 → 生成代码 → 在 `while(1)` 里翻转 → 编译下载。

**这一次就是 `projects/B0_base/`**，所以建的时候顺手把结构定对，后面四个工程都省事：

| CubeMX 页面 | 选项 | 选什么 | 为什么 |
|---|---|---|---|
| Project Manager → Project | **Application Structure** | **`Advanced`** | 后面 P2 要 FreeRTOS + FatFs 并存，Basic 会分不清 |
| Project Manager → Project | **Generate Under Root** | ✅ **勾上** | 不勾会生成到 CubeMX 安装目录下，不是你指定的 `projects/` |
| Project Manager → Code Generator | **Keep User Code when re-generating** | ✅ 勾上 | 否则重新生成时 `USER CODE` 段全丢 |
| Project Manager → Code Generator | **Generate peripheral init as pair of .c/.h** | ✅ 勾上 | 否则 `main.c` 会堆成 800 行 |

详细规则见 [00-repo-layout.md](00-repo-layout.md) 第 1、8 节。

> **V1 阶段先别急着建 `BSP/`、`App/`。** 这一步只验证工具链。目录分层从 B0.1 开始，等 V5 版本基线定下来之后再动。

**通过判据**：
- [ ] 编译 0 error
- [ ] 下载无 "Target not found" / "Cannot access target"
- [ ] LED 按预期闪烁（**用秒表量周期**，确认是 1s 而不是 0.7s——这能验证时钟配置正确）
- [ ] `projects/B0_base/` 下能看到 `Core/Inc`、`Core/Src`、`Core/Startup`、`Drivers/`、`.ioc`（确认 Advanced 结构生效）

**失败排查**：

| 现象 | 原因 | 处理 |
|---|---|---|
| Debug 报 "No ST-LINK detected" | 驱动没装 / 线只供电不通数据 | 换一根**数据线**（很多线是纯充电线） |
| 能下载但 LED 不闪 | 引脚配错 / 时钟没使能 | 查原理图确认 LED 引脚；确认 `__HAL_RCC_GPIOx_CLK_ENABLE()` |
| 闪得比预期快或慢 | 时钟树配错（HSE 未启用，回落到 HSI 16M） | 检查 CubeMX 的 RCC 配置：HSE = Crystal/Ceramic Resonator |

---

### V2 · 烧官方 Demo（关键关卡）

**做什么**：打开固件包里 `Projects/STM32F429I-Discovery/Applications/` 下的 **FreeRTOS_LCD** 工程，直接编译烧录。

> 如果目录名不同，用文件管理器搜 `FreeRTOS_LCD` 或在该目录下找含 `LCD` 的 `.ioc` 文件。

**为什么这一关这么重要**：这个 Demo 同时跑通了 **LCD + SDRAM + LTDC + DMA2D + FreeRTOS**。它能跑，说明你的硬件和工具链全部健康，后面出问题就一定是自己的代码问题。

**通过判据**：
- [ ] 屏幕出现 Demo 画面（通常是动画或界面）
- [ ] **连续运行 5 分钟**无花屏、无死机、无卡死
- [ ] 期间用手指轻压板子边缘，画面无抖动（排除虚焊）

**失败排查**：

| 现象 | 原因 | 处理 |
|---|---|---|
| 编译报大量 undefined | 固件包版本与工程不匹配 | 用固件包**自带**的工程，不要跨版本拷 |
| 下载成功但全黑 | 板子供电不足 | 换 USB 口，或接外部 5V |
| 花屏 / 雪花 | SDRAM 未初始化（Demo 里的 SDRAM 代码没跑到） | 单步跟 `BSP_SDRAM_Init()` |
| 跑几分钟就死 | 堆栈溢出 / SDRAM 刷新问题 | 降低主频试试，排除时序问题 |

---

### V3 · 打通打印

**做什么**：让板子能往电脑吐字符串。

**方案 A：ST-LINK VCP（简单）**
1. CubeMX 里启用 USART（板载 ST-LINK 转串口的那个，通常是 USART1 或 USART2，查原理图）
2. 重定向 `printf`（重写 `int _write(int fd, char *ptr, int len)`）
3. 用串口助手打开对应 COM 口（115200 8N1）

**方案 B：SWO / ITM（推荐进阶）**
1. 启用 SWO 引脚（PB3，需确认没被其他功能占用）
2. 调试配置里把 SWO 频率设为 CPU 频率的 1/4 左右
3. 用 `ITM_SendChar()` 实现 `_write`

**通过判据**：
- [ ] 串口助手能看到打印
- [ ] **每秒至少 1 行**稳定输出，不丢字符
- [ ] 打印期间 LED 继续正常闪烁（证明打印没有卡住主循环）

**失败排查**：

| 现象 | 原因 |
|---|---|
| 打开 COM 口但没数据 | 波特率错 / TX 引脚配错 / 没重定向 `_write` |
| 有数据但是乱码 | 波特率不匹配，或时钟配错导致实际波特率偏移 |
| 打了几个字符就卡死 | printf 里用了浮点且没开 `-u_printf_float`（GCC）→ 直接卡死或输出空 |
| SWO 完全没输出 | SWO 引脚被占用 / Debug 配置里没启用 ITM |

---

### V4 · 调试器熟练度

**做什么**：故意制造三个故障，练习定位。

**练习 1 · 断点与变量**
在 `while(1)` 里放个计数器，断点停下，Watch 里加这个变量，单步走两步，看它变化。

**练习 2 · 故意 HardFault**
```c
void cause_fault(void) {
    volatile uint32_t *p = (uint32_t *)0xFFFFFFFF;  // 非法地址
    *p = 0x1234;
}
```
在 HardFault_Handler 里打断点，停下后看 **Call Stack**（调用栈），找到是谁调用的。

**练习 3 · 读寄存器**
在断点处打开 Registers 视图，看 `SCB->CFSR`、`SCB->HFSR`、`SCB->BFAR`——这三个寄存器能告诉你 HardFault 的具体类型（总线错误/非法指令/非对齐访问）。

**通过判据**：
- [ ] 能用断点暂停并正确读取变量值
- [ ] 能通过 Call Stack 找到 HardFault 的调用来源
- [ ] 能说出 `CFSR` 里哪一位代表"非法地址访问"

> 这项能力在 P1 之后会天天用到。花 1 小时练，能省后面 10 小时。

---

### V5 · 版本基线入档

**做什么**：把下面信息抄进 `README.md` 第 5 节的表格。

| 项 | 在哪查 |
|---|---|
| 开发板丝印 | 板子背面 |
| STM32CubeIDE / Keil 版本 | 帮助 → 关于 |
| STM32CubeMX 版本 | 帮助 → 关于 |
| **STM32Cube_FW_F4 固件包版本** | 文件夹名 `STM32Cube_FW_F4_V1.xx.x` |
| ST-LINK 固件版本 | CubeProgrammer 里能看到 |
| LVGL 版本 | 你下载的 release tag |
| FreeRTOS 内核版本 | `FreeRTOS/Source/include/task.h` 里 `tskKERNEL_VERSION_NUMBER` |
| CMSIS-DSP 版本 | `arm_math.h` 顶部宏 |

**为什么必须记**：90% 的"这个 API 编译不过"问题，答案是"你的版本和教程不一样"。有这么一张表，30 秒就能排除版本因素。

---

## 3. G0 判据汇总

全部满足才能进 B0：

| # | 判据 | 通过 |
|---|---|:---:|
| 1 | Build + Download 无 error | ☐ |
| 2 | 官方 FreeRTOS_LCD Demo 连跑 5min 不花屏不死机 | ☐ |
| 3 | printf 每秒 ≥1 行且不丢字符 | ☐ |
| 4 | 能断点 + Watch + 从 Call Stack 定位 HardFault | ☐ |
| 5 | 版本基线已写入 README 第 5 节 | ☐ |

**10 分钟复现方式**：重新烧一遍 Demo → 打开串口看打印 → 打个断点 → 翻一下 README 的版本表。全部 OK 就过。

---

## 4. 常见失败模式总表

| 现象 | 第一怀疑 | 第二怀疑 | 第三怀疑 |
|---|---|---|---|
| 下载失败 | 数据线（非充电线） | 驱动 / ST-LINK 固件过旧 | 目标芯片被读保护 |
| 下载成功不运行 | 复位后停在 `SystemInit` | `main` 前就进了 HardFault | 启动文件里堆栈太小 |
| 屏幕全黑 | LTDC 没使能 | 显存地址错 | SDRAM 没初始化 |
| 花屏 | SDRAM 未通过自检 | 帧缓冲 pitch 配错 | LTDC 时序错 |
| 跑一会儿死机 | 栈溢出 | 中断里做了耗时操作 | SDRAM 时序过热不稳 |
| printf 无输出 | `_write` 没重定向 | 波特率错 | 没开 `MicroLIB` / `newlib-nano` |
| USB 插上没反应 | **只插了一根线**（要两根） | 描述符没配对 | PHY 时钟没配 |

---

## 5. 下一步

G0 通过后，进入 [B0 基建工程](projects/B0-bsp.md)。**不要直接开始 P1**——P1 需要 LCD 和 LVGL 已经能用，那些属于 B0。

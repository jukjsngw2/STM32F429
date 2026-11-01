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

**PA0 的两个坑（✅ 2026-11-01 已在 CubeMX 里根治）**

1. **CubeMX 曾把它配成 `GPIO_MODE_EVT_RISING`（EXTI 事件模式）**
   这种模式只用于 EXTI 事件触发，**不把引脚状态同步到 IDR**。
   直接 `HAL_GPIO_ReadPin` 永远返回 0，按键怎么按都读不到。

   根因在 `.ioc` 里：`PA0/WKUP.Signal=GPXTI0`。而 PA0 是**锁定**的
   （`.Locked=true`），在 CubeMX 界面里改不动 —— 必须点引脚后先
   `Reset_State`，再重新选 `GPIO_Input`。

2. **板上没有外部上拉电阻**（原 `.ioc` 是 `GPIO_NOPULL`）
   不配上拉引脚浮空，读值随机跳变。已改为 `GPIO_PULLUP`。

**修改后的 `.ioc` 应该是这样**：

```
PA0/WKUP.GPIOParameters=GPIO_PuPd,GPIO_Label
PA0/WKUP.GPIO_Label=B1 [Blue PushButton]
PA0/WKUP.GPIO_PuPd=GPIO_PULLUP
PA0/WKUP.Locked=true
PA0/WKUP.Signal=GPIO_Input          ← 关键：不再是 GPXTI0
```

`gpio.c` 生成结果：

```c
GPIO_InitStruct.Pin  = B1_Pin;
GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
GPIO_InitStruct.Pull = GPIO_PULLUP;
HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);
```

> ⚠️ **重要教训：不要在 BSP 层偷偷 `HAL_GPIO_Init` 覆盖 CubeMX 的配置。**
> 一开始我在 `BSP_KEY_Init()` 里运行期改成 `INPUT+PULLUP`，看起来很聪明，
> 实际掩盖了 `.ioc` 里的真实错误 —— 寄存器改对了，但问题依然存在，
> 反而让人误判成"硬件坏了"。正确做法永远是**在 CubeMX 里改对**，
> BSP 层只做校验（`key_check_pin_config()` 现在只读 MODER/PUPDR 并报警）。

**PA0 的另外两个坑（2026-11-01 实测踩出来，症状是"按键完全没反应"）**

3. **状态机不能拿上电时的电平当初始稳定状态**

   第一版 `BSP_KEY_Init()` 里写的是 `stable_state = 当前电平`。上电日志打出
   `KEY init: ... now PRESSED`，之后按键就再也不响应了。

   原因：PA0 是 **WKUP 引脚**，刚切换成 `INPUT + PULLUP` 的头几个周期，引脚内部
   RC 还没充到高电平，读到的是残留的 0。于是 `stable_state` 被初始化成「已按下」，
   而状态机只在 `raw != stable_state` 时才产生事件 —— 用户必须先松手再按才能出 PRESS。

   处理：`stable_state` 一律初始化为 0（未按下），并在配置生效后先等 **2ms**
   让上拉建立，再读原始电平。

**PA0 的真实寄存器值（健康状态参考）**

用探针读到的正确值：

| 寄存器 | 值 | 含义 |
|---|---|---|
| `MODER` PA0 bit[1:0] | `00` | 输入模式 ✅ |
| `PUPDR` PA0 bit[1:0] | `01` | 内部上拉 ✅ |
| `IDR` PA0 bit0 静止 | `1` | 未按下 = 高 ✅ |
| `IDR` PA0 bit0 按住 | `0` | 按下 = 低 |

实测静态快照：`MODER=2AAA6280  PUPDR=24010001  IDR=0000E731`

4. **极性假设错误时不会报错，只是"没反应"**

   本驱动假设「按下 = 接地 = 低电平」。如果板上实际是 active-high，或者有外部下拉
   压过内部上拉，那么静止时就读到低电平，症状和坑 3 完全一样，代码上看不出来。

   处理：`BSP_KEY_Init()` 末尾做**极性自检** —— 静止时若读到「按下」，返回
   `BSP_ERR_ID` 并打印 `PA0 reads LOW at rest -> polarity/pull-up problem`。
   宁可启动时明说，也不要让人对着没反应的按键猜。

   按键初始化失败**不阻塞启动**（不像 LED），只禁用按键功能，保证心跳和串口诊断仍可用。

**⚠️ 必须在 CubeMX 里开启 EXTI0 中断（否则一按就死机）**

驱动的最终方案是 **EXTI 中断 + 时间戳消抖 + 环形队列**。这要求：

> `System Core → NVIC → 勾选 **EXTI line0 interrupt**，优先级设为 **6***

为什么是 6：FreeRTOS 的 `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`
默认是 5（数值越大优先级越低）。EXTI 中断优先级**必须 ≥ 5**，
否则将来在中断里调用 `xxxFromISR` 系列函数会触发断言。
这里取 6：比 SysTick/PendSV（15）高，比 LTDC/DMA2D（5）低，合理。

**没勾会怎样**：按键一按，CPU 跳到 `startup_stm32f429xx.s` 里的
`Default_Handler`（死循环），**整块板子卡死**，且没有任何提示。

**🔴 最隐蔽的坑：`App_Main()` 必须在 `osKernelStart()` 之前调用**

这是本项目排查时间最长的一个问题，症状是「按键完全没反应，但编译、烧录、串口全都正常」。

**现象**

- 编译链接通过，串口能打出完整的启动日志
- LED 不闪，按键不响应
- 串口停在 `[APP] entering main loop` 之后再无输出

**原因**

```
osKernelStart() 启动
    ↓
FreeRTOS 接管 SysTick，开始按优先级调度
    ↓
App_Main() 是忙等待主循环（B0 阶段还没建任务），不让出 CPU
    ↓
空闲任务得不到执行 → FreeRTOS tick 处理被拖死
    ↓
HAL_GetTick() 冻住不变
    ↓
按键消抖靠 tick 算 20ms 窗口 → 窗口永远不满
    ↓
按键完全没反应
```

关键点：本工程 HAL 时基用 **TIM6**（`stm32f4xx_hal_timebase_tim.c`），
`osKernelStart()` 之前 tick 由 TIM6 中断正常推进；
一旦调度器接管，这个推进就依赖 FreeRTOS 的 tick，而忙等待把它饿死了。

**正确顺序**

```c
MX_FREERTOS_Init();     /* 只创建对象，不启动调度，tick 仍由 TIM6 推进 */
...
if (App_Init() != APP_OK) { Error_Handler(); }
(void)App_Main();       /* ← 在这里，while(1) 永不返回 */
osKernelStart();        /* 永远到不了 */
```

注意 `MX_FREERTOS_Init()` 在 `App_Main()` 之前**没问题** ——
它只创建队列/任务对象，不启动调度器。

**怎么防它再犯**

代码里加了两道防线：

1. **运行期自检** —— `App_Main()` 开头调 `app_check_tick_alive()`，
   自旋等 tick 变化，200000 次还没变就判定冻住，立刻串口打印：

   ```
   [APP] FATAL: HAL_GetTick() is frozen!
   [APP] Cause: App_Main() must be called BEFORE osKernelStart().
   ```

   同时两灯快闪（注意用的是纯空转循环，**不能用 HAL_Delay** —— tick 冻住时它会永久死等）。

2. **注释契约** —— `app_main.h` 里 `App_Main()` 的说明写了完整的因果链，
   以及 B0.4 之后为什么会变（改成任务后 `osDelay()` 会让出 CPU，约束消失）。

**为什么改成中断驱动而不是继续轮询**

前两版都是"主循环每 10ms 轮询一次"，反复出问题，而且有个致命弱点：
**主循环一旦卡住，按键就彻底失灵** —— 可这时候恰恰最需要按键来救场。

| | 轮询版 | 中断版（本版） |
|---|---|---|
| 响应是否依赖主循环 | **是** | 否 |
| 主循环卡死时 | 按键失灵 | 仍能产生事件 |
| CPU 占用 | 持续轮询 | 边沿触发，零开销 |
| 消抖 | 靠调用频率 | 20ms 窗口，精确 |

**消抖怎么做的**

不用 `HAL_Delay`，也不用占 TIM。中断里只做三件事然后立刻返回：

```c
ctx->pending_tick = HAL_GetTick();      /* ① 记录边沿时刻 */
ctx->pending      = 1U;                  /* ② 置待确认标志 */
HAL_NVIC_DisableIRQ(EXTI0_IRQn);         /* ③ 关掉自己，屏蔽后续抖动 */
```

关中断这招是关键：20ms 内无论怎么抖都不会再进中断，**等于用"关闭中断"
代替了"延时等待"，CPU 一秒都不浪费**。20ms 后由 `BSP_KEY_GetEvent()`
读一次稳定电平确认，然后重新 `EnableIRQ`。

**事件队列是纯 C 环形数组，不是 FreeRTOS Queue**

因为 `App_Main()` 跑在 `osKernelStart()` 之前，调度器还没启动，
此时调 `xQueueSendFromISR` 行为未定义。环形数组没这个约束，
裸机和 RTOS 下都能跑。B0.4 迁移到真正的任务后可以换
`osMessageQueue`，接口不用变。

队列深度 8。溢出时丢**新**事件（保留已有配对），并累加
`BSP_KEY_GetOverflowCount()` 供诊断。

**排查工具：`App/Src/app_keyprobe.c`**

临时探针，每 100ms 打印一次 PA0 的真实寄存器状态：

```
[PROBE] count  raw    HALread  PUPDR0   ODR0
[PROBE] 1      1      SET      1        0
[PROBE] 2      0      RESET    1        0    <== CHANGED
```

判定方法：**按住 B1 时 `raw` 必须从 1 变 0**。
- 按住/松开 `raw` 都不变 → 硬件问题（极性、焊接、或按的不是 B1）
- 按住时翻转 → 硬件没问题

> 💡 这个探针的价值在于**绕开整个驱动栈直接读 IDR**。
> 之前就是靠它证明"寄存器全对但电平不跳"，从而定位到主循环根本没跑，
> 而不是在按键代码里瞎猜。诊断外设问题时，先做探针再改逻辑。

确认无误后请删除 `app_keyprobe.c/.h`，并摘掉 `CMakeLists.txt` 里对应的那行。

关于 B5 / PA3 —— 它不是按键

CubeMX 里 `PA3` 的标签是 `B5`，很容易误以为是"Button 5"。实际上：
- `PA3.Mode=RGB565`、`PA3.Signal=LTDC_B5`
- 它是 **LTDC 的蓝色 B5 数据线**，标签 B5 指的是颜色位（Blue bit 5）

**所以本板只有 B1 一个用户按键。**

**引脚配置速查**

| 引脚 | Mode | Pull | 初值 |
|---|---|---|---|
| PG13 (LD3) | `GPIO_MODE_OUTPUT_PP` | NOPULL | RESET（低=亮，所以上电亮一下） |
| PG14 (LD4) | `GPIO_MODE_OUTPUT_PP` | NOPULL | RESET |
| PA0 (B1) | **CubeMX: `GPIO_Input`** | **CubeMX: `PULLUP`** | — （静止必须是高） |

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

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
| **B1** | **PA0** | 蓝色按钮 | `B1 [Blue PushButton]` | **高电平按下** |

**B1 的电路（2026-11-01 按板载原理图核实）**

```
VDD ──[R25 100]──┬── B1 ──┬────── PA0
                 │        │
              [C11 100nF] │
                 │     [R22 220K]
                 │        │
                GND      GND
```

| 状态 | PA0 | 原因 |
|---|---|---|
| 未按下 | **低** | B1 断开，被 R22(220K) 下拉到 GND |
| 按下 | **高 ≈ 3.298V** | VDD 经 R25 接入，220K 与 100Ω 分压 |

**三个直接推论：**

1. **`.ioc` 必须是 `GPIO_NOPULL`** —— 板上已有硬件下拉，再配内部上拉会与 220K 分压，
   把"未按下"的电平抬起来，可能误判为按下。
   > ⚠️ 早期文档写"板上没有外部上拉，所以配 PULLUP"，**已被原理图推翻**。
2. **EXTI 必须用上升沿**（`GPIO_MODE_IT_RISING`）—— 按下是 0→1。
3. **`BSP_KEY_LEVEL_PRESSED` = `GPIO_PIN_SET`** —— 驱动侧极性常量。

**PA0 的一个坑：`GPIO_MODE_EVT_RISING`（事件模式）**

这种模式只用于 EXTI 事件触发，**不把引脚状态同步到 IDR**，
`HAL_GPIO_ReadPin` 永远返回 0。必须用 `GPIO_MODE_IT_RISING`（中断模式）。

PA0 在 CubeMX 里是**锁定**的（`.Locked=true`），改之前要先 `Reset_State`。

**修改后的 `.ioc` 应该是这样**：

```
PA0/WKUP.GPIOParameters=GPIO_PuPd,GPIO_Label,GPIO_ModeDefaultEXTI
PA0/WKUP.GPIO_Label=B1 [Blue PushButton]
PA0/WKUP.GPIO_ModeDefaultEXTI=GPIO_MODE_IT_RISING
PA0/WKUP.GPIO_PuPd=GPIO_NOPULL
PA0/WKUP.Locked=true
PA0/WKUP.Signal=GPXTI0
```

`gpio.c` 生成结果：

```c
GPIO_InitStruct.Pin  = B1_Pin;
GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
GPIO_InitStruct.Pull = GPIO_NOPULL;
HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);
```

> ⚠️ **重要教训：不要在 BSP 层偷偷 `HAL_GPIO_Init` 覆盖 CubeMX 的配置。**
> 一开始我在 `BSP_KEY_Init()` 里运行期改成 `INPUT+PULLUP`，看起来很聪明，
> 实际掩盖了 `.ioc` 里的真实错误 —— 寄存器改对了，但问题依然存在，
> 反而让人误判成"硬件坏了"。正确做法永远是**在 CubeMX 里改对**，
> BSP 层只做校验（`key_check_cubemx_config()` 只读 MODER/PUPDR 并报警）。

**PA0 的另一个坑：`stable_state` 不能拿上电电平当初始值**

第一版 `BSP_KEY_Init()` 写的是 `stable_state = 当前电平`。上电日志打出
`KEY init: ... now PRESSED`，之后按键就再也不响应了。

原因：上电瞬间引脚电平还没稳定，读到的可能是残留值。于是 `stable_state`
被初始化成「已按下」，而状态机只在 `raw != stable_state` 时才产生事件 ——
必须先松手再按才能出 PRESS。

处理：`stable_state` 一律初始化为 0（未按下）。

**PA0 的真实寄存器值（健康状态参考）**

| 寄存器 | 值 | 含义 |
|---|---|---|
| `MODER` PA0 bit[1:0] | `00` | 输入模式 ✅ |
| `PUPDR` PA0 bit[1:0] | `00` | **无内部上下拉**（靠外部 220K）✅ |
| `EXTI->RTSR` bit0 | `1` | **上升沿**触发 ✅ |
| `IDR` PA0 bit0 静止 | `0` | 未按下 = **低** ✅ |
| `IDR` PA0 bit0 按住 | `1` | 按下 = **高** |

**极性写反时的症状**

代码里若把 `BSP_KEY_LEVEL_PRESSED` 写成 `GPIO_PIN_RESET`（低电平按下），
上电第一次 `key_settle_if_due()` 就会把静止电平（低）判成"按下"，
产生一个假的 PRESS，之后按真键时读到的还是高——判成 RELEASE。
表现为**按一次翻两次灯、日志顺序颠倒**，而不是"完全没反应"。

驱动里 `BSP_KEY_LEVEL_PRESSED` 是唯一需要和硬件对齐的地方，改板子只改这一处。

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

> ⚠️ **2026-11-02 按源码校正**：上一版文档写的是「FreeRTOS 接管 SysTick →
> HAL_GetTick() 冻住」，**这个说法是错的**。本工程 HAL 时基是独立的 TIM6，
> 与 SysTick 无关，`uwTick` 其实一直在正常递增。真实原因见下面这条链。

```
osKernelStart() 启动
    ↓
SysTick 开始以 1kHz 触发，xTaskIncrementTick() 正常执行
    ↓
App_Main() 是忙等待主循环（B0 阶段还没建任务），
它的 while(1) 从不进入阻塞态 → 永远处于 Running
    ↓
调度器只能反复在「主循环 ↔ 空闲任务」之间空转
    ↓
osDelay() / vTaskDelay() / 事件阻塞 全部失效
（只有会阻塞的任务才真正让出 CPU 时间片）
    ↓
主循环里所有"等一等再做"的逻辑全部失效 → 按键无响应、LED 不闪
```

关键点：**HAL 时基 TIM6 和 FreeRTOS tick 用的 SysTick 是两个独立定时器**
（下面 3.7 节专门讲）。所以：

- `HAL_GetTick()` / `HAL_Delay()` 在本工程里**是可用的**，
  即使调度器在跑、即使主循环在忙等；
- 坏掉的不是 tick，是**调度**。

**正确顺序**

```c
MX_FREERTOS_Init();     /* 只创建对象，不启动调度 */
...
if (App_Init() != APP_OK) { Error_Handler(); }
(void)App_Main();       /* ← 在这里，调度器没起来，等价于裸机 main */
osKernelStart();        /* 永远到不了 */
```

注意 `MX_FREERTOS_Init()` 在 `App_Main()` 之前**没问题** ——
它只创建队列/任务对象，不启动调度器。

**怎么防它再犯**

1. **位置钉死** —— `(void)App_Main();` 写在 main.c 的 `USER CODE 2` 段里
   （CubeMX 保证不被删），`USER CODE BEGIN WHILE` 段留注释禁止重复调用。
   这是真正的防线。

2. **TIM6 硬故障兜底** —— `App_Main()` 开头调 `app_check_tick_alive()`，
   自旋等 tick 变化，200000 次还没变就判 TIM6 挂了，立刻串口打印：

   ```
   [APP] FATAL: HAL_GetTick() is frozen!
   ```

   ⚠️ 说明清楚的边界：**它抓不到上面那个调用顺序错误**
   （因为那个错误下 uwTick 确实在涨，自检会通过）。它只兜底
   "`HAL_InitTick()` 失败 / TIM6 中断没使能 / 时基被误关"这类硬故障。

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

**排查工具（历史记录，已删除）**

排查期间写过临时探针 `App/Src/app_keyprobe.c`，每 100ms 打印一次 PA0 的
`MODER / PUPDR / IDR` 三个寄存器：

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
> 而不是在按键代码里瞎猜。**诊断外设问题的通用方法：先做探针，再改逻辑。**

确认无误后已删除 `app_keyprobe.c/.h` 及 `CMakeLists.txt` 里对应那行。

---

### 3.7 HAL 时基（TIM6）与 FreeRTOS tick（SysTick）的关系

这一节是为一个具体的误判补的。之前我曾断言「FreeRTOS 接管 SysTick 后
`HAL_GetTick()` 会冻住」，这是**错的**，用户当场质疑并指出是两个不同的定时器。
按源码核实后，正确结论如下。

**两个定时器完全独立**

| | HAL 时基 | FreeRTOS tick |
|---|---|---|
| 定时器 | **TIM6** | **SysTick** |
| 中断函数 | `TIM6_DAC_IRQHandler` → `HAL_TIM_IRQHandler(&htim6)` → `HAL_TIM_PeriodElapsedCallback()` → `HAL_IncTick()` | `SysTick_Handler`（`#define xPortSysTickHandler SysTick_Handler`） |
| 累加的变量 | `uwTick`（HAL 全局） | `xTickCount`（RTOS 内部） |
| 优先级 | 15（`TICK_INT_PRIORITY`，`stm32f4xx_hal_conf.h:151`） | 15（`configKERNEL_INTERRUPT_PRIORITY`） |
| 谁维护 | 一直由 HAL 自己维护，**不因 RTOS 启动而改变** | 调度器启动后由 `port.c` 维护 |

**所以 `HAL_Delay()` 在 RTOS 下能用吗？—— 能。**

`HAL_Delay` 的实现（`stm32f4xx_hal.c:390`）是纯忙等待：

```c
__weak void HAL_Delay(uint32_t Delay)
{
  uint32_t tickstart = HAL_GetTick();
  uint32_t wait = Delay;
  if (wait < HAL_MAX_DELAY) { wait += (uint32_t)(uwTickFreq); }
  while((HAL_GetTick() - tickstart) < wait) { }   /* 不调任何 RTOS API */
}
```

它不碰 RTOS 的任何对象，`uwTick` 由 TIM6 独立推进，所以：

- 调度器启动后 `HAL_Delay(100)` **仍然会等满 100ms 然后返回**，不会挂死；
- 但它**不会让出 CPU** —— 这 100ms 里低优先级任务拿不到时间片。
  在任务里应该用 `osDelay()` 而不是 `HAL_Delay()`。

**这正是 ST 官方推荐的配置。** ST 社区的说法是：默认 HAL 用 SysTick 做时基，
FreeRTOS 也会占用 SysTick，所以用 RTOS 时必须把 HAL 时基换到别的定时器上
（本工程在 CubeMX 里选了 TIM6，见 `stm32f4xx_hal_timebase_tim.c`）。
换完之后两者井水不犯河水。

**本版本 `HAL_GetTick()` 没有优先级断言**

已 grep 确认（`stm32f4xx_hal.c:323`）就是 `return uwTick;`。
只有较新的 HAL（G0/G4/L4 等）才有 `uwTickPrio` 检查并触发 `assert_failed`。
所以在本工程里从任意优先级的中断里调 `HAL_GetTick()` 都不会报错
—— 虽然这也意味着它不会帮你抓错误用法。

**`configUSE_TICKLESS_IDLE` 未定义（= 0）**

所以 FreeRTOS**不会**进入 tickless 停机，SysTick 始终 1kHz 触发。
（本工程没开 tickless；哪天要开低功耗，注意 HAL 时基也得同步处理。）

**那当初到底坏在哪**

坏在**调度**，不在 tick：

- `App_Main()` 的 `while(1)` 从不阻塞 → 永远是最高优先级的 Running 任务
- 调度器只能在「忙碌任务 ↔ 空闲任务」之间空转
- `osDelay()` / `vTaskDelay()` / 等待信号量事件组**全部失效**
- 所以「等 20ms 再确认按键」这类逻辑永远走不到

一句话记：**HAL_Delay 的问题是"不让出 CPU"，不是"不能用"；
在 RTOS 任务里用 `osDelay()`，在启动阶段（调度器之前）用 `HAL_Delay()`。**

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
| PA0 (B1) | `GPIO_MODE_IT_RISING` | **`NOPULL`**（板上已有 R22 220K 下拉） | — （静止为低，按下为高） |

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

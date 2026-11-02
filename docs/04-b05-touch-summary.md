# B0.5 触摸屏开发总结与结构优化建议

> 阶段：B0.5（触摸屏驱动 + 交互式校准）
> 日期：2026-11-02
> 硬件：MB1075-C01 / STM32F429I-DISC1，STMPE811 + ILI9341 240×320
> 结论：**功能完成，编译零错误零警告，FLASH 91844 B / RAM 42192 B**

---

## 一、已完成的功能

### 1.1 驱动能力（BSP 层）

| 功能 | 接口 | 状态 |
|---|---|---|
| 芯片识别 | `BSP_Touch_Init()` 读 CHIP_ID = 0x0811 | ✅ |
| 软复位 | `touch_soft_reset()` 写 SYS_CTRL1 bit2 | ✅ |
| TSC 启动序列 | `touch_ts_start()` 15 步，对齐 ST 官方 `stmpe811_TS_Start()` | ✅ |
| 中断唤醒 | PA15 → EXTI15 → 二值信号量 | ✅ |
| 检测是否触摸 | `touch_detect()` 以 FIFO_SIZE 为主判据 | ✅ |
| 读原始坐标 | `BSP_Touch_ReadRaw()` → `touch_pick_raw()` | ✅ |
| 读屏幕坐标 | `BSP_Touch_Read()` 含多次平均 + 抖动过滤 | ✅ |
| 运行期校准 | `BSP_Touch_SetCalibration()` 8 参数（含方向判定） | ✅ |
| 阻塞等待事件 | `BSP_Touch_WaitEvent(timeout_ms)` | ✅ |

### 1.2 交互式校准（App 层）

`APP_TouchCal_Run()` —— 上电按住 B1 进入，四点采集中位数值，自动算系数并应用到运行期。

实测校准结果（第三次，正确）：

```
[CAL] X: raw_min=535 at screen_x=219 | raw_max=3480 at screen_x=20
[CAL] Y: raw_min=624 at screen_y=20  | raw_max=3708 at screen_y=299
[BSP] TOUCH cal: applied  X raw[535..3480] -> screen[219..20],
                          Y raw[624..3708] -> screen[20..299]
```

四角构成完美矩形：同列 raw_x 差 < 70，同行 raw_y 差 < 60，信噪比约 40:1。

---

## 二、关键改动及其影响

### 2.1 三条"官方代码不能用"的实测结论

这是本阶段最重要的产出。三条都是**推翻官方/手册**、以实测为准：

| # | 官方/手册写法 | 实物真相 | 证据 |
|---|---|---|---|
| 1 | `TSC_STA` 作为触摸主判据 | **TSC_STA 滞后于 FIFO，不可信** | `FIFO=4 TOUCH_DET=1 PA15=0` 但 `STA=0` |
| 2 | `TSC_CTRL` 用读-改-写 | **必须裸写 0x01**；读-改-写会把运行态 `TRACK=001` 写回配置（窗口跟踪范围仅 4），手指一动就掉出窗口 | 读回 0x11 而非 0x01 |
| 3 | 复位写 `SYS_CTRL1 = 2`（bit1） | 应为 **bit2**；官方驱动写的是保留位，芯片根本没复位 | 复位后 0x90 残留 |

**影响**：确立了本项目的判据优先级 —— **实测日志 > Linux 内核驱动 > ST 官方参考代码 > 数据手册推断**。已写入 `MEMORY.md`。

### 2.2 两处芯片硅缺陷规避

均取自 Linux 内核 `drivers/input/touchscreen/stmpe-ts.c` 的原文注释：

| 缺陷 | 规避方式 | 代价 |
|---|---|---|
| FIFO 会崩掉停止产生中断 | 读数据期间关 TSC_EN → 读 4 字节 → 清 FIFO → 重开 EN | 每次读点丢 1 个采样，肉眼无感 |
| touch_det 会卡住 | STA=1 但 FIFO 空时等 4ms，仍空则强制判"无触摸" | 抬手判定最多慢 4ms |

**影响**：这两条把"偶发读不到点"从不可复现的玄学问题变成了确定性行为。

### 2.3 检测策略重写（`touch_detect()`）

原版逐行照抄 ST 官方 `stmpe811_TS_DetectTouch()`（先看 STA，STA=0 直接返回无触摸）。重写后判据优先级：

```
① FIFO_SIZE > 0        → 有触摸，立刻返回（零延迟）
② FIFO=0 且 STA=1      → 等 4ms（硅缺陷规避 ②）
③ FIFO=0 且 STA=0      → 等 10ms（数据落地宽限窗口）
④ 全部超时              → 真的没触摸，清 FIFO
```

**影响**：分支 ③ 是 `touch up (0 updates)` 的直接解药 —— 按下瞬间 FIFO 和 STA 都还没就绪，旧代码立刻判"无触摸"并清 FIFO，把刚要落地的数据一起清走了。代价是抬手判定从 57ms 变为约 87ms。

### 2.4 中断极性从边沿改为电平

`INT_CTRL`：`0x07`（边沿+高有效）→ `0x01`（电平+低有效）。

**理由**：边沿触发下，若按下瞬间有更高优先级中断在跑或 I2C 事务占住 CPU，那个边沿就**永久丢失**，表现为"手指按着但系统不知道"。电平触发是自愈的。

**代价**：INT_STA 挂起位必须**每轮都在任务里清**（`touch_int_clear()`），否则中断风暴。ISR 里绝不能清（要 I2C）。

**⚠️ 外部依赖**：`.ioc` 里 PA15 必须是 `GPIO_MODE_IT_RISING_FALLING`，否则表现为"第一次按下能响应，抬起后再按没反应"。

### 2.5 校准算法修复：X 轴镜像

**现象**：校准完成但左右翻转，模拟验证误差 233 像素。

**根因**：代码假设"raw 小 → 屏幕坐标小"。但这块屏 X 方向是反的（手指往右，raw 变小）。

**修法**：`BSP_Touch_SetCalibration()` 增加 4 个参数 —— `x_at_min / x_at_max / y_at_min / y_at_max`，即"采到 raw 极值那个角的屏幕坐标"。方向由 `(at_max - at_min)` 的正负自然决定，映射公式无需分支。

### 2.6 校准采样的三重容错

**现象**：已读到 7 个有效 raw，第 8 槽读空就整点作废，7 个好样本陪葬。

**三层根因与修法**：

| 层 | 问题 | 修法 | 参数 |
|---|---|---|---|
| 判据 | "任一样本失败即整点作废"过严 | 改为"有效数够门槛即可" | `MIN_OK_SAMPLES = 8/15` |
| 数据 | `cal_median()` 被 0 占位符污染，**静默算错不报错** | 排序前过滤 0 | — |
| 时序 | 采样间隔 2ms 太密，FIFO 蓄不满 | 间隔 12ms | `SAMPLE_GAP_MS = 12` |

外加整点重试 3 次（`POINT_RETRY = 3`）。

### 2.7 校准界面改为"一次只亮一个方块"

**现象**：用户原话"**有4个方块，不知道先按那个**"。两次校准同一提示按出完全相反的 raw。

**根因**：四个角标同时画，顺序信息只在串口里；用户凭"看起来是左上"去按，可能落到别的角。

**修法**：一次只画当前角 → 采完变白 → 抬手 → 擦黑 → 画下一个。附带加**轴塌陷自检**：`x_at_min == x_at_max` 时报 FATAL 并拒绝应用。

### 2.8 代码清理（两轮）

| 轮次 | 内容 | 效果 |
|---|---|---|
| 第一轮 | 删测试代码：5 个 `touch_diag_*()`、571 行上电自检段、`BSP_Touch_PollRaw()`、`app_lcd_selftest()` | `bsp_touch.c` 2503→1744，FLASH −1252 B |
| 第二轮 | 只清注释：删重复证据/表格、历史轮次编号、废弃方案回溯 | 1745→1382 行，注释 847→488，**代码行 726→726 不变** |

**关键校验**：FLASH / RAM 一字节未变 —— 这是"只动注释"的硬证明。

---

## 三、结构优化建议

### 3.1 问题清单（按严重程度排序）

| # | 问题 | 位置 | 严重度 |
|---|---|---|---|
| P1 | 方块绘制逻辑在**两个模块里三份实现**，边界处理不一致 | `app_tasks.c` ×2、`app_touch_cal.c` ×1 | 🔴 高 |
| P2 | 芯片寄存器定义（21 条）混在板级头文件里 | `bsp_touch.h` L124-221 | 🟡 中 |
| P3 | 校准入口在 App 层依赖「数据来自 BSP 层」，但未显式依赖 | `app_touch_cal.c` → `bsp_touch.h` | 🟡 中 |
| P4 | `bsp_touch.h` 单文件 564 行，职责混杂（引脚/寄存器/参数/校准/日志/接口） | 全文件 | 🟡 中 |
| P5 | `BSP/Components/stmpe811/` 目录已建但为空，实际代码在板级层 | `BSP/Components/` | 🟢 低 |

---

### 3.2 P1：消除方块绘制三份实现 ← **最值得做**

**现状**（三份几乎相同的代码）：

```c
/* app_tasks.c:494 —— app_touch_draw_mark() */
x0 = (x > half) ? (x - half) : 0U;
y0 = (y > half) ? (y - half) : 0U;
BSP_LCD_FillRect(x0, y0, TOUCH_MARK_SIZE, TOUCH_MARK_SIZE, TOUCH_MARK_COLOR);

/* app_tasks.c:517 —— app_touch_erase_mark()  ← 同上，只是颜色不同 */

/* app_touch_cal.c:99 —— cal_draw_mark()  ← 多了一段宽高夹紧，前两个没有 */
if ((uint32_t)x0 + w > BSP_LCD_WIDTH)  { w = BSP_LCD_WIDTH  - x0; }
if ((uint32_t)y0 + h > BSP_LCD_HEIGHT) { h = BSP_LCD_HEIGHT - y0; }
```

**问题**：

1. **边界处理不一致** —— `cal_draw_mark()` 有"把 x0 压回屏内"这一步，另外两个没有；
   而 `BSP_LCD_FillRect()` 内部**已有完整裁剪**（`x >= 240` 直接返回 OK，`x+w > 240` 则裁到 `240-x`），
   所以**不会真的越界**。两者的实际差异只在极端贴角时：`cal_draw_mark()` 多画一点点。
   > ⚠️ 此处曾误判为"SDRAM 越界缺陷"。判断下层是否会越界，必须读下层实现，
   > 不能只看调用方有没有做判断。
2. 三个函数名几乎一样，改一处忘两处的风险很高 —— **这才是主要问题**（维护性，不是正确性）。
3. `TOUCH_MARK_SIZE`(9) 和 `APP_TOUCH_CAL_MARK_SIZE`(24) 是两个独立宏，但逻辑完全相同。

**优化方案**：在 BSP/LCD 层提供唯一实现。

```c
/* bsp_lcd.h 新增 */
/**
  * @brief  以 (cx,cy) 为中心画一个边长 size 的实心方块（自动夹到屏内）
  * @note   中心点可贴近边缘：内部先算左上角再夹宽高，
  *         避免 x-half 下溢成 65532 或 x0+size 越界。
  */
BSP_Status_t BSP_LCD_FillSquare(uint16_t cx, uint16_t cy,
                                uint16_t size, uint16_t color);
```

```c
/* bsp_lcd.c 实现（吸收 cal_draw_mark 的夹紧逻辑，是三者中最完整的版本） */
BSP_Status_t BSP_LCD_FillSquare(uint16_t cx, uint16_t cy,
                                uint16_t size, uint16_t color)
{
    uint16_t half = (uint16_t)(size / 2U);
    uint16_t x0, y0, w, h;

    x0 = (cx > half) ? (uint16_t)(cx - half) : 0U;
    y0 = (cy > half) ? (uint16_t)(cy - half) : 0U;
    x0 = (x0 >= BSP_LCD_WIDTH)  ? (uint16_t)(BSP_LCD_WIDTH  - 1U) : x0;
    y0 = (y0 >= BSP_LCD_HEIGHT) ? (uint16_t)(BSP_LCD_HEIGHT - 1U) : y0;

    w = ((uint32_t)x0 + size > BSP_LCD_WIDTH)  ? (uint16_t)(BSP_LCD_WIDTH  - x0) : size;
    h = ((uint32_t)y0 + size > BSP_LCD_HEIGHT) ? (uint16_t)(BSP_LCD_HEIGHT - y0) : size;

    return BSP_LCD_FillRect(x0, y0, w, h, color);
}
```

调用方收敛为：

```c
/* app_tasks.c */  static void → 直接内联调用
BSP_LCD_FillSquare(x, y, TOUCH_MARK_SIZE, TOUCH_MARK_COLOR);       /* 画 */
BSP_LCD_FillSquare(x, y, TOUCH_MARK_SIZE, BSP_COLOR_BLACK);        /* 擦 */

/* app_touch_cal.c */
cal_draw_mark(cx, cy, color) → BSP_LCD_FillSquare(cx, cy, APP_TOUCH_CAL_MARK_SIZE, color)
cal_erase_mark(cx, cy)       → BSP_LCD_FillSquare(cx, cy, APP_TOUCH_CAL_MARK_SIZE, BSP_COLOR_BLACK)
```

**收益**：
- 净删约 26 行（`app_tasks.c` −20、`app_touch_cal.c` −37、`bsp_lcd.c/h` +51）
- 三个调用点行为一致，将来改标记样式只改一处
- `BSP_LCD_FillSquare` 是通用能力，LVGL 阶段也用得上

> **✅ 已实施（2026-11-02）**：FLASH 91844 → 91780 B（−64），RAM 不变，编译零错误零警告。
> 实测教训：`FillSquare()` 内部必须**两层夹紧**，缺一不可 ——
> 夹 `x0 = min(cx-half, 239)` 防 `cx < half` 时回绕成 65532；
> 再交给 `FillRect` 裁宽高，防右下角方块被算成"完全在屏外"而整个不画。

**风险**：低。逻辑等价（取三者中最完整的版本）。

---

### 3.3 P2：寄存器定义下沉到 `BSP/Components/stmpe811/`

**现状**：`bsp_touch.h` 里躺着 21 条 `STMPE811_REG_*`（L124-221）。

**为什么这是问题**：按仓库约定（`docs/03-repo-layout.md`），分层判定标准是——

> 提到具体引脚 → `BSP/<板名>/`；只提寄存器 → `BSP/Components/<chip>/`；纯算法 → `App/`

`STMPE811_REG_*` 和 `STMPE811_INT_EN_VALUE`、`STMPE811_TSC_CFG_VALUE`、`STMPE811_FIFO_STA_EMPTY` 这些**与引脚无关的芯片级常量**，本来就该在 `Components` 下。而且 `BSP/Components/stmpe811/` 目录已经建好（现在是空的 `.gitkeep`）。

**拆分方案**：

```
BSP/Components/stmpe811/
├── inc/
│   ├── stmpe811.h            ← 寄存器地址 + 位定义 + 器件常量（21+ 条宏）
│   └── stmpe811_touch.h      ← 触摸控制器操作（TS_Start / TS_Disable / FIFO 等）
└── src/
    └── stmpe811_touch.c      ← touch_ts_start / touch_fifo_reset / pick_raw 的芯片级部分
```

`bsp_touch.h` 只保留**板级**内容：

```
bsp_touch.h（目标 ~200 行）
├── BSP_Touch_State_t / BSP_Touch_Raw_t          （板级对外的数据类型）
├── BSP_TOUCH_I2C_ADDR / CHIP_ID                 （本板接法）
├── BSP_TOUCH_INT_PORT / PIN / EXTI_IRQn         （引脚，来自 .ioc）
├── BSP_TOUCH_I2C_HANDLE = hi2c3                 （本板用哪个 I2C）
├── BSP_TOUCH_* 可调参数 + 日志开关               （本工程策略）
└── 对外接口声明
```

**收益 vs 成本**：

| | 说明 |
|---|---|
| ✅ 收益 | 符合既定分层约定；将来换板（如 P2 换 STM32F7）可复用 Components；头文件从 564 行降到约 200 行 |
| ⚠️ 成本 | 中等 —— 需改 CMakeLists（新增 Components/stmpe811 路径）、`bsp_touch.c` 的 include、可能影响 `app_touch_cal.c` 对 `BSP_TOUCH_CAL_*` 的引用 |

**建议**：**不急于本轮做**。当前 B0.5 刚验证通过，此时做跨文件搬移会引入无谓风险。建议放到 B0.6 陀螺仪一起做 —— 那时正好要把 `L3GD20` 也搬进 Components，两个一起动一次 CMakeLists，成本摊薄。

---

### 3.4 P3：校准模块的依赖关系显式化

**现状**：`app_touch_cal.c` 用了 `BSP_Touch_ReadRaw()` / `BSP_Touch_SetCalibration()`，但只在 `.c` 里 `#include "bsp_touch.h"`。头文件 `app_touch_cal.h` 只 include 了 `bsp_common.h`。

**这本身是合规的**（接口声明不需要暴露实现依赖），但有个隐患：`app_touch_cal.h` 的注释里提到 `bsp_touch.h` 的 `BSP_TOUCH_CAL_*` 宏是"ST 官方给他们那块屏标定的值"，读者会以为要用它们——**实际上校准模块走的是运行期系数，完全不依赖这几个宏**。

**建议**：不拆文件，只把这段注释改清楚：

```c
/* 现在 */
*   `bsp_touch.h` 里的 `BSP_TOUCH_CAL_*` 宏只是 ST 官方给**他们那块屏**
*   标定的值，换一块屏就不准（实测在这块板子上误差可达几十像素）。

/* 改成 */
*   `bsp_touch.h` 里的 `BSP_TOUCH_CAL_*` 宏是 ST 为 MB1075 标定的编译期常量，
*   换一块屏就不准。本模块**不使用**它们 —— 校准结果通过
*   `BSP_Touch_SetCalibration()` 注入运行期，优先于宏。
```

**收益**：零风险，消除一处会误导后来者的描述。

---

### 3.5 P4：`bsp_touch.h` 的注释膨胀

同 `bsp_touch.c` 一样，头文件也有大量历史叙述。文件头 63 行里，"为什么用二值信号量不是队列""电阻屏的物理局限"这些**属于 .c 的设计说明**，放在 .h 里让每个 include 它的模块都被迫读一遍（虽然编译器不在乎，但人要在乎）。

**建议**：本轮先不动。若做 P2 的拆分，这些内容自然归位。

---

## 四、文件之间是否可以合并

结论：**不建议合并。当前 4 + 7 的文件划分是对的。**

### 4.1 逐对评估

| 候选合并 | 结论 | 理由 |
|---|---|---|
| `app_touch_cal.c` + `app_tasks.c` | ❌ 不合 | 职责完全不同：一个是**阻塞式交互流程**（十几秒独占），一个是**周期任务**（15ms 轮询）。合并后 `app_tasks.c` 从 526 行涨到近 1090 行，且校准的"独占 CPU 不能被打断"这个前提会被稀释。另外校准必须在调度器启动前跑，任务必须之后跑 —— 生命周期相反。 |
| `bsp_touch.c` + `bsp_lcd.c` | ❌ 不合 | 两个独立外设（STMPE811 走 I2C3 / ILI9341 走 LTDC+SDRAM）。唯一的耦合点是 `touch_apply_cal()` 要读屏宽高，那一处用 `BSP_LCD_WIDTH` 宏已经足够松耦合。合并后单文件 1870 行，且将来换屏（比如换成 SSD1963）无法独立替换。 |
| `bsp_touch.c` + `BSP/Components/stmpe811/` | ✅ **应该拆，不是合** | 见 3.3。当前 `bsp_touch.c` 里混合了**芯片级**（TS_Start 15 步、FIFO 操作、硅缺陷规避）和**板级**（PA15 中断、I2C3 句柄、校准策略）。这两部分的变化原因不同：芯片级随换芯片变，板级随换板变。**同一个文件里装两个变化原因，是应该拆的信号。** |
| `app_touch_cal.h` + `app_touch_cal.c` | ✅ 已是最优 | 169 + 565 行，接口与实现分离标准做法。 |
| `app_retarget.c` 并入 `app_main.c` | ❌ 不合 | `app_retarget.c` 覆盖的是 newlib 的 `_write` 弱符号，属于"运行时基础设施"，与启动流程无关。混进 `app_main.c` 会让 `printf` 的锁逻辑散落在初始化代码里。 |
| `bsp_key.c` + `bsp_touch.c` | ❌ 不合 | 两者只在 `HAL_GPIO_EXTI_Callback` 这一个**全局弱符号**上有交集。已经在 `bsp_touch.c` 里统一分发了，加一行分支就能扩第三个源。为这点交集合并两个外设驱动，得不偿失。 |

### 4.2 判断标准（供后续决策复用）

一个文件该不该拆，看**"变化的原因有几个"**：

- 只有一个变化原因 → 保持单文件
- 有两个以上独立的变化原因 → 拆

按这个标准看 `bsp_touch.c`：它有 **2 个**变化原因（换芯片 / 换板），所以**该拆成 Components + 板级**。看 `app_touch_cal.c`：只有 **1 个**（校准算法要不要改），所以**不拆**。

---

## 五、建议的执行顺序

| 优先级 | 事项 | 风险 | 状态 |
|---|---|---|---|
| **P0** | P1 —— 抽 `BSP_LCD_FillSquare()`，消除三份实现 | 低 | ✅ **已完成**，FLASH −64 B |
| P1 | P3 —— 改 `app_touch_cal.h` 一段误导性注释 | 极低 | 待做 |
| P2 | 校准系数持久化（写进 `bsp_touch.h` 默认宏，或存 Flash） | 低 | 待做 |
| P2 | `touch down` 打印时机从"唤醒后立即"挪到"首次读到点之后" | 低 | 待做 |
| P3 | 按住期间关 `INT_EN` 抑制中断风暴（实测 `EXTI +229`） | 中 | 待做 |
| P3 | P2 —— 寄存器下沉到 Components（与 B0.6 L3GD20 一起做） | 中 | 待做 |

---

## 六、当前文件规模基线

| 文件 | 行数 | 备注 |
|---|---|---|
| `BSP/u429_disco_01/Src/bsp_touch.c` | 1382 | 代码 726 / 注释 488 / 空行 168 |
| `BSP/u429_disco_01/Inc/bsp_touch.h` | 564 | 含 21 条寄存器宏 |
| `App/Src/app_touch_cal.c` | 565 | |
| `App/Src/app_tasks.c` | 526 | |
| `App/Src/app_main.c` | 332 | |
| `BSP/u429_disco_01/Src/bsp_sdram.c` | 563 | |
| `BSP/u429_disco_01/Src/bsp_lcd.c` | 520 | |
| **合计（BSP + App）** | **6468** | 不含 CubeMX 生成部分 |

编译资源占用：FLASH **91780 B** / 2 MB（4.38%），RAM 42192 B / 192 KB（21.46%）。

---

*本文档基于 2026-11-02 的实际代码状态撰写。执行任何结构调整前，请先确认当前分支干净。*

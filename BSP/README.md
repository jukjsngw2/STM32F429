# BSP · 板级支持包（共享代码）

**这个目录放什么**：所有工程共用、绑定本板硬件的代码。**改一次，全部生效。**

**不放什么**：
- CubeMX 生成的外设初始化（那些在 `Core/Src/`）
- 只在某个项目用到的业务逻辑（那些在 `App/`）

---

## 当前状态（B0.2：LED + 按键已实现，2026-11-01）

骨架已建好并**通过实际编译验证**（`arm-none-eabi-gcc 14.3.1`，零警告）。

| 文件 | 状态 | 说明 |
|---|---|---|
| `u429_disco_01/Inc/bsp_common.h` | ✅ 完整 | BSP 统一错误码、日志宏、`BSP_CHECK` |
| `u429_disco_01/Src/bsp_common.c` | ✅ 完整 | `BSP_StatusToStr()` |
| **`u429_disco_01/Inc+Src/bsp_led.*`** | **✅ 完整** | LD3绿(PG13) / LD4红(PG14)，**封装 active-low** |
| **`u429_disco_01/Inc+Src/bsp_key.*`** | **✅ 完整** | B1(PA0)，**重配为输入+上拉**，20ms 软件消抖 |
| `u429_disco_01/Inc+Src/bsp_sdram.*` | 🔲 占位 | 头文件参数齐全；实现返回 `ERR_NOT_INIT`，B0.3 写 |
| `u429_disco_01/Inc+Src/bsp_lcd.*` | 🔲 占位 | 同上，B0.3/B0.5 写 |
| `u429_disco_01/Inc+Src/bsp_gyro.*` | 🔲 占位 | 同上，B0.6 写 |
| `Components/{l3gd20,ili9341}/` | ⬜ 空 | 只有 `.gitkeep` 和用途说明 |
| `Framework/{Inc,Src,port}/` | ⬜ 空 | 同上 |

### LED / 按键的两个设计要点

**1. active-low 封装在 BSP 层，上层不用管**

```c
BSP_LED_Set(BSP_LED_GREEN, BSP_LED_ON);   // 上层只需说"亮"
// 内部翻译成 HAL_GPIO_WritePin(GPIOG, LD3_Pin, GPIO_PIN_RESET)
```

"低电平点亮"这个反直觉事实只出现在 `bsp_led.h` 的两行宏里（`BSP_LED_LEVEL_ON/OFF`），
换板子只改那两行。

**2. 按键必须在运行期覆盖 CubeMX 的配置**

CubeMX 把 PA0 配成了 `GPIO_MODE_EVT_RISING`（事件模式），**这种模式读不到电平**。
`BSP_KEY_Init()` 里用 `HAL_GPIO_Init` 改成 `GPIO_MODE_INPUT + GPIO_PULLUP`。

放在 BSP 层而不是改 `.ioc` 的好处：CubeMX 重新生成不影响它（运行期覆盖）。
代价：**看 `.ioc` 看不出真实配置**，所以 `docs/00-hardware.md` 第 3.6 节专门记了这件事。

> ⚠️ 如果以后在 CubeMX 里给 PA0 配了 EXTI0 中断，要回来重新评估这个冲突。
> 当前 NVIC 里没使能 `EXTI0_IRQn`，所以安全。

**占位函数为什么返回 `BSP_ERR_NOT_INIT` 而不是留空**：空函数体会让调用者以为成功，
继续用未初始化的外设，最后触发 HardFault 还找不到原因。返回明确错误码，
日志里一眼看出"这一步还没做"。

> `App_Init()` 会依次调用所有 BSP 初始化函数并打印结果，**所以它们都真的被链接进 ELF**。
> 这样如果 CMake 里路径写错，编译时立刻暴露，而不是等到写实现才发现。

---

## 为什么叫 `BSP/` 而不是 `shared/`

因为 **CubeMX / ST 官方就叫这个**。你打开任何一个官方固件包，都能看到：

```
STM32Cube_FW_F4_V1.28.0/
└─ Drivers/BSP/
   ├─ STM32F429I-Discovery/          ← 板级：绑这块板的引脚
   │  ├─ stm32f429i_discovery.c/.h
   │  ├─ stm32f429i_discovery_lcd.c/.h
   │  └─ stm32f429i_discovery_sdram.c/.h
   └─ Components/                    ← 芯片级：一个芯片一个文件夹
      ├─ l3gd20/inc/ src/
      ├─ ili9341/inc/ src/
      └─ ov2640/inc/ src/
```

**我们的 `BSP/` 和它是同构的**，只是位置在仓库根、被多工程共享，而 ST 那份在单个工程内。照抄这个名字，你以后看任何 ST 文档都不用重新建立心智模型。

---

## 结构

```
BSP/
├─ u429_disco_01/           板级：绑定本板引脚（板名与丝印对应）
│  ├─ Inc/   bsp.h  bsp_err.h  bsp_clock.h  bsp_sdram.h  bsp_lcd.h
│  │         bsp_dma2d.h  bsp_gyro.h  bsp_key.h  bsp_encoder.h  bsp_sd.h  bsp_usb.h
│  └─ Src/   对应的 .c
│
├─ Components/              芯片级：与引脚无关，只依赖回调
│  ├─ l3gd20/               ★ 你的板（MB1075-C01）就是这颗，WHO_AM_I = 0xD4
│  │  ├─ inc/
│  │  └─ src/
│  └─ ili9341/              LCD 控制器（注意：屏是 LTDC 并口，不是 SPI 屏）
│     ├─ inc/
│     └─ src/
│
└─ Framework/               通用工具，和硬件无关
   ├─ Inc/   log.h  fps_probe.h  mem_pool.h  event.h  fault.h
   ├─ Src/
   └─ Src/port/             第三方库的胶水代码
      ├─ lv_port_disp.c      LVGL 显示对接（DMA2D flush）
      ├─ lv_port_indev.c     LVGL 输入对接
      └─ diskio.c            FatFS 对接（P2 才建）
```

| 子目录 | 判断依据 | 建它的时机 |
|---|---|---|
| `<板名>/` | 换一块不同的板子，这段代码就要改 | B0.1 |
| `Components/<chip>/` | 换到 F1 上也能用，只需换回调 | B0.1 |
| `Framework/` | 和硬件无关的工具性代码 | B0.1 |
| `Framework/Src/port/` | "把第三方库接到我这儿"的胶水 | B0.7 起 |

---

## 板级 vs 芯片级：最容易搞混的一对

以陀螺仪为例，同一个功能拆成两层：

```
BSP/u429_disco_01/Src/bsp_gyro.c        ← 知道"CS 在 PC1、SPI 用 SPI5"
    │  提供三个回调：read_reg / write_reg / delay
    ▼
BSP/Components/l3gd20/src/l3gd20.c      ← 只知道"寄存器 0x0F 是 WHO_AM_I"，不知道接在哪
```

**好处**：
- 想把 L3GD20 换到另一块板（比如 F1 开发板）→ 只重写 `bsp_gyro.c` 的三个回调，`l3gd20.c` 一个字不改
- `Components/` 里的代码可以单元测试（用假回调喂数据，在 PC 上就能跑）

**判断口诀**：**提到具体引脚号的 → 板级；只提到寄存器地址的 → Components/。**

---

## 分层铁律

| 规则 | 为什么 |
|---|---|
| `App/` 里不允许出现 `HAL_` 直调 | 换芯片/换库时只改 `BSP/`，App 不动 |
| `Components/` 不 include 任何 `stm32f4xx_hal.h` | 保证与平台无关 |
| `u429_disco_01/` 可以直调 HAL | 这一层就是绑硬件的 |
| 所有对外函数返回 `bsp_err_t` | 避免 `void` 函数静默失败 |
| 每个源文件配一个同名头文件 | 便于按需 include，减少编译耦合 |
| **BSP 里不复制 `MX_*_Init()`** | 那些由 CubeMX 生成在 `Core/Src`，BSP 只**调用**它 |

### 关于最后一条

```c
// BSP/u429_disco_01/Src/bsp_sdram.c
#include "fmc.h"          // CubeMX 生成的头文件（勾了 pair of .c/.h 才有）

bsp_err_t bsp_sdram_init(void)
{
    MX_FMC_Init();        // ← 调用，不复制
    return BSP_OK;
}
```

把 `MX_FMC_Init()` 抄一份到 BSP 里，下次 CubeMX 改了 FMC 参数，你抄的那份不会更新——**这是最难查的一类 bug**。

### 检查命令（G1 判据）

```bash
grep -r "HAL_" projects/P1_attitude/App/     # 应该 0 结果
grep -r "stm32f4xx" BSP/Components/          # 应该 0 结果
grep -rn "MX_.*_Init" BSP/                   # 只应有"调用"，不应有"定义"
```

---

## 命名约定

| 类型 | 规则 | 示例 |
|---|---|---|
| 目录名 | 板名用下划线小写；`Components/` 下用芯片型号小写 | `u429_disco_01/`, `l3gd20/` |
| 文件名 | 小写 + 下划线，带层前缀 | `bsp_lcd.c`, `l3gd20.c`, `fps_probe.c` |
| 头文件 | 与源文件同名 | `bsp_lcd.h` |
| 函数 | `层前缀_模块_动作()` | `bsp_lcd_init()`, `l3gd20_read_x()` |
| 类型 | 前缀 + 名称 + `_t` | `bsp_err_t`, `l3gd20_raw_t` |
| 宏 | 全大写 | `BSP_LCD_WIDTH` |

> **注意 `Components/` 下的文件不带 `drv_` 前缀**（ST 官方习惯：`l3gd20.c` 而不是 `drv_l3gd20.c`）。文件夹名已经说明了它是驱动。

---

## 怎么被工程引用

**不要复制。** 本工程用 **CMake**，所以在 `CMakeLists.txt` 里加路径就行——纯文本，比 IDE 的链接文件夹透明，也更好进版本控制。

### CMake（你的工程）

在 `CMakeLists.txt`（工程根） 里找到两个空的用户区：

```cmake
# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/u429_disco_01/Inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Components/l3gd20/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Components/ili9341/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Framework/Inc
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/u429_disco_01/Src/bsp_clock.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/u429_disco_01/Src/bsp_sdram.c
    # 用到哪个加哪个
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Framework/Src/log.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Framework/Src/fps_probe.c
)
```

改完必须**重新配置**（不是只 build）：

```bash
cmake --preset Debug        # 改了 CMakeLists 必须重跑
cmake --build build/Debug
```

> **为什么不推荐 `file(GLOB)`**：新增 `.c` 后 GLOB 不会自动感知，忘了重配置就会悄悄少编译一个文件，然后链接时报一堆 undefined reference。一个个列出来虽然啰嗦，但**漏了会立刻报错**，反而安全。

### 如果你以后换回 CubeIDE

本仓库不采用这条路，仅作备忘（换 IDE 时重新评估，不要照抄）：

1. 工程右键 → New → Folder → 父级选 `Drivers` → 名字填 `BSP`
2. **Advanced → Link to alternate location** → Browse 到 `../../BSP`
3. Include paths 里加上面那些相对路径

> 相对路径不要写 `${workspace_loc:...}`，换电脑就废。

**当前工具链是 VS Code + CMake**，用上面的 `target_sources()` 方案即可，不需要这一步。

详细说明见 [docs/03-repo-layout.md](../docs/03-repo-layout.md) 第 5 节。

---

## 什么时候建什么

| 时点 | 建什么 |
|---|---|
| B0.1 | `u429_disco_01/`、`Components/`、`Framework/` 三个骨架 |
| B0.3 | `bsp_sdram.c`、`Components/ili9341/` |
| B0.5 | `bsp_dma2d.c` |
| B0.6 | `Framework/fps_probe.c` |
| B0.7 | `Framework/Src/port/lv_port_disp.c` |
| B0.8 | `Framework/log.c`、`Framework/fault.c` |
| B0.9 | `bsp_key.c` |
| P1 | `bsp_gyro.c`（包 `Components/l3gd20/`）、`Components/l3gd20/src/l3gd20.c` |
| P2 | `bsp_sd.c`、`Framework/Src/port/diskio.c` |
| P3 | `bsp_usb.c` |

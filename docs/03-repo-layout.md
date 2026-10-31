# 03 · 仓库结构与文件分类

**这一章解决：哪个文件该放哪个文件夹，以及共享代码怎么接进 CMake 工程。**

工具链是 **CMake**（不是 CubeIDE 原生工程），所以加了共享代码的做法和网上大部分教程不一样——那些教程的"链接文件夹"在 CMake 里没有这个东西。

---

## 1. CubeMX 的铁律

> **CubeMX 每次点 "GENERATE CODE"，会重新生成/更新：**
> - `Core/Inc/`、`Core/Src/`
> - `Drivers/CMSIS/`、`Drivers/STM32F4xx_HAL_Driver/`
> - `Middlewares/Third_Party/…`（勾选的中间件）
>
> **你自己的代码，一行都不能放进这些目录。**

### 1.1 `USER CODE` 保护的是"行"，不是"文件"

| 你的代码写在哪 | 重新生成后 | 结论 |
|---|---|---|
| `main.c` 的 `USER CODE BEGIN/END` 之间 | ✅ 保留 | 可以，但**只放一行** `app_main();` |
| `main.c` 的 USER CODE 之外 | ❌ 覆盖 | 不行 |
| **你自己新建的 `Core/Src/attitude.c`** | ❌ **整个文件被删** | **绝对不行** |
| `Core/Src/stm32f4xx_hal_msp.c` 手改部分 | ❌ 覆盖 | 不行 |
| `App/` 或 `BSP/` | ✅ 完全不受影响 | 正确做法 |

**这是新手最惨的坑**：在 `Core/Src` 里新建文件写了两周，某天改个引脚重新生成，文件没了——如果没提交 Git，两周白干。

---

## 2. 整体结构

```
STM32F429/                       ← 本目录就是仓库根
│
├─ STM32F429.ioc                 ★ 工程源头，必须提交
├─ .mxproject                    必须提交
├─ CMakeLists.txt                要改（加 App 和 BSP）
├─ CMakePresets.json
├─ .vscode/                      VS Code 配置
├─ .clangd                       指向 build/Debug
├─ Core/{Inc,Src}/               ⛔ CubeMX 拥有
├─ Drivers/
│  ├─ CMSIS/                     ⛔ CubeMX 拥有
│  └─ STM32F4xx_HAL_Driver/      ⛔ CubeMX 拥有
├─ Middlewares/                  ⛔ CubeMX 拥有
├─ App/                          ★ 你的业务代码（要自己建）
├─ build/                        编译产物，不提交
│
├─ BSP/                          ★ 共享代码（P1–P4 用同一份）
│  ├─ u429_disco_01/             板级：绑本板引脚
│  │  ├─ Inc/
│  │  └─ Src/
│  ├─ Components/                芯片级：与引脚无关
│  │  ├─ l3gd20/{inc,src}/
│  │  └─ ili9341/{inc,src}/
│  └─ Framework/                 工具层：日志、帧率、内存池、HardFault
│     ├─ Inc/
│     └─ Src/
│        └─ port/                LVGL / FatFS 的胶水代码
│
├─ docs/                         文档
├─ projects/                     未来的 P1 / P2 / P3 / P4
├─ assets/                       图片、字库、手册、原理图
├─ tools/                        脚本
└─ archive/                      归档（含 2026-11-01 的文档备份）
```

> **关键变化**：`BSP/`、`docs/`、`projects/` 现在和 `CMakeLists.txt` **同级**，不再是「工程套在仓库里」。所以 CMake 引用共享层是 `../BSP/...`（一级），不是 `../../BSP/...`（两级）。第 5 节已按新结构写。

### 2.1 为什么共享目录叫 `BSP/` 而不是 `shared/`

因为 **CubeMX / ST 官方就叫这个**。任何官方固件包里都能看到：

```
Drivers/BSP/
├─ STM32F429I-Discovery/       ← 板级：绑这块板的引脚
└─ Components/                  ← 芯片级：一个芯片一个文件夹
   ├─ l3gd20/inc/ src/
   └─ ili9341/inc/ src/
```

我们的 `BSP/` 和它**同构**，只是在仓库根被多工程共享。照抄这个名字，以后看 ST 文档不用重新建立心智模型。

### 2.2 `Components/` 下的文件不带 `drv_` 前缀

ST 惯例是 `l3gd20.c` 而不是 `drv_l3gd20.c`——文件夹名已经说明了它是驱动。

### 2.3 板级 vs 芯片级

以陀螺仪为例，同一个功能拆两层：

```
BSP/u429_disco_01/Src/bsp_gyro.c      ← 知道"CS 在 PC1、SPI 用 SPI5"
    │  提供回调：read_reg / write_reg / delay
    ▼
BSP/Components/l3gd20/src/l3gd20.c    ← 只知道"0x0F 是 WHO_AM_I"，不知道接在哪
```

**好处**：想把 L3GD20 换到另一块板，只重写 `bsp_gyro.c` 的三个回调，`l3gd20.c` 一个字不改；而且 `Components/` 里的代码可以在 PC 上单元测试（喂假回调）。

**口诀**：**提到引脚号 → 板级；只提寄存器 → `Components/`。**

---

## 3. 工程根目录内部

```
STM32F429/                          ← 也就是仓库根
├─ STM32F429.ioc                    ★ 必须提交
├─ .mxproject                       ★ 必须提交
├─ CMakeLists.txt                   ★ 要改，见第 5 节
├─ .vscode/                         ★ 提交（团队/换电脑要用）
├─ STM32F429XX_FLASH.ld             ★ 必须提交
├─ Core/                            ⛔ 不写代码
├─ Drivers/                         ⛔ 不改
├─ Middlewares/                     ⛔ 不改
├─ App/                             ★ 只在这里写业务
│  ├─ Inc/
│  │  ├─ app_main.h
│  │  └─ lv_conf.h                 （用 LVGL 时）
│  └─ Src/
│     └─ app_main.c
├─ BSP/                             共享层（与 CMakeLists 同级）
├─ docs/  projects/  assets/  tools/  archive/
└─ build/                           ✗ 不提交
```

### 3.1 必须提交的文件清单

| 文件 | 不提交的后果 |
|---|---|
| `*.ioc` | 工程源头没了，所有配置重新点一遍 |
| `.mxproject` | CubeMX 每次打开全量重扫，慢 |
| `CMakeLists.txt` / `CMakePresets.json` | include 路径、源文件列表全丢 |
| `*.ld` 链接脚本 | 改了堆栈/加了段，重来想不起改了啥 |
| `.vscode/*.json` | clangd 索引失效，跳转全废 |
| `App/` `BSP/` | 你的全部代码 |

**只有 `build/` 不提交。**

---

## 4. 建 `App/` 并接进编译（CMake）

### 4.1 建目录

```bash
cd D:/workbuddytemp/STM32F429DISCOVERY/MY_BOARD/STM32F429
mkdir -p App/Inc App/Src
```

### 4.2 写入口

`App/Inc/app_main.h`：

```c
#ifndef APP_MAIN_H
#define APP_MAIN_H

void app_main(void);

#endif
```

`App/Src/app_main.c`：

```c
#include "app_main.h"
#include "main.h"      /* 为了 HAL_Init 之后的 HAL_GetTick 等 */

void app_main(void)
{
    /* 所有业务从这里开始 */
    while (1)
    {
        HAL_GPIO_TogglePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin);
        HAL_Delay(500);
    }
}
```

> 用的是板载 LED 引脚宏，CubeMX 生成在 `main.h` 里。你的工程里 GPIO 已经配好了。

### 4.3 在 main.c 里调它

只改 `USER CODE` 段，**两处**：

```c
/* USER CODE BEGIN Includes */
#include "app_main.h"
/* USER CODE END Includes */
```

```c
  /* USER CODE BEGIN 2 */
  app_main();
  /* USER CODE END 2 */
```

> **注意**：你的工程开了 FreeRTOS，`osKernelStart()` 在 `USER CODE BEGIN 2` **之后**。如果 `app_main()` 里有 `while(1)`，`osKernelStart()` 永远不会执行。
>
> **二选一**：
> - **不用 RTOS**：保持上面这样（`while(1)` 在 `app_main` 里）
> - **用 RTOS**：`app_main()` 只做初始化就返回，任务创建放 `freertos.c` 的 `MX_FREERTOS_Init()`

---

## 5. 修改 CMakeLists.txt

打开 `CMakeLists.txt`（在工程根），找到四个空的用户区，按下面填。

### 5.1 加 `App/` 源文件

```cmake
# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_main.c
    # 以后每个新 .c 文件加一行
)
```

### 5.2 加 include 路径

```cmake
# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Inc
    # 共享层（BSP 与 CMakeLists 同级，所以只往上退一级）
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/u429_disco_01/Inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Components/l3gd20/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Components/ili9341/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Framework/Inc
)
```

### 5.3 加 `BSP/` 源文件

**方式 A：一个个列（推荐）**

```cmake
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/u429_disco_01/Src/bsp_clock.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/u429_disco_01/Src/bsp_sdram.c
    # 用到哪个加哪个
)
```

**方式 B：GLOB 自动收集**

```cmake
file(GLOB BSP_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/u429_disco_01/Src/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Components/*/src/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../BSP/Framework/Src/*.c
)
target_sources(${CMAKE_PROJECT_NAME} PRIVATE ${BSP_SOURCES})
```

> **推荐 A**。理由：GLOB 在新增 `.c` 后不会自动感知，必须重跑 `cmake --preset Debug`（**不是**只 `--build`）。如果忘了重跑，CMake 可能悄悄少编译一个文件，然后链接时报一堆 undefined reference，排查很烦。
>
> 方式 A 虽然要手动加行，但**漏了会立刻编译报错**，反而安全。

### 5.4 重新配置并编译

```bash
cd D:/workbuddytemp/STM32F429DISCOVERY/MY_BOARD/STM32F429
cmake --preset Debug        # 重新配置（改了 CMakeLists 必须跑这个）
cmake --build build/Debug   # 编译
```

> 在 VS Code 里：`Ctrl+Shift+P` → `CMake: Configure` → `CMake: Build`。
> 第一次配置要指定 kit（选 `GCC arm-none-eabi`）。

---

## 6. 判断规则

### 6.1 主规则

```
这个文件在 Core/ Drivers/STM32F4xx_HAL_Driver/ Middlewares/Third_Party/ 里吗？
│
├─ 是 → CubeMX 拥有。只能做两件事：
│        · 在 USER CODE BEGIN/END 之间写（极少量）
│        · 在 CubeMX 界面改配置后重新生成
│        ✗ 不要新建文件、不要改其他行
│
└─ 否 → 继续问：
        ├─ 只有本工程用？        → App/
        ├─ 多个工程都用？        → BSP/
        └─ 别人写的库？          → Middlewares/Third_Party/（只读）
```

### 6.2 决策表

| 这段代码 | 放哪 |
|---|---|
| 引脚初始化（SPI5 用 PF7/8/9，CS=PC1） | `BSP/u429_disco_01/Src/` |
| L3GD20 寄存器读写、量程换算 | `BSP/Components/l3gd20/src/` |
| `MX_SPI5_Init()` | **`Core/Src/spi.c`**（CubeMX 生成，只点界面） |
| 姿态解算（Mahony / 四元数） | `App/Src/attitude.c` |
| 3D 渲染 | `App/Src/render3d.c` |
| 日志、帧率测量 | `BSP/Framework/Src/` |
| HardFault 现场保存 | `BSP/Framework/Src/fault.c` |
| LVGL 的 `disp_flush` 回调 | `BSP/Framework/Src/port/` |
| `lv_conf.h` | **`App/Inc/`** |
| 图片 C 数组 | `App/Src/` |
| PNG 转换脚本 | `tools/` |

### 6.3 一条口诀

**提到引脚号 → 板级；只提寄存器 → `Components/`；纯算法 → `App/`；第三方库 → 只读。**
**CubeMX 生成目录，只点界面，不写代码。**

---

## 7. `lv_conf.h` 放哪（特殊）

LVGL 找 `lv_conf.h` 的方式：**按 include 路径顺序，第一个命中的生效**。

| 放法 | 评价 |
|---|---|
| `Middlewares/Third_Party/LVGL/lv_conf.h` | ❌ 等于改第三方库，升级即丢 |
| **`App/Inc/lv_conf.h`** | ✅ **推荐**。`App/` 完全不受 CubeMX 影响 |
| `Core/Inc/lv_conf.h` | ⚠️ 一般不删，但属"未承诺行为"，别赌 |

来源是库里的 `lv_conf_template.h`：复制 → 改名 → 改宏。

> `FreeRTOSConfig.h` 不一样，那是 **CubeMX 生成的**，改它要通过 CubeMX 的 FreeRTOS 界面。

---

## 8. 三个"以为可以、其实不行"

### 8.1 ❌ 在 `Core/Src` 新建业务文件

见 1.1。正确做法：`App/Src/xxx.c`。

### 8.2 ❌ 改第三方库

需要改行为怎么办？

| 需求 | 正确做法 |
|---|---|
| 改 LVGL 内存/色深 | 改 `App/Inc/lv_conf.h` |
| 改 FreeRTOS 堆大小 | 用 CubeMX 的 FreeRTOS 界面 |
| 库功能不够 | 在 `BSP/Framework/` 写包装函数 |
| 库有 bug | 打 `.patch` 放 `tools/patches/` |

### 8.3 ❌ 把 `BSP/` 复制进工程

复制 = 四份要同步维护，改一个 bug 改四遍。**一定要用 CMake 路径引用**（第 5 节）。

---

## 9. `.gitignore`

```gitignore
# 编译产物
build/
*.elf
*.hex
*.bin
*.map
*.o
*.d

# CubeMX 临时
mx.scratch

# 系统垃圾
.DS_Store
Thumbs.db
desktop.ini

# 中文副本
*副本*
* - 副本.*

# 但保留 .settings（STM32 扩展的 bundle 记录）
!.settings
```

> 注意 `!.settings` —— 你的工程里有 `.settings/`，里面是 STM32 扩展的 bundle 版本记录，**要提交**，不然换机器会重新下载工具链。

---

## 10. 验收

| 检查项 | 通过 |
|---|:---:|
| 能说出 CubeMX 会覆盖哪三个目录 | ☐ |
| `App/Src/app_main.c` 能编译进去（`CMakeLists.txt` 已加） | ☐ |
| `main.c` 的 `USER CODE` 段里只有一行 `app_main();` | ☐ |
| 回 CubeMX 改个引脚重新生成，`App/` 里文件一个没少 | ☐ |
| `App/` 里搜 `HAL_` 只在少数封装处出现 | ☐ |
| `BSP/Components/` 里搜 `stm32f4xx` = 0 结果 | ☐ |

**第 4 条最重要**：它是"分层真的扛住了 CubeMX 重生成"的唯一实证。**做之前先 `git commit`。**

# 00 · 仓库结构与工程分类（CubeMX 原生风格）

**本章解决你的什么问题**：你用 CubeMX 生成工程，那目录就该按 CubeMX 的规矩来。这一章讲清三件事：

1. CubeMX 到底"拥有"哪些目录（**你不能改**）和哪些是你的（**随便改**）
2. 四个项目共享 BSP 时，怎么在**不破坏 CubeMX 可重生成性**的前提下做
3. 哪个文件该放哪个文件夹的判断规则

---

## 1. 先记住 CubeMX 的唯一铁律

> **CubeMX 会在你每次点击 "GENERATE CODE" 时，重新生成或更新以下目录里的文件：**
> - `Core/Inc/`、`Core/Src/`
> - `Drivers/STM32F4xx_HAL_Driver/`
> - `Middlewares/Third_Party/…`（勾选的中间件）
>
> 因此：**你自己的代码，一行都不能放进这些目录。**

CubeMX 的官方立场非常明确（ST 社区原话）：

> *"Keep all of your own code out of any folders maintained by CubeMX."*

### 1.1 `USER CODE BEGIN / END` 保护的是"行"，不是"文件"

很多人以为在 `main.c` 里写了 `/* USER CODE BEGIN 2 */` 就安全了。**只对了一半。**

| 你的代码写在哪 | 重新生成后 | 结论 |
|---|---|---|
| `main.c` 的 `USER CODE BEGIN/END` 之间 | ✅ 保留 | 可以，但**只能放一行** `app_main();` |
| `main.c` 的 `USER CODE` 之外 | ❌ 覆盖 | 绝对不行 |
| 你自己新建的 `Core/Src/attitude.c` | ❌ **整个文件可能被删** | **绝对不行** |
| 你改了 `Core/Src/stm32f4xx_hal_msp.c` 的手写部分 | ❌ 覆盖 | 不行，用 CubeMX 重配 |
| `App/`、`Drivers/BSP/`（见下文） | ✅ 完全不受影响 | 正确做法 |

**这是新手最常踩的坑**：在 `Core/Src` 里新建文件，写了两周，某天改个引脚重新生成，文件没了，也没进 Git（如果没提交）——两周白干。

### 1.2 为什么"Advanced"结构更适合本项目

CubeMX 的 Project Manager → Project 页有一个选项：

**Application Structure: `Basic` / `Advanced`**

| 选项 | 生成结果 | 适合 |
|---|---|---|
| **Basic** | IDE 配置文件夹、`Inc/`、`Src/` 全在同一级 | 无中间件，或只有 1 个 |
| **Advanced**（推荐） | `Src/Inc` 收进 `Core/`，每个中间件独立成 `Middlewares/xxx/App` + `Middlewares/xxx/Target` | **多个中间件并存** |

**本项目必须选 Advanced**，因为：
- P2 要 **FreeRTOS + FatFS** 两个中间件
- P1/P2 要 **LVGL**（虽不是 CubeMX 中间件，但要和它们并列）
- P4 要 **CMSIS-DSP**

Basic 结构下多个中间件会全平铺在同一级，几个月后完全分不清哪个文件属于谁。

> ⚠️ **还有一个必勾的框**：Project Manager 里的 **"Generate Under Root"**。
> 不勾的话，生成的代码会跑到 CubeMX 安装目录下的某个工程名文件夹里，而不是你指定的路径。有人的原话是：*"I had to check 'Generate under root' checkbox... I did not, which wasted me 3 days."*
>
> 每次新建工程，检查这一下。

---

## 2. 仓库整体结构

**关键设计**：CubeMX 生成的东西（`Core/` `Drivers/` `Middlewares/`）是**每个工程各自一份**，共享代码（`BSP/` `Framework/`）放在最外层，用**链接文件夹**接进去。

```
STM32F429DISCOVERY/                      ← 仓库根（就是你现在这个目录）
│
├─ README.md                             ★ 仓库总入口
├─ progress.md                           进度记录
├─ .gitignore                            必须配（见第 7 节）
│
├─ docs/                                 【文档】人看的
│  ├─ 00-repo-layout.md                  ← 本章
│  ├─ 00-hardware.md                     板卡事实、引脚表
│  ├─ 01-env-setup.md                    G0 环境验证
│  ├─ 02-schedule.md                     工期表
│  ├─ projects/                          B0 / P1 / P2 / P3 / P4 各一篇
│  └─ appendix/                          A 物料 / B 资源 / C 风险 / D 术语
│
├─ projects/                             【工程】一个子目录 = 一个 CubeMX 工程
│  ├─ B0_base/                           ← 第一个：地基验证（CubeMX 生成）
│  ├─ P1_attitude/                       ← 四个项目，结构完全一致
│  ├─ P2_game/
│  ├─ P3_usb/
│  └─ P4_scope/
│
├─ BSP/                                  ★ 共享代码（CubeMX 不管它，见第 4 节）
│  ├─ <你的板名>/                        ← 板级驱动，仿照 CubeMX 官方 BSP 目录风格
│  │  ├─ Inc/
│  │  └─ Src/
│  ├─ Components/                        芯片级驱动（与引脚无关）
│  │  ├─ l3gd20/                         只认寄存器，不认引脚
│  │  └─ ili9341/
│  └─ Framework/                         日志、帧率、内存池、事件、HardFault
│     ├─ Inc/
│     └─ Src/
│
├─ Middlewares/Third_Party/              ★ 仓库级中间件（LVGL 放这里）
│  └─ LVGL/
│
├─ assets/                               【资料】只读素材
│  ├─ images/  fonts/  datasheets/  schematics/  models/
│
├─ tools/                                【脚本】img2c.py、上位机、flash.sh
└─ archive/                              【归档】不维护但不想删
```

### 2.1 为什么共享目录叫 `BSP/` 而不是 `shared/`

因为 **CubeMX / ST 官方就是这个叫法**，你以后看任何 ST 文档、任何别人分享的工程，都能对上号：

| ST 的叫法 | 出现位置 |
|---|---|
| `Drivers/BSP/STM32F429I-Discovery/` | 固件包里每块官方板都有这样一份 |
| `Drivers/BSP/Components/` | 芯片级驱动，一个芯片一个子文件夹 |
| `Middlewares/Third_Party/` | LVGL、FreeRTOS、FatFs 都在这 |

**照抄这个名字，等于免费继承了整条 ST 生态的命名约定。** 你写的 `BSP/` 和 CubeMX 生成的 `Drivers/BSP/` 是同构的，只是位置不同（一个在仓库根被多工程共享，一个在工程内被单工程用）。

> **`BSP/Components/` 里每个芯片一个子文件夹**（`l3gd20/`、`ili9341/`）。这个 `xxx/inc` + `xxx/src` 的双层结构也是 ST 的惯例，好处是加新芯片时不会和现有的头文件重名。

---

## 3. 单个工程内部结构（CubeMX 生成的原样）

`projects/` 下的每一个工程，**都是 CubeMX 用 Advanced 结构生成的标准布局**，不要自己做任何改名：

```
projects/P1_attitude/
│
├─ P1_attitude.ioc                       ★ CubeMX 配置文件，工程的唯一源头，必须提交
├─ .mxproject                            CubeMX 内部缓存，**也提交**（不然每次重开都重新扫描）
├─ .project / .cproject                  CubeIDE 工程文件（Keil 是 .uvprojx）
├─ README.md                             这个项目：做什么、怎么编译、当前状态
├─ STM32F429ZITX_FLASH.ld                链接脚本（CubeIDE 生成，要改堆栈/段时动这里）
├─ STM32F429ZITX_RAM.ld                  调试用，一般不碰
│
├─ Core/                                 ┐
│  ├─ Inc/                               │
│  │  ├─ main.h                          │
│  │  ├─ stm32f4xx_hal_conf.h            │ CubeMX 拥有
│  │  ├─ stm32f4xx_it.h                  │ **不要放自己的代码**
│  │  └─ FreeRTOSConfig.h                │ （开了 RTOS 才有）
│  ├─ Src/                               │
│  │  ├─ main.c                           │
│  │  ├─ stm32f4xx_it.c                   │
│  │  ├─ stm32f4xx_hal_msp.c              │
│  │  ├─ system_stm32f4xx.c               │
│  │  ├─ syscalls.c / sysmem.c            │
│  │  └─ freertos.c                       │
│  └─ Startup/                            │
│     └─ startup_stm32f429zitx.s          │
│                                         ┘
├─ Drivers/                              ┐
│  ├─ CMSIS/                             │
│  │  ├─ Device/ST/STM32F4xx/            │ ST 提供
│  │  ├─ Include/                        │ **不要改**
│  │  └─ DSP/                            │ （如果要用 CMSIS-DSP）
│  ├─ STM32F4xx_HAL_Driver/              │
│  │  ├─ Inc/                            │
│  │  └─ Src/                            │
│  └─ BSP/                               ← ★ 这里是 CubeMX 官方 BSP 位置
│     └─ (链接到仓库根 BSP/，见第 4 节)      （链接进来，不是复制）
│                                         ┘
├─ Middlewares/                          ┐
│  └─ Third_Party/                       │ CubeMX 拥有
│     ├─ FreeRTOS/                       │
│     ├─ FatFs/                          │
│     └─ LVGL/                           ← 链接到仓库根 Middlewares/Third_Party/LVGL/
│                                         ┘
├─ App/                                  ★ 你的业务代码，唯一该写功能的地方
│  ├─ Inc/
│  │  ├─ app_main.h
│  │  ├─ app_config.h
│  │  └─ lv_conf.h                       （用 LVGL 时从模板复制改名，见 6.2）
│  └─ Src/
│     ├─ app_main.c                      入口：初始化模块、创建任务
│     ├─ attitude.c                      姿态解算
│     ├─ render3d.c                      3D 渲染
│     └─ task_sensor.c                   采集任务
│
└─ build/ 或 Debug/                      ★ 编译产物，不提交
```

### 3.1 三个结构细节，容易被忽略

**① `App/` 和 `Core/` 平级，但只有它归你**

CubeMX 完全不知道 `App/` 存在（除非你在 `.ioc` 里手动加了），所以**永远不会碰它**。这是最干净的位置。

**② 为什么 `Drivers/BSP/` 是"链接"而不是"复制"**

`Drivers/BSP/` 是 CubeMX 官方规定的板级驱动位置。但让它放副本，就变成四份要同步维护的代码。

做法（CubeIDE）：右键工程 → New → Folder → Advanced → **"Link to alternate location"**，指向 `../../BSP`。生成的 `.project` 里会有一条 `<link>` 记录，**提交后别人 clone 下来也是链接状态**。

**③ `Middlewares/Third_Party/LVGL/` 同理**

LVGL 有 15MB，四个工程各存一份 = 60MB。链接一次，四个工程共用。FreeRTOS / FatFs 因为要按工程改配置，**建议每个工程由 CubeMX 自己生成一份**（它们小，且 `FreeRTOSConfig.h` 每个工程可能不同）。

| 中间件 | 谁管 | 为什么 |
|---|---|---|
| FreeRTOS | **CubeMX 生成**（每工程一份） | 配置项按工程不同，且 CubeMX 能自动配好钩子 |
| FatFs | **CubeMX 生成** | 同上，`ffconf.h` 按工程改 |
| LVGL | **仓库级链接**（共用一份） | 15MB，配置只有 `lv_conf.h`，没必要四份 |
| CMSIS-DSP | **仓库级链接**（共用一份） | 纯算法库，无配置 |

---

## 4. 共享代码怎么接进工程（最关键的一节）

**绝对不要**把 `BSP/` 复制到每个工程里——那就成了四份要同步维护的代码，改一个 bug 要改四遍。

### 4.1 目标状态

```
projects/P1_attitude/
├─ App/                        ← 工程私有业务代码
├─ Drivers/
│  ├─ STM32F4xx_HAL_Driver/    ← CubeMX 生成
│  └─ BSP  ⟶ (链接) ⟶ 仓库根 BSP/
└─ Middlewares/Third_Party/
   └─ LVGL  ⟶ (链接) ⟶ 仓库根 Middlewares/Third_Party/LVGL/
```

**编译时表现为"这些文件本来就在工程里"，实际只有一份源码。**

### 4.2 CubeIDE 操作：链接文件夹

对每个要共享的目录做一次：

1. 工程上右键 → **New → Folder**
2. 输入文件夹名（例如 `BSP`），选中父级 `Drivers`
3. 点 **Advanced → Link to alternate location (Linked Folder)**
4. **Browse** 到 `../../BSP`
5. Finish

IDE 会在工程树里显示一个带小箭头的文件夹图标，表示"这是链接"。

**之后回到 CubeMX 重新生成代码，这个链接不会丢**（因为 `.project` 是 IDE 文件，CubeMX 只在勾了 "Generate Under Root" 且结构变化时才重写它）。

> **如果链接被 CubeMX 冲掉了**（偶发，通常在切 Basic/Advanced 结构时）：在 CubeIDE 的 Project Explorer 里重新做一次链接即可，源码不会丢。所以 **`.project` / `.cproject` 也要提交**，出问题可以从 Git 恢复。

### 4.3 Include 路径

链接文件夹让 **源文件** 参与编译，但编译器还要能 **找到头文件**。加 include 路径：

**CubeIDE**：
Project → Properties → C/C++ Build → Settings → Tool Settings → **MCU/MPU GCC Compiler → Include paths**，添加：

```
../Drivers/BSP/<板名>/Inc
../Drivers/BSP/Components/l3gd20/inc
../Drivers/BSP/Components/ili9341/inc
../Drivers/BSP/Framework/Inc
../Middlewares/Third_Party/LVGL
```

> 注意：用**相对路径**（相对工程目录），不要用 `${workspace_loc:...}` 绝对路径。绝对路径换电脑就废了。

**Keil MDK**：
Options for Target → C/C++ → **Include Paths**，添加同样的路径；
然后在 Project 窗口右键 Group → **Add Existing Files to Group**，选 `Drivers/BSP/...` 下的 `.c` 文件（Keil 不支持链接文件夹，只能加文件引用）。

### 4.4 CubeMX 能帮你记 include 路径吗？

**不能。** 实际查过：Project Manager 的三个页面里都没有"跨工程 include"或"附加源目录"的输入框。

CubeMX 只负责它自己生成的东西之间的依赖关系（`Core` ↔ `Drivers` ↔ `Middlewares`），**它不知道 `App/` 和 `BSP/` 存在**。

**结论**：每建一个新工程，配 include 是**必做的手工一步**。5 分钟的事，别指望自动化。

**但可以减负**——两个办法：

| 办法 | 效果 |
|---|---|
| 在项目 `README.md` 里写"复现步骤"，把 5 条 include 路径原样贴进去 | 换电脑/重建时复制粘贴，不用回忆 |
| 用 `.cproject` 的构建变量：加一个 `BSP_DIR = ../Drivers/BSP`，所有 include 写成 `${BSP_DIR}/...` | 以后 `BSP/` 内部结构变了，只改一处 |

第二种更好，但要在 CubeIDE 里手动建变量（Project → Properties → C/C++ Build → **Build Variables** → Add），属于"进阶优化"。第一周先用第一种，等到你觉得复制粘贴烦了再上第二种。

---

## 5. 判断规则：这个文件该放哪？

### 5.1 主规则：看 CubeMX 会不会覆盖

```
这个文件在 Cube/Drivers/STM32F4xx_HAL_Driver/Middlewares/Third_Party 里吗？
│
├─ 是 → 是 CubeMX 管的。你能做的只有两件事：
│        · 在 USER CODE BEGIN/END 之间写（极少量）
│        · 在 CubeMX 界面里改配置，然后重新生成
│        ✗ 不要新建文件、不要改其他行
│
└─ 否 → 继续问：
        │
        ├─ 只有本工程用？          → App/
        ├─ 多个工程都用？          → BSP/ 或 Middlewares/Third_Party/
        └─ 是别人写的库？          → Middlewares/Third_Party/（只读）
```

### 5.2 决策表

| 这段代码 | 放哪 | 判断依据 |
|---|---|---|
| 引脚初始化（SPI5 用 PF7/PF8/PF9，CS=PC1） | `BSP/<板名>/Src/` | 提到具体引脚 |
| L3GD20 的寄存器读写、量程换算 | `BSP/Components/l3gd20/src/` | 只提寄存器地址，与引脚无关 |
| `MX_SPI5_Init()` 外设初始化 | **`Core/Src/main.c`** | 由 CubeMX 生成，你只点界面 |
| 姿态解算（Mahony / 四元数） | `App/Src/attitude.c` | 纯算法，只有本工程用 |
| 3D 模型渲染 | `App/Src/render3d.c` | 只有 P1 用 |
| 日志 `LOG_ERR()`、帧率 `fps_probe` | `BSP/Framework/Src/` | 四个工程都用 |
| HardFault 现场保存 | `BSP/Framework/Src/fault.c` | 四个工程都用 |
| LVGL 的 `disp_flush` 回调 | `BSP/Framework/Src/`（`port/` 子目录） | 胶水代码，多工程复用 |
| `lv_conf.h` | **`App/Inc/`**（从库模板复制改名） | 见 6.2，配置按工程不同 |
| 你自己的图片 C 数组 | `App/Src/` | 只有本工程用（P1 的图 P2 不用） |
| PNG 转换脚本 | `tools/img2c.py` | 不是固件代码 |

### 5.3 一条口诀

**提到引脚号 → `BSP/` 板级；只提寄存器 → `BSP/Components/`；纯算法 → `App/`；第三方库 → 只读。**
**凡是 CubeMX 生成目录，只点界面，不写代码。**

---

## 6. 常见"以为可以、其实不行"的做法

### 6.1 ❌ 在 `Core/Src` 下新建业务文件

```
Core/Src/attitude.c     ← 你新建的
```

**后果**：CubeMX 重新生成时，`Core/Src` 下不是它认识的文件会被清掉（取决于 Code Generator 的选项，默认"Keep User Code"只保护它自己生成的文件里的 USER CODE 段）。有人丢了整整一周的代码。

**正确**：`App/Src/attitude.c`，然后在 `Core/Src/main.c` 的 `USER CODE BEGIN Includes` 里 `#include "app_main.h"`。

### 6.2 ⚠️ `lv_conf.h` 放哪（这个有点特殊）

LVGL 找 `lv_conf.h` 的顺序是：**编译器 include 路径里第一个命中的生效**。

| 放法 | 评价 |
|---|---|
| `Middlewares/Third_Party/LVGL/lv_conf.h` | ❌ 等于改第三方库，升级即丢 |
| **`projects/Px_xxx/App/Inc/lv_conf.h`** | ✅ **推荐**。`App/` 是 100% 安全的区域（CubeMX 完全不知道它存在），只需把 `App/Inc` 加进 include 路径 |
| `projects/Px_xxx/Core/Inc/lv_conf.h` | ⚠️ 一般不删，但属于"没被明确承诺的行为"，别赌 |
| 工程根目录 | ✅ 也行，只需把工程根加进 include 路径 |

**推荐 `App/Inc/`。** 来源是库里的 `lv_conf_template.h`：复制 → 改名 → 改宏。

**`FreeRTOSConfig.h` 不一样**：那是 **CubeMX 生成的**（开了 RTOS 就在 `Core/Inc/`），改它要通过 CubeMX 的 FreeRTOS 界面，不要手改。

### 6.3 ❌ 改 `Drivers/` 或 `Middlewares/Third_Party/` 里的库代码

改完之后：升级库版本时你的修改全部丢失，且没人记得改过什么。

需要改行为怎么办？

| 需求 | 正确做法 |
|---|---|
| 改 LVGL 内存大小 / 颜色深度 | 改 `lv_conf.h`（放 `App/Inc/`） |
| 改 FreeRTOS 堆大小 | 用 CubeMX 的 FreeRTOS 界面改（它生成 `FreeRTOSConfig.h`） |
| 库功能不够 | 在 `BSP/Framework/` 里写包装函数 |
| 库有 bug 必须修 | 打个 `.patch` 放 `tools/patches/`，并在 `docs/` 记一笔 |

### 6.4 ❌ 提交 `.ioc` 却忘了它旁边的东西

必须提交的（少一个都会让"换电脑重建"变成地狱）：

| 文件 | 不提交的后果 |
|---|---|
| `.ioc` | 工程的源头没了，所有配置要重新点一遍 |
| `.mxproject` | CubeMX 每次打开都全量重扫，慢且行为可能不一致 |
| `.project` / `.cproject` | include 路径、链接文件夹、优化等级全丢 |
| `*.ld` 链接脚本 | 改了堆栈大小 / 加了段，重来一遍想不起来改了啥 |
| `App/Inc/lv_conf.h` 等手工加的配置 | 界面直接编译不过 |

**只有 `build/` `Debug/` `Objects/` `Listings/` 不提交。**

---

## 7. `.gitignore`

CubeMX 生成的工程会产生大量编译产物。用这份：

```gitignore
# ===== 编译产物 =====
build/
Debug/
Release/
Objects/
Listings/
*.o
*.d
*.elf
*.hex
*.bin
*.map
*.list
*.su
*.dmp
*.axf
*.crf
*.dep
*.htm

# ===== IDE 本地设置（但要保留工程文件） =====
.settings/
.metadata/
.launch
*.launch
RemoteSystemsTempFiles/
*.uvguix.*
*.uvoptx
*.scvd

# ===== 系统垃圾 =====
.DS_Store
Thumbs.db
desktop.ini

# ===== 大文件 =====
*.zip
*.rar
*.7z
*.pdf
!docs/**/*.pdf
!assets/datasheets/*.pdf

# ===== 中文副本（Windows 复制产物）=====
*副本*
* - 副本.*
```

> **最后两行别删**。Windows 上复制文件会生成 `attitude - 副本.c`，这种东西一旦提交，半年后你分不清哪份是真的。

> **`*.uvoptx` 为什么忽略、`.uvprojx` 为什么不忽略**：`.uvprojx`（Keil 工程）是配置，要提交；`.uvoptx`（用户窗口布局、断点等）是个人偏好，不提交。

---

## 8. 目录什么时候建

**不要一次建完所有空目录。** Git 不跟踪空目录，未使用的目录只会让你困惑。

| 时点 | 建什么 | 怎么建 |
|---|---|---|
| **现在** | `docs/`（已有） | — |
| **G0 通过后** | `projects/B0_base/` | **CubeMX 生成**（Advanced + Generate Under Root） |
| **B0.1** | `BSP/<板名>/`、`BSP/Components/`、`BSP/Framework/` | 手建，然后链接进 `B0_base/Drivers/BSP/` |
| **B0.7** | `Middlewares/Third_Party/LVGL/` | 从 GitHub 下载，链接进工程 |
| **P1 开始** | `projects/P1_attitude/` | CubeMX 新建（**不要从 B0 复制**，见 8.1） |
| **P1 需要图片** | `assets/images/`、`tools/img2c.py` | — |
| **P4 开始前** | `assets/datasheets/` | — |
| **任何时候** | `archive/` | 第一次想删代码时 |

### 8.1 ⚠️ 新项目用 CubeMX 新建，不要 `cp -r` 复制旧工程

这是个反直觉但很重要的结论。

| 做法 | 结果 |
|---|---|
| `cp -r B0_base P1_attitude` | 工程名、`.ioc` 名字、**生成的宏定义 `B0_BASE`**、链接脚本名、`Core/Src/main.c` 里所有 `B0_BASE_` 前缀全要手工改；漏一个就编译错误。**见过改两小时还没改完的** |
| **CubeMX 新建工程** | 从零生成，名字全对。然后**只做 3 件事**：链接 `BSP/`、加 include 路径、建 `App/` |

**推荐流程（新建一个项目，10 分钟）**：

1. CubeMX → New Project → 选 `STM32F429ZITX`
2. **Project Manager → Project**：
   - Project Name：`P1_attitude`
   - Project Location：`…/STM32F429DISCOVERY/projects`
   - **Application Structure：`Advanced`**
   - Toolchain：`STM32CubeIDE`
   - ✅ **勾上 "Generate Under Root"**
3. 配时钟树到 180MHz，配本工程要用的外设
4. **Code Generator** 页：✅ "Keep User Code when re-generating"、✅ "Generate peripheral initialization as a pair of .c/.h files per peripheral"（这个能让 `main.c` 干净很多）
5. 点 **GENERATE CODE**
6. 在 IDE 里链接 `BSP/`，加 include 路径（第 4 节）
7. 建 `App/Inc`、`App/Src`，写 `app_main()`；在 `main.c` 的 `USER CODE BEGIN 2` 加一行调用
8. 编译 → 烧录 → 点灯 → **commit**

**第 4 步那个"pair of .c/.h files"选项值得单独说**：勾上后每个外设生成独立的 `spi.c` / `spi.h`，`main.c` 里的 `MX_SPI5_Init()` 调用还是在那里，但函数体搬走了。好处是 `main.c` 不会变成 800 行的垃圾场。

---

## 9. 与 34 周路线的对应

| 周次 | 该有的目录 | 不该有的 |
|---|---|---|
| W1（G0） | `docs/`、`projects/B0_base/`（CubeMX 空工程） | 任何业务代码 |
| W2–W5（B0-min） | `BSP/<板名>/`、`BSP/Components/`、`BSP/Framework/` | P1~P4 目录 |
| W6–W8（B0-full + P1 前段） | `Middlewares/Third_Party/LVGL/`、`projects/P1_attitude/` | P2 及以后 |
| W9–W13（P1 主体） | `assets/images/`、`assets/fonts/` | — |
| W17+（P2） | `projects/P2_game/`（CubeMX 新建，开 FreeRTOS + FatFs） | — |
| W27+（P3） | `projects/P3_usb/`（CubeMX 新建，开 USB_DEVICE） | — |
| W34+（P4） | `projects/P4_scope/` | — |

**提前建 P2/P3/P4 的空目录，你会产生"我已经开始了"的错觉。** 等真到那一步再建。

---

## 10. 本章验收

| 检查项 | 通过 |
|---|:---:|
| 能说出 CubeMX 会覆盖哪三个目录 | ☐ |
| `projects/B0_base/` 里看到 `Core/Inc`、`Core/Src`、`Core/Startup`、`Drivers/`、`Middlewares/` | ☐ |
| `.ioc`、`.mxproject`、`.project`、`.cproject`、`*.ld` **全部在 Git 里** | ☐ |
| `git status` 里看不到 `build/` 和 `Debug/` | ☐ |
| `Drivers/BSP` 在工程树里显示为**链接图标**（不是普通文件夹） | ☐ |
| 在 CubeMX 里改一个引脚 → 重新生成 → `App/` 里的文件**一个都没少** | ☐ |
| `App/` 里搜 `HAL_` 结果只出现在 `app_main.c` 的注释里（或 0 结果） | ☐ |
| `BSP/Components/l3gd20/` 里搜 `stm32f4xx` = 0 结果 | ☐ |
| 用 CubeMX 新建一个空工程能在 10 分钟内点灯 | ☐ |

**第 6 项是最重要的一条**：它是"你的分层是否真的扛住了 CubeMX 重生成"的**唯一实证**。第一次重生成前，先 `git commit`，出问题能回滚。

---

## 附：一页速查

```
┌─────────────────────────────────────────────────────────┐
│  CubeMX 拥有（只点界面，不写代码）                          │
│    Core/Inc   Core/Src   Core/Startup                    │
│    Drivers/CMSIS   Drivers/STM32F4xx_HAL_Driver          │
│    Middlewares/Third_Party/{FreeRTOS,FatFs}（选了的）      │
├─────────────────────────────────────────────────────────┤
│  你的（随便改）                                           │
│    App/          纯业务、算法（本工程私有）                 │
│    BSP/          共享能力（跨工程）                        │
│    tools/  docs/  assets/  archive/                      │
├─────────────────────────────────────────────────────────┤
│  别人的（只读）                                           │
│    Middlewares/Third_Party/LVGL   Drivers/CMSIS/DSP      │
└─────────────────────────────────────────────────────────┘

写功能        → App/Src/
绑引脚        → BSP/<板名>/Src/
写芯片驱动    → BSP/Components/<chip>/src/
通用工具      → BSP/Framework/Src/
对接 LVGL     → BSP/Framework/Src/port/
第三方库      → Middlewares/Third_Party/ 或 Drivers/CMSIS/DSP（只读）
图片字体手册  → assets/
辅助脚本      → tools/
不想删的旧码  → archive/
```

**一句话记忆**：
**CubeMX 的地盘只点界面；`App` 写业务；`BSP` 写能力；第三方库只读；`archive` 不删。**

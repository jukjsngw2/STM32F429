# Middlewares · 仓库级中间件

**这个目录只放"共用一份就够、且体积大"的第三方中间件。**

大部分中间件**不该放这里**——它们由 CubeMX 在每个工程里各自生成一份（见下面的表）。

---

## 谁从哪里来：一张表说清

| 中间件 | 谁管 | 位置 | 为什么 |
|---|---|---|---|
| **FreeRTOS** | **CubeMX 生成**（每工程一份） | `projects/Px_xxx/Middlewares/Third_Party/FreeRTOS/` | 配置项（堆大小、优先级数）可能按工程不同；CubeMX 能自动配好钩子、`SysTick` 对接 |
| **FatFs** | **CubeMX 生成** | `projects/Px_xxx/Middlewares/Third_Party/FatFs/` | 同上，`ffconf.h` 按工程改 |
| **USB_DEVICE** | **CubeMX 生成** | `projects/Px_xxx/Middlewares/ST/STM32_USB_Device_Library/` | CubeMX 按你选的 class 生成描述符 |
| **LVGL** | **仓库级**（本目录） | `Middlewares/Third_Party/LVGL/` | 15MB，四个工程各存一份 = 60MB；配置只有一个 `lv_conf.h` |
| **CMSIS-DSP** | **仓库级**（但放工程里更省事） | `projects/Px_xxx/Drivers/CMSIS/DSP/` | CubeMX 能勾"Copy only necessary library files"，只拷用到的，约 2MB。**建议每工程一份** |

**判断标准**：

```
这个中间件体积大吗？配置按工程不同吗？
│
├─ 大 + 配置相同   → 放本目录，工程里链接         （LVGL）
├─ 小 + 配置按工程 → CubeMX 生成，每工程一份      （FreeRTOS / FatFs / USB）
└─ CubeMX 能裁剪   → CubeMX 生成                  （CMSIS-DSP）
```

---

## 结构

```
Middlewares/
└─ Third_Party/
   └─ LVGL/                      ★ 从 GitHub releases 解压进来
      ├─ lvgl/                   源码树
      ├─ examples/
      ├─ demos/
      └─ COPYING                 许可证，别删
```

> **注意多一层 `lvgl/`**：GitHub 的 release 包解压后就是 `lvgl-master/lvgl/...`，把外层改名成 `LVGL` 即可。这样工程里 include 路径写 `../Middlewares/Third_Party/LVGL` 就能 `#include "lvgl/lvgl.h"`——和 CubeMX 中间件的 include 风格一致。

---

## 版本锁定（升级前必看）

| 库 | 版本 | 放进来日期 | 备注 |
|---|---|---|---|
| LVGL | | | v8.3 LTS 或 v9.x，**只选一个** |

> **v8 和 v9 的 API 完全不兼容**：v8 用 `lv_disp_drv_t` / `lv_disp_flush_ready()`，v9 用 `lv_display_set_flush_cb()` / `lv_display_flush_ready()`。你的 `lv_port_disp.c` 里写的是哪一套，就决定了能用哪个版本。**一旦选定，四个项目都别混用。**

---

## 为什么不能改这里的代码

改完之后：
1. 下次升级库版本，你的修改**全部丢失**
2. 没人记得改过哪里
3. 和别人（或 AI）讨论时，你手上的代码和别人不一样，答案全是错的

---

## 需要改行为怎么办

| 需求 | 正确做法 |
|---|---|
| 改 LVGL 内存大小、颜色深度、功能开关 | 把 `lv_conf.h` 放 **`projects/Px_xxx/App/Inc/`**，不要放库目录。LVGL 会优先找 include 路径里先命中的那个 |
| 改 FreeRTOS 堆大小、优先级数量 | 用 CubeMX 的 FreeRTOS 界面改，它生成 `Core/Inc/FreeRTOSConfig.h` |
| 改 FatFS 扇区大小、长文件名 | 用 CubeMX 的 FatFs 界面改 |
| 库功能不够用 | 在 `BSP/Framework/Src/port/` 里写包装函数 |
| 库有 bug 不修跑不了 | 打 `.patch` 放 `tools/patches/`，并在 `docs/` 记一笔 |

### `lv_conf.h` 放哪（这个有点绕）

LVGL 找 `lv_conf.h` 的方式：**按编译器 include 路径顺序，第一个命中的生效**。

| 放法 | 评价 |
|---|---|
| `Middlewares/Third_Party/LVGL/lv_conf.h` | ❌ 等于改第三方库，升级即丢 |
| **`projects/Px_xxx/App/Inc/lv_conf.h`** | ✅ **推荐**。`App/` 是 100% 安全的区域，且只需把 `App/Inc` 加进 include 路径 |
| `Core/Inc/lv_conf.h` | ⚠️ 一般不会被删（CubeMX 按文件名清单删它自己生成过的），但属于"没被承诺的行为"。保守起见别放这儿 |

来源是库里的 `lv_conf_template.h`：复制 → 改名 → 改宏。

---

## 提交 Git 的注意事项

LVGL 约 15MB。两种情况：

| 方案 | 做法 | 适合 |
|---|---|---|
| **直接提交** | 简单，clone 下来就能编译 | 个人项目，不在意仓库体积 ✅ **推荐** |
| **用 submodule** | `git submodule add`，仓库轻 | 团队协作、需要跟上游同步 |

个人学习项目**直接提交**。省事，不会出现"submodule 拉不下来"的经典问题。

> 如果觉得 15MB 太大，LVGL 官方支持**只保留用到的模块**：删掉 `demos/`、`examples/`、不用的 `src/extra/`（比如不用图表就删 `src/extra/chart`）。能压到 3MB 左右。删之前先在 `docs/` 记你删了什么。

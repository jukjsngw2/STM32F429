# Git 使用手册（四个项目通用）

> 这份手册只讲**本项目真正会用到的命令**，不讲 Git 的通用理论。
>
> 适用对象：已经装好 Git，但不确定在「CubeMX 生成代码 + CMake 构建 + 四个递进项目」这个场景下该怎么用。

---

## 0. 先理解一个前提：这个仓库里有两类文件

这是 Git 用法在这类工程里最反直觉的地方。仓库里的文件分两类，**提交方式和心理预期完全不同**：

| | 谁写的 | 改了要不要提交 | 提交信息怎么写 |
|---|---|---|---|
| **A 类：CubeMX 生成** | CubeMX 点界面生成 | **要提交**（但你不该手工改它） | 「重新生成：改了 SPI5 分频」 |
| **B 类：你自己写的** | 你 | **要提交**（这是真正的成果） | 「实现：L3GD20 读 WHO_AM_I 返回 0xD4」 |

A 类包括：`Core/Inc`、`Core/Src`、`Drivers/`、`Middlewares/Third_Party/`、`cmake/`、`*.ld`
B 类包括：`App/`、`BSP/`、`docs/`、`*.ioc`（这个是 A 类源头但算 A 类）

**为什么 A 类也要提交**：`.ioc` 提交了，理论上能重新生成。但 CubeMX 版本不同、勾选项不同，重新生成的结果可能和现在不一样。**提交生成代码 = 存档一份「确定能编译的现场」**，将来出问题可以立刻退回。

**`.gitignore` 已经处理好了这件事**：`build/` 被挡住（72MB 编译产物不进仓库），`Core/`、`Drivers/`、`Middlewares/` 会被完整提交。实测 init 后是 **255 个文件**，全是必要的。

---

## 1. 一次性初始化（只做一次）

### 1.1 确认身份

```bash
git config --global user.name "你的名字"
git config --global user.email "你的邮箱"
```

Windows 上还要处理换行符，**这一步不做会在每个文件上都报「全部改了」**：

```bash
git config --global core.autocrlf true
```

> `true` 的含义：检出时 LF→CRLF，提交时 CRLF→LF。仓库里永远存 LF，本地永远 CRLF。Windows + VS Code + Keil/CubeMX 混合环境这是唯一省心的设置。

### 1.1b 让中文文件名正常显示

本仓库里有中文文件名（`README-仓库级中间件.md`、`archive/.../MY_BOARD-配置核查.md`）。Git 默认会把它们转义成八进制乱码，`git status` 和 `git ls-files` 里全是 `\344\273\223` 这种鬼东西。

```bash
git config core.quotepath false     # 只对本仓库生效
```

设完再跑一次 `git ls-files`，中文就正常显示了。**已为当前仓库设置好**，换电脑要重设。

> 这条只影响**显示**，不影响文件名本身。不加也只是看着难受，功能没问题。

### 1.2 建仓库

```bash
cd D:/workbuddytemp/STM32F429DISCOVERY/MY_BOARD/STM32F429
git init
git add -A
git commit -m "初始提交：B0 工程 + 五篇主文档 + BSP 骨架"
```

### 1.3 验证提交范围对不对（**必须做**）

```bash
git ls-files | wc -l              # 应该是 255 左右，不是几千
git ls-files | grep build/ | head # 应该没有任何输出
git count-objects -vH             # size-pack 应该是几 MB，不是几十 MB
```

如果 `git ls-files | grep build/` 有输出，说明 `.gitignore` 没生效——停下来查，别继续提交。

---

## 2. 日常三连（90% 的时间都在用这三条）

```bash
git status              # 我改了什么？
git add -A              # 全加进来（本项目推荐，见 2.1）
git commit -m "说明"    # 存档
```

### 2.1 为什么不推荐 `git add <具体文件>`

网上教程常说要精确 `add`。但这**类工程不适合**，因为一次 CubeMX 重新生成会同时改动十几个文件（`main.c`、`spi.c`、`gpio.c`、`stm32f4xx_hal_msp.c`……）。一个个 add 会漏，漏了就出现「提交了 `spi.c` 但没提交 `spi.h`」这种半截状态，编译直接挂。

`git add -A` 一次全收，配合 `.gitignore` 已经很安全。

### 2.2 `git status` 输出怎么读

```
        modified:   Core/Src/spi.c     ← 改过，未暂存
        new file:   App/Src/app_gyro.c                     ← 新文件
        deleted:    BSP/Src/bsp_old.c                      ← 删掉了
        modified:   docs/00-hardware.md
```

三种状态对应三个动作：改过的和新增的都要 `add`，删掉的 `git add -A` 也会一起处理（它负责记录删除）。

### 2.3 提交信息怎么写

按「A 类 / B 类」分开写，一眼能看出这次提交是什么性质：

```bash
# B 类：自己的代码 —— 说清"做了什么功能"
git commit -m "实现：L3GD20 读 WHO_AM_I，实测返回 0xD4"

# A 类：CubeMX 生成 —— 说清"点了什么界面"
git commit -m "重新生成：SPI5 预分频改为 4，SCK 降到 5.25MHz"

# 文档
git commit -m "文档：补充 LTDC 271Hz 问题的三种改法"

# 里程碑（Gate 通过）—— 这个后面要用 tag
git commit -m "Gate G1 通过：SDRAM 带宽实测 168MB/s，点灯 + 串口 + 陀螺仪全部就绪"
```

---

## 3. 分项目开发：分支怎么管

四个项目（B0 → P1 → P2 → P3 → P4）是**递进**关系，后一个依赖前一个的 `BSP/`。所以分支策略不该是「四个平行分支」，那会积累大量冲突。

### 3.1 推荐：主干 + 短期特性分支

```
main  ──●──●──●──●──●──●──●──●──●──●──  （永远可编译、可烧录）
         \       /     \       /
          ●──●──●       ●──●──●          feature/B0-sdram, feature/P1-spi-probe
         （做完就合并，删掉）
```

```bash
# 开一个新任务
git switch -c feature/B0-sdram-setup

# 干活……（多次提交）
git add -A && git commit -m "实现：FMC SDRAM 初始化，读 ID 返回 0x0024"

# 做完了，回主干合并
git switch main
git merge feature/B0-sdram-setup

# 验证真的能编译后再删分支（别急着删）
git branch -d feature/B0-sdram-setup
```

**分支命名就用项目号打头**：`feature/B0-sdram`、`feature/P1-fusion`、`feature/P2-lvgl`、`feature/P3-usb-audio`、`feature/P4-fft`。半年后看名字就知道是哪段。

### 3.2 什么时候用分支，什么时候直接提交 main

| 情况 | 做法 |
|---|---|
| 改文档、改注释、小 bug | **直接提 main** |
| 加一个完整功能（如整个 SDRAM 初始化） | **开分支** |
| 要重配 CubeMX 且不确定能不能成 | **开分支**（这条最重要） |
| 试一个没把握的方案（比如改 LTDC 时钟） | **开分支**，失败了直接扔 |

**为什么「重配 CubeMX」一定要开分支**：CubeMX 生成是不可逆的——重新生成后如果编译挂了，你没法「撤销」，因为改动的文件太多，`git checkout` 一个个点太容易漏。开分支后一句 `git switch main` 就全恢复了。

### 3.3 分支出错了怎么救

```bash
# 方案 A：丢了工作区改动，回到上次提交（改动全部丢弃，谨慎）
git restore .

# 方案 B：只是想撤回分支，主干没被污染，直接扔
git switch main
git branch -D feature/搞砸的那个          # -D 强制删，连合并记录都不要

# 方案 C：已经合并进 main 了，要回退
git log --oneline                        # 先找到回退到哪个 commit
git reset --hard <commit号>              # ⚠️ 危险，会丢工作区
```

> `git reset --hard` 是唯一真正危险的一条。**在按回车之前先跑 `git stash`**，至少留个后路。

---

## 4. 里程碑：用 tag 标记每个 Gate

路线图有 10 个 Gate（G0/G1/P1-MVP/…），这些是**你以后会反复回来对照的坐标**。用 tag 标记，比翻 log 找 commit 快得多。

```bash
# 通过 Gate 时打标记
git tag -a G1-bsp-done -m "G1 通过：BSP 层可用，SDRAM/SPI5/LCD 全部验证"
git tag -a P1-mvp -m "P1-MVP：欧拉角能输出，静态漂移 < 2°/min"

# 看所有里程碑
git tag -l

# 回到某个里程碑看当时的代码
git switch --detach G1-bsp-done
```

**为什么值得做**：P3 阶段突然发现「P1 的陀螺仪零偏好像变差了」，你需要的是**当时那版代码**，不是当时的文档描述。tag 就是干这个的。

---

## 5. 回退：四条命令，别搞混

这是最容易出事的地方。四条命令的伤害程度完全不同：

| 命令 | 影响范围 | 能撤销吗 | 什么时候用 |
|---|---|---|---|
| `git restore <file>` | 一个文件的工作区 | ❌ 改动没了 | 写错了一个文件，想重来 |
| `git restore --staged <file>` | 暂存区 | ✅ 改动还在 | `add` 错了文件 |
| `git reset --soft HEAD~1` | 撤销上次提交，保留改动 | ✅ | 提交信息写错了 / 漏了文件 |
| `git reset --hard HEAD~1` | **撤销提交 + 丢掉改动** | ❌ | 真不想要了 |

### 5.1 三个最实用的场景

**场景 1：提交信息写错了，想改**

```bash
git commit --amend -m "新的、正确的提交信息"
```

注意：`amend` 会改变 commit 号，如果已经 push 过就别用（会把别人的历史搞乱）。**单机开发随便用**。

**场景 2：提交了但漏了一个文件**

```bash
git add 漏掉的文件
git commit --amend --no-edit        # 并进上一次提交，信息不改
```

**场景 3：想把某个文件退回到上次提交的样子**

```bash
git restore Core/Src/main.c
```

> **这一条在 CubeMX 工程里特别有用**：你手贱改了 `Core/Src/spi.c`（那是 CubeMX 的地盘，不该改），想还原——`git restore` 一句话搞定。这就是「A 类文件也要提交」的最直接回报。

### 5.2 ⚠️ 绝对不要做的事

```bash
# ❌ 不要用通配符批量删
git rm -rf Core/

# ❌ 不要在没备份的情况下来这个
git reset --hard
```

真需要回退时，**先 `git stash` 或 `git branch backup-临时` 留后路**：

```bash
git branch backup-20261101      # 在当前状态开个备份分支，零成本
git reset --hard HEAD~3
# 后悔了：
git switch backup-20261101
```

---

## 6. 这个工程特有的坑

### 坑 0：工程目录搬家后，`build/` 缓存会失效

**背景**：2026-11-01 仓库结构做过一次调整，工程从 `MY_BOARD/STM32F429/` 提升为**仓库根**。`build/` 里存的全是**绝对路径**（CMake 的 `CMakeCache.txt`、Ninja 的 `build.ninja`）。只要 `CMAKE_HOME_DIRECTORY` 变了，缓存就作废。

**现象**：直接 `cmake --build` 报找不到文件，或者编译的仍是旧位置下的源文件。

**处理**：

```bash
rm -rf build          # 或 CMake: Delete Cache and Reconfigure
cmake --preset Debug  # 重新配置
cmake --build build/Debug
```

> **已验证**：本次搬迁后已重新配置并编译通过（ELF 于 2026-11-01 00:33 生成），`CMAKE_HOME_DIRECTORY` 指向新路径。**当前 `build/` 是有效的，不要再删。**
>
> **为什么是「删」而不是「改配置」**：`build.ninja` 里几百条规则全是绝对路径，逐条改不现实。CMake 的缓存本来就是可丢弃的，删了重配只要几十秒。
>
> **这也正是 `build/` 必须被 `.gitignore` 挡住的根本原因**：它不可移植。换台电脑、换个目录、甚至换个用户名，缓存就全废了。

---

### 坑 1：`.gitignore` 挡住了但文件已经在仓库里了

改了 `.gitignore` 想排除某个文件，但它**已经被提交过**——`.gitignore` 只对新文件生效。

```bash
# 让 Git 忘掉它（文件还在磁盘上）
git rm --cached build -r
git commit -m "修正：把 build/ 移出仓库"
```

> 注意是 `--cached`。**不带这个参数会连磁盘上的文件一起删掉**。

### 坑 2：`cmake --preset` 后出现几百个改动

`build/` 已经挡住了，但如果你改过 `CMakePresets.json` 里的 build 目录名，可能会漏出来。检查：

```bash
git status --short | grep -v "^??" | wc -l    # 非新增改动数量
git ls-files | grep -i build                  # 已追踪的 build 文件
```

### 坑 3：`.clangd` 和 `.vscode/` 到底提不提交

**提交。** 理由：它们指向 `build/Debug`，别人（或者半年后的你，换了台电脑）克隆下来直接就有索引和补全，不用重新配。

但它们里面如果写了**绝对路径**（比如 `D:/workbuddytemp/...`），换机器就废。检查一下：

```bash
git ls-files | xargs grep -l "D:/workbuddytemp" 2>/dev/null
```

有输出说明存在绝对路径，改成相对路径再提交。

### 坑 4：`Core/` 被重新生成，`git diff` 全是噪音

CubeMX 重新生成会重排文件、改时间戳注释，`diff` 里一大片红的但实际逻辑没变。这时候：

```bash
git diff --stat                          # 先看改了多少文件
git diff --ignore-all-space Core/       # 忽略空白差异
git diff Core/Src/main.c   # 只看关键的
```

**建议**：CubeMX 重新生成后，单独提交一次，信息写「重新生成：<改了什么>」。别和你的业务代码混在一次提交里，否则以后根本看不出哪部分是生成的、哪部分是你写的。

### 坑 5：`.mxproject` 每次打开都变

`.mxproject` 是 CubeMX 的缓存文件，**每次打开 CubeMX 都会被重写**，即使你什么都没改。结果就是频繁出现无意义的 diff。

两种应对：

- **保留**（推荐）：提交它，但看到它的改动时直接忽略，别去研究 diff。好处是 CubeMX 打开快。
- **排除**：在 `.gitignore` 里加 `.mxproject`，代价是每次打开 CubeMX 都要全量重扫一次（大工程会慢几秒到几十秒）。

本项目选**保留**，因为它只有 21KB。

---

## 7. 完整命令速查

### 初始化（一次）
```bash
git config --global user.name "名字"
git config --global user.email "邮箱"
git config --global core.autocrlf true
git init
git add -A && git commit -m "初始提交"
git ls-files | wc -l && git ls-files | grep build/    # 验证
```

### 每天
```bash
git status                                   # 看
git add -A                                   # 加
git commit -m "实现：xxx"                     # 存
```

### 分项目
```bash
git switch -c feature/P1-spi-probe           # 开
git switch main && git merge feature/P1-spi-probe   # 合
git branch -d feature/P1-spi-probe           # 删
```

### 里程碑
```bash
git tag -a G1-bsp-done -m "G1 通过"
git tag -l
```

### 出事了
```bash
git restore 文件名                            # 单文件还原
git restore --staged 文件名                   # 撤销 add
git commit --amend -m "正确信息"              # 改提交信息
git branch backup-日期                        # 留后路（零成本，先做这个）
git log --oneline                            # 查历史
```

---

## 8. 什么时候该 commit

| 时机 | 是否提交 | 理由 |
|---|---|---|
| CubeMX 重新生成后 | ✅ 立刻 | 生成代码是「可编译的确定现场」，必须存档 |
| 一个新功能跑通了 | ✅ | 这是成果 |
| Gate 通过 | ✅ + tag | 里程碑 |
| 写了一半、编译不过 | ❌ | 会污染 main；要么开分支，要么憋着 |
| 调试临时加的 printf | ❌ | 调试完删掉再提 |
| `build/` 变了 | 不该出现 | 说明 `.gitignore` 失效了，去查 |

**判断标准一句话**：**「这次提交能不能编译通过、能不能烧进板子」**——能，就提交；不能，就别提交到 main。

---

## 9. 要不要用远程仓库

| 情况 | 建议 |
|---|---|
| 只有这一台电脑 | **不必**，本地 Git 就够，已经能防误删和回退 |
| 想要备份 | 建个**私有**仓库（GitHub/Gitee），`git push` |
| 想在另一台电脑上继续 | 需要远程 |

远程只多三条命令：

```bash
git remote add origin <仓库地址>
git push -u origin main          # 第一次
git push                         # 以后
```

> ⚠️ 建远程时**必须选私有**。这类工程里有你的学习笔记、课程作业，公开会被查到。

**Gitee 比 GitHub 快很多**（国内）。但如果只是本地备份，`git init` + 定期 `git push` 到 U 盘上的裸仓库也是可以的：

```bash
git clone --bare . E:/backup/STM32F429.git    # 一次性
git push E:/backup/STM32F429.git main         # 每次备份
```

---

## 10. 你现在该做的第一件事

```bash
cd D:/workbuddytemp/STM32F429DISCOVERY
git init
git add -A
git status --short | head -20        # 看一眼加进来了什么
git commit -m "初始提交：B0 工程 + 四篇主文档 + BSP/Middlewares 骨架"
```

提交后立刻验证三件事：

```bash
git ls-files | wc -l                  # ≈255，不是几千
git ls-files | grep build/            # 无输出
git count-objects -vH | grep size-pack # 几 MB 量级
```

三项都对，说明仓库起点是干净的。之后按第 2 节的三连开始干活。

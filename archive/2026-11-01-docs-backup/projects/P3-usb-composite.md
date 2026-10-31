# P3 · USB 复合设备（空中鼠标 + 副屏）

**为什么做这个项目**：USB 协议是嵌入式里"最像计算机科学"的一块——描述符、端点、传输类型、枚举流程，全是软件设计。做完之后你对"电脑怎么认出一个设备"会有本质理解，这是很多做了几年单片机的人都说不清的事。而且它**硬件零成本**（只要一根数据线），性价比极高。

| 项 | 内容 |
|---|---|
| 难度 | ⭐⭐⭐ |
| 硬件需求 | 一根**优质 USB 数据线**（外加一根给调试口） |
| 前置依赖 | G1 + P1-MVP（复用陀螺仪滤波） |
| 工期 | `[5h]`：5 周（+2 周打磨）　`[25h]`：1.5 周（+0.5 周） |

---

## 1. 必须先知道的三个技术现实

**如果跳过这一节，你会在第 3 周发现方案从根上就行不通。**

### 现实一：全速 USB 没有等时端点，"副屏"不可能是视频

USB 全速（FS）的传输类型只有三种：

| 类型 | 带宽保证 | 用于 | 你的场景 |
|---|---|---|---|
| **控制（Control）** | 保底 | 枚举、配置 | 必须有 |
| **中断（Interrupt）** | 保底、有延迟上限 | 键鼠、小数据 | ✅ 空中鼠标 |
| **批量（Bulk）** | 无保证，尽力而为 | U 盘、打印机 | ✅ 副屏 |
| ~~等时（Isochronous）~~ | 固定带宽、无重传 | 音频、视频 | ❌ **FS 设备不支持** |

> STM32F429 的 USB OTG FS 核**不支持等时端点**（这是硬件限制，不是配置问题）。所以"把屏幕内容实时传到电脑"只能是 **Bulk 尽力传输**，会丢帧、会卡顿，这是正常的，不是 bug。

### 现实二：带宽账要提前算

USB FS 理论速率 12 Mbps = **1.5 MB/s**。但实际批量传输的吞吐量大约只有 **0.6–0.9 MB/s**（受协议开销、主机调度、端点 FIFO 限制）。

| 方案 | 每帧大小 | 帧率 | 需要带宽 | 可行性 |
|---|---|---|---|---|
| 240×320 RGB565 全屏 | 150 KB | 10 | 1.5 MB/s | ❌ 超了 |
| 240×320 灰度（8bit） | 75 KB | 10 | 750 KB/s | ⚠️ 勉强 |
| **128×96 灰度** | **12 KB** | **10** | **120 KB/s** | ✅ 轻松 |
| 128×96 灰度 + 简单压缩 | ~6 KB | 10 | 60 KB/s | ✅ 很宽裕 |
| 240×320 灰度，RLE 压缩 | 视内容 | 5 | 波动大 | ⚠️ 看内容 |

**建议目标**：**128×96 灰度，5–10 fps**。这个指标看起来朴素，但它是真实可交付的。写在简历上也诚实可信。

### 现实三：板上只有一个设备 USB 口，调试要另一根线

| 端口 | 用途 |
|---|---|
| **CN6（micro-AB）** | USB 设备口——烧进去的程序就从这里对外表现成鼠标/串口 |
| **CN1（ST-LINK mini/micro USB）** | 供电 + 下载 + 调试 + 虚拟串口 |

**必须两根线同时插。**

如果你只插 CN6：
- 板子有电（CN6 也供 VBUS），程序会跑
- 但你不能下载新固件、不能看 printf、不能断点
- 最要命的是：一旦程序进 HardFault，你**只能拔线重插**，没法调试

> 这一条在原项目表里完全没提，但它是新手第一个卡住的地方：花两小时怀疑 USB 描述符，实际是没插调试线。

---

## 2. 需求与范围

**MVP 目标**：一根 USB 线插上电脑，设备管理器里**同时**出现"人体学输入设备（鼠标）"和"USB 串行设备（COM）"；倾斜板子光标跟着动；串口能收发数据。

**优秀目标**：在 CDC 通道上稳定传输低分辨率画面，Python 上位机实时显示。

**明确不做**：
- 不做真彩色视频传输（带宽不允许）
- 不做自定义驱动（Windows 下要签名，玩不起；用系统自带 HID/CDC 就够）

---

## 3. 阶段拆解

### P3.1 · CDC 回环（最简单的 USB 起点）　`[5h] 1 周 / [25h] 0.3 周`

**为什么先做 CDC**：CDC（虚拟串口）是所有 USB 类里最容易成功的——电脑自带驱动，枚举过程简单，成功了就证明 PHY、时钟、端点配置、中断全部正常。

| 任务 | 产出 | 验收 |
|---|---|---|
| CubeMX 启用 USB_OTG_FS 为 Device，选 CDC 类 | 工程能枚举 | 设备管理器出现 COM 口 |
| 实现回环（收到什么原样发回） | `CDC_Receive_FS` 里处理 | 串口助手发 "hello"，收到 "hello" |
| 确认端点配置 | 查看 `usbd_cdc.h` 里的端点号 | 端点无冲突 |

**CubeMX 关键勾选**：

| 配置项 | 值 |
|---|---|
| USB_OTG_FS → Mode | Device_Only |
| Speed | Full Speed |
| 类 | Communication Device Class (Virtual Port Com) |
| `USE_USB_OTG_FS` | 定义（在 `usbd_conf.h`） |
| VBUS 检测 | 板上无 VBUS 检测引脚则设为 `VBUS_SENSING_DISABLE` |

> **如果枚举失败**，先查这三件事：① 两根线是否都插了；② 时钟是否配置为 48MHz（USB 必须精确 48MHz，来自 PLL 的 Q 分频）；③ 中断优先级是否在合理范围。

### P3.2 · HID 鼠标单设备　`[5h] 1 周 / [25h] 0.3 周`

| 任务 | 产出 | 验收 |
|---|---|---|
| 启用 HID 类 | 工程 | 出现"USB 输入设备" |
| 发送鼠标报文（4 字节：按键 + dx + dy + 滚轮） | `USBD_HID_SendReport` | 电脑上光标跟着动 |
| 理解报告描述符 | 能指出描述符里哪几个字节定义 dx/dy | 口头解释 |

**鼠标报文格式（标准 4 字节）**：

```c
typedef struct {
    uint8_t buttons;   // bit0=左键, bit1=右键, bit2=中键
    int8_t  dx;        // 相对位移，-127 ~ +127
    int8_t  dy;        // 注意：正数是向上
    int8_t  wheel;     // 滚轮
} mouse_report_t;
```

**报告描述符的核心几行**（要能看懂）：

```
USAGE_PAGE (Generic Desktop)
USAGE (Mouse)
...
LOGICAL_MINIMUM (-127)
LOGICAL_MAXIMUM (127)
REPORT_SIZE (8)          ← dx 是 8 bit
REPORT_COUNT (2)         ← dx 和 dy 两个
INPUT (Data, Variable, Relative)   ← Relative 表示是相对位移！
```

> `Relative` 这个词是关键。鼠标是"相对设备"（报告的是移动量），触摸/数位板是"绝对设备"（报告的是位置）。选错会导致光标飞到屏幕角落。

### P3.3 · 复合设备描述符　`[5h] 1.5 周 / [25h] 0.4 周`

**这是全项目最难的一关。** 前两步都是"单设备"，现在要把两个独立的类塞进同一个设备里。

| 概念 | 说明 |
|---|---|
| **配置（Configuration）** | 一个 USB 设备可以有多个配置，但通常只用一个 |
| **接口（Interface）** | 一个配置下有多个接口，每个接口对应一类功能 |
| **端点（Endpoint）** | 每个接口分配自己的端点 |
| **IAD**（Interface Association Descriptor） | 告诉主机"这几个接口是一组，属于同一个功能"（CDC 需要 2 个接口，所以要 IAD） |

**端点预算**（FS 最多 6 个端点，16 个方向各算一个）：

| 接口 | IN 端点 | OUT 端点 |
|---|---|---|
| 控制端点 EP0 | ✅（固定） | ✅（固定） |
| HID 鼠标 | EP1 IN（中断） | — |
| CDC 控制 | EP2 IN（中断） | — |
| CDC 数据 | EP3 IN（批量） | EP3 OUT（批量） |
| **合计** | **4 IN + 1 OUT** | 在 6 对端点预算内 ✅ |

**实现路径**（两条，选一条）：

| 路径 | 做法 | 难度 | 推荐 |
|---|---|---|---|
| **A. 手改描述符** | 以 CDC 工程为基础，把 HID 接口描述符手工拼进去 | 中，但能彻底理解 | ✅ 推荐 |
| B. 用 CubeMX 的 "Composite" 模板 | 较新版本的 CubeMX 支持直接生成 | 低，但黑盒 | 学不到东西 |

**手改的顺序**：

```
1. 把 HID 的报告描述符数组拷进项目
2. 在 usbd_desc.c 里，把 HID 接口描述符追加到配置描述符末尾
3. 修改 bNumInterfaces（从 2 改成 3）
4. 修改 wTotalLength（总长度 + HID 描述符长度）
5. 注册 HID 类（USBD_HID_RegisterInterface）
6. 在 USBD_RegisterClass 里用复合类包装
```

**验收**：`USBView` 工具（Windows）或 `lsusb -v`（Linux）打开，能看到一个设备下有 3 个接口，且描述符合法无警告。

### P3.4 · 陀螺仪 → 鼠标的滤波　`[5h] 1 周 / [25h] 0.3 周`

**直接复用 P1 的成果**。

| 任务 | 说明 |
|---|---|
| 零偏标定 | 直接用 P1 的 `gyro_bias[]` |
| 死区 | 静止时 |角速度| < 0.5°/s 时不发报文（否则光标会自己漂） |
| 低通滤波 | 一阶 IIR，alpha ≈ 0.3–0.5 |
| 灵敏度映射 | `dx = gyro_y * SENS`，调整 SENS 让手感合适 |
| 报文发送频率 | **10–20ms 一帧**（HID 中断端点最小间隔 1ms，但发太快没必要） |

```c
// 核心逻辑
void air_mouse_task(void *arg) {
    int16_t acc_x = 0, acc_y = 0;

    while (1) {
        float gyro[3];
        bsp_gyro_read_dps(gyro);

        // 死区
        float gx = fabsf(gyro[0]) < DEADZONE ? 0.0f : gyro[0];
        float gy = fabsf(gyro[1]) < DEADZONE ? 0.0f : gyro[1];

        // 低通
        acc_x = (int16_t)(0.4f * acc_x + 0.6f * (gx * SENS));
        acc_y = (int16_t)(0.4f * acc_y + 0.6f * (gy * SENS));

        // 限幅（int8_t 范围）
        acc_x = CLAMP(acc_x, -127, 127);
        acc_y = CLAMP(acc_y, -127, 127);

        if (acc_x || acc_y) {
            mouse_report_t rpt = {0, (int8_t)-acc_x, (int8_t)acc_y, 0};
            USBD_HID_SendReport(&hUsbDeviceFS, (uint8_t *)&rpt, sizeof(rpt));
        }

        osDelay(10);   // 100Hz
    }
}
```

> **`SendReport` 是异步的**。如果上一帧还没发完就又调用，会返回 `USBD_BUSY`。必须检查返回值，忙就跳过这一帧——这是最容易被忽略的地方，会导致光标"一顿一顿"。

### P3.5 · Bulk 副屏链路　`[5h] 0.5 周 / [25h] 0.2 周`

**协议设计**（这个小协议是整个项目最有讲头的部分）：

```
┌──────┬──────┬──────┬──────┬──────┬─────────────┬──────┐
│ 0xA5 │ type │ seq  │ len_lo│ len_hi│   payload  │ crc8 │
└──────┴──────┴──────┴──────┴──────┴─────────────┴──────┘
  帧头   类型   序号   长度(小端)      数据        校验
```

| 字段 | 说明 |
|---|---|
| `0xA5` | 帧同步头，用于重同步 |
| `type` | 0x01=画面, 0x02=心跳, 0x03=命令回执 |
| `seq` | 0–255 循环，用于检测丢包 |
| `len` | payload 长度（小端 16 位） |
| `crc8` | 对 type+seq+len+payload 计算 |

**为什么要这些字段**（面试会问）：
- 同步头 → Bulk 是字节流，一旦错位需要能重新对齐
- 序号 → 主机端能算丢包率，这是可量化的指标
- 校验 → USB 本身有 CRC5/CRC16，但应用层再加一层能防软件 bug

**分片**：一帧 12KB 要分 3 次传（FS 批量端点每包最多 64 字节，一个事务可含多个包）。用 `USBD_CDC_TransmitPacket` 分段发送，每段之间等上一段完成。

### P3.6 · Python 上位机　`[5h] 1 周 / [25h] 0.3 周`

**方案对比**：

| 方案 | 库 | 优点 | 缺点 | 推荐 |
|---|---|---|---|---|
| **CDC 串口** | `pyserial` | 最简单，跨平台，无驱动问题 | 带宽略低 | ✅ **推荐** |
| HID 自定义 | `hidapi` | 跨平台好 | 报文长度受限（通常 ≤64B） | 一般 |
| Bulk 原始 | `pyusb` / `libusb` | 带宽最高 | **Windows 需要驱动**（Zadig 替换驱动） | 不推荐入门 |

```python
# 最小可用的上位机（pyserial + tkinter）
import serial, struct, tkinter as tk
from PIL import Image, ImageTk

W, H = 128, 96
ser = serial.Serial('COM5', 2000000, timeout=1)

root = tk.Tk()
label = tk.Label(root)
label.pack()

def read_frame():
    while True:
        hdr = ser.read(1)
        if hdr != b'\xA5':
            continue
        meta = ser.read(4)            # type, seq, len_lo, len_hi
        ftype, seq, lo, hi = struct.unpack('BBBB', meta)
        length = lo | (hi << 8)
        payload = ser.read(length)
        crc = ser.read(1)
        return payload

def update():
    try:
        data = read_frame()
        img = Image.frombytes('L', (W, H), data)
        photo = ImageTk.PhotoImage(img)
        label.configure(image=photo)
        label.image = photo
    except Exception:
        pass
    root.after(50, update)

update()
root.mainloop()
```

**验收**：程序窗口里能看到画面，帧率 ≥5fps。

---

## 4. 踩坑清单

| 现象 | 原因 | 验证方法 | 处理 |
|---|---|---|---|
| **插上完全没反应** | 只插了 CN6，没插 ST-LINK 线 | 看设备管理器 | 两根线都插 |
| 设备管理器显示"未知设备" | 描述符不合法 | USBView 看详细错误 | 检查 `wTotalLength` 和 `bNumInterfaces` |
| 枚举后立刻消失（反复重连） | 48MHz 时钟不准 | 量 PLL Q 分频 | USB 时钟必须精确 48MHz |
| 有 COM 口但收发无数据 | 端点没配置 / 回调没接上 | 断点看 `CDC_Receive_FS` 是否被调用 | 检查 `USBD_CDC_SetRxBuffer` |
| 光标乱飞 | 陀螺仪零偏没扣 / 死区太小 | 静置观察 | 加零偏标定和死区 |
| 光标一顿一顿 | `SendReport` 返回 BUSY 被忽略 | 打印返回值 | 检查返回值，忙则丢帧 |
| 光标方向反了 | 坐标轴映射错 | 单轴测试 | 加符号修正 |
| 复合设备只认出一个功能 | 描述符 `bNumInterfaces` 没改 | USBView 看接口数 | 改成 3 |
| 传一会儿就断 | 端点 FIFO 溢出 / 缓冲区太小 | 看 `USBD_BUSY` 频率 | 增大 FIFO，降低发送频率 |
| **一调 USB 就 HardFault** | USB 中断优先级高于 `configMAX_SYSCALL_INTERRUPT_PRIORITY`，却在里面调了 RTOS API | 看 CFSR | 降低 USB 中断优先级数值，或用 `FromISR` API |
| Windows 识别成"无法识别的 USB 设备" | 供电不足（USB 口电流限制） | 换一个 USB 口 | 用主板后置口，别用前面板/扩展坞 |
| 改描述符后编译过但枚举失败 | `wTotalLength` 没同步改 | 用 USBView 比对实际长度 | 手工核对每个描述符字节数 |

---

## 5. Gate 判据

### P3-MVP

| # | 判据 | 怎么验 | 通过 |
|---|---|---|:---:|
| 1 | 同一根线枚举出 HID 鼠标 + COM 口 | 设备管理器截图 | ☐ |
| 2 | 倾斜板子光标移动，静止不漂 | 实操 | ☐ |
| 3 | CDC 回环通 | 串口助手发收 | ☐ |

**10 分钟复现**：插线 → 截设备管理器图 → 动板子看光标 → 打开串口发 hello。

### P3-优秀

| # | 判据 | 怎么验 | 通过 |
|---|---|---|:---:|
| 1 | USBView 检查描述符合法 | 截图，无黄色警告 | ☐ |
| 2 | Bulk 连传 10min 零丢包（看 seq 连续性） | 上位机统计 | ☐ |
| 3 | Python 上位机显示画面 ≥5fps | 看窗口刷新 | ☐ |
| 4 | 双线供电/调试实测记录写在文档里 | 记录 | ☐ |

**10 分钟复现**：跑 10 分钟传输脚本 → 打印丢包统计 → 看上位机画面。

---

## 6. 简历表述模板

```
基于 STM32F429 实现 USB 全速复合设备（HID + CDC + 自定义 Bulk）：
手工编写复合设备描述符与 IAD，在同一配置下同时枚举出鼠标与虚拟串口；
复用陀螺仪零偏标定与死区滤波实现体感空中鼠标（100Hz 报文中断端点）；
自定义 Bulk 帧协议（同步头 + 序号 + CRC）在 XX KB/s 有效带宽下实现
128×96 灰度画面 5fps 稳定传输，配套 Python 上位机实时显示。
```

**面试可能的追问**：
- 描述符里 `bNumInterfaces`、`wTotalLength`、`bConfigurationValue` 各是什么？
- 为什么 CDC 需要 2 个接口和 1 个 IAD？
- 中断端点和批量端点的本质区别？
- 为什么全速设备没有等时端点？高速才有？
- 枚举流程的 5 个步骤？（Get Descriptor → Set Address → Get Config → Set Config → 进入配置态）

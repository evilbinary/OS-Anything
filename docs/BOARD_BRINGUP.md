# 通用板级开发文档：从 USB 接入到驱动与应用

本文是一份面向新开发板、新外设的通用 bring-up 指南，描述从“把板子插到 USB 上”开始，到识别硬件、拆解驱动、编写驱动、接入内核与外设服务、编写应用、完成构建与打包验证的完整过程。

本文不绑定某一块具体板子。文中出现的 ESP32-CAM / OV2640 / SD 卡等只作为案例，帮助理解通用方法。

---

## 0. 总体原则

1. **先确认硬件事实，再写代码。**  
   先确定 SoC、时钟、Flash、供电、串口、引脚定义、外设型号，再开始驱动开发。硬件事实最好来自原理图、芯片 datasheet、官方 SDK 头文件，而不是记忆或论坛结论。

2. **先让系统可见，再让外设工作。**  
   任何 bring-up 的第一步都是得到可复现的串口日志和烧录/复位流程。没有稳定控制台之前，不进入复杂驱动调试。

3. **先最小闭环，再扩展功能。**  
   驱动先实现“初始化 + 读 ID / 读状态”，确认总线和寄存器访问正确，再实现数据通路、DMA、中断和性能优化。

4. **接口契约与硬件实现分离。**  
   通用能力定义在 interface（如 `serial.v1`、`gpio.v1`、`i2c.v1`、`block.v1`），板级/SoC 专属能力放在驱动和独立接口中（如 `gpio-matrix.v1`）。设备驱动依赖控制器接口，不直接依赖某个 SoC 的寄存器布局。

5. **每一层都可独立验证。**  
   引脚控制、总线读写、设备探测、文件系统、应用 shell、构建产物、打包产物都应有明确的验证方法。

6. **外设缺失不应阻塞整机启动。**  
   摄像头、SD 卡等可选外设初始化失败时，应打印明确错误并降级运行，让控制台和 shell 仍然可用，便于现场排查。

---

## 1. 阶段一：插上 USB，建立最基础的通信

### 1.1 准备信息

在通电前先收集并记录：

- 板子型号 / PCB 丝印版本
- SoC 型号与版本（例如通过芯片丝印、`esptool chip_id`、启动日志确认）
- 晶振频率、Flash 容量、PSRAM 有无
- 供电方式与电压（USB 5V / 3.3V / 外部电源）
- 串口芯片型号（CH340、CP2102、FTDI、原生 USB CDC 等）
- 外设接口：UART、GPIO、I2C、SPI、I2S、SDIO/SDMMC、DVP、MIPI 等
- 关键引脚表：外设信号、板子引脚、SoC GPIO、复用功能、上下拉、共享冲突

建议建立一份“硬件假设表”，每一条标注状态：**已验证 / 待验证 / 已排除**。

### 1.2 找到 USB 串口设备

不同系统的常见枚举方式：

```bash
# macOS
ls /dev/cu.*
ls /dev/tty.*

# Linux
ls /dev/ttyUSB* /dev/ttyACM*
lsusb
dmesg | tail -30

# Windows（PowerShell）
Get-PnpDevice -Class Ports
```

常见名称：

| 串口芯片 | macOS 常见节点 | Linux 常见节点 |
|---|---|---|
| CH340/CH341 | `/dev/cu.wchusbserial*` | `/dev/ttyUSB*` |
| CP210x | `/dev/cu.usbserial*` | `/dev/ttyUSB*` |
| FT232 | `/dev/cu.usbserial-*` | `/dev/ttyUSB*` |
| 原生 USB CDC | `/dev/cu.usbmodem*` | `/dev/ttyACM*` |

注意事项：

- 同一台机器可能同时接多个串口设备，**不要假设端口名永远不变**；先记录 `VID:PID`、序列号或物理位置。
- 串口被占用时（`minicom`、`screen`、串口助手）会报 `Resource busy`。烧录前先关闭占用进程，可用 `lsof <port>` 或 `fuser <port>` 检查。
- Linux 下普通用户可能没有串口权限，需要加入 `dialout` 组。
- 只接 TX/RX/GND 可以读日志；要烧录还需要正确连接 BOOT/EN（或 DTR/RTS 自动下载电路）和稳定供电。

### 1.3 进入下载模式并读取芯片信息

优先使用官方工具做只读探测，例如 `esptool.py`：

```bash
esptool.py --port <PORT> chip_id
esptool.py --port <PORT> flash_id
esptool.py --port <PORT> read_mac
esptool.py --port <PORT> image_info <firmware.bin>
```

下载模式进入方式因板子而异：

1. **自动下载电路**：DTR/RTS 经三极管控制 EN/BOOT。  
   需要确认极性时序；有些 CH340 板子对 `esptool` 默认复位时序不兼容，此时可以手动控制 DTR/RTS，或进入下载模式后使用：

   ```bash
   # 已手动进入下载模式时
   esptool.py --port <PORT> --before no_reset --after no_reset write_flash ...
   ```

2. **手动按键/跳线**：按住 BOOT，点按 RESET，再松开 BOOT；或把 BOOT/GPIO0 拉低后复位。
3. **烧录完成后复位**：拉低再释放 RESET/EN，确保 BOOT 为高，让芯片从 Flash 启动。

记录下来的硬件信息示例：

- SoC：ESP32-D0WDQ6 v1（Xtensa LX6，双核）
- 晶振：40 MHz
- Flash：4 MB，DIO/QIO
- 启动日志：`rst:0x1 ... boot:0x13 ...`
- 芯片有效 MAC、分区表布局、bootloader 偏移

### 1.4 建立可重复的烧录与日志流程

在写任何驱动之前，先把下面三件事脚本化/命令化：

1. **读取串口日志**：固定波特率（常见 115200），能持续捕获启动输出。
2. **进入下载模式**：按键/跳线或 DTR/RTS 时序。
3. **烧录与复位**：明确各镜像偏移，例如：

```text
bootloader.bin   -> 0x1000
partition-table  -> 0x10000
app.bin          -> 0x20000
```

每次改动后重复“构建 → 烧录 → 复位 → 抓日志”，这是后续所有调试的基础。

### 1.5 常见问题与定位

| 现象 | 常见原因 | 排查 |
|---|---|---|
| 找不到串口 | 线材只充电、驱动缺失、USB 口未枚举 | 换线、看 `dmesg`/`lsusb`、确认串口芯片 |
| 打开端口 busy | 串口监视器占用 | 关闭 `minicom`/`screen`/IDE 串口 |
| 烧录握手失败 | 未进下载模式、DTR/RTS 时序不匹配、GPIO0 被外设拉低 | 手动进下载模式、`--before no_reset`、断开外设 |
| 串口无输出 | 波特率错、TX/RX 接反、供电不足、固件卡死 | 检查接线、量 TX 波形、看启动日志 |
| 串口输出乱码或 NUL 字节 | 波特率/时钟不对；初始化 UART 时重置了原有配置寄存器 | 核对时钟；保留 bootloader 的 UART 配置寄存器，仅做最小修改 |
| 启动循环/不断重启 | 看门狗、供电跌落、外设短路、启动镜像不匹配 | 看复位原因；关看门狗；量供电；检查镜像分段 |

---

## 2. 阶段二：把硬件信息变成引脚表和接口清单

### 2.1 引脚表

为每个外设建立一张表，至少包含：

| 外设信号 | 板级网络 | SoC 引脚/GPIO | 复用功能 | 方向 | 上下拉 | 备注 |
|---|---|---|---|---|---|---|
| UART TX | U0T | GPIOx | UART0 | 输出 | 上拉 | 控制台 |
| I2C SDA | SDA | GPIOy | GPIO/开漏 | 双向 | 上拉 | 设备地址 `0xNN` |
| SPI CLK | SCK | GPIOz | GPIO | 输出 | - | 接 SD 卡 |
| 控制脚 | PWDN/RESET | GPIOn | GPIO | 输出 | 外置上拉 | 有效电平 |

必须特别标记：

- **Strapping 引脚**：复位时决定启动模式/Flash 电压，不能随便拉高/拉低。
- **输入专用引脚**：没有输出驱动能力。
- **共享引脚**：摄像头/SD 卡/Flash/PSRAM/调试口之间的冲突。
- **IO_MUX / GPIO 矩阵**：某外设信号是否能路由到任意引脚，还是固定复用。
- **有效电平**：PWDN、RESET、CS、中断脚是高有效还是低有效。

### 2.2 资料查找优先级

遇到未知 SoC/外设时，按以下优先级查资料：

1. **芯片 datasheet / 技术参考手册（TRM）**：寄存器语义、时序、供电、复位。
2. **官方 SDK 头文件**：寄存器地址与位域定义最可靠。常见文件：
   - `soc/*_reg.h`：外设寄存器偏移与位域
   - `soc/io_mux_reg.h`、`soc/gpio_sig_map.h`：引脚复用与信号矩阵编号
   - `soc/*_struct.h`：寄存器结构布局
   - ROM 链接脚本/符号表：ROM 函数地址与调用约定
3. **官方外设驱动实现**：标准初始化序列、状态机、DMA/中断流程。
4. **开源参考项目**：只作为交叉验证，不盲信；尤其注意引脚定义、硬件版本和 SDK 版本差异。
5. **实物测量**：万用表/示波器/逻辑分析仪验证供电、时钟、总线波形。

> 经验：不要凭记忆写寄存器地址。把官方头文件里的地址/位域摘录下来，与实物测量结果交叉确认。

### 2.3 先做最小硬件实验

在正式拆组件前，用最简代码验证：

1. **GPIO**：配置输出、翻转、回读（必要时临时打开输入使能验证物理电平）。
2. **时钟/定时器**：用计数器或延时测频率，确认当前 CPU/总线真实频率。
3. **总线**：I2C 扫描所有 7-bit 地址；SPI 发探测命令；UART 自发自收或打印。
4. **外设 ID**：读芯片 ID / 版本寄存器，确认地址、供电、复位、时钟都正确。

只读探测成功后再写初始化表和数据通路。

### 2.4 确定 OS-Anything 中的分层

典型分层：

```text
application（业务/shell/UI）
   ↓
service（fs/vfs/协议栈/显示/网络）
   ↓
device driver（传感器/屏幕/摄像头/存储设备）
   ↓
controller driver（GPIO/I2C/SPI/UART/I2S/SDMMC）
   ↓
boot / platform / board（启动、地址空间、引脚、板级初始化）
```

对应到仓库结构：

```text
components/boot/          启动与链接布局
components/kernel/        内核、进程、调度、内存、异常
components/drivers/       控制器驱动与外设驱动
components/services/      文件系统等服务
components/platform/      板级硬件初始化
components/user/          应用
system/platforms/<id>/    平台描述（SoC/板子/设备匹配）
profiles/<name>/          系统装配清单（组件、构建、验证）
```

---

## 3. 阶段三：拆解驱动（Decompose）

### 3.1 先拆“控制器”和“设备”

| 类型 | 关注点 | 典型接口 |
|---|---|---|
| 控制器驱动 | SoC 寄存器、时钟门控、引脚复用、中断、DMA | `gpio.v1`、`i2c.v1`、`serial.v1`、`block.v1` |
| 设备驱动 | 设备寄存器表、初始化时序、数据格式、探测 ID | 例如 `camera.h`、自定义 sensor 接口 |
| 服务 | 数据组织、路径、缓存、事务 | `fat32.v1`、`vfs.v1` |
| 应用 | 用户命令、交互协议、策略 | `camera-app` 等 |

拆分判断标准：

- 该能力是否跨平台复用？如果是，定义成通用 interface。
- 该能力是否只对某个 SoC 成立？如果是，放独立接口或板级专属组件。
- 设备驱动是否只通过接口访问控制器？如果是，控制器可以替换（例如 I2C 硬件控制器 ↔ GPIO 位模拟）。
- 是否需要在多个任务/组件间共享？如果需要，考虑做成独立组件，而不是塞进应用。

**反例：** 把 GPIO 信号矩阵这种 SoC 专属能力塞进通用 `gpio.v1`，迫使其他平台实现无意义 stub。  
**正例：** `gpio.v1` 只保留复用/方向、上下拉、输入输出；另设可选 `gpio-matrix.v1`，仅由支持信号矩阵的 SoC 提供。

### 3.2 定义接口契约

接口是组件之间的合同。一个接口文档通常包含：

- `id` 与版本
- 方法名、参数、返回值、副作用
- 错误码与不变量
- 类型定义（struct / alias）
- 支持的语言/ABI 兼容性

公共头文件与 interface YAML 保持一致，例如：

```c
/* gpio.v1 */
void gpio_config(unsigned int gpio, unsigned int pin, unsigned int val);
void gpio_pull(unsigned int gpio, unsigned int pin, unsigned int val);
void gpio_output(unsigned int gpio, unsigned int pin, unsigned int val);
unsigned int gpio_input(unsigned int gpio, unsigned int pin);
```

接口定义后，用静态校验工具检查所有 provider 是否实现了完整签名。

### 3.3 列出控制器/设备需要的能力

以 I2C 位模拟控制器为例，先列出需求：

- 总线初始化：SDA/SCL 引脚、开漏/上拉
- 原始写/读、寄存器写/读
- 7-bit 地址检查、ACK 检测
- 超时/错误返回
- 时钟频率可配置
- 不依赖特定器件（传感器/EEPROM/PMIC 均可复用）

以 SPI 存储卡驱动为例：

- 引脚：CLK、MOSI、MISO、CS，DAT1/DAT2 保持上拉
- 上电时序、74+ 时钟、CMD0 进入 SPI 模式
- 版本/容量探测、块地址模式
- 单块/多块读、写、忙等待、状态检查
- 暴露为块设备接口，而不是把 FAT32 放在驱动里

### 3.4 驱动组件清单

每个驱动组件至少规划：

```text
components/drivers/<name>/
├── component.yml      # id/role/targets/toolchains/architectures/provides/requires
├── include/           # 可选：外设专属公共头
└── src/
    └── <name>.c       # 实现接口方法
```

`component.yml` 关键字段：

- `provides`: 本组件提供哪些接口
- `requires`: 依赖哪些接口
- `architectures` / `toolchains` / `compatibility`: 支持的架构、工具链、family、domain、ISA
- `matches`: 在 platform 中匹配的设备（如 `gpio:esp32`、`i2c:esp32`）
- `implementations`: 源文件、include 路径、可选实现

### 3.5 把硬件信号映射成驱动步骤

以摄像头/存储卡 bring-up 为例，把过程拆成闭环：

```text
电源/复位释放
  -> 提供时钟
  -> 控制器初始化（GPIO/I2C/SPI/I2S...）
  -> 读设备 ID 验证探测
  -> 写初始化寄存器表
  -> 配置数据格式/分辨率/地址
  -> 建立数据通路（轮询/DMA/中断）
  -> 传输一帧/一个扇区
  -> 校验结果（SOI/EOI、CRC、回读、长度）
```

每一步都能独立打日志或返回错误码，出问题时才能快速定位。

---

## 4. 阶段四：编写驱动（Write）

### 4.1 最小可观测实现顺序

1. **初始化与复位**：时钟门控、引脚复用、复位时序、供电控制。
2. **只读探测**：读 ID/版本/状态寄存器，打印十六进制值。
3. **寄存器写**：写一个测试寄存器并读回。
4. **简单数据通路**：单字节/单块/单帧，阻塞轮询、带超时。
5. **完整数据通路**：DMA/中断/多块/连续帧。
6. **错误处理与恢复**：超时、无设备、CRC/ACK 错误、总线复位。
7. **性能与资源优化**：时钟频率、批量传输、减少拷贝、DMA 缓存对齐。

### 4.2 时间、延时与频率

- **不要假设 CPU 主频**。启动代码、bootloader 或低功耗模式可能改变 CPU/总线频率。
- 延时优先使用硬件计数器（周期计数器/定时器）；若用循环计数，需明确校准依据。
- 位模拟总线初始化阶段用慢速时钟（如 100kHz），探测成功后再切换到快速模式。
- 超时必须写成有限循环/计数，并在超时后返回可识别错误码，不能死循环。

### 4.3 位模拟总线（GPIO bit-bang）要点

- 开漏总线（I2C/SCCB）：输出低电平用“输出 0”，释放用“切回输入 + 上拉”，不要推挽输出高。
- 采样边沿明确：数据在时钟上升沿还是下降沿采样，主机在哪个边沿驱动。
- 先设置数据，再拉高时钟；时钟高/低半周期满足器件时序。
- ACK/CRC/响应要检查；超时后发送停止条件恢复总线。
- 总线空闲电平必须实测（回读引脚），确认上拉有效、没有短路或常低。

### 4.4 控制器驱动要点

- 寄存器定义来自官方头文件，逐位核对地址与位域。
- **引脚 IO_MUX 地址表是高风险点**：写错一个偏移，GPIO 配置会落到别的引脚上，表现为“代码看起来正常但硬件完全没反应”。引脚表要逐项核对并尽可能用回读/波形验证。
- 时钟门控/复位寄存器先开后释放；寄存器写入后必要时回读确认。
- DMA：描述符地址/对齐、缓冲区对齐、环形队列、EOF/半传输标志、错误清理。
- 中断与轮询至少实现一种可用的最小路径，确认能工作后再优化。

### 4.5 设备驱动要点

- 探测阶段只做最小只读操作；探测失败要能清晰报告（地址、返回码、读到的 ID）。
- 初始化寄存器表量很大时，用静态表 + 延迟标记，避免手写重复代码。
- 区分设备状态与全局状态，支持重复初始化检测和错误恢复。
- 设备不存在或通信失败时，返回明确错误，让上层决定是否继续降级运行。
- 设备驱动不直接操作控制器寄存器：通过 `gpio.v1`、`i2c.v1`、`spi`、`block.v1` 等接口访问。

### 4.6 隔离与交叉验证

当驱动不工作时，按以下顺序缩小范围：

1. **引脚/电平**：GPIO 是否能翻转？回读是否与输出一致？上拉是否存在？
2. **时钟**：XCLK/PCLK/SCLK 是否真的在输出？频率是否符合预期？
3. **控制器时序**：用逻辑分析仪或已知正常的软件实现对照波形。
4. **器件与硬件**：换用官方 SDK/厂商工具在同样配置下测试，或换一个已知正常的模块/排线/卡。
5. **地址与寄存器**：确认 7-bit/8-bit 地址、寄存器 bank、位域、复位/待机有效电平。
6. **供电**：外设电源轨是否真的上电？控制脚是否把外设保持在复位/掉电状态？

记录每次实验的“现象 → 假设 → 验证 → 结论”，避免重复踩坑。

### 4.7 常见坑清单

| 类别 | 典型问题 | 检查方法 |
|---|---|---|
| 引脚复用 | IO_MUX 偏移写错、复用功能编号选错 | 对照官方头文件；GPIO 回读/翻转测试 |
| 时钟 | 时钟门控未开、分频字段漏写、PWM 通道配置字段不完整 | 回读寄存器；计数/采样/示波器测频率 |
| 复位/电源 | 复位有效电平搞反、PWDN 脉冲顺序不对、外设未上电 | 查原理图；量电源脚；试不同电平/时序 |
| 总线 | 地址 7-bit/8-bit 混淆、缺少上拉、速率过快、ACK 采样时机错 | 全地址扫描；降低速率；逻辑分析仪 |
| 数据格式 | 字节序、位宽、采样边沿、DMA 采样模式不对 | 固定测试图案（color bar/全 0/全 1） |
| 内存 | 帧缓冲/DMA 缓冲越界、对齐不足、栈太小 | 检查 map/size；对齐属性；边界检查 |
| 启动 | 自定义 bootloader 对镜像段有要求；链接地址错误 | `image_info`；检查 segment 类型/地址 |
| 主频 | 延时按 240MHz 写但实际跑 80MHz | 用计数器测实际频率 |
| 可选外设 | 外设失败导致整机无法进入 shell | 板级初始化失败时继续启动，打印降级提示 |

---

## 5. 阶段五：编写应用（Application）

### 5.1 先定义交互协议

应用需要明确：

- 入口形式：shell 命令、RPC、网络服务、GUI 还是自动任务
- 输入来源：UART 串口、按键、文件、网络
- 输出格式：文本日志、二进制/Base64、文件、图像、屏幕
- 命令列表与参数约定
- 错误输出格式，便于脚本解析

例如串口 shell 应用应至少提供：

- `help`：命令列表
- `info` / `status`：设备状态与版本
- 业务命令：如 `snap`、`save`
- 系统命令：如 `ps`、文件系统命令
- 未知命令提示

### 5.2 接入内核与进程模型

如果系统有进程/调度器和 `oa_app_start` 钩子：

- 应用入口应尽早让出给调度器，把交互循环放进独立进程（例如 `shell` 进程）。
- 通过公开的进程接口创建进程、设置名称和栈，避免应用私有静态结构绕过调度。
- 让 `ps` 能看到真实进程表（PID、状态、CPU、ticks、内存、名称）。
- 依赖计时功能时，确认定时器 tick 频率与调度周期一致。

### 5.3 降级与错误处理

- 可选外设初始化失败时：打印清晰日志（设备名、PID/ID、错误码），继续启动 shell。
- 命令执行时设备未就绪：返回可读错误，不崩溃、不阻塞、不创建半成品文件。
- 文件系统操作失败：打印失败步骤和错误码；删除/创建等测试操作在验证后清理现场。
- 长时间阻塞操作要考虑用户交互：串口命令超时、错误恢复。

### 5.4 文件系统与持久化（如需要）

- 块设备驱动实现 `block.v1`，文件系统服务实现 `fat32.v1`/`vfs.v1`，应用只调用文件系统 API。
- 区分“块设备打开”和“文件系统挂载”：卡未插入、未格式化、格式不支持要有不同错误。
- 路径处理要规范化（绝对/相对路径、`.`/`..`、根目录边界），限制长度，防止越界。
- 写入流程要明确：创建/查找 → 清空或截断 → 写入 → 同步（flush metadata/FAT）。
- 在真实存储卡上验证：mount、ls、mkdir、cd、write、cat、rm、重启后再检查持久化。

### 5.5 主机端配合与自动化

- 为下载/复位/抓日志/发送命令编写主机脚本，减少手工操作。
- 二进制传输协议应带明确边界和长度，例如：

```text
[camera] jpeg begin size=<N>
<base64 lines>
[camera] jpeg end
```

- 主机脚本按行解析文本控制信息与 base64 数据，校验图片头尾（如 JPEG SOI `FF D8` / EOI `FF D9`）后再保存。
- 自动化测试脚本处理串口握手、超时、重试和资源释放。
- 不把 WiFi 密码、Token、私钥、测试凭据写入源码或仓库。

### 5.6 构建与系统装配

- 在 `system/platforms/<platform>/platform.yml` 描述 SoC、板子、内存与设备匹配。
- 在 `profiles/<profile>/system.yml` 列出组件实例、domain、构建选项、verify 期望输出。
- 应用/驱动 `component.yml` 中声明 `requires`、`provides`、架构和工具链支持。
- 固件镜像生成适配器负责把 bootloader、分区表和 ELF 转为可烧录镜像；镜像生成后检查：

```text
firmware.elf / firmware.bin / app.bin / bootloader.bin / partition-table.bin
manifest.yml / LOAD.txt / build.log
```

- 用 `image_info` 检查段类型、入口地址、长度与校验和；确认镜像不超过分区大小。

### 5.7 验证矩阵

至少覆盖：

| 验证项 | 方法 |
|---|---|
| 接口一致性 | `verify-interface` 检查所有 provider 方法签名 |
| 组件/系统构建 | 组合构建通过，无编译/链接错误 |
| 构建产物 | 检查 ELF 段、镜像头、分区大小、加载地址 |
| 板级启动 | 烧录真机，确认启动日志顺序与预期一致 |
| 功能测试 | 每个 shell 命令/驱动读写至少一次成功路径 |
| 异常测试 | 外设缺失、卡未插入、错误路径、超时、重启恢复 |
| 回归 | 受影响的既有 profile/接口/约定测试 |
| 打包 | hub 组件与 system 打包、刷新 index、`hub verify` 全通过 |

---

## 6. 阶段六：交付与维护

### 6.1 板级目录文档

每个平台/profile 建议附带 README，至少包含：

- 板子型号、SoC、Flash/内存、供电方式
- 引脚表与接线说明
- 串口/烧录口、下载模式进入方法
- 烧录镜像偏移与构建命令
- shell 命令与示例
- 已知限制与硬件兼容性提示（例如摄像头/卡/排线版本）

### 6.2 变更管理

- 一个驱动/功能改动尽量保持关联组件同步更新（接口、component.yml、platform、profile、测试）。
- 旧组件被合并/改名时，清理旧包或旧引用，避免发布产物重复/失效。
- 不要提交构建生成物（`out/` 等）到主仓库；Hub 产物按发布流程单独提交。
- 提交前运行相关接口验证、约定测试和构建回归。

### 6.3 打包发布

组件与系统都要发布时：

```bash
# 组件（使用 category/id，保证归档名与目录分类一致）
PYTHONPATH=harness python3 -m osa package --component drivers/gpio-esp32
PYTHONPATH=harness python3 -m osa package --component user/camera-app
...

# 系统
PYTHONPATH=harness python3 -m osa package --system esp32-camera
PYTHONPATH=harness python3 -m osa package --system esp32-qemu

# 刷新索引并校验
PYTHONPATH=harness python3 -m osa hub index
PYTHONPATH=harness python3 -m osa hub verify
```

注意：

- 组件归档名遵循 `category-component-version-src.tar.gz`（例如 `drivers-gpio-esp32-0.1.0-src.tar.gz`）。
- 系统归档包含 profile、platform、family、toolchain、system/shared 以及引用的组件源码。
- 发布后检查 `index.json` 计数、搜索条目、校验和与旧包清理情况。

---

## 7. 开发检查清单（Checklist）

### 7.1 硬件 bring-up

- [ ] 已记录板子型号、SoC 版本、晶振、Flash、供电
- [ ] 串口设备节点可稳定识别，占用进程已关闭
- [ ] 能手动/自动进入下载模式，能稳定烧录与复位
- [ ] 能读取芯片信息、Flash 信息与启动日志
- [ ] 已建立引脚表并标记 strapping、共享、有效电平
- [ ] 外设供电、上拉、复位/待机时序已验证

### 7.2 接口与组件

- [ ] 通用能力与 SoC 专属能力已分离
- [ ] interface YAML 与公共头一致
- [ ] `component.yml` 的 `provides/requires/targets/toolchains/architectures` 正确
- [ ] platform 的 `devices` 与驱动 `matches` 对应
- [ ] profile 实例、domain、build 选项完整

### 7.3 驱动

- [ ] 初始化顺序正确：时钟/复用/复位/电源/控制器/设备
- [ ] 探测阶段可读回设备 ID
- [ ] 所有等待/轮询有超时和错误码
- [ ] 位模拟总线满足时序、上下拉、ACK/采样要求
- [ ] DMA/缓冲区对齐、越界、长度检查正确
- [ ] 外设失败不阻塞系统启动
- [ ] 已在真实硬件上验证成功路径和失败路径

### 7.4 应用

- [ ] 交互协议/命令帮助明确
- [ ] 应用入口接入内核进程模型（如适用）
- [ ] 错误输出可读，不崩溃、不产生半成品文件
- [ ] 文件/资源操作后清理测试数据
- [ ] 主机端抓取/解析脚本验证完整数据
- [ ] 不包含密钥/测试凭据

### 7.5 发布

- [ ] 接口验证通过
- [ ] 约定/回归测试通过
- [ ] 固件镜像信息与分区大小检查通过
- [ ] 组件与相关 system 均已重新打包
- [ ] `hub` 索引已刷新且 `hub verify` 全部通过
- [ ] 旧组件/失效引用已清理

---

## 8. 常用命令速查

```bash
# 串口枚举
ls /dev/cu.*                         # macOS
ls /dev/ttyUSB* /dev/ttyACM*        # Linux

# 只读探测（esptool 示例）
esptool.py --port <PORT> chip_id
esptool.py --port <PORT> flash_id
esptool.py --port <PORT> read_mac
esptool.py --chip <CHIP> image_info app.bin

# 系统构建
PYTHONPATH=harness python3 -m osa compose profiles/<profile>/system.yml --build

# 接口/约定/系统验证
PYTHONPATH=harness python3 -m osa verify-interface <interface.v1>
PYTHONPATH=harness python3 -m pytest harness/tests/test_conventions.py -q
PYTHONPATH=harness python3 -m pytest harness/tests/test_interface_verifier.py -q
PYTHONPATH=harness python3 -m osa verify-system <profile>

# Hub 打包
PYTHONPATH=harness python3 -m osa package --component <category>/<id>
PYTHONPATH=harness python3 -m osa package --system <name>
PYTHONPATH=harness python3 -m osa hub index
PYTHONPATH=harness python3 -m osa hub verify
```

---

## 9. 术语表

| 术语 | 含义 |
|---|---|
| SoC | 芯片本身（CPU、外设控制器、引脚复用等） |
| Board / Platform | 具体板子及板级引脚、器件、供电、接口映射 |
| Controller driver | 面向 SoC 外设控制器的驱动，如 GPIO/I2C/UART/SPI |
| Device driver | 面向外设芯片的驱动，如摄像头、传感器、显示屏 |
| Interface | 跨组件/跨平台的接口契约（`*.v1.yml` + 公共头） |
| Component | 可独立装配、声明 provides/requires 的软件单元 |
| Service | 建立在接口之上的系统服务，如 FAT32、VFS |
| Profile | 某系统/平台的组件装配、构建参数与验证期望 |
| Family | 一类运行形态，如 baremetal、microkernel |
| Bring-up | 新硬件从通电、通信到基本功能跑通的调试过程 |
| Degraded mode | 可选外设失败时保持核心/控制台可用的降级运行方式 |

---

## 10. 板级案例：Luckfox Pico Mini（RV1103，ARMv7-A 微内核）

该案例用于说明如何把 ARMv7-A 微内核底座从 QEMU virt 推进到真实 microSD 启动板：
先从官方 SDK 确认 SoC/时钟/引脚事实，再把启动资产（SPL、U-Boot、分区 env）与
OS-Anything 固件组合为一条可烧录的 `sdcard.img`。

### 10.1 硬件与启动链

- SoC：Rockchip RV1103（rv1106 系列），单核 Cortex-A7（ARMv7-A），64 MiB DDR，无 SPI NAND。
- 启动介质：microSD，SDMMC0（DW MSHC @ `0xffaa0000`，4-bit，IDMAC DMA）。
- 调试串口：UART2 @ `0xff4c0000`，115200 8N1，M1 引脚复用（GPIO1_B2/B3）。
- 中断/定时：GIC-400（GICD `0xff1f1000`、GICC `0xff1f2000`）；ARM generic timer
  使用 secure physical timer PPI 13（INTID 29）。
- 启动链：BootROM → 新 IDB（DDR init + SPL）→ SPL 从 env 读取 `blkdevparts` 找到
  `uboot` 分区 → 加载 U-Boot FIT → U-Boot `fatload mmc 1:5 0x02000000 firmware.bin`
  → `go 0x02000000` 进入 OS-Anything。
- U-Boot 开启 `CONFIG_SYS_THUMB_BUILD`，`go` 会把入口地址 bit0 置 1，因此
  `components/boot/boot-luckfox-pico-mini/src/startup.S` 的 `_start` 是 Thumb stub，
  再 `bx` 切到 ARM 态 `_arm_start`。

### 10.2 分区与 U-Boot env

| 偏移 | 大小 | 名称 | 内容 |
|---|---|---|---|
| 0 | 32 KiB | env | U-Boot env（CRC32 + `blkdevparts`） |
| 32 KiB | 512 KiB | idblock | 新 IDB：DDR 19760 B + 自编译 SPL 157850 B（2048 对齐） |
| 544 KiB | 480 KiB | uboot | U-Boot FIT（LZMA 外部数据 + digest，186368 B < 256 KiB） |
| 1 MiB | 7 MiB | oafs | OAFS2 快照区 |
| 8 MiB | 48 MiB | fat | FAT32，根目录放 `firmware.bin`（约 394 KiB） |
| 56 MiB | 32 MiB | ext2 | ext2，放 `/bin` 与启动测试文件 |

env 行：

```text
blkdevparts=mmcblk1:32K(env),512K@32K(idblock),480K(uboot),7M(oafs),48M(fat),32M(ext2)
```

U-Boot 默认 `bootcmd`：

```text
mmc dev 1; fatload mmc 1:5 0x02000000 firmware.bin && go 0x02000000
```

### 10.3 构建与烧录

```bash
osa build --system luckfox-pico-mini-microkernel
# 输出：out/luckfox-pico-mini-microkernel/0.1.0/metal/image/sdcard.img
#       out/luckfox-pico-mini-microkernel/0.1.0/metal/image/LOAD.txt

# USB Maskrom 直刷（无需拔插 microSD）
osa flash --system luckfox-pico-mini-microkernel
```

`osa flash` 根据 platform/profile 的 `flash.method` 选择后端（Luckfox 为
`rockchip-maskrom`）：检测 `2207:110c` Maskrom，按 platform 配置下载
`components/boot/boot-luckfox-pico-mini/assets/rkloader.img`，写入整张镜像，
回读校验 U-Boot 切片并默认复位；走 USB 而不需要读卡器或拔插 SD 卡。默认等待
Maskrom 10 秒，可用 `--method`、`--timeout`、`--image`、`--loader`、
`--option KEY=VALUE`、`--no-verify`、`--no-reset` 调整。

烧录后端是可扩展的：在 `harness/osa/flash/backends/` 新增一个继承
`FlashBackend` 的模块并调用 `register_backend()`，在对应 `platform.yml` 写
`flash.method` 即可接入新方式（例如 Allwinner FEL、ESP32 esptool 等）；也支持
`OSA_FLASH_PLUGINS=module1,module2` 加载仓库外后端。loader 的来源与补丁细节见
`components/boot/boot-luckfox-pico-mini/assets/README.md`。

烧录：`dd if=sdcard.img of=/dev/rdiskN bs=1m conv=fsync`（macOS，注意先卸载），
Linux 为 `/dev/sdX`。镜像布局、校验方式和预期串口输出见
`profiles/luckfox-pico-mini-microkernel/README.md` 与构建产物 `LOAD.txt`。

### 10.4 关键驱动与踩坑记录

- ARMv7-A 底座：短描述符页表（1 MiB 内核/MMIO 身份映射 + 用户 2 MiB 区域 4 KiB
  按需页）、GICv2、ARM generic timer、UART2 用 `uart-dw-apb` 动态 base/24 MHz。
- RV1106 SDMMC（`sdmmc-rv1106`）按 Rockchip Linux 驱动复刻 quirk：
  - 每个请求前等待 `STATUS bit2`；
  - 每请求复位 CTRL/FIFO/DMA 并重新初始化 IDMAC；
  - 写命令前 `BYTCNT=0`；
  - 写 IDMAC 在真实数据描述符后追加一个 count=8、同缓冲区的尾部描述符；
  - 写完成可由 `IDSTS.TI/RI` 或 `RINTSTS.DATA_OVER` 触发；
  - 写完成后用 CMD13 轮询卡片回到 TRAN 状态。
- SD 驱动通过 `block.v1` 由 `vfs` 内嵌链接，EL0 把 SDMMC 映射到 `0x48600000`，
  DMA 缓冲/描述符各占 4 KiB 对齐单页并用 `mk_phys` 取物理地址。
- 新 IDB 内的 SPL 需使用自编译产物并开启 `CONFIG_ROCKCHIP_UART_MUX_SEL_M=1`，
  才能从 UART2 M1 输出 SPL 日志；U-Boot FIT 用 SDK 官方 ITS（LZMA、`digest` 节点、
  `rollback-index`/`signature`）经 `tools/mkimage -f u-boot.its -E -p 0x1000` 生成，
  手工 gzip 缺 `digest` 会导致 SPL 无法加载 U-Boot。
- ARMv7-A 关键修复：MMU 身份映射计算 MMIO 区末端时用 64 位（`0xff000000 + 0x01000000`
  在 32 位下溢出为 0，会漏映射 UART/GIC）；ARMv7 generic counter 用
  `mrrc p15, 0, ... c14` 读物理计数器；Luckfox 用 secure physical timer PPI 13
  （INTID 29，24 MHz，TVAL=24000 对应 1000 Hz）与 UART2 SPI 27（INTID 59）。
- BUG 规避经验：SPL/U-Boot 需要 env 分区中的 `blkdevparts` 才认识第 5 分区（FAT32）；
  不写 env 或 env CRC 错误会导致 `fatload mmc 1:5` 找不到分区。
- 真机日志排查顺序：先看 U-Boot 是否打印 `mmc dev 1`/`fatload` 成功，再看内核
  启动横幅与 GIC/timer 初始化，最后看 `/fat`、`/ext2` 读写与 shell 输入。
- DesignWare APB UART（`uart-dw-apb`）在 TX busy 时写 `LCR` 会触发 busy-detect
  （`IIR[3:0]=0x7`）并可能忽略写入；驱动需先等 `LSR.TEMT`、写后回读校验 LCR 并读
  `USR`（`0x7c`）清除 busy-detect，否则 UART IRQ 会持续重复触发、用户态被中断风暴卡死。

### 10.5 真机问题记录（现象 → 根因 → 解决）

| 现象 | 根因 | 解决 / 验证 | 记录位置 |
|---|---|---|---|
| SPL 不加载 U-Boot / FIT 校验失败 | 手工 gzip 打包缺少 FIT `digest` 节点，或压缩方式不符合 SDK SPL 预期 | 使用 SDK 官方 `u-boot.its`（LZMA、`digest`、`rollback-index`/`signature`）经 `tools/mkimage -f u-boot.its -E -p 0x1000` 生成；`uboot.img` 186368 B | `components/boot/boot-luckfox-pico-mini/assets/README.md` |
| SPL 阶段串口无输出 | SDK 预编译 SPL 未按 UART2 M1 选择 UART mux | 自编译 SPL，`.config` 设置 `CONFIG_ROCKCHIP_UART_MUX_SEL_M=1`，重新生成新 IDB（DDR + 自编译 SPL） | 同上 |
| 内核打印 `ram=64 MiB cpus=1` 后卡死，UART/GIC 无输出 | `mmu_fill_kernel_map()` 计算 MMIO 区末端 `0xff000000 + 0x01000000` 在 32 位溢出为 0，导致 `0xff000000..0xffffffff` 未映射 | 末端与对齐计算改用 64 位 `unsigned long long`，限制到 `0x100000000ULL` | `components/kernel/mmu-armv7a/src/mmu_armv7a.c` |
| 计时/时间戳异常或提前/延迟触发 | `cpu_counter_read()` 读的是虚拟计数器（`mrrc p15, 1, ... c14`），与 secure physical timer PPI 13（INTID 29）不一致 | 改为 `mrrc p15, 0, ... c14` 读物理计数器；确认 CNTFRQ=24MHz，1000Hz 对应 TVAL=24000 | `components/kernel/cpu/src/arm/cpu_arm.c`、`components/boot/boot-luckfox-pico-mini/src/boot.c` |
| 只能拔卡用读卡器烧录，USB Maskrom 写不了 SD | SDK 默认 usbplug 未初始化 RV1106 SDMMC0 引脚/CRU 时钟 | 基于 `rv1106_usbplug_v1.06.bin` 打 4 处补丁（`0x614` 返回 0、`0x88d8` 跳 hook、`0x2d40` 92B SDMMC0 初始化 hook、`0xc6f8` 描述符字节），重新打包 legacy RKBOOT `rkloader.img`；补丁与来源已逐字节记录，`harness/tools/make_rkloader.py` 可复现 sha256 `59c9bc60...` | `components/boot/boot-luckfox-pico-mini/assets/README.md`、`harness/tools/make_rkloader.py` |
| 进不了 Maskrom / 无法检测 `2207:110c` | USB-TTL 的 VCC/3.3V 反供电，只拔 USB-C 并未真正断电；BOOT 未被采样 | 断开 USB-TTL/Hub 供电（或只保留 TX/RX/GND），按住 BOOT 再给 USB-C 上电约 2 秒后松开；确认 `2207:110c` | `profiles/luckfox-pico-mini-microkernel/README.md` |
| 串口抓日志 0 字节 / `Resource busy` | 主机 `minicom` 占用 `/dev/tty.wchusbserial141400` | 关闭占用串口的进程后再打开 `/dev/cu.wchusbserial141400` | 排查记录 |
| `osa flash` 下载 loader 成功、`READ_STORAGE` 正常，但首条写入卡死、loader 无响应 | Rockchip BOT 协议 `CBWCB.dwAddress`/`usLength` 需大端字节序（rkdeveloptool 的 `EndianU32_LtoB/EndianU16_LtoB` 在主机上也会交换）；按小端打包导致扇区数被放大，loader 等待剩余数据 | 改为 `struct.pack_into(">I", ...)` / `(">H", ...)` 大端打包；回读校验 U-Boot 切片并复位 | `harness/osa/flash/backends/rockchip_maskrom.py` |
| Loader 已运行但 USB 描述符 `bcdUSB bit0` 仍为 0，按位判断一直显示 Maskrom | RV1106 usbplug 保持同一 VID:PID 且未翻转描述符 bit0 | loader 下载后按 VID/PID 重新打开并探测 `READ_STORAGE`，不依赖 `bcdUSB bit0` | `harness/osa/flash/backends/rockchip_maskrom.py` |
| 系统启动到 `[init] ipc call/reply ok` 后卡住；dump 显示某任务 PC 冻结、timer tick 仍增长 | console 初始化在 UART TX busy 时写 `LCR`，触发 DesignWare busy-detect（`IIR=0xC7`，low nibble `0x07`）；驱动未读 `USR` 清中断，IRQ59 持续拉高导致中断风暴，所有用户任务都被饿死 | `uart-dw-apb` 写 LCR 前等 `LSR.TEMT`、写后回读校验、读 `USR(0x7c)` 清 busy-detect；`serial_rx_irq_enable`/`serial_getc` 同样处理 `IIR=0x07` | `components/drivers/uart-dw-apb/src/uart_dw_apb.c` |
| 加了大量内核 IPC/syscall trace 后，sleep 看似等了 ~10000 tick、shell 输出半截 | 调试打印本身改变了时序/中断占用（且早期镜像叠加过多 trace），并非定时器频率错误；定时器实测 1000Hz | 移除临时 trace，只保留正常日志；干净镜像真机启动到 `oa>`，`ticks/help/ps/services/sleep/ls/cat` 均正常 | 本轮排查记录 |

最终干净镜像（真机 `osa flash` 烧录 + 回读校验 + 串口验证通过）：

- `out/luckfox-pico-mini-microkernel/0.1.0/metal/image/sdcard.img`
- sha256 `f511da21c19b475870329cfda506a4a05c5f95ebafb24dbc62b55d460d589316`
- QEMU 验证 125/125；`hub verify` 全通过（包数量随 `hub/` 更新，可用 `osa hub` 查看）。
- 烧录注意：USB-TTL 的 VCC 会给板子反供电，仅拔 USB-C 无法真正断电；进 Maskrom
  需断开 USB-TTL/Hub 供电（或仅用 USB-C 供电），按住 BOOT 上电约 2 秒后再松开。

## 11. 板级案例：MangoPi MQ-Dual（Allwinner T113-S3，ARMv7-A 微内核）

### 11.1 硬件与启动链

- SoC：Allwinner T113-S3（sun8iw20p1 / R528），双核 Cortex-A7（ARMv7-A，支持
  SMP），128 MiB DDR3 @ `0x40000000`。
- CPU/SMP：CPU0 + CPU1。`boot-t113-s3` 提供 `oa_smp_platform_start_cpu()`，按上游
  R528 PSCI 序列写 `R_CPUCFG+0x1c8` soft entry（`0x070005c8`）、CPUX reset ctrl
  `0x09010000` bit1 与 `CTRL_REG0 0x09010010` bit1 释放 CPU1；内核 MMIO identity
  map 额外映射 `0x07000000` 与 `0x09000000` 各 1 MiB。`smp-armv7a` 为 CPU1 设置
  `ACTLR.SMP`、独立 16 KiB 栈、MMU、VBAR/每核 `TPIDRPRW` 异常 scratch、GIC CPU
  接口、CNTV 虚拟定时器和 SGI 1 IPI，并提供递归 BKL；`exception-armv7a` 使用
  `TPIDRPRW(c13,c0,4)` 保存 per-CPU 异常临时现场；microkernel ARM32 IRQ 入口按
  `cpu_id()` 区分 CPU1 调度路径。`init`/`console`/`clock`/`vfs` 在 CPU0，
  `worker`/`shell` 固定到 CPU1，shell `spawn` 的普通任务在 CPU0 运行。
- Cache/MMU：`mmu-armv7a` 统一开启 `SCTLR.C/I`（`ACTLR.SMP=1`），开启前整核
  D-cache clean+invalidate、`ICIALLUIS`/`BPIALLUIS`；`TTBR0[6:0]` 设置页表遍历
  属性 `0x6a`（Inner/Outer WBWA、Inner Shareable，等价 Linux `TTB_FLAGS_SMP`），
  使 SMP 下硬件页表遍历与 D-cache 一致。`mmu_cache_clean_invalidate_all()` 使用
  CLIDR/CCSIDR 遍历各级 cache；释放 CPU1 前 CPU0 先 clean+invalidate 发布全局状态。
- TLB shootdown：`aspace-armv7a` 使用 8-bit ASID（`CONTEXTIDR`）和 `g_asid_cpus`
  记录曾运行各 ASID 的 CPU；页表修改调用 `g_tlb_hook(asid, remote_mask)`，微内核
  使用与 ARM64 相同的通用 `g_tlb_pending` bitmap + `OA_MK_IPI_TLB`（SGI2）；
  `irq_entry` 在 CPU0/CPU1 统一走 `tlb_flush_pending()`，ARMv7 执行本地
  `TLBIASID`；地址空间切换只写 `TTBR0`/`CONTEXTIDR`（不再全量刷新 TLB），销毁
  时先失效 ASID 再回收。ELF 加载后的代码 D-cache clean 只遍历页表中实际映射的页，
  避免在代码/数据区空洞上执行按 MVA 的 cache 维护而触发缺页。
- 调试串口：UART0 @ `0x02500000`（PE2 TX / PE3 RX，115200 8N1），GIC SPI 2
  （INTID 34）；复用 `uart-dw-apb`（已含 busy-detect 修复）。
- 中断控制器：GIC-400，GICD `0x03021000` / GICC `0x03022000`（复用 `gic-v2`）。
- 定时器：ARM generic timer 虚拟定时器 PPI 11（INTID 27，CNTFRQ=24MHz），复用
  `timer-arm-generic`。
- 存储：SMHC0 @ `0x04020000`（4-bit，PF0..PF5，PIO FIFO），`sdmmc-t113` 在 EL0
  通过 `mk_map_device()` 映射 CCU 页（`0x02001000`）完成 400kHz 初始化与 24MHz
  切换，设置 `SAMP_DL.SW_EN` 并执行 HWRST 卡复位。
- 启动固件：预编译 `components/boot/boot-t113-s3/assets/u-boot-sunxi-with-spl.bin`
  （全志 2023.01-rc4 U-Boot，`sun8i-t113-mangopi-dual`，SPL 0x6000 B + legacy
  uImage U-Boot load/entry `0x42e00000`），写入 SD 卡 8 KiB（LBA 16）。

### 11.2 SD 镜像与 FEL 直刷

- `load.kind: t113-sd` 生成 `sdcard.img`：LBA 0 DOS MBR（p1 FAT32 bootable @
  LBA 16384，p2 ext2 @ 114688，p3 OAFS2 @ 2048）、LBA 16 写入 SPL+U-Boot、
  FAT32 根目录写入 `firmware.bin` 与 legacy script `boot.scr`。
- U-Boot distro boot 扫描 mmc0 的 bootable FAT32 分区，加载 `boot.scr`：
  `fatload mmc 0:1 0x41000000 firmware.bin && go 0x41000000`。U-Boot `go` 会
  OR 入口 bit0 进入 Thumb，`boot-t113-s3` 入口先以 Thumb stub 切回 ARM SVC。
- `osa flash --system t113-s3-microkernel` 使用 `allwinner-fel` 后端：
  1. BROM FEL (`1f3a:efe8`) 读版本确认 SoC ID `0x1859`；
  2. 按 T113 SRAM swap-buffer（`0x21000 <-> 0x38000`，0x1000）上传并执行 SPL，
     通过 `fel-to-spl-thunk` 校验 eGON 头并改签名 `eGON.FEL`；
  3. 上传主 U-Boot（`0x42e00000`）并在内存镜像中打运行时补丁：静默 `printf`
     入口（避免预编译 U-Boot 的 USB 枚举调试打印阻塞 115200 串口导致 EP0
     超时），并把 `fsg_intf_desc` 的 `bInterfaceClass` 由 `0x08` 改为 `0xFF`
     防止宿主 OS 大容量存储驱动抢占接口；
  4. 向 `0x41900000` 写入 uEnv（`#=uEnv` + `bootcmd=ums 0 mmc 0`、`preboot=`、
     `bootdelay=0`），修补 SPL 头 `fel_script_address`/`fel_uEnv_length` 后执行
     U-Boot；U-Boot 导入 uEnv 并枚举 USB Mass Storage BOT 设备 (`1f3a:1010`)；
  5. 主机经 BOT/SCSI `WRITE(10)` 写入整张 `sdcard.img`，按 platform 配置的
     `verify_ranges` 用 `READ(10)` 回读校验，发送 `START STOP UNIT` 结束 UMS；
     预编译 U-Boot 不支持 `reset` 且 eject 后可能仍停在 UMS 循环，随后需手动
     断电重启/硬件复位从 microSD 启动。
- 寄存器/时钟/SD 序列参考本地 YiYiYa `duck`（`platform/t113-s3/`、
  `modules/mmc/sunxi-sdhci.c`）与 xboot `mach-t113s3`。
- 真机验证结果（MangoPi MQ-Dual + 2 GiB microSD）：FEL 写入完整 96 MiB
  `sdcard.img`（196,608 扇区，约 7.8 MiB/s）并全盘回读校验通过；断电重启后
  U-Boot 从 SD 卡加载 `boot.scr` → `firmware.bin` → `go 0x41000000`，串口出现
  `OS-Anything 0.1.0` 横幅、`platform t113-s3`、EL0 各服务日志并进入 `oa>` shell。
  双核 SMP + cache 开启镜像进一步确认：横幅为 `cpu Cortex-A7 x2 @ 1.008GHz`、
  `microkernel: ram=128 MiB cpus=2`，CPU1 依次输出
  `[oa] mk smp cpu1 enter`/`mmu ok`/`gic ok`/`cpu1 ready`/`cpu1 id 1`/`ipi ok`/
  `user cpu1`；`oa>` 下 `cpu` 返回 `[shell] cpu: 1`、`ps` 显示 shell 在 CPU1，
  内存统计为 shell 544K / vfs 272K / clock 24K / console 16K；`spawn hello`、
  `spawn leak`、`spawn rofs`、`spawn shm` 由 CPU1 shell 创建并在 CPU0 执行退出，
  跨核 IPC、共享内存与 VFS 正常，验证了 ASID TLB shootdown 与 cache 开启后的
  跨核运行路径。
- T113 FEL/UMS 调试要点：USB-TTL 的 TX/RX 必须与板子 PE3/PE2 交叉并共地；预编译
  U-Boot 的 MUSB 调试 `printf` 与宿主 mass-storage 驱动抢占接口是两个独立阻塞点，
  已分别通过上述内存补丁解决；`uEnv` 方式比依赖默认 `bootcmd_fel`/脚本路径更可靠。
- T113 SMP/cache 调试要点：CPU1 启动前必须先把 CPUX/R_CPUCFG 纳入内核 MMIO
  identity map；`TPIDRPRW` 是 CP15 `c13,c0,4`；CPU1 调用 `mmu_init(0)` 时不得重填
  共享 L1 表；ARM32 IRQ 入口须按 `cpu_id()` 判断 CPU1，否则会误走 CPU0 调度路径。
  开启 cache 时还有三个关键点：① short-descriptor `TTBR0[6:0]` 为页表遍历属性，
  必须设置成 cacheable/shareable（`0x6a`），否则页表遍历看不到 D-cache 中刚写入的
  PTE，任务加载会在首次写用户页时反复缺页；② 释放以 cache-off 启动的 CPU1 前，
  CPU0 需 clean+invalidate D-cache 发布全局变量和页表；③ 按 MVA 的 D-cache
  维护不能跨未映射空洞，ELF 加载后应先通过页表筛选已映射页再 clean，否则会在空洞
  上触发缺页并误映射额外页面。正常 SMP 启动串口顺序为 `cpu1 enter → mmu ok →
  gic ok → cpu1 ready → cpu1 id 1 → ipi ok → user cpu1`。

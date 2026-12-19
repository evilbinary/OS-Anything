# esp32-c3-watch

ESP32-C3 小手表真机 profile：baremetal kernel + LVGL 9.6.1，通过 `riscv32-esp-elf-gcc` 构建，`esptool` 烧录。

## 硬件接线（默认引脚）

### ST7789 240×240 SPI LCD

| ST7789 | ESP32-C3 GPIO | 说明 |
| --- | --- | --- |
| SCL / SCLK | GPIO4 | SPI2 SCLK |
| SDA / MOSI | GPIO6 | SPI2 MOSI |
| DC | GPIO8 | 命令/数据 |
| RST | GPIO9 | 复位（低有效） |
| BL | GPIO10 | 背光，高电平点亮 |
| CS | 不接 / 接地 | 默认 `-1`（可选 GPIO） |
| VCC / GND | 3.3V / GND | |

SPI2（`SPI_HOST=1`）、SPI mode 3、请求 60MHz（实际由 APB 80MHz 分频）、RGB565 输入。

### CST816S 电容触摸

| CST816S | ESP32-C3 GPIO | 说明 |
| --- | --- | --- |
| SDA | GPIO5 | I2C 数据（内部上拉 + 开漏） |
| SCL | GPIO7 | I2C 时钟 |
| INT | 不接 | 驱动轮询读取 |
| VCC / GND | 3.3V / GND | 7-bit 地址 `0x15` |

触摸引脚不能与任意 LCD 引脚重复；ESP32-C3 GPIO11–21 保留给 Flash / USB / UART0，不可占用。

### 引脚修改

当前无 IDF Kconfig，引脚和 SPI 频率集中在：

- `components/platform/board-esp32-c3-watch/include/board_config.h`

通过 `#ifndef` 宏定义默认值，可按板子修改，或在编译时用 `-D` 覆盖。

### USB

- 日志控制台使用 ESP32-C3 内置 **USB Serial/JTAG**（GPIO18/19，`components/drivers/usb-serial-jtag`）
- 默认烧录口：`/dev/cu.usbmodem141201`（macOS，设备名可能变化，按实际 `ls /dev/cu.usb*` 调整）
- 若无法识别串口：按住 BOOT 再点按 RESET 进入下载模式

## 构建

在仓库根目录执行（使用仓内 `riscv32-esp-elf-gcc`，不走 ESP-IDF CMake）：

```bash
PYTHONPATH=harness python3 -m osa compose profiles/esp32-c3-watch/system.yml --build
```

产物：

```text
out/esp32-c3-watch/0.1.0/metal/image/
├── firmware.bin        # 合并后的 flash 镜像（bootloader + 分区表 + app）
├── firmware.elf        # 应用 ELF
├── app.bin             # app 分区镜像（偏移 0x10000）
├── bootloader.bin      # 偏移 0x0
├── partition-table.bin # 偏移 0x8000
├── manifest.yml
└── LOAD.txt
```

Flash 分区表（`components/boot/boot-esp32-c3/partitions.csv`）：

| 分区 | 偏移 | 大小 |
| --- | --- | --- |
| bootloader | 0x0 | — |
| partition-table | 0x8000 | — |
| nvs | 0x9000 | 0x6000 |
| phy_init | 0xf000 | 0x1000 |
| factory (app) | 0x10000 | 0x300000（3MB） |

## 烧录

```bash
esptool.py --chip esp32c3 -p /dev/cu.usbmodem141201 -b 460800 \
  write_flash 0x0 out/esp32-c3-watch/0.1.0/metal/image/firmware.bin
```

只更新 app 时可单独烧 `app.bin` 到 `0x10000`。

## 串口日志

打开 `/dev/cu.usbmodem141201`（115200）后可看到启动日志，正常应包含：

```text
[watch] boot OS-Anything esp32-c3-watch
[watch] lcd st7789 240x240
[watch] touch cst816s
[watch] lvgl ready
[watch] wifi init mode=scan
[watch] proc spawn ui pid=1
[watch] proc spawn net pid=2
[watch] proc spawn monitor pid=3
[watch] proc spawn shell pid=4
[watch] proc ui online
[watch] proc net online
[watch] proc monitor online
[watch] proc shell online
osa> 
```

启动后屏幕先显示 3 秒 OSA 启动 Logo（旋转圆环 + 进度条），随后进入 Clock 表盘。页面自动轮播默认关闭。

### 串口 Shell 命令

通过 USB 串口输入命令，提示符为 `osa>`：

```text
help
page <clock|stopwatch|calendar|calc|wifi|system|next|prev>
auto <on|off|status>
wifi <on|off|scan|list|status|auto on|off|connect <ssid> [password]|disconnect>
ps
sys
```

- `page` 打开指定页面或切到下一页/上一页（`next` / `prev`）
- `auto on` 开启页面自动轮播（每 3 秒一页），`auto off` 关闭，默认关闭
- `wifi` 子命令控制 WiFi 开关、扫描、AP 列表、自动扫描、连接与断开
- `ps` 显示进程表（PID、状态、CPU、调度 ticks、内存、名称）
- `sys` 显示运行时间、当前页面、自动轮播和 WiFi 状态

## 多进程

- 通用内核（`components/kernel/kernel/src/kernel.c`）负责进程运行时初始化：`process_init`、`sched_reset_pid`、100Hz 定时器、trap 分发（`ecall`/中断/故障）、进程启动和调度。
- `components/platform/board-esp32-c3-watch/src/board_watch.c` 只做 LCD/触摸/LVGL/网络初始化。
- `components/user/watch/src/watch_proc.c` 导出应用入口 `oa_app_start()` 以及 `ui`、`net`、`monitor`、`shell` 四个进程入口符号（符号入口，不使用 embedded image）；内核侧用 `sched_pick_pid()` 轮转调度。
- ESP32-C3 的 `mtvec` 使用 256 字节对齐的 32 项向量表（异常入口 0、中断入口 `mcause*4`）。

## 功能与操作

- 启动 OSA Logo（3 秒，旋转圆环 + 进度条）后进入表盘
- 表盘：大号时间、日期/星期、秒进度环和 WiFi 状态
- 6 个页面：Clock / Stopwatch / Calendar / Calculator / WiFi / System；通过串口 shell `page` 切换，`auto on` 开启每 3 秒自动轮播（默认关闭）
- Stopwatch 自动计时并可点击 `RESET`；Calculator 支持 `0-9`、`+ - * /`、`=`、`C`
- WiFi 页面支持 `SCAN`、`CLEAR`、WiFi 开关、自动扫描开关和 AP 选择；网络进程启动后会自动周期扫描（默认 10 秒）
- WiFi 驱动骨架（`components/drivers/wlan-esp32c3`）实现通用 `wlan.v1` ABI（`system/shared/drivers/wlan.v1.yml`、`components/common/include/wlan.h`），后续 ESP32/其他平台可复用同一接口接入真实 WiFi

## 相关文件

- `profiles/esp32-c3-watch/system.yml`
- `system/platforms/esp32-c3-watch/platform.yml`
- `components/boot/boot-esp32-c3/`（启动入口、QEMU/Flash 链接脚本、分区表）
- `components/drivers/display-st7789/`（LCD 驱动）
- `components/drivers/touch-cst816s/`（触摸驱动）
- `components/drivers/usb-serial-jtag/`（USB 日志驱动）
- `components/drivers/wlan-esp32c3/`（ESP32-C3 `wlan.v1` 驱动骨架）
- `system/shared/drivers/wlan.v1.yml`、`components/common/include/wlan.h`（通用 WLAN ABI）
- `components/platform/board-esp32-c3-watch/`（板级初始化和 watch 进程入口）
- `components/kernel/kernel/`（通用内核与 riscv32 进程运行时）
- `components/user/watch/`（LVGL watch 应用与串口 shell）
- `components/thirdparty/lvgl/`（仓内 LVGL 9.6.1）

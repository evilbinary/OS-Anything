# rpi5

Raspberry Pi 5 / BCM2712 微内核 bring-up 目标（family: microkernel，boot-rpi5 直载）。

## 构建

```bash
PYTHONPATH=harness python3 -m osa compose profiles/rpi5/system.yml --build
```

产物：

```text
out/rpi5/0.1.0/metal/image/firmware.elf
out/rpi5/0.1.0/metal/image/firmware.bin
out/rpi5/0.1.0/metal/image/kernel8.img
out/rpi5/0.1.0/metal/image/config.txt
```

## 放进 Pi 5 启动分区

Pi firmware 用 `kernel8.img`，加载地址是 `0x80000`：

```bash
cp out/rpi5/0.1.0/metal/image/kernel8.img .
cp out/rpi5/0.1.0/metal/image/config.txt .
```

生成的 `config.txt`：

```ini
# OS-Anything Raspberry Pi 5
arm_64bit=1
kernel=kernel8.img
kernel_address=0x80000
enable_uart=1
```

把 `kernel8.img` 和 `config.txt` 放到 boot 分区。启动使用：

```text
bcm2712d0-rpi-5-b.dtb
```

串口参数：`115200 8n1`，UART10 / PL011 `0x10_7d001000`。固件已经配好
IBRD/FBRD，内核只重设 LCR_H/CR，保留固件分频，否则真机会输出乱码。

## 预期输出

```text

   ____  _____     _
  / __ \/ ____|   / \
 | |  | | (___   / _ \
 | |__| |\___ \ / ___ \
  \____/|_____//_/   \_\

OS-Anything 0.1.0
system   rpi5
project  https://github.com/evilbinary/OS-Anything
author   evilbinary <rootntsd@gmail.com>
board    Raspberry Pi 5 Model B (BCM2712)
firmware Pi firmware + BL31
cpu      Cortex-A76 x4 @ 2.4GHz
memory   ... MiB usable
timer    54 MHz
platform rpi5
uart     PL011 UART10 115200 8n1
boot     kernel8.img @ 0x80000

[oa] microkernel: boot
[    0.000000] [INFO] microkernel: ram=... MiB cpus=4
[oa] rpi5 bcm2712 bring-up
[oa] uart 0x107d001000 firmware baud 8n1
[oa] gic 0x107fff9000 cntv irq 27
[oa] pcie status 0x... link 1 init 0
[oa] pcie rp1 id 0x11de4
[oa] rp1 msix vectors 61
[oa] rp1 uart periphid 0x11 gpio14 0x... gpio15 0x... pad14 0x...
[oa] mmc capacity=...
[oa] mmc read ok
[oa] rtc bcm2836 1970-01-01 00:00:00
[oa] microkernel: task console pid=...
...
[oa] microkernel: ipc ready, entering user mode
[console] microkernel console online
[clock] microkernel clock online
[display] bcm2712 hdmi0 ...x... bpp ... pitch ... fmt ... fb 0x... size 0x...
[display] bcm2712 fill ok
[display] microkernel display online
[display-test] ...x... bpp ... pitch ...
[display-test] move test start
[display-test] fps ... frames ... ticks ...
[net] rp1-gem mac 02:00:00:00:00:01 link 1 speed ... duplex ...
[net] rp1-gem mid 0x... phy 1 addr ... id 0x... bmsr 0x... stat19 0x...
[net] rp1-gem online
[net-test] mac 02:00:00:00:00:01
[net-test] link up speed ... duplex 1
[net-test] tx 4 0 0
[net-test] rx frames ...
[net-test] stats ...
[net-test] done
[dev] starting
[dev] lwip 192.168.1.250/24 gw 192.168.1.1 port 9004 ready
...
[init] microkernel service manager
```

RP1 探测行里 PeriphID 应为 `0x11`，说明 RP1 寄存器窗口
（PCIe2 非预取窗口 `0x1f00000000`）已经可用。

EL0 `console` 不再直接操作 PL011 寄存器：它声明 `requires: [serial.v1]`，
构建时链接 `uart-pl011` 的 user 实现，通过 `serial_*` 收发。输入中断由
内核注册 UART10 IRQ 152，PL011 侧使能 `RXIM|RTIM` 并设置 FIFO 阈值。

EL0 `system/display` 通过 `requires: [display.v1]` 直接链接 `display-bcm2712`
的用户态驱动，不再经过 display 专用 syscall：内核只提供通用机制，profile
生成的 app MMIO 资源把 mailbox 页 `0x107c013000` 映射到 `0x48600000`，
驱动用 `mk_map_phys()` 映射固件返回的 framebuffer，用 `mk_cache_flush()`
负责 mailbox/framebuffer 的 DMA cache 一致性，并通过 `MK_EP_DISPLAY` IPC
向客户端提供 info/fill/flush/set_mode。

`system/dev` 是开机自启动的 EL0 开发用 HTTP 服务：它链接第三方 lwIP 2.2.1
（`components/thirdparty/lwip`，构建时从官方/镜像 URL 下载源码，NO_SYS=1
单线程 raw API 移植），通过 `net.v1` 驱动 rp1-gem，使用固定地址
`192.168.1.250/24`、网关 `192.168.1.1`、端口 `9004`（网线直连 Mac 时给对端网卡配
`192.168.1.2/24` 即可，见 YiYiYa devd 的直连用法）。常用操作：

```text
curl http://192.168.1.250:9004/
curl -T kernel8.img http://192.168.1.250:9004/fat/kernel8.img
curl http://192.168.1.250:9004/fat/kernel8.img -o kernel8.img
curl http://192.168.1.250:9004/md5//fat/kernel8.img
curl -X POST -d ps http://192.168.1.250:9004/run
curl -X POST -d 'spawn net-test' http://192.168.1.250:9004/run
curl -X POST -d 'kill 12' http://192.168.1.250:9004/run
curl -X POST http://192.168.1.250:9004/reboot
```

HTTP 路径直接映射 VFS 路径（SD 卡 FAT32 为 `/fat`，ext2 为 `/ext2`）；PUT
直接覆盖目标文件并返回 MD5/大小，POST `/reboot` 通过 PSCI SYSTEM_RESET 复位。

## SD 卡与用户程序

SD 卡的 FAT32 分区会挂载到 `/fat`（支持 MBR 分区表、superfloppy 和旧的 QEMU
固定 LBA 布局）。启动后可直接查看和读写：

```text
oa> ls /fat
oa> cat /fat/config.txt
```

`/fat/bin` 里若放的是 Linux/树莓派用户态程序（例如 YiYiYa 的 `logo`、
`ls`、`wl-teapot`），OS-Anything 的 `loader-elf` 会拒绝加载，shell 打印
`[oa] microkernel: loader failed for ...` 和 `[shell] exec error` 后回到
提示符，不会停机。OS-Anything 用户程序需使用 `libuser` + `user.ld` 编译
（静态 ELF，代码 `0x48000000`、数据 `0x48500000`，单次 exec 上限 256KB）。

## 当前范围

```text
microkernel + EL0 console(serial.v1)/clock/init/vfs/shell
boot-rpi5
MMU 高低地址映射（含 Pi5 低地址内核可缓存映射、RP1 窗口）
PL011 UART10
GIC-400
ARM generic timer CNTV / GIC PPI 11（INTID 27）
pcie-brcm（BCM2712 PCIe2 根复合体：链路、配置空间 8/16/32 位访问、能力链表、BAR 分配、outbound/inbound 窗口、RP1 配置空间）
rp1（RP1 南桥核心：BAR0 MSI-X/BAR1 外设/BAR2 SRAM、DMA/MIP0 inbound 窗口、MIP0 host 掩码、MSI-X 向量表项启用/屏蔽/ACK）
board-rpi5（platform 组件，kernel domain oa_board_init：PCIe2/RP1 探测与 MSI-X 初始化 + RTC 探测 + microSD 容量/首扇区）
RP1 窗口探测（UART PeriphID、GPIO14/15、PADS14）
sdhci-bcm2712（BCM2712 SDIO1 microSD SDHCI PIO，CSD 容量解析 + 扇区读/写）
rp1-gem（EL0 用户态 RP1 Cadence GEM 以太网驱动：RP1 时钟、PHY/MDIO、64 位 DMA 环、原始帧轮询，net.v1）
system/net（EL0 net 服务：直接链接 rp1-gem 驱动，通过 net.v1 IPC 提供 MAC/link/info/stats 与原始帧收发）
net-test（网络测试应用：通过 net.v1 IPC 客户端查询信息、发送广播以太测试帧并轮询接收帧）
lwip（第三方 lwIP 2.2.1 EL0 端口：third_party.urls 自动下载源码，NO_SYS=1 raw API + net.v1 netif，提供 tcpip.v1）
system/dev（EL0 开发 HTTP 服务：GET/PUT 文件、/md5、/run 与 /reboot，link lwIP，开机自启动）
rtc-bcm2836（BCM2836 风格 tick→日历软件 RTC，rtc.v1）
display-bcm2712（BCM2712 EL0 用户态显示驱动：mailbox 查询 EDID 原生模式、HDMI0/HDMI1 帧缓冲申请/映射、填充/刷新，display.v1）
system/display（EL0 display 服务：直接链接 display-bcm2712 驱动，启动填充并刷新屏幕，通过 IPC 提供 info/fill/flush/set_mode）
display-test（屏幕测试应用：通过 display.v1 IPC 客户端读取显示信息，黑底绿方块移动并统计 FPS）
EL0 VFS FAT32 挂载 /fat（MBR/superfloppy 探测，扇区与读簇位置缓存）
klog（内核日志组件：klog_info/warn/error/debug，带单调时间戳和级别）
```

Pi5 已通过 PSCI 启动 4 核（CPU0~3）；RP1 BAR inbound 窗口、MIP0 与
MSI-X 向量表已初始化（`rp1.v1`），GEM/SDHCI 仍使用轮询模式；mailbox 由
EL0 `system/display` 使用，GEM 由 EL0 `system/net` 使用，lwIP 由 EL0
`system/dev` 使用，GPIO 驱动还没接入。

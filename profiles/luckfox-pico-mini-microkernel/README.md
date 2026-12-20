# Luckfox Pico Mini（RV1103）microSD 烧录与启动说明

本 profile 面向 **Luckfox Pico Mini A（RV1103，无 SPI NAND）**，使用 microSD 卡启动
Rockchip SPL + U-Boot，再加载 OS-Anything ARMv7-A 微内核。

## 硬件事实

| 项目 | 值 |
|---|---|
| SoC | Rockchip RV1103（rv1106 系列），单核 Cortex-A7（ARMv7-A） |
| 内存 | 64 MiB DDR |
| 存储 | microSD（SDMMC0 / DW MSHC @ `0xffaa0000`，4-bit，IDMAC DMA） |
| 调试串口 | UART2 @ `0xff4c0000`，115200 8N1（M1 引脚复用） |
| 中断控制器 | GIC-400：GICD `0xff1f1000`，GICC `0xff1f2000` |
| 定时器 | ARM generic timer，secure physical timer PPI 13（INTID 29，24 MHz） |
| 内核入口 | `0x02000000`（U-Boot `go`） |

## microSD 分区布局

| 偏移 | 大小 | 名称 | 内容 |
|---|---|---|---|
| 0 | 32 KiB | env | U-Boot env（CRC32 + `blkdevparts`） |
| 32 KiB | 512 KiB | idblock | Rockchip 新 IDB（DDR `rv1106_ddr_924MHz_v1.10.bin` + 自编译 SPL，开启 `CONFIG_ROCKCHIP_UART_MUX_SEL_M=1`） |
| 544 KiB | 480 KiB | uboot | U-Boot FIT（LZMA 外部数据 + digest，186368 B < 256 KiB） |
| 1 MiB | 7 MiB | oafs | OAFS2 可写快照区（`/persist-*`） |
| 8 MiB | 48 MiB | fat | FAT32（`/fat`，根目录含 `firmware.bin`） |
| 56 MiB | 32 MiB | ext2 | ext2（`/ext2`，含 `/bin` 与启动文件） |

env 行固定为：

```
blkdevparts=mmcblk1:32K(env),512K@32K(idblock),480K(uboot),7M(oafs),48M(fat),32M(ext2)
```

U-Boot 的 `bootcmd`：

```
mmc dev 1; fatload mmc 1:5 0x02000000 firmware.bin && go 0x02000000
```

## 构建与烧录

```bash
osa build --system luckfox-pico-mini-microkernel
# 产物：out/luckfox-pico-mini-microkernel/0.1.0/metal/image/sdcard.img
# 校验：out/luckfox-pico-mini-microkernel/0.1.0/metal/image/LOAD.txt

# 不拔插 SD 卡：板子进 USB Maskrom (2207:110c) 后直接通过 USB 烧录
osa flash --system luckfox-pico-mini-microkernel
```

`osa flash` 使用 platform 配置的 `flash.method: rockchip-maskrom` 后端：下载
`components/boot/boot-luckfox-pico-mini/assets/rkloader.img`，写入 LBA 0 起整张
`sdcard.img`，回读校验 U-Boot 分区切片，最后复位板子。默认等待 10 秒，可用
`--method`、`--timeout`、`--image`、`--loader`、`--option KEY=VALUE`、
`--no-verify`、`--no-reset` 调整。`rkloader.img` 的 SDK 来源与 usbplug 补丁见
`components/boot/boot-luckfox-pico-mini/assets/README.md`。

macOS 烧录：

```bash
diskutil list
diskutil unmountDisk /dev/diskN
sudo dd if=out/luckfox-pico-mini-microkernel/0.1.0/metal/image/sdcard.img \
        of=/dev/rdiskN bs=1m conv=fsync
```

Linux 烧录：

```bash
sudo dd if=out/luckfox-pico-mini-microkernel/0.1.0/metal/image/sdcard.img \
        of=/dev/sdX bs=1m conv=fsync
```

UART2 接 USB-TTL（TX/RX 交叉，115200 8N1），复位后应依次看到：

1. Rockchip SPL / U-Boot 日志；
2. `fatload` 读取 `firmware.bin` 并 `go 0x02000000`；
3. `OS-Anything 0.1.0` / `platform luckfox-pico-mini` 启动横幅；
4. 微内核与 EL0 console/clock/init/vfs 服务；
5. `oa>` shell。

完整预期串口输出见构建产物中的 `LOAD.txt`（`verify.expect` 清单）。

## 已知边界

- 第一阶段 microkernel 单核，关闭 D-cache/I-cache（`SCTLR.C/I=0`）：功能可用，
  但较重的用户态计算（如 `ps`/`task_info` 格式化）会明显慢于 QEMU。
- SDMMC 驱动按轮询 + IDMAC 单扇区 CMD17/CMD24 实现，包含 RV1106 的
  `STATUS bit2`、每请求 controller reset、写 `BYTCNT=0`、写描述符尾部 quirk、
  写后 CMD13 等待程序完成等兼容处理；已可在真机读取 microSD 上的 FAT32/ext2/OAFS2。
- DesignWare APB UART 在 TX busy 时写 `LCR` 会触发 busy-detect 中断并可能忽略写入；
  `uart-dw-apb` 已等待 `TEMT`、校验 LCR 并读取 `USR` 清 busy-detect，避免 UART IRQ 风暴。
- 进入 Maskrom 时注意 USB-TTL 的 VCC 会反供电；需断开 USB-TTL/Hub 电源，或仅用
  USB-C 给板子上电并按住 BOOT 约 2 秒再松开。
- 不使用 SPI NAND；摄像头/WiFi 不在本 profile 范围内。
- 预编译启动资产见 `components/boot/boot-luckfox-pico-mini/assets/README.md`。
- 完整问题排查记录（症状/根因/修复）见 `docs/BOARD_BRINGUP.md` 第 10.5 节。

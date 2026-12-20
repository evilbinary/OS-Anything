# Luckfox Pico Mini 启动资产

本目录只保存随仓库分发、构建 `sdcard.img` 所需的**预编译启动资产**。
它们不是构建残留；构建输出全部位于 `out/`。

## idblock.img（182272 字节）

Rockchip RV1106/RV1103 新 IDB（`NEWIDB=true`，无 RC4，`RKNS` 头），包含：

- `rv1106_ddr_924MHz_v1.10.bin`（19760 字节，2048 对齐后 20480 字节）；
- 自编译 SPL `spl/u-boot-spl.bin`（157850 字节，2048 对齐后 159744 字节）：
  使用 Luckfox SDK 的 U-Boot 与 `luckfox_rv1106_uboot_defconfig` 构建，并在
  `.config` 中设置 `CONFIG_ROCKCHIP_UART_MUX_SEL_M=1`，使 SPL 的调试串口走
  UART2 M1（GPIO1_B2/B3，115200 8N1）。

格式（与 `rkbin/tools/boot_merger` 的 `create_nidb_from_files` 一致）：

```text
offset 0x000   magic "RKNS" (0x534e4b52)
offset 0x008   size_and_nimage = (2 << 16) | 384  (hash 字段偏移 384*4 = 1536)
offset 0x00c   boot_flag = 1 (SHA256)
offset 0x078   struct image_entry images[4] (每个 88 字节：size_and_off, address, flag, counter, reserved[8], sha256)
offset 0x600   SHA256(header[0:1536])
offset 0x800   DDR 镜像（2048 对齐，SHA256 写入 images[0].hash）
offset 0x5800  SPL 镜像（2048 对齐，SHA256 写入 images[1].hash）
```

`images[i].size_and_off` 的高 16 位为 512 字节扇区数，低 16 位为起始扇区号
（分别从 4、44 开始）；`address=0xffffffff`、`flag=0`、`counter=i+1`。

## uboot.img（FIT，186368 字节）

由 Luckfox SDK 的 U-Boot 源码用 `luckfox_rv1106_uboot_defconfig` 构建，并修改
`include/configs/evb_rv1106.h` 的 `CONFIG_BOOTCOMMAND`：

```c
#define CONFIG_BOOTCOMMAND \
	"mmc dev 1; fatload mmc 1:5 0x02000000 firmware.bin && go 0x02000000"
```

使用 SDK 官方 FIT 源（`u-boot.its`）打包为 **LZMA 外部数据 FIT**
（`CONFIG_SPL_FIT_IMAGE_KB=256`，体积必须小于 256 KiB）：

```bash
lzma -9 -c u-boot-nodtb.bin > u-boot-nodtb.bin.lzma
sha256sum u-boot-nodtb.bin | awk '{print $1}' | xxd -r -p > u-boot-nodtb.bin.digest
./tools/mkimage -f u-boot.its -E -p 0x1000 fit/uboot.itb
```

`u-boot.its` 包含 `uboot`（standalone，`compression = "lzma"`，`load = <0x00200000>`，
并带 `digest`/`hash` 节点）与 `fdt`（flattened device tree）两个镜像；
`configurations.conf` 带 `rollback-index`、`loadables = "uboot"`、`fdt = "fdt"`
和 `signature` 节点。手工 gzip 打包若缺少 `digest` 节点，SPL 会校验/解压失败，
无法加载 U-Boot。

## rkloader.img（241998 字节）

`osa flash --system luckfox-pico-mini-microkernel` 通过 USB Maskrom 烧录
`sdcard.img` 时先下载的 legacy RKBOOT loader（`BOOT` 头，无 RC4）。

### 原始来源

全部来自 Luckfox SDK `sysdrv/source/uboot/rkbin/bin/rv11/`：

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `rv1106_ddr_924MHz_v1.10.bin` | 19760 | `7e0bc21a84a00859aab9884e1a829fbade2f54650d088e8e019345248ad87f55` |
| `rv1106_usbplug_v1.06.bin` | 51140 | `e066d3dc8946a99f44587a348dda4f54521a79986daba3b136d1f2f9eb9c48a4` |
| `rv1106_spl_v1.01.bin` | 148028 | `b7ec278a6fbc5dcb244ad5898526fe56b8b14f9a61a078638ad430844116415c` |

其中 DDR 镜像由 vendor request `0x0471` 下载；打过补丁的 usbplug 由
`0x0472` 下载。`rv1106_spl_v1.01.bin` 只放在 legacy loader 的
`FlashBoot`（type 4）表项中，Maskrom `db` 流程不会发送 type 4 表项。

### usbplug 补丁（相对 `rv1106_usbplug_v1.06.bin`）

| 偏移 | 原始字节 | 补丁后 | 说明 |
|---|---|---|---|
| `0x0614..0x0615` | `01 20` | `00 20` | 函数 stub `movs r0,#1; bx lr` 改为 `movs r0,#0; bx lr`（返回 0） |
| `0x88d8..0x88db` | `2d e9 f0 47` | `fa f7 32 ba` | 原函数序言替换为 `b.w 0x2d40`，跳到注入的 Thumb hook |
| `0x2d40..0x2d9b` | 旧 printf 字符串区（`r: LBA=%x...`） | 92 字节 Thumb hook + 字面量池 | 见下 |
| `0xc6f8` | `02` | `00` | 描述符表标志字节 |

注入的 92 字节 Thumb hook（`0x2d40` 起）执行：

1. 保存 `r0`；
2. `0xff558040 = 0xfff01110`、`0xff558044 = 0xffff1111`：GPIO3 IOC，
   SDMMC0 `DET/D0/D1/D2/D3/CMD/CLK` 复用为 SDMMC0；
3. `0xff5581e0 = 0xfffc5554`、`0xff558100..0xff55810c = 0xffff0707`：
   配置 SDMMC0 引脚的 pull/drive；
4. `0xff3b4304 = 0x7f004000`：CRU `VICLKSEL1` 选择 24 MHz、DIV=1；
5. `0xff3b4804 = 0x38000000`：CRU `VICLKGL1` 清 gate 位，解门控 SDMMC 时钟；
6. 恢复 `r0`，执行被覆盖的原函数序言 `stmdb sp!, {r4-r9, sl, lr}`，
   再 `b.w 0x88dc` 回到原函数体。

补丁后 usbplug 的 SHA-256 为
`8a2bfa59d57f13f324484198a29697c170efdd4b4caa10d6722f56fa100498a9`。

### 打包与复现

补丁后的 usbplug 与 DDR 一起打包为 legacy RKBOOT 镜像（`BOOT` 头 + CRC32（
多项式 `0x04c10db7`），包含 `471`（DDR）、`472`（usbplug）和两个 legacy
`FlashData`/`FlashBoot` 表项。仓库附带可复现脚本：

```bash
python3 harness/tools/make_rkloader.py \
  --rkbin-dir /path/to/luckfox-pico/sysdrv/source/uboot/rkbin/bin/rv11
# 默认使用检查入仓库时的固定头部时间戳，复现：
# 59c9bc600016ffd2c37922cd1f7fc26aba613fdec9101a3990f821f920075526  rkloader.img
```

脚本会校验三个 SDK 输入文件的 SHA-256 以及补丁位置的原始字节。`rkloader.img`
同时随 `boot/boot-luckfox-pico-mini` 组件打包，供 `osa flash` 默认加载。

## env

`env.img` 不单独落盘，由 `harness/osa/families/firmware_image.py` 在组装
`sdcard.img` 时按 32 KiB 生成（首 4 字节为小端 CRC32，后跟 NUL 分隔的
`blkdevparts=mmcblk1:...`）。

## 校验

```bash
shasum -a 256 components/boot/boot-luckfox-pico-mini/assets/*.img
# 59c9bc600016ffd2c37922cd1f7fc26aba613fdec9101a3990f821f920075526  rkloader.img
# 3316cd388e131e3293e7b7266df21a60fc6063a6bf4725cd56ae766bebe16420  idblock.img
# d794e9034aac6689e859db4d8e971c05c5e1c6298bb926e82ab642ea62e453dc  uboot.img
```

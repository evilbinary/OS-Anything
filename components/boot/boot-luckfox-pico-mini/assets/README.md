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

## env

`env.img` 不单独落盘，由 `harness/osa/families/firmware_image.py` 在组装
`sdcard.img` 时按 32 KiB 生成（首 4 字节为小端 CRC32，后跟 NUL 分隔的
`blkdevparts=mmcblk1:...`）。

## 校验

```bash
shasum -a 256 components/boot/boot-luckfox-pico-mini/assets/*.img
# 3316cd388e131e3293e7b7266df21a60fc6063a6bf4725cd56ae766bebe16420  idblock.img
# d794e9034aac6689e859db4d8e971c05c5e1c6298bb926e82ab642ea62e453dc  uboot.img
```

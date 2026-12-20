# Allwinner T113-S3 启动资产

本目录保存随仓库分发、用于生成 T113 `sdcard.img` 以及 `osa flash` 通过
Allwinner FEL 直接烧录的预编译启动镜像。

## u-boot-sunxi-with-spl.bin（559268 字节）

来源：用户提供的预编译 U-Boot（`uboots/t113-s3/u-boot-sunxi-with-spl.bin`，
U-Boot 2023.01-rc4，目标 `sun8i-t113-mangopi-dual`，MangoPi MQ-Dual）。

```text
offset 0x0000   SPL（eGON.BT0，SPL 头版本 0.2，dt_name=sun8i-t113-mangopi-dual）
offset 0x8000   legacy uImage U-Boot（IH_TYPE_FIRMWARE，load/entry 0x42e00000）
```

- SPL 长度 0x6000（24576 字节），校验和符合 eGON 头。
- SD 卡/UMS 镜像中该文件写入 **8 KiB（LBA 16）** 偏移处，即标准 Allwinner
  `dd bs=1K seek=8` 布局。
- U-Boot 环境关键项：`kernel_addr_r=0x41000000`、`scriptaddr=0x41900000`、
  `boot_targets=fel mmc0 usb0 pxe dhcp`、`bootcmd=run distro_bootcmd`。
- 该 U-Boot 支持 `ums 0 mmc 0`（USB Mass Storage，VID:PID `1f3a:1010`）与
  `fastboot`；`osa flash` 通过 FEL 启动它后执行 UMS 写入整张 `sdcard.img`。
- 这份预编译 U-Boot 在 USB 枚举关键路径带同步串口调试 `printf`（115200 串口
  会阻塞 EP0 取描述符），且不支持该平台的 `reset` 命令；`osa flash` 只在 FEL
  上传的内存镜像中运行时静默 `printf` 入口并把 `fsg_intf_desc` 的
  `bInterfaceClass` 改为 `0xFF`（避免宿主 mass-storage 驱动抢占），不改动本文件。
- 通过 FEL 加载时，SPL 头 `fel_script_address`（偏移 `0x18`）写入 `0x41900000`，
  `fel_uEnv_length`（偏移 `0x1c`）写入 uEnv 长度；U-Boot 启动后导入该 uEnv 并
  直接执行 `bootcmd=ums 0 mmc 0`。

SHA-256：

```bash
shasum -a 256 components/boot/boot-t113-s3/assets/u-boot-sunxi-with-spl.bin
```

# rk3568-z96a

Sunniwell Z96A（RK3568B2 云笔电）的真机 bring-up profile。

## 当前状态

> **镜像已构建，尚未在真机串口上验证。** 下面是最小 bring-up 镜像的加载步骤；
> 第一次上机请先验证串口 + tick + eMMC 读取，不要写 eMMC。

**可以构建**一个最小 metal 镜像：

```bash
osa run --system rk3568-z96a
```

产物：

```text
out/rk3568-z96a/0.1.0/metal/image/firmware.elf
out/rk3568-z96a/0.1.0/metal/image/firmware.bin
out/rk3568-z96a/0.1.0/metal/image/LOAD.txt   # U-Boot 加载命令 + 预期输出
```

平台配置可以用 DTS 对照/刷新：

```bash
osa dts /Users/evil/Downloads/rk3568-z96a.dts \
  --check-platform system/platforms/rk3568-z96a/platform.yml

osa dts /Users/evil/Downloads/rk3568-z96a.dts \
  --emit-platform /tmp/rk3568-platform.yml \
  --base system/platforms/rk3568-z96a/platform.yml --force
```

本例的 `.dts` 没有展开 `rk3568.dtsi`，所以大部分 MMIO 地址来自 `--base` 和板级
文档；工具会把 12 条 platform-only 标成 “unverified”，而不是假装 DTS 已经验证过。

包含：

- U-Boot payload 入口 `boot-rk3568`，链接地址 `0x40000000`
- UART2 `0xfe660000`，1500000 8N1，保留 U-Boot 分频
- GICv3（GICD `0xfd400000`，GICR `0xfd460000`）
- ARM generic virtual timer，PPI 27
- eMMC DWCMSHC `0xfe310000`，SDHCI PIO 单扇区；启动时读 EXT_CSD 容量并读扇区 0
- PMM（boot memmap 动态初始化；默认使用 `0x40000000-0xC0000000` 的安全窗口）
- MMU identity mapping，RK3568 外设区 `0xc0000000-0xffffffff` 映射为 Device

串口预期：

```text
[oa] rk3568 z96a bring-up
[oa] uart2 0xfe660000 1500000 8n1
[oa] gicv3 ready
[oa] pmm ok, free pages=...
[oa] pmm alloc ok
[oa] mmu ok
[oa] emmc capacity=...
[oa] emmc read ok
[oa] timer irq 4 Hz
[oa] tick 4
[oa] tick 8
...
```

**还不是完整桌面/用户态系统**：eMMC 已能初始化和读取，但还没有进程、shell、eDP、音频、WiFi 驱动。

## 在真机上加载

不写 eMMC，先用 U-Boot 的 `loady`/`go` 验证。

1. 串口 UART2，1500000 8N1；macOS 需要 `IOSSIOSPEED`（参考 YiYiYa 的 `tools/serial-1500000.py`）。
2. 上电，在 U-Boot 倒计时里打断，进入 `=>`。
3. 让 U-Boot 等 YMODEM：

   ```text
   loady 0x40000000
   ```

4. 退出串口终端，用 YMODEM 发送：

   ```bash
   python3 /Users/evil/dev/c/YiYiYa/tools/ymodem-1500000.py \
       out/rk3568-z96a/0.1.0/metal/image/firmware.bin --loady
   ```

5. 重新打开串口，运行：

   ```text
   go 0x40000000
   ```

也可以先把 `firmware.bin` 放到 FAT 启动分区，然后：

```text
fatload mmc 0:1 0x40000000 firmware.bin
go 0x40000000
```

## 如果没输出

按顺序排查：

1. 串口是不是 UART2、1500000 8N1；macOS termios 设不了 1500000 时必须用 `IOSSIOSPEED`。
2. `loady` 是否真的写到了 `0x40000000`，大小是否等于 `firmware.bin`（约 14 KB）。
3. 当前 U-Boot 是否把 CPU 留在 EL2/EL1；`boot-rk3568` 会处理 EL2/EL3 → EL1。
4. 先确认 U-Boot 自己能在 UART2 打印；如果 U-Boot 都没输出，先修串口/波特率。
5. 如果 `go` 后立刻复位，重点查 load 地址是否与 U-Boot 保留内存冲突；备选链接地址是 YiYiYa 使用的 `0x02080000`（需要同步调整 profile/链接脚本）。

## 下一步

1. 用 U-Boot/YMODEM 验证串口 + tick + eMMC 读取
2. 接 `vfs`/`ext2`，把 shell 跑起来
3. 接 eDP（YiYiYa `duck/modules/gpu/rk3568.c`）、USB HID、RK817、WiFi/BT

## 相关文件

- `profiles/rk3568-z96a/system.yml`
- `system/platforms/rk3568-z96a/platform.yml`
- `components/boot/boot-rk3568/`
- `components/drivers/uart-dw-apb/`
- `components/drivers/gic-v3/`
- `components/drivers/timer-arm-generic-rk3568/`
- `components/drivers/sdhci-rk3568/`
- `components/platform/board-rk3568/`（板级 `oa_board_init`：bring-up 与 eMMC 读取）
- `components/kernel/kernel/`（通用 `kernel.v1` 实现）
- `components/boot/boot-rk3568/src/boot.c`（板级 boot_info 入口）

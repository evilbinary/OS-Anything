# rpi5-p0

Raspberry Pi 5 / BCM2712 的 P0 串口 bring-up 目标。

## 构建

```bash
PYTHONPATH=harness python3 -m osa compose profiles/rpi5-p0/system.yml --build
```

产物：

```text
out/rpi5-p0/0.1.0/metal/image/firmware.elf
out/rpi5-p0/0.1.0/metal/image/firmware.bin
out/rpi5-p0/0.1.0/metal/image/kernel8.img
```

## 放进 Pi 5 启动分区

Pi firmware 用 `kernel8.img`，加载地址是 `0x80000`：

```bash
cp out/rpi5-p0/0.1.0/metal/image/kernel8.img .
```

`config.txt`：

```ini
arm_64bit=1
kernel=kernel8.img
kernel_address=0x80000
enable_uart=1
uart_2ndstage=1
```

把 `kernel8.img`、`config.txt` 和 DTB 放到 boot 分区。P0 使用：

```text
bcm2712d0-rpi-5-b.dtb
```

串口参数：`115200 8n1`，UART10 / PL011 `0x10_7d001000`。

## P0 预期输出

```text
[oa] kernel
[oa] irq ready
[oa] pmm ok, free pages=...
[oa] pmm alloc ok
[oa] mmu ok
[oa] rpi5 bcm2712 bring-up
[oa] uart 0x107d001000 9216000 8n1
[oa] gic 0x107fff9000 cntp irq 14
[oa] timer irq 4 Hz
[oa] tick 4
```

## 当前范围

P0 只包含：

```text
boot-rpi5
MMU 高低地址映射
PL011 UART10
GIC-400
ARM generic timer CNTP PPI 14
```

SD 卡、GPIO、mailbox、RP1 PCIe 还没接入。

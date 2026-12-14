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
out/rpi5-p0/0.1.0/metal/image/config.txt
```

## 放进 Pi 5 启动分区

Pi firmware 用 `kernel8.img`，加载地址是 `0x80000`：

```bash
cp out/rpi5-p0/0.1.0/metal/image/kernel8.img .
cp out/rpi5-p0/0.1.0/metal/image/config.txt .
```

生成的 `config.txt`：

```ini
# OS-Anything Raspberry Pi 5
arm_64bit=1
kernel=kernel8.img
kernel_address=0x80000
enable_uart=1
```

把 `kernel8.img` 和 `config.txt` 放到 boot 分区。P0 使用：

```text
bcm2712d0-rpi-5-b.dtb
```

串口参数：`115200 8n1`，UART10 / PL011 `0x10_7d001000`。固件已经配好
IBRD/FBRD，P0 只重设 LCR_H/CR，保留固件分频，否则真机会输出乱码。

## P0 预期输出

```text
[oa] kernel
[oa] irq ready
[oa] pmm ok, free pages=...
[oa] pmm alloc ok
[oa] mmu ok
[oa] rpi5 bcm2712 bring-up
[oa] uart 0x107d001000 firmware baud 8n1
[oa] gic 0x107fff9000 cntv irq 27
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
ARM generic timer CNTV / GIC PPI 11（INTID 27）
```

SD 卡、GPIO、mailbox、RP1 PCIe 还没接入。

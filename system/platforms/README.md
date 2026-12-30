# system/platforms/

一块具体硬件/虚拟平台：arch、firmware、boot、设备列表。

```yaml
apiVersion: osa/v0
kind: Platform
id: qemu-q35
version: 0.1.0
arch: x86_64
firmware: uefi
boot: boot-uefi
acpi: true
dtb: false
devices:
  - match: pci:1af4:1001
    driver: virtio-blk
  - match: pci:1af4:1000
    driver: virtio-net
```

## 怎么串进系统

```
profile.platform = qemu-q35
  → system/platforms/qemu-q35/platform.yml
  → devices: [{match, driver}]
  → components/<driver>/component.yml
  → role: driver, protocol, matches, resources
  → family adapter:
      unikernel/monolithic: 链接进镜像
      microkernel: 放进 initrd，由 device manager 启动
```

## 平台列表

| id | arch | firmware | boot | 设备 |
|---|---|---|---|---|
| `qemu-q35` | x86_64 | UEFI | `boot-uefi` | virtio-blk/net/gpu/input |
| `qemu-virt` | arm64 | UEFI | `boot-uefi` | virtio-blk/net/gpu/input |
| `thinkpad-x1` | x86_64 | UEFI | `boot-uefi` | NVMe / e1000 / HDA / xHCI / PS2 |
| `rpi5` | arm64 | Pi firmware + BL31 | `boot-rpi5` | 真实 Raspberry Pi 5/BCM2712：PL011 UART10 / GIC-400 / generic timer / PCIe2 + RP1 / SDHCI / RP1 GEM / mailbox HDMI / RP1 GPIO/PWM |
| `visionfive2` | riscv64 | OpenSBI | `boot-opensbi` | MMC / USB HID |
| `stm32f407` | arm | baremetal | `boot-stm32` | USART2 / GPIOA |
| `arm64-virt-qemu` | arm64 | baremetal | `boot-arm64-virt` | PL011 / GICv2 / ARM generic timer / MMC / USB HID（QEMU 无 Pi 5/BCM2712 机器模型，用 `-M virt,gic-version=2`） |
| `rk3568-z96a` | arm64 | U-Boot | `boot-rk3568` | Sunniwell Z96A：UART2 / GICv3 / timer PPI 27 / eMMC SDHCI 可构建；SDIO WiFi / eDP / RK817 驱动待接入 |
| `sc8280xp` | arm64 | UEFI | `boot-sc8280xp` | Huawei MateBook E Go (gaokun3)：UEFI BOOTAA64.EFI + `/kernel.elf`、GOP 2560×1600、GICv3、timer PPI 27、PSCI SMC、GENI UART17 TX、`display-gop` |
| `sc8280xp-qemu` | arm64 | UEFI | `boot-sc8280xp` | QEMU virt + EDK2 验证平台：PL011、GICv3 `0x08000000/0x080a0000`、3 GiB RAM、`display-gop` 保留帧缓冲窗口 |
| `x86-64-qemu` | x86_64 | QEMU PVH | `boot-x86-64-qemu` | COM1 NS16550A / 8259A PIC / 8254 PIT（QEMU `-M q35 -kernel` 直接启动最小 baremetal 内核） |
| `x86-qemu` | x86 | QEMU PVH | `boot-x86-qemu` | COM1 NS16550A / 8259A PIC / 8254 PIT（QEMU `-M pc -cpu qemu32 -kernel` 直接启动 32 位 baremetal 内核） |
| `esp32-qemu` | xtensa | QEMU `-kernel` | `boot-esp32` | UART0 `0x3ff40000` / TIMG0 `0x3ff5f000`（Espressif QEMU `-M esp32`，IRAM `0x40080000-0x400bffff`） |
| `esp32-c3-qemu` | riscv32 | QEMU `-kernel` | `boot-esp32-c3` | UART0 `0x60000000` / TIMG0 `0x6001f000`（Espressif QEMU `-M esp32c3`，IRAM `0x4037c000-0x403dffff`） |
| `esp32-c3-watch` | riscv32 | ESP32-C3 flash | `boot-esp32-c3` | USB Serial/JTAG 日志 / ST7789 SPI2 LCD / CST816S I2C 触摸（riscv32-esp-elf-gcc 构建，esptool 烧录） |
| `t113-s3` | arm | U-Boot | `boot-t113-s3` | MangoPi MQ-Dual（Allwinner T113-S3）：UART0 / GIC-400 / ARM generic timer virtual PPI 11 / SMHC0 microSD；支持 `osa flash` 经 Allwinner FEL + U-Boot UMS 直刷 |

## 驱动匹配

- `match`：`pci:<vendor>:<device>`、`pci:class:<class>`、`dt:<compatible>`、`acpi:<hid>`、`usb:<class>`、`mmio:<base>`。
- `mmio:<base>` 用于 MCU 外设，例如 STM32 的 USART2 `mmio:0x40004400`。
- `driver`：component id，必须 `role: driver`。
- 驱动声明 `protocol`、`matches`、`resources`（MMIO/IRQ/DMA）。
- family adapter 决定绑定方式：
  - `unikernel` / `monolithic`：静态链接，直接调用；
  - `microkernel`：用户态驱动 + IPC；
  - `sim`：host stub，不碰真实硬件。

## 硬件接入的分层

```
Platform (board/machine)
  ├─ firmware / boot component
  ├─ CPU / memory / ACPI / DTB
  └─ devices
       └─ driver component
            ├─ MMIO / IRQ / DMA
            └─ protocol (block/net/display/input/audio/usb)
```

平台描述“有什么”，驱动描述“怎么操作”，family 描述“怎么接线”。

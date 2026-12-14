# 06 · 最小 OS：通用 kernel + QEMU virt

## 1. 这个例子证明什么

不启用 POSIX 或微内核，只用通用 `components/kernel/kernel` 和板级组件，就能在 QEMU virt 上跑通最小内核闭环：串口、PMM、MMU、IRQ、timer、tick。

## 2. 前置条件

- `aarch64-none-elf` 工具链 / clang + lld
- QEMU `qemu-system-aarch64`

## 3. 一条复现命令

> 状态：示例 profile 待补。当前可用 `raspi5-qemu` 平台（baremetal boot）；`qemu-virt` 是 UEFI 平台，需要另外的 boot 适配。

目标 profile 建议放在 `profiles/basic-os-qemu/system.yml`：

```yaml
family: baremetal@0.1
target: qemu
platform: raspi5-qemu
toolchain: aarch64-none-elf

components:
  kernel: kernel@0.1.0
  cpu: cpu-arm64@0.1.0
  serial: uart-pl011@0.1.0
  pmm: pmm@0.1.0
  mmu: mmu-arm64@0.1.0
  exception: exception-arm64@0.1.0
  irq: irq@0.1.0
  intc: gic-v2@0.1.0
  timer: timer@0.1.0
  timerh: timer-arm-generic@0.1.0
```

运行：

```bash
osa run --system basic-os-qemu
```

## 4. 预期输出

```text
[oa] kernel
[oa] irq ready
[oa] pmm ok, free pages=...
[oa] pmm alloc ok
[oa] mmu ok
[oa] timer irq 4 Hz
[oa] tick 4
```

## 5. 对应 ABI / 组件 / binding

- 组件：`kernel`、`cpu-arm64`、`uart-pl011`、`pmm`、`mmu-arm64`、`exception-arm64`、`irq`、`gic-v2`、`timer`、`timer-arm-generic`
- ABI：`kernel.v1`、`cpu.v1`、`serial.v1`、`pmm.v1`、`mmu.v1`、`irq.v1`、`timer.v1`
- binding：`direct` + `library`
- family：`baremetal`

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `[oa] pmm init failed` | 平台 memory/DTB 是否传入 |
| `[oa] mmu init failed` | 平台 arch 是否为 arm64 |
| 没有 tick | `timer-arm-generic` 是否提供 PPI 30 |

下一步：[07-product-to-os](../07-product-to-os/README.md)。

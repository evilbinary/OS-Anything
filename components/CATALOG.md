# 常见组件目录

> 目录按 `role` 分类；引用仍用组件 id，harness 按 id 在 `components/*/<id>/` 查找。
> 状态：`planned` 表示只有契约；`draft/experimental` 表示已有实现或部分实现。

## 目录结构

| 目录 | 数量 | 内容 |
|---|---|---|
| `components/kernel/` | 2 | `kernel` / `timer` |
| `components/boot/` | 6 | `boot-uefi` / `boot-multiboot` / `boot-uboot` / `boot-opensbi` / `boot-stm32` / `boot-arm64-virt` |
| `components/runtime/` | 5 | `runtime-c` / `context-x86` / `context-arm64` / `context-riscv64` / `context-armv7m` |
| `components/core/` | 4 | `sched` / `sched-rust` / `paging` / `paging-rust` |
| `components/services/` | 24 | init、vfs、net、ai 等系统服务 |
| `components/drivers/` | 14 | virtio、nvme、ahci、e1000、stm32 等驱动 |

## `kernel/` 与 `core/` 的边界

| 目录 | 放什么 | 不是 what |
|---|---|---|
| `components/kernel/` | 特权内核机制：`kernel`（kernel.v1）、`timer`（timer.v1） | 不是可替换的教学策略 |
| `components/core/` | 可替换、可教学的 OS 策略：`sched`、`paging`（及 Rust 版） | 不是内核本体，不实现 kernel.v1 |

- `timer` 只产生 tick，`sched` 只决定下一个任务，职责不重复；
- `core/` 的组件可以在 `sim` 里单独跑，也可以被 unikernel 链接；
- `kernel/` 的组件属于特权内核路径，目前只有契约。

## 可教学组件（`components/core/`，带 `teaching`）

| 组件 | 语言 | 领域 |
|---|---|---|
| `sched` / `sched-rust` | C / Rust | 调度 |
| `paging` / `paging-rust` | C / Rust | 页面置换 |

## Kernel / Boot / Runtime

| 组件 | 目录 | role | 作用 |
|---|---|---|---|
| `kernel` | `kernel/` | kernel | 内核主体：CPU/内存/中断/IPC/调度 |
| `boot-uefi` | `boot/` | boot | UEFI PE/COFF 入口 |
| `boot-multiboot` | `boot/` | boot | Multiboot2 ELF |
| `boot-uboot` | `boot/` | boot | U-Boot FIT |
| `boot-opensbi` | `boot/` | boot | OpenSBI payload |
| `boot-stm32` | `boot/` | boot | Cortex-M4 向量表 / Reset_Handler / linker script |
| `boot-arm64-virt` | `boot/` | boot | QEMU virt AArch64 启动 / PL011 / linker script |
| `timer` | `kernel/` | kernel | tick 核心；handler 绑定 sched + context |
| `runtime-c` | `runtime/` | runtime | freestanding C runtime（mem/string） |
| `context-x86` | `runtime/` | runtime | x86_64 协作式上下文（planned） |
| `context-arm64` | `runtime/` | runtime | AArch64 协作式上下文（experimental） |
| `context-riscv64` | `runtime/` | runtime | RISC-V 64 协作式上下文（planned） |
| `context-armv7m` | `runtime/` | runtime | Cortex-M 协作式上下文（planned） |

## 任务切换组合

```
timer.timer_tick()
  └─ handler: sched.sched_on_tick(now, current)
       └─ sched.sched_pick_next(now, current)
            └─ context.context_switch(next)
```

- `timer.v1` 只产生 tick，不决定切换给谁；
- `sched.v1` 只决定下一个任务；
- `context.v1` 只负责保存/恢复执行流；
- `raspi5-qemu` profile 把三者组合在一起。

## 系统服务（`components/services/`，role: service）

`init`、`console`、`device`、`vfs`、`oafs`、`net`、`tcpip`、`tls`、`display`、`input`、`usb`、`audio`、`policy`、`audit`、`agent`、`know`、`ai`、`llm`、`embed`、`vision`、`learn`、`update`、`installer`、`store`

## 驱动（`components/drivers/`，role: driver）

| 组件 | protocol | provides | 典型匹配 |
|---|---|---|---|
| `virtio-blk` | block | `block.v1` | `pci:1af4:1001` / `dt:virtio,blk` |
| `virtio-net` | net | `net.v1` | `pci:1af4:1000` / `dt:virtio,net` |
| `virtio-gpu` | display | `display.v1` | `pci:1af4:1050` / `dt:virtio,gpu` |
| `virtio-input` | input | `input.v1` | `pci:1af4:1052` / `dt:virtio,input` |
| `nvme` | block | `block.v1` | `pci:class:0108` |
| `ahci` | block | `block.v1` | `pci:class:0106` |
| `e1000` | net | `net.v1` | `pci:8086:100e` 等 |
| `xhci` | usb | `usb.v1` | `pci:class:0c0330` |
| `hda` | audio | `audio.v1` | `pci:class:0403` |
| `ps2` | input | `input.v1` | `acpi:PNP0303` |
| `usb-hid` | input | `input.v1` | `usb:hid` |
| `mmc` | block | `block.v1` | `dt:mmc` |
| `usart-stm32` | serial | `console.v1` | `mmio:0x40004400` |
| `gpio-stm32` | platform | `gpio.v1` | `mmio:0x40020000` |

## 加组件的规则

1. 一个组件一个目录：`components/<category>/<id>/component.yml`。
2. 必须声明 `role`、`language`、`targets`、`provides`、`implementations`。
3. 驱动额外声明 `protocol`、`matches`、`resources`。
4. 可教学组件再加 `teaching` 段。
5. 没有实现的组件标 `status: planned`，不要伪造可运行实现。
6. 新分类只在 `components/` 下加目录；`osa components` 会显示 `category`。

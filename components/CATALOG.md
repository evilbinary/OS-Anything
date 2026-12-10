# 常见组件目录

> 状态：`planned` 表示只有契约；`draft/experimental` 表示已有实现或部分实现。

## 可教学组件（带 `teaching`）

| 组件 | 语言 | 领域 |
|---|---|---|
| `sched` / `sched-rust` | C / Rust | 调度 |
| `paging` / `paging-rust` | C / Rust | 页面置换 |

## Kernel / Boot / Runtime

| 组件 | role | 作用 |
|---|---|---|
| `kernel` | kernel | 内核主体：CPU/内存/中断/IPC/调度 |
| `boot-uefi` | boot | UEFI PE/COFF 入口 |
| `boot-multiboot` | boot | Multiboot2 ELF |
| `boot-uboot` | boot | U-Boot FIT |
| `boot-opensbi` | boot | OpenSBI payload |
| `runtime-c` | runtime | freestanding C runtime（mem/string） |

## 系统服务（role: service）

`init`、`console`、`device`、`vfs`、`oafs`、`net`、`tcpip`、`tls`、`display`、`input`、`usb`、`audio`、`policy`、`audit`、`agent`、`know`、`ai`、`llm`、`embed`、`vision`、`learn`、`update`、`installer`、`store`

## 驱动（role: driver）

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

## 加组件的规则

1. 一个组件一个目录：`components/<id>/component.yml`。
2. 必须声明 `role`、`language`、`targets`、`provides`、`implementations`。
3. 驱动额外声明 `protocol`、`matches`、`resources`。
4. 可教学组件再加 `teaching` 段。
5. 没有实现的组件标 `status: planned`，不要伪造可运行实现。

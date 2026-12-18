# 常见组件目录

> 目录按 `role` 分类；引用仍用组件 id，harness 按 id 在 `components/*/<id>/` 查找。
> 状态：`planned` 表示只有契约；`draft/experimental` 表示已有实现或部分实现。

## 命名规则

- 路径：`components/<role>/<id>/`；目录只负责分类，组件 id 全局唯一。
- id 使用小写 kebab-case；基础实现用短名，例如 `kernel`、`cpu`、`pmm`、`ipc`、`process`。
- 同一类实现有多个变体时用 `<base>-<variant>`，例如 `kernel-posix`、`cpu-arm64`；完整内核实现可用短名词，例如 `kernel`、`unikernel`、`microkernel`。
- 驱动用 `<protocol>-<platform>`，例如 `uart-pl011`、`gic-v3`、`sdhci-rk3568`、`timer-arm-generic-rk3568`。
- 不要在 id 里重复 role：`components/kernel/microkernel` 而不是 `kernel-microkernel`，`components/kernel/unikernel` 而不是 `kernel-unikernel`。
- Component 和 SystemFamily 是不同命名空间；`microkernel` 组件与 `microkernel` family 可以同名，语义也一致。

## 目录结构

| 目录 | 数量 | 内容 |
|---|---|---|
| `components/kernel/` | 16 | `kernel` / `kernel-posix` / `unikernel` / `microkernel` / `ipc` / `timer` / `cpu` / `cpu-arm64` / `exception-arm64` / `irq` / `pmm` / `mmu-armv8a` / `process` / `syscall` / `aspace-arm64` / `usercopy` |
| `components/boot/` | 7 | `boot-uefi` / `boot-multiboot` / `boot-uboot` / `boot-opensbi` / `boot-stm32` / `boot-arm64-virt` / `boot-rk3568` |
| `components/runtime/` | 12 | `runtime-c` / `loader-elf` / `cap` / `runtime-core` / `runtime-user` / `runtime-kernel` / `service-core` / `context-x86` / `context-arm64` / `context-riscv64` / `context-armv7m` / `libuser` |
| `components/core/` | 4 | `sched` / `sched-rust` / `paging` / `paging-rust` |
| `components/services/` | 28 | init-contract、console-contract、vfs、oafs、fat32、ext2、net、ai、syscall-posix、syscall-mk 等系统服务 |
| `components/drivers/` | 21 | virtio、nvme、ahci、e1000、gic-v2/gic-v3、uart-pl011/dw-apb、timer-arm-generic、sdhci-rk3568 等驱动 |
| `components/user/` | 12 | `sh` / `args` / `fs-demo` / `echo` / `cat` / `forktest` / `sleep` / `xiaoai` / `vfs-demo` / `worker` / `hello` / `shell` |
| `components/system/` | 5 | `console` / `clock` / `init` / `service` / `vfs` |

## `kernel/` 与 `core/` 的边界

| 目录 | 放什么 | 不是 what |
|---|---|---|
| `components/kernel/` | 特权内核机制：`kernel`（最小 kernel.v1）、`kernel-posix`（POSIX kernel.v1）、`unikernel`（unikernel kernel.v1）、`microkernel`（kernel.v1）、`ipc`（ipc.v1，可替换的同步端点 IPC）、`timer`（timer.v1）、`cpu`（多架构 cpu.v1）、`cpu-arm64`（兼容 cpu.v1）、`exception-arm64`（exception.v1）、`irq`（irq.v1）、`pmm`（pmm.v1）、`mmu-armv8a`（mmu.v1）、`process`（process.v1）、`syscall`（syscall.v1）、`aspace-arm64`（aspace.v1）、`usercopy`（usercopy.v1） | 不是可替换的教学策略 |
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
| `boot-rk3568` | `boot/` | boot | RK3568 U-Boot payload / EL2→EL1 / boot_info |
| `kernel` | `kernel/` | kernel | 通用最小内核：serial/irq/pmm/mmu/timer |
| `kernel-posix` | `kernel/` | kernel | QEMU POSIX/shell 内核（原 baremetal main.c） |
| `unikernel` | `kernel/` | kernel | unikernel sched+paging metrics 内核 |
| `microkernel` | `kernel/` | kernel | ARM64 QEMU 微内核：EL0 任务、地址空间、定时抢占 |
| `ipc` | `kernel/` | kernel | 同步端点 IPC：消息路由、端点能力、call/recv/reply、阻塞/唤醒；可替换 |
| `timer` | `kernel/` | kernel | tick 核心；handler 绑定 sched + context |
| `cpu` | `kernel/` | kernel | 多架构 CPU 原语，按 `platform.arch` 选择实现（当前 arm64） |
| `cpu-arm64` | `kernel/` | kernel | AArch64 DAIF/WFI/屏障/计数器（兼容入口，指向 `cpu`） |
| `exception-arm64` | `kernel/` | kernel | AArch64 向量表 / exception frame / IRQ 开关 |
| `irq` | `kernel/` | kernel | IRQ 注册、分发、使能和 EOI |
| `pmm` | `kernel/` | kernel | 按 `oa_mem_map_t` 动态初始化位图物理页分配；内核/DTB 作为 reserved |
| `mmu-armv8a` | `kernel/` | kernel | AArch64 stage-1 identity mapping |
| `process` | `kernel/` | kernel | 动态 PID 表、名称、内核栈、用户栈、trap frame、exit；数量只受内存限制 |
| `syscall` | `kernel/` | kernel | 64 项 SVC 分发表 |
| `aspace-arm64` | `kernel/` | kernel | per-process TTBR0 + 4K mmap（experimental） |
| `usercopy` | `kernel/` | kernel | 用户指针范围校验 + copy_from/to_user |
| `runtime-c` | `runtime/` | runtime | freestanding C runtime，实现 `system/shared/libs/libc/libc.v1.yml` 的 mem/string 标准 |
| `loader-elf` | `runtime/` | runtime | ELF64 PT_LOAD 加载器（0x48000000 用户区） |
| `cap` | `runtime/` | runtime | 能力句柄库：`oa_iface_t`、kind/binding/rights、valid/check/derive/drop |
| `runtime-core` | `runtime/` | runtime | `runtime.v1` 基础容器：cap 注册、get_iface/count_iface |
| `runtime-user` | `runtime/` | runtime | 微内核用户态 runtime：arena mem、sync、clock time、console log、fatal |
| `runtime-kernel` | `runtime/` | runtime | 内核态 runtime：pmm、spinlock、timer、serial、process/cpu、halt |
| `libuser` | `runtime/` | runtime | 用户态 C 库：core + `backend/ipc` / `backend/syscall` / `backend/direct` |
| `service-core` | `runtime/` | runtime | 服务注册表运行时库：registry/cap/server，runtime 决定 ipc/direct binding；不含进程入口 |
| `context-x86` | `runtime/` | runtime | x86_64 完整任务上下文（trap frame + 协作切换 + SMP current；experimental） |
| `context-arm64` | `runtime/` | runtime | AArch64 完整任务上下文（800B trap frame + FP/SIMD + aspace + SMP；experimental） |
| `context-riscv64` | `runtime/` | runtime | RISC-V 64 完整任务上下文（560B trap frame + F/D + aspace + SMP；experimental） |
| `context-armv7m` | `runtime/` | runtime | Cortex-M 任务上下文（组合异常帧 + 协作切换；experimental，未接入内核） |

## 任务切换组合

抢占式（`raspi5-qemu`，ARM64）：

```
timer-arm-generic (IRQ 30)
  └─ irq_dispatch → timer.timer_tick()
       └─ exception-arm64 使用 context 帧宏保存 trap frame
            └─ irq_entry: intc_ack → irq_dispatch → sched_pick_pid
                 └─ process_switch_to(next)
                      └─ context_activate(next) → aspace hook → 返回下一 trap frame → eret
```

协作式（通用 baremetal kernel / unikernel / 启动自测）：

```
timer.timer_tick()
  └─ sched_on_tick → sched_pick_next
       └─ context_switch(next)
```

- `timer.v1` 只产生 tick，不决定切换给谁；
- `sched.v1` 只决定下一个任务或 PID；微内核和 kernel-posix 使用 PID 轮转，sim/unikernel 还保留 task 模拟接口；
- `context.v1` 负责完整任务帧保存/恢复、协作式切换、per-CPU current 与 aspace hook；
- `exception.v1` 负责中断入口/分发；trap frame 布局和保存/恢复序列由 context provider 提供；
- `irq.v1` / `gic-v2` 负责中断控制器和分发。

## 系统服务（`components/services/`，role: service）

`init-contract`、`console-contract`、`device`、`vfs`、`oafs`、`fat32`、`ext2`、`net`、`tcpip`、`tls`、`display`、`input`、`usb`、`audio`、`policy`、`audit`、`agent`、`know`、`ai`、`llm`、`embed`、`vision`、`learn`、`update`、`installer`、`store`、`syscall-posix`、`syscall-mk`

微内核文件服务：

| 组件 | role | 作用 |
|---|---|---|
| `vfs` | service | kernel direct `vfs.v1`：可写 ramfs、挂载 OA-FS/FAT32/ext2 |

`service-core` 是传输无关的运行时库，放在 `components/runtime/`；用户态进程
入口是 `components/system/service/`。profile 用 `user_libs: [service-core]`
链接库，用 `user_apps: [service]` 嵌入进程。

## 驱动（`components/drivers/`，role: driver）

| 组件 | protocol | provides | 典型匹配 |
|---|---|---|---|
| `virtio-blk` | block | `block.v1` | `pci:1af4:1001` / `dt:virtio,blk` / `mmio:0x0a000000` |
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
| `sdhci-rk3568` | block | `block.v1` | `mmio:0xfe310000` / `dt:arasan,sdhci-5.1` |
| `usart-stm32` | serial | `console.v1` | `mmio:0x40004400` |
| `gpio-stm32` | platform | `gpio.v1` | `mmio:0x40020000` |
| `gic-v2` | platform | `irq-controller.v1` | `mmio:0x08000000` |
| `gic-v3` | platform | `irq-controller.v1` | `mmio:0xfd400000` / `dt:arm,gic-v3` |
| `uart-pl011` | platform | `serial.v1` | `mmio:0x09000000` |
| `uart-dw-apb` | serial | `serial.v1` | `mmio:0xfe660000` / `dt:snps,dw-apb-uart` |
| `timer-arm-generic` | platform | - | `dt:arm,armv8-timer` |
| `timer-arm-generic-rk3568` | platform | - | `dt:arm,armv8-timer` |

## 用户态应用（`components/user/`，role: app）

| 组件 | role | 作用 |
|---|---|---|
| `sh` | app | 交互 shell、boot script、内建命令、重定向、spawn/execve |
| `args` | app | argc/argv/envp smoke test |
| `fs-demo` | app | ramfs/OA-FS2/FAT32/ext2 读写与持久化 demo |
| `vfs-demo` | app | libuser 通用打开/读取/关闭 demo，用于 unikernel direct vfs |
| `echo` | app | 写 argv 到 stdout，支持管道 |
| `cat` | app | 从 stdin 读并写 stdout，支持管道 |
| `forktest` | app | fork/wait smoke test |
| `sleep` | app | 后台 sleep / jobs demo |
| `xiaoai` | app | 语音助手 demo |
| `worker` | app | 独立客户端任务 |
| `hello` | app | 由 shell `spawn` 动态创建的一次性任务 |
| `shell` | app | 交互 shell：help/echo/ticks/sleep/ps/services/ls/cat/mkdir/write/rm/pwd/cd/spawn/exit，输入经 console IPC |

## 用户态系统服务（`components/system/`，role: app）

| 组件 | role | 作用 |
|---|---|---|
| `console` | app | 控制台服务，从 IPC 端点接收写请求 |
| `clock` | app | 时钟服务，提供 tick/sleep |
| `init` | app | init/服务编排 demo，最后通过 IPC 启动 shell |
| `service` | app | 服务注册表进程：recv/reply + endpoint owner/grant hooks，核心逻辑来自 `runtime/service-core` |
| `vfs` | app | EL0 vfs 应用服务；通过 fs.v1 IPC 提供 ramfs |

`libuser` 提供 POSIX 用户程序的 `crt0.S` 和 `user.ld`；`runtime-user` 提供微内核 IPC/syscall 用户库。profile 的 `build.user_libs` 决定链接哪一个。

## 加组件的规则

1. 一个组件一个目录：`components/<category>/<id>/component.yml`。
2. 必须声明 `role`、`language`、`targets`、`provides`、`implementations`。
3. 驱动额外声明 `protocol`、`matches`、`resources`。
4. 可教学组件再加 `teaching` 段。
5. 没有实现的组件标 `status: planned`，不要伪造可运行实现。
6. 新分类只在 `components/` 下加目录；`osa components` 会显示 `category`。

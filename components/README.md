# components/

> 常见组件目录见 [CATALOG.md](CATALOG.md)。

组件是所有实现的单位。每个 `component.yml` 顶层必须包含 `description`（功能描述）、`author`（开发者）和 `license`（SPDX 许可，当前为 Apache-2.0）。

一个组件可以同时是：

- **运行组件**：被 `osa compose` 选进系统；
- **教学组件**：带 `teaching:` 段，被 `osa init` 复制给学习者补空白。

```
components/
├─ kernel/             # kernel
├─ boot/               # boot-uefi / boot-multiboot / boot-uboot / boot-opensbi
├─ runtime/            # runtime-c / iface / runtime-core / libuser
├─ core/               # sched / sched-rust / paging / paging-rust
├─ services/           # 接口/可链接库：init-contract / console-contract / vfs / block / ...（不放 main.c）
├─ drivers/            # virtio-* / nvme / ahci / e1000 / ...（不放 main.c）
├─ user/               # sh / args / echo / cat / vfs-demo / worker / hello / shell（EL0 应用 main.c）
├─ system/             # console / clock / init / service / vfs / block（EL0 系统服务 main.c）
└─ _base/              # 教学项目模板（boot/serial/timer/test harness）
```

> 规则：`components/services/` 下只放接口契约和可链接实现，**不放 `main.c`**；
> 进程入口 `main.c` 放在 `components/system/`（EL0 系统服务）或
> `components/user/`（普通用户程序）。例如 `services/vfs` 提供 VFS 核心，
> `system/vfs/src/main.c` 是进程入口；`runtime/libuser/backend/ipc` 提供 `block.v1`
> IPC 客户端，`services/block` 提供服务核心，`system/block/src/main.c` 是 block 进程入口。

单个组件：

```
components/<category>/<id>/
├─ component.yml       # 运行契约 + 可选 teaching 段
├─ src/                # baseline 实现（学习者从这里开始）
├─ solutions/          # 参考实现（compose 默认用 default）
├─ include/
├─ guides/
└─ README.md
```

分类只影响目录；引用写组件 id（`sched@0.1.0`），
harness 会按 id 在 `components/*/<id>/` 里查找。旧的 `components/...` 路径写法仍兼容。

## component.yml

```yaml
apiVersion: osa/v0
kind: Component
id: sched
version: 0.1.0
language: c
targets: [host, qemu]
toolchains: [native, mainstream]
provides: [sched.v1]
requires: []
implementations:
  baseline:
    source: src/sched.c
  default:
    source: solutions/round_robin.c
teaching:
  concepts: [...]
  blank:
    file: src/sched.c
  verify: {...}
  hints: {...}
```

- `osa compose` 只读运行字段，用 `implementations.default`。
- `osa init` 要求 `teaching` 存在，从 `src/` 开始。
- 没有 `teaching` 的组件不可教学，但仍可被 compose。

## v0.1

| 组件 | provides | 可教学 | 状态 |
|---|---|---|---|
| `sched` | `sched.v1` | 是 | C，baseline FIFO / default 轮转 |
| `sched-rust` | `sched.v1` | 是 | Rust，baseline FIFO / default 轮转 |
| `paging` | `vm.paging.v1` | 是 | C，baseline FIFO / default LRU |
| `paging-rust` | `vm.paging.v1` | 是 | Rust，baseline FIFO / default LRU |
| `boot-uefi` | `boot.uefi` | 否 | `role: boot`，UEFI entry |
| `boot-multiboot` | `boot.multiboot` | 否 | `role: boot`，Multiboot ELF |
| `boot-uboot` | `boot.uboot` | 否 | `role: boot`，FIT |
| `boot-opensbi` | `boot.opensbi` | 否 | `role: boot`，SBI payload |
| `boot-stm32` | `boot.stm32` | 否 | `role: boot`，Cortex-M4 向量表 / linker script |
| `boot-arm64-virt` | `boot.arm64-virt` | 否 | `role: boot`，QEMU virt AArch64 启动 / PL011 |
| `usart-stm32` | `console.v1` | 否 | `role: driver`，USART2 |
| `gpio-stm32` | `gpio.v1` | 否 | `role: driver`，GPIOA |
| `runtime-c` | `runtime.c.v1` | 否 | `role: runtime`，freestanding C runtime |
| `loader-elf` | `loader.v1` | 否 | `role: runtime`，ELF64 PT_LOAD |
| `iface` | `iface.v1` | 否 | `role: runtime`，本地 oa_iface_t 句柄、valid/drop；不做安全授权 |
| `cap` | `cap.v1` | 否 | `role: kernel`，统一安全 cap token 表：rights/parent/派生/递归撤销 |
| `runtime-core` | `runtime.v1` | 否 | `role: runtime`，runtime iface 注册与 get_iface/count_iface |
| `runtime-user` | - | 是 | `role: runtime`，微内核用户态 arena/sync/time/log/fatal runtime |
| `runtime-kernel` | - | 否 | `role: runtime`，内核态 pmm/spinlock/timer/serial/process/halt runtime |
| `timer` | `timer.v1` | 否 | `role: kernel`，tick 核心 |
| `cpu-arm64` | `cpu.v1` | 否 | `role: kernel`，DAIF / WFI / 屏障 / 计数器 |
| `exception-arm64` | `exception.v1` | 否 | `role: kernel`，AArch64 向量表 / trap frame |
| `irq` | `irq.v1` | 否 | `role: kernel`，IRQ 注册 / 分发 / EOI |
| `notify` | `notify.v1` | 否 | `role: kernel`，notification 对象：bitset、等待者、cap 授权 |
| `pmm` | `pmm.v1` | 否 | `role: kernel`，位图物理页分配 |
| `mmu-armv8a` | `mmu.v1` | 否 | `role: kernel`，AArch64 identity mapping |
| `process` | `process.v1` | 否 | `role: kernel`，PID / 栈 / trap frame / exit / 孤儿回收 |
| `syscall` | `syscall.v1` | 否 | `role: kernel`，SVC 分发表 |
| `aspace-arm64` | `aspace.v1` | 否 | `role: kernel`，per-process TTBR0 + 4 KiB 代码页 + W^X + 按需分页 + mmap VA 复用/mprotect/文件映射（RO/私有 COW/SHARED 写回）+ 页级 COW（experimental） |
| `usercopy` | `usercopy.v1` | 否 | `role: kernel`，用户指针校验 + copy |
| `gic-v2` | `irq-controller.v1` | 否 | `role: driver`，GICv2 |
| `uart-pl011` | `serial.v1` | 否 | `role: driver`，PL011 UART |
| `timer-arm-generic` | - | 否 | `role: driver`，ARM generic timer / PPI 30 |
| `syscall-posix` | `posix.v1` | 否 | `role: service`，open/read/close/write/lseek/mkdir/unlink/rmdir/stat/fstat/getdents/chdir/getcwd/wait/wait_nohang/mmap/munmap/mprotect/msync/kill/sigaction/sigreturn/sigprocmask/dup/dup2/getpid/spawn/execve/pipe/fork/exit（experimental） |
| `syscall-mk` | `mk.syscall.v1` | 否 | `role: service`，微内核 IPC/clock/ps/wait/yield/exit/spawn syscall ABI 与 handler |
| `vfs` | `vfs.v1` | 否 | `role: service`，kernel direct VFS（kernel-posix） |
| `vfs` | `fs.v1` | 否 | `role: app`，EL0 ramfs 服务（microkernel） |
| `service-core` | `service.v1` | 否 | `role: runtime`，服务注册表运行时库：runtime 决定 ipc/direct binding；register/cap request/bind/derive/revoke |
| `oafs` | `oafs.v1` / `oafs2.v1` | 否 | `role: service`，OA-FS v1 快照持久化 + OA-FS v2 可写磁盘文件系统（experimental） |
| `fat32` | `fat32.v1` | 否 | `role: service`，FAT32 读写（BPB/FAT 链/8.3 + LFN 创建/读取/目录跨簇）（experimental） |
| `ext2` | `ext2.v1` | 否 | `role: service`，ext2 读写（superblock/group descriptor/direct + 单级/双间接块/目录跨块增长）（experimental） |
| `context-x86` | `context.v1` | 否 | `role: runtime`，x86_64 完整任务上下文（trap frame + 协作切换 + SMP；experimental） |
| `context-arm64` | `context.v1` | 否 | `role: runtime`，AArch64 完整任务上下文（trap frame + FP/SIMD + aspace + SMP；experimental） |
| `context-riscv64` | `context.v1` | 否 | `role: runtime`，RISC-V 64 完整任务上下文（trap frame + F/D + aspace + SMP；experimental） |
| `context-armv7m` | `context.v1` | 否 | `role: runtime`，Cortex-M 任务上下文（组合异常帧 + 协作切换；experimental） |
| `libuser` | - | 否 | `role: runtime`，用户态 C 库 core + `backend/ipc` / `backend/syscall` / `backend/direct` |
| `sh` | - | 否 | `role: app`，用户态 shell / boot script / spawn/exec / jobs/fg/stop/bg / `ps` / `poweroff` / `2>` |
| `args` | - | 否 | `role: app`，argc/argv/envp smoke test |
| `fs-demo` | - | 否 | `role: app`，文件系统读写/持久化 demo |
| `vfs-demo` | - | 否 | `role: app`，libuser `oa_open`/`oa_read` direct vfs demo |
| `echo` | - | 否 | `role: app`，stdout/管道 echo |
| `cat` | - | 否 | `role: app`，stdin/管道 cat |
| `forktest` | - | 否 | `role: app`，fork/wait smoke test |
| `sleep` | - | 否 | `role: app`，timer tick sleep（后台作业测试） |
| `service` | - | 否 | `role: app`，服务注册表进程，链接 `runtime/service-core` 库 |
| `console` | - | 否 | `role: app`，IPC 控制台服务 |
| `clock` | - | 否 | `role: app`，IPC 时钟服务 |
| `init` | - | 否 | `role: app`，IPC 服务编排 demo |
| `worker` | - | 否 | `role: app`，IPC 客户端任务 |
| `hello` | - | 否 | `role: app`，由 shell spawn 的动态任务 |
| `shell` | - | 否 | `role: app`，IPC 交互 shell |

`role` 区分：

- `runtime`：sched / paging / runtime-c / loader-elf / iface / runtime-core / runtime-user / runtime-kernel / service-core / libuser / context-*；
- `kernel`：kernel / cap / notify / timer / cpu-arm64 / exception-arm64 / irq / pmm / mmu-armv8a / process / syscall / aspace-arm64 / usercopy；
- `service`：vfs / oafs / fat32 / ext2 / net / ai / syscall-posix / ...；
- `driver`：gic-v2 / uart-pl011 / timer-arm-generic / virtio-* / ...；
- `boot`：boot-uefi / multiboot / uboot / opensbi / stm32 / arm64-virt；
- `user`：sh / args / fs-demo / echo / cat / forktest / sleep / vfs-demo / worker / hello / shell；
- `system`：console / clock / init / service / vfs；
- 只有带 `teaching` 的组件会出现在 `osa seeds`；`osa list` 列出完整目录。

先做一个组件，做到 4 个难度、完整 hint、完整 verify 报告，再做下一个。

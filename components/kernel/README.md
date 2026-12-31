# components/kernel/

本目录包含内核入口组件、内核基础服务和架构后端。为了避免把“可启动内核”和
“内核子系统”混在一起，按下面四类理解：

1. **Kernel entry（提供 `kernel.v1`）**：负责从 boot 接管，初始化核心硬件抽象，
   安装异常/中断分发，并进入调度循环。
2. **进程/线程/调度抽象**：进程资源、线程执行流、调度策略。
3. **内核基础服务**：PMM、cap、IRQ、timer、syscall、usercopy、IPC 等。
4. **架构后端**：`cpu`、`context-*`、`exception-*`、`mmu-*`、`aspace-*`。

## Kernel entry 规划

| 组件 | 定位 | 用途 | 维护策略 |
|---|---|---|---|
| `kernel-mini` | bring-up / 自测内核 | 新平台最小启动、context/timer/demo selftest | 只做 bring-up 和测试，不承载业务 |
| `kernel` | baremetal 传统进程内核（legacy 路径） | `process.v1 + sched.v1`，现有 ESP32 watch/camera 等 profile | 保持稳定，不再增加新能力 |
| `kernel-pro` | **monolithic 主线内核** | `process-mt/thread + syscall-mono + sched-thread + context/pmm/mmu/irq/timer`，已在 RISCV32/ARM64/Xtensa 验证 | monolithic 新功能优先落在这里 |
| `kernel-posix` | 旧 ARM64 POSIX/shell 内核（legacy 路径） | 现有 `arm64-qemu`、`xiaoai-lx04`、`moss-550w` 等 POSIX 栈 | 保留兼容，不再扩展；后续逐步迁移到 `kernel-pro` 组合 |
| `microkernel` | microkernel family 入口 | 用户态任务/服务 + IPC 微内核 | 独立路线，不与 monolithic 混用 |
| `unikernel` | unikernel family 入口 | UEFI unikernel 镜像 | 独立路线 |

## 进程、线程与调度

| 组件 | 接口 | 定位 |
|---|---|---|
| `process` | `process.v1` | 旧单线程进程表；baremetal/microkernel 既有路径，保持不变 |
| `process-mt` | `process-mt.v1` | 基于 `thread.v1` 的多线程进程层；PID 同时作为 TGID，管理进程资源、线程组创建/join/TLS、阻塞 wait、事件/休眠 |
| `signal-mt` | `signal-mt.v1` | 多线程信号状态层：按进程/线程维护 pending/blocked/sigqueue、send/take/deliverable 与 create/fork/exec/exit 生命周期接口 |
| `thread` | `thread.v1` | 线程表：TID/TGID、context、内核栈、TLS、detach/join/reap、clone |
| `sched` (`components/core/sched`) | `sched.v1` | 旧 PID 级调度策略（教学 FIFO/RR + per-CPU PID 轮转），供 baremetal/microkernel 使用 |
| `sched-thread` (`components/core/sched-thread`) | `sched-thread.v1` | TID 级 per-CPU 轮转策略，供 `kernel-pro` 使用 |
| `futex` | `futex.v1` | futex 等待队列：比较后阻塞、定向唤醒、TID/PID 清理 |
| `syscall-mono` (`components/services/syscall-mono`) | `mono.syscall.v1` | monolithic 核心 syscall 分发表：write/ticks/getpid/gettid/exit/exit_group/TLS/clone/futex（含超时等待）；EL0 用户指针经 `usercopy.v1` 校验/拷贝 |
| `syscall-mono-posix` (`components/services/syscall-mono-posix`) | `mono.posix.v1` | monolithic POSIX personality：在 syscall-mono 上注册匿名 `mmap/munmap/mprotect/brk`（基于 aspace 按需分页与 mmap 区域堆扩展）；后续扩展 POSIX 文件/进程与 pthread syscall |

边界约定：

- `process` 和 `process-mt` 是两套独立接口/组件，互不修改；同一 profile 不应同时
  提供 `process.v1` 和 `process-mt.v1` 两个进程模型（除非只是并存做测试）。
- `thread` 只管理执行状态，不管理文件描述符、信号等进程资源。
- `process-mt` 依赖 `thread.v1`，不直接操作 `context.v1` 创建执行流；进程退出通过
  `thread_exit_group(tgid)` 标记同组线程。`process-mt` 不依赖 `signal-mt.v1`，只在
  创建/fork/退出/线程退出等生命周期点触发通用 hook；`signal-mt` 状态维护及
  `SIGCHLD` 语义由上层（如 `syscall-mono`）通过生命周期 hook 接入。
- `baremetal` 不引入线程；`monolithic` 的线程路径使用 `thread + sched-thread`。

## 内核解耦与扩展原则

`kernel-pro` 的核心职责是启动、trap/IRQ 分发、调度和基础内存/地址空间管理。
具体 syscall personality、POSIX 语义、futex 等待队列等属于可替换的上层服务，
不能反向渗入内核入口。设计遵循：

- **依赖倒置（DIP）**：内核只面向稳定通用接口编程，不依赖 `mono.syscall.v1`、
  `mono.posix.v1`、`futex.v1` 或任何具体 service 的私有头文件/符号。
- **控制反转（IoC）**：内核只负责在正确时机触发通用 hook；具体行为由服务在初始化
  时注册回调实现，符合“不要调用我们，我们调用你”的好莱坞原则。
- **禁止 weak personality 符号**：不再用 `__attribute__((weak))` 让内核隐式调用
  `mono_posix_*`、`mono_syscall_*` 等具体组件符号；新增扩展应通过 hook/注册接口。
- **机制与策略分离**：内核提供机制（SVC 分发表、IRQ/Timer 生命周期、进程清理点），
  策略由 `syscall-mono`、`syscall-mono-posix`、`futex` 等组件实现。
- **单向依赖**：依赖方向只能是服务依赖内核通用接口；内核不反向依赖服务。

当前通用扩展点：

| 场景 | 通用接口/机制 | 注册方 |
|---|---|---|
| SVC 系统调用 | `syscall.v1`：`syscall_init/register/dispatch/set_switch_frame/take_switch_frame` | `syscall-mono` 提供实现并注册 handler |
| 子系统初始化 | `kernel.h` 的 `oa_subsystem_init()` weak 默认 + strong 实现 | `syscall-mono-posix` 等 personality |
| IRQ 返回 frame | `irq_dispatch_end(irq, frame)` + `irq_set_end_hook()` | `syscall-mono-posix` 注册异步信号帧注入 |
| 定时器 tick | `timer_set_handler()`（兼容单槽位）+ `timer_add_handler()` / `timer_remove_handler()` | POSIX timer、futex 超时等 |
| 进程退出清理 | `process_mt_set_cleanup_hook()`（兼容单槽位）+ `process_mt_add_cleanup_hook()` | futex、POSIX 资源清理等 |
| 进程/线程生命周期 | `process_mt_add_lifecycle_hook()`：create/fork/remove/exit/parent-status/thread-copy/thread-exit | `syscall-mono` 注册 signal 状态生命周期与 `SIGCHLD` 转发 |

组件职责边界：

- `kernel-pro` 只依赖通用接口：`kernel.v1`、`syscall.v1`、`process-mt.v1`、
  `thread.v1`、`sched-thread.v1`、`context.v1`、`pmm.v1`、`mmu.v1`、`irq.v1`、
  `timer.v1`、`exception.v1`、`aspace.v1`、`cpu.v1`、`serial.v1` 等。
- `syscall-mono` 负责通用 syscall 表和核心 handler，同时通过通用 syscall/timer/
  cleanup hook 管理 futex 初始化、超时唤醒和进程清理；内核不直接调用 futex API。
- `syscall-mono-posix` 负责 POSIX personality：注册 syscall handler、timer tick
  handler、IRQ end hook 和子系统初始化；内核不出现任何 `mono_posix_*` 引用。
- `signal-mt` 只维护 pending/blocked/sigqueue/siginfo 状态，不处理 trap frame、
  trampoline 或用户态异步投递策略；它也不反向依赖 `process-mt`，其进程/线程状态
  生命周期由 `syscall-mono` 通过 `process_mt_add_lifecycle_hook()` 注册回调来维护。
- `futex` 只维护等待队列，不依赖内核入口；初始化、超时和退出清理由使用它的上层
  服务通过通用 hook 接入。

新增 personality 或子系统时应遵循：

1. 在组件初始化函数内向已有通用 hook/接口注册回调或 handler；
2. 不在 `kernel-pro` 中增加具体子系统符号、weak 声明或 include；
3. 需要多个消费者时优先扩展现有 hook 的多槽位 API，同时保留旧单槽位接口兼容；
4. 用源码契约测试保证 `kernel-pro` 不出现 `mono_*`、`futex_*` 等具体组件依赖。

## 内核基础服务

- 内存：`pmm`
- 能力与安全：`cap`、`usercopy`
- 中断与时钟：`irq`、`timer`
- 系统调用与 IPC：`syscall`、`ipc`、`notify`、`task-factory`
- 多核与日志：`smp-arm64`、`smp-armv7a`、`klog`

## 架构后端

- CPU 原语：`cpu`（按 `platform.arch` 选择实现）
- 上下文：`context-*`
- 异常/中断入口：`exception-*`
- 页表/MMU：`mmu-*`
- 地址空间：`aspace-*`
- 兼容入口：`cpu-arm64`（已 deprecated，保留给旧 profile）

## 各 family 目标组合

```text
baremetal 传统进程（legacy）:
  kernel + process + sched
  + cpu + pmm + mmu + context + exception + irq + cap + timer

baremetal bring-up / selftest:
  kernel-mini
  + cpu + serial + pmm + mmu + exception + irq + intc + timer

monolithic 纯线程调度验证:
  kernel-pro + process-mt + syscall-mono + futex + thread + sched-thread + aspace-nommu
  + cpu + serial + pmm + mmu + context + exception + irq + cap + timer
  (profile: thread-qemu, ESP32-C3/RISC-V32; kernel-pro 初始化 process-mt/futex/syscall-mono，demo 直接使用 thread.v1)

monolithic 多线程进程:
  kernel-pro + process-mt + syscall-mono + futex + usercopy + thread + sched-thread + aspace-arm64
  + cpu + serial + pmm + mmu + context + exception + irq + cap + timer
  (profile: process-mt-qemu, Raspberry Pi 3B/ARMv8-A EL1 内核线程 + SVC syscall + clone/futex)

monolithic EL0 用户程序:
  kernel-pro + process-mt + syscall-mono + futex + usercopy + thread + sched-thread
  + aspace-arm64 + loader-elf + mono-user-loader（内核域启动粘合）+ mono-user-demo（嵌入式 EL0 ELF）
  + cpu + serial + pmm + mmu + context + exception + irq + cap + timer
  (profile: mono-user-qemu, Raspberry Pi 3B/ARMv8-A；独立 TTBR0 页表、按需分页、W^X 代码页，EL0 经 SVC 调用 write/getpid/gettid/TLS/clone/futex/exit)

monolithic EL0 POSIX/musl:
  kernel-pro + process-mt + syscall-mono + syscall-mono-posix + futex + usercopy + thread + sched-thread
  + aspace-arm64 + loader-elf + mono-user-loader（内核域启动粘合）+ musl + musl-test（嵌入式 EL0 ELF）
  + cpu + serial + pmm + mmu + context + exception + irq + cap + timer
  (profile: mono-posix-qemu, Raspberry Pi 3B/ARMv8-A；syscall-mono-posix 注册 OA_SYS_MMAP/MUNMAP/MPROTECT，musl 大块 malloc 走 oa_mmap，验证 malloc/printf/mprotect/munmap)

monolithic EL0 musl 完整 POSIX:
  kernel-pro + process-mt + syscall-mono + syscall-mono-posix + futex + usercopy + thread + sched-thread
  + aspace-arm64 + loader-elf + mono-user-loader + musl（上游源码 + musl_port.c/musl_compat.c）+ musl-posix-test（嵌入式 EL0 ELF，含 pthread 测试）
  + cpu + serial + pmm + mmu + context + exception + irq + cap + timer
  (profile: mono-musl-qemu, Raspberry Pi 3B/ARMv8-A；syscall-mono-posix 复用共享 VFS ramfs 核心并注册
   open/read/write/close/lseek/stat/fstat/ftruncate/mkdir/unlink/rmdir/getdents/chdir/getcwd/dup/dup2/rename，
   配合 mmap/brk 提供 musl stdio/文件/目录/时间/内存/信号/poll/file-mmap 与 pthread/C11 threads/信号量/TLS 完整闭环；
   验证 POSIX 全套与 pthread create/join/reclaim/detach/mutex/cond/timedwait/timedlock/rwlock/barrier/spin/once/TLS/errno 隔离，
   由 libuser oa_clone/oa_futex/oa_set_tls 接入上游 musl 线程实现)

monolithic POSIX/用户态（后续规划）:
  kernel-pro + process-mt + syscall-mono + syscall-mono-posix + futex + usercopy + thread + sched-thread
  + loader + 更完整 POSIX/pthread（信号、fork/exec/pipe 等） ...

microkernel EL0 musl POSIX:
  microkernel + process + sched + aspace-arm64 + ipc + task-factory + syscall-mk + usercopy + paging
  + runtime-core + runtime-kernel + loader-elf + services/vfs + ram-blk + oafs/fat32/ext2
  + service-core + musl + musl-posix-init + musl-posix-test
  (profile: microkernel-musl-qemu, QEMU virt/ARMv8-A；syscall-mk 新增 getpid/gettid/exit_group 与
   per-process mmap/munmap/mprotect/brk；libuser IPC backend 经 fs.v1 IPC + 本地 fd 元数据支持
   open/read/write/close/lseek/stat/fstat/ftruncate/mkdir/unlink/rmdir/getdents/chdir/getcwd/dup/dup2/rename；
   musl 与 monolithic 共用 libuser oa_* 适配，验证 stdio/scanf/文件/目录/内存/时间/退出完整闭环)

microkernel:
  microkernel + process + sched + aspace + ipc + task-factory ...
```

## 迁移路线

- **第一阶段（已完成）**：固定上面的分类、入口表和 profile 组合矩阵；只修正元数据与
  文档，不移动目录、不改已有 ABI。
- **第二阶段（已完成）**：`process_mt_init` 从 demo app 移入 `kernel-pro` 启动流程，
  `process-mt` 成为 monolithic 正式子系统；之后 POSIX/syscall/libuser 只基于
  `kernel-pro + process-mt + thread + sched-thread` 扩展。
- **第三阶段（可选）**：主线稳定后再考虑把 `process/process-mt/thread/sched/
  sched-thread` 归到 `components/core/`，让 `components/kernel/` 只保留内核入口
  和架构后端，避免日常引用路径大改。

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
| `kernel-posix` | 旧 ARM64 POSIX/shell 内核（legacy 路径） | 现有 `raspi5-qemu`、`xiaoai-lx04`、`moss-550w` 等 POSIX 栈 | 保留兼容，不再扩展；后续逐步迁移到 `kernel-pro` 组合 |
| `microkernel` | microkernel family 入口 | 用户态任务/服务 + IPC 微内核 | 独立路线，不与 monolithic 混用 |
| `unikernel` | unikernel family 入口 | UEFI unikernel 镜像 | 独立路线 |

## 进程、线程与调度

| 组件 | 接口 | 定位 |
|---|---|---|
| `process` | `process.v1` | 旧单线程进程表；baremetal/microkernel 既有路径，保持不变 |
| `process-mt` | `process-mt.v1` | 基于 `thread.v1` 的多线程进程层；PID 同时作为 TGID，管理进程资源、线程组创建/join/TLS、阻塞 wait、事件/休眠 |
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
  `thread_exit_group(tgid)` 标记同组线程。
- `baremetal` 不引入线程；`monolithic` 的线程路径使用 `thread + sched-thread`。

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

monolithic EL0 musl pthread:
  kernel-pro + process-mt + syscall-mono + syscall-mono-posix + futex + usercopy + thread + sched-thread
  + aspace-arm64 + loader-elf + mono-user-loader + musl（pthread_port.c）+ musl-pthread-test
  + cpu + serial + pmm + mmu + context + exception + irq + cap + timer
  (profile: mono-pthread-qemu, Raspberry Pi 3B/ARMv8-A；libuser oa_clone/oa_futex/oa_set_tls 接入 musl pthread，静态退出栈支持回收线程用户栈，定时 futex 支持 clock_gettime/nanosleep/cond_timedwait/mutex_timedlock，验证 create/join/reclaim/detach/mutex/cond/timedwait/rwlock/barrier/spin/once/time/posix/TLS/errno 隔离)

monolithic EL0 musl 完整 POSIX:
  kernel-pro + process-mt + syscall-mono + syscall-mono-posix + futex + usercopy + thread + sched-thread
  + aspace-arm64 + loader-elf + mono-user-loader + musl + musl-posix-test（嵌入式 EL0 ELF）
  + cpu + serial + pmm + mmu + context + exception + irq + cap + timer
  (profile: mono-musl-qemu, Raspberry Pi 3B/ARMv8-A；syscall-mono-posix 复用共享 VFS ramfs 核心并注册
   open/read/write/close/lseek/stat/fstat/ftruncate/mkdir/unlink/rmdir/getdents/chdir/getcwd/dup/dup2/rename，
   配合 mmap/brk 提供 musl stdio/文件/目录/时间/内存封装完整闭环，验证 scanf/stdio/fd/dup/extra/dir/memory/time/process/atexit)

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

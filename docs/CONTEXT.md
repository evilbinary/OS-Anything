# Context 接口设计（context.v1）

定位：**机制**，不是策略。`context.v1` 只负责保存/恢复一个执行流的 CPU 状态；
调度策略属于 `sched.v1`，地址空间属于 `vm.paging.v1`，IPC 属于未来的 `ipc.v1`。

目标：x86_64、ARM64、RISC-V 64 三条主线，Cortex-M 作为 MCU 分支。
接口保持架构中立，寄存器差异放在 provider 的汇编实现里。

---

## 1. API

```c
typedef struct oa_context *oa_context_t;
typedef void (*oa_context_entry_t)(void *);

int          context_init(void);
unsigned int context_capacity(void);

int  context_create(oa_context_entry_t entry,
                    void *arg,
                    void *stack,
                    unsigned long stack_size,
                    unsigned int flags,
                    oa_context_t *out);

void         context_switch(oa_context_t next);
oa_context_t context_current(void);
int          context_destroy(oa_context_t ctx);

unsigned long context_caps(void);
unsigned long context_stack_peak(oa_context_t ctx);
```

常量：

```c
#define OA_CONTEXT_FLAG_NONE   0u
#define OA_CONTEXT_FLAG_FPU    (1u << 0)

#define OA_CONTEXT_CAP_FPU     (1ul << 0)
#define OA_CONTEXT_CAP_IRQ     (1ul << 1)   /* reserved: v2 */
#define OA_CONTEXT_CAP_ASPACE  (1ul << 2)   /* reserved: v2 */

#define OA_CONTEXT_OK          0
#define OA_CONTEXT_EINVAL     (-22)
#define OA_CONTEXT_EBUSY      (-16)
#define OA_CONTEXT_ENOSPC     (-28)
#define OA_CONTEXT_ENOTSUP    (-95)
```

## 2. 架构矩阵

| 架构 | 典型目标 | 必须保存 | 栈对齐 | 可选状态 | 地址空间 |
|---|---|---|---|---|---|
| x86_64 | qemu-q35 / PC | `rbx`、`rbp`、`r12`–`r15`、`rsp`、返回地址 | 16 | `rflags`、FPU/SIMD | `cr3`（v2） |
| arm64 | qemu-virt / rpi5 | `x19`–`x28`、`x29`、`x30`、`sp` | 16 | `fpcr`/`fpsr`、`q8`–`q15` | `ttbr0`（v2） |
| riscv64 | qemu-virt / visionfive2 | `ra`、`sp`、`s0`–`s11` | 16 | `fcsr`、`fs0`–`fs11` | `satp`（v2） |
| armv7-m | stm32f407 | `r4`–`r11`、`psp`、`EXC_RETURN` | 8 | `s16`–`s31`、`fpscr` | 无（v1） |

说明：

- `gp` / `tp` 这类全局/每 hart 寄存器不在 v1 上下文里切换；
- 用户态/内核态切换、异常帧属于 v2；
- 地址空间切换只在 `OA_CONTEXT_CAP_ASPACE` 实现里做。

## 3. 状态模型

```
uninitialized
    │ context_init
    ▼
  root (running) ── context_switch ──► ready ── context_switch ──► running
                                          ▲                         │
                                          └─────────────────────────┘

context_create ──► ready ── 首次 switch ──► trampoline ──► entry(arg)
                                                    │
                                                    └── 不返回；由调度器切走
```

- `root` 代表调用 `context_init()` 的那个执行流，不执行 `entry`。
- `context_current()` 在 `context_init()` 前返回 `NULL`。
- `context_destroy()` 只能回收已停止、非当前、非 root 的上下文。
- 上下文对象由 provider 从静态池分配；栈由调用者提供，provider 不拥有栈。

## 4. 切换语义

```c
/* A 执行流 */
context_switch(B);
/* 当 A 再次被调度时，从这里继续 */
```

一次切换做三件事：

1. 保存当前上下文的 callee-saved 寄存器、栈指针和返回地址；
2. 恢复目标上下文的寄存器与栈指针；
3. 如果是首次进入，跳到 trampoline，调用 `entry(arg)`。

关键约束：

- `context_switch()` 只能在普通执行流调用；v1 不支持中断上下文。
- 实现必须保存目标架构 ABI 要求的 callee-saved 寄存器；调用者寄存器可以按 ABI 丢弃。
- `context_caps()` 没有 `OA_CONTEXT_CAP_FPU` 时，不保证 FPU/SIMD 状态跨切换保留；
  协作式切换发生在函数调用边界，普通 C 代码通常不依赖调用者保存的向量寄存器。
- v1 单核、非线程安全；调用者负责串行化。
- `entry` 不允许返回；需要结束时由上层调度器切换到下一个上下文并 `context_destroy()`。

## 5. 栈契约

- `stack_size >= 4096`。
- 栈顶对齐按架构 ABI：

| 架构 | 对齐 |
|---|---|
| x86_64 | 16 |
| arm64 | 16 |
| riscv64 | 16 |
| armv7-m | 8 |

- 栈内存必须在上下文生命周期内有效；provider 不做 malloc。
- provider 可在栈底放保护区，但 ABI 不暴露布局。
- `context_stack_peak()` 返回高水位；不跟踪时返回 0。

## 6. x86_64 实现提示

- SysV AMD64 callee-saved：`rbx`、`rbp`、`r12`–`r15`、`rsp`；返回地址在栈上。
- 首次进入：在栈上构造 trampoline 返回地址和 `entry`/`arg`；
  trampoline 调用 `entry(arg)`，不返回。
- `rflags` 建议保存/恢复；`fxsave64`/`fxrstor64` 可选，由 `OA_CONTEXT_CAP_FPU` 报告。
- v1 不切 `cr3`；独立地址空间留给 `OA_CONTEXT_CAP_ASPACE`。
- `context_switch()` 不关中断；v1 由调用者保证时钟中断不会触发调度。

## 7. ARM64 实现提示

- AAPCS64 callee-saved：`x19`–`x28`、`x29`（FP）、`x30`（LR）、`sp`；栈 16 字节对齐。
- 保存/恢复 `x19`–`x30` 和 `sp`；首次进入用 trampoline 设置 `x30` 和 `entry`/`arg`。
- FP/SIMD：`q8`–`q15` 是 callee-saved 的低 64 位，`fpcr`/`fpsr` 按需保存；
  由 `OA_CONTEXT_CAP_FPU` 报告。
- EL1 协作式切换先做；用户态（EL0）通过异常帧返回，属于 v2。
- `tpidr_el0`（TLS）和 `ttbr0_el1`（地址空间）不在 v1 切换。

## 8. Cortex-M 实现提示

- 任务使用 PSP，异常使用 MSP。
- 协作式切换保存 `r4`–`r11`、`EXC_RETURN`、PSP；首次进入用 trampoline 设置 `LR`。
- FPU 使用时保存 `s16`–`s31` 和 `FPSCR`，或依赖硬件 lazy stacking。
- 抢占式切换走 PendSV，属于 v2。

## 9. RISC-V 实现提示

- RV64（RV32 同理）callee-saved：`ra`、`sp`、`s0`–`s11`；栈 16 字节对齐。
- 保存/恢复 `ra`、`sp`、`s0`–`s11`；首次进入用 trampoline 设置 `ra`。
- `gp` 是全局指针，不切换；`tp` 是每 hart 的线程指针，v1 不按上下文切换。
- FP：`f8`–`f9`、`f18`–`f27`（`fs0`–`fs11`）和 `fcsr` 按需保存；
  由 `OA_CONTEXT_CAP_FPU` 报告。
- S-mode 地址空间用 `satp`，v2 再切；中断抢占用 trap frame + `sstatus`，也属于 v2。

## 10. 与 sched / timer 的关系

```
timer_tick()                      /* 硬件 ISR 或 sim 循环 */
  └─ timer handler
       └─ sched_on_tick(now, current)
            └─ sched_pick_next(now, current) -> task_id
                 └─ context_switch(tcb[task_id].context)
```

- `timer.v1` 只产生 tick；
- `sched.v1` 只回答“下一个是谁”；
- `context.v1` 只回答“怎么换过去”；
- 未来的 `thread.v1` 把任务元数据、上下文和地址空间绑在一起。

## 11. 验证计划

| 用例 | 期望 |
|---|---|
| `context/init` | `context_current() != NULL`，容量 >= 1 |
| `context/create-invalid-stack` | 未对齐或 < 4 KiB 返回 `OA_CONTEXT_EINVAL` |
| `context/switch-ab-x86_64` | A/B 交替打印，串口输出 `A B A B ...` |
| `context/switch-ab-arm64` | 同上，QEMU `virt` |
| `context/switch-ab-riscv64` | 同上，QEMU `virt` |
| `context/switch-ab-armv7m` | 同上，QEMU `netduinoplus2` |
| `context/destroy-current-rejected` | 返回 `OA_CONTEXT_EBUSY` |
| `context/stack-peak` | 返回值 <= `stack_size` |
| unikernel 集成 | UEFI 启动后从 boot 栈切到任务 A/B，再切回 boot |

## 12. 版本边界

v1 只做：

- 单地址空间；
- 协作式切换；
- 单核；
- 调用者提供栈。

v2 再讨论：

- `context_switch_from_irq()` / PendSV / trap frame 抢占；
- `aspace` 绑定与 `cr3` / `ttbr0` / `satp` 切换；
- SMP 与 per-CPU current；
- TLS（`fsbase`/`gsbase`、`tpidr_el0`、`tp`）。

## 13. Provider 计划

接口是同一个 `context.v1`，实现按架构拆成独立 component，避免汇编和
架构头文件互相污染：

| provider | 架构 | 状态 |
|---|---|---|
| `context-x86` | x86_64 | planned |
| `context-arm64` | arm64 | experimental（QEMU virt 已验证） |
| `context-riscv64` | riscv64 | planned |
| `context-armv7m` | arm | planned |

每个 provider 声明 `provides: [context.v1]`、`architectures` 和对应的
`toolchains`；family 的 `interfaces.context` 指向同一个 `context.v1`。

## 14. CPU 操作与抢占

`context.v1` 只做协作式保存/恢复；CPU 级操作拆到 `cpu.v1`：

- `cpu`（arm64）：DAIF 开关、WFI、屏障、generic counter；`cpu-arm64` 是旧 profile 的兼容入口；
- `exception-arm64`：VBAR、向量表、trap frame，使用 `cpu.v1` 的 IRQ 开关/屏障；
- `timer-arm-generic`：CNTP 定时器和 PPI 30，频率来自 `cpu_counter_freq()`；
- `raspi5-qemu` 的抢占式切换走 `exception.v1`，不走 `context_switch`。

`cpu.v1` 的其他 provider（x86 / RISC-V / ARMv7-M）还是 planned。

内存侧由 `pmm.v1` + `mmu.v1` 提供：

- `pmm`：按 `oa_mem_map_t` 动态初始化位图物理页分配，内核/DTB 是 reserved 区域，metadata 自动放入空闲页；
- `mmu-armv8a`：AArch64 stage-1 identity mapping，已和 IRQ 抢占一起验证；
- `aspace-arm64`：per-process TTBR0，用户代码/栈/数据/mmap 均为 4 KiB 页级映射与 COW；四类区域都按需分页，mmap 先保留 VA 再在首次访问时分配。

`loader.v1` + `loader-elf` 已把用户 ELF 放到 0x48000000，`exception_frame_create_user`
从 EL0 进入，`svc #0` 通过 `svc_entry` 回到内核打印；这是最小用户态闭环。

`process.v1` + `process` 已创建 PID、独立用户栈和内核栈；定时器 IRQ 从 EL0
进入 `irq_common`，保存/恢复 `SP_EL0`，在两个进程间抢占切换。`process_exit`
标记 dead、唤醒阻塞等待的 parent，并切到下一个 runnable 进程。

`exception-arm64` 的 `RESTORE_FRAME` 在写入 `SP_EL0/ELR/SPSR` 后重新加载用户
`x1`，避免返回 EL0 时把 `x1` 覆盖成 SPSR 的 NZCV 标志；syscall 返回保留
`x1-x30`，只改 `x0`。

`aspace-arm64` 已实现 per-process `TTBR0`：用户代码共享，栈/数据页独立；
`0x48600000` 区域支持 4K `mmap`，`svc` 分配的页通过 `aspace_map` 映射。
两个进程分别读到 magic 20481/20482、mmap 40961/40962。

`syscall-posix` 已把 POSIX 号接到 syscall 表：

- `write=1`：fd 1/2 走串口，其余 fd 写入 VFS；
- `open=3` / `read=4` / `close=5`：可写 ramfs；
- `lseek=8`：SEEK_SET/CUR/END；
- `unlink=10` / `mkdir=11` / `stat=12` / `getdents=13` / `rmdir=14` / `chdir=15` / `getcwd=16`；
- `wait=7`：阻塞等待子进程，返回 exit code；
- `mmap=9`：PMM + `aspace_map`；
- `getpid=39`；
- `exit=60`：关闭当前进程 fd、重置 cwd、标记 dead、唤醒等待的 parent、切到下一个进程，全部退出后打印 exit code。

`vfs` 是可写内存 ramfs 树：根目录下预置 `/hello.txt`、`/motd`，并创建
`/tmp`；支持目录、路径解析（`.` / `..`）、`O_CREAT/O_EXCL/O_TRUNC/O_APPEND`、
`lseek`、`stat`、`getdents`、`unlink`、`rmdir`。fd 表和 cwd 都按 PID 隔离，
fd 0/1/2 保留给控制台，文件 fd 从 3 开始；进程退出或 fault 时关闭全部 fd
并把 cwd 重置到根目录。仍作为某个进程 cwd 的目录不能被 `rmdir`（返回 EBUSY）。
`usercopy` 校验 0x48000000–0x48800000 的用户指针；EL0 data abort 进入
`sync_entry`，只杀当前进程，不影响其他进程。

用户程序按 PID 分工：PID 1 走 init 路径，阻塞在 `wait`；PID 2 走 worker 路径，
完成后 `exit(42)`。`process_exit` 唤醒 parent，并把 exit code 写进 parent 保存的
SVC frame，parent 从 `wait` 返回后打印 42。

`virtio-blk` 探测 QEMU virt 的 virtio-mmio 槽位（0x0a000000 起，modern
version 2），用一条 8 项 virtqueue 轮询读写扇区；`disk.img` 由 build 生成，
当前 96 MiB（196608 个 512 字节扇区）。内核启动时对扇区 1000 做读-改-写并打印
`block counter`，多次运行计数持续递增，验证了跨 QEMU 运行的持久化。

`oafs` 是 OA-FS v1 快照存储：块 0 是超级块，块 1 起存放 VFS 序列化 payload。
`vfs_init` 启动时加载快照，之后在文件创建/写入/删除等变更后把整棵 VFS 树
重新保存；用户程序对 `/persist.bin` 的计数因此能跨启动递增。

`oafs2` 是 OA-FS v2 磁盘文件系统：LBA 2048 起是超级块，随后是 64 项
inode 表和块位图，目录项/文件数据从 LBA 2080 起连续分配。build 在磁盘
未格式化时写入 `hello.txt`、`motd`、`data.bin`；VFS 把它挂到 `/mnt`，
支持 open/read/write/lseek/stat/getdents/mkdir/unlink/rmdir。文件增长时
分配新的连续块并迁移旧数据；cwd 现在是 per-process 路径字符串，因此
可以 `chdir("/mnt")` 并用相对路径访问磁盘文件。

`fat32` 从 LBA 16384 读取 BPB，沿 FAT 簇链读取 8.3 短名和 LFN 长文件名，
挂到 `/fat`；它支持创建/写入/截断/unlink/mkdir/rmdir，簇分配和双 FAT 副本
会同步更新，目录可跨簇增长。`ext2` 从 LBA 114688 读取 superblock、group
descriptor 和 inode，支持 direct/单级/双间接块，也支持创建/写入/截断/unlink/
mkdir/rmdir，并用块位图/inode 位图分配资源，目录可跨块增长，挂到 `/ext2`。

`fork`/`execve`/COW fork、`kill` 和孤儿进程自动回收均已实现；OA-FS v2、FAT32、ext2 均已可写。

后续契约已落：

- `aspace.v1` / `aspace-arm64`：per-process TTBR0 地址空间（experimental，4 KiB 页级代码/栈/数据/mmap + COW + 按需分页）；
- `vfs.v1` / `vfs`：可写 ramfs 树 + per-process cwd/fd（experimental）；
- `oafs.v1` / `oafs`：VFS 快照持久化（experimental）；
- `oafs2.v1` / `oafs`：可写 OA-FS v2 磁盘文件系统，挂载到 `/mnt`（experimental）；
- `fat32.v1` / `fat32`：可写 FAT32（8.3 + LFN），挂载到 `/fat`（experimental）；
- `ext2.v1` / `ext2`：可写 ext2（direct + 单级间接块），挂载到 `/ext2`（experimental）；
- `posix.v1` / `syscall-posix`：最小 POSIX personality（experimental）；
- `syscall.v1` / `syscall`：SVC 分发表（已实现）；
- `serial.v1` / `uart-pl011`：PL011 串口组件（已实现）。

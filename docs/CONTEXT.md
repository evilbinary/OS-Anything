# Context 接口设计（context.v1，已扩展）

定位：**机制**，不是策略。`context.v1` 负责保存/恢复执行流的完整 CPU 状态；
调度策略属于 `sched.v1`，地址空间属于 `aspace.v1` / `vm.paging.v1`，IPC 属于 `ipc.v1`。

当前接口仍是 **v1**，但已从最初的“单核协作式 callee-saved 切换”扩展为
**完整任务上下文**，覆盖：

- 内核协作式执行流（ROOT / COOP）；
- EL0/内核抢占任务的完整 trap frame（通用寄存器、PC/PSR/SP、FP/SIMD）；
- 异常返回路径的 per-CPU 任务切换（`context_activate` / `context_deactivate`）；
- `aspace` 绑定与切换 hook；
- 架构无关的 trap frame 寄存器角色访问器，供 syscall / 信号 / exec 使用。

---

## 1. API

```c
typedef struct oa_context *oa_context_t;
typedef void (*oa_context_entry_t)(void *);
typedef int (*oa_context_aspace_switch_t)(void *space);

int          context_init(void);
unsigned int context_capacity(void);

/* 协作式内核上下文 */
int  context_create(oa_context_entry_t entry,
                    void *arg,
                    void *stack,
                    unsigned long stack_size,
                    unsigned int flags,
                    oa_context_t *out);
void context_switch(oa_context_t next);

/* 完整任务上下文（异常/系统调用路径） */
int  context_create_user(oa_context_entry_t entry,
                         void *arg,
                         void *user_stack_top,
                         void *kernel_stack,
                         unsigned long kernel_stack_size,
                         void *aspace,
                         unsigned int flags,
                         oa_context_t *out);
int  context_clone(oa_context_t parent,
                   void *kernel_stack,
                   unsigned long kernel_stack_size,
                   void *aspace,
                   oa_context_t *out);
void *context_activate(oa_context_t next);   /* NULL = deactivate */
void context_deactivate(void);

oa_context_t context_current(void);
int          context_destroy(oa_context_t ctx);
unsigned long context_caps(void);
unsigned long context_stack_peak(oa_context_t ctx);

/* 地址空间绑定 */
int   context_bind_aspace(oa_context_t ctx, void *aspace);
void *context_aspace(oa_context_t ctx);
void  context_set_aspace_switch(oa_context_aspace_switch_t fn);

/* 完整 trap frame 与角色寄存器 */
int           context_bind_frame(oa_context_t ctx, void *frame);
void         *context_frame(oa_context_t ctx);
unsigned long context_frame_size(void);
int context_frame_get(const void *frame, unsigned int reg,
                      unsigned long *value);
int context_frame_set(void *frame, unsigned int reg, unsigned long value);
int context_get_reg(oa_context_t ctx, unsigned int reg,
                    unsigned long *value);
int context_set_reg(oa_context_t ctx, unsigned int reg, unsigned long value);
```

常量：

```c
#define OA_CONTEXT_FLAG_NONE    0u
#define OA_CONTEXT_FLAG_FPU     (1u << 0)
#define OA_CONTEXT_FLAG_USER    (1u << 1)
#define OA_CONTEXT_FLAG_ASPACE  (1u << 2)

#define OA_CONTEXT_CAP_FPU      (1ul << 0)
#define OA_CONTEXT_CAP_IRQ      (1ul << 1)
#define OA_CONTEXT_CAP_ASPACE   (1ul << 2)
#define OA_CONTEXT_CAP_SMP      (1ul << 3)

#define OA_CONTEXT_OK           0
#define OA_CONTEXT_EINVAL      (-22)
#define OA_CONTEXT_EBUSY       (-16)
#define OA_CONTEXT_ENOSPC      (-28)
#define OA_CONTEXT_ENOTSUP     (-95)
```

寄存器角色（架构无关）：

```c
OA_CONTEXT_REG_ARG0 .. ARG5          /* C 调用参数 */
OA_CONTEXT_REG_RETURN                /* 返回值 */
OA_CONTEXT_REG_FP / LR / SP / PC / PSR
OA_CONTEXT_REG_SYSCALL_NR
OA_CONTEXT_REG_SYSCALL_ARG0 .. ARG5
```

AArch64 映射示例：`ARG0..ARG5 = x0..x5`，`RETURN = x0`，`LR = x30`，
`SP = SP_EL0`，`PC = ELR_EL1`，`PSR = SPSR_EL1`；
`SYSCALL_NR = x0`，`SYSCALL_ARG0..5 = x1..x6`。

## 2. 架构矩阵

| 架构 | trap frame | 必须保存 | 栈对齐 | FPU/SIMD | 地址空间 |
|---|---|---|---|---|---|
| x86_64 | 176 B | `r15..rax`、vector/error、`rip/cs/rflags/rsp/ss` | 16 | 暂未启用（无 `CAP_FPU`） | hook（`ASPACE`） |
| arm64 | 800 B | `x0-x30`、ELR/SPSR、SP_EL0、`q0-q31`、FPCR/FPSR | 16 | 完整保存/恢复 | hook（`ASPACE`） |
| riscv64 | 560 B | `x1,x3-x31`、原 SP、sepc/sstatus/scause/stval、`f0-f31`、fcsr | 16 | 完整保存/恢复 | hook（`ASPACE`） |
| riscv32 | 160 B | `x0..x31`（x2=SP）、mepc/mstatus/mcause/mtval | 16 | 暂未启用（无 `CAP_FPU`） | hook（`ASPACE`） |
| xtensa | 160 B | `a0..a15`、pc/ps/sar | 16 | 暂未启用（无 `CAP_FPU`） | hook（`ASPACE`） |
| armv7-m | 64 B | `r4-r11` + 硬件帧 `r0-r3,r12,lr,pc,xpsr` | 8 | 暂未启用 | 无（无 MMU） |

- `entry` 不允许返回；需要结束时由上层调度器切换到下一个上下文并 `context_destroy()`。
- `context_activate()` 只负责把目标 trap frame 设为当前并调用 aspace hook；
  “下一个是谁”仍由 `sched.v1` / 内核调度代码决定。
- `context_destroy()` 拒绝任意 CPU 的当前上下文和 root（返回 `OA_EBUSY`）。

## 3. 状态模型

```
uninitialized
    │ context_init
    ▼
  root (running) ── context_switch ──► ready ── context_switch ──► running

context_create / context_create_user / context_clone
    └──► ready ── context_activate ──► running ── trap/activate ──► ready
                                      │
                                      └── context_deactivate ──► idle(current=NULL)
```

- `root` 代表调用 `context_init()` 的 boot CPU 执行流。
- `context_current()` 是 **per-CPU** 的：`context_activate()` / `context_deactivate()`
  更新当前 CPU 的 current，适合 SMP 调度。
- 每个 CPU 的 TRAP 上下文状态在异常返回切换时由 `context_activate()` 维护；
  调度器仍单独维护 PID/进程状态。

## 4. 切换语义

### 4.1 协作式内核切换

```c
context_switch(g_ctx_a);
/* 当 root 再次被调度时，从这里继续 */
```

`context_switch()` 保存 ROOT/COOP 上下文的 callee-saved GPR、栈指针和返回地址；
`CAP_FPU` 打开时保存 callee-saved FP/SIMD 状态（arm64: `q8-q15`、FPCR/FPSR；
riscv64: `fs0-fs11`、fcsr）。trampoline 进入 `entry(arg)`。

### 4.2 抢占任务切换（异常返回路径）

```text
exception SAVE_FRAME                 (context 提供的帧保存宏)
  └─ irq_entry / svc_entry(frame)
       ├─ process_set_frame(pid, frame)   -> context_bind_frame()
       ├─ 调度策略选择 next PID
       ├─ process_switch_to(next)
       │    ├─ process_set_current(next)
       │    └─ context_activate(next ctx)
       │         ├─ aspace hook -> aspace_switch(next aspace)
       │         └─ 标记旧 TRAP ready / 新 TRAP running，更新 per-CPU current
       └─ 返回 next trap frame
exception RESTORE_FRAME              (context 提供的帧恢复宏)
  └─ eret / sret / iretq
```

- **AArch64**：`context-arm64/include/context_frame_arm64.inc` 拥有 800 字节
  trap frame 的保存/恢复宏；`exception-arm64/src/vectors.S` 只保留向量表和分发。
- **RISC-V 64**：`context-riscv64/include/context_frame_riscv64.inc` 拥有 560 字节
  trap frame（含 F/D 寄存器）的保存/恢复宏；`exception-riscv64/src/vectors.S`
  使用它完成 trap 入口/返回。
- **x86_64**：trap frame 为 176 字节，`exception-x86-64` 与 `context-x86` 共享布局；
  FPU/SIMD 尚未纳入，`context_caps()` 不报告 `CAP_FPU`。
- `context_activate()` 先执行注册的 aspace hook；hook 失败时不切换 current。

### 4.3 系统调用 / 信号 / exec

内核不再直接写 `frame[0]`、`frame[31]` 等偏移，而是：

- `context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_NR/ARG*, &v)` 读取系统调用参数；
- `context_frame_set(frame, OA_CONTEXT_REG_RETURN, ret)` 写返回值；
- 信号投递用 `context_frame_get/set` 读写 `RETURN/LR/PC/SP/PSR`，并按
  `context_frame_size()` 导出/恢复完整 trap frame；
- `execve` 通过寄存器角色重置入口、栈、参数和 PSR；
- `process_set_result()` 成为唤醒/事件/管道返回值的统一入口。

## 5. 栈契约

- `stack_size >= 4096`。
- 栈顶对齐：x86_64 / arm64 / riscv64 / riscv32 / xtensa 为 16，armv7-m 为 8。
- 栈内存由调用者提供，provider 不 malloc；上下文生命周期内必须有效。
- `context_stack_peak()` 跟踪已观察到的最高栈使用；不跟踪时返回 0。

## 6. 与 sched / aspace / exception 的关系

- `sched.v1` 只回答“下一个 PID 是谁”；
- `process.v1` 把 PID 映射到 `oa_context_t`，管理生命周期和延迟销毁；
- `context.v1` 回答“怎么保存/恢复 CPU 状态、如何切换 trap frame”；
- `aspace.v1` 仍是地址空间实现；`process_init()` 把 `aspace_switch` 注册为
  context 的 aspace hook，因此 `context_activate()` 自动完成 TTBR0/页表切换；
- `exception.v1` 负责 VBAR/IDT/stvec 与异常分发，trap frame 布局与保存/恢复
  序列由 context provider 提供。

## 7. 各架构实现

### 7.1 AArch64（`context-arm64`，experimental）

- 完整 800 字节 trap frame：`x0-x30`、ELR/SPSR、SP_EL0、`q0-q31`、FPCR/FPSR。
- 协作式切换保存 `x19-x30`、`q8-q15`、FPCR/FPSR。
- `context_caps()` 返回 `FPU | IRQ | ASPACE | SMP`。
- 池容量 128，per-CPU current 支持 8 CPUs；静态池通过 spinlock 保护。
- `exception-arm64` 直接引用 context 提供的帧宏，不再重复定义布局。

### 7.2 RISC-V 64（`context-riscv64`，experimental）

- 完整 560 字节 trap frame：整数寄存器、sepc/sstatus/scause/stval、`f0-f31`、fcsr。
- 异常初始化与 `context_init()` 打开 `sstatus.FS`，trap 保存/恢复 F/D 状态。
- 协作式切换保存 `ra/s0-s11`、`fs0-fs11`、fcsr。
- `context_caps()` 返回 `FPU | IRQ | ASPACE | SMP`。

### 7.3 x86_64（`context-x86`，experimental）

- 完整 GPR trap frame 176 字节，与 `exception-x86-64` 的压栈布局一致。
- 协作式切换保存 System V callee-saved：`rbx/rbp/r12-r15/rsp/返回地址`。
- 支持 `IRQ | ASPACE | SMP`；FPU/SIMD 状态尚未接入（不报告 `CAP_FPU`）。
- `exception_frame_create` 共享 context 帧初始化逻辑，修正了原 `rdi` 偏移。

### 7.4 Cortex-M（`context-armv7m`，experimental）

- 定义 64 字节组合异常帧：软件保存 `r4-r11` + 硬件帧
  `r0-r3/r12/lr/pc/xpsr`。
- 协作式切换 `push {r4-r11,r12,lr}` / `pop {r4-r11,r12,pc}`。
- 提供完整 API 与寄存器角色访问器；当前仓库没有可运行的 Cortex-M
  `exception-armv7m` / `boot-stm32` 内核，尚未做 QEMU 集成验证。

### 7.5 RISC-V 32（`context-riscv32`，experimental）

- 完整 160 字节帧模型：`x0..x31`（x2=SP）、mepc/mstatus/mcause/mtval；
  FPU 暂未启用。
- 协作式切换在 64 字节栈帧保存 `ra/s0-s11`，trampoline 以 `s0=entry`、
  `s1=arg` 进入任务。
- `context_caps()` 返回 `IRQ | ASPACE`；单核，不报告 `SMP`/`FPU`。
- `esp32-c3-qemu` 通用 kernel A/B 上下文自测通过，并由 TIMG0 4 Hz 中断抢占切换
  A/B/C 三个任务（`[oa] sched A/B/C`、`[oa] tick 4`）。

### 7.6 Xtensa LX6（`context-xtensa`，experimental）

- 完整 160 字节帧模型：`a0..a15`、pc/ps/sar；FPU 暂未启用。
- call0 ABI 协作式切换在 32 字节栈帧保存 `a0/a12-a15`，trampoline 以
  `a12=entry`、`a13=arg` 调用任务入口。
- `context_caps()` 返回 `IRQ | ASPACE`；单核，不报告 `SMP`/`FPU`。
- `esp32-qemu` 通用 kernel A/B 上下文自测通过（PS 在启动时清除 EXCM），并由
  TIMG0 4 Hz 中断抢占切换 A/B/C 三个任务（`[oa] sched A/B/C`、`[oa] tick 4`）。

## 8. 当前系统接入情况

| 系统/组件 | 接入方式 | 验证 |
|---|---|---|
| `basic-os-qemu` / `raspi3-qemu` / `rk3568-z96a` | 通用 kernel 启动时创建 A/B 协作式上下文，交替打印后销毁并检查 current 不可销毁 | arm64 QEMU basic-os 8/8、raspi3 8/8；rk3568 构建通过 |
| `riscv-virt-qemu` | 通用 kernel A/B 协作式上下文自测（含 FP 切换） | QEMU RISC-V 通过 |
| `x86-64-qemu` | 通用 kernel A/B 协作式上下文自测 | QEMU x86-64 通过 |
| `esp32-qemu` / `esp32-c3-qemu` | 通用 kernel A/B 协作式上下文自测 + TIMG0 4 Hz 中断抢占 A/B/C 轮转调度 | QEMU esp32 / esp32c3 通过 |
| `kernel-posix`（`arm64-qemu` / `moss-550w` / `xiaoai-lx04`） | `process` 使用 `context_create_user/clone`；调度切换走 `process_switch_to -> context_activate`；SVC/信号/exec 使用角色寄存器访问器 | arm64-qemu 107/107、moss-550w 8/8、xiaoai-lx04 20/20 |
| `microkernel`（三个 arm64 微内核 profile） | 同上；任务创建/退出/阻塞切换全部经过 context；aspace hook 完成地址空间切换 | arm64-microkernel-qemu 158/158、arm64-microkernel-userdrivers-qemu 144/144、arm64-microkernel-devices-qemu 80/80 |
| `context-armv7m` | 组件源码可编译；无 Cortex-M 内核/boot 集成 | 仅编译检查 |

## 9. 验证用例

| 用例 | 期望 |
|---|---|
| `context/init` | `context_current() != NULL`，容量 >= 1 |
| `context/create-invalid-stack` | 未对齐或 < 4 KiB 返回 `OA_CONTEXT_EINVAL` |
| `context/switch-ab-x86_64` | A/B 交替打印 `[oa] context A/B` 并恢复 root |
| `context/switch-ab-arm64` | 同上，arm64 QEMU `virt` |
| `context/switch-ab-riscv64` | 同上，含 FP 切换，QEMU `virt` |
| `context/switch-ab-riscv32` | RV32IMC，A/B 协作切换 + TIMG0 抢占调度 A/B/C，QEMU `esp32c3` |
| `context/switch-ab-xtensa` | Xtensa call0 ABI，A/B 协作切换 + TIMG0 抢占调度 A/B/C，QEMU `esp32` |
| `context/switch-ab-armv7m` | 布局/协作切换编译验证；尚无 QEMU profile |
| `context/destroy-current-rejected` | 返回 `OA_CONTEXT_EBUSY` |
| `context/create-user-frame` | trap frame 入口/参数/SP/PSR 正确 |
| `context/clone-resume-zero` | fork 子上下文返回寄存器为 0 |
| `context/activate-per-cpu` | `context_activate` 更新当前 CPU 并触发 aspace hook |
| 系统集成 | kernel-posix/microkernel 的 fork/preempt/signal/exec 回归通过 |

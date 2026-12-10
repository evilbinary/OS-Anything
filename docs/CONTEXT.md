# Context 接口设计（context.v1）

定位：**机制**，不是策略。`context.v1` 只负责保存/恢复一个执行流的 CPU 状态；
调度策略属于 `sched.v1`，地址空间属于 `vm.paging.v1`，IPC 属于未来的 `ipc.v1`。

目标：先支持 unikernel 的协作式双任务切换，再扩展到时钟中断抢占；
x86_64 优先，Cortex-M 随后。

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

## 2. 状态模型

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

## 3. 切换语义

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
- 实现必须保存 ABI 要求的 callee-saved 寄存器；调用者寄存器可以按 ABI 丢弃。
- `context_caps()` 没有 `OA_CONTEXT_CAP_FPU` 时，不保证 FPU/SIMD 状态跨切换保留；
  协作式切换发生在函数调用边界，普通 C 代码通常不依赖调用者保存的 XMM。
- v1 单核、非线程安全；调用者负责串行化。
- `entry` 不允许返回；需要结束时由上层调度器切换到下一个上下文并 `context_destroy()`。

## 4. 栈契约

- `stack_size >= 4096`。
- x86_64：栈顶按 16 字节对齐；ARM：8 字节对齐。
- 栈内存必须在上下文生命周期内有效；provider 不做 malloc。
- provider 可在栈底放保护区，但 ABI 不暴露布局。
- `context_stack_peak()` 返回高水位；不跟踪时返回 0。

## 5. x86_64 实现提示

- SysV AMD64 callee-saved：`rbx`、`rbp`、`r12`–`r15`、`rsp`；返回地址在栈上。
- 首次进入：在栈上构造 trampoline 返回地址和 `entry`/`arg`；
  trampoline 调用 `entry(arg)`，不返回。
- `rflags` 建议保存/恢复；`fxsave64`/`fxrstor64` 可选，由 `OA_CONTEXT_CAP_FPU` 报告。
- v1 不切 `cr3`；独立地址空间留给 `OA_CONTEXT_CAP_ASPACE`。
- `context_switch()` 不关中断；v1 由调用者保证时钟中断不会触发调度。

## 6. Cortex-M 实现提示

- 任务使用 PSP，异常使用 MSP。
- 协作式切换保存 `r4`–`r11`、`EXC_RETURN`、PSP；首次进入用 trampoline 设置 `LR`。
- FPU 使用时保存 `s16`–`s31` 和 `FPSCR`，或依赖硬件 lazy stacking。
- 抢占式切换走 PendSV，属于 v2。

## 7. 与 sched 的关系

```
sched_pick_next(now, current) -> task_id
tcb[task_id].context
context_switch(tcb[task_id].context)
```

- `sched.v1` 只回答“下一个是谁”；
- `context.v1` 只回答“怎么换过去”；
- 未来的 `thread.v1` 把任务元数据、上下文和地址空间绑在一起。

## 8. 验证计划

| 用例 | 期望 |
|---|---|
| `context/init` | `context_current() != NULL`，容量 >= 1 |
| `context/create-invalid-stack` | 未对齐或 < 4 KiB 返回 `OA_CONTEXT_EINVAL` |
| `context/switch-ab` | A/B 两个栈交替打印，串口输出 `A B A B ...` |
| `context/destroy-current-rejected` | 返回 `OA_CONTEXT_EBUSY` |
| `context/stack-peak` | 返回值 <= `stack_size` |
| unikernel 集成 | UEFI 启动后从 boot 栈切到任务 A/B，再切回 boot |

## 9. 版本边界

v1 只做：

- 单地址空间；
- 协作式切换；
- 单核；
- 调用者提供栈。

v2 再讨论：

- `context_switch_from_irq()` / PendSV 抢占；
- `aspace` 绑定与 `cr3` 切换；
- SMP 与 per-CPU current；
- TLS（`fsbase`/`gsbase`）。

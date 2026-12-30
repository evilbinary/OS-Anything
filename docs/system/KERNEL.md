# OA Kernel 设计

版本：v0.1（已实现并持续同步）
状态：`microkernel family` 当前实现说明 + 设计目标
定位：能力制微内核，**microkernel family** 的唯一特权代码
说明：个人系统由 profile 组合 components 生成；本文只描述 microkernel 的内核。
目标架构：ARM64 / ARMv7-A（已实现）→ x86_64 / riscv64（后续）
语言：C11 + 少量汇编

> 当前可运行实现：ARM64（QEMU virt、SC8280XP UEFI）与 ARMv7-A（QEMU virt、T113-S3 / RV1103）
> 的 `microkernel` + 独立 `ipc.v1` 组件 + `syscall-mk`，EL0 `console`/`clock`/`init`/`vfs`/
> `service`/`shell` 与用户态 `block`/输入/显示服务运行在多个 profile 中，例如
> `profiles/raspi5-microkernel-qemu`、`raspi5-microkernel-userdrivers-qemu`、
> `raspi5-microkernel-devices-qemu`、`armv7a-microkernel-qemu`、
> `sc8280xp-microkernel-qemu`、`identity-qemu`、`yui-microkernel-qemu`。
> 当前实现已包含：独立 `ipc.v1` 端点/消息队列/notification、统一 `cap.v1` 能力表
> （endpoint/IRQ/SHM/notification，派生/转移/递归撤销）、SMP 双核与 SGI reschedule
> IPI、ASID 定向 TLB shootdown、完整 EL0/EL1 FP/SIMD trap frame、W^X 与页级 COW、
> 用户态 virtio-block 服务与 OAFS/FAT32/ext2 持久化，以及 SC8280XP 音频/触摸/网络等
> 平台驱动服务。x86_64/riscv64 微内核、实时调度和 lockdep 等仍属后续目标。

---

## 1. 范围与原则

### 1.1 内核只做五件事

1. **能力**：谁能对哪个对象做什么。
2. **IPC**：任务之间如何通信、如何转移能力。
3. **调度**：CPU 时间给谁。
4. **内存**：地址空间、共享内存、页表。
5. **中断/定时器**：硬件事件如何变成用户态可处理的消息。

文件系统、网络、驱动、图形、AI 全部在用户态。内核里没有 ext4、没有 TCP、没有 USB 栈。

### 1.2 设计原则

- **无环境权限（no ambient authority）**：任务只能通过手里的 capability 行事。
- **机制与策略分离**：内核给机制，策略在用户态（谁能启动、能访问什么）。
- **最小特权**：驱动只拿到它需要的 MMIO/IRQ/DMA 能力。
- **可移植**：内核只依赖 `arch/` 与 `platform/` 两层薄接口。
- **可重启**：任何用户态服务崩溃，设备管理器可以重启它。
- **不为性能牺牲接口**：先正确，再用快速路径优化。
- **不移植 Linux 内核代码**：GPL 与工程复杂度都不合适；BSD/MIT 用户态代码可按需移植。

### 1.3 非目标（v1）

- POSIX 兼容（作为用户态 personality 以后再说）。
- 32 位、老式 BIOS（先 UEFI）。
- 实时硬保证（先软实时）。
- GPU/NPU 驱动（先软件渲染 + CPU 推理）。
- 热迁移、虚拟化宿主、容器。

---

## 2. 启动流程

```
UEFI 固件
  │  读 FAT32 ESP
  ▼
\EFI\OA\BOOTX64.EFI            （自己的 loader，不依赖 GRUB/Limine/EDK2）
  │  读 oa.cfg
  │  取 memory map / GOP framebuffer / ACPI RSDP
  │  加载 kernel.elf + initrd.cpio
  │  ExitBootServices()
  ▼
kernel entry(boot_info)
  │  arch 初始化：GDT/IDT、页表、栈
  │  mm 初始化：buddy、直接映射、slab
  │  cap/sched/ipc/irq/timer 初始化
  │  创建 init 任务，授予 bootstrap caps
  ▼
userspace init
  │  启动 device manager
  │  枚举 PCIe / DT / ACPI
  │  加载驱动
  │  启动 fs / net / display / input / ai / know / agent
  ▼
shell（YUI）
```

### 2.1 Boot Info

loader 与内核之间只传一个结构：

```c
#define OA_BOOT_MAGIC 0x4F414254u   /* "OABT" */

struct oa_boot_info {
    uint32_t magic;
    uint32_t version;

    uint64_t memmap;        /* struct oa_mem_region[] */
    uint64_t memmap_len;
    uint64_t memmap_entry_size;

    uint64_t framebuffer;   /* struct oa_fb_info */
    uint64_t acpi_rsdp;     /* 0 if none */
    uint64_t dtb;           /* 0 if none */

    uint64_t initrd;        /* physical address */
    uint64_t initrd_len;

    uint64_t cmdline;
    uint64_t efi_system_table;
};
```

约定：

- loader 负责把内核放到任意可用物理地址；内核自己建立高半区映射。
- initrd 是 cpio（newc）格式，含 init、device manager、基础驱动。
- ACPI 与 DTB 二选一；两者都有时以平台配置为准。
- framebuffer 是 GOP 提供的线性帧缓冲；没有则用串口控制台。

### 2.2 多架构引导

| 架构 | 固件 | loader | 说明 |
|---|---|---|---|
| x86_64 | UEFI | `BOOTX64.EFI` | 首选；QEMU q35 + OVMF |
| arm64 | UEFI 或 U-Boot | `BOOTAA64.EFI` / FIT | QEMU virt；真机用 U-Boot |
| riscv64 | OpenSBI + U-Boot | FIT / `BOOTRISCV64.EFI` | QEMU virt；VisionFive 2 类板子 |

引导器本身也要“从零”：只用 UEFI 协议，不引入 EDK2 框架。

---

## 3. 对象与能力

### 3.1 内核对象

| 对象 | 作用 | 关键方法 |
|---|---|---|
| `Task` | 地址空间 + 能力空间 | create, suspend, resume, exit |
| `Thread` | 执行流 | create, start, yield, exit |
| `Endpoint` | 同步 IPC 端点 | send, recv, call, reply |
| `Notification` | 异步事件/中断 | signal, wait |
| `MemObj` | 物理页集合，可映射 | map, unmap, share |
| `Irq` | 中断能力 | ack, mask, unmask |
| `Device` | MMIO + IRQ + DMA 域 | grant, reset |
| `Timer` | 定时器 | set, cancel |
| `Debug` | 调试能力 | read, write, halt |

对象不暴露全局名字。任务拿到的是 capability，不是指针，也不是文件描述符表里的整数。

### 3.2 Capability

```c
typedef struct {
    int used;
    unsigned int token;
    int pid;
    unsigned int kind;    /* ENDPOINT / IRQ / SHM / DEVICE */
    unsigned int object;
    unsigned int rights;
    unsigned int parent;  /* 父 token，0 为根 */
    int revoked;
    int base;             /* 启动期基础 cap */
} oa_cap_t;
```

- 内核维护统一的 cap 表（`cap.v1`），按 `pid + kind + object + token` 索引；
- 能力带权限位：`READ`、`WRITE`、`EXEC`、`GRANT`、`REVOKE`、`CONTROL`、`SEND`、`RECV`、`MAP`；
- `cap_derive` 只能收窄权限，不能放大；
- `cap_revoke_token` / `cap_revoke_object` / `cap_release` 递归撤销派生能力；
- IPC endpoint、IRQ、共享内存对象各自只保存对象状态，授权统一查 cap 表；
- 用户态 `oa_iface_t` 只是本地可调用句柄（ops/ctx/binding），不是安全能力；
- 内核不解释“用户/组”；策略全在用户态。

### 3.3 启动能力

`init` 任务拿到的最小集合：

- 串口/控制台设备能力
- 全部物理内存的 `MemObj`（用于建堆、分配）
- 引导信息页
- 一个“命名服务”端点（用于发布设备管理器、文件系统等）
- 创建任务/线程的能力

之后所有能力都由 `init` 或设备管理器按策略分发。

---

## 4. 系统调用 ABI

x86_64 用 `syscall`，arm64 用 `svc #0`，riscv64 用 `ecall`。
约定：`a0` = 调用号，`a1..a5` = 参数，返回值在 `a0`，错误码为负。

| nr | 名称 | 作用 |
|---|---|---|
| 0 | `oa_cap_derive` | 派生能力（收窄权限） |
| 1 | `oa_cap_revoke` | 撤销能力及其派生 |
| 2 | `oa_cap_drop` | 释放槽位 |
| 3 | `oa_ipc_send` | 发送消息（可阻塞/超时） |
| 4 | `oa_ipc_recv` | 接收消息 |
| 5 | `oa_ipc_call` | 发送并等待回复 |
| 6 | `oa_ipc_reply` | 回复调用 |
| 7 | `oa_notify` | 触发通知位 |
| 8 | `oa_wait` | 等待通知位（可超时） |
| 9 | `oa_task_create` | 创建任务/地址空间 |
| 10 | `oa_task_exit` | 退出任务 |
| 11 | `oa_thread_create` | 创建线程 |
| 12 | `oa_thread_exit` | 退出线程 |
| 13 | `oa_thread_yield` | 让出 CPU |
| 14 | `oa_vm_map` | 映射 MemObj 到地址空间 |
| 15 | `oa_vm_unmap` | 解除映射 |
| 16 | `oa_vm_protect` | 修改映射权限 |
| 17 | `oa_mem_alloc` | 分配物理页，返回 MemObj |
| 18 | `oa_mem_free` | 释放 MemObj |
| 19 | `oa_irq_ack` | 确认中断 |
| 20 | `oa_clock_get` | 读取单调时钟 |
| 21 | `oa_clock_set` | 设置线程超时/睡眠 |
| 22 | `oa_debug` | 调试输出/自检 |
| 23 | `oa_sysinfo` | 查询 CPU/内存/版本 |

原则：

- 不提供 `open/read/write`。文件是用户态 `fs` 服务的能力。
- 不提供 `socket`。网络是用户态 `net` 服务的能力。
- 不提供 `mmap` 文件。文件映射由 `fs` 服务把 MemObj 传给客户端。
- 所有阻塞调用都带超时，避免内核里出现不可中断等待。

### 4.1 任务创建示例

```c
/* 用户态 ELF loader：读取 ELF，按段分配 MemObj，映射，创建线程 */
oa_cap_t task = oa_task_create(0);
oa_cap_t mem  = oa_mem_alloc(seg_size, OA_MEM_ANON);
oa_vm_map(task, mem, seg_vaddr, 0, seg_size, OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC);
oa_cap_t th   = oa_thread_create(task, entry, stack_top, arg, PRIO_NORMAL);
```

内核不解析 ELF。ELF 解析、动态链接、sandbox 配置都在用户态。

---

## 5. IPC

### 5.1 消息格式

```c
struct oa_msg {
    uint32_t label;         /* 协议/方法 */
    uint32_t badge;         /* 发送方标识（内核填） */
    uint64_t words[8];      /* 内联参数/返回值 */
    oa_cap_t caps[4];       /* 能力转移 */
    uint32_t cap_count;
    uint32_t flags;
    oa_cap_t mem;           /* 可选：共享内存对象 */
    uint64_t mem_len;
};
```

- 小消息（≤64B）走寄存器快速路径。
- 大块数据用 `MemObj` 共享，不拷贝。
- 能力随消息转移，接收方拿到新槽位。
- 发送方可以指定 badge，接收方据此识别“是谁在调用”。

### 5.2 语义

| 调用 | 行为 |
|---|---|
| `ipc_send` | 阻塞直到接收方取走，或超时 |
| `ipc_recv` | 阻塞直到有消息，或超时 |
| `ipc_call` | 发送 + 等待一次性回复 |
| `ipc_reply` | 回复挂起的 call |

- 端点有队列深度上限；满了返回 `OA_EAGAIN`。
- 支持优先级继承：低优先级服务端临时继承调用方优先级，避免优先级反转。
- 支持“坏端点”错误：对端任务退出时，等待者收到 `OA_EPIPE`。
- 中断通过 `Notification` 投递，不直接跑用户态 ISR。

### 5.3 为什么不用共享内存做所有 IPC

共享内存快，但同步复杂、生命周期难管、容易泄露。
默认消息传递 + 显式共享内存，是安全与性能的折中。

---

## 6. 调度

### 6.1 调度类

| 类 | 用途 | 策略 |
|---|---|---|
| `RT` | 音频、输入、显示刷新 | 固定优先级，最短时间片 |
| `INTERACTIVE` | shell、编辑器、UI | 优先级 + 小步长 + 唤醒提升 |
| `NORMAL` | 系统服务、编译 | 轮转 |
| `BATCH` | 索引、模型推理、后台任务 | 低优先级，CPU 配额 |

### 6.2 实现

- 每 CPU 一个运行队列，32 个优先级，位图找下一个 O(1)。
- 上下文切换走 `context.v1`（见 [CONTEXT](../CONTEXT.md)）：`process` 用 `context_create_user` / `context_clone` 保存完整任务 trap frame；异常返回路径通过 `context_activate()` 标记 per-CPU current 并触发 aspace hook，协作式内核流通过 `context_switch()` 切换。
- 时间片 4ms；`INTERACTIVE` 唤醒时临时提升。
- 每任务 CPU 预算：默认 50% 配额，超出降级到 `BATCH`。
- 空闲时 `WFI`；支持 tickless（后续）。
- 多核负载均衡：v1 用简单 pull，v2 再做 per-core 调度域。

### 6.3 与 AI 工作负载的关系

推理是长时计算，不能占满交互队列：

- `ai` 服务默认 `BATCH`，有前台请求时临时提升到 `NORMAL`。
- 模型推理线程按 token 分批让出，保证 UI 60fps。
- 视觉/索引任务只在空闲或插电时跑（策略在用户态）。

---

## 7. 内存

### 7.1 物理内存

- Buddy allocator，order 0–10（4KiB–4MiB）。
- 每 CPU 页缓存，减少锁竞争。
- 保留区：内核映像、boot info、initrd、ACPI、MMIO。
- 大页：2MiB/1GiB，用于内核直接映射和模型权重。

### 7.2 虚拟内存

- 每任务独立页表；内核高半区共享。
- 用户空间布局：

```
0x0000_0000_0000_1000  text
0x0000_0000_1000_0000  rodata
0x0000_0000_2000_0000  data/bss
0x0000_0000_4000_0000  heap（向上）
0x0000_7fff_ffff_0000  stack（向下）
0x0000_8000_0000_0000  shared mmap（向上）
```

- W^X：可写不可执行，可执行不可写。
- 用户/内核页表隔离（KPTI 视性能需要）。
- SMEP/SMAP（x86）、PAN/UAO（arm64）、SUM（riscv）。
- 缺页处理：v1 预映射；v2 支持按需分页与 COW。
- 共享内存：`MemObj` 可映射到多个任务，用于帧缓冲、模型权重、IPC 大块。

### 7.3 内核内存

- Slab 分配器：固定大小对象（task/thread/cap/endpoint）。
- 内核栈：每线程 16KiB，带 guard page。
- 不在内核里做动态大块分配；大块走 `MemObj`。

### 7.4 DMA

- v1：驱动是可信的，直接物理 DMA；设备管理器限制设备域。
- v2：IOMMU/SMMU 隔离，每个设备一个 DMA 域。
- 缓冲区必须来自 pinned `MemObj`，禁止栈上 DMA。

---

## 8. 中断、定时器、SMP

### 8.1 中断

- 内核只做：屏蔽、记录、投递 `Notification`、EOI。
- 用户态驱动 `wait` 到通知后，读设备、处理、`irq_ack`。
- 中断亲和性可配置到指定 CPU。
- MSI/MSI-X 由 PCIe 子系统分配。

### 8.2 定时器

- 每 CPU 一个高精度定时器（TSC/ARM generic/RISC-V timer）。
- 时间轮处理超时、睡眠、IPC 超时。
- `oa_clock_get` 返回纳秒单调时间；墙钟由 RTC 服务提供。

### 8.3 SMP

- 启动时解析 ACPI MADT / PSCI / SBI HSM，拉起 AP。
- 每 CPU 数据：当前线程、运行队列、IPI 状态。
- IPI：reschedule、TLB shootdown、halt。
- 锁：自旋锁 + 中断禁用；锁顺序文档化；开启 lockdep（调试构建）。

当前实现：ARM64 QEMU 通过 PSCI HVC 启动 CPU1，CPU1 启用 MMU、GIC CPU 接口和独立 CNTP timer；per-CPU current/aspace，SVC/IRQ/缺页入口使用递归 BKL；microkernel 已让 console/clock/init 与 worker/shell 分居 CPU0/CPU1，IPC wake 通过 SGI 1 reschedule IPI 立即投递。ARM64/ARMv7-A 均实现了按 ASID 与目标 CPU mask 的定向 TLB shootdown（`OA_MK_IPI_TLB`）。远端 halt IPI、lockdep 等仍待完善。

---

## 9. HAL：arch 与 platform

### 9.1 arch 接口（每架构实现）

```c
void     arch_init_early(void);
void     arch_init_mmu(void);
void     arch_init_irq(void);
void     arch_init_timer(void);
void     arch_init_smp(void);
void     arch_context_switch(struct thread *prev, struct thread *next);
void     arch_enter_user(uintptr_t entry, uintptr_t sp);
uintptr_t arch_syscall_entry(...);
void     arch_tlb_flush(...);
void     arch_ipi_send(int cpu, int reason);
void     arch_halt(void);
```

### 9.2 platform 接口（每平台实现）

```c
void     platform_init(void);
int      platform_irq_controller_init(void);
int      platform_pcie_init(void);
void     platform_reboot(void);
void     platform_shutdown(void);
uint64_t platform_rtc_read(void);
int      platform_power_init(void);
```

### 9.3 新架构移植清单

1. 启动入口与早期串口。
2. 页表与地址空间切换。
3. 异常/中断向量。
4. 系统调用入口与上下文切换。
5. 定时器与 IPI。
6. SMP 启动。
7. 原子操作/内存屏障。
8. 用户态进入/退出。
9. QEMU 启动测试。

做到这 9 条，内核就能跑；驱动与平台支持再逐步加。

---

## 10. 驱动模型

### 10.1 用户态驱动

一个驱动就是一个受限任务：

```toml
name = "virtio-blk"
match = ["pci:1af4:1001", "dt:virtio,blk"]
protocol = "block"
resources = { mmio = true, irq = 1, dma = true }
```

设备管理器：

1. 枚举 PCIe / DT / ACPI。
2. 匹配驱动 manifest。
3. 创建任务，授予 MMIO 区域、IRQ、DMA 能力。
4. 驱动注册服务端点（block/net/input/display/audio）。
5. 驱动崩溃 → 设备重置 → 重启任务。

### 10.2 驱动协议

| 协议 | 方法（示例） |
|---|---|
| `block` | `read(offset, len) -> MemObj`、`write(offset, MemObj)`、`flush`、`info` |
| `net` | `tx(frame)`、`rx() -> frame`、`mac`、`link` |
| `input` | `event() -> {type, code, value}` |
| `display` | `create_surface(w,h,format)`、`flip(surface)`、`set_mode` |
| `audio` | `audio.v1`：`init/poll/write/set_volume/drain/stop/get_status`（48 kHz 立体声 S16_LE） |

### 10.3 为什么驱动放用户态

- 新硬件支持不需要改内核。
- 驱动崩溃可恢复，不会蓝屏。
- 驱动可以用不同语言写（C/Rust）。
- 能力模型天然限制驱动能碰的内存和设备。

代价：中断/IPC 开销。对块/网/输入足够；对高频 GPU 命令提交，后续用共享环 + 批处理优化。

---

## 11. 用户态启动顺序

```
init
 ├─ devmgr        设备枚举、驱动加载
 ├─ fs             oafs + FAT32 + initramfs
 ├─ console        串口/帧缓冲文本控制台
 ├─ net            lwIP 或原生协议栈 + TLS
 ├─ display        帧缓冲/合成器后端
 ├─ input          键盘/鼠标/触摸
 ├─ audio          snd-sc8280xp / virtio-snd（QEMU virt）
 ├─ ai             yyllm + embedding + vision
 ├─ know           图存储 + FTS + 向量索引 + 证据
 ├─ agent          规划器 + 工具调用 + 租约
 └─ shell          YUI + 窗口管理 + 启动器
```

每个服务都通过命名服务端点注册；客户端拿到的是能力，不是全局路径。

### 11.1 命名服务

- `init` 持有一个命名服务端点。
- 服务启动后 `register("fs", ep_cap)`。
- 客户端 `lookup("fs")` 得到端点能力。
- 策略（谁能 lookup 什么）由 `policy` 服务决定。
- 没有 `/dev` 全局文件系统；设备通过能力访问。

### 11.2 POSIX/WASM personality（以后）

- 原生 ABI 是能力 IPC，不是 POSIX。
- 需要移植软件时，在用户态提供 POSIX personality 服务（syscall 转发）。
- 第三方应用优先用 WASM 沙箱；系统应用用原生 ELF。
- 不把 POSIX 塞进内核。

---

## 12. 安全模型

| 层 | 机制 |
|---|---|
| 内核 | 能力、W^X、用户/内核隔离、SMEP/SMAP、guard page |
| 驱动 | 最小 MMIO/IRQ/DMA 能力；IOMMU（v2） |
| 服务 | 命名服务策略；端点能力；消息校验 |
| 应用 | 能力清单；启动时授予；运行时不可提权 |
| Agent | 用户态租约 → 内核能力；审批；污点追踪；审计 |
| 启动 | 签名内核/initrd；UEFI Secure Boot 可选；A/B 回滚 |
| 更新 | 签名包；原子切换；失败回滚 |

### 12.1 Agent 租约与内核能力的关系

- 内核能力是“底层权限”：能映射哪块 MMIO、能发消息给哪个端点。
- Agent 租约是“高层授权”：允许对哪个文件/网站/应用做什么，带 TTL 和次数。
- `policy` 服务把租约翻译成能力授予；租约到期，能力撤销。
- 即使 Agent 被 prompt injection 控制，它也拿不到租约之外的能力。

---

## 13. 测试与调试

| 类型 | 方法 |
|---|---|
| 单元测试 | 宿主机构建，测 allocator、cap、IPC 数据结构 |
| 启动测试 | QEMU 三架构，串口断言 |
| 压力测试 | 多任务 IPC、能力派生/撤销、内存碎片 |
| 故障注入 | 驱动崩溃、内存耗尽、IPC 超时 |
| 安全测试 | 越权、UAF、整数溢出、DMA 越界 |
| 性能 | IPC 延迟、上下文切换、页错误、启动时间 |
| 调试 | GDB stub、串口日志、panic 帧回溯、lockdep |

CI 门槛：

- 三架构 QEMU 启动到 `init`。
- 内核单测全绿。
- 无锁顺序告警。
- 启动时间与镜像大小不回归。

---

## 14. 风险与对策

| 风险 | 现实 | 对策 |
|---|---|---|
| IPC 性能 | 微内核常见瓶颈 | 快速路径、共享内存、批处理、优先级继承 |
| 驱动覆盖 | 最大瓶颈，远超内核 | 先 virtio，再 2–3 款真机；用户态驱动降低门槛；BSD/MIT 驱动可移植 |
| GPU | 现代 GPU 驱动是数百万行 | 软件渲染 + virtio-gpu 2D；GPU 后置 |
| Wi-Fi | 固件 + 802.11 + WPA 巨大 | 先以太网/USB 网卡；Wi-Fi 后置或伴生设备 |
| 电源管理 | 休眠/调频/散热复杂 | 先 S5 关机/重启；S3/现代待机后置 |
| SMP | 锁与调度复杂度高 | UP 先跑通，SMP 作为 S1 后半 |
| 应用生态 | 没有应用就没有用户 | Learning Edition 窄场景；YUI+QuickJS 降低开发门槛；WASM 后置 |
| 安全 | 内核小但接口新 | 能力模型、模糊测试、审计、形式化后置 |

---

## 15. 里程碑（内核视角）

| 阶段 | 内核交付 |
|---|---|
| S0 | 启动、串口、内存映射、异常、定时器、panic |
| S1 | 任务/线程、页表、能力、IPC、系统调用、用户态 init |
| S2 | 设备管理器、virtio-blk/net/input、oafs、控制台 |
| S3 | 帧缓冲、合成器 IPC、输入事件、共享表面 |
| S4 | 网络服务、包管理能力、签名校验 |
| S5 | 大页/共享内存优化、模型权重映射、AI 服务调度 |
| S6 | arm64/riscv64 端口、SMP、IOMMU |
| S7 | GPU 命令提交、电源管理、热插拔、性能优化 |

---

## 16. 第一行代码

S0 的最小闭环：

```
UEFI loader -> kernel.elf -> serial:
  [oa] boot: OABT v1
  [oa] mem: 4096 MiB, 3 regions
  [oa] arch: x86_64, 1 cpu
  [oa] irq: apic ok, timer 100Hz
  [oa] mm: buddy ok, 1024 pages free
  [oa] hello, anything.
```

做到这里，后面的路就清楚了。

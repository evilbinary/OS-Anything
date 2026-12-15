# Runtime 与 Capability 模型设计

状态：draft
日期：2026-12-13
相关：`docs/adr/0001-function-call-bindings.md`、`docs/system/ASSEMBLY.md`、`docs/system/COMPOSITION.md`、`docs/system/VFS.md`

## 1. 目标

定义一套组件运行模型，使得同一个组件 core 可以在不同内核形态、不同特权级和不同
binding 下复用：

```text
component
  + runtime
  + binding
  + service manager
  + family skeleton
```

目标：

- 组件源码不感知内核态/用户态
- 组件只依赖接口和 runtime iface
- 不同内核提供不同的 runtime 实现
- kernel ↔ component、component ↔ component 有统一规则
- 保持可验证的兼容矩阵，而不是“理论上全兼容”

非目标：

- 让所有内核共享同一个二进制内核
- 用一个中心服务转发所有调用
- 让 runtime 承担 IPC、VFS、服务发现或设备模型
- 一次支持所有 family

## 2. 术语

| 术语 | 含义 |
|---|---|
| component | 组件纯逻辑，不依赖具体内核 |
| runtime | 组件运行所需的最小环境 |
| cap | 内核安全能力 token：pid/kind/object/rights/parent |
| iface | 本地 callable 接口，包含 id/version/kind/binding/ops/ctx/rights |
| runtime iface | runtime 提供的功能能力组，例如 mem/sync/log |
| service cap | 其他组件提供的接口能力，例如 fs.v1/block.v1 |
| device cap | 硬件资源能力，例如 mmio/irq/dma |
| security cap | 权限 capability，例如 read/write/endpoint |
| binding | 组件间调用的方式：direct/ipc/syscall/rpc/wasm |
| service manager | 组件注册、发现、绑定和生命周期 |
| family skeleton | boot/trap/MMU/context/timer/SMP/安全模型 |
| platform adapter | runtime 在某内核/环境下的实现 |

`iface` 不是安全权限。安全授权只在 `cap.v1` 内核表中建模。

目标类型：

```text
oa_cap_t    内核安全 capability 表项（token/rights/parent）
oa_iface_t  本地 bound callable interface
```

service 返回控制平面 handle；libuser 用 `service_cap_bind` 在本地构造 `oa_iface_t`。
runtime 的本地接口可以直接返回 `oa_iface_t`，因为它们不跨进程。

> 组件放置、domain/instance 配置与 binding 推导见 `docs/system/ASSEMBLY.md`；
> 组件启动、cap 获取和调用时序见 `docs/system/COMPOSITION.md`。

## 3. 总体架构

```text
┌─────────────────────────────────────────┐
│             component core               │
│  provided interface + required interface │
└───────────────┬─────────────────────────┘
                │ runtime handle + cap handles
┌───────────────▼─────────────────────────┐
│                runtime                   │
│  base ops: get_iface / count_iface            │
│  cap[mem] / cap[sync] / cap[time] / ...   │
└───────────────┬─────────────────────────┘
                │ 由 family skeleton / platform 实现
┌───────────────▼─────────────────────────┐
│         family skeleton + drivers        │
│  boot / trap / MMU / context / timer / SMP│
└─────────────────────────────────────────┘
```

组件之间：

```text
component A
  -> provided/required interface
  -> binding
       ├─ direct
       ├─ ipc
       ├─ syscall
       ├─ rpc
       └─ wasm-import
  -> component B
```

service manager 只参与控制平面：

```text
register / lookup / bind / start / stop
```

不参与每次数据调用。

## 4. runtime.v1

### 4.1 定位

runtime.v1 提供：

```text
内存
同步
时间
日志
调度提示
任务/CPU 身份
fatal / terminate
capability 查询
```

不提供：

```text
IPC
VFS
文件系统
网络
MMIO/IRQ/DMA
服务发现
调度策略
```

硬件能力使用独立接口：`mmio.v1`、`irq.v1`、`dma.v1`、`block.v1`。

### 4.2 cap 句柄与 base ops

```c
typedef struct oa_runtime oa_runtime_t;

typedef struct {
    oa_u32_t id;
    oa_u32_t version;
    oa_u32_t kind;       /* runtime/service/device/security */
    oa_u32_t binding;    /* direct/ipc/syscall/rpc，仅作元数据 */
    const void *ops;     /* 本地可调用的 ops */
    void *ctx;           /* 实现或 stub 上下文 */
    oa_u64_t rights;
} oa_iface_t;

typedef struct oa_runtime_ops oa_runtime_ops_t;

struct oa_runtime {
    const oa_runtime_ops_t *ops;
    void *ctx;
    oa_u64_t caps;
};

struct oa_runtime_ops {
    oa_u32_t size;
    oa_u32_t abi_version;

    oa_status_t (*get_iface)(oa_runtime_t *rt, oa_u32_t id,
                           oa_u32_t index, oa_iface_t *out);
    oa_u32_t (*count_iface)(oa_runtime_t *rt, oa_u32_t id);
};
```

base ops 只负责能力查找和枚举。

### 4.2.1 service cap 与本地 bind

API 层 service 返回 `oa_iface_t`（ops）；wire 层只传 handle：

```c
typedef struct {
    oa_u32_t id;
    oa_u32_t version;
    oa_u32_t kind;
    oa_u32_t binding;
    oa_u64_t handle;   /* endpoint / object handle */
    oa_u64_t rights;
} oa_cap_t;

long service_cap_request(const char *interface_id, int min_version,
                         oa_u64_t rights, oa_iface_t *out);

long cap_bind(const oa_cap_t *cap, oa_iface_t *out);
```

`service_cap_request` 内部完成 lookup、binding 选择、cap-broker 授权和
`cap_bind`；调用方只看到 `ops + ctx`。所有 component/libuser/app 都使用这个入口。

`cap_bind` 选择本地 stub：

```text
binding=ipc     -> iface.ops = fs_ipc_stub_ops, ctx = endpoint
binding=direct  -> iface.ops = fs_direct_ops,   ctx = provider object
binding=syscall -> iface.ops = syscall wrapper
```

跨进程不能返回 provider 的 `ops`；direct 的 `ops/ctx` 只在同地址空间有效。

实现位置：

```text
system/shared/abi/iface.v1.yml      iface ABI 契约
system/shared/abi/runtime.v1.yml    runtime ABI 契约
components/runtime/iface/           iface 句柄库
  include/iface.h                   oa_iface_t / kind / binding / rights
  src/iface.c                       init / valid / drop
components/runtime/runtime-core/    runtime base 容器
  include/runtime.h                 runtime / cap ops / cap ids
  src/runtime.c                     get_iface / count_iface / cap table
components/runtime/runtime-user/   微内核用户态 runtime
  include/runtime_user.h            初始化入口
  src/runtime_user.c                arena mem / sync / time / log / fatal
components/runtime/runtime-kernel/ 内核态 runtime
  include/runtime_kernel.h          初始化入口
  src/runtime_kernel.c              pmm / spinlock / timer / serial / process / halt
```

`oa_iface_t` 是本地可调用接口；`oa_cap_t` 是内核安全 capability 表项。
两者分层，不合并。

cap 不只能由 runtime 提供。provider 可以是：

| cap | provider |
|---|---|
| `mem/sync/time/log/sched/fatal` | runtime |
| `fs.v1/block.v1/console.v1` | service component |
| `mmio/irq/dma` | kernel/platform/driver |
| `read/write/endpoint` | cap broker / parent |

### 4.3 cap 解析与 binding

**cap 被请求/解析时，binding 就已经确定。**

cap kind / binding / service cap id：

```c
#define OA_IFACE_KIND_RUNTIME  1
#define OA_IFACE_KIND_SERVICE  2
#define OA_IFACE_KIND_DEVICE   3
#define OA_IFACE_KIND_SECURITY 4

#define OA_BINDING_DIRECT    1
#define OA_BINDING_IPC       2
#define OA_BINDING_SYSCALL   3
#define OA_BINDING_RPC       4
#define OA_BINDING_WASM      5

#define OA_CAP_SERVICE_FS    0x1001
```

组件拿到的永远是本地可调用的 `ops + ctx`：

```c
const oa_fs_ops_t *fs = fs_cap.ops;
long fd = fs->open(fs_cap.ctx, "/hello.txt", 0);
```

`ops` 可以是真实实现，也可以是 client stub：

direct：

```c
oa_iface_t fs_cap = {
    .id = OA_CAP_SERVICE_FS,
    .version = 1,
    .kind = OA_IFACE_KIND_SERVICE,
    .binding = OA_BINDING_DIRECT,
    .ops = &g_vfs_direct_ops,
    .ctx = vfs_instance,
};
```

ipc：

```c
oa_iface_t fs_cap = {
    .id = OA_CAP_SERVICE_FS,
    .version = 1,
    .kind = OA_IFACE_KIND_SERVICE,
    .binding = OA_BINDING_IPC,
    .ops = &g_vfs_ipc_stub_ops,
    .ctx = (void *)(unsigned long)MK_EP_VFS,
};
```

两种情况下组件都只调用：

```c
fs->open(fs_cap.ctx, path, flags);
```

组件不应该在运行时分支：

```c
if (cap.binding == OA_BINDING_IPC) { ... }
else if (cap.binding == OA_BINDING_DIRECT) { ... }
```

`binding` 只用于诊断、审计和构建配置，不参与热路径。

跨进程传递 cap 时，不能传 `ops` 或 `ctx` 指针。只传：

```text
interface id
version
rights
endpoint handle
```

接收进程的 runtime 负责构造本地 stub 的 `ops + ctx`。

### 4.4 cap 列表

```c
#define OA_IFACE_MEM    1
#define OA_IFACE_SYNC   2
#define OA_IFACE_TIME   3
#define OA_IFACE_LOG    4
#define OA_IFACE_SCHED  5
#define OA_IFACE_TASK   6
#define OA_IFACE_FATAL  7
#define OA_IFACE_MMIO   8
#define OA_IFACE_IRQ    9
#define OA_IFACE_DMA    10
```

一个 cap 是一个功能组，不是单个函数。

### 4.5 cap ops

mem：

```c
typedef struct {
    oa_u32_t size;
    oa_status_t (*alloc)(void *ctx, oa_size_t size, oa_size_t align,
                         oa_u32_t flags, void **out);
    void (*free)(void *ctx, void *ptr);
} oa_mem_ops_t;
```

sync：

```c
typedef struct {
    oa_u32_t size;
    oa_status_t (*lock_create)(void *ctx, oa_u32_t kind, oa_lock_t **out);
    void (*lock_destroy)(void *ctx, oa_lock_t *lock);
    oa_status_t (*lock_acquire)(void *ctx, oa_lock_t *lock);
    oa_status_t (*lock_try)(void *ctx, oa_lock_t *lock);
    void (*lock_release)(void *ctx, oa_lock_t *lock);
} oa_sync_ops_t;
```

time：

```c
typedef struct {
    oa_u32_t size;
    oa_u64_t (*now_ns)(void *ctx);
} oa_time_ops_t;
```

log：

```c
typedef struct {
    oa_u32_t size;
    void (*write)(void *ctx, oa_u32_t level,
                  const oa_u8_t *data, oa_size_t len);
} oa_log_ops_t;
```

sched：

```c
typedef struct {
    oa_u32_t size;
    void (*yield)(void *ctx);
    oa_status_t (*sleep_ns)(void *ctx, oa_u64_t ns);
} oa_sched_ops_t;
```

fatal / terminate：

```c
typedef struct {
    oa_u32_t size;
    void (*terminate)(void *ctx, const oa_u8_t *msg, oa_size_t len);
} oa_fatal_ops_t;
```

`terminate` 不返回，runtime 根据环境实现为 halt、abort 或 trap。

### 4.6 多实例

cap 不只有类型，还有实例：

```c
get_iface(rt, OA_IFACE_MEM, 0, &heap_cap);
get_iface(rt, OA_IFACE_MEM, 1, &dma_cap);

get_iface(rt, OA_IFACE_LOG, 0, &serial_log);
get_iface(rt, OA_IFACE_LOG, 1, &file_log);
```

`count_iface` 用于枚举。

### 4.7 错误码

```c
#define OA_OK          0
#define OA_EPERM      (-1)
#define OA_ENOENT     (-2)
#define OA_EIO        (-5)
#define OA_EBADF      (-9)
#define OA_ENOMEM     (-12)
#define OA_EBUSY      (-16)
#define OA_EINVAL     (-22)
#define OA_ENOTSUP    (-95)
#define OA_ETIMEDOUT  (-110)
```

规则：返回 0 或负错误码，不跨 ABI 抛异常。

### 4.8 版本演进

每个 cap ops 带 `size` 和 `version`：

- 只允许在末尾追加函数指针
- 不改变已有字段顺序
- 不改变已有签名
- 删除字段升 major
- 组件检查 `size` 和 `version`，不满足返回 `OA_ENOTSUP`

## 5. 组件模型

### 5.1 组件结构

```text
component
├─ core            纯逻辑
├─ provided        fs.v1 / block.v1 / ...
├─ required        fs.v1 / block.v1 / ...
├─ runtime ifaces    mem/sync/time/log/...
└─ binding         direct/ipc/syscall/...
```

### 5.2 manifest

```yaml
id: vfs-service
language: c
provides: [fs.v1]
requires: []
runtimes: [kernel, user, host]
bindings: [direct, ipc]
runtime:
  requires: [mem, sync, time, log]
  optional: [sched]
```

### 5.3 组件初始化

```c
oa_status_t vfs_create(oa_runtime_t *rt, vfs_t **out) {
    oa_iface_t mem_cap;
    oa_iface_t sync_cap;

    if (rt->ops->get_iface(rt, OA_IFACE_MEM, 0, &mem_cap) != OA_OK) {
        return OA_ENOTSUP;
    }
    if (rt->ops->get_iface(rt, OA_IFACE_SYNC, 0, &sync_cap) != OA_OK) {
        return OA_ENOTSUP;
    }

    const oa_mem_ops_t *mem = mem_cap.ops;
    vfs_t *vfs = 0;
    oa_status_t rc = mem->alloc(mem_cap.ctx, sizeof(*vfs), 0,
                                OA_ALLOC_ZERO, (void **)&vfs);
    if (rc != OA_OK) {
        return rc;
    }

    vfs->rt = rt;
    vfs->mem = mem;
    vfs->mem_ctx = mem_cap.ctx;
    vfs->sync = sync_cap.ops;
    vfs->sync_ctx = sync_cap.ctx;
    *out = vfs;
    return OA_OK;
}
```

组件只保存需要的 cap，不持有全局 runtime 状态。

## 6. 通信模型

### 6.1 kernel ↔ component

| 调用方 | 被调用方 | binding |
|---|---|---|
| kernel component | kernel component | direct |
| kernel component | user component | upcall / ipc |
| user component | kernel component | syscall / ipc |
| user component | user component | ipc |
| host | host component | direct |
| wasm | host | wasm-import |
| remote | remote | rpc |

kernel 不能直接解引用 EL0 指针。

### 6.2 component ↔ component

由 binding 选择：

```text
same address space + trusted  -> direct
different process             -> ipc
different privilege           -> syscall
different node                -> rpc
sandbox                       -> wasm-import
```

service manager 只负责找到 provider 和 endpoint，数据路径不经过它。

### 6.3 cap 解析决定 binding

binding 不是在每次调用时判断，而是在 cap 构造时确定：

```text
system 选择 binding
  -> service manager/runtime 构造 cap
       -> direct: ops = 真实实现
       -> ipc:    ops = 本地 client stub
       -> syscall:ops = syscall wrapper
       -> rpc:    ops = rpc stub
       -> wasm:   ops = host import table
  -> component 只拿到 ops + ctx
```

组件调用：

```c
fs->open(fs_cap.ctx, path, flags);
```

不区分 direct/ipc/syscall/rpc。
如果系统需要切换 binding，重新构造并授予新的 cap 即可。

## 7. 不同内核形态的适配

| family | runtime | binding | service manager | 隔离 |
|---|---|---|---|---|
| monolithic | kernel | direct | 静态 initcall | 无 |
| microkernel | kernel + user | direct + ipc | EL0 服务 | 高 |
| unikernel | kernel/native | direct | 编译期表 | 无 |
| RTOS | rtos | direct + message | 静态表 | MPU/静态 |
| exokernel | libOS | direct | libOS 内部 | 资源 cap |
| hypervisor | host + guest | rpc/virtio | 每 VM 一个 | 最高 |
| multikernel | per-core runtime | message-passing | 分布式 | 高 |
| wasm | wasm | wasm-import | host | 沙箱 |
| host | host | direct | 测试 harness | 无 |

### 7.1 monolithic

- runtime-kernel 直接使用 pmm/spinlock/timer
- 组件全部链接进内核
- service manager 是启动顺序表
- 没有 IPC 开销
- 组件错误可能整机崩溃

### 7.2 microkernel

- 内核组件用 runtime-kernel
- EL0 服务用 runtime-user
- 跨进程走 ipc
- 同地址空间可信组件可以 direct
- service manager 管理 endpoint/capability
- 服务可重启，kernel fatal error 不可恢复

### 7.3 unikernel

- 单地址空间
- runtime-kernel/native
- 全部 direct
- service manager 编译期生成
- 性能最好，隔离最弱

### 7.4 RTOS

- 静态内存池
- 锁需要优先级继承
- 不允许无界阻塞
- 时间使用 tick
- 组件可能需要 `no_alloc` / `no_block` 变体
- 确定性优先

### 7.5 exokernel / libOS

- 内核只提供资源 cap
- libOS 自己提供 runtime
- 组件在 libOS 内组合
- 文件系统/网络由 libOS 决定

### 7.6 hypervisor

- host runtime 与 guest runtime 分离
- 跨 VM 使用 virtio/vsock/共享内存/RPC
- 不能直接函数调用
- service manager 每 VM 一个

### 7.7 multikernel

- 每核独立 runtime
- 不共享锁、页表、调度器
- 消息传递
- 跨核 cap 需要代理
- 服务注册最终一致
- 复杂度和测试成本最高

### 7.8 WASM

- runtime-wasm
- cap 通过 host imports
- 不能直接访问宿主指针
- 大 buffer 使用共享内存或分块
- 适合插件/不可信组件

## 8. runtime 实现矩阵

| cap | monolithic | microkernel | RTOS | host | wasm |
|---|---|---|---|---|---|
| mem | pmm | pmm/heap | 静态池 | malloc | wasm memory |
| sync | spin | spin/futex | 优先级继承 | pthread | 单线程 |
| time | timer | timer/syscall | tick | clock_gettime | host import |
| log | serial | serial/console | 低延迟日志 | stdio | host import |
| sched | 内核调度 | syscall | RTOS 调度 | sched_yield | no-op |
| fatal | halt | abort/halt | halt/reset | abort | trap |

同一个 cap 接口，不同实现。

## 9. service manager 形态

### 静态表

适用于 unikernel、RTOS、baremetal：

```c
static const component_desc_t g_components[] = {
    { "vfs", &vfs_create, ... },
};
```

### 启动期注册

适用于 monolithic、小型 microkernel：

```c
service_register("vfs", 1, vfs_ep);
```

当前 `service.v1` v1.1 实现 register、unregister、lookup 和 list；start/stop/restart
属于后续 service lifecycle，不放进注册表 ABI。

### 动态服务

适用于 microkernel、大型系统：

```text
service-manager
  register / lookup / bind / start / stop
```

### 分布式

适用于 multikernel、distributed：

```text
registry + heartbeat + version + lease
```

## 10. 启动顺序

```text
early runtime
  static mem + log + fatal

stage 1
  pmm + sync + time

stage 2
  ipc + service-manager + user runtime

stage 3
  vfs/net/drivers
```

不同 family 的阶段不同：

- unikernel：链接期完成
- microkernel：内核先起，服务后起
- RTOS：静态任务表
- hypervisor：host 先起 VM
- multikernel：每核独立启动后同步

## 11. 安全能力

runtime `iface` 是本地可调用句柄，不是权限。

安全能力使用独立的内核模型：

```text
cap.v1（内核安全表）
  cap_grant / cap_grant_base
  cap_derive
  cap_revoke_* / cap_release
  cap_lookup
```

权限检查发生在边界操作：

- 打开 endpoint
- 映射 MMIO
- 创建任务
- 传递 fd
- 共享内存

不应在每次 `fs_read()` 时经过中心 broker。

## 12. 组件变体

需要时再拆分：

| 变体 | 用途 |
|---|---|
| `default` | 通用 |
| `no_alloc` | RTOS/kernel early boot |
| `no_block` | IRQ/kernel critical |
| `reentrant` | 多核 |
| `mpu` | 无 MMU |
| `wasm` | 沙箱 |

第一阶段只做：

```text
default
kernel
user
```

## 13. 风险与取舍

### 风险

- runtime 膨胀成小内核
- service-manager 成为中心瓶颈
- 抽象泄漏（阻塞、分配、地址空间）
- 兼容矩阵和测试组合爆炸
- 不同 family 的安全语义不一致
- RTOS 确定性难以满足
- 版本和 ABI 管理复杂

### 取舍

- 统一 component core，不统一 family skeleton
- 统一 cap 模型，不统一 cap 实现
- 统一接口，不统一 binding
- 控制平面集中，数据平面分散
- 先支持两个 family，再扩展

## 14. 未决问题

1. `alloc/sync/time/log` 是否都属于 base required？
2. kernel runtime 的 `lock_create` 是否允许动态分配？
3. `sleep_ns` 放 runtime 还是 sched/clock 接口？
4. `fatal/terminate` 是否必须属于 runtime？
5. `task_id/cpu_id` 是否进入 v1？
6. 是否接受 `size/version` 的 ABI 演进方式？
7. `mmio/irq/dma` 是否全部拆成独立接口？
8. runtime iface 与 security cap 的命名边界？
9. service-manager 在 microkernel 中是否独立服务？
10. RTOS 是否需要 `runtime-rtos` 专用 cap 集？

## 15. 分阶段路线

### 阶段 1：契约

- 定义 runtime.v1
- 定义 cap ops
- 定义组件 manifest
- 文档和 conformance

### 阶段 2：两个 runtime

- runtime-kernel
- runtime-user

### 阶段 3：样板组件

- 复用 `services/vfs`（kernel `vfs.v1` + EL0 `fs.v1`）
- vfs kernel 部署
- EL0 system/vfs 部署
- 同一套 fs.v1 direct/ipc 测试

### 阶段 4：service manager

- 静态表和动态注册
- binding 选择
- endpoint/cap 传递

### 阶段 5：扩展

- runtime-host
- runtime-rtos
- runtime-wasm
- hypervisor/multikernel

## 16. 结论

这套模型的核心是：

```text
component core 不变
runtime 按环境注入
cap 按需申请
binding 按场景选择
service manager 只做控制平面
family skeleton 保留内核差异
```

它能让不同组件、不同内核共享同一套组件模型，但不会消除内核差异，也不会把所有
调用集中到一个中心组件。

正确的目标是：

> **统一组件模型和契约，复用非特权逻辑，按内核实现 runtime，按边界选择 binding。**

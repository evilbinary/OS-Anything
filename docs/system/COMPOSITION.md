# 组件装配与调用时序

状态：draft  
日期：2026-12-13  
相关：`docs/system/RUNTIME.md`、`docs/system/VFS.md`、`docs/adr/0001-function-call-bindings.md`

本文描述组件如何被启动、如何获得 cap、以及调用如何从 consumer 到达 provider。

分两种视角：

- **目标模型**：service-manager 动态发现、动态授予 cap
- **当前微内核实现**：kernel 启动时静态建立端点和授权

## 1. 参与角色

| 角色 | 职责 |
|---|---|
| Boot/Firmware | 加载内核镜像 |
| Family Skeleton | boot/trap/MMU/context/timer/SMP |
| runtime-kernel | kernel 态 runtime cap |
| runtime-user | user 态 runtime cap |
| Cap Provider | 提供 runtime/service/device cap |
| Service Manager | 注册、发现、绑定、生命周期 |
| Cap Broker | security cap 的 grant/derive/revoke |
| Provider Component | 提供接口实现，例如 vfs-mk |
| Consumer Component | 使用接口，例如 shell |
| Kernel IPC | endpoint 消息、阻塞/唤醒 |

## 2. 目标模型：启动与装配

```mermaid
sequenceDiagram
    autonumber
    participant FW as Boot/Firmware
    participant SK as Family Skeleton
    participant RT as runtime-kernel
    participant SM as Service Manager
    participant P as Provider (vfs-mk)
    participant C as Consumer (shell)

    FW->>SK: boot
    SK->>RT: runtime_init
    RT->>RT: register mem/sync/time/log caps
    SK->>SM: start service manager
    SM->>P: create and start
    P->>SM: register fs.v1 endpoint
    SM->>C: create and start
    C->>SM: require fs.v1
    SM->>SM: choose binding = ipc
    SM-->>C: grant cap(stub_ops, endpoint)
    Note over C,P: data path does not go through SM
```

关键点：

- Service Manager 只在控制平面。
- Provider 注册的是接口和 endpoint，不是全局函数指针。
- Consumer 获得的是已经绑定好的 cap。
- 数据调用不经过 Service Manager。

## 3. 目标模型：direct binding

```mermaid
sequenceDiagram
    autonumber
    participant C as Consumer
    participant SM as Service Manager
    participant P as Provider

    C->>SM: require fs.v1
    SM->>SM: choose binding = direct
    SM-->>C: cap(real_ops, provider_ctx)
    C->>P: fs->open(ctx, path, flags)
    P-->>C: result
```

特点：

- 同地址空间、可信组件
- 没有 IPC
- 没有内核参与
- cap 的 `ops` 是真实实现

## 4. 目标模型：IPC binding

```mermaid
sequenceDiagram
    autonumber
    participant C as Consumer
    participant SM as Service Manager
    participant ST as Client Stub
    participant K as Kernel IPC
    participant P as Provider

    C->>SM: require fs.v1
    SM-->>C: cap(stub_ops, endpoint)
    C->>ST: fs->open(ctx, path, flags)
    ST->>K: ipc_call(endpoint, msg)
    K->>P: deliver msg
    P->>P: fs_open()
    P-->>K: ipc_reply(msg)
    K-->>ST: reply
    ST-->>C: result
```

特点：

- Consumer 仍然只调用 `fs->open`
- `ops` 是本地 stub
- binding 在 cap 构造时确定
- Consumer 不判断自己用的是 direct 还是 IPC

## 5. 目标模型：syscall binding

```mermaid
sequenceDiagram
    autonumber
    participant C as Consumer
    participant U as userlib
    participant K as Kernel
    participant KC as Kernel Component

    C->>U: fs_open(path, flags)
    U->>K: svc syscall
    K->>KC: dispatch
    KC->>KC: fs_open()
    KC-->>K: result
    K-->>U: result
    U-->>C: result
```

特点：

- 跨特权边界
- 参数需要 copy/validate
- 适合 kernel 提供 POSIX/AI 等能力
- cap 仍然可以存在，但调用经过 syscall gate

## 6. 目标模型：cap 获取与转移

### runtime cap

```mermaid
sequenceDiagram
    autonumber
    participant C as Component
    participant RT as runtime

    C->>RT: get_cap(OA_CAP_MEM, index)
    RT->>RT: select cap instance
    RT-->>C: oa_iface_t(ops, ctx, rights)
    C->>C: mem->alloc(ctx, ...)
```

### service cap

```mermaid
sequenceDiagram
    autonumber
    participant C as Component
    participant SM as Service Manager
    participant P as Provider

    C->>SM: lookup(fs.v1, version)
    SM->>P: query endpoint
    P-->>SM: endpoint / provider info
    SM->>SM: build cap(stub_ops, endpoint)
    SM-->>C: oa_iface_t
```

### 跨进程 cap 转移

```mermaid
sequenceDiagram
    autonumber
    participant A as Sender
    participant K as Kernel
    participant B as Receiver

    A->>K: send(cap id, version, rights, endpoint)
    K->>K: validate rights
    K->>B: install local cap
    B->>B: build stub ops + ctx
    B-->>A: ack
```

规则：

- 不能传 `ops` / `ctx` 指针
- 只传 id/version/rights/endpoint
- 接收方 runtime 构造本地 stub
- revoke 后旧 cap 失效

## 7. 当前微内核：静态启动与授权

当前 `raspi5-microkernel` 还没有 service-manager，也没有动态 cap broker。  
kernel 在启动时直接创建任务、端点和授权。

```mermaid
sequenceDiagram
    autonumber
    participant K as microkernel
    participant C as console
    participant CL as clock
    participant I as init
    participant V as vfs-mk
    participant W as worker
    participant S as shell

    K->>C: start, endpoint 1
    K->>CL: start, endpoint 2
    K->>I: start, endpoint 3
    K->>V: start, endpoint 4
    K->>W: start
    K->>S: start
    K->>S: grant console/clock/vfs endpoints

    C-->>K: online
    CL-->>K: online
    V-->>K: online
    I->>CL: clock_get / clock_sleep
    I->>S: shell_start
    S->>V: fs_open / fs_read / fs_close
    V-->>S: reply
    S->>C: console_write
```

当前静态授权对应：

```text
console  -> MK_EP_CONSOLE
clock    -> MK_EP_CLOCK + console
init     -> console + clock + shell
vfs-mk   -> MK_EP_VFS + console
worker   -> console
shell    -> console + clock + shell + vfs
```

它和动态模型的关系：

```text
现在：kernel 直接 ipc_create + ipc_grant
以后：service-manager 注册 + lookup + grant
```

调用路径本身不变。

## 8. 当前微内核：VFS 调用

```mermaid
sequenceDiagram
    autonumber
    participant S as shell
    participant U as mkuser stub
    participant K as kernel ipc
    participant V as vfs-mk

    S->>U: fs_open("/hello.txt", 0)
    U->>K: ipc_call(MK_EP_VFS, OPEN)
    K->>V: deliver
    V->>V: node_lookup + fd_alloc
    V-->>K: ipc_reply(fd)
    K-->>U: reply
    U-->>S: fd

    S->>U: fs_read(fd, buf, 64)
    U->>K: ipc_call(READ)
    K->>V: deliver
    V->>V: copy node data
    V-->>K: reply(n, bytes)
    K-->>U: reply
    U-->>S: n bytes
```

特点：

- shell 只看到本地函数调用
- binding 是 IPC
- VFS 服务是 EL0
- `ops` 明确写入 RUNTIME 文档

## 9. 组件关系图

```mermaid
flowchart LR
    Shell[shell]
    VFS[vfs-mk]
    Console[mk-console]
    Clock[mk-clock]
    Init[mk-init]
    Kernel[microkernel]
    RuntimeK[runtime-kernel]
    RuntimeU[runtime-user]
    Cap[cap]
    SM[service-manager target]

    Shell -->|fs.v1 ipc| VFS
    Shell -->|console.v1 ipc| Console
    Shell -->|clock.v1 ipc| Clock
    Init -->|shell_start ipc| Shell
    Init -->|clock ipc| Clock
    VFS -->|runtime cap| RuntimeU
    Console -->|mmio/irq cap| Kernel
    Clock -->|time cap| RuntimeU
    Kernel -->|runtime cap| RuntimeK
    RuntimeK --> Cap
    RuntimeU --> Cap
    SM -.->|lookup/bind| Shell
    SM -.->|register| VFS
    SM -.->|register| Console
```

实线是数据路径，虚线是目标控制平面。

## 10. 一次调用的完整判断

```text
consumer 需要 fs.v1
  -> 向 service manager / runtime 请求 cap
  -> cap 构造时选择 binding
       direct: ops = 真实实现
       ipc:    ops = client stub
       syscall:ops = syscall wrapper
       rpc:    ops = rpc stub
       wasm:   ops = host import
  -> consumer 调用 ops
  -> 数据路径不经过 service manager
```

## 11. 边界

```text
runtime       提供 mem/sync/time/log/fatal
service manager 提供 service cap / endpoint
cap broker    提供 security cap 的 grant/derive/revoke
kernel ipc    提供 endpoint 和阻塞/唤醒
family skeleton 提供 boot/trap/MMU/timer/SMP
```

不要把这些职责混到一个组件里。

## 12. 当前状态

已实现：

- `cap` 库：`oa_iface_t`、rights、derive/drop
- `runtime-core`：静态 cap 表、get_cap/count_cap
- 微内核静态启动和授权
- `fs.v1` + `vfs-mk` IPC binding

未实现：

- service-manager
- 动态 cap broker
- runtime-kernel/runtime-user 实例
- cap 跨进程转移
- revoke 后失效传播

这些是后续阶段。

# 组件装配与调用时序

状态：实现说明（2026-12-30 同步；目标模型章节保留）
日期：2026-12-13（2026-12-30 更新“当前状态”）
相关：`docs/system/ASSEMBLY.md`、`docs/system/RUNTIME.md`、`docs/system/VFS.md`、`docs/adr/0001-function-call-bindings.md`

> 组件放在哪个 domain、instance 如何配置、binding 如何由 domain 关系推导，见
> [ASSEMBLY.md](ASSEMBLY.md)；本文聚焦调用时序、cap 获取和运行期绑定路径。

本文描述组件如何被启动、如何获得 cap、以及调用如何从 consumer 到达 provider。

分两种视角：

- **目标模型**：service-manager 动态发现、动态授予 cap
- **当前微内核实现**：kernel 启动时静态建立端点和授权

## 1. 参与角色

| 角色 | 职责 |
|---|---|
| Boot/Firmware | 加载内核镜像 |
| Family Skeleton | boot/trap/MMU/context/timer/SMP |
| runtime-kernel | kernel 态 runtime iface |
| runtime-user | user 态 runtime iface |
| Cap Provider | 提供 runtime/service/device cap |
| Service | 注册、发现、绑定、生命周期 |
| Cap Broker | security cap 的 grant/derive/revoke |
| Provider Component | 提供接口实现，例如 vfs |
| Consumer Component | 使用接口，例如 shell |
| Kernel IPC | endpoint 消息、阻塞/唤醒 |

## 2. 目标模型：启动与装配

```mermaid
sequenceDiagram
    autonumber
    participant FW as Boot/Firmware
    participant SK as Family Skeleton
    participant RT as runtime-kernel
    participant SM as Service
    participant P as Provider (vfs)
    participant U as libuser
    participant C as Consumer (shell)

    FW->>SK: boot
    SK->>RT: runtime_init
    RT->>RT: register mem/sync/time/log caps
    SK->>SM: start Service
    SM->>P: create and start
    P->>SM: register fs.v1 endpoint
    SM->>C: create and start
    C->>U: service_cap_request(fs.v1)
    U->>SM: lookup + cap request
    SM->>SM: choose binding = ipc
    SM->>SM: cap-broker grant(endpoint, rights)
    SM-->>U: cap descriptor(binding, endpoint, rights)
    U->>U: cap_bind -> oa_iface_t(stub_ops, endpoint)
    U-->>C: oa_iface_t(ops)
    Note over C,P: data path does not go through SM
```

关键点：

- Service 只在控制平面。
- Provider 注册的是接口和 endpoint，不是全局函数指针。
- Consumer 获得的是已经绑定好的 cap。
- 数据调用不经过 Service。

## 3. 目标模型：direct binding

```mermaid
sequenceDiagram
    autonumber
    participant C as Consumer
    participant U as libuser
    participant SM as Service
    participant P as Provider

    C->>U: service_cap_request(fs.v1)
    U->>SM: lookup + cap request
    SM->>SM: choose binding = direct
    SM->>SM: cap-broker grant(rights)
    SM-->>U: cap descriptor(binding=direct, rights)
    U->>U: cap_bind -> oa_iface_t(real_ops, provider_ctx)
    U-->>C: oa_iface_t(ops)
    C->>P: fs->open(ctx, path, flags)
    P-->>C: result
```

特点：

- 同地址空间、可信组件
- 没有 IPC
- 没有内核参与
- `ops` 是真实实现
- direct 的 `ops/ctx` 只在同地址空间有效

## 4. 目标模型：IPC binding

```mermaid
sequenceDiagram
    autonumber
    participant C as Consumer
    participant U as libuser
    participant SM as Service
    participant K as Kernel IPC
    participant P as Provider

    C->>U: service_cap_request(fs.v1)
    U->>SM: lookup + cap request
    SM->>SM: choose binding = ipc
    SM->>SM: cap-broker grant(endpoint, rights)
    SM-->>U: cap descriptor(binding=ipc, endpoint, rights)
    U->>U: cap_bind -> oa_iface_t(stub_ops, endpoint)
    U-->>C: oa_iface_t(ops)
    C->>U: fs->open(ctx, path, flags)
    U->>K: ipc_call(endpoint, msg)
    K->>P: deliver msg
    P->>P: fs_open()
    P-->>K: ipc_reply(msg)
    K-->>U: reply
    U-->>C: result
```

特点：

- Consumer 仍然只调用 `fs->open`
- service 只返回 descriptor，不返回 provider ops
- libuser 在本地选择 stub ops
- binding 在 cap 构造时确定
- Consumer 不判断自己用的是 direct 还是 IPC

## 5. 目标模型：syscall binding

```mermaid
sequenceDiagram
    autonumber
    participant C as Consumer
    participant U as libuser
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

### runtime iface

```mermaid
sequenceDiagram
    autonumber
    participant C as Component
    participant RT as runtime

    C->>RT: get_iface(OA_IFACE_MEM, index)
    RT->>RT: select cap instance
    RT-->>C: oa_iface_t(ops, ctx, rights)
    C->>C: mem->alloc(ctx, ...)
```

### service cap

```mermaid
sequenceDiagram
    autonumber
    participant C as Component
    participant U as libuser
    participant SM as Service
    participant P as Provider

    C->>U: service_cap_request(fs.v1, version, rights)
    U->>SM: lookup + cap request
    SM->>SM: lookup provider + choose binding
    SM->>SM: cap-broker grant(endpoint, rights)
    SM-->>U: cap descriptor(binding, endpoint, rights)
    U->>U: cap_bind -> oa_iface_t(stub_ops, endpoint)
    U-->>C: oa_iface_t(ops)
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

## 7. 当前微内核：启动、注册与授权

当前 `arm64-microkernel-qemu` 有一个 EL0 `service` 注册表。kernel 仍然负责创建任务和
endpoint，但 consumer 的 console/clock/vfs endpoint cap 通过 lookup 动态授予。

```mermaid
sequenceDiagram
    autonumber
    participant K as microkernel
    participant C as console
    participant CL as clock
    participant I as init
    participant V as vfs
    participant SM as service
    participant S as shell

    K->>C: start, endpoint 1
    K->>CL: start, endpoint 2
    K->>I: start, endpoint 3
    K->>V: start, endpoint 4
    K->>SM: start, endpoint 5
    K->>S: start
    K->>SM: grant service + console
    K->>C: grant service
    K->>CL: grant service
    K->>V: grant service

    C->>SM: register console
    CL->>SM: register clock
    V->>SM: register vfs
    I->>S: shell_start
    S->>SM: lookup console
    SM-->>S: endpoint cap
    S->>SM: lookup clock
    SM-->>S: endpoint cap
    S->>SM: lookup vfs
    SM-->>S: endpoint cap
    S->>V: fs_open / fs_read / fs_close
    V-->>S: reply
    S->>C: console_write
```

当前启动授权：

```text
console  -> MK_EP_CONSOLE + service
clock    -> MK_EP_CLOCK + console + service
init     -> console + clock + shell
vfs -> MK_EP_VFS + console + clock + service
service  -> MK_EP_SERVICE + console
worker   -> console
shell    -> MK_EP_SHELL + service
```

shell 的 console/clock/vfs cap 由 `service` 通过可信 `MK_SYS_CAP_GRANT` syscall 授予。

它和动态模型的关系：

```text
现在：kernel 创建 endpoint；service 负责 name -> endpoint 和 grant
以后：service 负责生命周期，cap broker 负责 revoke/derive
```

调用路径本身不变。

## 8. 当前微内核：VFS 调用

```mermaid
sequenceDiagram
    autonumber
    participant S as shell
    participant U as runtime-user stub
    participant K as kernel ipc
    participant V as vfs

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
    VFS[vfs]
    Console[console]
    Clock[clock]
    Init[init]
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
    VFS -->|runtime iface| RuntimeU
    Console -->|mmio/irq cap| Kernel
    Clock -->|time cap| RuntimeU
    Kernel -->|runtime iface| RuntimeK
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
  -> service_cap_request(fs.v1, version, rights)
       -> service lookup provider
       -> service choose binding
       -> cap-broker grant endpoint/rights
       -> service 选择 binding
  -> wire 返回 handle/rights
  -> libuser 构造 oa_iface_t
       direct: ops = 真实实现 + provider ctx
       ipc:    ops = 本地 client stub + endpoint
       syscall:ops = syscall wrapper
       rpc:    ops = rpc stub
       wasm:   ops = host import
  -> consumer 调用 ops
  -> 数据路径不经过 Service
```

## 11. 边界

```text
runtime       提供 mem/sync/time/log/fatal
Service 提供 service cap / endpoint
cap broker    提供 security cap 的 grant/derive/revoke
kernel ipc    提供 endpoint 和阻塞/唤醒
family skeleton 提供 boot/trap/MMU/timer/SMP
```

不要把这些职责混到一个组件里。

## 12. 当前状态

已实现：

- `cap` 库与内核 `cap.v1`：`oa_iface_t`、rights、derive/drop，endpoint/IRQ/SHM/notification 能力及父 token 递归撤销
- `runtime-core` / `runtime-kernel` / `runtime-user` 实例
- `service` 注册表：register / unregister / lookup / endpoint cap grant / authorize；服务 stop/restart 由 `init` 与 profile 驱动并验证
- Binding：`fs.v1`、`block.v1`、`display.v1`、`audio.v1` 等的 direct/IPC client/server/dispatch 生成与运行时绑定
- `libuser` IPC backend：`fs.v1`、`block.v1`、`display.v1`、`net.v1`、`audio.v1` 等客户端与 per-app device table
- microkernel EL0 服务栈：console/clock/init/vfs/service/block/xserver/audio/identity 等；`sc8280xp-microkernel-qemu` 的 xserver + ewokos-nsh 桌面与 `identity-qemu` 的账号/会话/授权链路
- `libuser` syscall/direct backend 供 monolithic / baremetal / unikernel profile 复用

仍待完善：

- 动态 cap broker、服务高可用/集群注册、租约与远程 RPC 生态
- 通用 wasm binding 与全新 family 的 adapter
- 更细粒度服务生命周期策略（当前由 profile/init 管理）

这些是后续阶段。

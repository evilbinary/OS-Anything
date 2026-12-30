# 组件装配、内核与运行形态设计

版本：v0.3（实现态，持续同步）
状态：统一 AssemblyPlan（`domain/instance/link`、默认 binding 推导、多 provider 显式 link、代码生成）已在 `harness/osa/assembly.py`、`binding_plan.py`、`codegen_c.py` 落地，并被子内核/单体内核/裸机、sim 与 boot/firmware image 构建消费；RPC binding 与 loopback transport 已实现；旧 `components:` / `build.user_apps` / `devices:` profile 继续归一化兼容。迁移记录见第 9 节
适用范围：所有 family、component 与 profile
相关：[COMPOSITION.md](COMPOSITION.md) · [KERNEL.md](KERNEL.md) · [SERVICE.md](SERVICE.md) · [RUNTIME.md](RUNTIME.md) · [VFS.md](VFS.md) · [HARDWARE.md](HARDWARE.md)

---

## 1. 目标与问题

旧设计 `DEVICES.md` 用 `devices:` 描述块设备等外设的 direct/IPC 部署。这个模型解决了一个重要问题：同一个设备接口可以在不同进程布局下工作，而消费者代码不需要分支。

但设备不是特例，而是 **所有运行时组件的共同问题**：

- 调度器、IPC、MMU、scheduler、runtime 是内核域里的组件；
- VFS、console、clock、init 是用户进程域里的组件；
- block、net、usb、pci 驱动可以作为内核驱动、用户态服务、消费者内嵌模块或独立进程；
- 同一个组件可以在不同 family/运行形态下被放到不同位置，例如：
  - microkernel：内核域 + 多个 EL0 进程域；
  - baremetal/monolithic：全部放在一个内核域，全部 direct；
  - unikernel：单镜像域，组件和 app 直接链接；
  - sim/host：同一个调度器/paging 组件跑在 host 进程；
  - kernel-assisted：驱动在 EL0，但 MMIO/IRQ/DMA 由内核代理授予。

因此需要把 `devices` 泛化为一个统一的 **Assembly（装配）模型**：

```text
组件契约（Component / Interface / Resource）
        │
        ▼
装配配置（profile: domains + instances）
        │  validate / resolve / plan
        ▼
AssemblyPlan（已解析的域、实例、绑定、ID、资源、启动顺序）
        │  codegen
        ▼
各 domain 的源码/镜像/配置表/IPC stub/资源表
```

核心目标：

1. **所有 component 都可实例化**，不只设备驱动；
2. **同一组件通过配置改变部署形态**，不需要为“内核态/用户态/单进程/多进程”维护不同组件实现；
3. **binding 由 domain 关系推导**，profile 只描述组件放在哪里，不手写 endpoint/device_id/glue；
4. 保留 SOLID/KISS 的可维护性：接口契约稳定，装配与代码生成分层，不把特定设备类写进核心 resolver；
5. 旧 profile 的 `components:` / `build.user_apps` / `devices:` 可以平滑归一化到同一内部模型。

非目标（当前阶段）：

- 不做完整包管理器、远程节点或运行时动态加载；
- 不在第一版实现所有 family/架构/异步 ring/IOMMU；
- 不要求一次迁移所有旧 profile；
- 不为每个设备类/服务形态复制一套布局概念。

---

## 2. 核心抽象

### 2.1 五个概念

| 概念 | 说明 | 负责什么 |
|---|---|---|
| **Component** | 可复用的实现单元 | `provides` / `requires` 接口、实现源码、`resources` 声明、平台约束 |
| **Interface** | 函数调用 ABI / 行为契约 | 公共方法、错误码、handle/name 语义、capability 权限 |
| **Domain** | 运行时执行容器 | 链接边界、入口、特权级、runtime 库、资源权限、启动方式 |
| **Instance** | 一个组件的一次具体实例 | 使用哪个 component、放在哪个 domain、提供哪些接口、实例配置、依赖 |
| **Link** | 接口消费者到 provider instance 的连接关系（图边） | consumer、requires 接口、provider instance |
| **Binding** | link 上的调用机制 | `direct` / `ipc` / `kernel` / `sim` / `host` / `rpc` |

约定：

- 消费者与提供者通过 **interface** 交互，不直接依赖具体 component。
- **component** 不写死自己运行在内核还是用户进程；部署由 profile 的 `instance.domain` 决定。
- **link** 连接 consumer 实例和 provider 实例；**binding** 是 link 的属性，默认由 provider domain 与 consumer domain 推导，必要时通过 `links:` 显式覆盖。
- **endpoint / device_id / service name / instance id / glue** 由 harness 派生，不手写在 profile。

### 2.2 Domain

Domain 是构建与运行的基本隔离/链接单元。基础 domain kind：

| kind | 含义 | 构建产物 | 典型组件 |
|---|---|---|---|
| `kernel` | 特权内核域（裸机 EL1 / supervisor） | 内核镜像/内核源码集合 | microkernel、kernel-posix、baremetal kernel、cpu、pmm、mmu、sched、ipc、irq、timer、pcie |
| `process` | 用户态地址空间（microkernel EL0 / OS 进程） | 用户 ELF + 嵌入镜像/任务描述 | vfs、console、clock、init、block 服务、shell、driver 服务 |
| `host` | 宿主进程/模拟域 | host 可执行文件或 bundle | sim 调度、paging、host component、测试后端 |
| `remote` | 远端节点/服务域（不本地构建，不授予本地硬件资源） | AssemblyPlan 记录 peer/transport，不生成镜像 | 远端 vfs/block/net 服务、distributed 节点 |

`remote` domain 用于 **rpc binding**：provider 可以位于另一个节点/进程边界之外，consumer 通过生成的 RPC client stub 经 transport 调用，不接触 provider 的地址空间、MMIO、IRQ 或本地 cap。

后续保留 `vm` / `service-instance` / `guest` 等 domain kind，不提前塞入基础 schema。

Domain 可以由 family 提供默认模板，profile 只覆盖差异：

```yaml
domains:
  kernel:
    kind: kernel
    entry: microkernel
  vfs:
    kind: process
    entry: system/vfs
  block:
    kind: process
    entry: system/block
```

### 2.3 Instance

Instance 是配置的可组装单元：

```yaml
instances:
  <instance-name>:
    component: <component-id>@<version>
    domain: <domain-name>
    interfaces: [<interface-id>, ...]  # 可选；默认取 component.provides
    config: { ... }                    # 组件专属配置，如挂载表、队列大小
    needs: [<instance-name>, ...]      # 可选；启动/依赖拓扑边
    resources: [ ... ]                 # 可选；覆盖/选择硬件资源
```

显式连接覆盖统一写在顶层 `links:`，不在 instance 上再重复一套 `bind:` 字段。

字段约束：

- `instance-name` 是运行时逻辑名（例如 `root`、`data0`、`vfs`、`console`），也用于 `open(name)` 这类 handle 接口和 `needs` 引用。
- `component` 必填；必须满足 family/toolchain 的编译约束。
- `domain` 必填；不存在时可由 legacy sugar 推导，但显式 `assembly:` 配置必须写明。
- `interfaces` 可省略，默认使用 component 声明的 `provides`；显式列出可用于一个实例只导出部分接口/多接口。
- `config` 属于实例，不再在 profile 顶层增加 `block:`、`net:` 等按设备类分的配置段。例如 VFS 的挂载表放在 `vfs` 实例配置中。
- `needs` 是通用的实例依赖边（启动顺序、cap 传递、拓扑校验），不是设备专用字段。
- 资源可以由 component manifest + platform inventory 匹配；`resources` 只用于指定具体硬件 selector 或覆盖。

---

## 3. Profile 配置示例

### 3.1 microkernel：内核域 + 用户进程域

```yaml
apiVersion: osa/v0
kind: System
metadata:
  name: rpi5
  version: 0.1.0
family: microkernel@0.1
platform: rpi5
toolchain: aarch64-none-elf
target: metal

assembly:
  domains:
    kernel:
      kind: kernel
      entry: microkernel

    console:
      kind: process
      entry: console

    vfs:
      kind: process
      entry: system/vfs

    block:
      kind: process
      entry: system/block

    block2:
      kind: process
      entry: system/block

  instances:
    # kernel domain
    microkernel:
      component: microkernel@0.1.0
      domain: kernel
    cpu:
      component: cpu@0.1.0
      domain: kernel
    irq:
      component: irq@0.1.0
      domain: kernel
    intc:
      component: gic-v2@0.1.0
      domain: kernel
    timer:
      component: timer-arm-generic@0.1.0
      domain: kernel
    pcie:
      component: pcie-brcm@0.1.0
      domain: kernel

    # console process: UART driver + console service co-located
    console:
      component: system/console@0.1.0
      domain: console
    uart0:
      component: uart-pl011@0.1.0
      domain: console
      interfaces: [serial.v1]

    # vfs process: root block driver is direct in the same domain
    vfs:
      component: system/vfs@0.1.0
      domain: vfs
      config:
        root: { path: /ext2, device: root, fs: ext2 }
        mounts:
          - { path: /mnt, device: data0, fs: oafs2 }
    root:
      component: virtio-blk@0.1.0
      domain: vfs
      interfaces: [block.v1]

    # block process: multiple devices via device_id
    data0:
      component: virtio-blk@0.1.0
      domain: block
      interfaces: [block.v1]
    raw0:
      component: virtio-blk@0.1.0
      domain: block
      interfaces: [block.v1]

    # another process: independent endpoint/service
    extra0:
      component: virtio-blk@0.1.0
      domain: block2
      interfaces: [block.v1]
```

推导结果：

```text
root (domain=vfs)      -> vfs 同域 consumer：direct
data0 (domain=block)   -> vfs 跨域：ipc，endpoint=block，device_id=0
raw0 (domain=block)    -> vfs 跨域：ipc，endpoint=block，device_id=1
extra0 (domain=block2) -> 其他 consumer 跨域：ipc，endpoint=block2，device_id=0
uart0 (domain=console) -> console 同域：direct
pcie (domain=kernel)   -> kernel binding / kernel resource table
```

### 3.1.1 简写形式

完整 `domains/instances` 适合表达任意拓扑；常见单内核 + 多 app 布局可以用薄语法糖：

```yaml
assembly:
  domains:
    kernel:
      kind: kernel
      entry: microkernel
  instances:
    kernel: microkernel@0.1.0
    serial: uart-pl011@0.1.0
    vfs-core: services/vfs@0.1.0
  apps:
    console: console
    vfs: system/vfs@0.1.0
```

规则：

- `instances.<name>: <component-ref>` 是 shorthand；domain 取 kernel domain（没有时取 host domain）。
- 对象形式仍可显式写 `domain`、`interfaces`、`config`、`needs`、`resources`；省略 `domain` 时同样使用默认 domain。
- `apps` 可用映射或数组（与旧 `build.user_apps` 相同）；每个 app 自动生成 `process` domain 和 entry instance。
- 仍然归一化为同一个 `AssemblyPlan`，完整形式和简写形式可以按需使用，不产生第二套模型。

### 3.2 同一组件换形态：UART/console 的三种放置

```yaml
# 1) console 进程内嵌 UART 驱动：direct
uart0: { component: uart-pl011@0.1.0, domain: console, interfaces: [serial.v1] }

# 2) UART 驱动在内核：kernel binding / syscall
uart0: { component: uart-pl011@0.1.0, domain: kernel, interfaces: [serial.v1] }

# 3) UART 独立服务：ipc
uart0: { component: uart-pl011@0.1.0, domain: uart, interfaces: [serial.v1] }
```

组件代码不需要三套实现；差别由 domain/instance 配置和 harness 生成的 binding adapter 产生。

### 3.3 monolithic / baremetal：单内核域

```yaml
assembly:
  domains:
    kernel:
      kind: kernel
      entry: kernel
  instances:
    kernel: { component: kernel@0.1.0, domain: kernel }
    cpu: { component: cpu-arm64@0.1.0, domain: kernel }
    uart: { component: uart-pl011@0.1.0, domain: kernel, interfaces: [serial.v1] }
    vfs: { component: services/vfs@0.1.0, domain: kernel }
    root: { component: virtio-blk@0.1.0, domain: kernel, interfaces: [block.v1] }
```

所有实例在同一个 domain，binding 全部推导为 `direct`；不生成 endpoint、IPC stub、用户 ELF 或设备进程启动表。

### 3.4 sim / host 形态

```yaml
family: sim@0.1
target: host

assembly:
  domains:
    host:
      kind: host
      entry: sim-main
  instances:
    sched: { component: sched@0.1.0, domain: host }
    paging: { component: paging@0.1.0, domain: host }
    work: { component: worker@0.1.0, domain: host }
```

同一个 `sched`/`paging` 组件在 `host` domain 是模拟教学实现，在 `kernel` domain 是真实内核组件。

### 3.5 distributed / rpc 形态

```yaml
apiVersion: osa/v0
kind: System
metadata:
  name: distributed-store
  version: 0.1.0
family: distributed@0.1
platform: host
toolchain: native
target: host

assembly:
  domains:
    local:
      kind: process
      entry: app-main
    node1:
      kind: remote
      transport: tcp
      address: "node1.local:7000"
      entry: remote-vfs-service

  instances:
    app:
      component: app-client@0.1.0
      domain: local
    remote_store:
      component: services/vfs@0.1.0
      domain: node1
      interfaces: [fs.v1]

  links:
    - from: app
      requires: fs.v1
      to: remote_store
      binding: rpc
      transport: tcp
```

- `node1` 是 `remote` domain：不编进本地镜像，不获得本地 MMIO/IRQ/DMA/SHM。
- `app -> remote_store` 的 link 推导/声明为 `rpc`；接口 ABI 仍是 `fs.v1`，consumer 不写 RPC 分支。
- provider 侧服务（`remote-vfs-service`）在远端节点用同一 interface + `*.rpc.yml` server 生成，供远程调用。
- RPC transport/地址属于 domain/link 配置，不进入 component 源码。

---

## 4. Link 与 Binding 推导规则

- **Link** 是拓扑边：`consumer instance + requires interface -> provider instance`。
- **Binding** 是 link 的属性：`direct / ipc / kernel / sim / host / rpc`。
- 大多数 profile 只写 `domains` 和 `instances`；resolver 自动生成 link 并推导 binding。存在多个同接口 provider 或需要显式覆盖时，才写顶层 `links:`。

### 4.1 默认 binding 矩阵

不要求每个接口手写 binding；根据 provider domain 与 consumer domain 自动推导：

| Provider domain | Consumer domain | 默认 binding |
|---|---|---|
| 与 consumer 相同 | 任意 | `direct`（同地址空间链接/调用） |
| `process` | 另一个 `process` | `ipc`（endpoint + client/server stub） |
| `kernel` | `process` | `kernel`（syscall/内核 API/受控 device cap） |
| `host` | `host` | `host` path（宿主函数/模块） |
| 任意 | 相同 `kernel` | `direct` 或 `kernel` 内部调用 |
| `remote` | 任意（非同域） | `rpc`（需配置 transport/peer） |
| 任意本地 | `remote` | `rpc`；本地 provider 作为 RPC server 暴露 |
| `remote` | `remote` | `rpc`（远端间调用由 transport 配置决定） |

需要特殊行为时允许在 link 上覆盖：

```yaml
links:
  - from: vfs
    requires: block.v1
    to: data0
    binding: ipc          # 可省略，由 domain 关系推导

  - from: app
    requires: fs.v1
    to: remote_store
    binding: rpc
    transport: tcp        # transport 也可由 remote domain 提供默认值
```

`binding: rpc` 只允许在存在 RPC transport 配置（link 或 remote domain）时通过校验；没有 transport 的 RPC link 在 resolve 阶段报错，不在运行时才失败。

### 4.2 接口寻址

- **handle 型接口**（如 `block.v1`）：consumer 通过 `open(instance-name)` 获取 handle；同一个 domain 或不同 domain 的多个实例可以按名字区分。
- **单端口服务接口**：若同一接口只有一个 provider，自动连接；多个 provider 必须通过 `links:`、`needs` 或实例名明确选择，禁止依赖字典顺序猜。
- **多接口设备/组件**：一个 instance 可声明多个 `interfaces`（例如未来 `wlan0` 同时 `wifi.v1` + `net.v1`）。
- **默认服务名**：实例名作为运行时可见名；需要别名时在 instance config/port 中声明，不改变 component id。

### 4.3 各 binding 的职责

| binding | 构建/运行方式 | 责任边界 |
|---|---|---|
| `direct` | provider 源码链接进同一 domain；生成静态 ops/ctx 适配表 | 无 endpoint，无 IPC，无跨域 cap；LSP 要求语义与其他 binding 一致 |
| `ipc` | provider 在自己的 domain 编译成服务；consumer 链接 IPC client stub；生成 endpoint/cap/SHM/event | 控制面通过同步 IPC；数据面可走 SHM/ring/notification |
| `kernel` | provider 编入 kernel domain，向用户域暴露 syscall/内核接口/device cap | 内核只暴露受控 API，不暴露内核指针；可做早期 UART/timer/GIC/PCIe |
| `sim` / `host` | 在 host domain 编译为宿主库/可执行组件 | 无真实硬件资源；用于测试、仿真和教学 |
| `rpc` | provider 在 remote domain 或经 RPC transport 暴露；consumer 生成 RPC client stub，provider 生成 server dispatch | 跨节点边界；消息序列化、timeout/retry、认证/租约、错误映射；不传指针/本地 cap/设备资源 |

硬规则：

1. 每个接口类别只有 **一个公共 interface id**；不为 direct/driver/ipc/rpc 另建 `block-driver.v1`、`block-service.v1` 等重复 ABI。
2. driver 的内部 ops/ctx 适配结构（如 `block_driver_ops_t`）是 C 级实现细节，不占用新的公共 YAML interface id。
3. 同一个公开接口在 direct/IPC/kernel/sim/rpc 下必须保持相同的 handle/name/错误语义；语义差异（阻塞、生命周期、资源释放）必须写进接口契约。
4. 硬件资源只授予资源 owner 所在 domain；其他 domain 只拿 endpoint/SHM/IRQ/device cap 等受限能力；`remote` domain 永远不拿本地硬件资源。
5. 具体实现（如 `virtio-blk`）只遵守 Interface 标准并在 component manifest 声明 `provides` / `requires`；binding/代码生成专属元数据不得写进 component manifest。
6. 每种 Interface + binding 类型由 `system/shared/bindings/<interface-base>.<binding>[.<variant>].yml` 规范描述，生成器读取 Interface 标准 + Binding 规范 + AssemblyPlan，由语言后端统一生成 binding 调用实现；禁止为单个设备类维护独立 Python 生成器。详见 [`BINDING.md`](BINDING.md)。

### 4.4 通用拓扑：不需要为每种设备写一个模式

旧设备模型里的 direct、IPC 多进程、单进程多设备、多进程、混合、co-located、manager、stacked 都可以由 domain/instance/needs 组合得到：

| 拓扑 | 配置方式 |
|---|---|
| direct | provider 与 consumer 同一 domain |
| IPC 多进程 | 每个服务一个 process domain；同接口多实例按 instance 名/端口绑定 |
| 单进程多设备 | 多个 instance 放同一 process domain；`device_id`/端口编号自动派生 |
| 混合 direct+ipc | 一部分 instance 与 consumer 同域，另一部分跨域 |
| co-located 多组件 | 同一个 process domain 内链接多个 component |
| split driver/service | 服务实例和 driver 实例放不同 domain，通过相同接口/IPC 连接 |
| manager / proxy | manager 实例有 `needs`/依赖多个下层实例，对外仍提供同一接口 |
| stacked / virtual | instance 同时消费下层接口并提供上层接口，依赖边构成 DAG |
| multi-consumer / fan-out | 多个 domain 的 consumer 引用同一 provider instance，服务维护 session |
| kernel driver | driver instance 放在 kernel domain |
| kernel-assisted | driver 在 user domain，kernel 按 component `resources` 生成 MMIO/IRQ/DMA grant |
| pure software / loopback | 无硬件资源的 component，放 process/host/kernel domain 均可 |
| remote / rpc | provider instance 放 `remote` domain，link 推导/指定 `binding: rpc` |

### 4.5 RPC binding 实现约定

RPC 是 binding backend 的一等实现，不是 IPC 的别名；它复用同一 public interface，但拥有独立的 transport、序列化和生命周期。

```text
consumer domain
  -> public interface call
  -> generated rpc client stub
  -> rpc_transport_ops_t（tcp / unix / loopback / ...）
  -> remote peer endpoint
  -> generated rpc server dispatch
  -> provider component
```

#### 协议与生成物

- 每个需要跨节点的接口声明 `*.rpc.yml`（`kind: Binding`、`binding: rpc`、`interface: <interface-id>`），与 `*.ipc.yml` 类似描述 operation/args/result，但显式标注可序列化类型、大小上限、错误映射和幂等性。
- 生成器 `harness/osa/bindings.py` 支持 `--kind codec` / `client` / `dispatch` 的 rpc 后端：
  - client stub：编码请求 → `rpc_transport_ops_t.call(peer, endpoint, op, req, resp, timeout)` → 解码响应；
  - server dispatch：按 opcode 解码请求 → 调用 provider handler → 编码响应/错误；
  - codec：显式序列化 scalars / string / bytes（带长度上限），不支持裸指针；大块数据用分块流或外部数据句柄，不把本地地址传到远端。
- 公共接口本身不变：`fs_open(path, flags)` 通过 RPC binding 仍然调用同一函数签名；RPC 细节只在 stub/server adapter 和 `*.rpc.yml` 中。

#### Transport 抽象

```c
typedef struct rpc_transport_ops {
    int (*connect)(const char *address, void **conn);
    int (*call)(void *conn, unsigned int endpoint, unsigned int op,
                const void *req, unsigned long req_len,
                void *resp, unsigned long resp_max,
                unsigned int timeout_ms);
    int (*close)(void *conn);
} rpc_transport_ops_t;
```

- transport 由 profile/AssemblyPlan 选择（`tcp`、`unix`、`loopback`、共享内存 transport 等），component 源码不出现 socket/网络细节。
- 提供 `loopback`/in-process transport 用于 host 单元测试和 QEMU 验证，保证 codec/error/timeout/lifecycle 在没有真实网络时也能回归。
- 跨节点传输只传序列化字节；本地 MMIO/IRQ/DMA/SHM 指针和内核 cap token 不进入 wire。

#### 权限与安全

- RPC 不直接转移本地 cap；consumer 的请求权限由 provider/authorizer 映射为 RPC session/lease token（scope、rights、expiry、revoke）。
- 每个 remote link 在 AssemblyPlan 中记录 peer、endpoint、security domain 和默认 timeout；未配置 transport/地址的 RPC link 在 resolve 阶段拒绝。
- 错误域映射统一：transport 失败 → `OA_EPIPE` / `OA_ETIMEDOUT` / `OA_ENODEV`；业务错误保持接口契约错误码，不泄漏远端地址/内部对象号。

#### 生命周期与重试

- 连接状态：`disconnected → connecting → ready → closed`；调用支持 timeout/cancel。
- 只有声明幂等或携带 idempotency key 的操作才允许自动重试；非幂等写操作不能默认重放。
- provider 重启/重连后重新建立 session/lease；需要订阅事件的接口通过 RPC stream/subscription id 重新订阅。

#### 构建与部署

- `remote` domain 不编入本地镜像，不授予本地硬件资源；本地只生成 RPC client stub + transport 配置。
- provider 所在节点使用同一 interface + `*.rpc.yml` 生成 server dispatch；同一 AssemblyPlan 可按节点拆出多个构建产物（本地 image + remote node/service 镜像或二进制）。
- 没有声明 `*.rpc.yml` 的接口才允许本地 direct/ipc/kernel/sim；声明 `binding: rpc` 的 link 必须能找到对应 rpc protocol 声明。

---

## 5. Kernel / Runtime 形态如何从配置产生

### 5.1 形态不是新的组件类别

内核实现本身也是 kernel domain 里的 component instance：

```yaml
# microkernel 形态
kernel-domain.instances:
  microkernel: component=microkernel
  cpu: component=cpu
  pmm: component=pmm
  mmu: component=mmu-armv8a
  sched: component=sched
  ipc: component=ipc

# monolithic / baremetal 形态
kernel-domain.instances:
  kernel: component=kernel
  cpu: component=cpu-arm64
  pmm: component=pmm
  mmu: component=mmu-armv8a
  vfs: component=services/vfs
  uart: component=uart-pl011

# unikernel 形态
image-domain.instances:
  unikernel: component=unikernel
  sched: component=sched
  paging: component=paging
  app: component=user-app
```

同一个 family 可以通过 profile 覆盖 domain 拓扑；不同 family 提供默认约束和模板：

- `microkernel`：必须有 `kernel` domain；默认依赖 MMU、IPC、cap、process；用户服务默认 `process` domain + IPC。
- `baremetal` / `monolithic`：默认单 `kernel` domain；默认 direct；没有用户地址空间。
- `unikernel`：单 image/kernel domain；用户 app 直接链接。
- `sim`：默认 `host` domain；无 boot/内核镜像。
- `distributed`：本地 domain + `remote` domain；跨节点 link 默认/显式使用 `rpc` binding；同一接口与本地 ipc/direct 共用。
- `RTOS` / `exokernel` / `hypervisor`（后续）：不同 domain kind、调度/资源约束，但沿用同一 AssemblyPlan。

### 5.2 切换运行形态 =

- 换 kernel：改 kernel domain 中的实现实例（`microkernel` ↔ `kernel` ↔ `kernel-posix` ↔ `unikernel`）；
- 拆服务：把 instance 从 consumer domain 移到新 process domain，binding 自动从 direct 变 IPC；
- 合服务：把多个 instance 放回同一 domain，binding 自动 direct；
- 单进程多设备：同 domain 多 instance，自动编号；
- 跨进程设备：不同 domain + 自动 endpoint/device_id；
- 内核态设备：instance 放 kernel domain，自动 kernel binding；
- 资源受限用户驱动：instance 在 process domain，kernel 按 resources 授权；
- 跨节点服务：instance 放 remote domain，自动/显式 `binding: rpc`；
- 本地服务远程化：provider 仍在本机，增加 RPC 暴露配置；consumer 侧仍调用同一 interface。

不需要在 profile 顶层再增加 `device_processes:`、`services:`、`providers:` 等平行段。

---

## 6. 资源、权限与生命周期

### 6.1 资源

Component manifest 声明资源需求：

```yaml
resources:
  mmio: true
  mmio_size: 0x4000
  irq: 1
  dma: true
```

Platform inventory（DT/ACPI/PCI 匹配或 platform devices）提供实际硬件资源。Resolver 做：

1. 匹配 component resource 声明与 platform hardware；
2. 确定资源 owner domain（通常是 provider instance 所在 domain）；
3. 生成逻辑设备/资源编号；
4. 在 kernel domain 中生成资源表/device cap 授权；对 user domain 只授予其需要的 MMIO/IRQ/DMA；
5. direct/IPC/kernel/sim/rpc binding 生成的 glue 只引用已授权的逻辑句柄或序列化接口；
6. `remote` domain 不参与本地资源匹配，只生成 peer/transport/security 描述，硬件资源始终留在本地 owner domain。

资源 selector 语法在实现阶段固定，例如 `resources: [{ match: "dt:..." }]`；profile 不在不需要时重复写硬件地址。

### 6.2 启动顺序与依赖

- 资源/依赖图由 instance `needs`、domain 依赖和接口连接构成 DAG；
- 拓扑排序只决定启动顺序，不决定调用同步方式；
- kernel domain 先初始化有效平台组件（early console/timer/irq/pcie）；
- 然后按 DAG 启动 user process domain，生成 endpoint/cap/SHM 并启动服务；
- 循环依赖在 resolve 阶段报错，不在运行时才失败。

### 6.3 生命周期与故障

- instance 退出/重启：provider domain 内的服务重建 endpoint/注册，consumer 通过 service registry 重新获取 endpoint cap/重建 SHM；
- consumer 退出：释放 session/SHM/handle，provider 清理 client；
- kernel domain 组件属于内核生命周期，不参与用户态重启；
- IPC/RPC binding 的 `open/close` 必须与 direct 语义一致：open 完成资源获取/attach/连接，close 释放资源/session；具体阻塞语义写入接口契约；
- RPC link 断开/超时/远端重启时 consumer 收到统一错误并可重新连接；session/lease 过期或撤销后旧远端句柄不可继续使用。

---

## 7. Harness 流水线与产物

### 7.1 流水线阶段

```text
1. Normalize
   旧字段 components/build.user_apps/devices/block.*
        → 统一 assembly 输入
2. Validate
   schema、component/interface 存在、family/platform/toolchain 约束
3. Resolve / Wire
   实例图、接口连接、needs DAG、多 provider 消歧、资源匹配
4. Plan
   domain 分组、binding 推导、endpoint/id 分配、启动顺序、源码/link 集合
5. Codegen
   每个 domain 的 C 配置表、IPC/RPC client/server stub 与 codec、静态 ops adapter、资源表
6. Build / Verify
   生成 kernel image / user ELF / host bundle / remote service 产物，并运行契约测试
```

### 7.2 AssemblyPlan IR

所有 builder/codegen 只消费 `AssemblyPlan`，不再直接解析 profile 字段：

```yaml
assembly:
  domains:
    kernel:
      kind: kernel
      entry: microkernel
      components: [...]
      resources: [...]
    vfs:
      kind: process
      entry: system/vfs
      components: [...]
  instances:
    root:
      name: root
      component: virtio-blk@0.1.0
      domain: vfs
      interfaces: [block.v1]
      binding: direct
      resources: [...]
    data0:
      name: data0
      component: virtio-blk@0.1.0
      domain: block
      interfaces: [block.v1]
      binding: ipc
      endpoint: 8
      device_id: 0
      resources: [...]
  links:
    - consumer: vfs
      interface: block.v1
      provider: root
      binding: direct
    - consumer: vfs
      interface: block.v1
      provider: data0
      binding: ipc
```

### 7.3 生成物原则

- **一个通用 assembly 配置数据模块**：domain/instance/interface/binding 表，按需包含资源/启动描述；
- **启动编排归 `system/init`**：kernel 只启动 `init`；`firmware_image` 生成通用的 `oa_startup.generated.h` 给 init 读取（profile 可用 app 的 `config.startup` 覆盖），未配置时使用默认应用代码表（bootstrap 服务 + device services + 核心用户态服务），不再由 kernel 硬编码 app 启动列表；
- **app descriptor 通用化**：endpoint、IPC grants、boot UART 等由 profile 的 app 配置生成到 `oa_kernel_apps.generated.h`（默认 grants 由 `assembly.defaults.app_grants` 提供），`task-factory` 只按 descriptor 创建 endpoint/授权，不按 app 名称特判；compose 阶段校验 endpoint 唯一性、grants 引用、`config.startup` 与唯一 `boot_uart` owner；
- **挂载配置进镜像**：`vfs.config.mounts` 与 bind mounts 生成 `/etc/fstab`，VFS 仅按 root 配置做最小 bootstrap，再从 `/etc/fstab` 解析 device/mountpoint/fs（3 字段）和 target/source bind mount（2 字段）；
- **按 domain 生成**：kernel 源码/linker 输入、process entry ELF 与嵌入镜像、host 构建输入；
- **IPC/RPC 协议由 binding generator 生成**：接口已有 `*.ipc.yml` 或 `*.rpc.yml` 时生成 client/server/dispatch/codec；没有协议定义的接口只能 direct/kernel/sim；
- **RPC transport 是 binding backend 插件**：`tcp`/`unix`/`loopback`/共享内存等由 profile/plan 选择，生成物只依赖 `rpc_transport_ops_t`，不把 socket/网络细节写进 component；
- **remote domain 不生成本地镜像**：只生成对端描述、client stub 和 transport 配置；provider 侧按同一 plan/interface 生成 server 产物；
- **Binding 规范由 Interface 派生**：每个 Interface 标准（`block.v1.yml`）对应若干 binding 规范（`block.ipc.yml`、`block.direct.yml` 等）；通用生成器按语言后端生成 binding 客户端/provider 适配/dispatch/路由，不按设备类写独立生成器；
- **不生成 device 专用顶层概念**：旧的 `oa_device_config.generated.h` / `oa_kernel_device_config.generated.h` / `block_mounts.generated.h` 应逐步收敛成通用的 assembly/domain/interface 表 + 规范驱动的 binding 生成实现。

### 7.4 代码组织建议

解析/生成应保持语言无关规划与语言后端分离：

```text
harness/osa/assembly/       # domain/instance/link 解析与规划（语言无关）
harness/osa/bindings.py     # 读取 Interface 标准 + Binding 规范，按语言后端生成调用实现
harness/osa/families/       # 各 family 的通用构建适配器
```

Interface 标准与 Binding 规范约定见 [`BINDING.md`](BINDING.md)。

---

## 8. KISS / SOLID 约束

### KISS

- 只保留三个核心配置对象：`domain`、`instance`、`link`（link 多数自动推导）；
- 同一接口只有一个公共 id；不在 profile 新增按设备类命名的顶层段；
- endpoint、device_id、service name、driver instance、glue、启动顺序全部自动派生；
- `needs` 只表达真正存在的依赖；未实现的 `vm/热插拔/动态加载` 语义不提前放入必填 schema；
- rpc 是显式 link/domain 配置才启用的 transport，不增加本地 IPC/direct 的日常复杂度；
- 旧字段先归一化到同一内部 plan，再逐步迁移，不在两套模型间分叉行为。

### SOLID

- **SRP**：component 只实现能力；domain 只定义执行容器；resolver 只做关系解析；planner 只做部署规划；codegen 只写产物；adapter 只做接口适配。
- **OCP**：新增 component/interface 通过 manifest 与 adapter 加入；新增设备类不修改核心 domain/instance schema；新增 binding transport 作为 binding backend 注册。
- **LSP**：direct/IPC/kernel/sim/rpc 对同一接口保持一致的 handle/name、错误码、阻塞和关闭语义；契约里明确差异。
- **ISP**：接口按能力拆分（如未来 `wifi.v1` + `net.v1`）；instance 只配置自己使用的字段。
- **DIP**：consumer 依赖 interface/instance 名；provider 实现和部署形态由 profile 注入；不把 concrete driver/IPC/RPC 细节写进消费者。

---

## 9. 当前实现与迁移路线

### 9.1 当前过渡实现（main + device-profile 工作）

当前仓库仍处于过渡状态，已有：

```text
components:        # 内核/全局组件槽位映射
build.user_apps:   # 用户进程入口列表
devices:           # 目前仅 block.v1 的 driver/binding 配置
block.mounts:      # block 专用挂载段
devices.py         # 解析 profile devices + block
devicegen.py       # 生成 device header/kernel config/per-app glue
libuser block.c    # handle 客户端 + direct/IPC dispatch
```

这些字段在新的 `assembly:` 模型中都能归一化表达：

| 旧字段 | 新模型对应 |
|---|---|
| `components: {slot: ref}` | `instances.<slot> { component: ref, domain: <family默认domain> }`（kernel/baremetal 默认 kernel domain；sim 默认 host domain） |
| `build.user_apps` | `domains.<name> { kind: process, entry: ... }` + 实例 |
| `devices.<name>.driver` | `instances.<name>.component` |
| `devices.<name>.target: <app>` | `instances.<name>.domain: <app>`（同域自动 direct） |
| `devices.<name>.target: kernel` | `instances.<name>.domain: kernel`（自动 kernel binding） |
| `devices.<name>.process: <app>` | `instances.<name>.domain: <app>`（跨域自动 IPC） |
| `devices.<name>.interfaces` | `instances.<name>.interfaces` |
| `devices.<name>.needs` | `instances.<name>.needs`（通用 DAG 边） |
| `block.mounts` | 消费组件实例 `config.mounts`（例如 `vfs.config.mounts`） |
| `bindings:` 全局覆盖 | `links[].binding` 覆盖（迁移期保留旧字段作为默认绑定） |

过渡期允许两者共存：harness 先将旧配置归一化为同一个 `AssemblyPlan`，再由新 planner/codegen 生成产物；冲突时优先新 `assembly:` 或报错。

### 9.2 迁移阶段

**阶段 0：文档与契约（已完成）**

- 以 `docs/system/ASSEMBLY.md` 替代 `DEVICES.md`；
- 固定 `domain/instance/link` 术语、默认 binding 推导、旧字段映射；
- 暂不删除旧 profile 字段。

**阶段 1：统一 IR 与 normalize（已落地，旧 profile 兼容归一化继续保留）**

- 增加 `harness/osa/assembly/` 的 schema、normalize、resolver、planner 骨架；
- 现有 `components:` / `build.user_apps` / `devices:` / `block.mounts` 全部归一化为 `AssemblyPlan`；
- 生成现有行为等价的配置，跑通全部现有 profile（`arm64-qemu`、`arm64-microkernel-qemu`、`arm64-microkernel-userdrivers-qemu`、`arm64-microkernel-devices-qemu`、`rpi5`、`rk3568-z96a`、sim/unikernel profiles）。

**阶段 2：新语法验证 microkernel / baremetal（核心 profile 已迁移）**

- 将 `arm64-microkernel-devices-qemu` 与 `rpi5` 改写为 `assembly:` 形式；
- kernel/user ELF 源码、资源表、mount 配置全部由 `AssemblyPlan` 驱动；
- 设备专属 glue 移到 `block` adapter；
- 删除 kernel 硬编码服务名/端点表（保留兼容层直到所有 profile 迁移）。

**阶段 3：family/domain 模板与资源系统（部分落地：RPC binding/loopback 与资源声明已实现；通用 kernel binding 继续补齐）**

- family 定义默认 domain 模板与约束（microkernel/baremetal/unikernel/sim）；
- 实现 kernel binding（early UART/timer/GIC/PCIe/pmm 等已有组件的资源表）；
- 实现 user domain 的 resource cap 授权（MMIO/IRQ/DMA、kernel-assisted）；
- 实现 rpc binding backend：`bindings.py` 将 `rpc` 从 reserved 提升为 supported，支持 `*.rpc.yml` codec/client/dispatch、transport 接口和 loopback transport；
- 多 provider 显式绑定/端口语法落地。

**阶段 4：移除 legacy 与扩展异步/动态（后续）**

- 删除或冻结旧 `devices:`、`block.mounts` 语法；
- 接入 net/usb/wifi/display/input 的异步 SHM ring + event；
- 接入 distributed family / `cluster-bundle` 构建器：按 AssemblyPlan 生成各节点产物、RPC transport 配置和远端服务启动；
- `needs` 拓扑、manager/stacked、热插拔/动态 endpoint 按需扩展。

### 9.3 兼容性约束

- 所有现有 profile 在阶段 1-2 必须继续通过相同断言；
- `block.v1` 等 public interface 在迁移中保证 handle/name 语义不变；
- 旧 endpoint/device_id/SHM/服务重启语义不得回归；
- 生成绑定文件必须可 `--check` 防漂移；
- RPC wire protocol 必须与 interface ABI 分离（`*.rpc.yml`），不得把本地地址/指针/MMIO/cap token 放进 wire；
- 每引入一个新 interface/binding 组合，至少有一个 host/qemu/metal 可验证 profile。

---

## 10. 旧 `DEVICES.md` 模式到新模型的映射

| 旧设备模式 | 新 Assembly 表达 |
|---|---|
| direct | driver/component instance 与 consumer 同 domain |
| IPC 多服务进程 | 每个服务一个 process domain，多个 provider instance |
| 单服务多设备 | 同 process domain 多个 instance，自动 device_id/端口 |
| 混合 direct+ipc | 一个 consumer domain + 其他 provider domains |
| 服务核心/driver 分离 | 服务实例与 driver 实例在不同 domain，同 interface 相连 |
| manager/proxy | manager instance 带 `needs` 消费者，对外提供同一 interface |
| 分层/虚拟设备 | stacked instance 同时是 consumer + provider，needs 组成 DAG |
| 多消费者 fan-out | 多个 domain 引用同一 provider instance，服务维护 session |
| 动态/热插拔 | 静态 topology + manager 运行时注册（后续扩展） |
| kernel 驱动 | provider instance 放 kernel domain |
| kernel-assisted | user domain instance + kernel resource grant |
| 纯软件/环回 | 无硬件 resources 的 instance，放 process/host/kernel domain |
| co-located | 多组件放同一 domain，自动 direct |
| remote/rpc | provider instance 放 `remote` domain，link 使用 `binding: rpc` + transport；不改变 instance/interface 模型 |

---

## 11. 验证矩阵

### Schema / 单元测试

- `assembly:` 语法校验：domain/instance/component/interface 引用存在；
- 旧字段 normalize 到 AssemblyPlan 的映射测试；
- domain 配对默认 binding 推导测试；
- 多 provider 消歧、cycle/needs DAG、资源匹配测试；
- RPC link 校验：缺少 transport/address 拒绝、remote domain 无本地资源授权；
- 生成文件与 schema/接口契约一致性测试（`--check`），含 `*.rpc.yml` client/dispatch/codec。

### Profile 场景

```text
microkernel 拆分：kernel domain + console/vfs/block/shell process domains
baremetal 单域：全组件 kernel domain，direct
unikernel 单镜像：单 domain + apps
sim/host：host domain
direct + ipc 混合：同域 root + 跨域 data0
单进程多设备 + 多进程多服务：device_id/endpoint 自动分配
kernel binding：uart/timer/gic/pcie 在 kernel domain，产生资源表/syscall
kernel-assisted：user driver + MMIO/IRQ/DMA cap
stacked/manager：needs DAG + 拓扑启动
rpc loopback：local/remote domain + rpc client/server + 序列化/错误/超时/重连
重启/撤销：provider 重启后 consumer 重连、旧 cap/SHM/session 清理
```

回归命令：

```text
osa validate ...                 # 全契约
osa test                         # host 单元测试
osa plan / compose --build ...   # 各 profile 构建
osa run --system ...             # QEMU 验证
osa run --all                    # 全仓库回归
```

---

## 12. 开放问题

1. `assembly:` 是否最终完全取代 `components:`，还是保留 `components:` 作为 kernel domain 的语法糖长期存在？
2. `domain.entry` 指向 component 还是 instance？当前建议指向入口 component/app，用 instance 提供配置。
3. 多 provider 同接口的默认选择：自动要求唯一 provider，还是默认 instance 名匹配 consumer 变量名？
4. 资源 selector 语法如何与现有 platform `devices` / DT/ACPI/PCI 匹配统一？
5. kernel binding 的暴露形式：syscall 表、内核 service 注册表，还是生成受控 `oa_iface` 表？
6. 异步接口（net/usb/wifi/display）的通用 ring/event 描述是否进入 interface schema，还是由各 binding 扩展字段表达？
7. RPC 的首选 wire/protocol：统一自描述 IDL，还是按接口生成固定布局？何时引入 stream/event 订阅？
8. RPC 的认证/租约模型：provider 侧 session token、中心 lease 服务，还是节点间相互认证；撤销如何传播？
9. RPC 数据面大块传输：分块序列化、共享内存/外部文件句柄，还是专有流式 transport？
10. dynamic/hotplug 阶段是否允许 profile 运行时提交增量 AssemblyPlan？现阶段保持静态 profile。

# 设备、驱动与设备服务设计

版本：v0.2（设计稿）  
状态：设计目标；阶段 1–3（block 句柄/direct+IPC/单进程多设备/多进程）已实现，当前实现映射与迁移路线见第 11 节
适用：`microkernel` family，以及所有需要设备访问的组件  
相关：[KERNEL.md](KERNEL.md) · [HARDWARE.md](HARDWARE.md) · [DEVELOP.md](DEVELOP.md) · [COMPOSITION.md](COMPOSITION.md) · [SERVICE.md](SERVICE.md) · [VFS.md](VFS.md)

---

## 1. 目标

同一个设备类（block / net / wifi / usb / input / display / audio / serial ...）要支持多种部署形态，而**上层消费者代码不随形态变化**：

1. 驱动直接链接进消费者进程（direct）。
2. 消费者通过 IPC 访问一个独立设备服务进程。
3. 一个设备服务进程管理多个设备（device_id）。
4. 消费者同时访问多个设备服务进程。
5. direct 与 IPC 混合并存。
6. 服务核心和设备 driver 再拆成不同进程。
7. 聚合/代理服务（manager/proxy）对上层隐藏多个后端。
8. 分层/虚拟设备服务（USB WiFi、USB storage、RAID/LVM、bridge/VLAN）。
9. 一个设备服务多个消费者（fan-out / session）。
10. 动态设备 / 热插拔 / 运行时启动服务。
11. 内核态驱动（kernel binding）。
12. 内核协助的用户态驱动（kernel-assisted binding，MMIO/IRQ/DMA/IOMMU 由内核中介）。
13. 纯软件/仿真/环回设备。
14. 控制面与数据面分离。
15. 多服务同进程（co-located）。
16. 远程/跨节点设备服务（RPC binding，预留）。

非目标（当前阶段）：

- 不改写已有所有 driver；先用 block 验证模型，再迁移其他设备类。
- 不做真正的设备热迁移。
- 不把 Linux 内核驱动直接搬进 EL1；用户态驱动仍是主线。
- 不要求每种形态都立刻实现；本文先固定模型、profile 描述和各层职责。

---

## 2. 核心抽象

### 2.1 四层概念

```text
消费者 Consumer
  VFS / net stack / wifi manager / input router / app ...
        │
        ▼
设备类统一接口 Public device interface
  block.v1 / net.v1 / wifi.v1 / usb.v1 / input.v1 / display.v1 / audio.v1 ...
  设备类函数 ABI + 设备 handle/name
  同一设备类只有一个 interface id：direct driver、IPC service/client、
  manager/stacked、kernel/sim backend 都实现或绑定它
        │
        ▼
Binding（调用如何到达实现）
  direct / ipc / kernel / sim / rpc
        │
        ├─ direct：driver 在同一进程，内部 ops/ctx 适配到统一接口
        ├─ ipc：driver 在 设备进程，consumer 链接同一接口的 IPC client
        ├─ kernel：driver 在内核，consumer 经 syscall/kernel API
        ├─ sim：软件 backend，无硬件资源
        └─ rpc：远程 transport（预留）
        │
        ▼
驱动实现层（不是第二套公共 YAML 接口）
  driver component 导出进程内 ops/instance 适配结构；需要跨进程时
  用同一设备类接口以 ipc binding 暴露
        │
        ▼
硬件资源
  MMIO / IRQ / DMA / PCIe / DT / shared memory
```

### 2.2 关键术语

| 术语 | 含义 |
|---|---|
| 设备类 / device class | block、net、wifi、usb、input、display、audio、serial 等 |
| 公共设备接口 | 文件系统、协议栈、应用使用的函数 ABI；按 device handle 操作 |
| 驱动接口 | 硬件驱动实现的底层 ABI；只关心设备能力，不关心 IPC/文件系统 |
| 设备实例 / device | profile 中一个逻辑设备，例如 `root`、`eth0`、`wlan0`、`usb0` |
| device_id | 设备在某个进程（服务或组合进程）内部的编号 |
| Provider | 为某个公共设备接口提供实现/绑定的组件或服务进程 |
| Binding | `direct` / `ipc` / `kernel` / `sim` / `rpc`（rpc 预留） |
| Device process | 承载设备实现的 EL0 进程（来自 profile 的 `build.user_apps`）；可持有一个或多个 endpoint、driver、设备实例，并对外暴露一个或多个设备 |
| Consumer | 使用公共设备接口的进程/组件，例如 VFS、net stack、input router |
| Device handle | 公共接口返回的每设备上下文（`block_dev_t *`、`net_dev_t *`...） |
| Session | IPC 服务为每个 consumer 建立的状态（cap、SHM、句柄、事件队列） |
| Device manager | 可选的设备管理/热插拔/策略服务，聚合多个设备服务 |
| Resource owner | 实际持有设备 MMIO/IRQ/DMA 的进程（direct=consumer，ipc=service，kernel=kernel） |

### 2.3 三条硬规则

1. **每个设备类只有一个公共 Interface id**：consumer 不区分背后是 direct driver、IPC 设备进程、kernel 还是 sim；direct/IPC 不拆成两套不同 id 的 ABI。
2. **driver 不依赖上层**：driver 只提供硬件能力（进程内 ops 适配结构，或实现同一设备类接口）；IPC、endpoint、SHM 属于 device process/binding 层。
3. **硬件资源只授予 resource owner**：
   - direct：授予 consumer 进程；
   - ipc：授予 device service 进程；
   - kernel：由内核持有；
   - kernel-assisted：内核代理映射和权限，driver 进程拿到设备 cap/受限资源。

---

## 3. 统一设备接口与驱动实现

### 3.1 公共设备接口：handle 化

单设备全局 ABI（例如旧的 `block_init/block_read`）不能表达多设备。目标接口统一带设备句柄或设备名：

```c
typedef struct dev_handle dev_handle_t;

dev_handle_t *dev_open(const char *name);
int dev_close(dev_handle_t *dev);
```

各类设备的方法不同，但基本约定一致：

| 设备类 | 公共接口 | 典型方法 | 数据/事件模式 |
|---|---|---|---|
| block | `block.v1` | `block_open/capacity/read/write/flush/close` | 同步 call/reply + SHM 数据页 |
| net | `net.v1` | `net_open/tx/rx/link_state/close` | TX/RX 共享 ring + event/notification |
| wifi | `wifi.v1` | `wifi_scan/connect/disconnect/status/events` | 控制 call/reply + 异步入队事件 |
| usb | `usb.v1` | `usb_list/xfer/submit/cancel/events` | 异步 transfer + hotplug events |
| input | `input.v1` | `input_read/events/subscribe` | 通知/事件队列 |
| display | `display.v1` | `display_info/framebuffer/present/events` | SHM framebuffer + fence/event |
| audio | `audio.v1` | `audio_open/stream/control` | 共享 ring + event |
| serial / console | `console.v1`（公共）/ serial 驱动接口 | `serial_getc/putc` / console 服务 | 早期驱动可能 kernel binding |
| irq-controller / timer / pcie | platform driver | 控制器/定时器/PCIe 配置 | 多数只适合 kernel 或 boot 前初始化 |

设备类契约当前放在 `system/shared/drivers/<class>.v1.yml`（例如 `block.v1`、`serial.v1`）；纯系统/软件服务接口放 `system/shared/abi/*.yml`。同一设备类不因“公共接口/驱动接口”拆分出第二份 YAML，也不使用 `-driver` 后缀；设备类内部可以有多个方法，不要求像 block 一样只有同步 read/write。

兼容策略：

- `block.v1` 的旧全局函数保留为“默认设备”兼容层，内部打开 `name = "default"` 的设备，迁移文件系统后再移除。
- 文件系统（oafs/fat32/ext2）的 mount/init API 接受 `block_dev_t *`，VFS 挂载表保存每个挂载对应的设备 handle。
- 其他类的新接口直接按 handle 设计。

### 3.2 驱动实现与统一接口

同一设备类只保留一个 Interface id。驱动组件不另建 `block-driver.v1` 之类的并行接口；以 block 为例：

- `system/shared/drivers/block.v1.yml`（id `block.v1`）是该设备类唯一契约。目标版本改为设备 handle/device_id 语义，由文件系统/消费者调用。
- direct 驱动、IPC client stub、IPC 设备进程、manager/stacked 服务都实现或绑定同一个 `block.v1`。
- 驱动的进程内硬件适配（实例上下文、init/capacity/read/write/flush）用 C 头文件中的 ops 结构描述，由 direct binding glue 或 block service 调用；它不占用新的公共 YAML interface id。
- 需要把驱动单独放进进程做隔离时（模式 E），该进程同样以 IPC binding 暴露同一设备类接口，而不是改叫 `block-driver/service` 另一套接口。
- `block-service.v1` 已删除；`services/block` 核心通过内部 C 头文件 `block_service.h` / `block_driver.h` 链接进 block 设备进程，不再占用公共 interface id。

进程内 ops 适配结构示意（不是新 Interface id）：

```c
/* driver component 导出的 C 适配结构；具体头文件由 driver component 提供 */
typedef struct block_ops {
    int (*init)(void *ctx);
    int (*capacity)(void *ctx, u64 *out);
    int (*read)(void *ctx, u64 lba, u32 count, void *buf);
    int (*write)(void *ctx, u64 lba, u32 count, const void *buf);
    int (*flush)(void *ctx);
} block_ops_t;
```

- 所有 ops 方法都带实例上下文，支持一个进程内多个设备实例。
- 驱动返回错误码，不阻塞在 IPC 上；轮询/IRQ/异步事件由驱动或 device process 适配。
- 驱动不直接访问全局物理地址，只能使用内核授予的 MMIO/IRQ/DMA 能力。
- 命名约定：
  - 硬件驱动协议/设备类契约：`system/shared/drivers/<class>.v1.yml`，id 直接是 `<class>.v1`（现有 `block.v1`、`serial.v1`、`timer.v1`、`pcie.v1`、`irq-controller.v1`），不加 `-driver` 后缀。
  - 系统/软件服务接口：`system/shared/abi/<id>.v1.yml`。
  - 未落地的设备类（`net.v1`、`usb.v1`、`wifi.v1`、`input.v1` 等）按同一规则新增；控制面/数据面需要多个视图时用两个语义明确的接口 id（如 `wifi.v1` + `net.v1`），而不是给同一接口加角色后缀。

### 3.3 IPC binding 的通用协议约定

设备类可以有自己的 wire protocol（由 `system/shared/bindings/<id>.ipc.yml` 生成），但统一约定：

1. **控制通道**：`open/attach`、配置、状态、flush、close，使用 IPC call/reply 或异步 event。
2. **设备标识**：请求带 `device_id`（一个服务管理多个设备）或直接使用单独 endpoint（一服务一设备）。
3. **数据通道**：大数据用 SHM；小数据可走消息 words。SHM cap 通过 `msg.cap` 或服务调用传递。
4. **异步事件**：IRQ/RX/hotplug/input 等通过 notification/event 或共享 ring 通知 consumer。
5. **会话与权限**：每个 consumer 有独立 session/handle；服务按 cap rights 检查 read/write/control。
6. **重连**：服务重启后，consumer 重新申请 endpoint cap/重建 SHM/重发 attach；旧 token 撤销不能误伤新 session。

现有 `block.ipc.yml` 是同步 + SHM 页的样例；net/usb/wifi 需要在此之上增加 ring/event 部分。

---

## 4. 设备服务形态（完整清单）

以下形态是第 1 节列出的全部模式。所有形态都通过同一组公共接口对 consumer 暴露。

### 4.1 模式 A：direct——驱动内嵌消费者进程

```text
VFS 进程
  ├─ block 公共接口
  ├─ virtio-blk driver（MMIO/IRQ cap）
  └─ oafs / fat32 / ext2
```

- 无 endpoint、无 IPC、无 SHM。
- 适合单一消费者、性能优先、资源受限、早期 bring-up。
- profile：`driver` 链接进目标进程（例如 `root: { interfaces: [block.v1], driver: virtio-blk, target: vfs }`）。
- 一个进程可内嵌多个 direct driver/设备（device handle 区分）。

### 4.2 模式 B：ipc 多服务进程

```text
VFS
  ├─ block_open("blk0") -> endpoint A -> block0 service -> driver A
  └─ block_open("blk1") -> endpoint B -> block1 service -> driver B
```

- 每个服务独立进程、独立 endpoint/资源。
- 适合隔离要求高、不同权限域/不同重启域、不同硬件控制器。
- profile：同一 `devices` 段中用不同 `process: <app>` 指向不同 `user_apps` 进程。
- 需要：多个 endpoint 或动态 endpoint 分配、service registry 支持多实例名（`block0`/`block1`/`net0`...）。

### 4.3 模式 C：ipc 单服务多设备

```text
VFS
  └─ block_open("blk0/0"), block_open("blk0/1")
        │ 同一 endpoint
        ▼
block0 service
  ├─ device_id 0 -> virtio-blk
  └─ device_id 1 -> sdhci-rk3568
```

- 一个服务进程、一个 endpoint、多个 driver 实例/设备。
- 协议包含 `device_id`（或 `attach(device_id)`）。
- 适合同一总线/控制器/驱动族的多个设备，减少 endpoint 和进程开销。
- profile：多个 `devices` 条目共用同一个 `process: <app>`，设备编号自动生成。

### 4.4 模式 D：混合 direct + ipc

```text
VFS
  ├─ root -> direct virtio-blk（同进程）
  └─ data -> IPC block0 服务
```

- 同一个 consumer 同时维护多个 backend 的设备 handle；ops 表不同（direct ops / ipc ops）。
- 适合过渡阶段或“根设备内嵌 + 扩展设备服务化”。
- profile：`devices` 中同时出现 `target: <app>`（direct）和 `process: <app>`（ipc）。
- 构建时目标进程同时链接 direct driver 和 IPC client。

### 4.5 模式 E：服务核心与硬件 driver 分离

```text
consumer
  └─ block 设备进程（协议/SHM/路由）
        └─ driver 设备进程（持有 MMIO/IRQ，暴露同一 block.v1 或内部 ops）
```

- 设备实现核心不直接碰硬件；driver 位于独立设备进程（由 `user_apps` 声明），设备类接口本身也支持 `ipc` binding。
- 适合将设备控制权限、故障域、重启域进一步拆分。
- profile：上层设备条目用 `needs: [下层的设备名]` 声明依赖；构建器按依赖拓扑启动。
- 代价：多一次 IPC/共享内存转发；但两层都遵循同一设备类接口语义，不引入第二套并行接口 id。

### 4.6 模式 F：聚合 / 代理服务（manager / proxy）

```text
consumer
  └─ 一个管理服务 endpoint
        ├─ backend service A
        ├─ backend service B
        └─ backend service C
```

- 上层只看到一个服务/接口；manager 负责设备发现、路由、权限检查、统一设备名。
- 适合多后端、多设备、热插拔、策略中心。
- manager 自身可以是 consumer（持有 backend caps），对上提供公共接口；转发会增加一次拷贝/延迟。
- profile：manager 设备条目用 `process: <manager-app>` + `needs: [下层设备名]`；上层 consumer 只引用 manager 暴露的设备名。

### 4.7 模式 G：分层 / 虚拟设备服务（stacked）

```text
xHCI 硬件
  └─ usb0 service（usb.v1）
       └─ wifi0 service（消费 usb.v1，提供 wifi.v1 + net.v1）
            └─ net stack（消费 net.v1）
```

其他例子：

- USB mass storage：`usb.v1` → `usb-storage` → `block.v1`
- block mapper/RAID/loop：`block.v1` → `block-mapper` → `block.v1`
- net bridge/VLAN/tunnel：`net.v1` → `net-virtual` → `net.v1`

- 一个设备进程可以同时是 **provider 和 consumer**；组件 `requires` 与 `devices[].needs` 构成 DAG。
- 构建器需要拓扑排序、按顺序启动、按边授予 endpoint cap/name。
- 硬件资源只授予最底层 driver 所在进程；上层虚拟服务只拿下层接口 cap。
- 适合 USB WiFi、USB storage、虚拟网络等复合设备。

### 4.8 模式 H：多消费者 / fan-out

```text
input service
  ├─ shell（session 0）
  ├─ gui（session 1）
  └─ hotkey service（session 2）
```

- 服务维护多个 client session；每个 consumer 有独立 cap/handle/SHM/事件队列。
- 支持独占 claim（block 写）与共享读/事件广播（input/display/console）。
- 公共接口需要 session/handle 语义；事件可用 notification multicast 或每 client 队列。
- profile 中多个 consumer 可以引用同一设备 provider；服务策略决定是否允许共享。

### 4.9 模式 I：动态设备 / 热插拔

```text
usb0 service（静态启动）
  └─ 热插拔事件 -> device manager -> 启动 usb-storage 服务 -> 注册 udisk0 -> VFS 收到新增事件
```

- profile 的 `devices:` 只描述静态设备；热插拔模板属于 manager/device class 进程的运行时配置，后续作为可选扩展，不污染核心 schema。
- 需要 device manager、动态 endpoint/服务注册、任务工厂、热插拔事件、资源动态分配。
- 适合 USB、WiFi、PCIe 等运行时可插拔设备。
- 与静态 profile 共存：静态设备启动时注册，动态设备由 manager 创建。

### 4.10 模式 J：内核驱动 / syscall binding

```text
consumer
  └─ kernel binding（syscall/kernel API）
        └─ EL1 driver（UART early console / GIC / timer / PCIe host ...）
```

- 驱动链接进内核，设备资源由内核直接持有。
- 适合 boot 早期、console、GIC、timer、PCIe 根复合体、平台控制寄存器、无法等待 EL0 服务的设备。
- 公共接口可以通过 syscall、内核服务表或受控内核调用暴露；consumer 不需要 endpoint。
- profile：`target: kernel`，`driver` 进入 kernel components；kernel 生成资源/API 绑定。
- 与用户态驱动共存：同一 profile 可以同时有 kernel uart/timer/irq-controller 和 EL0 block/net/usb/wifi 服务。

### 4.11 模式 K：内核协助的用户态驱动（kernel-assisted）

```text
EL0 driver service
  ├─ driver logic（MMIO 寄存器访问、DMA 描述符）
  └─ 设备 cap / MMIO mapping / IRQ / DMA buffer / IOMMU 由内核代理授予
```

- 驱动仍在 EL0 服务或 consumer 进程；内核只做：设备 cap、地址映射、IRQ/role、DMA 页、IOMMU/权限检查。
- 适合 WiFi/USB/用户态 DMA 复杂控制器、VFIO 风格直通。
- profile：语法同普通 direct/ipc（`target`/`process`）；driver manifest 的 `resources: mmio/irq/dma` 驱动 kernel 生成资源授权，无需额外字段。
- kernel 不包含设备协议逻辑；只提供机制与资源能力。

### 4.12 模式 L：纯软件 / 仿真 / 环回设备

```text
block-ram / net-loopback / input-sim / wifi-sim
```

- 无硬件 MMIO/IRQ/DMA；只实现公共接口或作为设备服务。
- 同时支持 `direct` 和 `ipc` binding，可用于测试、教学、无硬件 bring-up。
- profile 中不需要 `resources`/`match`；driver 组件可以是纯软件服务。

### 4.13 模式 M：控制面 / 数据面分离

```text
wifi0 control service（wifi.v1：扫描/连接/事件）
net0 data service（net.v1：帧收发/共享 ring）
```

- 同一物理设备可以导出多个公共接口（如 `wifi.v1` + `net.v1`），可由同一进程或不同进程实现。
- 控制面普通 IPC call/reply；数据面 SHM ring + notification，减少拷贝。
- profile：同一 `devices.<name>` 条目用 `interfaces: [wifi.v1, net.v1]` 声明同一设备的多个接口。

### 4.14 模式 N：多服务同进程（co-located）

```text
一个 ELF 进程
  ├─ vfs service
  ├─ block service core
  └─ direct virtio-blk driver
```

- 多个组件静态链接进同一 app 进程，内部用本地调用/服务表，不走 IPC。
- 适合资源受限、启动早期或性能敏感的单进程组合。
- profile 在现有 `build.user_apps` 条目的 `components:` 列表中将多个组件合并到同一进程；`devices:` 不需要感知进程内组合。

### 4.15 模式 O：远程 / 跨节点（reserved rpc）

- 公共接口和 binding 不变，只把 transport 从本地 IPC 换成 `rpc`/共享内存传输。
- 预留 directory/lease/cap 代理和错误模型；当前阶段不实现。

---

## 5. Profile 描述方案（KISS / SOLID）

### 5.1 原则与最小 schema

profile 只增加一个 `devices:` 段，不新造 `device_processes:` / `services:` / `providers:` 等平行概念。

- **KISS**：一个逻辑设备一条记录；绑定方式由“实现放在哪里”直接表达；`device_id`、endpoint、进程内 driver 列表全部自动派生，不在 profile 手写。
- **SOLID**：
  - **SRP**：`devices:` 只描述“逻辑设备 + 由谁实现 + 绑到哪个进程”；EL0 进程继续由现有 `build.user_apps` 声明；硬件资源（MMIO/IRQ/DMA/matches）由 driver manifest 声明；接口语义由 `system/shared/drivers/*.v1.yml` 定义。
  - **OCP**：新设备类只新增接口、binding 和 driver 组件，不改核心 `devices` schema；设备类专属配置（如挂载）放独立段。
  - **LSP**：direct / ipc / kernel / sim 对消费者都提供同一个设备接口的 handle/name 语义。
  - **ISP**：按能力拆接口（如 `wifi.v1` 控制、`net.v1` 数据），profile 不携带用不到的选项字段。
  - **DIP**：消费者依赖接口和设备名；provider 由 profile 的 `target`/`process` 注入，不写死调用方式。

```yaml
devices:
  <device-name>:
    interfaces: [<interface-id>, ...]  # 暴露的设备类接口；通常 1 个，wifi/net 可多个
    driver: <driver-id>@<version>     # 可选：进程组件自身实现接口时省略
    target: <app-id>|kernel           # direct：链接进消费者 app；或 kernel
    process: <app-id>                 # ipc：driver/实现跑在 user_apps 中的哪个进程
    needs: [<device-name>, ...]       # 可选：stacked/manager 依赖的下层设备
```

字段规则：

- `target` 与 `process` 二选一（`kernel` 是 `target` 的特殊值）：
  - `target: <app>` → **direct**：driver 链接进消费者 app（例如 `vfs`）。
  - `target: kernel` → **kernel**：driver 编进内核，不创建 EL0 endpoint。
  - `process: <app>` → **ipc**：进程必须已在 `build.user_apps`（或旧 `apps`）中声明；harness 自动把 driver 链入该 app，并通过 IPC 提供服务。
- `interfaces` 必填，至少一个；同一物理设备可暴露多个接口（如 `wlan0` 同时导出 `wifi.v1` 和 `net.v1`）。
- `driver` 对硬件设备必填；如果 `process` 指向的组件自身实现接口（manager/proxy/stacked），可省略。
- `needs` 可选，只用于 stacked/manager 等 provider 也是 consumer 的拓扑；harness 据此注入下层设备 client cap 并排序启动。
- **自动派生**：同一 `process` 下的设备按声明顺序分配 `device_id`（0,1,...）；endpoint 由 harness 分配；一个 device process 需要的 driver 集合由所有引用它的 `devices` 自动汇总，不重复写 `drivers:`。
- **无需额外字段**：
  - `sim`：用无硬件资源的软件 driver，语法同 direct/ipc。
  - `kernel-assisted`：driver manifest 已声明 `resources: mmio/irq/dma`，kernel 按资源表授予；profile 不重复写 `kernel_assist`。
  - 多消费者/fan-out、独占/共享策略属于服务实现与能力权限，不进入设备拓扑 schema。
  - 热插拔模板属于 manager/device class 进程的运行时配置，后续作为可选扩展，不进入核心 schema。

### 5.2 三种基础形态

direct：

```yaml
# build.user_apps 已包含 vfs
devices:
  root:
    interfaces: [block.v1]
    driver: virtio-blk@0.1.0
    target: vfs

block:
  mounts:
    - { path: /ext2, device: root, fs: ext2 }
```

IPC 单进程多设备：

```yaml
# build.user_apps: [{ id: block, component: system/block }]
devices:
  data0:
    interfaces: [block.v1]
    driver: virtio-blk@0.1.0
    process: block     # device_id 自动为 0
  data1:
    interfaces: [block.v1]
    driver: sdhci-rk3568@0.1.0
    process: block     # device_id 自动为 1

block:
  mounts:
    - { path: /mnt, device: data0, fs: oafs2 }
    - { path: /fat, device: data1, fs: fat32 }
```

IPC 多进程：

```yaml
# build.user_apps: [{ id: block0, ... }, { id: block1, ... }]
devices:
  data0:
    interfaces: [block.v1]
    driver: virtio-blk@0.1.0
    process: block0
  data1:
    interfaces: [block.v1]
    driver: nvme@0.1.0
    process: block1
```

### 5.3 混合、分层与内核示例

混合 direct + IPC：

```yaml
devices:
  root:
    interfaces: [block.v1]
    driver: virtio-blk@0.1.0
    target: vfs
  data0:
    interfaces: [block.v1]
    driver: virtio-blk@0.1.0
    process: block
```

USB WiFi 分层与多接口设备：

```yaml
# build.user_apps: [{ id: usb, component: system/usb }, { id: wifi, component: system/wifi }]
devices:
  usb0:
    interfaces: [usb.v1]
    driver: xhci@0.1.0
    process: usb
  wlan0:
    interfaces: [wifi.v1, net.v1]
    driver: brcm-wifi@0.1.0
    process: wifi
    needs: [usb0]
```

Manager / proxy：

```yaml
# build.user_apps: [{ id: manager, components: [system/device-manager, system/block] }]
devices:
  disks:
    interfaces: [block.v1]
    process: manager
    needs: [data0, data1]
```

Kernel 绑定（早期平台设备）：

```yaml
devices:
  uart0:
    interfaces: [serial.v1]
    driver: uart-pl011@0.1.0
    target: kernel
  timer0:
    interfaces: [timer.v1]
    driver: timer-arm-generic@0.1.0
    target: kernel
```

Kernel-assisted（EL0 driver + 内核资源中介）：

```yaml
# xhci manifest 已声明 resources: mmio/irq/dma，profile 无需额外字段
devices:
  usb0:
    interfaces: [usb.v1]
    driver: xhci@0.1.0
    process: usb
```

- `target: kernel` driver 编进内核，不创建 EL0 endpoint。
- `process: usb` 的 driver 在 EL0 进程，kernel 按 driver 资源表映射 MMIO/IRQ/DMA；内核不实现 USB 协议栈。
- Manager 和 stacked 设备通过 `needs` 声明下层设备依赖，服务内部可继续以同一设备接口对外暴露。

## 6. Binding 与构建器（Harness）设计

### 6.1 Provider / binding 解析

不能只靠“component `provides` 唯一”来推断设备实例；需要 profile 的 `devices:` 显式决定：

```text
consumer requires interface + device name
  -> 查 devices[device-name].interfaces 是否包含 interface
  -> 查 host
     target: <app>   => direct: driver 链接 into <app>，生成适配 glue
     target: kernel  => kernel: 编入内核，通过 kernel/syscall 使用
     process: <app>  => ipc: driver/服务链入 <app>，consumer 链接同一接口 IPC client
     needs: [...]    => 额外把下层设备接口 client 链入该 provider app
```

重要区别：

- **设备类只有一个 interface id**：block/net/usb/wifi 等由 `system/shared/drivers/<class>.v1.yml` 定义；driver component 的 `provides` 和设备进程/客户端绑定都引用同一个 id。
- **驱动内部 ops 不是公共接口**：driver 导出的 ctx/ops 由 direct binding glue 或 设备进程 服务核心内部消费，不占用新 YAML id，也不使用 `*-driver.v1`。
- **binding 决定链接物**：`target: <app>` 链接 driver 实现；`process: <app>` 链接该接口的 IPC client stub；`target: kernel` 不链接 user client；sim 是普通无硬件资源 driver。不再用 `libuser` 冒充 `block.v1` provider 或依赖 weak symbol 覆盖。

### 6.2 生成物

harness 根据 `build.user_apps` + `devices:` 生成 `oa_device_config.h`（以及必要时 `.c`）：

```c
#define OA_DEVICE_MAX 16

typedef enum {
    OA_DEVICE_BINDING_DIRECT = 1,
    OA_DEVICE_BINDING_IPC = 2,
    OA_DEVICE_BINDING_KERNEL = 3,
    OA_DEVICE_BINDING_SIM = 4,
} oa_device_binding_t;

typedef struct {
    const char *name;          /* root / data0 / eth0 / wlan0 */
    const char *const *interfaces;
    int interface_count;
    oa_device_binding_t binding;
    int process_index;         /* 生成表下标；-1 for direct/kernel */
    int device_id;             /* process 内自动编号 0..N */
    int endpoint;              /* ipc */
    const char *driver;
} oa_device_desc_t;

typedef struct {
    const char *name;          /* user_app id，例如 block */
    int endpoint;
    const unsigned char *image;
    unsigned long image_size;
    int device_count;
    const char *const *driver_names; /* 自动汇总自 devices */
} oa_device_process_desc_t;

extern const oa_device_desc_t g_oa_devices[];
extern const oa_device_process_desc_t g_oa_device_processes[];
```

生成内容按 binding：

- `direct`（`target: <app>`）：
  - `oa_device_desc` 中 `process_index=-1`、`driver` 记录；
  - build 把 driver `user.source(s)` 加入 `target` 进程 sources；
  - kernel 资源表把 MMIO/IRQ/DMA 映射给 `target` 进程。
- `ipc`（`process: <app>`）：
  - process 复用 `build.user_apps` 中的 app 条目，不新建 profile 段；
  - 该 app 的所有 driver `user.source(s)` 由引用它的 `devices` 自动汇总去重后链入；
  - 生成的 device table（device_id → driver/instance）由声明顺序自动编号；
  - endpoint 自动分配；consumer 进程链接对应接口的 IPC client stub（例如 `block_ipc_client.generated.h` 的 wrapper），不链接 device process 的 server 源码；
  - kernel 的生成表启动设备进程、创建 endpoint、授予 cap、映射资源。
- `kernel`（`target: kernel`）：
  - driver source 编入 kernel/board；
  - kernel 暴露内置接口/syscall；
  - 不生成 endpoint。
- `kernel-assisted`：
  - driver 编入 EL0 设备进程/consumer；
  - kernel 生成设备资源描述和 cap 授权（MMIO/IRQ/DMA/IOMMU 中介）；
  - 资源只映射给 driver 所在进程。
- `sim`：
  - 不要求硬件资源；生成 sim 配置/后端；可运行 host 或 QEMU。
- `stacked`/`needs`：
  - 按 `needs` 建立 DAG，拓扑排序；
  - 启动顺序、endpoint/cap 传递按边生成；
  - 设备进程 间接口仍是同一设备类接口。
- `dynamic`（后续可选扩展，不属于核心 schema）：
  - 由 manager/device class 进程按运行时配置生成模板表，调用 task factory 动态注册 endpoint/设备名。

### 6.3 与现有 `components:` / `requires` / `user_apps` 的关系

- `components:` 继续选择内核组件、runtime、通用服务（vfs-core、console 等）。
- `devices:` 只描述逻辑设备与绑定；device process 继续由 `build.user_apps` 声明，不新增重复的进程描述段。
- `devices[].target` / `devices[].process` 引用的 app id 必须在 `user_apps` 中存在；co-located 进程继续用 `user_apps` 条目的 `components:` 合并组件。
- 旧的 `build.kernel_exclude` 只用于 kernel 不编译的用户态组件；设备服务/驱动由 `devices:` 的 binding 决定去向。
- `bindings:` 继续保存接口级默认 binding 元数据；`devices:` 的 `target`/`process` 决定具体设备部署形态。

### 6.4 兼容旧 profile

旧 profile（例如直接在 VFS 里链接 `virtio-blk`）可以机械映射为：

```yaml
devices:
  root:
    interfaces: [block.v1]
    driver: virtio-blk@0.1.0
    target: vfs
```

迁移期继续支持旧的 `components:` + `requires` 单 provider 路径；两者冲突时以 `devices:` 显式声明为准或报冲突错误。

---

## 7. 内核模式与资源管理

### 7.1 内核绑定（kernel-resident driver）

必须支持，因为部分设备在用户态服务启动前就需要：

- early console/UART：启动日志、panic、loader 输出
- timer：调度 tick
- irq-controller（GIC/PLIC）：中断分发
- PCIe host bridge/ECAM/config：在设备服务前枚举资源
- PSCI/power/watchdog/平台控制寄存器：特权操作
- 关键 clock/reset/regulator（早期启动）

实现：

- 驱动组件在 profile 中用 `target: kernel` 绑定，其 source 被编入 kernel 的 `sources`。
- 内核提供受控 API 或只读/受限 syscall 给 EL0；设备对象可以生成 device cap 给用户态消费者。
- profile 的 `devices` 条目用 `target: kernel` 声明；构建器不创建 endpoint；kernel 生成内置设备表。
- kernel 不应把非必要驱动（block/net/usb/wifi/display/audio）编入内核；这些默认 EL0。

### 7.2 Kernel-assisted user driver

目标：driver 协议逻辑在 EL0，但内核掌握平台安全资源：

```text
kernel：
  - 设备枚举/匹配（DT/ACPI/PCIe）
  - 分配 device cap
  - 映射 MMIO 页（受限大小/权限）
  - 分配/路由 IRQ（role 或 IRQ cap）
  - 管理 DMA 页 / IOMMU / cache 维护
  - 进程退出/服务重启时撤销资源

EL0 driver 设备进程：
  - 初始化设备寄存器
  - 处理协议（USB/WiFi/block/net）
  - 通过受控 MMIO/DMA/IRQ 与硬件交互
```

- 当前已有部分基础：`mk_phys`、SHM、IRQ role/attach、MMIO 映射（console/virtio）；但还缺通用 DMA/IOMMU 和动态设备资源表。
- 资源由 driver manifest 的 `resources` 声明；harness 结合 platform 生成资源表，kernel 按表授权，profile 不重复写 `kernel_assist`。
- 驱动程序不硬编码全局物理地址。

### 7.3 设备资源表与内核启动

迁移前内核 `kernel.c` 曾硬编码单一 `block` ELF/任务、`MK_EP_BLOCK=7` 和固定 virtio MMIO 映射；现已改为由 `user_apps` + `devices` 生成表驱动：

```c
typedef struct {
    const char *name;                 // user_app id，例如 block
    const unsigned char *elf;         // 生成的 ELF image
    unsigned long elf_size;
    int endpoint;                     // 分配/校验
    unsigned int device_count;
    struct {
        unsigned long mmio_pa;
        unsigned long mmio_va;
        unsigned long mmio_size;
        unsigned int irq;
        unsigned int dma_pages;
    } devices[];
} oa_kernel_device_process_t;
```

内核启动流程：

1. 读取生成表/平台设备表。
2. 初始化 kernel-binding 的平台设备（UART/GIC/timer/PCIe）。
3. 为每个 IPC 设备进程 创建任务/地址空间，映射其设备的 MMIO/IRQ/DMA cap。
4. 创建并授予 endpoint caps；consumer 进程按 `oa_device_config` 的 `devices` 表获得对应 endpoint cap。
5. 启动 设备进程 任务，等待注册/就绪（按 `needs` 依赖拓扑）。
6. direct 设备资源映射到 target consumer 进程。

Endpoint 方案：

- 短期：harness 生成显式 endpoint 表（profile 不手写），增大 `OA_IPC_MAX_ENDPOINTS`（例如 16/32），校验唯一。
- 中期：`MK_EP_DEVICE_BASE` 固定区间，由 harness 分配 index。
- 长期：内核提供动态 endpoint 分配/回收 syscall，service registry 动态分配实例名。

Service registry：

- 支持多实例名（`block0`、`block1`、`net0`、`wifi0`、`usb0`），与 `user_apps` id 一致。
- `device manager` 可以注册 `"block"` 类服务并维护 device/name 映射；公共接口仍按 device handle 解析。
- 同一接口多进程需要区分“接口名”和“设备实例名”。

---

## 8. 运行时、生命周期与安全

### 8.1 启动与依赖

按组件 `requires` 与 `devices[].needs` 的依赖 DAG 拓扑启动：

```text
kernel platform drivers
  -> bus/controller 设备进程（xhci、virtio、pcie）
  -> class 设备进程（usb-storage、wifi）
  -> consumers（vfs、net、input、shell）
```

- 每个 设备进程 初始化 driver、注册 endpoint/设备名。
- consumer 打开设备时按生成表/服务注册表解析；失败重试或报告未就绪。
- 设备间依赖用 `devices[].needs` 声明，避免启动竞态。

### 8.2 Capability 与策略

- **device cap**：内核授予资源 owner（MMIO/IRQ/DMA/SHM）。
- **service endpoint cap**：consumer 访问 IPC 服务的权限；按 interface/device/rights 分配。
- **device handle rights**：读/写/控制/独占；服务端按 `msg.rights` 校验。
- **共享内存 cap**：每次 open/session 可独立 SHM；`msg.cap` 转移，退出/revoke 清理远端映射。
- **policy**：可选 policy/device manager 决定哪个 consumer 可打开哪个设备；先静态 profile 授予，后续动态策略。
- **不泄漏硬件权限**：ipc consumer 不映射设备 MMIO/IRQ（除非 kernel-assisted direct 的 target 进程）。

### 8.3 生命周期与故障恢复

- 设备进程 退出/崩溃：
  - 内核清理任务、endpoint、IRQ/SHM cap；
  - endpoint cap 撤销使 consumer 收到 `EPIPE/EINVAL`；
  - consumer block/net client 重新解析服务/重连（参考现有 block client 重连和 SHM attach）；
  - 若 设备进程 由 manager/init 管理，可重启并恢复设备注册。
- 设备重置/热移除：
  - 设备进程 向 consumer 发 event（link down / hotplug remove）；
  - consumer 关闭 handle、清理挂载/队列；VFS 卸载/标记设备失效。
- 多消费者：
  - 独占设备：claim/open 返回 EBUSY；
  - 共享设备：session 表，每 client 独立队列/事件；服务退出通知所有 client。
- 错误码统一：`OA_EINVAL`、`OA_EBUSY`、`OA_ENOTSUP`、`OA_ENODEV`、`OA_EIO`、`OA_EPIPE`、`OA_ENOMEM` 等。

### 8.4 数据面与异步事件

- 同步/控制：IPC call/reply，适合配置、状态、flush、block 单次读写。
- 数据面（net/usb/wifi/display/audio）：
  - SHM ring buffer（TX/RX/command/event）；
  - shared ring 的 producer/consumer 序号、doorbell notification；
  - 背压、队列满、取消/超时；
  - 零拷贝路径：driver 在 设备进程 中，consumer 映射同一 SHM 页/ring；
  - 需要内存屏障/缓存维护（DMA 场景）。
- IRQ/事件：
  - 设备进程 绑定 IRQ（role 或 device cap），IRQ 顶半部在 kernel/内核 IRQ 组件；
  - 设备进程 把事件转换为 notification/event 通知 consumer；
  - input/wifi/usb hotplug 支持订阅/多播。

---

## 9. 设备类映射

| 设备类 | 统一接口 | 驱动侧落地 | 典型形态 | 备注 |
|---|---|---|---|---|
| block | `block.v1`（`drivers/block.v1.yml`） | 驱动导出进程内 ops；或 设备进程 实现同一 `block.v1` | direct；ipc 单/多服务；单服务多设备；stacked | 同步+SHM；VFS 多挂载 handle；USB storage 可 stacked |
| net | `net.v1` | 同一接口；驱动 ops 内部化 | direct；ipc；多设备/多服务；control/data 分离 | TX/RX ring+event；link 状态；多 NIC |
| wifi/wlan | `wifi.v1`（控制）+ `net.v1`（数据） | 同一接口；驱动 ops 内部化 | ipc service；USB WiFi stacked；control/data | scan/connect/事件，固件加载 |
| usb | `usb.v1` | 同一接口；驱动 ops 内部化 | ipc service；manager；dynamic | xHCI 控制器 + 热插拔 + transfer 队列 |
| input | `input.v1` | 同一接口；驱动 ops 内部化 | direct/ipc；多消费者 fan-out | 事件队列/notification；共享/独占 |
| display | `display.v1` | 同一接口；驱动 ops 内部化 | ipc/co-located；多消费者 | framebuffer SHM + present/fence event |
| audio | `audio.v1` | 同一接口；驱动 ops 内部化 | ipc/co-located | 流式 ring + event |
| serial/console | `serial.v1`（底层）/ `console.v1`（服务） | serial 驱动实现 `serial.v1`；console 服务暴露 `console.v1` | kernel binding（early console）或 ipc console | PL011/UART；console 服务 |
| irq-controller | `irq-controller.v1` | kernel binding | kernel binding | GIC/PLIC；EL1 中断分发必需 |
| timer | `timer.v1` | kernel binding | kernel binding | 调度 tick；driver backend |
| pcie | `pcie.v1` | kernel binding 或 kernel-assisted | kernel binding 或 kernel-assisted | 枚举/ECAM/BAR/窗口，早期需要内核协助 |

注：接口文件位于 `system/shared/drivers/<class>.v1.yml`，id 直接为 `<class>.v1`，不加 `-driver` 后缀；同一设备类的 direct driver、IPC 设备进程、manager/stacked 都实现/绑定同一个 id。驱动内部 ctx/ops 是 C 级适配结构，不定义第二个公共 YAML 接口。`block-service.v1` 已移除，block 核心只通过内部 C 头文件复用。

## 10. 验证与测试

每个形态都要有可执行验收，不能只写契约：

1. **Schema/生成测试**
   - `devices:` 解析、`target`/`process` 互斥且引用存在的 app、`needs` 无环、接口存在
   - `device_id`/endpoint 自动派生稳定；生成 `oa_device_config.h` 表校验
2. **Host 单元**
   - 生成 binding client/wire/dispatch 与 YAML 一致（类似 `fs.ipc`/`block.ipc` 的 `--check` 测试）
   - 设备表/句柄 API 单元测试
3. **QEMU 验证矩阵**
   - direct profile：VFS 内嵌 driver
   - ipc 单进程单设备
   - ipc 单服务多设备（至少 2 个 block device/挂载）
   - ipc 多服务（多个 endpoint）
   - hybrid direct+ipc
   - stacked（先可用软件/loop 设备验证依赖图，再接 USB WiFi/storage）
   - multi-consumer（input/console 事件多订阅）
   - 服务重启/重连/撤销
   - kernel binding（UART/timer/GIC 启动与 shell）
   - sim/loopback 设备
4. **回归要求**
   - `osa validate` 全契约
   - `osa test` 宿主单测
   - `osa plan` 所有 profile
   - `osa run --all` 全通过；新增 profile 必须纳入
5. **安全测试**
   - 无权限 consumer 无法 open 设备
   - revoke endpoint/device/SHM 后调用失败、远端映射清理
   - 服务崩溃后 consumer 不会访问陈旧 SHM/句柄

---

## 11. 当前实现映射与迁移路线

### 11.1 当前实现（阶段 1–3 已落地）

- `system/shared/drivers/block.v1.yml`：统一设备句柄 ABI（`block_open/close/capacity/read/write/flush`），没有第二个 `block-service.v1` 公共接口。
- `system/shared/bindings/block.ipc.yml`：生成带 `device_id` 的 wire/client/dispatch；`attach(magic, version, device_id, cap)`，读写/flush 都携带 `device_id`。
- `components/runtime/libuser/backend/ipc/src/block.c`：统一 block client/core；按生成的设备描述表选择 direct driver ops 或 IPC device process，单进程多设备共享 SHM 页，服务重启后通过 service registry 重连；不再有 weak `block_*` 覆盖 hack。
- `system/shared/include/`：共享 C 契约头（`block.h` 公共 ABI、`block_driver.h` 驱动 ops/binding glue 声明、`block_ipc.h` 协议常量）；runtime/service/driver 不再互相 include 内部头。
- `components/services/block/`：内部可链接核心（无公共 YAML interface、无 main）；按生成的设备表初始化多个设备并处理 `device_id` 请求。
- `harness/osa/devices.py` 只负责校验/解析，`harness/osa/devicegen.py` 只负责生成设备表、VFS 挂载表、kernel 配置数据模块和按需的 per-app glue；无设备依赖的 app 不生成 glue。
- `components/system/block/`：EL0 进程入口；链接核心 + profile `devices` 注入的 driver，持有 harness 分配的 endpoint，并以 app id 注册 service。
- `components/drivers/virtio-blk`：多实例 driver（按 QEMU virtio-mmio 高位到低位映射为 profile/disk 顺序），导出 `block_driver_ops_t`；内核 legacy 构建仍导出 `block.v1` 包装函数。
- `components/services/{oafs,ext2,fat32}` + `components/services/vfs`：文件系统 mount 接受 `block_dev_t *`；VFS mount 表按 `block.mounts` 打开并保存设备 handle；无 `block.mounts` 的旧 profile 回退默认设备探测。
- `profiles/raspi5-microkernel`：`devices.root` direct 链接进 VFS（direct 单设备）。
- `profiles/raspi5-microkernel-userdrivers`：VFS + 单 block 设备进程（IPC 单设备，`services restart block` 重连）。
- `profiles/raspi5-microkernel-devices`：root direct（VFS，ext2/fat32）+ `block` 进程（data0 oafs2 + raw0）+ `block2` 进程（extra0），验证 direct + IPC 混合、单进程多设备、多进程、VFS 多设备挂载和 `blk-test` 多 handle 读写。
- 内核 `kernel.c` 不再硬编码 block 任务/`MK_EP_BLOCK`：由生成的 `oa_kernel_device_config.generated.c` 数据模块提供 device app 表与 app MMIO 映射（头文件只做声明），启动 device app、创建 endpoint（8+）、授予 caps；endpoint 上限 16，service registry 16 项。

### 11.2 与目标模型的差距

| 已实现 | 后续工作 |
|---|---|
| `block.v1` handle API + 多设备 | 更多设备类（net/usb/wifi/input/display）按同一模型接入 |
| 统一 `block.v1`；驱动 ops 为 C 适配结构；`block-service.v1` 已移除 | manager/stacked 的通用 `needs` client 注入与依赖拓扑生成 |
| binding-aware 解析：direct 链接 driver、ipc 链接 client，无 weak 冲突 | 热插拔模板/动态 endpoint 分配 |
| profile `devices:` + `block.mounts` 已实现并生成设备表/glue/kernel 配置 | `target: kernel` 的 EL0 syscall/device cap 通道与 kernel-assisted 通用资源表 |
| 内核按生成表启动 device app、分配 endpoint、映射 MMIO | 多设备类异步 ring/event、多消费者 session、DMA/IOMMU |

### 11.3 分阶段迁移

**阶段 0：文档与契约**
- 固定本文模型、字段与命名约定。
- 继续保留现有 profile 通过；不改行为。

**阶段 1：block 句柄化 + direct/ipc 统一**
- `block.v1` 增加 handle API 与多设备语义。
- 文件系统 mount 接受 `block_dev_t *`，VFS mount 表保存设备。
- 实现 direct backend 注册和 IPC client backend。
- 用 profile `devices:` 描述单设备 direct 和单设备 IPC；进程声明复用 `user_apps`，构建器生成配置表。
- 去除 `libuser` weak provider hack 或将其替换为 binding client 选择。

**阶段 2：单进程多设备**
- block 设备进程 内 device 表；IPC 协议带 `device_id`。
- 一个 block 设备进程 管理 2+ 设备，VFS 同时挂载多个文件系统。

**阶段 3：多进程 / 多 endpoint**
- 内核增加动态 endpoint 或 endpoint 区间；service registry 多实例名。
- profile 用 `process: <app>` 支持多个 block app 或不同 class 的 app。

**阶段 4：异步设备**
- net/wifi/usb/input 的 ring + notification/event。
- `kernel-assisted` 的 MMIO/IRQ/DMA/IOMMU 资源中介。
- 多消费者 session/fan-out。

**阶段 5：分层与动态**
- stacked 服务（USB WiFi/USB storage、block mapper、net bridge），profile 用 `needs` 描述依赖。
- manager/proxy 服务、动态热插拔、任务工厂动态服务。
- kernel binding 平台设备表通用化。

**阶段 6：扩展与平台化**
- 多架构 kernel/device config 生成；
- 远程/RPC binding（预留）；
- 策略/device manager 与权限模型完善。

### 11.4 兼容性约束

- 现有 direct profile 在阶段 1 后通过 `devices:` 的 direct entry 等价描述，防止回归。
- 同一设备类只保留一个 interface id；不新增 `*-driver.v1` 并行接口，`block-service.v1` 已移除且不再恢复。
- 现有 IPC profile 的 block 设备进程 重启/重连/旧 cap 撤销不误伤新 session 的语义必须保留。
- 生成绑定头（`fs_ipc_*`、`block_ipc_*`、未来各设备类）必须可 `--check` 防漂移。
- 新增设备类必须有至少一个 QEMU 或 sim 形态用例，不能只停留在 YAML。

---

## 12. 开放问题

- 设备句柄在 IPC 侧用 `device_id` 还是每设备 endpoint：建议单服务多设备用 `device_id`，多服务用 endpoint + device_id；需要统一 API。
- 公共接口的异步事件格式：每类自定义 wire，还是统一 `device-event` 通道 + 类专用 payload。
- DMA/IOMMU ABI：当前内核只有 `mk_phys`/SHM/IRQ role，后续需要通用 DMA 页/SG 列表/缓存维护/IOMMU 域。
- 多实例命名与发现：`user_apps` app 名（如 `block0`/`block1`）的全局命名空间由静态 profile 还是 device manager 管理。
- 设备进程 崩溃后的自动重启策略：kernel/init/device manager 谁负责重启、设备复位和 cap 恢复。
- 是否把 `services/block` 核心最终合并到 `system/block`，还是保留为可复用服务核心组件；取决于后续是否多个 block 服务复用同一核心。
- 计数器/错误/审计：设备访问统计、错误码到上层文件系统/协议栈的映射。

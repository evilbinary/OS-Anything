# ADR 0001：函数调用 ABI + 可替换 binding

- 状态：Accepted
- 日期：2026-12-13
- 相关：`contracts/interface.schema.yml`、`contracts/library.schema.yml`、`contracts/family.schema.yml`、`contracts/system.schema.yml`、`contracts/component.schema.yml`

## 背景

当前契约里存在三套不完全一致的枚举：

```text
family.build.wiring
  function-call / ipc / library / message-passing / vm / wasm-import / rpc

interface.compatibility.abi
  function-call / ipc / syscall

library.compatibility.abi
  function-call / ipc / syscall
```

这些值混合了不同维度：

- 调用边界：`function-call`、`syscall`、`ipc`、`rpc`
- 链接方式：`library`
- 并发/拓扑：`message-passing`
- 执行载体：`vm`、`wasm-import`

结果是同一个概念在不同契约里含义不同，新增组件（例如用户态 VFS）时无法同时表达
“接口是本地函数调用”和“服务通过 IPC 到达”。

我们的目标是：**所有组件最终都以本地 C 函数调用作为接口 ABI，IPC/RPC/VM/WASM
只是把调用转发到实现的 binding。**

## 决策

采用 B′ 模型，把系统拆成三个正交维度：

```text
ABI       = function-call        （固定）
binding   = 调用如何到达实现
delivery  = 组件以什么形态部署
```

### 1. ABI 固定为 function-call

所有 `Interface` 和 `Library` 的 `compatibility.abi` 都是：

```yaml
compatibility:
  abi: function-call
  languages: [c]
```

`syscall`、`ipc`、`rpc` 不再作为接口 ABI。接口只描述函数签名、参数方向、返回值和错误；
不描述通信方式。

这样应用代码始终是：

```c
long fd = vfs_open("/hello.txt", 0);
```

无论背后是直接链接、IPC、syscall、RPC 还是 WASM。

### 2. binding：调用如何到达实现

```text
direct
syscall
ipc
message-passing
rpc
vm
wasm-import
```

| binding | 含义 |
|---|---|
| `direct` | 同地址空间直接链接调用 |
| `syscall` | 用户态通过 SVC 进入内核，由内核 dispatch |
| `ipc` | 本机端点消息，client stub 代理函数调用 |
| `message-passing` | 多核/异步消息队列 |
| `rpc` | 跨节点请求/响应，带序列化 |
| `vm` | 字节码/虚拟机指令分发 |
| `wasm-import` | WASM host import |

原来的 `function-call` 对应 `binding: direct`。

### 3. delivery：组件以什么形态部署

```text
library
service
module
process
```

| delivery | 含义 |
|---|---|
| `library` | 静态/动态库，直接链接 |
| `service` | 独立任务/进程，通常配合 `ipc` |
| `module` | 可加载模块 |
| `process` | 独立进程/节点进程 |

原来的 `library` 不再属于 binding，而是 `binding: direct` + `delivery: library`。

### 4. wire protocol 与接口 ABI 分离

IPC/RPC 需要消息布局、序列化、超时、错误映射。这些不能写进 `vfs.v1` 的函数 ABI。

约定：

- `vfs.v1`：函数调用契约，长期稳定
- `vfs.ipc.v1`：IPC wire protocol，binding 细节
- `vfs.rpc.v1`：RPC wire protocol，如需要

client stub 负责把 `vfs.v1` 的函数调用映射到对应 wire protocol。接口本身不知道
binding 的存在。

## Schema 形态

### interface / library

```yaml
compatibility:
  abi: function-call
  languages: [c]
```

`abi` 在 v0 阶段保留为固定值，避免现有契约大迁移；后续可以移除。

### family 默认 binding

```yaml
build:
  kind: firmware-image
  binding: ipc
  delivery: service
```

### system 按组件覆盖

```yaml
components:
  vfs: vfs@0.1.0
  console: console@0.1.0

bindings:
  vfs: ipc
  console: ipc
```

完整形式：

```yaml
bindings:
  vfs:
    binding: ipc
    delivery: service
  libc:
    binding: direct
    delivery: library
```

省略时使用 family 的 `build.binding` / `build.delivery`。

### component 声明支持的 binding

```yaml
implementations:
  default:
    source: src/vfs.c
    bindings: [direct, ipc]
```

构建器在系统选择 `vfs: ipc` 时校验该实现是否支持 `ipc`。

## 映射现有 family

| family | binding | delivery |
|---|---|---|
| `sim` | `direct` | `library` |
| `unikernel` | `direct` | `library` |
| `monolithic` | `direct` | `library` |
| `baremetal` | `direct` | `library` |
| `rtos` | `direct` | `library` |
| `exokernel` | `direct` | `library` |
| `microkernel` | `ipc` | `service` |
| `multikernel` | `message-passing` | `service` |
| `distributed` | `rpc` | `process` |
| `hypervisor` | `vm` | `module` |
| `wasm` | `wasm-import` | `module` |

迁移规则：

```text
旧 function-call  -> binding: direct
旧 library        -> binding: direct + delivery: library
旧 ipc            -> binding: ipc
旧 message-passing-> binding: message-passing
旧 rpc            -> binding: rpc
旧 vm             -> binding: vm
旧 wasm-import    -> binding: wasm-import
旧 syscall        -> binding: syscall
```

## 示例：VFS

`vfs.v1` 保留为内核态 ramfs 的实现接口；EL0 服务使用更通用的文件接口
`fs.v1`。两者都是固定 `function-call` ABI。

接口：

```yaml
id: fs.v1
compatibility:
  abi: function-call
```

应用：

```c
long fd = fs_open("/hello.txt", 0);
char buf[64];
long n = fs_read(fd, buf, sizeof(buf));
fs_close(fd);
```

系统选择 IPC：

```yaml
components:
  vfs: vfs@0.1.0
bindings:
  vfs: ipc
```

构建器选择 IPC client stub：

```text
fs_open()
  -> mk_ipc_call(MK_EP_VFS, ...)
  -> vfs 服务端 fs_open()
```

以后改成同地址空间：

```yaml
bindings:
  vfs: direct
```

应用和 `fs.v1` 都不改，只替换 stub 与实现。当前 wire protocol 记录在
`docs/system/VFS.md`，实现头文件是 `fs_ipc.h`；未来可以升级为独立的
`fs.ipc.v1` protocol 契约。

## 后果

### 收益

- 接口契约稳定，不再随部署方式变化
- 应用代码只依赖函数调用
- 同一个接口可以做 direct/IPC/RPC 多套 binding
- conformance 测试可以针对同一接口跑不同 binding
- microkernel、monolithic、libOS 可以共享组件契约

### 成本

- 构建器需要按 binding 选择实现或 stub
- 需要定义 wire protocol 和参数方向
- IPC/RPC 需要处理分块、阻塞、超时、资源清理
- 需要防止同一镜像同时链接真实实现和 client stub

### 非目标

- 本阶段不实现通用 IDL 代码生成
- 本阶段不实现 RPC、VM、WASM binding
- 本阶段不要求所有接口立即支持 IPC

## 实施阶段

1. **契约统一**：schema、family 默认值、文档；运行时不改
2. **binding 选择**：system/component 元数据、构建器校验；默认 `direct`
3. **首个 IPC binding**：VFS 的 `vfs.v1` + `vfs.ipc.v1` + client stub + EL0 服务
4. **推广**：console、block、fs 等接口复用同一模式
5. **通用化**：参数注解、stub 模板/IDL、RPC/VM/WASM adapter

阶段 1 完成后所有现有系统应保持通过；阶段 3 的验收标准是同一套 `fs.v1`
conformance 用例在 `direct` 和 `ipc` 两种 binding 下都通过。当前已完成
`fs.v1` 的 `ipc` binding；`direct` binding 由 libuser direct 的 `fs.c`
复用 `services/vfs`（owner=1），不另抽 `vfs-core`。

2026-12-14 第一阶段生成器已落地：`system/shared/bindings/fs.ipc.yml` 声明 opcode、
handler 与 wire 字段，`harness/osa/bindings.py` 生成
`components/system/vfs/src/fs_ipc_dispatch.generated.h` 和
`components/runtime/libuser/backend/ipc/include/fs_ipc_wire.generated.h`。`system/vfs`
不再手写 switch dispatch，`fs.c` 与 VFS 服务也不再手写消息布局；host test 会检查
生成文件与 YAML 一致。生成器现已支持 C 的 `direct`/`ipc`/`syscall` client
stub、string/bytes 参数注解与请求编解码；`policy:` 块声明 transport、路径
归一化和分块大小后，`--kind client` 直接生成 `fs_open/read/write/...`，`fs.c`
只保留 cwd、transport 和 ops adapter。`rpc`/`wasm`/`message-passing` 与 Rust
语言/toolchain 明确返回 reserved。下一步是 direct binding metadata、指针生命周期
注解与 Rust backend。

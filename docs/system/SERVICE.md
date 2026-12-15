# service 详细设计

状态：experimental（运行时库在 `components/runtime/service-core/`，用户态进程在 `components/system/service/`）  
日期：2026-12-13  
相关：`system/shared/abi/service.v1.yml`、`docs/system/RUNTIME.md`、`docs/system/COMPOSITION.md`

本文只描述 `service` 组件本身：注册表、cap、binding、wire 协议和 server
dispatch。consumer/libuser 只作为外部调用方出现，不在本文展开。

## 1. 目标与非目标

### 1.1 目标

1. **一个接口只有一个 provider**：`interface_id` 是注册表的唯一键。
2. **控制平面与数据平面分离**：service 只负责“谁提供什么、怎么拿到”，
   业务调用不经过 service。
3. **传输无关**：registry/cap/server 核心不调用 IPC；微内核适配层通过
   hook 注入 endpoint ownership 和 cap grant。
4. **binding 由 runtime 决定**：provider 只描述自己有什么（endpoint 或
   ops/ctx），不决定 consumer 怎么调用。
5. **consumer 只拿本地可调用对象**：跨进程只传 endpoint/version/rights，
   不传 provider 的 `ops/ctx`。
6. **固定内存、无堆分配**：注册表是静态数组，cap handle 按值传递。
7. **owner/version/rights 语义明确**：谁能注册、能覆盖谁、请求什么版本、
   能拿到哪些权限，全部有确定规则。

### 1.2 非目标

- 不实现 service 的 start/stop/restart 生命周期。
- 不实现 cap broker、revoke 传播、owner 退出自动回收。
- 不转发业务数据，不做 RPC 序列化。
- 不做策略决策（网络/设备/安全策略由 policy 组件负责）。
- 不生成 client stub；`service_cap_bind` 只接收调用方提供的本地 stub。
- 不定义 libuser/consumer API 的内部实现。

## 2. 分层与依赖

service 有两条入口路径，但只有一套核心：

```text
   direct / unikernel                    microkernel 用户态服务进程
   provider / consumer                   provider / consumer
          |                                       |
          | 直接调用 service_* API                | IPC 消息
          |                                       v
          |                             +-----------------------+
          |                             | server + wire         |
          |                             | 仅微内核 adapter 使用 |
          |                             | service_server_*      |
          |                             +-----------+-----------+
          |                                         |
          |                                         | service_* API
          v                                         v
   +----------------------------------------------------------------+
   |  core + registry + cap                                          |
   |  service_init/register/lookup/request/derive/revoke/bind/list   |
   |  entries[8]                                                     |
   +----------------------------------------------------------------+

   direct：API 就是入口，没有 wire、没有 dispatch、没有 endpoint。
   microkernel：dispatch 只是 wire adapter 的消息分发器，不是总入口。
```

依赖规则：

| 层 | 文件 | 允许依赖 | 禁止依赖 |
|---|---|---|---|
| core | `service_core.c` | `service_registry.h` | IPC、mk、用户态头文件 |
| registry | `service_registry.c` | 无（纯 C） | IPC、cap、mk |
| iface | `service_cap.c` | `iface.h`（`oa_iface_t`） | IPC、mk |
| server | `service_server.c` | `service_cap.h` / `service_wire.h` | IPC、mk |
| adapter | `components/system/service/src/main.c` | `mk.h` + service 头文件 | 把 mk 调用下沉到 runtime/service-core |

核心层不认识 endpoint 是什么，只把它当成一个 `int`；只有 adapter 知道
endpoint 属于哪个进程、怎么 grant。

组件拆分：

| 组件 | 位置 | role | 内容 |
|---|---|---|---|
| `service-core` | `components/runtime/service-core/` | runtime | 纯运行时库：core + registry + cap + server/wire |
| `service` | `components/system/service/` | app | 用户态进程：`main.c` + recv/reply + hooks |

规则：`components/services/` 只放接口/可链接核心实现，不放 `main.c`；
进程入口 `main.c` 放在 `components/system/`（EL0 系统服务）或
`components/user/`（普通用户程序）。类似 `libuser/backend/ipc` 放 block.v1 客户端、
`services/block` 放服务核心、`system/block/src/main.c` 放入口。

组件契约：

```yaml
# components/runtime/service-core/component.yml
id: service-core
role: runtime
provides: [service.v1]
requires: [iface.v1, runtime.v1]

# components/system/service/component.yml
id: service
role: app
requires: [service.v1, mk.syscall.v1, iface.v1]
```

`runtime/service-core` 不包含 `main()`，也不依赖 `mk.syscall.v1`。微内核 profile
把 `service-core` 放进 `build.user_libs`，把 `service` 放进 `build.user_apps`；
unikernel 只需要链接 `service-core` 库。

## 3. 角色与对象

| 对象 | 说明 |
|---|---|
| provider | 实现某个 interface 的组件；微内核提供 endpoint，unikernel 提供 ops/ctx |
| owner | provider 的身份。微内核是 endpoint 的 owner pid；direct 模式是调用方传入的标签 |
| registry entry | 注册表中的一条记录，一个 `interface_id` 一条 |
| cap handle | request 返回的控制平面描述符，尚未绑定本地调用；wire 只传 endpoint 字段 |
| iface | `oa_iface_t`，本地可调用对象，只在当前地址空间有效 |
| service server | 仅微内核 adapter：把 wire 消息翻译成 registry/cap 调用，不是通用入口 |
| runtime | 决定默认 binding 的执行环境（microkernel / unikernel） |

### 3.1 控制平面与数据平面

```text
控制平面：
  provider --REGISTER--> service
  consumer --CAP_REQUEST--> service
  service --grant(endpoint)--> kernel
  service --REPLY(endpoint, version, rights, binding)--> consumer
  consumer --bind--> local iface

数据平面：
  consumer --iface.ops--> provider
  （service 不参与，不转发，不拷贝）
```

### 3.2 三个描述符的关系

```text
service_provider_t    provider 注册时填写
        |
        v
service_entry_t       registry 内部存储
        |
        v
service_info_t        lookup/list 的只读快照
        |
        v
service_cap_handle_t  request/derive 的控制平面描述符
        |
        v
oa_iface_t            bind 之后的本地可调用对象
```

## 4. 数据结构

### 4.1 常量

| 常量 | 值 | 含义 |
|---|---:|---|
| `SERVICE_REGISTRY_MAX` | 8 | 注册表最大条目数 |
| `SERVICE_ID_MAX` | 23 | interface id 最大字符数（不含 NUL） |
| `SERVICE_MSG_WORDS` | 6 | wire 消息字数 |
| `SERVICE_CAP_ID` | `0x1000` | `oa_iface_t.id` 的 service cap 标识 |
| `SERVICE_RIGHTS_ALL` | `~0u` | provider 默认最大 rights |
| `SERVICE_RUNTIME_MICROKERNEL` | 1 | 微内核 runtime |
| `SERVICE_RUNTIME_UNIKERNEL` | 2 | unikernel runtime |
| `SERVICE_BINDING_DIRECT` | 1 | 本地函数调用 |
| `SERVICE_BINDING_IPC` | 2 | 跨进程端点调用 |

### 4.2 provider

```c
typedef struct {
    const char *interface_id;
    int version;       /* > 0 */
    int binding;       /* 0 = 使用 runtime 默认；否则 DIRECT / IPC */
    int endpoint;      /* IPC：provider 拥有的 endpoint */
    const void *ops;   /* DIRECT：函数表 */
    void *ctx;         /* DIRECT：provider 实例 */
    unsigned int rights;
} service_provider_t;
```

约束：

- `interface_id` 非空，长度 1..23。
- `version > 0`。
- `binding == IPC` 时：`endpoint > 0`，`owner > 0`。
- `binding == DIRECT` 时：`ops != NULL`，`ctx` 可为空。
- `rights == 0` 表示使用 `SERVICE_RIGHTS_ALL`。

### 4.3 registry entry / info

```c
typedef struct {
    int used;
    char interface_id[SERVICE_ID_MAX + 1];
    int version;
    int binding;
    int endpoint;
    const void *ops;
    void *ctx;
    int owner;
    unsigned int rights;
    int state;
} service_entry_t;

typedef struct {
    char interface_id[SERVICE_ID_MAX + 1];
    int version;
    int binding;
    int endpoint;
    const void *ops;
    void *ctx;
    int owner;
    unsigned int rights;
    int state;
} service_info_t;

typedef struct {
    service_entry_t entries[SERVICE_REGISTRY_MAX];
} service_registry_t;
```

registry 只保存 provider 的引用（`ops/ctx` 指针和 endpoint 数值），不复制
provider 实现，不做深拷贝。

### 4.4 service 实例

```c
typedef struct {
    service_registry_t registry;
    int runtime;
    int binding;       /* runtime 对应的默认 binding */
} service_t;
```

`binding` 是 `service_init` 根据 runtime 算出来的策略值，注册时只在
provider 没有显式指定 binding 时使用。

### 4.5 cap handle / iface

```c
typedef struct {
    char interface_id[SERVICE_ID_MAX + 1];
    int version;
    int binding;
    int endpoint;      /* IPC */
    const void *ops;   /* DIRECT */
    void *ctx;         /* DIRECT */
    unsigned int rights;
    unsigned int cap;  /* 内核 cap token (IPC) */
} service_cap_handle_t;
```

`service_cap_handle_t` 是控制平面对象，不是安全能力本身。它可能包含
direct 模式的 ops/ctx，因此**不能跨地址空间传递**；微内核 wire 只发送
endpoint/version/rights/binding/token，IPC 的 token 存在 `cap` 字段。

```c
typedef struct oa_iface {
    oa_u32_t id;
    oa_u32_t version;
    oa_u32_t kind;
    oa_u32_t binding;
    const void *ops;
    void *ctx;
    oa_u64_t rights;
} oa_iface_t;
```

`oa_iface_t` 是 bind 的结果，只在当前地址空间有效。

### 4.6 server / message

```c
typedef struct {
    unsigned long label;
    unsigned long words[SERVICE_MSG_WORDS];
    long from;
    long code;
} service_msg_t;

typedef struct {
    int (*endpoint_owner)(void *ctx, int endpoint);
    int (*grant)(void *ctx, int consumer, int endpoint,
                 unsigned int rights);
    int (*revoke)(void *ctx, int consumer, int endpoint,
                  unsigned int rights);
    int (*revoke_endpoint)(void *ctx, int endpoint);
    int (*authorize)(void *ctx, int consumer, const char *interface_id,
                     unsigned int rights);
    void *ctx;
} service_server_hooks_t;

typedef struct {
    service_t *svc;
    service_server_hooks_t hooks;
    service_grant_t grants[SERVICE_GRANTS_MAX];
} service_server_t;
```

`hooks` 是 core 与传输层之间唯一的反向调用：

| hook | 作用 | 返回 |
|---|---|---|
| `endpoint_owner(ctx, endpoint)` | 查询 endpoint 属于哪个进程 | owner pid；失败返回 `< 0` |
| `grant(ctx, consumer, endpoint, rights)` | 把 endpoint cap 授予 consumer | `> 0` 内核 cap token；`< 0` 失败 |
| `revoke(ctx, consumer, endpoint, rights)` | 回收 consumer 的 endpoint cap 及其派生 token | `0` 成功，`< 0` 失败 |
| `revoke_endpoint(ctx, endpoint)` | 回收所有 consumer 对该 endpoint 的 cap 和派生 token | `0` 成功，`< 0` 失败 |
| `authorize(ctx, consumer, interface_id, rights)` | 是否允许 consumer 请求该服务 | `0` 允许，`< 0` 拒绝 |

## 5. 公共接口

`service_*` API 是 service 的通用入口。`service_server_*` 只是微内核 adapter
的 wire 分发接口，direct/unikernel 模式不经过它。

### 5.1 core：`service_core.h`

```c
int service_init(service_t *svc, int runtime);
int service_register(service_t *svc, int owner,
                     const service_provider_t *provider);
```

| API | 前置条件 | 后置条件 | 失败 |
|---|---|---|---|
| `service_init` | `svc != NULL`；runtime 合法 | 清空 registry；写入 runtime 和默认 binding | `-22` |
| `service_register` | `svc/provider != NULL` | provider 进入 registry；`binding=0` 时使用默认 binding | 见 registry register |

### 5.2 registry：`service_registry.h`

```c
void service_registry_init(service_registry_t *sm);

int service_registry_register(service_registry_t *sm, int owner,
                              const service_provider_t *provider);
int service_registry_unregister(service_registry_t *sm,
                                const char *interface_id, int owner);
int service_registry_lookup(const service_registry_t *sm,
                            const char *interface_id, int min_version,
                            service_info_t *out);
int service_registry_list(const service_registry_t *sm, int index,
                          service_info_t *out);
int service_registry_set_state(service_registry_t *sm,
                               const char *interface_id, int state);
```

### 5.3 cap：`service_cap.h`

```c
int service_cap_request(const service_registry_t *registry,
                        const char *interface_id, int min_version,
                        unsigned int rights, service_cap_handle_t *out);
int service_cap_derive(const service_cap_handle_t *parent,
                       unsigned int rights, service_cap_handle_t *out);
int service_cap_revoke(service_registry_t *registry,
                       const char *interface_id, int owner);
int service_cap_bind(const service_cap_handle_t *handle,
                     const void *ipc_ops, void *ipc_ctx,
                     oa_iface_t *out);
```

### 5.4 微内核 wire 适配：`service_server.h`、`service_wire.h`

这一层只服务微内核 service 进程；direct/unikernel 不链接、不调用。

```c
void service_server_init(service_server_t *srv, service_t *svc,
                         const service_server_hooks_t *hooks);
int service_server_dispatch(service_server_t *srv, service_msg_t *msg);
```

wire label：

| label | 值 | 方向 | 作用 |
|---|---:|---|---|
| `SERVICE_OP_REPLY` | 0 | service → caller | 传输层回复标签，不进入 dispatch |
| `SERVICE_OP_REGISTER` | 1 | provider → service | 注册 interface |
| `SERVICE_OP_CAP_REQUEST` | 2 | consumer → service | 请求 cap（LOOKUP 同值） |
| `SERVICE_OP_UNREGISTER` | 3 | provider → service | 注销 interface |
| `SERVICE_OP_LIST` | 4 | caller → service | 枚举注册表 |
| `SERVICE_OP_CAP_REVOKE` | 5 | provider → service | 撤销 interface 注册 |

## 6. 注册表语义

### 6.1 键与容量

- 唯一键：`interface_id`。
- 最多 8 条；满时返回 `-12`（`ENOMEM`）。
- 使用线性扫描，不排序，不动态扩容。
- `list` 按数组下标顺序返回已使用条目。

### 6.2 owner 规则

| 场景 | 结果 |
|---|---|
| 新 id 注册 | 占用空槽，`owner = 传入值` |
| 同 id、同 owner 再注册 | 更新 version/binding/endpoint/ops/ctx/rights/state |
| 同 id、不同 owner 注册 | `-1`（`EPERM`） |

同 owner 更新允许版本回退；版本策略由 provider 自己保证。registry 不做
“版本必须递增”的强制检查。

direct 模式下 `owner` 只是记账标签：同一地址空间内没有隔离，`owner=0`
也合法；它不能当作安全边界。IPC 模式下 owner 来自内核 endpoint 所有权，
是安全边界的一部分。

### 6.3 状态

```text
                 register
                    |
                    v
   +-----------+  RUNNING  +-----------+
   | STARTING  |           |  STOPPED  |
   +-----------+           +-----------+
         ^                       ^
         |      set_state        |
         +-----------------------+
                    |
                 FAILED
```

| 状态 | 值 | lookup 可见 | 说明 |
|---|---:|---|---|
| `STARTING` | 1 | 否 | 预留给生命周期 |
| `RUNNING` | 2 | 是 | register 成功后的默认状态 |
| `STOPPED` | 3 | 否 | 暂停提供 |
| `FAILED` | 4 | 否 | provider 故障 |

当前规则：

- `register` 总是把状态设为 `RUNNING`。
- `lookup` 只接受 `RUNNING`；查到但非 `RUNNING` 返回 `-2`。
- `list` 返回所有 `used` 条目，不按状态过滤。
- `set_state` 只做赋值，不校验状态值，也没有 wire 操作。
- 生命周期（start/stop/restart）不在 `service.v1` 范围内。

### 6.4 lookup

```text
lookup(interface_id, min_version):
  if registry/id 无效 or min_version < 0: return -22
  entry = find(interface_id)
  if entry == NULL: return -2
  if entry.state != RUNNING: return -2
  if entry.version < min_version: return -95
  return snapshot(entry)
```

要点：

- `min_version = 0` 表示不限制版本。
- 版本是整数，不解析 major/minor；兼容性由 provider 的版本声明保证。
- 不存在“多个 provider 按版本选择”的机制；同一 id 只保留最后注册的那条。

### 6.5 id 规则

规范要求：

- 长度 1..23 字节。
- 建议字符集：`[a-z0-9.-]`，以接口名 + `.v<major>` 结尾，例如
  `fs.v1`、`service.v1`、`task-factory.v1`。
- 必须 NUL 结尾。

当前实现会把超过 23 字节的 id 截断（`id_copy`）。这是已知差距，见
第 15 节；新代码不应依赖截断行为。

## 7. cap 语义

### 7.1 request

```text
service_cap_request(registry, id, min_version, rights):
  if registry/id/out 为空: return -22
  info = registry_lookup(id, min_version)
  if info 失败: return info 的错误码
  if rights == 0: rights = info.rights
  if (info.rights & rights) != rights: return -1
  out = {
    interface_id = info.interface_id,
    version = info.version,
    binding = info.binding,
    endpoint = info.endpoint,
    ops = info.ops,
    ctx = info.ctx,
    rights = rights
  }
  return 0
```

规则：

- `rights = 0` 表示申请 provider 声明的全部 rights。
- 申请值必须是 provider rights 的子集，否则 `-1`。
- handle 只是描述符；真正能否调用由 bind 和传输层决定。
- IPC provider 的 handle 仍然带 `ops/ctx` 字段（通常为空），但 wire 不会
  发送它们。

### 7.2 derive

```text
service_cap_derive(parent, rights):
  if parent/out 为空 or rights == 0: return -22
  if (parent.rights & rights) != rights: return -1
  out = *parent
  out.rights = rights
  return 0
```

- 只允许收窄，不允许扩大。
- 不重新查注册表；派生结果继承父 handle 的 binding/endpoint/version。
- 派生不会在 registry 中产生新条目。

### 7.3 revoke

```text
service_cap_revoke(registry, id, owner):
  if registry/id 为空: return -22
  info = registry_lookup(id, 0)
  if info 失败: return info 的错误码
  if info.owner != owner: return -1
  return registry_unregister(id, owner)
```

当前 `service_cap_revoke` 本身等价于“owner 注销注册”；`service_server` 的
CAP_REVOKE / UNREGISTER / STOP 路径还会调用 `revoke_grants`，回收 consumer
持有的 endpoint cap 和派生的 cap token。它仍然不会主动通知已经阻塞的
consumer；consumer 在下一次调用时通过 `EINVAL`/重连发现 cap 已失效。

### 7.4 bind

```text
service_cap_bind(handle, ipc_ops, ipc_ctx):
  if handle/out 为空: return -22
  out.id = SERVICE_CAP_ID
  out.version = handle.version
  out.kind = OA_IFACE_KIND_SERVICE
  out.binding = handle.binding
  out.rights = handle.rights

  if handle.binding == DIRECT:
      if handle.ops == NULL: return -95
      out.ops = handle.ops
      out.ctx = handle.ctx
  else if handle.binding == IPC:
      if ipc_ops == NULL: return -95
      out.ops = ipc_ops
      out.ctx = ipc_ctx != NULL ? ipc_ctx
                                 : (void *)(unsigned long)handle.endpoint
  else:
      return -95
  return 0
```

bind 是唯一区分 direct/IPC 的地方：

| binding | `out.ops` | `out.ctx` | 说明 |
|---|---|---|---|
| DIRECT | provider ops | provider ctx | 同地址空间直接调用 |
| IPC | 调用方提供的本地 stub | `ipc_ctx` 或 endpoint | 不暴露 provider ops |
| 其他 | 失败 | 失败 | `-95` |

失败时 `out` 可能已经被部分写入；调用方必须先检查返回值。后续版本可以
改成“先校验后写入”。

## 8. binding 策略

`service_init` 是 runtime → binding 的唯一映射点：

| runtime | 默认 binding | provider 必须提供 | request 返回 | bind 使用 |
|---|---|---|---|---|
| microkernel | `IPC` | endpoint + owner | endpoint/version/rights/binding | 本地 stub + endpoint |
| unikernel | `DIRECT` | ops/ctx | ops/ctx/version/rights/binding | provider ops/ctx |

规则：

1. provider 的 `binding = 0` 表示跟随 runtime 默认。
2. provider 可以显式指定 `DIRECT` 或 `IPC`，但必须满足对应字段约束。
3. consumer 不选择 binding；binding 由 provider 声明 + runtime 默认决定。
4. `service_init` 之后 registry 不再关心 runtime；后续所有操作只看 entry 的
   binding。

示例：

```c
service_t svc;
service_init(&svc, SERVICE_RUNTIME_MICROKERNEL); /* 默认 IPC */

service_provider_t p = {
    .interface_id = "fs.v1",
    .version = 1,
    .binding = 0,           /* 使用 runtime 默认 */
    .endpoint = 5,
    .rights = OA_RIGHT_READ | OA_RIGHT_WRITE,
};
service_register(&svc, owner, &p);
```

## 9. wire 协议（仅微内核）

wire 只出现在微内核 service 进程：provider/consumer 通过 IPC 发消息，
adapter 再调用 `service_*` API。direct/unikernel 模式没有 wire。

### 9.1 消息模型

wire 适配层使用 `service_msg_t`，传输层负责与 `mk_msg_t` 互转：

```text
mk_msg_t { label, words[6], from, code }
        <-- adapter 逐字段复制 -->
service_msg_t { label, words[6], from, code }
```

不是整结构体裸传，避免两端结构体布局不同。`code` 是传输层结果码，
不属于 `words`。

### 9.2 interface id 编码

id 以字节流写入 `words[first]` 起始位置：

```text
byte 0..N-1 : id 字节
byte N      : '\0'
剩余字节    : 不要求清零
```

读取端从同一个起始字节开始，读到 NUL 或容量上限为止：

- 最大容量：`(6 - first) * sizeof(unsigned long)` 字节。
- 解码缓冲区：`SERVICE_ID_MAX + 1 = 24` 字节。
- 因此 v1 实际可传的 id 长度上限是 23。

### 9.3 请求/回复布局

所有数值以 `unsigned long` 字传递；id 按上面的字节流规则。

#### REGISTER

```text
request:
  words[0] = endpoint
  words[1] = version
  words[2..5] = interface_id
reply:
  code = 0 | 负错误码
  words 不定义
```

#### UNREGISTER

```text
request:
  words[0..5] = interface_id
reply:
  code = 0 | 负错误码
  words 不定义
```

#### CAP_REQUEST（LOOKUP）

```text
request:
  words[0] = min_version
  words[1] = requested rights（0 = provider 全量）
  words[2..5] = interface_id
reply:
  words[0] = endpoint
  words[1] = version
  words[2] = rights
  words[3] = binding
  words[4] = state
  words[5] = 未使用（内容未定义）
```

#### CAP_REVOKE

```text
request:
  words[0..5] = interface_id
reply:
  code = 0 | 负错误码
  words 不定义
```

#### LIST

```text
request:
  words[0] = index
reply:
  words[0] = endpoint (16) | owner (16)
  words[1] = version (16) | binding (8) | state (8)
  words[2] = rights
  words[3..5] = interface_id
```

### 9.4 调用时序

```text
provider                service                 kernel
   |  REGISTER(ep,ver,id)  |                       |
   |---------------------->|                       |
   |                       | endpoint_owner(ep)    |
   |                       |---------------------->|
   |                       |<----------------------|
   |                       | owner == from ?       |
   |<----------------------| code                  |

consumer                service                 kernel
   | CAP_REQUEST(min,id)   |                       |
   |---------------------->|                       |
   |                       | lookup + rights       |
   |                       | grant(consumer, ep)   |
   |                       |---------------------->|
   |                       |<----------------------|
   |<----------------------| reply(ep,ver,rights,  |
   |                       |       binding,state)  |
```

### 9.5 错误语义

- `code == 0` 表示成功；负值表示失败，布局见第 12 节。
- 失败时 `words` 内容未定义，调用方不得读取。
- 对于 `CAP_REQUEST`，只有 `code == 0` 时才表示 endpoint 已 grant 给
  调用方。
- `LIST` 越界返回 `-2`，不是空条目。

## 10. 微内核 wire 适配：server dispatch（非总入口）

`service_server_dispatch` 不是 service 的总入口，只是微内核 service 进程
`recv → dispatch → reply` 循环中的消息分发器。direct/unikernel 模式直接调用
第 5 节的 `service_*` API，不经过这里。

### 10.1 dispatch 入口（仅 wire 模式）

```text
service_server_dispatch(srv, msg):
  if srv == NULL or srv->svc == NULL or msg == NULL:
      return -22
  msg->code = 0
  reap_dead(srv)        # endpoint owner 已消失的 entry 惰性回收
  switch msg->label:
    case REGISTER:     handle_register(srv, msg)
    case UNREGISTER:   handle_unregister(srv, msg)
    case CAP_REQUEST:  handle_cap_request(srv, msg)
    case CAP_REVOKE:   handle_cap_revoke(srv, msg)
    case LIST:         handle_list(srv, msg)
    default:           msg->code = -22
  return msg->code
```

dispatch 只改 `msg->code` 和 `msg->words`，不直接调用 IPC。回复由 adapter
负责。

### 10.2 REGISTER

```text
handle_register(srv, msg):
  endpoint = (int)msg->words[0]
  version  = (int)msg->words[1]
  id       = msg_get_id(msg, 2)

  if srv->hooks.endpoint_owner == NULL:
      msg->code = -95
      return
  owner = endpoint_owner(hook_ctx, endpoint)
  if owner != msg->from:
      msg->code = -1
      return

  p = {
    interface_id = id,
    version = version,
    binding = IPC,
    endpoint = endpoint,
    rights = SERVICE_RIGHTS_ALL,
  }
  msg->code = service_register(srv->svc, owner, &p)
```

安全点：provider 不能注册别人的 endpoint，因为 owner 由内核查询，并且必须
等于消息发送者。

### 10.3 UNREGISTER / CAP_REVOKE

```text
handle_unregister(srv, msg):
  id = msg_get_id(msg, 0)
  endpoint = entry_endpoint(srv, id)
  msg->code = service_registry_unregister(&srv->svc->registry,
                                            id, (int)msg->from)
  if msg->code == 0 and endpoint > 0:
      revoke_grants(srv, endpoint)

handle_cap_revoke(srv, msg):
  id = msg_get_id(msg, 0)
  endpoint = entry_endpoint(srv, id)
  msg->code = service_cap_revoke(&srv->svc->registry,
                                   id, (int)msg->from)
  if msg->code == 0 and endpoint > 0:
      revoke_grants(srv, endpoint)
```

两者都用 `msg->from` 作为调用方 owner，不接受 wire 里自报的 owner。

### 10.4 CAP_REQUEST

```text
handle_cap_request(srv, msg):
  min_version = (int)msg->words[0]
  rights = (unsigned int)msg->words[1]
  id = msg_get_id(msg, 2)

  msg->code = service_cap_request(&srv->svc->registry, id,
                                    min_version, rights, &cap)
  if msg->code < 0:
      return

  if srv->hooks.authorize &&
      srv->hooks.authorize(hook_ctx, (int)msg->from, interface_id,
                           cap.rights) < 0:
      msg->code = -1
      return

  if cap.binding == IPC:
      if srv->hooks.grant == NULL:
          msg->code = -95
          return
      token = grant(hook_ctx, (int)msg->from, cap.endpoint, cap.rights)
      if token <= 0:
          msg->code = token < 0 ? token : -1
          return
      if record_grant(srv, (int)msg->from, cap.endpoint, cap.rights) < 0:
          if srv->hooks.revoke:
              revoke(hook_ctx, (int)msg->from, cap.endpoint, cap.rights)
          msg->code = -12
          return
      msg->words[5] = token

  msg->words[0] = cap.endpoint
  msg->words[1] = cap.version
  msg->words[2] = cap.rights
  msg->words[3] = cap.binding
  msg->words[4] = SERVICE_STATE_RUNNING
```

注意：

- `rights = 0` 表示申请 provider 全量 rights。
- 只有 IPC binding 需要 grant；direct binding 不在 wire 场景使用。
- `msg->words[5]` 是内核分配的 cap token，`cap_handle.cap` 保存该值。
- `ops/ctx` 永远不会写入 reply。

### 10.5 LIST

```text
handle_list(srv, msg):
  index = (int)msg->words[0]
  msg->code = service_registry_list(&srv->svc->registry, index, &info)
  if msg->code < 0:
      return
  msg->words[0] = (endpoint & 0xffff) | (owner << 16)
  msg->words[1] = (version & 0xffff) | (binding << 16) | (state << 24)
  msg->words[2] = rights
  msg_put_id(msg, 3, info.interface_id)
```

reply 现在同时带 endpoint/version/rights/owner/binding/state 和 id；id 使用 words[3..5] 的 24 字节。

## 11. 用户态 adapter：`system/service`

adapter 不属于 `runtime/service-core`，而是独立的 `service` 用户态组件。它只
负责进程入口、消息转换和 mk 调用。

```text
main:
  service_init(&svc, SERVICE_RUNTIME_MICROKERNEL)
  hooks = {
    endpoint_owner = mk_endpoint_owner_hook,
    grant = mk_grant_hook,
    ctx = 0,
  }
  service_server_init(&server, &svc, &hooks)

  loop:
    msg = mk_ipc_recv(MK_EP_SERVICE)
    if recv 失败: break

    smsg.label = msg.label
    smsg.from  = msg.from
    smsg.code  = 0
    smsg.words = msg.words

    service_server_dispatch(&server, &smsg)

    msg.code  = smsg.code
    msg.words = smsg.words
    msg.label = MK_OP_REPLY
    mk_ipc_reply(&msg)
```

hook 实现：

```text
mk_endpoint_owner_hook(ctx, endpoint):
  return mk_endpoint_owner(endpoint)

mk_grant_hook(ctx, consumer, endpoint, rights):
  token = mk_cap_grant(consumer, endpoint, rights)
  return (int)token
```

`runtime/service-core` 库本身不包含任何 `mk_ipc_*` 调用；这些只出现在
`components/system/service/src/main.c`。

## 12. 错误码

| 值 | 名称 | 触发场景 |
|---:|---|---|
| 0 | OK | 成功 |
| -1 | `EPERM` | owner 不匹配；rights 不足；derive 扩大权限 |
| -2 | `ENOENT` | id 不存在；条目非 RUNNING；list 越界 |
| -12 | `ENOMEM` | 注册表已满 |
| -22 | `EINVAL` | 空指针；空 id；version ≤ 0；binding 非法；参数越界 |
| -95 | `EOPNOTSUPP` | 版本低于要求；binding 不支持；缺少 hook；bind 缺 ops/stub |

错误码是负的 errno 风格值。wire 的 `code` 直接携带这些值。

## 13. 并发、内存与安全

### 13.1 并发

- registry/cap API **不是线程安全的**。
- 微内核场景由单个 service 进程串行处理消息，天然串行化。
- unikernel 场景要求调用方在单线程或外部锁保护下使用。
- 当前没有 spinlock/mutex；后续如果支持多线程调用，需要新增锁 hook 或
  外部同步约定。

### 13.2 内存

- 无堆分配、无动态扩容。
- `service_t` 可静态分配；registry 内嵌 8 条记录。
- `interface_id` 复制到 entry 内部缓冲；`ops/ctx` 是借用指针，provider 必须
  保证在注册期间有效。
- `service_info_t` / `service_cap_handle_t` 按值拷贝，调用方拥有副本。
- wire 消息固定 6 字，无变长 payload。

### 13.3 安全边界

| 模式 | 边界 | 依赖 |
|---|---|---|
| IPC | 跨进程 | 内核 endpoint ownership + grant |
| DIRECT | 无隔离 | 同一地址空间，调用方受信任 |

- 微内核 wire 路径的 IPC 注册必须通过 `endpoint_owner` 校验，防止冒领
  endpoint；直接用 API 注册时 owner 由调用方保证。
- rights 检查发生在 registry 层；它限制通过 service 拿到的 handle，不等于
  内核强制的权限位。
- 已经 bind 的 iface 是本地函数指针；service 无法远程收回。
- `service_cap_handle_t` 含 direct ops/ctx，禁止跨地址空间传递。

## 14. 不变量

1. 一个 `interface_id` 最多对应一条 registry entry。
2. 已存在 entry 的 owner 不会被不同 owner 覆盖。
3. 注册成功的 entry 满足 `version > 0`。
4. IPC entry 的 `endpoint > 0`；DIRECT entry 的 `ops != NULL`。
5. `lookup` 成功时 `version >= min_version` 且 `state == RUNNING`。
6. `request` 返回的 rights 是 provider rights 的子集。
7. `derive` 只能收窄 rights。
8. IPC wire reply 不包含 provider `ops/ctx`。
9. registry/cap/server 核心不调用 IPC。
10. `service_init` 是 runtime → 默认 binding 的唯一映射点。
11. 所有对外可见的 id 都以 NUL 结尾，长度不超过 23。
12. 失败路径不新增 registry entry；注册失败不改变已存在 entry。
13. `service_server_dispatch` 只属于微内核 wire adapter，不是 service 的
    通用入口；direct/unikernel 直接调用 `service_*` API。

## 15. 当前实现差距

| # | 差距 | 影响 | 建议 |
|---:|---|---|---|
| 1 | 生命周期只有状态字段 | 无法 start/stop/restart | 独立 lifecycle ABI，不放注册表 |
| 2 | 无并发保护 | 多线程调用会破坏 registry | 约定串行或增加锁 |
| 3 | 固定 8 条、线性扫描 | 规模受限 | 需要时增加动态表或哈希 |
| 4 | 不支持同一 id 多版本共存 | 无法灰度/回滚 | 版本化 provider 表 |
| 5 | 无持久化 | service 重启后注册丢失 | 由 init/编排层重新注册 |
| 6 | direct backend vfs 只有 weak hook | unikernel 未链接 vfs 时仍返回 `-ENOSYS` | 给 unikernel 增加 vfs 组件 |

已修复：超长 id 拒绝、`revoke` 支持非 RUNNING 条目、`bind` 失败不写半成品、
`set_state` 校验状态值、wire `CAP_REQUEST` 支持 rights、`oa_service_open` 使用 `service_cap_bind`、
CAP_REQUEST 先过 `authorize`、
`reap_dead` 按 endpoint owner 惰性清理已退出 provider、unregister/revoke 回收已 grant 的 endpoint 和 cap token、
`LIST` 返回 binding/rights/owner/state；`mk-service` 目前按任务名允许 `init` / `shell` 请求。

## 16. 最小测试矩阵

| 用例 | 期望 |
|---|---|
| 注册 `fs.v1` / version 1 | `0`，lookup 可见 |
| 同 owner 重复注册并升版本 | `0`，lookup 返回新版本 |
| 不同 owner 覆盖同 id | `-1` |
| 注册表填满 8 条后再注册 | `-12` |
| `version = 0` | `-22` |
| IPC 注册 `endpoint = 0` | `-22` |
| DIRECT 注册 `ops = NULL` | `-22` |
| 未注册 id 做 lookup | `-2` |
| `min_version` 高于 provider 版本 | `-95` |
| `set_state(STOPPED)` 后 lookup | `-2` |
| `request` 申请全量 rights | `0`，rights 等于 provider |
| `request` 申请超出 rights | `-1` |
| `derive` 收窄 rights | `0`，IPC 分配独立子 token |
| `derive` 扩大 rights | `-1` |
| 非 owner 调用 `unregister` | `-1` |
| 非 owner 调用 `revoke` | `-1` |
| DIRECT bind 缺 ops | `-95` |
| IPC bind 缺 stub | `-95` |
| IPC bind 不传 `ipc_ctx` | `ctx == endpoint` |
| wire REGISTER 冒用他人 endpoint | `-1` |
| wire LIST 越界 | `-2` |
| wire LIST 返回元数据 | rights/owner/binding/state 可读 |
| 未知 wire label | `-22` |
| provider 退出后再次 dispatch | entry 被 `reap_dead` 回收 |
| unregister/revoke 后 | 已 grant 的 consumer cap 和派生 token 被 `revoke` 回收 |
| 成功 CAP_REQUEST 后 endpoint 已 grant | grant hook 调用一次，reply 携带 token |
| 撤销子 token 后 | 子 token 调用 `EINVAL`，父 token 仍可用 |
| wire reply 不含 ops/ctx | 只含 endpoint/version/rights/binding/state/token |
| direct 模式调用 | 不进入 `service_server_dispatch` |

## 17. 设计决策

### 为什么 binding 由 runtime 决定？

provider 不应该知道调用方在哪个地址空间。provider 只声明“我有 endpoint”
或“我有 ops/ctx”；runtime 把它映射成默认 binding，consumer 不参与选择。
这样同一套注册表代码可以同时服务微内核和 unikernel。

### 为什么 cap handle 和 iface 分开？

handle 是 wire-safe 的控制平面描述符；iface 是本地函数指针集合。分开后
可以保证跨进程路径只传 endpoint，不会把 provider 的 `ops` 泄露出去。

### 为什么 service 不转发数据？

如果所有调用都经过 service，service 会成为中心瓶颈，也破坏 direct binding
的零拷贝优势。service 只做控制平面；数据路径由 consumer 直接调用 iface。

### 为什么 owner 在注册时校验？

微内核里 endpoint 是全局资源。如果允许任意进程注册任意 endpoint，就能
劫持其他服务的接口。`endpoint_owner(endpoint) == msg.from` 把注册权限绑定
到内核的 endpoint 所有权。

### 为什么 rights 存在 provider 一侧？

provider 最清楚自己支持哪些操作。registry 保存 provider 声明的最大 rights，
request 只能申请子集，derive 只能继续收窄，形成单向的能力衰减链。

## 18. 后续方向

```text
cap-broker.v1
service lifecycle: start / stop / restart
owner 退出清理
revoke 传播到已绑定 iface
endpoint 回收与重新授权
多版本 provider / 灰度
结构化 wire（替代 6 字位置编码）
并发保护（锁 hook 或单线程约定）
```

这些都不应硬编码进当前的 registry/cap 核心；core 保持控制平面最小语义。

## 19. 服务生命周期（v0.1）

`service.v1` 现在提供：

- `service_stop(interface_id)`：调用 runtime 的 `task_kill` 终止 provider，回收 endpoint，撤销已发放的 grants，并移除注册项。
- `service_start(interface_id)`：通过 `task-factory.v1` 启动同名嵌入式镜像；provider 启动后自行注册。
- `service_restart(interface_id)`：stop + start，返回新 PID。
- `service_check`：shell 通过 `service_lookup` 判断 provider 是否仍在 RUNNING。

owner 退出清理在 `ipc_release(pid)` 中完成：清空该 PID 拥有的 endpoint，唤醒仍在等待 reply 的 caller（返回 `OA_IPC_EPIPE`），并回收 cap 表和该 PID 的 token 节点。service registry 的 `reap_dead` 在每次 dispatch 时对比 endpoint owner，发现死亡 provider 后注销并撤销 grants。

当前限制：

- `task_kill` 支持 blocked/stopped、排队 runnable 和正在其他 CPU 执行的 provider；远端任务会收到 kill-pending + IPI，在下一次 trap 退出并回收 aspace。
- 停止服务时客户端缓存的 iface 会被撤销；VFS stub 已支持 EPIPE/EINVAL 后自动重新 lookup，其他服务 stub 尚未通用化。
- 客户端异常退出时 VFS 通过已知客户端列表和 `mk_task_info` 做惰性清扫，回收 fd；还没有内核 exit notification 推送。
- 重启镜像来自内核嵌入表，不是从文件系统加载。

## 20. Rights enforcement（v0.1）

- `ipc_grant(pid, endpoint)` 保留启动期的基础 endpoint cap；`ipc_grant_rights(pid, endpoint, rights)` 为服务发放带 rights 的 cap token 节点，并返回 token。
- `ipc_call` 优先使用 `msg.reserved` 中的 token：内核按 `pid + endpoint + token` 查找节点，把节点 rights 写入 `msg.rights`；`reserved == 0` 时回退到基础 endpoint cap。服务端据此做操作级校验。
- `fs.v1` 定义 `FS_RIGHT_READ/WRITE/META`：open/read/stat/readdir 需要 READ，write 需要 WRITE，mkdir/unlink 需要 META；`rofs` 只申请 READ 后 mkdir 被拒绝。
- `service_cap_derive` 对 IPC handle 调用 `mk_cap_derive`，内核分配独立子 token 并记录 parent；direct handle 仍在本地收窄。
- `ipc_revoke_token` 撤销单个 token 并递归撤销其子 token，parent 不受影响；`ipc_revoke`/`ipc_revoke_endpoint` 标记对应 consumer 或 endpoint 的全部 token，派生 token 一起失效。
- `rofs` 自动验证：只读 cap 拒绝 mkdir、扩大 rights 的 derive 被拒绝、只读子 token 拒绝 mkdir、父 token 允许 mkdir、单 token 撤销后子 token 失效而父 token 继续可用。
- rights 写入 `oa_ipc_msg_t`/`mk_msg_t` 的 `rights` 字段，`ipc.v1` 契约同步。

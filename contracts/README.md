# contracts/

机器可读的 YAML Schema。所有 `component.yml`、`family.yml`、`system.yml`、接口、verify 结果、Hub 条目都以这里为准。

| 文件 | 约束对象 |
|---|---|
| `component.schema.yml` | 组件：role、provides/requires、language、targets、implementations、可选 teaching |
| `toolchain.schema.yml` | 工具链预设：language、build、ui |
| `family.schema.yml` | OS 实现：abi、boot、targets、interfaces、toolchains、build |
| `interface.schema.yml` | 组件接口标准：types、methods、invariants、conformance |
| `binding.schema.yml` | 接口的 binding 规范：interface、binding 类型、language/toolchain、operations、policy |
| `system.schema.yml` | 具体系统：family、target、components、services、apps、policy |
| `verify.schema.yml` | 验证结果：suites、metrics、evidence、concepts |
| `hub.schema.yml` | OSHub 注册表条目（v0.5） |

## 接线模型

接口 ABI 固定为本地函数调用；部署方式由 binding/delivery 描述。详见
`docs/adr/0001-function-call-bindings.md` 与 `docs/system/BINDING.md`。

```yaml
compatibility:
  abi: function-call
  languages: [c]
```

family 默认值：

```yaml
build:
  binding: ipc       # direct / syscall / ipc / message-passing / rpc / vm / wasm-import
  delivery: service  # library / service / module / process
```

system 可按组件覆盖：

```yaml
bindings:
  vfs: ipc
  libc:
    binding: direct
    delivery: library
```

component 声明实现支持哪些 binding：

```yaml
implementations:
  default:
    source: src/vfs.c
    bindings: [direct, ipc]
```

IPC/RPC 的消息布局属于 binding/wire protocol，写在对应接口的
`system/shared/bindings/<interface-base>.<binding>.yml`（例如
`block.ipc.yml`、`fs.ipc.yml`），不写进 `block.v1` / `fs.v1` 的
Interface 函数 ABI。

Interface 与 Binding 约定：

- Interface YAML 是唯一公共标准；具体实现（如 `virtio-blk`）只遵守
  Interface 标准并在 component manifest 声明 `provides` / `requires`。
- Binding YAML 必须引用已存在的 Interface id，文件名/id 遵守
  `<interface-base>.<binding>[.<variant>]` 约定，并由通用语言后端生成
  对应类型的 binding 调用实现；不按设备类维护独立 Python 生成器。
- Component manifest 不写 binding/代码生成专属字段（如 ops 符号名）。
- `osa validate` 与 `osa run --all` 会校验接口、binding 规范及其引用关系；
  `osa verify-interface <interface-id>` 会进一步校验实现源码中的函数定义
  与接口标准签名一致；详见 `docs/system/BINDING.md`。

规则：

- 严格模式：未知字段报错，防止拼写错误静默通过。
- 一个文件一个对象；不支持多文档。
- Schema 用 YAML 写，加载时转 JSON 给校验器。
- 破坏性变更升 `apiVersion`；`osa/v0` 阶段允许调整，但要写进 CHANGELOG。

```bash
osa validate component.yml
osa validate system.yml
```

# contracts/

机器可读的 YAML Schema。所有 `component.yml`、`family.yml`、`system.yml`、接口、verify 结果、Hub 条目都以这里为准。

| 文件 | 约束对象 |
|---|---|
| `component.schema.yml` | 组件：provides/requires、language、targets、implementations、可选 teaching |
| `toolchain.schema.yml` | 工具链预设：language、build、ui |
| `family.schema.yml` | OS 实现：abi、boot、targets、interfaces、toolchains、build |
| `boot.schema.yml` | 引导形式：architectures、entry、firmware、artifacts |
| `interface.schema.yml` | 组件接口：types、methods、invariants、conformance |
| `system.schema.yml` | 具体系统：family、target、components、services、apps、policy |
| `verify.schema.yml` | 验证结果：suites、metrics、evidence、concepts |
| `hub.schema.yml` | OSHub 注册表条目（v0.5） |

规则：

- 严格模式：未知字段报错，防止拼写错误静默通过。
- 一个文件一个对象；不支持多文档。
- Schema 用 YAML 写，加载时转 JSON 给校验器。
- 破坏性变更升 `apiVersion`；`osa/v0` 阶段允许调整，但要写进 CHANGELOG。

```bash
osa validate component.yml
osa validate system.yml
```

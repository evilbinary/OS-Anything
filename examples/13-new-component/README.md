# 13 · 新组件：接口、实现、host test

## 1. 这个例子证明什么

一个组件由 `component.yml`、接口 ABI、实现源码和 host test 组成；`osa validate` 检查契约，`osa test` 编译并运行测试，系统 profile 通过 `provides/requires` 组合组件。

## 2. 前置条件

- 已完成 [02-first-seed](../02-first-seed/README.md)
- 已选好一个接口（建议从 `sched.v1` 或 `timer.v1` 这类小接口开始）

## 3. 一条复现命令

> 状态：示例组件待补。下面是最小步骤，最终会落到 `examples/13-new-component/hello-service/`。

```bash
# 1. 以现有组件为模板
cp -r components/core/sched out/examples/13-new-component

# 2. 改 component.yml：id、description、provides、tests
# 3. 实现 src/*.c，保持接口签名
# 4. 声明 host test
osa validate out/examples/13-new-component/component.yml
osa test --component <new-id>
```

## 4. 预期输出

- `osa validate`：`valid Component`
- `osa test`：新增的 `*-unit` suite 通过
- 系统 profile 引用新组件后，`osa plan` 能解析 `provides/requires`

## 5. 对应 ABI / 组件 / binding

- 组件：新 `component.yml`
- ABI：复用一个已存在的 `.v1` 接口，或新增接口 YAML
- binding：先 `direct`，后续可加 `ipc`
- 测试：`tests:` + `source` + `sources` + `include`

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `unsupported field` | 对照 `contracts/component.schema.yml` |
| `interface not defined` | 接口是否在 `system/shared/abi/` |
| host test 链接失败 | `sources` / `include` 是否完整 |
| 系统里有两个 provider | 同一个接口只能有一个 provider |

参考：`system/shared/abi/README.md`、[14-binding-generator](../14-binding-generator/README.md)。

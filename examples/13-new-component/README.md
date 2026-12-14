# 13 · 新组件：接口、实现、host test

## 1. 这个例子证明什么

一个组件由 `component.yml`、接口 ABI、实现源码和 host test 组成；`osa validate` 检查契约，`osa test` 编译并运行测试，系统 profile 通过 `provides/requires` 组合组件。

## 2. 前置条件

- 已完成 [02-first-seed](../02-first-seed/README.md)
- 已选好一个接口（建议从 `sched.v1` 或 `timer.v1` 这类小接口开始）

## 3. 一条复现命令

示例组件在 `components/services/hello-service/`，提供 `hello.v1`：

```bash
osa validate components/services/hello-service/component.yml
osa validate system/shared/abi/hello.v1.yml
osa test --component hello-service
osa interfaces | grep hello
osa seeds | grep hello-service
```

作为 seed 走完整闭环：

```bash
osa init hello-service --dir out/examples/13-hello-seed --force
osa build --dir out/examples/13-hello-seed
osa run --dir out/examples/13-hello-seed
osa verify --dir out/examples/13-hello-seed
```

## 4. 预期输出

```text
valid Component: components/services/hello-service/component.yml
valid Interface: system/shared/abi/hello.v1.yml
hello-service/hello-unit  ok
hello.v1
hello-service  c      native,aarch64-none-elf  组件契约
```

seed 闭环：

```text
build: built hello-service -> .../hello-service.exe
run:   tasks=1 completed=1
verify: 1/1 suites passed
```

host test 会覆盖正常写入、缓冲区截断和 `OA_EINVAL`。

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

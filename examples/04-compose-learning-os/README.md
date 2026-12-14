# 04 · 单组件组合：learning-os

## 1. 这个例子证明什么

`osa` 能把两个独立组件（`sched` 和 `paging`）按 family 契约组合成一个可运行、可验证的系统，而组件源码不需要知道系统长什么样。

## 2. 前置条件

- 已完成 [02-first-seed](../02-first-seed/README.md)
- native 工具链可用

## 3. 一条复现命令

```bash
osa plan profiles/learning-os/system.yml
osa compose profiles/learning-os/system.yml --build
osa run-system out/learning-os/0.1.0/host/sim
osa verify-system out/learning-os/0.1.0/host/sim
```

## 4. 预期输出

- `plan`：family `sim`、组件 `sched + paging`、接口 `sched.v1 + vm.paging.v1`
- `compose --build`：生成 `out/learning-os/0.1.0/host/sim/`
- `run-system`：sched 与 paging 的指标行
- `verify-system`：2/2 组件，8/8 suites

## 5. 对应 ABI / 组件 / binding

- 组件：`sched`、`paging`
- ABI：`sched.v1`、`vm.paging.v1`
- binding：`direct` + `library`
- family：`sim`

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `OA_CONFLICT` | 同一接口是否被两个组件提供 |
| 找不到 system | 路径应为 `profiles/learning-os/system.yml` |
| verify 失败 | 先 `osa run-system` 看指标 |

下一步：[05-compare-c-rust](../05-compare-c-rust/README.md)。

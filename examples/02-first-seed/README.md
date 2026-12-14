# 02 · 第一个组件：sched 种子

## 1. 这个例子证明什么

把一个可教学组件从生成、构建、运行、验证到提示，完整走一遍。后续所有组件开发都复用这套闭环。

## 2. 前置条件

- 已完成 [01-hello-osa](../01-hello-osa/README.md)
- native 工具链可用

## 3. 一条复现命令

```bash
osa init sched --dir out/examples/02-first-seed
osa build --dir out/examples/02-first-seed
osa run --dir out/examples/02-first-seed
osa verify --dir out/examples/02-first-seed
osa tutor out/examples/02-first-seed --component sched
```

重复生成时加 `--force`：

```bash
osa init sched --dir out/examples/02-first-seed --force
```

## 4. 预期输出

- `build`：生成 sched 的 native 产物
- `run`：输出 `{"component":"sched",...}` 指标行
- `verify`：suite 全部通过
- `tutor`：给出当前实现与预算的对比

## 5. 对应 ABI / 组件 / binding

- 组件：`components/core/sched`
- ABI：`sched.v1`
- binding：`direct`

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `target directory is not empty` | 加 `--force` 或换目录 |
| 编译失败 | `osa doctor` 检查 C 工具链 |
| verify 失败 | 先看 `osa run` 的指标，再看 `tutor --level 2` |

下一步：[03-agent-loop](../03-agent-loop/README.md)。

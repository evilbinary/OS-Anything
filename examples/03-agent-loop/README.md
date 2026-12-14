# 03 · Agent 闭环：status → hint → verify

## 1. 这个例子证明什么

Agent 不需要“猜下一步”：它可以从 `status`、`hint`、`explain`、`tutor` 读取结构化状态，完成一次修改、构建和验证。

## 2. 前置条件

- 已完成 [02-first-seed](../02-first-seed/README.md)
- 有一个 seed 工作目录

## 3. 一条复现命令

```bash
osa init sched --dir out/examples/03-agent-loop --force

osa status --dir out/examples/03-agent-loop
osa hint --dir out/examples/03-agent-loop --level 1
osa explain --dir out/examples/03-agent-loop
osa tutor out/examples/03-agent-loop --component sched

osa build --dir out/examples/03-agent-loop
osa run --dir out/examples/03-agent-loop
osa verify --dir out/examples/03-agent-loop
```

## 4. 预期输出

- `status`：当前 seed、目标、验证状态
- `hint`：下一步建议；`--level 2/3` 会给出更具体的提示
- `explain`：当前实现的解释
- `tutor`：指标、预算、baseline 对比
- `verify`：全部 suite 通过

## 5. 对应 ABI / 组件 / binding

- 组件：`sched`
- ABI：`sched.v1`
- 工具链：native
- 这是工作流示例，不新增 ABI

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `status` 为空 | 目录是否是 `osa init` 生成的 seed |
| hint 不具体 | 提高 `--level`，或先 `osa tutor` |
| 修改后 run 失败 | 先 `osa build`，再看 stderr |

下一步：[04-compose-learning-os](../04-compose-learning-os/README.md)。

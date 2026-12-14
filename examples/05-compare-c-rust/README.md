# 05 · 同一接口的 C / Rust 实现对比

## 1. 这个例子证明什么

` sched.v1` 和 `vm.paging.v1` 是函数调用 ABI，C 与 Rust 实现可以互换；`osa compare` 用同一 workload 和 seed 对比指标，验证实现差异而不是 workload 差异。

## 2. 前置条件

- 已完成 [04-compose-learning-os](../04-compose-learning-os/README.md)
- Rust 工具链可用

## 3. 一条复现命令

```bash
osa compose profiles/learning-os/system.yml --build
osa compose profiles/learning-os-rust/system.yml --build

osa compare \
  out/learning-os/0.1.0/host/sim \
  out/learning-os-rust/0.1.0/host/sim \
  --component sched --workload bursty --seed 1

osa compare \
  out/learning-os/0.1.0/host/sim \
  out/learning-os-rust/0.1.0/host/sim \
  --component paging --workload hot-cold --seed 1
```

## 4. 预期输出

- 两份系统都构建成功
- `compare` 输出 sched/paging 指标 delta
- C 与 Rust 使用同一算法时，delta 为 0；baseline 对比会显示 `max_wait 32 → 7` 之类的改进

## 5. 对应 ABI / 组件 / binding

- 组件：`sched` / `sched-rust`、`paging` / `paging-rust`
- ABI：`sched.v1`、`vm.paging.v1`
- binding：`direct`
- 语言/toolchain：C native vs Rust

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| Rust 构建失败 | `osa doctor` 检查 cargo/rustc |
| delta 非 0 | 确认 `--seed`、`--workload` 相同 |
| 找不到 out 路径 | 先 `osa status` 或看 compose 输出目录 |

下一步：[06-basic-os](../06-basic-os/README.md)。

# sched-rust

同一个 `sched.v1` 接口的 Rust 实现。

- `language: rust`
- `toolchains: [rust]`
- `targets: [host]`
- baseline：`src/sched.rs`（FIFO）
- default：`solutions/round_robin.rs`（轮转）

## 构建

```bash
cargo build --release
./target/release/sched-rust --workload bursty --seed 1 --json
```

## 教学

`component.yml` 的 `teaching` 段与 C 版 `sched` 相同：
`two-tasks` / `bursty` / `mixed` 三个工作负载，baseline 1/4，轮转 4/4。

## 与 C 版的关系

- 同一个接口：`sched.v1`。
- 不同的实现与工具链：Rust + Cargo + Slint（UI 未用）。
- 可以被 profile 选中，替代 C 版 `sched`；接口不变。

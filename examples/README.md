# examples/

端到端示例与可复现实验。每个示例都从仓库根目录执行，尽量做到一条命令复现，并在 README 里给出预期输出。

## 学习路径

### 入门

| # | 示例 | 演示什么 | 状态 |
|---|---|---|---|
| 01 | [hello-osa](01-hello-osa/README.md) | `doctor/status/interfaces/seeds`，先把仓库跑起来 | 文档 |
| 02 | [first-seed](02-first-seed/README.md) | `osa init sched → build → run → verify → tutor` | 文档 |
| 03 | [agent-loop](03-agent-loop/README.md) | Agent 从 `status`、`hint` 到 `verify` 的闭环 | 文档 |

### 单组件组合

| # | 示例 | 演示什么 | 状态 |
|---|---|---|---|
| 04 | [compose-learning-os](04-compose-learning-os/README.md) | `sched + paging → learning-os` | 文档 |
| 05 | [compare-c-rust](05-compare-c-rust/README.md) | 同一个 `sched.v1` 的 C / Rust 实现对比 | 文档 |
| 06 | [basic-os](06-basic-os/README.md) | 用 `components/kernel/kernel` 拼一个最小 OS | 已实现 |

### 产品与平台

| # | 示例 | 演示什么 | 状态 |
|---|---|---|---|
| 07 | [product-to-os](07-product-to-os/README.md) | 产品名 → 可运行 profile：LX04 实例 | 已实现 |
| 08 | [dts-to-os](08-dts-to-os/README.md) | `.dts/.dtb` → platform：RK3568 Z96A 实例 | 已实现 |

### 规划案例

| # | 示例 | 演示什么 | 状态 |
|---|---|---|---|
| 16 | [aios-architecture](16-aios-architecture/README.md) | AIOS 架构图 → AIOS Kernel/profile 计划：分层映射、Agent/AI 组件缺口与 P0–P4 路线 | 规划 |

### 各种内核开发

| # | 示例 | 演示什么 | 状态 |
|---|---|---|---|
| 09 | [kernel-posix](09-kernel-posix/README.md) | POSIX/宏内核：进程、syscall、VFS、ext2/fat | 文档 |
| 10 | [microkernel](10-microkernel/README.md) | EL0 任务、IPC、服务生命周期、shell | 文档 |
| 11 | [unikernel](11-unikernel/README.md) | 单地址空间 + direct `fs.v1` | 文档 |
| 12 | [smp](12-smp/README.md) | 从核启动、IPI、timer、BKL | 文档 |

### 组件开发

| # | 示例 | 演示什么 | 状态 |
|---|---|---|---|
| 13 | [new-component](13-new-component/README.md) | 从零写组件 + 接口 + host test | 已实现 |
| 14 | [binding-generator](14-binding-generator/README.md) | B′：YAML 生成 dispatch / codec / client | 文档 |
| 15 | [service-capability](15-service-capability/README.md) | cap rights、grant/revoke、服务停止/重启 | 文档 |

## 复现约定

- 命令默认在仓库根目录执行。
- 产物统一放在 `out/examples/` 或各 profile 的 `out/<system>/...`，不污染源码树。
- 每个示例 README 固定六段：

```text
1. 这个例子证明什么
2. 前置条件
3. 一条复现命令
4. 预期输出
5. 对应 ABI / 组件 / binding
6. 常见失败与延伸阅读
```

- 平台相关命令标注 Windows 与 Linux/macOS 的差异。
- 断言数量以 `docs/STATUS.md` 和 profile 的 `verify.expect` 为准；计数变化时同步更新示例。

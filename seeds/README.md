# seeds/

最小可运行教学单元。每个 seed 是一个完整的小项目：

```
seeds/<id>/
├─ seed.yml            # 契约：provides/requires、language、toolchains、blank、difficulty、verify
├─ src/                # 骨架代码；大部分已实现
├─ build/              # yymake / make 等构建配置
├─ ui/                 # yui / lvgl 等界面入口（可选）
├─ tests/              # 单元/属性/基准/契约测试
├─ guides/             # 渐进式提示（可选）
└─ README.md           # 学习目标、前置知识、提示
```

## 工具链

seed 声明 `language` 和 `toolchains`；构建/UI 的差异放 `build/`、`ui/`，核心 `src/` 不复制。

| preset | 语言 | 构建 | UI |
|---|---|---|---|
| `native`（默认） | C11 | yymake | YUI |
| `mainstream` | C11 | GNU Make | LVGL |
| `rust` | Rust | Cargo | Slint |

不是所有 seed 都支持所有 preset；`osa init` 会检查并在不支持时明确拒绝。

## 一个好 seed 的标准

1. **能跑**：`osa run` 第一次就有输出，不是编译错误。
2. **有基线**：自带一个“能跑但不对”的实现（如 FIFO），有指标可对比。
3. **空白是决策**：不是补分号，而是选策略/改结构。
4. **可验证**：`osa verify` 给测试、指标、证据，不只 pass/fail。
5. **可组合**：声明 `provides/requires`，能被多个 profile 使用。
6. **可教学**：概念、先修、常见误解写清楚。

## v0.1

| seed | provides | 状态 |
|---|---|---|
| `_base` | boot/serial/timer/test harness | 基础，不是教学 seed |
| `sched` | `sched.v1` | 第一个 |
| `paging` | `vm.paging.v1` | 第二个 |

先做一个，做到 4 个难度、完整 hint、完整 verify 报告，再做下一个。

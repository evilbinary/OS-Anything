# examples/

端到端示例与可复现实验。

已实现：

| 示例 | 演示什么 |
|---|---|
| [06-product-to-os](06-product-to-os/README.md) | 从一句“生成 XX 产品系统”到可运行 profile：LX04 实例，含硬件映射、QEMU 替身平台、产品 demo、18 条断言和交互运行 |
| [07-dts-to-os](07-dts-to-os/README.md) | 从 `.dts` / `.dtb` 提取板级硬件并生成 design platform：RK3568 Z96A 实例，含 `osa dts`、最小真机 bring-up（UART + GICv3 + timer）、U-Boot 加载和 YiYiYa 组件缺口表 |

计划：

| 示例 | 演示什么 |
|---|---|
| `01-first-seed` | `osa init sched → build → run → verify` |
| `02-paging` | 用指标改进页面置换 |
| `03-compose` | `sched + paging → learning-os` |
| `04-compare` | sim vs microkernel 的同 workload 对比 |
| `05-agent` | 一个 Agent 从 status 到 verify 的完整循环 |

每个示例都要能一条命令复现，并带预期输出。

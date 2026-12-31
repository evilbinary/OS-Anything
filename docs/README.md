# docs/

| 文件 | 内容 |
|---|---|
| `ARCHITECTURE.md` | 总体架构：contract / family / seed / profile / harness |
| `BOARD_BRINGUP.md` | 通用板级开发文档：从 USB 接入、硬件识别、驱动拆解/实现到应用与发布 |
| `FLOW.md` | 端到端流程：从用户意图到镜像、验证、教学 |
| `STATUS.md` | 当前实现状态、已验证链路、音频/minimp3、Hub 与已知限制（2026-12-30 同步） |
| `RELATED.md` | 同类项目对照 |
| `CONTEXT.md` | `context.v1`：执行上下文/切换接口设计 |
| `system/KERNEL.md` | microkernel family 的内核设计 |
| `system/HARDWARE.md` | microkernel family 的硬件适配 |
| `system/PROTOCOL.md` | in-OS Agent 协议（oa/0） |
| `system/VFS.md` | 微内核 `fs.v1` 与 IPC binding 的当前实现 |
| `system/RUNTIME.md` | runtime.v1、runtime iface、binding 和不同内核形态的适配设计 |
| `system/ASSEMBLY.md` | 通用组件装配与运行形态：domain / instance / link、binding 推导、profile 配置与 harness 规划 |
| `system/COMPOSITION.md` | 组件启动、cap 获取、direct/ipc/syscall 调用时序 |
| `system/SERVICE.md` | service 详细设计：注册表、cap/bind、wire、server dispatch 与实现伪代码 |
| `system/LIBUSER.md` | libuser 统一设计：core、backend、service consumer、crt0 与 microkernel/unikernel 构建选择 |
| `system/IDENTITY.md` | Identity / Policy / Audit 最小设计：账号登录、统一 authz 策略、审计日志、进程 uid 与微内核 cap 边界 |
| `system/DEVELOP.md` | service 组件与 system 组件开发指南：manifest、依赖自动解析、profile、磁盘与验证 |
| `adr/0001-function-call-bindings.md` | 函数调用 ABI + 可替换 binding（B′） |
| `adr/0002-mesa-multi-gpu-integration.md` | Mesa 多 GPU 接入：用户态 DRM 兼容层 + 统一 GPU ABI（含 Plan B） |
| `adr/0003-kernel-hook-decoupling.md` | 内核与 personality 的钩子解耦：DIP + IoC + Hook 注册 |
| `archive/` | 旧版设计，保留不删 |

| 目录 | 内容 |
|---|---|
| `adr/` | 架构决策记录 |

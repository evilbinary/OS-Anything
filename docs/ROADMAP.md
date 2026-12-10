# OS-Anything 路线图

版本：v0.3（Forge + Tutor 双轨）
原则：**每个阶段都以一个陌生人能复现的 demo 结束。**

---

## 总览

两条轨道并行：

```
F 轨（Forge/Tutor）  F0 ──▶ F1 ──▶ F2 ──▶ F3 ──▶ F4 ──▶ F5
S 轨（Seed OS）      S0 ──▶ S1 ──▶ S2 ──▶ S3 ──▶ S4 ──▶ S5 ──▶ S6/S7
汇合点                      F0/S0  F1/S1  F2/S3  F3/S4  F4/S4  F5/S5
```

| 阶段 | 周期（单人全职） | 轨道 | 目标 |
|---|---|---|---|
| F0 | 4–6 周 | Forge | 说需求 → Spec → 应用 → QEMU 镜像 → 启动 |
| S0 | 2 个月 | Seed | QEMU 串口第一行内核日志 |
| F1 | 3 个月 | Forge | 组件模型 + 构建/验证流水线 |
| S1 | 3 个月 | Seed | 微内核 + 用户态 init + IPC |
| F2 | 3 个月 | Tutor | 概念图 + 练习 + 掌握度 + teach-back |
| S2 | 4 个月 | Seed | 驱动 + 文件系统 + 用户态 shell |
| F3 | 3 个月 | Forge | 应用/主题/策略生成 + Runtime Agent |
| S3 | 4 个月 | Seed | 图形 + YUI + 系统应用 + 真机桌面 |
| F4 | 4 个月 | Forge | 真机目标 + 安装器 + 硬件校验 |
| S4 | 6 个月 | Seed | 网络 + 包管理 + SDK |
| F5 | 6 个月 | Gallery | 分享/分叉 Spec、组件、应用 |
| S5 | 6 个月 | Seed | AI + 知识 + 学习闭环 |
| S6/S7 | 持续 | Seed | 多架构 + 生态 |

> 单人全职约 24–30 个月到 F5/S5 可演示；3–5 人团队约 12–18 个月。
> 先做 F0 + S0，是因为它们能在 3 个月内给出一个完整叙事：
> **“说一句话，生成一个能启动的自己的 OS，并知道它为什么能启动。”**

---

## F0 · Forge MVP（4–6 周）

**目标**：证明“需求 → Spec → 应用 → 镜像 → 启动 → 解释”这条链路成立。

### 交付物

- [ ] `oa forge "<需求>"` CLI
- [ ] Interviewer：5–8 个问题，问清用途、边界、隐私、硬件
- [ ] `spec.yaml` 生成 + schema 校验
- [ ] 3 个生成应用：`reader`、`notes`、`review`（YUI JSON + QuickJS）
- [ ] 构建：Seed stub + initrd + 应用 → QEMU 镜像
- [ ] 启动测试：QEMU 启动，串口打印应用清单
- [ ] 宿主机 YUI 预览：不用等 Seed 图形，先看界面
- [ ] Explainer：解释 3 个概念（fs/display/know 为什么需要）
- [ ] `oa diff` / `oa rebuild`：改 Spec 后增量重建

### 验收 Demo

```bash
oa forge "我想要一个只读论文、做笔记、每天复习 15 分钟的系统"
# 生成 spec.yaml
# 生成 reader/notes/review
# 构建 reading-os.img
# QEMU 启动：
#   [oa] reading-os v0.1
#   [oa] apps: reader notes review
#   [oa] mode: offline
# 宿主机预览：三个应用的 YUI 界面
# Tutor：解释 fs/display/know 的作用，出 1 道题
```

- 全程不需要用户写代码。
- 用户改 `daily_minutes: 15 → 10`，`oa rebuild` 后 Spec/应用更新。
- 生成的应用有 `app.json` 能力声明。
- 构建失败时，Forge 能读日志并给出下一步。

### 明确不做

- 不生成内核代码。
- 不跑真实 Seed 图形（用宿主机 YUI 预览）。
- 不接真机。
- 不做 Gallery。

---

## S0 · Seed Boot（2 个月）

**目标**：从 UEFI 到内核串口日志，建立开发/调试/CI 闭环。

### 交付物

- [ ] 工具链、仓库骨架、Python+Ninja 构建
- [ ] UEFI loader：内存映射、GOP、ACPI、加载 kernel ELF、ExitBootServices
- [ ] 内核：串口、panic、GDT/IDT、异常
- [ ] 页表：高半区、直接映射、W^X 基础
- [ ] buddy allocator + slab
- [ ] APIC/IOAPIC、定时器
- [ ] QEMU 启动脚本、GDB stub、CI 启动测试
- [ ] `docs/boot.md`

### 验收

```
[oa] boot: OABT v1
[oa] mem: 4096 MiB, 3 regions
[oa] arch: x86_64, 1 cpu
[oa] mm: buddy ok, 1048576 pages free
[oa] irq: apic ok, timer 100Hz
[oa] hello, anything.
```

- CI 每次提交都能启动到同一行日志。
- panic 能打印回溯与寄存器。

---

## F1 · 组件模型与构建验证（3 个月）

**目标**：Forge 从“生成三个写死的应用”变成“能解析、选择、构建、验证组件”。

### 交付物

- [ ] 组件 manifest：kind/version/seed/arch/capabilities/resources/tests/signature
- [ ] 本地 Gallery + 解析器 + `spec.lock`
- [ ] 组件兼容性检查（Seed 版本、架构、能力、资源）
- [ ] 代码生成器：YUI 布局、QuickJS 逻辑、服务调用、测试骨架
- [ ] 构建流水线：Seed + 组件 + 应用 → 镜像，可复现哈希
- [ ] 验证器：启动、应用启动、能力负向测试、策略测试、性能预算
- [ ] 失败诊断：读串口/测试日志，给假设与修复，有限重试
- [ ] Explainer：每个生成文件有来源与理由

### 验收

- 用户从 Gallery 选 3 个组件 + 生成 1 个应用，构建并启动。
- 故意声明一个不存在的能力 → 构建拒绝，并解释原因。
- 应用尝试读未声明路径 → 负向测试失败 → 构建拒绝。
- 同一 Spec 两次构建哈希一致。
- 组件版本冲突时，给出可选版本与影响。

### 依赖

- S1 的 IPC/能力，S2 的 fs/display/input（可先 mock）。

---

## S1 · 微内核（3 个月）

**目标**：能力、IPC、调度、用户态跑通，Seed 真正成为 OS。

### 交付物

- [ ] 任务/线程、上下文切换、调度器
- [ ] 能力空间：derive/revoke/drop、权限位、generation
- [ ] 端点/通知、IPC send/recv/call/reply、超时
- [ ] 系统调用：cap/ipc/thread/vm/clock/debug
- [ ] 用户态进入/退出、ELF loader（用户态）
- [ ] `init` + 命名服务 + `console` + `sh`
- [ ] 内核单测 + CI

### 验收

- 两个用户态任务互发 100 万条消息，无丢失/泄漏。
- 能力撤销后子能力立即失效。
- `init` 启动 `console` 与 `sh`，能执行 `help`/`echo`。
- IPC round-trip < 10µs（QEMU 单核）。

---

## F2 · Tutor v0（3 个月）

**目标**：让“造 OS”变成“学 OS”。

### 交付物

- [ ] 概念图（12 个）：boot/kernel/process/scheduling/memory/IPC/capability/driver/fs/net/display/ai
- [ ] 每个概念：一句话、在你的 OS 里、为什么需要、练习、检查、误解、先修
- [ ] 课程编排：按目标 + 掌握度推荐路径
- [ ] 练习类型：解释、预测、修改、调试、构建、复述
- [ ] 掌握度模型：exposure/recall/transfer/misconceptions/next_review
- [ ] 间隔重复调度
- [ ] teach-back：复述 → 图对齐 → 缺口 → 练习
- [ ] 3 个小游戏：启动顺序、调度、能力迷宫
- [ ] 学习周报

### 验收

用户完成一个 3 概念的小课程：

1. 解释“为什么需要虚拟内存”。
2. 预测“删掉 display 会怎样”，并在 QEMU 里验证。
3. 改 Spec 加一个应用。
4. 向 Tutor 复述启动流程，Tutor 指出 2 个真实缺口。
5. 掌握度与下次复习更新。

### 依赖

- S3 的图形/YUI（可视课程）；之前可用 CLI + 宿主机预览。

---

## S2 · 驱动与文件系统（4 个月）

**目标**：Seed 能读写磁盘、加载驱动、跑用户态 shell。

### 交付物

- [ ] 设备管理器：PCIe ECAM、BAR、MSI、DT 匹配
- [ ] 驱动模型：manifest、MMIO/IRQ/DMA 能力、崩溃重启
- [ ] virtio：blk/net/input/gpu（2D）
- [ ] AHCI、NVMe（至少一个真机可用）
- [ ] `oafs` v0：超级块、inode、目录、extent、journal、checksum
- [ ] FAT32、initramfs、VFS 服务
- [ ] `ls`/`cat`/`cp`/`mkdir`

### 验收

- QEMU 分区/格式化/挂载/读写 1GB 文件。
- 驱动任务崩溃后重启，文件系统不丢数据。
- x86 笔记本从 NVMe/AHCI 启动到 shell。
- 断电注入后 journal 恢复。

---

## F3 · 个性化与 Runtime Agent（3 个月）

**目标**：生成的 OS 装好后还能继续改，用户不用回宿主机。

### 交付物

- [ ] 主题/布局/语言/快捷键生成
- [ ] 策略生成：网络、文件、屏幕、麦克风
- [ ] 知识包：导入/导出/增量合并
- [ ] Runtime Agent：读 Spec/日志、提议 diff、重建应用、A/B 更新、回滚
- [ ] 变更日志：`oa log` / `oa diff` / `oa rollback`
- [ ] 审批 UI：展示来源、动作、影响
- [ ] 离线模式：无网也能改应用/主题

### 验收

- 用户在 OS 内说“加一个每天 10 分钟的复习应用”，Agent 生成、构建、应用。
- 构建失败自动回滚，系统仍可用。
- 用户能查看“这台机器是怎么变成现在这样的”。
- 所有系统级改动都有审批记录。

---

## S3 · 图形与应用（4 个月）

**目标**：Seed 从“能敲命令”到“能日常阅读”。

### 交付物

- [ ] display 服务：帧缓冲、表面、damage、合成
- [ ] input 服务：键盘、鼠标、触摸
- [ ] 字体、Unicode、中日文基础字形
- [ ] 窗口管理、YUI 运行时、QuickJS
- [ ] shell/files/reader/editor/terminal/settings
- [ ] 应用清单 `app.json` + 能力声明
- [ ] 截图/录屏

### 验收

- QEMU + 一台真机启动到桌面。
- 1080p 窗口拖动 60fps（软件合成）。
- 10MB Markdown 滚动流畅。
- 中文/英文混排正常。

---

## F4 · 真机与安装器（4 个月）

**目标**：同一个 Spec 能从 QEMU 迁到真机。

### 交付物

- [ ] 硬件目标库：qemu-q35 / thinkpad-x1 / rpi5 / visionfive2（按实际支持）
- [ ] 目标校验：CPU/内存/存储/显示/网络
- [ ] 安装器：Live USB → 磁盘 → 首次启动
- [ ] A/B 更新 + 回滚 + 恢复模式
- [ ] `oa-hwtest`：启动/显示/输入/存储/网络/电源
- [ ] 支持矩阵 + 已知问题

### 验收

- 同一 Spec 构建 QEMU 镜像与笔记本镜像。
- U 盘安装到真机，重启进桌面。
- 安装失败可恢复，数据不丢。
- 硬件不支持时，Forge 在构建前给出明确提示。

---

## S4 · 网络与包管理（6 个月）

**目标**：Seed 能联网、装应用、更新。

### 交付物

- [ ] net 服务：以太网、ARP、IPv4/IPv6、UDP/TCP、DHCP、DNS
- [ ] TLS（mbedTLS 或等价）
- [ ] HTTP 客户端
- [ ] 网络能力：域名/方法/流量约束
- [ ] 包格式 `.oap`：manifest、签名、依赖、安装/卸载
- [ ] store：本地包 + 可选远端索引
- [ ] SDK：liboa/libgui/libknow
- [ ] 示例应用 + 模板 + 文档

### 验收

- 从 U 盘安装，联网抓取一个网页/Markdown，进入 know。
- 第三方按 SDK 写应用，签名、安装、运行。
- 更新失败自动回滚。

---

## F5 · Gallery（6 个月）

**目标**：从“一个人造 OS”到“一群人互相 fork”。

### 交付物

- [ ] Spec 发布/浏览/搜索/fork
- [ ] 组件发布：应用/主题/服务/知识包/模型包
- [ ] 签名、哈希、来源、评分、兼容性
- [ ] 一键复现：`oa build <spec-url>`
- [ ] 个人主页：我的 OS 版本、变更、学习进度
- [ ] 社区规范：许可证、隐私、安全

### 验收

- 用户 fork 别人的 Spec，改目标硬件与应用，构建成功。
- 组件下载后哈希/签名校验通过。
- 不兼容组件被拒绝，并给出替代。
- 一个 Spec 能在 QEMU 与真机上复现。

---

## S5 · AI 与学习闭环（6 个月）

**目标**：Seed 上的本地 AI 与 Tutor 打通。

### 交付物

- [ ] ai 服务：GGUF、int4/int8、KV cache、采样、流式
- [ ] yyllm 集成：SIMD、多线程、大页
- [ ] 嵌入 + HNSW
- [ ] know 服务：图/FTS/向量/证据
- [ ] 文档摄入：Markdown/HTML/EPUB/PDF（PDFium 评估）
- [ ] agent 服务：意图、计划、工具、租约、审计
- [ ] learn 服务：计划、练习、掌握度、间隔重复
- [ ] 知识包导出/导入/签名
- [ ] 低内存模式

### 验收（Learning Edition）

1. 导入 10 篇文档。
2. 5 个问题，每个带引用。
3. 生成学习路径（含先修）。
4. 玩一局生成的小游戏，答错后知道错在哪。
5. 复述一个概念，指出 2 个真实缺口。
6. 断网完成以上全部。
7. 导出 `.oak`，另一台机器导入后继续复习。

---

## S6/S7 · 多架构与生态（持续）

### S6

- arm64：UEFI/U-Boot、PSCI、GIC、DTB
- riscv64：OpenSBI、SBI、PLIC、Sv39
- SMP、IOMMU
- 参考板：显示/USB/MMC/有线网
- `oa-hwtest`、支持矩阵、移植文档

### S7

- GPU（Intel/AMD 简化 modeset + 2D）
- Wi-Fi/蓝牙（1–2 款芯片）
- 音频、电源、睡眠
- WASM 应用、POSIX personality（可选）
- 应用/知识包/模型市场
- 安全审计、模糊测试、形式化（关键路径）

---

## 前 90 天冲刺

| 周 | S 轨 | F 轨 |
|---|---|---|
| 1 | 工具链、仓库、CI、QEMU | Spec schema、`oa forge` CLI 骨架 |
| 2 | UEFI loader hello、内存映射 | Interviewer、spec 生成 |
| 3 | 加载 kernel、ExitBootServices | YUI 应用骨架生成 |
| 4 | 串口、panic、GDT/IDT | 3 个应用（reader/notes/review） |
| 5 | 页表、高半区 | 构建流水线、initrd |
| 6 | buddy/slab | QEMU 启动测试、串口应用清单 |
| 7 | APIC、定时器 | 宿主机 YUI 预览 |
| 8 | 任务/线程、上下文切换 | Explainer + 3 个概念 |
| 9 | 调度器、阻塞/唤醒 | `oa diff` / `oa rebuild` |
| 10 | 能力空间 | 失败诊断 + 重试 |
| 11 | IPC send/recv | 能力声明 + 负向测试 |
| 12 | 系统调用、用户态 | F0 demo 录制 |
| 13 | ELF loader、init、sh | 文档、复盘、下一步 |

**90 天 Demo**：

```bash
oa forge "我想要一个只读论文、做笔记、每天复习 15 分钟的系统"
# → spec.yaml + 3 个应用 + reading-os.img
# → QEMU 启动，打印 apps: reader notes review
# → 宿主机预览界面
# → Tutor 解释 fs/display/know，出 1 道题
# → 用户把 15 改成 10，oa rebuild
```

同时：

```bash
make run
# → [oa] hello, anything.
```

---

## 不做什么（防止跑偏）

- F0 不生成内核代码。
- F1 不接真机。
- F2 不做多设备同步。
- F3 不做应用商店。
- F4 不同时支持超过 2 款真机。
- S3 之前不做 PDF 渲染。
- S4 之前不做第三方应用生态。
- 不为“兼容 Linux 应用”把 POSIX 塞进内核。
- 不因为某个同类项目很火就照搬它的架构。

---

## 衡量指标

| 指标 | F0 | F1 | F2 | F3 | F4 | F5 |
|---|---|---|---|---|---|---|
| 首次生成到启动 | < 10 min | < 8 min | < 8 min | < 5 min | < 5 min | < 5 min |
| 构建成功率（固定 20 个 Spec） | ≥ 60% | ≥ 80% | ≥ 85% | ≥ 90% | ≥ 90% | ≥ 95% |
| 能力负向测试覆盖 | 3 项 | 10 项 | 15 项 | 20 项 | 20 项 | 25 项 |
| Tutor 完成 3 概念 | - | - | 可用 | 可用 | 可用 | 可用 |
| 真机 | - | - | - | - | 1 台 x86 | 1 台 x86 |
| Spec 复现（同哈希） | - | 是 | 是 | 是 | 是 | 是 |

---

## 一句话

**先让一个人说一句话就能生成并启动自己的 OS，再让他知道它为什么能启动，
再让他能改它、教别人、分享它。**

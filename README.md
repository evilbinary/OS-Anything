# OS-Anything

> **用 AI Agent，教每个人写出自己的 OS 和应用。**
> 人手一个 OS，从理解自己的需求开始。

---

## 1. 一句话

OS-Anything 不是“一个 OS”，而是一套 **OS Forge + Tutor**：

- **Seed OS（种子）**：一个从零写起、可移植的微内核操作系统。
  提供内核、驱动、文件系统、网络、图形、AI 运行时。
- **Spec（个人规格）**：每个人用自己的话描述“我的 OS 要什么”，
  变成一份可版本化、可分享、可重建的声明。
- **Forge（锻造）**：AI Agent 把需求 → Spec → 组件/代码 → 镜像 → 启动验证。
- **Tutor（教学）**：用你自己的 OS 当教材，讲概念、出练习、做游戏、记掌握度。
- **Runtime Agent（系统内 Agent）**：装好的 OS 里仍有 Agent，可以继续改、继续学。
- **Gallery（共享）**：Spec、组件、应用、知识包可以分享、fork、组合。

目标：**每个人都能拥有一个真正符合自己需求的 OS，并在造它的过程中学会 AI 和系统。**

---

## 2. 为什么不是“又一个 Linux 发行版”

| 发行版 | OS-Anything |
|---|---|
| 在别人的默认值里做选择 | 从你的需求出发生成系统 |
| 应用生态是别人的 | 应用由你和 Agent 一起长出来 |
| 教学靠文档 | 教学靠你自己的 OS 的代码、Spec、启动日志 |
| 千人一面 | 一人一 Spec，一人一镜像 |
| 改系统要会内核 | 说清楚需求，Agent 帮你改；想深入时再往下走 |

## 3. 为什么不是“让 AI 一键生成一个 OS”

“一键生成”只能得到 demo，得不到：

- 可验证的启动与测试；
- 可理解的架构与代码；
- 可维护的 Spec 与组件；
- 可迁移到真机的硬件支持；
- 可积累的个人知识。

所以 OS-Anything 的核心是 **生成 + 验证 + 解释 + 练习** 的闭环，
不是一次性的代码喷涌。

---

## 4. 两层 OS

```
个人层   Spec（YAML/JSON/Scheme）
         apps · UI · services · policies · knowledge · learning goals
         ↑ Forge 生成 / Runtime Agent 修改
种子层   Seed OS（从零写的微内核 OS）
         kernel · drivers · fs · net · display · ai · know
         ↑ 统一维护、签名、版本化
硬件层   QEMU · x86_64 · arm64 · riscv64
```

- **Seed 共享**：内核、驱动、核心服务不需要每个人重写。
- **Spec 个人**：每个人有自己的一份声明，描述“我的 OS 要什么”。
- **Forge 生成**：Agent 把 Spec 编译成镜像、应用、配置。
- **Runtime 演化**：装好的 OS 里仍有 Agent，可以继续改。
- **Tutor 教学**：每个生成决策都能解释，并变成练习。

> 这就是“人手一个 OS”的可行路径：
> 不是发一亿个不同的内核，而是**一个种子 + 一亿份 Spec**。

---

## 5. 学习闭环

```
说需求 → 学概念 → 写 Spec → Forge 构建 → 启动验证 → 使用反馈 → 修改 → 掌握
```

六个能力（参考同类项目，不依赖它们）：

| 能力 | 作用 | 同类参考 |
|---|---|---|
| 记忆 | 文档/代码/知识的检索与引用 | RAG-Anything |
| 眼睛 | 截图、图表、UI 的视觉理解 | SAM / Grounded-SAM |
| 手 | 操作开发工具、网站、伴生设备 | CLI-Anything / api-anything |
| 理解 | 代码图、系统行为、证据链 | Understand-Anything / rea |
| 造 | 研究 → 重建 → 对比 | craft-anything |
| 教 | 游戏化练习与评估 | Game-Anything |

---

## 6. 三个角色，三种深度

| 角色 | 会做什么 | 学到什么 |
|---|---|---|
| **使用者** | 说需求、选用应用、管理知识 | 需求表达、AI 协作、隐私与权限 |
| **制作者** | 写 YUI 应用、QuickJS 逻辑、简单服务 | 应用模型、能力、数据流 |
| **改造者** | 改内核/服务/驱动、移植硬件 | OS 原理、并发、内存、驱动 |

Tutor 根据角色调整教材；同一个 OS 可以逐层深入。
一个人可以从“使用者”开始，几年后成为“改造者”。

---

## 7. 里程碑（双轨）

| 阶段 | 轨道 | 目标 | 验收 |
|---|---|---|---|
| **F0** | Forge | Forge MVP | 说“我要一个只读论文和复习的系统” → 生成 Spec + 应用 + QEMU 镜像 → 启动 |
| **S0** | Seed | 引导 | QEMU 串口打出第一行内核日志 |
| **F1** | Forge | 组件模型 | Forge 能选/装/测组件，失败能解释 |
| **S1** | Seed | 微内核 | 用户态 init + IPC |
| **F2** | Tutor | 教学闭环 | 知识图 + 3 个概念 + 练习 + 掌握度 |
| **S2** | Seed | 驱动/FS | 用户态 shell 读写磁盘 |
| **F3** | Forge | 个性化 | 生成应用/主题/策略；Runtime Agent 可改 |
| **S3** | Seed | 图形/应用 | 真机桌面 |
| **F4** | Forge | 真机 | 安装器 + x86 笔记本 |
| **S4** | Seed | 网络/包管理 | 安装/更新/联网 |
| **F5** | Gallery | 共享 | 分享/分叉 Spec、组件、应用 |
| **S5** | Seed | AI/学习 | 离线问答/建图/练习 |

详细拆解见 [docs/ROADMAP.md](docs/ROADMAP.md)。

---

## 8. 现实边界

- **F0 可以在 4–6 周内 demo**：只需要一个最小 Seed + 生成的应用 + QEMU。
- **真正的日常可用**需要 Seed 的 S0–S5 完成。
- **“人手一个”靠 Seed 共享 + Spec 个性化 + Gallery 复用**，不是每个人从零写驱动。
- **单人全职**：F0 1–2 个月；可用 alpha 18–24 个月；小团队减半。
- **最大的坑**：代码生成的质量、验证的可信度、驱动覆盖、应用生态。
- **不做**：一键生成一个“什么都能干”的 OS；那是 demo，不是产品。

---

## 9. 仓库结构

```
boot/            UEFI loader、riscv64 入口、镜像打包          ┐
kernel/          arch/ platform/ mm/ sched/ ipc/ cap/ irq/   │ Seed OS
drivers/         bus/ block/ net/ input/ display/ usb/       │
servers/         device/ fs/ net/ display/ input/ audio/     │
ai/              yyllm、tokenizer、embed、vector、vision     ┘
forge/           intent → spec → plan → codegen → build → boot test
tutor/           知识图、课程、练习、掌握度、teach-back
spec/            Spec schema、示例、校验器、diff
runtime/         OS 内 Agent、更新、能力租约
gallery/         组件/应用/Spec 注册与分享
apps/            shell/ files/ reader/ editor/ terminal/ know/ learn/ settings/
libs/            liboa（cap+IPC）、libgui（YUI）、libknow、libc
compositor/      窗口管理 + YUI 运行时
tools/           构建、镜像、mkfs、qemu、调试
docs/            架构、内核、硬件、协议、路线图、同类项目
```

---

## 10. 当前状态

设计阶段（v0.3）。文档先行，代码从 **F0 + S0 并行**开始。

F0 的第一条命令：

```bash
oa forge "我想要一个只读论文、做笔记、每天复习 15 分钟的系统"
# → 生成 spec.yaml
# → 生成 reader / notes / review 三个应用
# → 构建 qemu 镜像
# → 启动并截图
# → 解释：为什么需要 fs、display、know、learn
```

S0 的第一行日志：

```bash
make run
[oa] boot: OABT v1
[oa] kernel: x86_64, 4 GiB RAM, 1 CPU
[oa] mm: buddy allocator ready
[oa] irq: APIC + timer ok
[oa] hello, anything.
```

---

## 11. 文档

- [系统架构](docs/ARCHITECTURE.md)
- [内核设计](docs/KERNEL.md)
- [硬件适配](docs/HARDWARE.md)
- [Agent 协议](docs/PROTOCOL.md)
- [路线图](docs/ROADMAP.md)
- [同类项目对照](docs/RELATED.md)

---

## License

MIT

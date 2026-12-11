# OS-Anything 系统架构

版本：v0.3（Forge + Tutor 路线）
状态：设计稿
关联：[README](../README.md) · [内核](KERNEL.md) · [硬件](HARDWARE.md) · [协议](PROTOCOL.md) · [路线图](ROADMAP.md) · [同类项目](RELATED.md)

---

## 0. 摘要

OS-Anything 是一个**用 AI Agent 教每个人写出自己的 OS 和应用**的系统。

它由六层组成：

```
Gallery   分享/分叉 Spec、组件、应用、知识包
Tutor     用你自己的 OS 当教材：概念、练习、游戏、掌握度
Runtime   装进 OS 的 Agent：继续改、继续学、可回滚
Forge     需求 → Spec → 组件/代码 → 镜像 → 启动验证
Spec      每个人自己的 OS 声明（可版本化、可 diff、可分享）
Seed      从零写的微内核 OS：内核、驱动、服务、运行时
```

核心主张：

1. **OS 不是发出去的，是长出来的。** 每个人有自己的 Spec，Forge 生成自己的镜像。
2. **学习不是看文档，是造自己的系统。** 每个生成决策都能解释、能修改、能验证。
3. **种子共享，个人分化。** 内核/驱动/核心服务统一维护；应用/UI/策略/知识个人化。
4. **生成必须可验证。** 不能启动、不能测试、不能解释的生成，不算完成。
5. **Agent 不是魔法。** 它有记忆、眼睛、手、理解、造、教六种能力，每种都要工程化。

---

## 1. 目标与非目标

### 1.1 目标

| 目标 | 可度量标准 |
|---|---|
| 人人可造 | 非 OS 开发者能在 1 小时内生成并启动自己的第一个 OS |
| 真能使用 | 生成的 OS 能完成用户声明的主要任务（读、写、复习、开发等） |
| 可理解 | 每个生成决策都有解释，能跳到 Spec/代码/日志 |
| 可修改 | 用户能用自然语言或 Spec 改动，Forge 重建并验证 |
| 可迁移 | 同一个 Spec 可目标 QEMU / x86 笔记本 / ARM 板 |
| 可学习 | Tutor 能跟踪掌握度，生成针对性练习，做 teach-back |
| 可分享 | Spec/组件/应用可发布、fork、组合 |
| 本地优先 | 断网可完成核心生成、构建、使用 |

### 1.2 非目标（v1）

- 一键生成“什么都能干”的通用 OS。
- 生成内核驱动去支持所有硬件。
- 替代专业 OS 开发者。
- 云端托管每个人的 OS。
- 无验证的代码喷涌。

---

## 2. 设计原则

1. **Spec 是事实源。** 镜像、应用、配置都从 Spec 生成；改 Spec 才能改系统。
2. **生成必须验证。** 每次 Forge 结束都要有启动日志、测试结果、能力负向测试。
3. **解释与生成同等重要。** 不解释的代码，用户学不会，也维护不了。
4. **种子小而稳，个人层大而活。** 内核/驱动稳定；应用/UI/策略快速迭代。
5. **能力最小授权。** 生成的每个应用都声明能力；运行时不可提权。
6. **可回滚。** 每次构建有哈希、有上一个版本、有一键恢复。
7. **本地优先。** 模型、构建、知识库默认在本机；云是可选加速。
8. **同类项目只做参考。** 不把它们的运行时搬进 OS（见 RELATED.md）。

---

## 3. 六层架构

```
┌─────────────────────────────────────────────────────────────────────┐
│ Gallery    spec / component / app / knowledge pack registry         │
├─────────────────────────────────────────────────────────────────────┤
│ Tutor      concept graph · curriculum · exercises · games · mastery │
├─────────────────────────────────────────────────────────────────────┤
│ Runtime    in-OS agent · leases · change log · A/B update · rollback│
├─────────────────────────────────────────────────────────────────────┤
│ Forge      interview · spec · plan · codegen · build · boot test    │
├─────────────────────────────────────────────────────────────────────┤
│ Spec       personal OS declaration (YAML) · schema · diff · lock    │
├─────────────────────────────────────────────────────────────────────┤
│ Seed       microkernel · drivers · services · libs · app runtime    │
├─────────────────────────────────────────────────────────────────────┤
│ Hardware   QEMU · x86_64 · arm64 · riscv64                          │
└─────────────────────────────────────────────────────────────────────┘
```

| 层 | 谁维护 | 变化频率 | 关键产物 |
|---|---|---|---|
| Seed | 核心团队/社区 | 慢，签名发布 | 内核、驱动、服务、SDK |
| Spec | 每个用户 | 快，可 diff | `spec.yaml` |
| Forge | 核心团队 | 中 | 构建流水线、代码生成器、验证器 |
| Tutor | 核心团队+社区 | 中 | 概念图、课程、练习、游戏 |
| Runtime | 核心团队 | 中 | OS 内 Agent、更新器 |
| Gallery | 社区 | 快 | 组件、应用、Spec、知识包 |

---

## 4. Seed OS

Seed 是唯一的“公共 OS”，从零写起，不依赖 Linux：

- 能力制微内核：cap / IPC / sched / VM / IRQ。
- 用户态服务：device / fs / net / display / input / audio / ai / know / agent。
- 用户态驱动：virtio、NVMe、AHCI、USB HID、HDA、网卡。
- 应用运行时：ELF + YUI JSON + QuickJS/Scheme + 能力清单。

详细设计见 [KERNEL.md](KERNEL.md) 与 [HARDWARE.md](HARDWARE.md)。

Seed 的版本策略：

- `seed/v0.x` 语义化版本；Spec 声明兼容范围。
- 内核/驱动/核心服务签名发布；个人层不签名也能跑（开发者模式）。
- A/B 分区；失败回滚到上一个 Seed。

> Seed 不做“所有人共用一份镜像”的发行版，而是**可组合的底座**。

---

## 5. Spec：个人 OS 的声明

### 5.1 示例

```yaml
apiVersion: oa/v0
kind: PersonalOS
metadata:
  name: reading-os
  owner: alice
  version: 0.3.1

target:
  arch: x86_64
  machine: qemu-q35        # 或 thinkpad-x1 / rpi5 / visionfive2
  memory: 8GiB
  disk: 32GiB

services:
  - fs
  - display
  - input
  - ai
  - know
  - learn

apps:
  - name: reader
    source: gallery/reader@1.2
  - name: notes
    source: generated/notes
    ui: ui/notes.json
    logic: logic/notes.js
  - name: review
    source: generated/review
    ui: ui/review.json
    logic: logic/review.js

ai:
  model: qwen2.5-1.5b-int4
  offline: true
  budget:
    tokens_per_day: 200000
    gpu: false

policy:
  network: deny
  files: ["~/Documents/**"]
  screen: ask
  mic: deny

learn:
  goal: "用间隔重复读完 12 篇论文"
  level: user
  daily_minutes: 15

build:
  reproducible: true
  sign: true
```

### 5.2 Spec 的原则

| 原则 | 说明 |
|---|---|
| 声明式 | 描述“要什么”，不写“怎么做”；代码由 Forge 生成 |
| 可 diff | 文本格式，能看出一版改了什么 |
| 可验证 | schema + 约束 + 目标硬件检查 |
| 可分享 | 一个 Spec 就是一个 OS 的“配方” |
| 可锁定 | `spec.lock` 记录组件精确版本与哈希 |
| 可解释 | 每个字段能映射到概念与代码 |

### 5.3 Spec 的层级

```
spec.yaml            个人 OS 声明
spec.lock            解析后的组件版本/哈希
apps/<name>/         生成或引用的应用
ui/                  生成或引用的界面
logic/               生成或引用的脚本
policy/              能力与隐私策略
learn/               学习目标与计划
```

Spec 不是代码仓库的替代品；它是**生成代码的输入**。
生成的代码可以提交、可以手改，但改动要回写 Spec 或标注为“手写覆盖”。

---

## 6. Forge：从需求到可启动的 OS

### 6.1 流水线

```
1. Interview   访谈：你要用它做什么？不做什么？给谁用？
2. Spec        生成 spec.yaml 草稿
3. Validate    schema + 能力 + 硬件 + 预算
4. Resolve     从 Seed/Gallery 选组件；缺的标记为 generate
5. Plan        列出将创建/修改的文件与验证项
6. Codegen     YUI JSON + QuickJS/C 骨架 + 配置 + 测试
7. Build       Seed + 组件 + 应用 → 镜像
8. Boot Test   QEMU 启动；跑 smoke tests；截图/日志
9. Explain     解释 diff、取舍、涉及的概念
10. Feedback   用户试用；改 Spec；回到 2
11. Install    写盘/刷机（需审批）
```

### 6.2 验证门（缺一不可）

| 门 | 检查 |
|---|---|
| Boot | 能启动到 shell 或目标应用 |
| Launch | 每个声明的应用能启动 |
| Capability | 应用不能访问未声明能力（负向测试） |
| Policy | `network: deny` 时确实没有网络流量 |
| Performance | 启动/滚动/推理在预算内 |
| Reproducible | 相同 Spec 构建出相同哈希 |
| Explain | 每个生成文件有来源与理由 |

失败时：

- Forge 读串口日志/测试输出，提出假设，修复，重试（有次数上限）。
- 连续失败 → 降级方案（换组件/减功能）+ 明确告诉用户。
- 不允许“跳过验证直接安装”。

### 6.3 代码生成的范围

| 层 | F0 | F1–F3 | 后期 |
|---|---|---|---|
| UI | YUI JSON | 主题/布局/组件 | 自适应/多设备 |
| 应用逻辑 | QuickJS | 服务调用/数据流 | 原生扩展 |
| 服务 | 仅配置 | 简单服务骨架 | 自定义服务 |
| 驱动 | 不生成 | 不生成 | 驱动骨架 + 人工 |
| 内核 | 不生成 | 不生成 | 高级改造（危险） |

原则：**先生成可验证的应用层，再逐步深入系统层。**
内核代码生成不是 v1 目标。

### 6.4 Forge 的 Agent 角色

| 角色 | 职责 | 失败模式 |
|---|---|---|
| Interviewer | 问清需求、边界、隐私 | 问太多/太少 |
| Architect | 提 Spec、选组件、讲取舍 | 过度设计 |
| Builder | 生成代码、构建 | 生成不可编译 |
| Verifier | 启动、测试、读日志 | 假阳性 |
| Explainer | 解释 diff 与概念 | 解释空洞 |

这些角色可以是同一个模型的不同提示，也可以是不同模型；协议不变。

---

## 7. 组件模型

### 7.1 Manifest

```yaml
kind: app                 # driver | service | app | theme | knowledge | model | spec
name: reader
version: 1.2.0
seed: ">=0.3 <0.5"
arch: [x86_64, arm64]
capabilities:
  - fs.read:~/Documents/**
  - know.write
resources:
  mem: 64MiB
  disk: 20MiB
tests:
  - launch
  - open_markdown
  - citation_jump
license: Apache-2.0
signature: "..."
```

### 7.2 解析顺序

1. **Seed 内置**：核心服务、基础应用。
2. **本地 Gallery**：用户已安装/已生成。
3. **远端 Gallery**：社区组件（需签名/评分/兼容检查）。
4. **生成**：没有合适组件时，Forge 生成骨架。
5. **降级**：生成也失败时，减功能并明确告知。

### 7.3 兼容性

- `seed` 版本范围。
- 架构（x86_64/arm64/riscv64）。
- ABI 版本（`oa/0`）。
- 能力集合（组件要求 ⊆ Spec 允许）。
- 资源预算（内存/磁盘/模型）。

不兼容时不静默替换；给出“为什么”和可选替代。

---

## 8. Tutor：用你的 OS 教你

### 8.1 概念图（初始 12 个）

```
boot → kernel → process/thread → scheduling
                  │
                  ├→ memory/virtual
                  ├→ IPC → capability
                  ├→ driver → device
                  ├→ fs → storage
                  ├→ net → protocols
                  ├→ display/input → UI
                  └→ ai → retrieval → learning
```

每个概念包含：

| 字段 | 内容 |
|---|---|
| 一句话解释 | 人话，不超过两行 |
| 在你的 OS 里 | 跳到 Spec/代码/启动日志的具体位置 |
| 为什么需要 | 去掉它会发生什么 |
| 练习 | 改一个参数/删一个服务/看一个日志 |
| 检查 | 问答、任务、代码 diff、teach-back |
| 常见误解 | 2–3 条 |
| 先修 | 依赖的概念 |

### 8.2 三个层级

| 层级 | 目标 | 典型活动 |
|---|---|---|
| L1 使用者 | 会表达需求、会用 AI 改 OS | 改主题、加应用、设隐私、看解释 |
| L2 制作者 | 会写应用与简单服务 | YUI 布局、QuickJS 逻辑、能力声明、测试 |
| L3 改造者 | 会改系统与驱动 | 内核参数、IPC、内存、驱动骨架、移植 |

Tutor 不强制线性；根据目标和掌握度推荐路径。

### 8.3 活动类型

| 类型 | 例子 | 评估信号 |
|---|---|---|
| 解释 | “为什么这个 OS 需要 fs？” | 复述准确度 |
| 预测 | “删掉 display 会怎样？” → 真删/模拟 | 预测 vs 实际 |
| 修改 | 改 Spec 加一个应用 | 构建成功 + 行为正确 |
| 调试 | 注入启动失败，读日志修复 | 定位时间/正确性 |
| 构建 | 写一个笔记应用 | 功能 + 能力最小化 |
| 复述 | 向 Agent 解释你的 OS | 缺口/误解 |
| 游戏 | 调度/能力/启动顺序谜题 | 正确率/用时/提示 |

### 8.4 AI 协作技能（与 OS 概念并行）

Tutor 不只教 OS，也教“怎么用 AI 把一个东西造出来”。这六项是独立课程线：

| 技能 | 教什么 | 练习 |
|---|---|---|
| 需求表达 | 目标、边界、约束、验收标准 | 把“我想要个好用的 OS”改写成可验证的 Spec |
| 小步迭代 | 一次只改一个变量，看 diff | 改一个字段，观察构建/行为变化 |
| 验证 | 不信“完成了”，看启动、测试、截图 | 让 Agent 拿出证据，而不是结论 |
| 读生成代码 | 看懂 UI/逻辑/能力声明 | 找到某个按钮对应的 JSON/JS |
| 调试 | 读日志、二分、最小复现 | 注入一个启动失败并修复 |
| 安全与边界 | 能力、隐私、供应链、何时拒绝 | 拒绝一个权限过宽的应用 |

评估方式不是选择题，而是“你能不能让 Agent 做出可验证的东西”。

### 8.5 掌握度

```
mastery = {
  exposure,       // 看过/做过多少
  recall,         // 无提示回忆
  transfer,       // 换场景是否会用
  misconceptions, // 反复错误
  next_review     // 间隔重复
}
```

规则：

- 先修未掌握，不推进阶。
- 连续两次无提示成功 → 间隔拉长。
- 同一误解出现两次 → 生成针对性练习。
- 用户主动提问 → 高价值信号，优先补图。
- 掌握度只增不减？不：长期不用会衰减，但保留“曾经掌握”的记录。

### 8.6 teach-back

1. 用户解释“你的 OS 从开机到桌面发生了什么”。
2. Tutor 映射到概念图与 Spec。
3. 指出缺失、错误、跳跃。
4. 生成一个反例/小练习。
5. 更新 mastery。

这是“学会”与“看起来学会”的分界线。

---

## 9. Runtime Agent：装进 OS 的 Agent

### 9.1 能力

- 读 Spec、代码、日志、知识库。
- 提议修改（Spec diff / 代码 diff）。
- 重建应用/镜像（本地 Forge 的裁剪版）。
- 应用 A/B 更新；失败回滚。
- 解释变更；更新 Tutor 的掌握度。

### 9.2 权限

| 操作 | 权限 |
|---|---|
| 读 Spec/日志 | 默认允许 |
| 改应用/主题 | 应用级租约 |
| 改服务/策略 | 用户审批 |
| 改内核/驱动 | 明确警告 + 审批 + 备份 |
| 刷机/写盘 | 每次审批 |
| 联网/云模型 | 每次或短期租约 |

Runtime Agent 不是 root；它是拿到租约的用户态服务。

### 9.3 变更日志

- 每次变更记录：Spec diff、代码 diff、构建哈希、测试结果、回滚点。
- 用户可查看“这台机器是怎么变成现在这样的”。
- 支持 `oa log`、`oa diff`、`oa rollback`。

---

## 10. 学习闭环与角色

```
需求 → 访谈 → Spec → Forge → 启动 → 使用 → 反馈
  ↑                                      │
  └──────── Tutor：解释/练习/掌握 ←──────┘
```

| 阶段 | 产物 | 教学点 |
|---|---|---|
| 需求 | 访谈记录 | 如何描述需求、边界、隐私 |
| Spec | spec.yaml | 声明式思维、组件、能力 |
| Forge | 构建日志/镜像 | 代码生成、验证、失败排查 |
| 启动 | 串口/截图 | 引导、内核、服务启动顺序 |
| 使用 | 行为/反馈 | 数据流、性能、可用性 |
| 修改 | diff/新镜像 | 迭代、回滚、权衡 |
| 掌握 | mastery | 概念、迁移、复述 |

---

## 11. 裸机 AI 运行时

| 组件 | 实现 | 说明 |
|---|---|---|
| 推理 | yyllm（C） | GGUF、int4/int8、KV cache、采样 |
| 分词 | BPE | 与模型打包 |
| 嵌入 | 小型 transformer | 检索/去重 |
| 向量 | HNSW | 内存索引，持久化 |
| 视觉 | OCR + MobileSAM 级 | v1 只做 OCR；分割后置 |
| 调度 | `ai` 服务 | 前台提升、后台批处理、预算 |
| 模型管理 | 签名包 | 完整性、版本、卸载 |

内存策略：

- 权重用 `MemObj` 映射，多进程共享。
- 大页（2MiB）映射权重。
- KV cache 按会话分配，超限换出。
- 低内存模式：更小模型、更短上下文。

模型层级：

| 层级 | 模型 | 内存 | 用途 |
|---|---|---|---|
| T0 | 嵌入/分类器 | < 200MB | 检索、路由、去重 |
| T1 | 1–2B int4 | 1–2GB | 意图、摘要、问答 |
| T2 | 4–8B int4 | 4–8GB | 规划、代码、复杂抽取 |
| T3 | 云 | 0 | 可选、显式授权 |

默认 T1 + T0 完成闭环；T2 在 16GB 机器上可选；T3 默认关闭。

---

## 12. 应用与 UI 模型

### 12.1 YUI

- JSON 描述界面：布局、样式、组件、事件。
- C 实现，渲染到 `display` 表面。
- 支持 QuickJS/mquickjs 逻辑。
- Agent 可按任务生成 UI，不需要重新编译。

### 12.2 应用目录

```
myapp/
  app.json        # 名称、版本、入口、能力、资源
  bin/myapp       # 原生 ELF（可选）
  ui/main.json    # YUI 界面
  logic/main.js   # QuickJS（可选）
  assets/
```

### 12.3 应用清单（Seed v1）

| 应用 | 作用 | 优先级 |
|---|---|---|
| `shell` | 桌面、启动器、窗口管理、Agent 面板 | P0 |
| `reader` | Markdown/HTML/EPUB/PDF（后期） | P0 |
| `know` | 知识图浏览、搜索、出处 | P0 |
| `learn` | 计划、练习、复习、游戏 | P0 |
| `files` | 文件浏览、导入 | P1 |
| `editor` | 文本/代码编辑 | P1 |
| `terminal` | 命令与调试 | P1 |
| `settings` | 显示、输入、网络、隐私 | P1 |
| `installer` | 安装到磁盘 | P1 |
| `store` | 应用/模型/知识包 | P2 |

---

## 13. 存储

```
GPT
├─ ESP (FAT32)           loader + kernel + initrd
├─ OA-SYSTEM (oafs)      只读系统，签名，A/B
├─ OA-DATA (oafs)        /home /spec /apps /know /models /var
└─ OA-RECOVERY (oafs)    恢复镜像 + 快照
```

- `oafs` v1：超级块、inode、目录、extent、journal、checksum。
- 快照：copy-on-write（v2）。
- 加密：AES-XTS，每用户密钥，TPM 可选。
- 知识库：`know.db` + `fts/` + `vec/` + `blobs/`，可导出 `.oak` 知识包。
- Spec 与生成代码在 `/home/<user>/os`，可 git 管理。

---

## 14. 安全与隐私

### 14.1 威胁

- 生成代码有漏洞/后门。
- 组件供应链被污染。
- Prompt injection 通过文档/网页/截图。
- Agent 误改系统、误刷机。
- 用户数据泄露/丢失。
- 生成的 OS 违反隐私策略。

### 14.2 机制

| 风险 | 机制 |
|---|---|
| 生成代码 | 能力声明 + 沙箱 + 负向测试 + 代码审查模式 |
| 组件 | 签名、哈希、来源、评分、兼容检查 |
| 注入 | 污点追踪：文档/网页/截图是数据，不是指令 |
| 误操作 | 审批 + 快照 + 回滚 + 构建哈希 |
| 数据 | 全盘加密 + 能力范围 + 采集指示器 |
| 刷机 | 显式审批 + 备份 + 可恢复介质 |
| 供应链 | 可复现构建 + SBOM + 签名 |

### 14.3 生成代码的红线

1. 不能访问未声明能力。
2. 不能静默联网。
3. 不能读写 Spec 之外的路径。
4. 不能修改系统分区（应用层）。
5. 不能关闭审计。
6. 不能把用户数据发给云（除非策略允许 + 显式同意）。

---

## 15. 性能预算

| 指标 | 目标 |
|---|---|
| Forge 首次生成 | < 5 分钟（不含模型下载） |
| 增量重建 | < 60 秒 |
| QEMU 启动到应用 | < 8 秒 |
| 真机冷启动到 shell | < 5 秒 |
| 窗口拖动 | 60fps（1080p，软件合成） |
| IPC round-trip | < 5µs |
| 1B int4 推理 | ≥ 5 tok/s（4 核） |
| 知识检索 | < 200ms（10 万块） |

预算写进 CI；回归即失败。

---

## 16. 失败模式

| 失败 | 表现 | 处理 |
|---|---|---|
| 需求不清 | Spec 反复改 | Interviewer 追问；给 2–3 个方案对比 |
| 组件缺失 | 无法解析 | 生成骨架；降级；告知限制 |
| 代码生成错 | 编译/启动失败 | 读日志、修复、重试；上限后降级 |
| 启动失败 | 黑屏/panic | 串口日志、二分、回滚 |
| 能力过宽 | 应用能读全部文件 | 负向测试；拒绝构建 |
| 性能不达标 | 卡顿/超时 | 降级模型/功能；标记“未达预算” |
| 用户没学会 | 只会点按钮 | Tutor 加练习/复述；不要只给答案 |
| 硬件不支持 | 真机启动失败 | 目标校验；T0/QEMU 先跑；矩阵标注 |

---

## 17. 同类项目

这 10 个项目是**同类型探索**，不是依赖、上游或组件。
它们分别照出了 Agent 需要的一种能力：记忆、眼睛、手、理解、造、教。
详见 [RELATED.md](RELATED.md)。

---

## 18. 路线图

见 [ROADMAP.md](ROADMAP.md)。

一句话：**F0 先证明“说需求 → 生成 → 启动 → 解释”闭环；S0 同时把种子 OS 的第一行代码跑起来。**
两条轨道在 S1/F1、S3/F2、S4/F4 汇合。

# 16 · AIOS / Agent OS：从架构图到 OS 镜像（规划）

> **状态：规划，暂不实现。**
>
> 本示例记录一个目标案例：以 AIOS 架构图为输入，把图中的层、管理器、
> Agent 与工具映射为 OS-Anything 的 profile / component / cap / 验证断言，
> 最终由 `osa compose` 生成可运行内核与系统镜像。
>
> **不是**：从任意图片自动生成完整内核代码，也不是当前已经可构建的系统。

![AIOS 架构图](architecture.png)

---

## 1. 这个例子想证明什么

AIOS 图把系统分成四层：

```text
Agent Application（5 个 Agent）
        │
AIOS-Agent SDK
   ├── 非 LLM 请求 ──► OS Kernel（文件 / 网络 / 键鼠）
   └── LLM 请求 ─────► AIOS Kernel（LLM / Agent / 上下文 / 记忆 / 工具 / 访问）
                              │
                        OS System Call
                              │
OS Kernel（调度 / 内存 / 文件系统 / 驱动）──► Hardware Layer
```

OS-Anything 要证明的是：

1. **架构图可以落成结构化 profile**：每个方框都能明确落到 family、domain、
   component、endpoint cap、policy 或 user app，而不是画完图后从零长出一个内核。
2. **OS Kernel 与 AIOS Kernel 边界清晰**：OS Kernel 保持最小、可验证；
   AIOS 的管理器作为 EL0 服务/组件运行在 OS syscall 之上，不塞进特权内核。
3. **生成物可验证**：最终产出一个 QEMU profile，能以日志断言证明
   “非 LLM 路径 / LLM 路径 / 工具授权拒绝 / 上下文持久化”都真实发生。
4. **同一套 family/profile 机制复用现有资产**：不另起炉灶，复用已有内核、
   VFS、能力模型、policy/audit、yllm 推理核心与 console/UI。

当前只完成本计划文档与架构图归档；后续按阶段实施，不在本示例里预先写实现。

---

## 2. 架构图分层与职责边界

### 2.1 映射表（目标形态）

| 图中模块 | OS-Anything 落点 | 现状 |
|---|---|---|
| Hardware Layer（CPU/GPU/Memory/Disk/Peripheral） | platform + 现有 drivers（`cpu`、`pmm`、`virtio-blk`、UART/input 等） | 已有；AI 相关加速器/GPU 后端暂不需要 |
| OS Kernel：Process Scheduler | `sched` / `process`（或 `sched-thread`/`process-mt`） | 已有 |
| OS Kernel：Memory Manager | `pmm` + `mmu-*` + `aspace-*` | 已有 |
| OS Kernel：Filesystem | `vfs` + `ext2`/`fat32`/`oafs` | 已有 |
| OS Kernel：Hardware Driver | 平台 driver 组件 | 已有 |
| OS Kernel：OS System Call | `syscall-mk` / `syscall-posix` / `syscall-mono` | 已有 |
| AIOS Kernel：AIOS System Call | 新增 AIOS 网关/分发服务（暂定 `aios.v1`） | **缺失** |
| AIOS Kernel：LLM Cores | `thirdparty/yllm` 推理核心 → 封装为 `llm.v1` 服务 | 核心已有，服务契约仅 planned |
| AIOS Kernel：Agent Scheduler | 新增 Agent 调度服务（暂定 `agent-sched.v1`） | **缺失** |
| AIOS Kernel：Context Manager | 新增上下文管理器（暂定 `context.v1`） | **缺失** |
| AIOS Kernel：Memory Manager | 逻辑记忆/会话记忆服务（暂定 `memory.v1`）；物理内存仍走 OS Kernel | **缺失** |
| AIOS Kernel：Storage Manager | 复用 `vfs`，上层做 AI 对象/模型/轨迹存储（可复用 planned `store.v1`） | VFS 已有；AI 存储层**缺失** |
| AIOS Kernel：Tool Manager | 新增工具注册/发现/调用代理（暂定 `tool.v1`） | **缺失** |
| AIOS Kernel：Access Manager | 复用 `policy` + `audit` + `identity` + cap rights，必要时加薄封装 | 基础已有；AI 访问策略/租约**缺失** |
| Application Layer：AIOS-Agent SDK | 用户态 SDK 库（文件/网络/键鼠/LLM/工具/上下文便捷 API） | **缺失** |
| Application Layer：5 个 Agent | Travel / Rec / Coding / Math / Narrative Agent 用户程序 | **缺失** |

### 2.2 边界约定

- **AIOS Kernel 不是 ring0**：图中的 AIOS Kernel 作为 EL0 服务层运行，通过
  `os syscall`/IPC 使用 OS Kernel 的能力；这样 LLM、工具调用、Agent 调度崩溃
  不会拖垮内核，也便于按进程/端点做 cap 和 policy 约束。
- **两个 Memory/Storage Manager 不重复**：
  - OS Kernel：物理页、地址空间、页表、块设备、文件系统。
  - AIOS Kernel：上下文窗口、会话记忆、检索索引、模型/轨迹等逻辑对象。
- **两条请求路径**：
  - 非 LLM（文件、网络、键鼠）由 Agent SDK/应用直接走 OS Kernel 或 AIOS
    网关透传，不经过模型层。
  - LLM（推理、规划、工具解析、代码生成）经 AIOS System Call 进入对应管理器。
- **Access Manager 不另造一套权限系统**：沿用 `policy` 的三态授权、
  `audit` 记录、`identity` 主体/cap rights；AIOS 只定义“Agent/工具/模型访问”
  的策略对象与租约语义。

---

## 3. 现有可复用资产

已经具备、可直接作为 AIOS 底座的部分：

- **内核/服务框架**：`microkernel`、`cap`、`service-core`、`service`、`ipc`、
  EL0 服务注册与 endpoint cap 授权；已有 `arm64-qemu` / `identity-qemu` /
  `yui-shell-qemu` 等多组可运行 profile。
- **基础 OS 服务**：`sched`/`process`、`pmm`/`mmu`/`aspace`、`vfs`、
  `ext2`/`fat32`/`oafs`、块设备与 virtio、console/xserver/display/input 子集。
- **安全与审计**：`identity`、`policy`、`audit`、`login`、`session-launcher`、
  VFS DAC、ext2 inode uid/mode、进程 uid 与 endpoint rights 检查。
- **LLM 推理核心**：`components/thirdparty/yllm`（LLF/GGUF/Safetensors、
  tokenizer、CPU 推理与采样）与 `components/user/yllm-test`；
  `profiles/yllm-mono-qemu/system.yml` 已能加载真实 LLM 模型完成
  prefill/采样（QEMU 上较慢）。
- **UI/交互**：`yui-shell`、`yui-app`、`xserver`/`xclient`、console/shell，
  可用于展示 Agent 应用或至少提供串口验证闭环。

注意：`yllm-test` 是单进程推理验证，不是多 Agent/多服务的 AIOS。

---

## 4. 当前缺口（重点）

### 4.1 已有但仍是 `status: planned` 的 AI/Agent 契约

以下目录目前只有 `component.yml` 契约（无 `src/` 实现，不可构建）：

- `components/services/agent/component.yml` → `agent.v1`（依赖 `know.v1`、`ai.v1`）
- `components/services/ai/component.yml` → `ai.v1`（依赖 `policy.v1`）
- `components/services/llm/component.yml` → `llm.v1`（依赖 `ai.v1`）
- `components/services/know/component.yml` → `know.v1`（依赖 `fs.v1`）
- `components/services/embed/component.yml` → `embed.v1`（依赖 `ai.v1`）
- `components/services/vision/component.yml` → `vision.v1`（依赖 `ai.v1`）
- `components/services/store/component.yml` → `store.v1`
- `components/services/learn/component.yml` → `learn.v1`

这些契约需要先统一命名、接口粒度、依赖方向与 capability 边界（例如 `llm`
是否应直接依赖 `ai`，还是由 AIOS 网关层组合），再挑最小集合实现。

### 4.2 AIOS 架构图里完全缺失的组件

图中右侧 AIOS Kernel 目前没有对应实现的组件/契约：

- **AIOS System Call 网关**：统一 `aios.v1` 请求分发（推理、Agent、上下文、
  工具、记忆、访问检查），是图中 AIOS Kernel 与 SDK 之间的入口。
- **Agent Scheduler**：Agent 生命周期、任务队列、优先级/时间片、取消、
  与会话/进程绑定；建议附 `agent-sched.v1`。
- **Context Manager**：对话上下文、窗口裁剪、摘要、序列化；`context.v1`。
- **AIOS Memory Manager**：会话记忆、长期记忆、检索接口；`memory.v1`。
- **Tool Manager**：工具注册表、schema/参数校验、调用超时/结果截断、
  权限检查与租约；`tool.v1`。
- **Access Manager（AI 语义层）**：Agent→模型/工具/文件/网络的能力策略，
  与现有 `policy`/`audit`/`identity`/cap 的衔接层；先评估是否只需配置与
  策略映射，避免重复造服务。
- **Storage Manager（AI 语义层）**：模型盘、轨迹、上下文快照等对象的
  存放布局；先复用 VFS + OAFS2/ext2 模型盘，不急于独立组件。
- **LLM 服务封装**：把 `yllm` 核心封装为可多客户端访问的 EL0 `system/llm`
  （或同类入口）+ `services/llm` 核心，包含模型加载、token 流式返回、
  请求取消/限流。
- **AIOS-Agent SDK**：用户态库，封装 `aios.v1` 调用与 OS 文件/网络/输入访问。
- **5 个 Agent 应用**：Travel / Rec / Coding / Math / Narrative；先用
  确定性规则或 mock 模型验证路由，再接真实 LLM。

### 4.3 其他前置缺口

- **网络/工具适配**：`net`/`tcpip`/`tls`/`usb` 等仍为 planned，早期案例的
  Rec/Travel 工具先用本地文件、串口或 mock 工具，不依赖完整网络栈。
- **测试与 profile**：尚无 `profiles/aios-qemu/system.yml` 与对应验证断言。
- **模型/性能策略**：真实 LLM 在 QEMU 上启动慢、占用大；CI 默认路径应有
  确定性 mock LLM，真实模型作为可选/慢速验证。

---

## 5. 目标组件与依赖草图（暂定，未创建）

为控制规模，优先只实现最小闭环，不一次铺满所有 planned 契约。

```text
Application (EL0 apps)
  agent-travel / agent-rec / agent-coding / agent-math / agent-narrative   [缺失]
  agent-sdk (用户库)                                                        [缺失]
        │
        ▼
AIOS Gateway (EL0 service)
  system/aios + services/aios (aios.v1)                                     [缺失]
        ├── LLM Core ──► system/llm + services/llm (llm.v1) + yllm          [核心已有/服务缺失]
        ├── Agent Scheduler (agent-sched.v1)                               [缺失]
        ├── Context Manager (context.v1)                                   [缺失]
        ├── Memory Manager (memory.v1)                                     [缺失]
        ├── Tool Manager (tool.v1)                                         [缺失]
        ├── Access Manager ──► policy / audit / identity / cap             [基础已有]
        └── Storage Manager ──► vfs + ext2/oafs/fat32                      [基础已有]
        │
        ▼
OS Kernel: sched/process + pmm/mmu/aspace + vfs + drivers + syscall      [已有]
```

约定：

- 组件目录遵循现有结构：接口核心放 `components/services/<id>`，EL0 服务入口
  放 `components/system/<id>`；不使用 `-service` 后缀。
- ABI 使用紧凑 `oa_*_wire` / `MK_EP_*` 风格，能力检查仍由 kernel cap +
  service endpoint rights + `policy` 二次校验完成。
- 暂不合并 `agent`/`ai`/`llm`/`know` 等旧 planned 契约；先在实施前做一次
  接口评审，标清保留、重构或废弃。

---

## 6. 分阶段计划

### P0 · 契约与边界评审（先不写实现）

- 梳理现有 8 个 planned AI 契约（`agent/ai/llm/know/embed/vision/store/learn`）
  与图中管理器的对应关系，删除/合并重复抽象，固定 v0.1 接口草案，暂定：
  `aios.v1`、`llm.v1`、`agent.v1`、`agent-sched.v1`、`context.v1`、
  `memory.v1`、`tool.v1`；`know/embed` 作为后续检索增强，不进入首版。
- 明确 AIOS 服务运行在 EL0，列出每个服务的 endpoint/rights、可访问 OS 能力、
  `policy` 动作名称与审计事件。
- 产出：接口清单与状态表（本 README 更新即可），不新增可构建 profile。

### P1 · `aios-qemu` 最小闭环（Mock LLM + 串口验证）

- 新增 `profiles/aios-qemu/system.yml`：ARM64 QEMU（复用 `arm64-virt-qemu`
  / `identity-qemu` 底座）+ console/串口日志，不先接图形界面。
- 实现最小组件集合（控制在 5–7 个新组件/服务）：
  - `system/aios` 网关 + `services/aios`
  - `services/llm` 的 mock 后端（固定延迟/固定响应，可配置错误）
  - `services/agent` + `system/agent` 基础任务执行（可含最小调度）
  - `services/context` + `services/tool`（RAM 上下文、本地工具白名单）
  - `services/memory` 可先用 VFS 上简单键值文件或并入 context
- 启动 2 个测试 Agent（例如 Math + Travel）：一个走非 LLM 文件/计算路径，
  一个走 LLM 路径，验证错误工具调用被 `policy`/Access Manager 拒绝。
- 验证断言示例（稳定日志）：
  `[aios] ready`、`[aios] llm mock ok=1`、`[agent-math] result ok=1`、
  `[agent-travel] tool denied=1`、`[tool] audit ok=1`、
  `osa run --system aios-qemu` 全部通过。

### P2 · 接入真实 LLM（yllm）

- 将 `thirdparty/yllm` 封装进 `services/llm` + `system/llm`：模型盘使用现有
  OAFS2 `model.llf`/vocab 方式（参考 `profiles/yllm-mono-qemu`），提供
  load/prompt/prefill/decode/采样接口；保留 P1 mock 配置用于 CI。
- 验证 `[llm] model ok=1`、`[llm] prefill ok=1`、`[llm] generated tokens=...`；
  控制 timeout，或单独慢速 profile，避免拖慢常规回归。

### P3 · Context / Memory / Tool / Access 完整化

- Context 管理：会话创建、上下文裁剪/摘要、持久化到 VFS 并重启恢复。
- Memory 管理：最小长期记忆读写与检索；`know/embed` 视需要再接入，首版可
  用朴素字符串检索。
- Tool 管理：工具 schema 注册、参数校验、调用结果缓存/超时、按 cap/policy
  允许/拒绝，审计记录。
- Access 管理：把 Agent→模型/工具/文件/网络动作接入 `policy` + `audit` +
  进程 uid/session，验证越权工具调用被拒。
- 多 Agent 调度：至少两个 Agent 并发/排队执行，验证取消/失败隔离。

### P4 · 5 个 Agent + Agent SDK + 可选 UI/自动生成

- 提供 `agent-sdk` 用户库与 5 个示例 Agent（Travel/Rec/Coding/Math/Narrative）；
  Rec/Travel 的网络工具可先用本地 stub，待 net/tcpip/TLS 就绪再替换。
- 可选：在 `yui-shell` 中挂一个 Agent 面板展示选中 Agent/工具日志。
- 可选：把架构图整理为 `architecture.yml` 中间描述，增加 `osa plan`
  子命令将其校验/映射为 profile 草案；仍坚持确定性生成与测试驱动，
  不做“图片→任意内核代码”的黑盒承诺。

---

## 7. 预期 profile 形态（草案，暂不创建）

```yaml
# 仅为规划示意，当前不存在
apiVersion: osa/v0
kind: System
metadata:
  name: aios-qemu
  version: 0.1.0
  description: "AIOS 最小案例：OS Kernel + EL0 AIOS managers + mock/yllm LLM"
family: microkernel@0.1
target: qemu
platform: arm64-virt-qemu
toolchain: aarch64-none-elf

verify:
  kind: image
  timeout: 120
  expect:
    - "[aios] ready"
    - "[aios] llm mock ok=1"
    - "[agent-math] result ok=1"
    - "[agent-travel] tool denied=1"
    - "[tool] audit ok=1"

assembly:
  domains:
    kernel: { kind: kernel, entry: microkernel }
  instances:
    # OS Kernel 复用现有组件 ...
    # AIOS managers 作为 EL0 服务/实例：
    aios:    { component: aios, domain: service }
    llm:     { component: llm, domain: service }
    agent:   { component: agent, domain: service }
    context: { component: context, domain: service }
    memory:  { component: memory, domain: service }
    tool:    { component: tool, domain: service }
    access:  { component: access, domain: service }
  apps:
    # agent-math / agent-travel 等 EL0 应用 ...
```

---

## 8. 边界与风险

| 风险 | 处理 |
|---|---|
| 把 AIOS 管理器塞进内核导致内核膨胀/崩溃面变大 | 全部作为 EL0 服务 + cap/policy，OS Kernel 保持最小 |
| 一开始实现所有 planned AI 契约与 5 个 Agent | 先 P0 契约评审 + P1 最小闭环，`know/embed/vision` 延后 |
| QEMU 真实 LLM 慢、偶发超时 | CI 默认 mock；真实模型单独慢速 profile 并放宽 timeout |
| Agent 工具调用越权（文件/网络/键鼠） | 工具只能通过 Access Manager/cap 调用，默认拒绝，审计留痕 |
| “架构图自动生成内核”预期失控 | 只承诺结构化映射与确定性 profile/assembly 生成；不宣称通用图片→内核 |
| 网络/外部工具尚未就绪 | P1/P2 用本地文件/串口/mock 工具闭环，网络能力后接 |
| `services/agent` 等旧契约与 AIOS 图重复 | P0 统一评审，避免同一接口多套 provider |

---

## 9. 完成标准（案例验收）

- [ ] P0：AIOS 相关接口/组件清单定稿，明确 implemented/planned 状态
- [ ] P1：`profiles/aios-qemu/system.yml` 可 `osa validate` / `osa run`
- [ ] P1：日志证明非 LLM 与 LLM 两条路径、工具拒绝、审计记录
- [ ] P2：真实 `yllm` 推理服务可加载模型并完成 prefill/采样（可选慢速）
- [ ] P3：上下文/记忆可持久化恢复，多 Agent 调度与权限拒绝可验证
- [ ] P4：SDK + 5 个 Agent 示例可运行；可选 UI/架构图规划器
- [ ] 文档写明边界：EL0 服务化 AIOS、非通用图片→内核生成器

---

## 10. 相关文件

- 架构图：`examples/16-aios-architecture/architecture.png`
- 现有 LLM 集成参考：`profiles/yllm-mono-qemu/system.yml`、
  `components/thirdparty/yllm/component.yml`、`components/user/yllm-test/`
- 现有 planned 契约：`components/services/{agent,ai,llm,know,learn,embed,vision,store}/component.yml`
- 基础能力：`docs/system/IDENTITY.md`、`docs/system/SERVICE.md`、
  `components/runtime/service-core/`、`components/kernel/cap/`
- Profile/装配说明：`profiles/README.md`、`docs/ARCHITECTURE.md`、
  `docs/FLOW.md`
- 相关示例：`examples/07-product-to-os/README.md`、
  `examples/15-service-capability/README.md`

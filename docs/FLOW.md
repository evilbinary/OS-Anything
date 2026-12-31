# 端到端流程：从一句话到一台 OS

本文回答一个问题：**`components/`、`system/`、`profiles/`、`harness/` 到底怎么串起来？**

---

## 0. 总览

```
用户 / Agent
   │  osa ...
   ▼
harness/osa ──────────────────────────────────────────────┐
   │ 读                                                     │
   ├─ components/<id>/component.yml （运行 + 可选 teaching）   │
   ├─ system/families/<id>/family.yml （OS 实现）            │
   ├─ profiles/<id>/system.yml     （具体系统）              │
   └─ contracts/*.schema.yml       （校验）                  │
   │                                                        │
   ├─ 1. validate    schema + 语义检查                       │
   ├─ 2. resolve     toolchain + provides/requires + 版本 + target + ABI │
   ├─ 3. glue        按 family 生成接线                      │
   ├─ 4. build       toolchain.build                        │
   ├─ 5. run         host / qemu / metal                    │
   ├─ 6. verify      suites → metrics + evidence             │
   ├─ 7. events      build/run/verify/hint/diff/explain      │
   └─ 8. teach       concepts → mastery → next hint          │
   ▼                                                        │
out/<system>/<version>/<target>/                             │
   ├─ image / binary                                         │
   ├─ system.lock.yml                                       │
   └─ verify.json                                           │
```

一句话：**YAML 描述意图，contract 校验，resolver 解析，family 决定接线，harness 执行，verify 给证据，teach 给下一步。**

---

## 1. 场景 A：学一个组件（带 teaching）

### 1.1 发现

```bash
osa seeds
# sched    调度        easy/medium/hard   provides sched.v1
# paging   页面置换    easy/medium/hard   provides vm.paging.v1

osa component sched
# 查看单个组件的描述、实现、接口与教学概念
```

`osa seeds` 只读 `components/*/component.yml` 里有 `teaching` 的组件；`osa list` / `osa components` 列出完整目录。本地 Hub 已支持 `osa hub` / `osa install`（远程生态仍在演进），但仍不会替代 `osa seeds` 的教学索引。

### 1.2 初始化

```bash
osa init sched --dir my-sched --toolchain native
cd my-sched
```

内部：

```
复制 components/core/sched + components/_base → my-sched/
写 .osa/project.yml 与 .osa/state.yml
```

### 1.3 看状态

```bash
osa status --json
```

```json
{
  "ok": true,
  "command": "status",
  "seed": "sched@0.1.0",
  "data": {
    "component": "sched@0.1.0",
    "passed": 0,
    "total": 4,
    "concepts": ["latency", "fairness", "throughput"],
    "next": "hint"
  }
}
```

`status` 读三样东西：

- `component.yml` 的 `teaching`：概念、难度、verify 套件；
- `.osa/state.yml`：最近一次 run、hint 次数；
- `runs/<id>/verify.json`：上次结果。

### 1.4 要提示

```bash
osa hint --level 1
# 先别改数据结构。先看 FIFO 在 bursty 负载下谁被饿死。

osa hint --level 2
# 公平性差通常是因为长任务一直占着 CPU。考虑时间片或虚拟运行时间。

osa hint --level 3
# 伪代码：维护 vruntime，每次选最小的；tick 时累加权重。
```

内部：`teach/hints.py` 读概念图 + 失败套件 + hint 历史，按层级返回，并记录使用次数。

### 1.5 构建、运行、验证

```bash
osa build
# 读 toolchain.build → ya -b sched / make
# 产物：build/

osa run
# 启动 runner（sim 或 qemu）
# 产物：runs/<run_id>/serial.log + trace.json

osa verify --json
# 读 component.yml.teaching.verify.suites
# 跑 correctness / fairness / latency / holdout
# 产物：runs/<run_id>/verify.json
```

```json
{
  "ok": false,
  "command": "verify",
  "run_id": "run_01J...",
  "data": {
    "suites": [
      { "id": "correctness", "ok": true, "concepts": ["scheduling"] },
      {
        "id": "fairness",
        "ok": false,
        "metrics": { "jain_index": 0.62, "target": 0.90 },
        "evidence": ["trace.json#L120"],
        "concepts": ["fairness"]
      }
    ],
    "next": "hint"
  }
}
```

### 1.6 改、再看

```bash
osa diff          # git diff
# 编辑 src/sched.rs
osa build && osa run && osa verify --json
osa status        # 1/4 → 3/4；公平性仍差
```

### 1.7 通过后解释

```bash
osa explain
# Tutor：用你自己的话解释，为什么这个策略在 bursty 负载下更公平？
# 对照概念图找缺口，更新 mastery。
```

**闭环**：

```
status → hint → edit → build → run → verify → diff → explain
```

---

## 2. 场景 B：组装一个 system

### 2.1 profile 声明

`profiles/learning-os/system.yml`：

```yaml
apiVersion: osa/v0
kind: System
metadata:
  name: learning-os
  version: 0.1.0

family: sim@0.1
target: host

components:
  sched: sched@0.1.0
  paging: paging@0.1.0

policy:
  network: deny
```

### 2.2 组装

```bash
# 只打印解析结果：target/family/platform/interfaces/components/drivers
osa plan profiles/learning-os/system.yml

osa compose profiles/learning-os/system.yml --build
```

内部按顺序：

1. **加载 family**：`system/families/sim/family.yml`
   - `interfaces: { sched: sched.v1, paging: vm.paging.v1 }`
   - `toolchains: [native, mainstream]`
   - `build.kind: sim-bundle` → 选 sim adapter
   - `build.boot`（boot-image 时）→ 加载 `role: boot` 的 component
   - 逐个加载 `system/shared/abi/<id>.yml` 或 `system/shared/drivers/<id>.yml`，校验接口定义
2. **选择 toolchain**：`toolchain: native`
   - 加载 `toolchains/native/toolchain.yml`（C11 + yymake + YUI）
   - 检查 family 接受它、component 的 `language` 匹配、模板存在
3. **解析组件**：`sched@0.1.0`、`paging@0.1.0`
   - `sched` provides `sched.v1` ✅
   - `paging` provides `vm.paging.v1` ✅
4. **检查 target**：family 支持 `host`，component 支持 `host` ✅
5. **检查 ABI**：`sim-call.v1` ✅
6. **检查依赖**：每个 component 的 `requires` 都必须有 provider（当前 sched/paging 都是空）
7. **生成胶水计划**：
   - `sim`：模块链接进一个进程，直接调 vtable；
   - `microkernel`：每个 component 变成服务，生成 IPC 端点与能力授予。
8. **写 lock**：`out/learning-os/0.1.0/host/system.lock.yml`
9. **`--build`**：按 `family.build.kind` 选 adapter：
   - `sim-bundle`：生成 host 组件二进制 + `sim.exe` 单入口 launcher（`--implementation default|baseline`）；
   - `boot-image`：生成 x86_64 UEFI unikernel（`learning-os-qemu`）；
   - `firmware-image`：生成多架构 QEMU/metal 镜像（baremetal / monolithic / microkernel；ELF、UEFI PE/COFF、SD 卡镜像等）；
   - `wasm-bundle`：生成浏览器/Node 运行的 WebAssembly bundle（`musl-sim-web` 输出 `web/` + `os.wasm` + `index.html` + `run.cjs`）；
   - `vm-image` / `cluster-bundle` 仍为占位 adapter。
10. **输出**：`plan.yml`、`system.lock.yml`、目标产物目录（`sim/`、`qemu/image/`、`metal/image/` 等）
11. **sim launcher**：生成 `sim*/sim.exe`，支持 `list` 和 `sim <component> ...`
12. **没有该实现的组件**明确 skip，不拿别的实现充数；官方组件包可通过 `osa install` 从本地 Hub 安装。

### 2.3 跑起来

```bash
# 一条命令：compose --build + verify
osa run --system learning-os

osa run-system out/learning-os/0.1.0/host/sim
# 或：osa run-system out/learning-os/0.1.0/host --component sched --workload bursty

# 单入口 launcher
out/learning-os/0.1.0/host/sim/sim.exe list
out/learning-os/0.1.0/host/sim/sim.exe sched --workload bursty --seed 1 --json
```

`sim/manifest.yml` 记录了每个组件的实现、二进制和 smoke 结果；`osa run-system` 读它来跑。
`osa verify-system` 会按每个组件的 `teaching.verify.suites` 跑完整验证，并写 `sim/verify.json`。

### 2.4 lock 长什么样

```yaml
apiVersion: osa/v0
system: learning-os
version: 0.1.0
target: host
family: sim@0.1.0
toolchain: native@0.1.0
interfaces:
  sched.v1: 1.0.0
  vm.paging.v1: 1.0.0
  fs.v1: 1.0.0
resolved:
  sched:
    component: sched
    version: 0.1.0
    implementation: default
  paging:
    component: paging
    version: 0.1.0
    implementation: default
```

有了 lock，同一个 profile 在任何机器上都能构建出同一个系统。

---

## 3. 场景 C：对比 baseline/default 与 C/Rust

```bash
# baseline vs default
osa compose profiles/learning-os/system.yml --build --implementation baseline
osa compare \
  out/learning-os/0.1.0/host/sim-baseline \
  out/learning-os/0.1.0/host/sim \
  --component sched --workload bursty

# C vs Rust
osa compare \
  out/learning-os/0.1.0/host/sim \
  out/learning-os-rust/0.1.0/host/sim \
  --component sched --workload bursty
```

输出：

```
sched (bursty):
  max_wait_ms                     7.0 ->          7.0  (+0.0000)
  p99_latency_ms                 37.0 ->         37.0  (+0.0000)
  throughput                  216.216 ->      216.216  (+0.0000)
```

C 和 Rust 实现同一套 `sched.v1`，指标一致。
如果有差异，说明移植改变了策略语义——这正是 compare 要抓的。

## 4. 场景 D：把差异变成问题

```bash
osa tutor out/learning-os/0.1.0/host/sim \
  --baseline out/learning-os/0.1.0/host/sim-baseline
```

输出：

```
sched (bursty):
  improved  max_wait_ms: 32.0 -> 7.0
  improved  avg_latency_ms: 31.0 -> 7.0
  regressed p99_latency_ms: 33.0 -> 37.0
  question: max_wait_ms 从 32.0 变成 7.0，但 p99_latency_ms 从 33.0 变成 37.0。为什么会有这个 trade-off？
  next: 把 quantum 从 1 改到 4，再 compare；观察 throughput 和 p99 的变化。
```

Tutor 会自动挑差异最大的 workload：`sched` 用 `bursty`，`paging` 用 `hot-cold`。

---

## 4. 内部数据流

```
component.yml / family.yml / system.yml
        │
        ▼
contracts/*.schema.yml  ── validate ──▶ 错误：文件:行号 + 字段路径 + 修复建议
        │
        ▼
resolver
  ├─ provides/requires 图
  ├─ 版本范围
  ├─ target 支持
  ├─ ABI 兼容
  └─ 冲突检测（一个接口一个 provider）
        │
        ▼
glue generator（按 family）
  ├─ sim: 直接调用 / 单进程
  ├─ microkernel: IPC 端点 / 能力 / 服务启动顺序
  └─ metal: 驱动选择 / 设备树/ACPI
        │
        ▼
builder（toolchain.build）
        │
        ▼
runner（host / qemu / metal）
  └─ serial.log / trace.json
        │
        ▼
verifier（suites）
  ├─ unit / property（宿主）
  ├─ benchmark（sim/qemu）
  ├─ boot（qemu/metal）
  └─ holdout（防过拟合）
        │
        ▼
events.jsonl
  └─ build / run / verify / hint / diff / explain
        │
        ▼
teach
  ├─ concepts：失败映射到概念
  ├─ mastery：曝光/回忆/迁移/误解
  └─ next：下一步 hint 或练习
```

---

## 5. 文件与产物

### 5.1 一个学习者项目

```
my-sched/
├─ component.yml
├─ .osa/
│  ├─ state.yml
│  └─ events.jsonl
├─ runs/<run_id>/
│  ├─ serial.log
│  ├─ trace.json
│  └─ verify.json
├─ build/
├─ src/
├─ tests/
└─ guides/
```

### 5.2 一个组合系统

```
out/learning-os/0.1.0/host/
├─ system.lock.yml
├─ image / binary
├─ serial.log
├─ trace.json
└─ verify.json
```

QEMU/metal 镜像会额外包含可运行的 QEMU 脚本、磁盘/固件镜像和验证清单；例如
`out/sc8280xp-microkernel-qemu/0.1.0/qemu/image/` 与
`out/sc8280xp-microkernel/0.1.0/metal/image/`。本地 Hub 包位于
`hub/<name>-<version>-src.tar.gz` 及同名 `.sha256` 侧车。

---

## 6. 失败怎么处理

| 失败 | 谁发现 | 返回 |
|---|---|---|
| YAML 拼错 | `validate` | 文件:行号 + 字段路径 |
| 缺工具链 | `build` | `OA_TOOLCHAIN_MISSING` + `osa doctor` |
| 编译错 | `build` | 编译器原始输出 + 行号 |
| 启动黑屏 | `run` | `serial.log` + 最后一条日志 |
| 验证失败 | `verify` | 失败套件 + 指标 + 证据 + 概念 |
| 接口不匹配 | `compose` | 缺哪个 `provides`，可选替代 |
| target 不支持 | `compose` | 支持列表 |
| 一个接口多个 provider | `compose` | 冲突双方 + 选择建议 |

原则：**失败要响，不静默降级。**

---

## 7. 关键契约

| 文件 | 决定什么 |
|---|---|
| `component.yml` | 组件运行契约 + 可选 `teaching`（空白、概念、验证） |
| `toolchain.yml` | 语言 + 构建 + UI：怎么构建、怎么跑、用哪个框架 |
| `interface.yml` | 组件 ABI：类型、方法、不变量、conformance |
| `family.yml` | 一种 OS 实现接受哪些接口/工具链、支持哪些 target、ABI 是什么 |
| `system.yml` | 这一次要拼什么：family + toolchain + components + apps + policy + target |
| `verify.json` | 结果是否可信：suites + metrics + evidence + concepts |
| `system.lock.yml` | 可复现：精确版本 + 哈希 |

**这几个文件就是“串起来”的骨架。**

---

## 8. Agent 循环

Agent 不需要 REPL，只需要稳定 JSON：

```bash
osa status --json
osa hint --level 1 --json
# 编辑 blank.file
osa build --json
osa run --json
osa verify --json
osa diff --json
osa explain --json
```

规则：

- 先 `status`，不要猜。
- 只改 `blank.file`，不改 `_base`/`contracts`。
- 失败先看 `data.concepts`，再看 `data.suites`。
- 通过后必须 `explain`，否则不算掌握。
- 不为通过测试而改测试。

---

## 9. 一句话

**Seed 提供空白，Family 提供接线，Profile 提供选择，Harness 提供反馈，Contract 保证它们能拼在一起。**

# OS-Anything 架构

版本：v0.4（contract + family + seed + profile + harness）
状态：实现态（2026-12-30 与当前仓库同步；设计目标与已落地能力分别标注）
关联：[FLOW](FLOW.md) · [STATUS](STATUS.md) · [COMPONENT](../components/README.md) · [HARNESS](../HARNESS.md)

---

## 0. 摘要

OS-Anything 是一个 **用 AI Agent 写任意 OS** 的平台。

它不交付“一个 OS”，而交付一套 **可组装的系统矩阵**：

```
contract   固定最小规则（boot / service / capability / verify）
family     多个 OS 实现（sim / unikernel / microkernel / monolithic / exokernel / rtos / baremetal / multikernel / hypervisor / wasm / distributed）
component   一个可运行实现（provides/requires + implementations）
seed        组件里的可选教学段（blank/hints/verify）
profile     一次具体的系统选择（family + components + apps + policy + target）
harness    osa：build / run / verify / compose / compare / teach
hub        组件/系统源码包的打包、校验、索引与本地安装（本地 v0.5 已落地）
```

核心主张：

1. **固定契约，不固定实现。** 否则 OS-Anything 变成 OS-One。
2. **Teaching 是课程，System 是毕业设计。** 学习者从空白走到组装。
3. **验证必须有证据。** 没有 metrics/trace/diff 的 pass 不算学会。
4. **Agent 是一等用户。** CLI/JSON 是 API，REPL/MCP 是皮肤。
5. **本地优先。** Hub 可选，断网也能 build/run/verify。

> 当前落地快照（2026-12-30）：仓库有 363 个组件、79 个接口、42 个 profile、24 个平台、11 个 family；`sim` / `baremetal` / `microkernel` / `monolithic` / `unikernel` 均有可构建与验证的 profile（见 [STATUS.md](STATUS.md)）；`hub/` 中是 250+ 个源码包与静态检索站点。

---

## 1. 目标与非目标

### 1.1 目标

| 目标 | 可度量标准 |
|---|---|
| 可发现 | `osa list` 能看到组件与描述，`osa seeds` 能看到教学概念、难度、依赖 |
| 可运行 | `osa init` 到第一次 `osa run` < 5 分钟 |
| 可验证 | 每次 `verify` 有 metrics + evidence + concepts |
| 可组合 | 多个 component 能按 `provides/requires` 拼成 system |
| 可比较 | 同一 workload 能对比 family/profile |
| 可教学 | `status`/`hint`/`explain` 能指出概念缺口 |
| 可移植 | 同一 profile 能目标 host / qemu / metal |
| 可复现 | `system.lock.yml` 固定版本与哈希 |

### 1.2 非目标（v0.1）

- 一次支持所有 family。
- 生成内核驱动。
- 兼容 Linux 二进制。
- 云端托管每个人的 OS。
- 无验证的代码生成。

---

## 2. 核心概念

| 概念 | 定义 | 谁维护 | 变化频率 |
|---|---|---|---|
| **Contract** | 所有 family/component/profile 必须遵守的最小规则 | 核心 | 慢 |
| **Toolchain** | 语言 + 构建系统 + 应用框架的组合预设 | 核心/社区 | 中 |
| **Family** | 一种 OS 实现：启动、内核/服务模型、ABI、target | 核心/社区 | 中 |
| **Component** | 一个可运行实现：provides/requires + implementations | 作者/社区 | 快 |
| **Seed** | 组件里的可选 `teaching` 段：空白、概念、提示、验证 | 作者/社区 | 快 |
| **Profile** | 一个具体系统的选择：family + components + apps + policy | 用户 | 快 |
| **Harness** | `osa` 的命令、后端、教学引擎 | 核心 | 中 |
| **Hub** | 组件/系统源码包的打包、校验、索引与本地安装 | 社区 | 快 |

> **Contract 是宪法，Family 是政体，Component 是零件，Seed 是习题，Profile 是这一届政府。**

---

## 3. 分层

```
┌──────────────────────────────────────────────────────────────┐
│ hub/        OSHub：源码包、校验、索引、搜索与本地安装           │
├──────────────────────────────────────────────────────────────┤
│ harness/    osa：validate / resolve / build / run / verify    │
│             compose / compare / hint / explain / status       │
├──────────────────────────────────────────────────────────────┤
│ profiles/   具体系统：family + components + apps + policy + target │
├──────────────────────────────────────────────────────────────┤
│ components/ 组件：sched / paging / fs / block ...              │
├──────────────────────────────────────────────────────────────┤
│ system/     families/（sim / microkernel / ...）               │
│             shared/（abi / libs / drivers / tools）            │
├──────────────────────────────────────────────────────────────┤
│ hardware    host（sim）· qemu · metal                         │
└──────────────────────────────────────────────────────────────┘
```

---

## 4. Contract：固定的是什么

Contract 只固定 harness 需要的东西，不固定实现：

| 契约 | 内容 |
|---|---|
| **Boot** | 怎么从构建产物到“服务就绪” |
| **Service** | 怎么暴露/消费接口（函数调用 / IPC / 能力） |
| **Capability** | 谁能对什么做什么（租约/权限） |
| **Verify** | 怎么判定通过：suites、metrics、evidence |
| **Compose** | 怎么声明 provides/requires、版本、target、ABI |

文件：

- `system/shared/abi/*.yml`：内核/系统级接口定义（YAML）
- `system/shared/drivers/*.yml`：硬件驱动协议（block/serial/irq-controller/timer）
- `contracts/interface.schema.yml`：接口的 schema
- `contracts/*.schema.yml`：其他 YAML schema
- `harness/verify/contract/`：所有 family 必须通过的 conformance tests

### 4.1 Interface YAML

每个组件接口一个文件，例如 `sched.v1.yml`：

```yaml
apiVersion: osa/v0
kind: Interface
id: sched.v1
version: 1.0.0
status: stable
summary: 调度器接口
types:
  task:
    kind: struct
    fields:
      - { name: id, type: i32 }
      - { name: remaining, type: i32 }
methods:
  - name: sched_pick_next
    inputs:
      - { name: now, type: i32 }
      - { name: current, type: i32 }
    output: i32
    invariants:
      - result == -1 or (0 <= result < n)
      - result >= 0 时 tasks[result].remaining > 0
compatibility:
  abi: function-call
  languages: [c, rust]
```

规则：

- component 的 `provides` / `requires` 必须引用已定义接口；
- family 的 `interfaces` 是“插槽 → 接口 id”；
- 接口 major 变化必须升版本（`sched.v1` → `sched.v2`）；
- v0.1 以 YAML 为事实源，后续从它生成 C 头文件 / Rust trait。

---

## 5. Family：多个实现

> 接线模型：接口 ABI 固定为 `function-call`，`binding` 描述调用如何到达实现，
> `delivery` 描述部署形态。详见 `docs/adr/0001-function-call-bindings.md`。
> 组件运行环境与 capability 分组见 `docs/system/RUNTIME.md`。

| family | 组合方式 | build.kind | binding | delivery | 状态 |
|---|---|---|---|---|---|
| `sim` | 进程级 | `sim-bundle` | n/a | `process` | stable |
| `unikernel` | 链接级 | `boot-image` | `direct` | `library` | experimental（x86_64 UEFI QEMU 已跑通） |
| `microkernel` | 服务级 | `firmware-image` | `ipc` | `service` | experimental（QEMU 多架构与 metal UEFI 已跑通） |
| `monolithic` | 内核内 | `firmware-image` | `direct` | `library` | experimental（QEMU ARM64/RISC-V 已跑通） |
| `baremetal` | 单地址空间 | `firmware-image` | `direct` | `library` | experimental（QEMU 多架构与 metal 固件已跑通） |
| `exokernel` | 库级 | `boot-image` | `direct` | `library` | planned |
| `rtos` | 静态任务 | `boot-image` | `direct` | `library` | planned |
| `multikernel` | 多核消息 | `boot-image` | `message-passing` | `service` | planned |
| `hypervisor` | VM | `vm-image` | `vm` | `module` | planned |
| `wasm` | WASM 模块 | `wasm-bundle` | `wasm-import` | `module` | experimental（`musl-sim-web`） |
| `distributed` | 多节点 RPC | `cluster-bundle` | `rpc` | `process` | planned |

每个 family 提供：

```
system/families/<id>/
├─ family.yml        # abi / boot / targets / interfaces / build
├─ README.md         # 设计取舍、适用场景
└─ ...               # boot/kernel/servers/apps，按需生长
```

**不要一开始做五个 family。** 先 `sim` + `microkernel`，contract 稳定后再加。

### 5.1 build.kind：family 决定怎么接线

`family.yml` 不只声明接口，还声明**怎么构建/接线**：

```yaml
# sim
build:
  kind: sim-bundle
  launcher: dispatcher
  layout: component-binaries
```

```yaml
# microkernel
build:
  kind: firmware-image
  runtime: runtime-c
  binding: ipc
  delivery: service
```

harness 不硬编码某个 family 的构建逻辑，而是按 `build.kind` 分发：

| kind | adapter | 产物与状态 |
|---|---|---|
| `sim-bundle` | `harness/osa/families/sim.py` | host 组件二进制 + `sim.exe` dispatcher |
| `boot-image` | `harness/osa/families/boot_image.py` | x86_64 UEFI unikernel（`learning-os-qemu`）；其他 topology/架构待实现 |
| `firmware-image` | `harness/osa/families/firmware_image.py` | 多架构 QEMU 与 metal 镜像（arm64 / arm / riscv32 / riscv64 / xtensa / x86 / x86_64；ELF / UEFI PE-COFF / SD 卡镜像 / 裸机固件） |
| `wasm-bundle` | `harness/osa/families/wasm_bundle.py` | WebAssembly 浏览器/Node bundle（真实 musl 1.2.5 wasm32 移植 + `libuser/backend/wasm`，当前 `musl-sim-web`） |
| `vm-image` / `cluster-bundle` | 占位 adapter | 返回未实现 |

所以：

- `sim` family 的 dispatcher/launcher 是 **family 语义**，不是 harness 特例；
- `microkernel` family 产出 firmware image（内核 + 嵌入 EL0 服务），由 `init` + service manager 接管；
- `monolithic` / `baremetal` 也产出 firmware image：内核与组件直接链接，EL0 用户镜像按 profile 嵌入；
- 新增 family 时，写 `family.yml` + 对应 adapter，而不是改 `system_builder.py`。

### 5.2 Boot：role: boot 的 component

Boot **也是 component**，但它的 `role` 是 `boot`：

- 它是构建期/平台入口，不是 `init` 启动的 runtime service；
- 它仍然进 `components/boot/`、Hub、签名、版本、语言/工具链体系；
- `osa list` / `osa components` 能看到它，`osa seeds`（可教学组件）不会列它。

```yaml
# components/boot/boot-uefi/component.yml
apiVersion: osa/v0
kind: Component
id: boot-uefi
role: boot
language: c
targets: [qemu, metal]
toolchains: [native]
provides: [boot.uefi]
architectures: [x86_64, arm64]
entry: pe-coff
topologies: [kernel-stub, combined]
firmware: uefi
artifacts: [BOOTX64.EFI, BOOTAA64.EFI]
```

`family.yml` 选择 boot component + topology：

```yaml
build:
  kind: boot-image
  boot: boot-uefi
  topology: kernel-stub
  binding: ipc
  delivery: service
```

| boot component | 架构 | entry | 支持的 topology |
|---|---|---|---|
| `boot-uefi` | x86_64 / arm64 | `pe-coff` | `kernel-stub`, `combined` |
| `boot-multiboot` | x86_64 | `elf` | `kernel-stub` |
| `boot-uboot` | arm64 / riscv64 | `fit` | `separate-loader`, `payload` |
| `boot-opensbi` | riscv64 | `sbi` | `payload` |

四个 topology：

| topology | 含义 |
|---|---|
| `separate-loader` | bootloader 与 kernel 分离 |
| `kernel-stub` | boot stub 在 kernel 镜像里（EFI stub / multiboot header） |
| `combined` | boot + kernel + app 合成一个镜像（unikernel） |
| `payload` | 固件/引导器加载 payload（OpenSBI、U-Boot FIT） |

规则：

- `boot_image` adapter 读 `family.build.boot`，加载对应 component，检查 `role: boot` 和 `topology`；
- `family.build.runtime` 选择 reusable runtime component（如 `runtime-c`）；
- boot/runtime component 不实现 runtime `init` 生命周期，但共享 component 契约；
- 不要把 boot 当成 `sched`/`paging` 那样的运行期服务。

### 5.3 组合模型矩阵

| family | 组合方式 | dispatcher | 产物 |
|---|---|---|---|
| `sim` | 进程级 | `sim.exe` | 组件二进制 + manifest |
| `unikernel` | 链接级 | entry + generated main | 单镜像 |
| `microkernel` | 服务级 | `init` + service manager | boot image + services |
| `monolithic` | 内核内 | kernel entry + embedded EL0 images | firmware image |
| `exokernel` | 库级 | libOS | boot image + libOS |
| `rtos` | 静态任务 | scheduler | firmware image |
| `baremetal` | 单地址空间 | boot component + linked kernel | firmware image |
| `multikernel` | 多核消息 | per-core kernels | boot image |
| `hypervisor` | VM | hypervisor | VM image |
| `wasm` | WASM 模块 | wasm runtime | `.wasm` bundle |
| `distributed` | 多节点 RPC | coordinator | cluster bundle |

**unikernel（qemu）**：

```yaml
# family.yml
build:
  kind: boot-image
  boot: boot-uefi
  topology: combined
  binding: direct
  delivery: library
```

镜像里是：

```
boot-uefi (efi_main)
  + runtime-c（freestanding mem/string）
  + sched default 实现
  + paging default 实现
  + generated unikernel_main
  → BOOTX64.EFI
```

QEMU 启动：

```
OVMF + FAT(vvfat) + -serial stdio
```

关键差异：

- `sim`：运行期 dispatcher，组件是独立进程；
- `unikernel`：链接期 dispatcher，组件是 `.o` / 静态库；
- `microkernel`：服务级 dispatcher，组件是 IPC 服务；
- `monolithic`：组件编进内核，直接函数调用；
- `exokernel`：内核只给资源，组件在 libOS 里链接；
- `multikernel`：每个核一个 kernel，核间消息；
- `hypervisor`：组件是 VM，hypervisor 调度；
- `wasm`：组件是 WASM 模块，runtime 做 import 链接；
- `distributed`：组件跨节点，RPC 组合。
- unikernel 的组件不能带自己的 `main()`；必须暴露可链接的 `run()` / 接口函数。

`firmware-image` 已支持多架构 QEMU 与 metal 构建（clang + rust-lld / 交叉 GCC → ELF、UEFI、SD 卡镜像、裸机固件），覆盖 `arm64-qemu`、`arm64-microkernel-qemu`、`sc8280xp-microkernel-qemu`、`mono-*`、`yllm-mono-qemu`、`luckfox-pico-mini-microkernel`、`t113-s3-microkernel` 等 profile；具体板级验证程度见各 profile README 与 `docs/BOARD_BRINGUP.md`。
`vm-image`、`cluster-bundle` 目前还是占位 adapter，返回“未实现”；`wasm-bundle` 已支持 `musl-sim-web`。
未移植的 boot / platform 组件仍是 planned 契约；STM32 等目标需要对应交叉工具链和板级验证，不能仅凭契约视为已支持。

组件按 `role` 分目录：`components/kernel/`、`boot/`、`runtime/`、`core/`、`services/`、`drivers/`。
目录只用于组织，引用仍写组件 id（`sched` / `sched@0.1.0`），harness 按 id 解析实际路径。

### 5.4 Kernel / Runtime / Platform / Driver

| 概念 | role | 管什么 | 例子 |
|---|---|---|---|
| **Kernel** | `kernel` | CPU、内存、中断、IPC、调度、保护 | `kernel` |
| **Runtime** | `runtime` | 语言运行时、mem/string、启动/分配器 | `runtime-c` |
| **Platform** | 平台描述 | 一块机器有什么：arch/firmware/ACPI/DT/设备 | `qemu-q35` |
| **Driver** | `driver` | 一个设备怎么操作：匹配、MMIO/IRQ/DMA、协议 | `virtio-blk` |

区别：

- `kernel` 拥有硬件资源与保护边界；`runtime-c` 只是语言支持，没有调度/保护职责。
- unikernel 可以没有 kernel，但仍然需要 runtime-c；microkernel 两者都有。
- `platform` 是**机器描述**（YAML 数据），`driver` 是**实现**（component）。
- platform 描述“有什么设备”，driver 描述“怎么操作设备”，family 决定“怎么接线”。

硬件解析链：

```
profile.platform
  → system/platforms/<id>/platform.yml
  → devices: [{match, driver}]
  → components/<driver>/component.yml  (role: driver)
  → family adapter:
      unikernel/monolithic → link
      microkernel → initrd + IPC
      sim → host stub
```

---

## 5.5 Toolchain：语言 / 构建 / UI

语言、构建系统、应用框架都是可选的，但不能“随便组合”。每个组合必须有真实模板和构建适配器。

| preset | 语言 | 构建 | UI | 定位 |
|---|---|---|---|---|
| `native`（默认） | C11 | yymake | YUI | 原生栈，最快闭环 |
| `mainstream` | C11 | GNU Make | LVGL | 主流 C/嵌入式栈 |
| `rust` | Rust | Cargo | Slint | 语言轴的第二选择 |

`toolchain.yml` 只声明“怎么构建/跑/用哪个 UI”：

```yaml
apiVersion: osa/v0
kind: Toolchain
id: native
version: 0.1.0
language: c
build:
  system: yymake
  command: ya -b {target}
  test: ya -b {target}
ui:
  framework: yui
  entry: ui/main.json
```

选择规则：

- component 声明 `language` + `toolchains`；`teaching` 段只放教学字段；
- family 声明 `toolchains`；
- profile 用 `toolchain:` 选最终组合；
- 三者交集才可选；没有模板/适配器就拒绝。

核心代码按语言共享；构建与 UI 的差异放 `build/`、`ui/` 和模板配置里，不复制业务逻辑。

---

## 6. Component + teaching

一个组件是一个完整的小项目；`teaching` 是可选段：

```
components/<id>/
├─ component.yml      # 运行契约 + 可选 teaching
├─ src/               # baseline（大部分已实现）
├─ solutions/         # 参考实现（compose 默认用 default）
├─ include/
├─ guides/            # 渐进式提示
└─ README.md
```

关键设计：

- **Runnable baseline**：自带一个“能跑但不对”的实现（如 FIFO），第一次 `run` 就有指标。
- **Blank 是决策**：改策略/结构，不是补语法。
- **Verify 因果化**：测不变量与指标，不锁死单一答案。
- **概念绑定**：每个失败套件映射到 concept，供 Tutor 使用。
- **可组合**：`provides/requires` 声明接口，能被多个 profile 使用。
- **角色分离**：`osa init` 用 `src/`；`osa compose` 用 `implementations.default`，`--implementation baseline` 可构建教学起点。
- **多语言实现**：`sched`（C）/`sched-rust`（Rust）、`paging`（C）/`paging-rust`（Rust）都提供同一接口。

---

## 7. Profile：一次系统选择

目标装配模型（`assembly.domains` / `assembly.instances`、component 实例放置、domain 推导 binding、内核与运行形态）见
[`docs/system/ASSEMBLY.md`](system/ASSEMBLY.md)。下面的 `components` / `apps` 字段是当前迁移期语法，
会归一化到统一的 AssemblyPlan。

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

解析顺序：

1. family 是否存在、是否支持 target；
2. **toolchain 是否被 family 接受、语言是否与 component 匹配、模板是否存在**；
3. 每个 component 的版本是否存在；
4. `provides` 是否覆盖 family 的 `interfaces`；
5. `requires` 是否都有 provider；
6. ABI major 是否一致；
7. 一个接口是否只有一个 provider（v0.1）；
8. 写 lock；`--build` 按 `family.build.kind` 生成 sim bundle / boot image / firmware image。

> `--build` 按 `family.build.kind` 分发：`sim-bundle` 生成 component bundle 与 `sim.exe` dispatcher；
> `boot-image` 生成 x86_64 UEFI unikernel；`firmware-image` 生成多架构 QEMU 或 metal 固件镜像
> （baremetal / monolithic / microkernel）。`vm-image`、`cluster-bundle` 仍返回未实现；`wasm-bundle` 已支持 `musl-sim-web`。

失败时不静默替换；给出冲突双方与替代方案。

---

## 8. Harness：产品

`osa` 的职责：

| 组 | 命令 | 后端 |
|---|---|---|
| 发现 | `list` / `components` / `info` / `toolchains` / `interfaces` / `hub` / `hub search` / `hub info` | 本地组件 + toolchains + ABI + 本地 Hub 源码包 |
| 初始化 | `init` | 复制可教学组件、写 `.osa/` |
| 循环 | `build` / `run` / `verify` | builder / runner / verifier |
| 教学 | `status` / `hint` / `explain` | teach |
| 变更 | `diff` | 文件对比 |
| 组装 | `compose` | 校验 + plan + lock；`--build --implementation default\|baseline` 按 `build.kind` 构建 sim/boot/firmware image |
| 系统 | `run-system` / `verify-system` | 运行/验证 sim bundle |
| 镜像 | `verify-image` / `flash` | 校验 QEMU 断言 / 烧录 metal 镜像（板级后端） |
| 教学 | `tutor` | 把 baseline/default 差异变成问题 |
| 比较 | `compare` | 同 workload 对比两个 bundle |
| 分发 | `package` / `install` / `uninstall` / `hub verify` / `hub index` | 本地 Hub：源码包、sha256 校验、静态目录索引与安装 |

原则：

- CLI/JSON 是 API；REPL/MCP 是皮肤。
- 每次 run 有 `run_id`，可复现。
- 代码历史用 git，不自己造 undo。
- 失败返回稳定错误码与修复命令。

详见 [HARNESS.md](../HARNESS.md)。

---

## 9. 兼容性与解析

```
provides ──┐
requires ──┼──▶ resolver ──▶ system.lock.yml
interfaces ┘
targets ───┘
abi ───────┘
```

规则：

- `provides/requires` 用 `name.vN`，major 不兼容即拒绝。
- 一个接口一个 provider（v0.1）；多 provider 以后用 policy/namespace。
- family 的 `interfaces` 是“它能接的插槽”；component 的 `provides` 是“它能插的插头”。
- 每个插槽/插头都必须有 `system/shared/abi/<id>.yml` 或 `system/shared/drivers/<id>.yml`，否则拒绝。
- `target` 必须同时被 family 和 component 支持。
- lock 记录精确版本 + 哈希 + toolchain + 接口版本。

---

## 10. 教学引擎

事件：

```
build / run / verify / hint / diff / explain
```

推导：

- `concepts`：失败套件 → 概念；
- `mastery`：曝光、回忆、迁移、误解、下次复习；
- `next`：下一层 hint / 下一个 component / 下一个练习。

`hint` 三级：

1. nudge：指出方向，不给方案；
2. concept：讲原理与取舍；
3. pseudocode：给结构，不给完整代码。

通过后 `explain` 要求复述；Tutor 对照概念图找缺口。  
**没有 explain 的 pass，不算掌握。**

---

## 11. 安全

| 风险 | 机制 |
|---|---|
| 生成代码越权 | component/app 声明能力；运行时能力租约 |
| 不可信组件 | 签名、哈希、verified 徽章；默认本地 trusted |
| 构建污染 | 构建目录隔离；不执行 component.yml 之外的脚本 |
| 刷机误操作 | metal target 需显式审批 + 备份 |
| 数据泄露 | 本地优先；policy 显式声明网络/文件 |
| 测试作弊 | holdout + property；改测试视为失败 |

原则：**默认不信任生成物；先验证，再运行。**

---

## 12. 风险

| 风险 | 对策 |
|---|---|
| 范围爆炸 | 先 2 family + 2 component + 1 profile |
| 接口漂移 | 先冻结 ABI，再并行开发 |
| 验证太脆 | sim 优先；逻辑时间；多 seed 输入 |
| 教学变装饰 | 事件驱动 mastery；explain 门槛 |
| 生态过早 | 本地 Hub 打包/校验/索引/安装已实现；远程市场、签名与评分生态继续演进 |
| 多版本地狱 | 一条 system 主线；profiles 分化；lock + CI 矩阵 |

---

## 13. 文档

- [当前实现状态与已知限制](STATUS.md)
- [端到端流程](FLOW.md)
- [板级开发与 bring-up](BOARD_BRINGUP.md)
- [Harness 契约](../HARNESS.md)
- [Hub 打包与分发](../hub/README.md)
- [Agent 技能](../SKILL.md)
- [同类项目](RELATED.md)
- [microkernel 内核](system/KERNEL.md)
- [microkernel 硬件](system/HARDWARE.md)
- [in-OS Agent 协议](system/PROTOCOL.md)

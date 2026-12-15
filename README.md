# OS-Anything

> **用 AI Agent，写任意 OS。**
> 人手一个OS，自定义OS

项目地址：<https://github.com/evilbinary/OS-Anything>

OS-Anything 不是“一个 OS”，而是一套 **OS 定义与教学平台**：

| 概念 | 是什么 |
|---|---|
| **Component** | 一个可运行实现：`provides/requires` + `implementations`。系统构建的单位。 |
| **Family** | 一种 OS 实现。`sim`、`microkernel`、`unikernel`、`RTOS`… |
| **Profile** | 一个具体系统的定义：选 family + components + apps + policy + target。 |
| **Harness** | `osa`：build / run / verify / hint / compose / compare。 |
| **Contract** | YAML schema + conformance tests。所有 family/component/seed/profile 必须遵守。 |
| **Hub** | 组件、课程、系统定义的注册与分发（v0.5）。 |

---

## 一句话链路

```
用户意图
  → profile/system.yml
  → family + components
  → 解析 provides/requires + 版本 + 目标
  → 生成胶水 + 构建
  → 运行（sim / qemu / metal）
  → 验证（指标 + 证据）
  → 事件 → 教学（概念/掌握度/提示）
  → 产物（image + system.lock.yml + verify.json）
```

详细拆解见 [docs/FLOW.md](docs/FLOW.md)。

### 具体例子

#### 例 1：现在能跑（raspi5-qemu）

用户意图：让 raspi5-qemu 跑一个能打印任务切换的内核。

```bash
# 一条命令：解析 + 构建 + 启动 QEMU + 断言串口输出
osa run --system raspi5-qemu

# 分步执行（调试时用）
osa plan profiles/raspi5-qemu/system.yml
osa compose profiles/raspi5-qemu/system.yml --build
sh out/raspi5-qemu/0.1.0/qemu/image/run-qemu.sh
```

实际输出：

```
[oa] kernel-posix
[oa] pmm ok, free pages=32612
[oa] mmu ok, translate=1074372608
[oa] timer IRQ 4 Hz, scheduling user processes
[sh] OS-Anything shell
[sh] boot script
hello from posix
...
[worker] ext2 persist 7
[sh] exit 42
argc 3
argv[1] one
argv[2] two
env PATH=/ext2
pipe works
multi stage
shell says hi
type 1 size 14
[sh] ready
oa>
```

`/ext2/boot.sh` 是启动脚本；脚本执行完后仍进入 `oa>` 交互 shell。创建 `/ext2/interactive` 可跳过脚本直接进 REPL。shell 支持 `help/echo/pwd/cd/ls/cat/stat/mkdir/rm/rmdir/touch/run/exec/pid/ps/poweroff/jobs/fg/stop/bg/exit`、`cmd1 | cmd2`、`cmd &` 后台作业、`<`/`>`/`2>` 重定向和管道阶段级重定向；外部命令从 `/ext2/<name>` 加载，`spawn` 传 `argc/argv/envp`，`exec` 用 `execve` 替换当前镜像。

这条链路已经闭合：

```
profile
  → baremetal family
  → cpu / pmm / mmu / exception / irq / gic-v2 / timer-arm-generic / timer / sched
  → firmware.elf
  → QEMU virt,gic-version=2
  → 串口证据
```

#### 例 2：目标形态（raspi5 上的 LLVM 推理应用）

用户一句话：

> 我要给 raspi5 做一个 LLVM 推理应用：读模型、跑推理、串口打印 token。

Agent 会把它拆成“内核 + 存储 + 推理服务 + app”：

| 层 | 目标组件 | 当前状态 |
|---|---|---|
| CPU / 中断 | `cpu`（arm64）、`exception-arm64`、`irq`、`gic-v2` | 已跑通 |
| 内存 | `pmm`、`mmu-arm64` | 已跑通（identity mapping） |
| 任务/时间 | `sched`、`timer`、`timer-arm-generic` | 已跑通 |
| 控制台 | `console` | planned |
| 存储 | `virtio-blk`、`oafs`、`oafs2`、`fat32`、`ext2`、`vfs`、`device`、`init`、`kernel` | virtio-blk + ramfs + 可写 OA-FS v2/FAT32/ext2 + 快照持久化；FAT32 LFN/目录跨簇、ext2 双间接/目录跨块已跑通；shell 可从 ext2 加载程序 |
| 推理 | `ai`、`policy`、`llm` | planned |
| 应用 | `apps: [llm-infer]`（模型加载 + tokenizer + 推理循环） | 待建 |
| 运行时 | LLVM/MLIR 或 llama.cpp 编进 app | 待接 |

目标 profile 的组件清单（**目标形态，不是当前可直接 compose 的版本**）：

```yaml
metadata:
  name: raspi5-llm
family: baremetal@0.1
target: qemu
platform: raspi5-qemu
toolchain: aarch64-none-elf

components:
  # 已跑通的内核/硬件层
  cpu: cpu@0.1.0
  pmm: pmm@0.1.0
  mmu: mmu-arm64@0.1.0
  exception: exception-arm64@0.1.0
  irq: irq@0.1.0
  intc: gic-v2@0.1.0
  timerh: timer-arm-generic@0.1.0
  sched: sched@0.1.0
  timer: timer@0.1.0

  # 目标层（planned）
  kernel: kernel@0.1.0
  init: init@0.1.0
  policy: policy@0.1.0
  ai: ai@0.1.0
  llm: llm@0.1.0
  device: device@0.1.0
  vfs: vfs@0.1.0
  oafs: oafs@0.1.0
  block: virtio-blk@0.1.0
  console: console@0.1.0

apps: [llm-infer]

run:
  machine: "virt,gic-version=2"
  cpu: cortex-a53
  memory: 1G
  kernel: firmware.elf
  serial: stdio
  display: none
```

要让它真正跑起来，还缺：

1. `baremetal` family 增加 `kernel` / `init` / `device` / `vfs` / `fs` / `block` / `console` / `ai` / `llm` / `policy` 的 interface 槽位；
2. 补 `llm` / `ai` / `policy` / `device` / `init` / `kernel` 和通用 inode 文件系统的实现；
3. 加模型加载器、tokenizer 和 LLVM/MLIR（或 llama.cpp）运行时；
4. 用 `virtio-blk` + `oafs` 从镜像里读模型；
5. 把 QEMU virt 验证推进到真实 Pi 5。

一句话：**现在能跑“内核 + 内存 + 定时器抢占”；LLVM 推理是下一个系统级目标，不是当前已实现能力。**

---

## 为什么是 family matrix，不是一棵最小树

如果 `system/` 只有一棵树，OS-Anything 就变成 OS-One。

所以：

- `system/shared/`：跨 family 的 ABI、库、驱动、工具；
- `system/families/`：多个实现；
- `components/`：跨 family 的组件（可选带 `teaching` 段）；
- `profiles/`：具体系统定义。

> **Contract 是宪法，Family 是政体，Component 是零件，Seed 是习题，Profile 是这一届政府。**

三个后端：

```yaml
target: host     # 确定性模拟器，5 分钟闭环
target: qemu     # 虚拟硬件，真实感
target: metal    # 真机，跑 microkernel family
```

三个可选择的轴：**语言、构建、应用框架**。教学提供两个预设：

| preset | 语言 | 构建 | UI | 定位 |
|---|---|---|---|---|
| **native**（默认） | C11 | yymake | YUI | OS-Anything 原生栈，最快闭环 |
| **mainstream** | C11 | GNU Make | LVGL | 主流 C/嵌入式栈，便于外部贡献 |
| **rust** | Rust | Cargo | Slint | 语言轴的第二选择，内存安全 |
规则：component 声明 `language` + `toolchains`，`teaching` 段只放教学字段；family 声明它接受哪些 toolchain，profile 选择最终组合。
三者交集才可选；没有模板的组合直接拒绝，不静默降级。

```bash
osa toolchains
osa init sched --toolchain mainstream
osa compose profiles/learning-os/system.yml --toolchain native
```

---

## 目录

```
OS-Anything/
├─ README.md
├─ SKILL.md                 # Agent 发现入口
├─ HARNESS.md               # 方法论与命令契约
├─ contracts/               # YAML schema
├─ toolchains/              # native / mainstream / rust(预留)
├─ system/
│  ├─ shared/               # abi / libs / drivers / tools
│  ├─ platforms/            # qemu / thinkpad / rpi5 / visionfive2 / stm32f407 / raspi5-qemu / xiaoai-lx04-qemu / rk3568-z96a
│  └─ families/
│     ├─ sim/               # 确定性教学 OS
│     └─ microkernel/       # 真能力制微内核
├─ components/
│  ├─ kernel/               # kernel / kernel-posix / unikernel / microkernel / ipc / timer / cpu / cpu-arm64 / exception-arm64 / irq / pmm / mmu-arm64 / process / syscall / aspace-arm64 / usercopy
│  ├─ boot/                 # boot-uefi / multiboot / uboot / opensbi / stm32 / arm64-virt
│  ├─ runtime/              # runtime-c / loader-elf / cap / runtime-core / runtime-user / runtime-kernel / service-core / libuser / context-x86 / context-arm64 / ...
│  ├─ core/                 # sched / paging（C + Rust，可教学）
│  ├─ services/             # init-contract / console-contract / vfs / net / ai / syscall-posix / syscall-mk / block-client / block-service / ... 共 31 个
│  ├─ drivers/              # virtio-* / nvme / ahci / e1000 / gic-v2 / uart-pl011 / ... 共 22 个
│  ├─ user/                 # sh / args / echo / cat / forktest / sleep / xiaoai / vfs-demo / worker / hello / shell / ... 共 18 个
│  ├─ system/               # console / clock / init / service / vfs / block 共 6 个
│  └─ _base/                # boot/serial/timer/test harness
├─ profiles/
│  ├─ learning-os/          # sim + C
│  ├─ learning-os-rust/     # sim + Rust
│  ├─ learning-os-qemu/     # unikernel x86_64 + qemu
│  ├─ stm32f407/            # baremetal + stm32
│  ├─ raspi5-qemu/          # baremetal arm64 + POSIX shell + timer + context
│  ├─ raspi5-microkernel/   # 微内核 arm64：EL0 console/clock/init IPC
│  ├─ raspi5-microkernel-userdrivers/ # 微内核 arm64：独立 EL0 block 服务 + services/block-client
│  ├─ xiaoai-lx04/          # 小爱触屏音箱 LX04 风格：QEMU virt + 语音助手 demo
│  └─ rk3568-z96a/          # RK3568 Z96A 真机最小 bring-up：UART + GICv3 + timer
├─ harness/
│  ├─ osa/                  # Python 包：cli / repl / backend / teach
│  └─ tests/
├─ hub/                     # OSHub（v0.5）
├─ guides/                  # 渐进式披露
├─ examples/                # 分步教程/实验
└─ docs/
   ├─ ARCHITECTURE.md
   ├─ FLOW.md
   ├─ RELATED.md
   ├─ adr/
   ├─ system/               # microkernel family 的深设计
   └─ archive/              # 旧版设计（保留）
```

---

## 三个角色

| 角色 | 会做什么 | 学会什么 |
|---|---|---|
| **使用者** | 说需求、选 component/profile、看 verify 报告 | 需求表达、AI 协作、隐私 |
| **制作者** | 改组件里的空白、写应用、做 profile | 调度/内存/FS/能力/数据流 |
| **改造者** | 加 family、写驱动、移植硬件 | 内核、并发、IPC、硬件 |

Tutor 不强制线性；同一个系统可以逐层深入。


安装：

```bash
pip install -e harness/
# 或者不安装，开发时直接：
PYTHONPATH=harness python -m osa doctor

# host 单元测试（component.yml 的 tests 段）
osa test
```

学一个组件（带 teaching 段）：

```bash
osa list                    # 完整组件目录，带描述
osa component sched         # 查看单个组件详情
osa seeds                   # 只列可教学组件
osa interfaces
osa init sched --dir my-sched --toolchain native
cd my-sched
osa status --json
osa build                # 终端显示 0-100% 构建进度
osa verify --json        # baseline FIFO: 1/4
osa hint --level 1
# 改 src/sched.c（例如改成轮转）
osa build
osa verify --json        # 轮转: 4/4
osa diff
osa explain
```

组装系统：

```bash
# 一条命令跑一个系统：compose --build + verify（sim 跑 teaching suites，image 跑 QEMU 断言）
osa run --system learning-os
osa run --system raspi5-qemu

# 交互式跑 image 系统：构建后把 QEMU 接到当前终端（跳过自动 verify）
osa run --system xiaoai-lx04 --interactive

# 全仓库：校验所有契约，再构建并验证所有 host/qemu profile（metal 目标跳过）
osa run --all
osa run --all --no-build   # 只做契约校验 + plan

# 先看 profile 解析出的关联链（不写文件、不构建）
osa plan profiles/learning-os/system.yml
osa plan profiles/learning-os-qemu/system.yml

osa compose profiles/learning-os/system.yml --build
# 产出 out/learning-os/0.1.0/host/plan.yml
#      out/learning-os/0.1.0/host/system.lock.yml
#      out/learning-os/0.1.0/host/sim/manifest.yml
#      out/learning-os/0.1.0/host/sim/sched/sched.exe
#      out/learning-os/0.1.0/host/sim/paging/paging.exe
#      out/learning-os/0.1.0/host/sim/sim.exe
#
# 单入口 launcher：
#      sim.exe list
#      sim.exe sched --workload bursty --seed 1 --json
#      sim.exe paging --workload hot-cold --seed 1 --json

# 构建 baseline bundle（教学起点）
osa compose profiles/learning-os/system.yml --build --implementation baseline
# 产出 out/learning-os/0.1.0/host/sim-baseline/

osa run-system out/learning-os/0.1.0/host/sim
osa run-system out/learning-os/0.1.0/host --component sched --workload bursty
osa run-system out/learning-os/0.1.0/host --component paging --workload hot-cold

osa verify-system out/learning-os/0.1.0/host/sim

# 对比 baseline 与 default
osa compare out/learning-os/0.1.0/host/sim-baseline out/learning-os/0.1.0/host/sim \
  --component sched --workload bursty

# 把差异变成一道题
osa tutor out/learning-os/0.1.0/host/sim \
  --baseline out/learning-os/0.1.0/host/sim-baseline

# 对比 C 版与 Rust 版
osa compare out/learning-os/0.1.0/host/sim out/learning-os-rust/0.1.0/host/sim \
  --component sched --workload bursty
```

> `--build` 默认用 `implementations.default`；`--implementation baseline` 构建教学起点。
> `sim/sim.exe` 是单入口 launcher，按组件名分发；不是单地址空间链接。
> `compare` 可以对比 baseline/default，也可以对比 C/Rust。单体内核链接和 qemu/metal 镜像还没实现。

---

## 文档

- [示例总览](examples/README.md)
- [产品 → OS 示例](examples/07-product-to-os/README.md)
- [DTS/DTB → OS 示例](examples/08-dts-to-os/README.md)
- [架构](docs/ARCHITECTURE.md)
- [端到端流程](docs/FLOW.md)
- [同类项目对照](docs/RELATED.md)
- [内核设计（microkernel family）](docs/system/KERNEL.md)
- [硬件适配（microkernel family）](docs/system/HARDWARE.md)
- [Agent 协议（in-OS）](docs/system/PROTOCOL.md)
- [旧版设计归档](docs/archive/)

---

## License

Apache-2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).

# HARNESS

> `osa` 的方法论与命令契约。所有实现（CLI / REPL / MCP）共用这一套语义。

## 七条不变量

1. **所有命令可 JSON 化。** 人类看彩色，Agent 看 `--json`；两者调用同一套后端。
2. **每次运行有 `run_id`。** `run` 产生 `runs/<run_id>/`，`verify --run <id>` 可复现。
3. **没有隐藏状态。** `.osa/` 可读、可删、可重建；代码历史交给 git，不自己造 undo。
4. **验证必须有证据。** `verify` 返回测试、指标、trace、diff；不给裸 pass/fail。
5. **提示分层且记录。** `hint --level 1|2|3`，使用次数进入掌握度，不白给答案。
6. **组装必须查契约。** `compose` 检查 `provides/requires`、版本、target、ABI；不兼容就拒绝。
7. **失败要响。** 缺 QEMU、缺工具链、组件不兼容，直接报错并给修复命令；不静默降级。

## 命令分组

| 组 | 命令 | 说明 |
|---|---|---|
| 发现 | `osa list` / `osa components` / `osa component <id>` / `osa show <id>` / `osa seeds` / `osa toolchains` / `osa interfaces` / `osa dts <file>` | 完整目录（含描述）、单组件详情、教学种子、toolchains、ABI、DTS/DTB 硬件清单 |
| 初始化 | `osa init <id> --dir <path> --toolchain <id>` | 复制可教学组件、写 `.osa/state.yml` |
| 循环 | `osa build [--system <profile>] [-j|--jobs <n>]` / `run` / `verify` | 构建、运行、验证；`osa build` 人类模式显示 0-100% 进度条，`--quiet` 关闭；系统构建默认按 CPU 核数并行编译，`-j/--jobs` 可指定并发数，`-j 1` 为串行 |
| 一键系统 | `osa run --system <profile> [--interactive] [-c|--config <name>] [--display <backend>] [--serial <mode>] [--qemu-arg <arg>] [-j|--jobs <n>] [--quiet]` / `osa run --all` | 解析 + 构建 + 运行/验证；人类模式默认在 stderr 打印进度，`--quiet` 关闭；`--interactive` 构建后把 image 的 QEMU 接到当前终端并跳过 verify；`-c/--config` 选择 profile `run.configs` 具名配置，`--display`/`--serial`/`--qemu-arg` 覆盖最终 QEMU 启动参数（优先级 CLI > 具名配置 > 默认 run）；`-j/--jobs` 控制并行编译数（默认 CPU 核数）；`target: metal` 构建后提示手动上机验证；`--all` 先校验全部契约，再跑 host/qemu profile |
| 系统运行 | `osa run-system <sim-dir>` | 读 `sim/manifest.yml`，跑构建好的组件 |
| 系统验证 | `osa verify-system <sim-dir>` | 对构建好的组件跑完整 teaching verify suites |
| 单元测试 | `osa test [--component <id>]` | 收集 `component.yml` 的 `tests:`，编译并运行 host 测试 |
| 教学 | `osa status` / `hint` / `explain` / `tutor` | 进度、提示、复盘、差异提问 |
| 变更 | `osa diff` | 文件对比 |
| 组装 | `osa compose <system.yml> [--toolchain <id>] [--build] [--implementation default\|baseline]` | 按 family.build.kind 分发；`sim-bundle` → sim bundle |
| 比较 | `osa compare <sim-a> <sim-b> [--component] [--workload]` | 同 workload 对比两个 bundle |
| 分发 | `osa publish` / `install` | v0.5，接 OSHub |

## JSON 信封

```json
{
  "ok": true,
  "command": "build",
  "run_id": "run_01J...",
  "seed": "paging@0.1.0",
  "target": "sim",
  "data": {},
  "error": null,
  "next": "run"
}
```

错误：

```json
{
  "ok": false,
  "command": "build",
  "run_id": null,
  "error": {
    "code": "OA_TOOLCHAIN_MISSING",
    "message": "cargo not found",
    "fix": "run `osa doctor` or install Rust"
  }
}
```

## 退出码

| code | 含义 |
|---|---|
| 0 | 成功 |
| 2 | 参数/契约错误 |
| 3 | 构建失败 |
| 4 | 运行失败 |
| 5 | 验证失败 |
| 6 | 环境缺失 |
| 7 | 不兼容/冲突 |

## 目录约定

```
<project>/
├─ component.yml          # 含 teaching 段；或 system.yml
├─ .osa/
│  ├─ project.yml         # component / toolchain / root
│  ├─ state.yml           # 进度、hint 次数、最近 run
│  └─ events.jsonl        # 教学事件
├─ runs/<run_id>/
│  ├─ serial.log
│  ├─ trace.json
│  └─ verify.json
├─ build/
└─ src/ tests/ guides/
```

代码历史用 git；`.osa/` 只放 harness 状态。

## 构建目标

| 层 | 命令 | 产物 |
|---|---|---|
| 单个组件（学习） | `osa build` | `<project>/build/<target>` |
| 系统（计划） | `osa compose <system.yml>` | `out/<system>/<version>/<target>/plan.yml` + `system.lock.yml` |
| 系统构建 | `osa compose <system.yml> --build` | plan/lock + family adapter 产物（sim → `sim.exe`） |
| 系统（baseline） | `osa compose <system.yml> --build --implementation baseline` | `out/.../sim-baseline/` |
| 系统（boot-image） | `osa compose <system.yml> --build`（microkernel family） | `family.build.boot` 选 boot component；目前占位 |

`sim/sim.exe` 是单入口 launcher（dispatcher）：`sim list`、`sim <component> ...`。
它不是把 C/Rust 组件链进同一个地址空间，而是按组件名分发到各自二进制。

组件构建信息放在对应实现下，不再单独写 `build:`：

```yaml
implementations:
  default:
    source: src/foo.c
    arm64:
      sources: [src/vectors.S]
      linker: linker.ld
    unikernel:
      sources: [src/sim.c]
    user:
      sources: [crt0.S]
```

`firmware-image` / `boot-image` 会自动把每个组件、boot、runtime 的 `include/` 目录加入头文件搜索路径；
只有非标准目录才需要在 `implementations.<name>.arm64.include` 等位置显式声明。

格式化磁盘的 `disk.size` 只是 raw 磁盘的 fallback。带 `formats` 的磁盘会按
`lba + ext2/fat32/oafs2 文件系统大小` 自动计算 `disk.img` 容量，并按 16 MiB 对齐，
不会因为 profile 写了 `4G` 就真的分配 4 GiB。

v0.1 的 `--build` 只做 **sim bundle**：每个有 `implementations.default` 的组件单独构建并跑 smoke；
没有 default 的组件（如当前的 `paging`）会明确 skip，不会拿 baseline 充数。

## 验证套件

宿主单元测试由 `component.yml` 的 `tests:` 段声明，`osa test` 自动收集、
编译并运行：

```bash
osa test
osa test --component libuser
```

Binding 生成器（B′）：

```bash
PYTHONPATH=harness python -m osa.bindings --list
PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind dispatch \
  --check components/system/vfs/src/fs_ipc_dispatch.generated.h
PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind codec \
  --check components/runtime/libuser/backend/ipc/include/fs_ipc_wire.generated.h
PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind client \
  --check components/runtime/libuser/backend/ipc/include/fs_ipc_client.generated.h
```

生成器从 `system/shared/bindings/*.yml` 的 opcode/handler 声明生成 server
dispatch table，并从同一份 wire 注解生成 string/bytes 请求编解码器；`fs.c`
和 `system/vfs` 都使用生成的 codec，不再手写 message 布局。`policy:` 块进一步
声明 transport、路径归一化与分块大小，生成的 `fs_open/read/write/...` 直接提供
公共 API，`fs.c` 只保留 cwd、transport 和 ops adapter。C 的
`direct`/`ipc`/`syscall` client stub 已支持，Rust 和 `rpc`/`wasm` 等 mode
预留；host test 检查生成文件没有漂移。

| kind | 在哪跑 | 用途 |
|---|---|---|
| `unit` | 宿主 | 纯函数/数据结构 |
| `property` | 宿主或 sim | 不变量（无饥饿、守恒） |
| `benchmark` | sim/qemu | 吞吐、延迟、公平性、能耗 |
| `boot` | qemu/metal | 能启动、服务就绪 |
| `holdout` | sim/qemu | 未见场景，防过拟合 |

每条结果包含：`id`、`ok`、`metrics`、`evidence`、`concepts`。

## 组合规则

- 一个接口在一个 system 里只能有一个 provider（v0.1）。
- `family.interfaces` 里的每个 id 必须有 `system/shared/abi/<id>.yml`，并通过 schema。
- component 的 `provides` / `requires` 必须引用已定义的接口；未定义直接拒绝。
- `provides` 必须覆盖 family 的 `interfaces`，否则拒绝。
- `toolchain` 必须被 family 接受，且 `toolchain.language` 与 component 的 `language` 匹配。
- toolchain 的模板/构建适配器必须存在；没有就拒绝，不静默换。
- `targets` 必须覆盖 system 的 `target`。
- ABI major 必须一致。
- `compose` 生成 `system.lock.yml`，记录精确版本 + 实现 + 接口版本。

## 教学规则

- `status` 报概念缺口，不只报测试数。
- `hint` 先给 nudge，再给 concept，最后才给 pseudocode。
- `explain` 要求用户/Agent 复述；Tutor 对照概念图找缺口。
- 掌握度从事件推导：build/run/verify/hint/diff/explain。

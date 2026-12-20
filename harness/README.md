# harness/

`osa`：把 component / system 的构建、运行、验证、教学封装成 Agent 可调用的接口。

```
harness/
├─ osa/
│  ├─ cli.py             # Click 入口（--json）
│  ├─ builder.py         # 调 toolchain.build
│  ├─ runner.py          # 运行二进制，采集 JSON 指标
│  ├─ verifier.py        # 读 verify suites，产出 verify.json
│  ├─ hints.py           # 三级提示 + explain
│  ├─ compose.py         # family + components → plan + lock
│  ├─ system_builder.py  # 按 family.build.kind 分发
│  ├─ families/
│  │  ├─ sim.py          # sim-bundle：组件二进制 + launcher
│  │  ├─ boot_image.py   # boot-image：unikernel UEFI 已实现；其他 topology 占位
│  │  ├─ firmware_image.py # firmware-image：ARM64 QEMU virt 已实现；STM32 占位
│  │  ├─ vm_image.py     # vm-image：占位
│  │  ├─ wasm_bundle.py  # wasm-bundle：占位
│  │  ├─ cluster_bundle.py # cluster-bundle：占位
│  │  └─ stub.py         # not-implemented helper
│  ├─ glue.py            # 生成 sim.exe dispatcher
│  ├─ system_runner.py   # run-system
│  ├─ system_verifier.py # verify-system
│  ├─ compare.py         # compare bundles
│  ├─ tutor.py           # baseline/default → 问题
│  ├─ spec.py            # YAML 加载 / JSON Schema 校验
│  ├─ dts.py             # DTS/DTB → 硬件清单（model/memory/cpus/devices）
│  ├─ util.py            # YAML、state、run_id、binary 查找
│  ├─ __init__.py
│  └─ __main__.py        # python -m osa
├─ tests/
└─ pyproject.toml
```

原则：

- CLI/JSON 是 API；REPL/MCP 是后续皮肤。
- 所有命令返回统一信封，`verify` 带 `run_id`。
- 代码历史用 git；`.osa/` 只放 harness 状态。
- 失败要响：缺工具链、不兼容、验证失败都返回稳定错误码。

```bash
pip install -e harness/
osa doctor
osa list --json
```

开发时也可以不安装：

```bash
PYTHONPATH=harness python -m osa doctor
```

## 已实现（v0.1）

- `doctor` / `toolchains` / `list` / `validate` / `dts`
- `build`：单组件构建，人类模式显示 0-100% 进度条（`--quiet` 关闭）；系统构建默认按 CPU 核数并行编译，可用 `-j/--jobs` 指定并发数
- `run --system <profile> --interactive`：构建 image 后把 QEMU 接到当前终端
- `run --system <profile>`（`target: metal`）：构建 metal image，输出 `firmware.bin` / `LOAD.txt`，不自动跑 QEMU
- `run`：人类模式默认在 stderr 打印生成进度；`--quiet` 关闭，`--json` 保持纯 JSON
- 架构/适配器构建信息放在 `implementations.<name>.arm64 / unikernel / runtime / user` 下，不再单独写 `build:`
- firmware-image 自动把组件的 `include/` 加入 `-I`；只有非标准目录才需要显式 `include`
- `init`（native / mainstream）
- `build`（yymake / make）
- `run` / `verify` / `status` / `hint` / `explain` / `diff`
- `plan`：只解析 profile 并打印 target/family/platform/组件/驱动关联，不写文件
- `compose`：校验 + plan + `system.lock.yml`
- `compose --build`：按 `family.build.kind` 分发；`sim-bundle` → 组件二进制 + `sim.exe`，`boot-image` → UEFI 镜像，`firmware-image` → ARM64 QEMU ELF（STM32 占位）
- `run-system`：读 `sim/manifest.yml`，运行构建好的组件
- `verify-system`：对 bundle 跑完整 teaching verify suites，写 `sim/verify.json`
- `compare`：同 workload 对比两个 bundle 的指标
- `tutor`：自动挑差异最大的 workload，把 baseline/default 差异变成问题
- 单入口 launcher：`sim/sim.exe` 按组件名分发（C/Rust/baseline）
- Rust 组件：`sched-rust` / `paging-rust`（Cargo，`target/release` 二进制发现）

## 未实现

- REPL、MCP server
- 单体内核链接 / qemu / metal 镜像
- Rust 模板

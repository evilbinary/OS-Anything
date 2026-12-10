# 状态与验证（v0.1）

日期：2026-12-10
平台：Windows / Git Bash / MSYS2
工具链：Python 3.11.9、gcc 15.2（mingw64）、GNU Make 4.4.1、ymake 1.0.0、cargo 1.81

> v0.1 已把 `seed.yml` 合并进 `component.yml` 的 `teaching:` 段。
> “seed” 现在是一种角色（可教学组件），不是文件类型。

## 已跑通

| 检查 | 命令 | 结果 |
|---|---|---|
| 环境 | `python -m osa doctor --json` | `ready` |
| 契约 | `osa validate components/core/sched/component.yml` | `valid Component` |
| 组件 | `osa components` / `osa list` | 54 个组件；4 个可教学（sched / paging + Rust） |
| 接口 | `osa interfaces` | 7 个：`sched.v1` / `vm.paging.v1` / `block.v1` / `fs.v1` / `console.v1` / `context.v1` / `timer.v1` |
| 接口校验 | `osa validate system/shared/abi/*.yml` | 全部 `valid Interface` |
| context 接口 | `osa validate system/shared/abi/context.v1.yml` | valid；设计覆盖 x86_64 / arm64 / riscv64 / armv7-m |
| timer 接口 | `osa validate system/shared/abi/timer.v1.yml` | valid；init/start/stop/freq/ticks/handler/tick |
| timer 核心 | `gcc timer.c timer_test.c && timer_test.exe` | `ticks=3 calls=3 freq=100 reinit=50` |
| 初始化 | `osa init sched --toolchain native` | 生成项目 + `.osa/` |
| 构建（yymake） | `osa build` | `build/None/None/None/sched.exe` |
| 基线验证 | `osa verify` | **1/4**，exit 5 |
| 改轮转后验证 | `osa verify` | **4/4**，exit 0 |
| paging 基线 | `osa init paging` + `osa verify` | **3/4**，exit 5（hot-cold 失败） |
| paging LRU | 改 `src/vm.c` 为 `solutions/lru.c` + `osa verify` | **4/4**，exit 0 |
| sched-rust 基线 | `osa init sched-rust --toolchain rust` + `osa verify` | **1/4**，exit 5 |
| sched-rust 轮转 | 改 `src/sched.rs` 为 `solutions/round_robin.rs` | **4/4**，exit 0 |
| paging-rust 基线 | `osa init paging-rust --toolchain rust` + `osa verify` | **3/4**，exit 5 |
| paging-rust LRU | 改 `src/vm.rs` 为 `solutions/lru.rs` | **4/4**，exit 0 |
| 构建（make） | `osa init ... --toolchain mainstream` + `osa build` | `build/sched.exe` |
| 基线验证（make） | `osa verify` | **1/4**，exit 5 |
| 关联查看 | `osa plan profiles/learning-os-qemu/system.yml` | target/family/toolchain/build/platform/interfaces/components/drivers 全部打印，`out/` 不生成 |
| 组装 | `osa compose profiles/learning-os/system.yml` | plan（含接口）+ `system.lock.yml` |
| sim 构建（native） | `osa compose ... --build` | `sim/sched/sched.exe` + `sim/paging/paging.exe`，built 2 |
| sim 构建（make） | `osa compose ... --toolchain mainstream --build` | 同上 |
| 系统运行 | `osa run-system out/learning-os/0.1.0/host/sim` | sched + paging 都 ok |
| 系统验证（C） | `osa verify-system out/learning-os/0.1.0/host/sim` | 2/2 组件，8/8 suites |
| 系统验证（Rust） | `osa verify-system out/learning-os-rust/0.1.0/host/sim` | 2/2 组件，8/8 suites |
| C/Rust 对比 | `osa compare ... --component sched --workload bursty` | 所有指标 delta 0 |
| baseline 构建 | `osa compose learning-os --build --implementation baseline` | `sim-baseline/`，built 2 |
| baseline vs default | `osa compare .../sim-baseline .../sim --component sched --workload bursty` | `max_wait 32 -> 7` |
| baseline 验证 | `osa verify-system .../sim-baseline` | 0/2 组件，4/8 suites（预期） |
| Tutor | `osa tutor .../sim --baseline .../sim-baseline` | 自动选 bursty/hot-cold，生成 trade-off 问题 |
| 单入口 launcher（C） | `sim.exe list` / `sim.exe sched ...` | sched/paging 可分发 |
| 单入口 launcher（Rust） | `sim.exe list` / `sim.exe paging ...` | sched-rust/paging-rust 可分发 |
| 单入口 launcher（baseline） | `sim-baseline/sim.exe sched ...` | 运行 baseline FIFO |
| family adapter | `compose --build` 按 `family.build.kind` 分发 | `sim-bundle` ok；`boot-image` unikernel；`firmware-image` 占位 |
| boot components | `osa validate components/boot/*/component.yml` | boot-uefi / multiboot / uboot / opensbi / stm32 全部 valid |
| boot-image 选择 | microkernel `compose --build` | 加载 `boot-uefi`，明确报“未实现” |
| unikernel plan | `osa compose profiles/learning-os-qemu/system.yml` | plan ok：sched + paging，target qemu |
| unikernel build | 同上 `--build` | UEFI `BOOTX64.EFI`，built 2 |
| unikernel QEMU | `sh image/run-qemu.sh` | sched + paging metrics 从串口输出 |
| runtime component | `osa validate components/runtime/runtime-c/component.yml` | valid，`role: runtime` |
| family matrix | `osa validate system/families/*/family.yml` | 11 个 family 全部 valid |
| component catalog | `osa validate components/*/*/component.yml` | 54 个组件全部 valid |
| component categories | `osa components --json` | kernel 2 / boot 5 / runtime 5 / core 4 / services 24 / drivers 14 |
| category path | `osa compose profiles/learning-os-qemu/system.yml` | plan source=`components/core/sched`，构建/QEMU 通过 |
| platform catalog | `osa validate system/platforms/*/platform.yml` | 7 个平台全部 valid |
| raspi5-qemu plan | `osa plan profiles/raspi5-qemu/system.yml` | arm64 / aarch64-none-elf / sched+paging+timer+context-arm64 / mmc+usb-hid |
| raspi5-qemu compose | `osa compose profiles/raspi5-qemu/system.yml` | plan + lock 成功，4 个接口全部有 provider |
| raspi5-qemu build | 同上 `--build` | 明确报 arm64 boot-image 未实现，exit 3 |
| STM32 plan | `osa plan profiles/stm32f407/system.yml` | target metal / baremetal / boot-stm32 / usart-stm32 + gpio-stm32 |
| STM32 build | `osa compose profiles/stm32f407/system.yml --build` | 明确报 `firmware-image` 未实现，exit 3 |
| qemu platform | `osa compose profiles/learning-os-qemu/system.yml` | platform=qemu-q35，drivers=virtio-blk/net/gpu/input |
| Rust 系统构建 | `osa compose profiles/learning-os-rust/system.yml --build` | built 2：`sched-rust` + `paging-rust` |
| Rust 系统运行 | `osa run-system out/learning-os-rust/0.1.0/host/sim` | sched + paging 都 ok |
| 不兼容拒绝 | `osa compose ... --toolchain rust` | `OA_CONFLICT`，exit 7 |

基线 FIFO 的失败点是 `latency`、`fairness`、`mixed`；改成轮转后四项全过。
这说明“能跑但不对 → 改 → 通过”的教学闭环真的成立。

## 复现

```bash
export PYTHONPATH=harness
python -m osa doctor --json

python -m osa init sched --dir /tmp/my-sched --toolchain native --json
cd /tmp/my-sched
python -m osa build --json
python -m osa verify --json        # 1/4
# 改 src/sched.c 为轮转
python -m osa build --json
python -m osa verify --json        # 4/4
python -m osa diff --json
python -m osa explain --json
```

## 已知限制

- `compose --build` 产出的是 **sim bundle** + `sim.exe` 单入口 dispatcher，还不是单地址空间链接。
- `family.build.kind=boot-image` 已支持 unikernel（UEFI combined）；monolithic 还没实现。
- 8 个 planned family（monolithic/exokernel/rtos/baremetal/multikernel/hypervisor/wasm/distributed）只有契约；`firmware-image`/`vm-image`/`wasm-bundle`/`cluster-bundle` 也是占位。
- STM32 目前只到契约和 `osa plan`：`arm-none-eabi-gcc` 未安装，`firmware-image` adapter 未实现，startup 代码没有编译验证。
- `timer.v1` 核心已在 host 编译测试；还没有 PIT / ARM generic timer / RISC-V timer 的硬件 ISR 实现。
- `raspi5-qemu` 目前只到 plan/compose：QEMU 没有 raspi5 机器模型，且 `aarch64-none-elf-gcc` 未安装，ARM64 boot-image 还没实现。
- 大部分新增组件是 `status: planned`；只有 kernel/runtime/boot 的契约，没有实现。
- 接口已用 YAML 定义，但还没有生成 C 头文件 / Rust trait。
- `context.v1` 只有契约和设计文档；`context-x86` / `context-arm64` / `context-riscv64` / `context-armv7m` provider 和切换汇编还没实现。
- `rust` toolchain 已跑通 `sched-rust` 与 `paging-rust`；目前只支持 `host`。
- 没有 REPL、MCP server。
- `qemu` target 已跑通 UEFI unikernel；`metal` 还没有真实构建/烧录验证。
- Windows 下需要 MSYS2 的 gcc/make；`osa doctor` 会自动发现常见路径。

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
| **Hub** | 组件/系统源码包的打包、sha256 校验、目录索引、搜索与本地安装（本地 Hub 已落地；远程生态持续演进）。 |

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

#### 例 1：现在能跑（arm64-qemu）

用户意图：让 arm64-qemu 跑一个能打印任务切换的内核。

```bash
# 一条命令：解析 + 构建 + 启动 QEMU + 断言串口输出
osa run --system arm64-qemu

# 分步执行（调试时用）
osa plan profiles/arm64-qemu/system.yml
osa compose profiles/arm64-qemu/system.yml --build
sh out/arm64-qemu/0.1.0/qemu/image/run-qemu.sh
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

#### 例 2：推理应用（yllm + yllm-mono-qemu，真实模型已跑通）

用户一句话：

> 先移植第三方应用 yllm，在 OS-Anything 里跑一次模型推理。

已落地的组件与 profile：

| 层 | 组件 / 文件 | 状态 |
|---|---|---|
| 第三方推理核心 | `components/thirdparty/yllm`（上游 `evilbinary/yllm`：LLF/GGUF/Safetensors 转换、tokenizer、matvec、CPU engine、arch） | 直接依赖 `musl`/`libuser` 编译运行，无平台 glue；补丁为 `convert_dummy` 元数据步长 + 有界层窗口（按层读权重/Q8 KV） |
| 推理应用 | `components/user/yllm-test` | 优先读取 `/mnt/model.llf` + `/mnt/vocab.txt` 真实模型；没有模型盘时回退到 `/tmp` 的 dummy LLF |
| 文件系统/块设备 | `services/vfs` + `oafs`/`fat32`/`ext2` + `mem-blk` + `sdhci-bcm2835` | `yllm-mono-qemu` 把 639 MiB OAFS2 模型盘用 QEMU `-device loader` 预装到 guest RAM `0x14000000`，`mem-blk` 提供 `block.v1`，`services/vfs` 挂载到 `/mnt` |
| Profile | `profiles/yllm-mono-qemu` | `monolithic@0.1` + `raspi3-qemu` + `user_libs: [musl, yllm]`；从 `E:/workspace/yllm/models` 取最小 `.llf` |
| 运行库 | `musl` 增加 `atof`/`strtod`/`localtime_r`/`getrusage` 及 `powf`/`expf`/`sinf`/`cosf`/`tanhf` 等上游 math 源文件；AArch64 EL0 `mmap` 窗口扩到 122 MiB | 供 yllm 与 51 MiB 层窗口直接使用，不在 yllm 侧写数学兼容层 |

模型使用 `E:/workspace/yllm/models` 中最小的 `.llf`：

```text
tinyllama-1.1b-chat-v1.0.Q4_K_M.llf    667,131,904 bytes (636.23 MiB)
```

一条命令：

```bash
osa run --system yllm-mono-qemu -j 8 --quiet
```

实际串口输出（截断）：

```
[yllm-test] start
[yllm-test] model /mnt/model.llf
[yllm-test] vocab ok 32000
[yllm-test] engine ready vocab=32000 hidden=2048 layers=22
[yllm-test] prompt tokens: 4
[yllm-test] token id=...
[yllm-test] prefill: 4 tokens ... ms
[yllm-test] decode: 10 tokens ... ms
[yllm-test] generate ok
[yllm-test] text=", there was a young woman named Lily."
[yllm-test] done
```

实现说明与当前边界：

- QEMU `raspi3b` 是 1 GiB 内存、Cortex-A53 TCG；`.llf` 模型约 637 MiB，不能整文件拷入 EL0 匿名堆。`yllm` 的第二个补丁把权重访问改成“按层复用窗口”，`engine_init` 默认 Q8 KV，模型权重通过 `services/vfs` 的 OAFS2 文件系统按层 `pread` 读取；
- `raspi3b` 的 QEMU `generic-sdhci` 能力寄存器没有 SDMA/ADMA，SD 卡 PIO 读 637 MiB 会非常慢，因此测试 profile 用 QEMU generic loader 预装模型盘到 RAM，由 `mem-blk` 作为只读 `block.v1` 提供；
- prompt 为 `Once upon a time`（4 token），连续采样 10 个 token，输出 `", there was a young woman named Lily."` 来自真实 TinyLlama 权重；
- 剩余目标：模型仍在宿主依赖路径 `../yllm/models/...`，真实 Pi 5 部署、GPU 后端与 `serve/` 网络服务尚未接入；SD 卡路径保留用于普通文件系统。

## 当前实现快照（2026-12-30 同步）

- **规模**：374 components / 79 interfaces / 42 profiles / 24 platforms / 10 toolchains / 11 families（其中 6 个带 teaching seed）。
- **Family**：`sim`、`baremetal`、`microkernel`、`monolithic`、`unikernel`、`wasm` 均已落到可构建 profile；`sim` 为 stable，其余 5 个为 experimental；`exokernel`、`rtos`、`multikernel`、`hypervisor`、`distributed` 仍是 planned 契约。
- **QEMU 已验证链路**：`arm64-qemu`（baremetal + POSIX shell，含 lwIP DHCP/ICMP ping）、`arm64-microkernel-qemu`、`lib-arm64-microkernel-qemu`、`sc8280xp-microkernel-qemu`（EDK2/UEFI 引导 + 完整桌面）、`mono-musl-qemu` / `mono-posix-qemu` / `mono-user-qemu` / `process-mt-qemu` / `thread-qemu`、`yllm-mono-qemu`（monolithic 跑真实 TinyLlama）、`learning-os-qemu`（unikernel UEFI）。
- **metal / 固件镜像**：`firmware-image` 构建器已支持多架构 QEMU 与 metal 镜像（UEFI PE/COFF、SD 卡镜像、裸机固件等）；`sc8280xp-microkernel` 产出 `BOOTAA64.EFI + kernel.elf`，`luckfox-pico-mini-microkernel` 与 `t113-s3-microkernel` 已通过 `osa flash` 实机烧录/串口验证，另有 `rpi5`、`rk3568-z96a`、`esp32-c3-watch`、`esp32-camera` 等板级 profile。各板验证程度见对应 README 与 `docs/BOARD_BRINGUP.md`。
- **音频与媒体**：SC8280XP 已接入 `audio.v1` / `audio-service.v1` 服务栈与 `snd-sc8280xp`；QEMU 微内核 profile 通过 `virtio-snd`（virtio-mmio modern，control/event/TX/RX 队列、48 kHz 立体声 S16_LE、软件音量、drain/stop）接入同一服务栈，并在 `arm64-microkernel-qemu` 上以 QEMU `wav` 后端验证 `sound-test` 与 `mp3-player` 串口播放链路；`mp3-player` 支持 48 kHz 立体声 S16_LE WAV、无头 PCM 与基于 minimp3 的 MP3 解码播放（ID3v2 跳过、44.1/48 kHz 等采样率重采样、单声道转立体声）；并新增 `libpng 1.6.37` 及 cJSON、LZ4、Lua、QuickJS、libjpeg、libwebp、libffi、Pixman、cmocka、libuuid、FreeType、libxml2、Cairo、libevdev、mtdev、libudev、libxkbcommon、Wayland、libinput、ncurses、SDL2/SDL2_image/SDL2_ttf/SDL2_gfx、SDL1/SDL_image/SDL_ttf/SDL_gfx、libfoot/libgpu/libdrm、wayland-protocols、libetk、libxcrypt、Mbed TLS、wolfSSL、OpenSSL libcrypto、libunwind/libc++abi/libc++ 等 ymake 静态库（参考 YiYiYa eggs 移植），以及固定上游 tarball 交叉构建的最小静态 CPython 3.11.9 运行时与完整 FFmpeg 4.4.3 静态运行时（libavcodec/libavformat/libavutil/libswscale/libswresample，保留默认全部内置 codec/format/protocol 与 network，EL0 socket 暂以 ENOSYS stub 占位）；同时接入 musl 上游 `ldso/dynlink.c` 支持 EL0 `dlopen`/`dlsym`/`DT_NEEDED`/动态 TLS 共享库，并将 `oa_execve`/shell 的 ELF 读取改为按文件大小动态 mmap（可执行 >2 MiB ELF）；`png-test`、`thirdparty-test`、`thirdparty-gfx-test`、`thirdparty-input-test`、`thirdparty-term-test`、`sdl2-test`、`sdl-test`、`libdrm-test`、`wayland-protocols-test`、`etk-test`、`libxcrypt-test`、`mbedtls-test`、`wolfssl-test`、`openssl-test`、`dynlib-test`、`exec-size-test`、`libcxx-test`、`python-test`、`ffmpeg-test` 在专门的 `lib-arm64-microkernel-qemu` profile 上完成 EL0 端到端验证（当前 285/285）；SDL1 测试通过组件级 `include_from` 与独立归档链接，与 SDL2 共用同一镜像但互不干扰符号；libdrm-test 验证 libdrm 设备枚举/版本/能力查询并链接 libfoot/libgpu 归档；wayland-protocols-test 验证 xdg-shell/presentation-time 生成协议元数据，etk-test 验证 libetk canvas 像素与按钮控件绘制；libxcrypt-test 验证 SHA-512 crypt($6$) 生成与口令校验；mbedtls-test/wolfssl-test 分别验证 SHA-256 与 AES-GCM，openssl-test 验证 OpenSSL 3.5.9 libcrypto 的 SHA-256 与 AES-256-GCM；ffmpeg-test 验证完整 FFmpeg 4.4.3 静态库的 codec/容器/协议表、WAV 解封装+PCM 解码、swresample 与 swscale。
- **显示/UI**：`display-sim` 用户态 `display.v1` 驱动 + host 窗口 presenter；`lvgl` / `yui` / `ewokos-desktop` 已接入 host/QEMU 验证；SC8280XP 上跑通 xserver + ewokos-nsh 桌面。
- **Hub 分发**：`osa package` / `osa hub` / `osa hub verify` / `osa hub index` / `osa install` 已实现本地源码包和系统二进制发布包打包（`osa package --system <profile> --binary`）、sha256 校验、目录搜索与安装；`hub/` 子模块托管 250+ 源码包、`hub/binaries/` 二进制包和静态目录站点。远程市场、签名与评分生态仍在演进。
- **Web/WASM**：`osa build/run --system musl-sim-web` 将真实 musl 1.2.5 + `libuser/backend/wasm` + `musl-test` / `ping-musl`（lwIP loopback）编译为 `wasm-bundle`，输出可直接静态托管的浏览器终端（`out/musl-sim-web/0.1.0/host/web/index.html`），并支持 `--interactive` 启动本地预览、`osa verify-system` / Node `run.cjs` 校验 boot script；`osa package --system musl-sim-web --binary` 可发布 web 二进制包。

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
target: metal    # 真机/固件镜像：UEFI、SD 卡镜像、裸机固件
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
osa run --system arm64-qemu

# 交互式跑 image 系统：构建后把 QEMU 接到当前终端（跳过自动 verify）
osa run --system xiaoai-lx04 --interactive

# 选择 profile 的具名运行配置（run.configs），或用 CLI 覆盖 QEMU 启动参数
# 优先级：CLI 覆盖 > 具名配置 > 默认 run；退出 QEMU 按 Ctrl-A x
osa run --system armv7a-microkernel-qemu --interactive -c gui
osa run --system armv7a-microkernel-qemu --interactive --config gui --display cocoa
osa run --system armv7a-microkernel-qemu --interactive --display cocoa
osa run --system armv7a-microkernel-qemu --interactive --qemu-arg=-s --qemu-arg=-S

# 系统构建默认按 CPU 核数并行编译；-j/--jobs 指定并发数（-j 1 为串行）
osa build --system arm64-microkernel-qemu --jobs 8
osa run --system arm64-microkernel-qemu -j 8 --no-verify

# 具名配置写在 profile 的 run.configs 中，字段覆盖默认 run，
# extra_args 追加到默认参数之后：
# run:
#   display: none
#   configs:
#     serial: { display: none }
#     gui: { display: cocoa }
#     debug: { display: cocoa, extra_args: ["-s", "-S"] }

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
> `compare` 可以对比 baseline/default，也可以对比 C/Rust。
> `compose --build` 已按 `family.build.kind` 分发：`sim-bundle`（host 模拟）、`boot-image`（x86_64 UEFI unikernel）、`firmware-image`（QEMU 与真机固件镜像：baremetal / monolithic / microkernel）、`wasm-bundle`（浏览器/Node 运行的 WebAssembly bundle，当前提供 `musl-sim-web`）。`vm-image`、`cluster-bundle` 仍是占位 adapter。

### 在 Web 上运行（WASM）

```bash
osa run --system musl-sim-web                 # 构建 + Node 自动校验 boot script
osa run --system musl-sim-web --interactive   # 本地 HTTP 服务 + 浏览器终端
osa build --system musl-sim-web               # 产物：out/musl-sim-web/0.1.0/host/web/
python -m http.server 8080 --directory out/musl-sim-web/0.1.0/host/web
osa package --system musl-sim-web --binary    # 发布 web 二进制包到 hub/binaries/
```

`musl-sim-web` 使用真实上游 musl 1.2.5 的 wasm32 移植（`components/thirdparty/musl/port/arch/wasm32`）和 `libuser/backend/wasm`，将复用内核、libuser 与用户程序链接为单一 `os.wasm` 系统模块；由 `harness/osa/web_runtime` 提供控制台/时钟/网络低层 host imports 与交互式终端页面。boot script 由系统内 sh 从镜像读取执行，结束后进入 `oa> ` 交互 shell。浏览器无法直接访问宿主原始网卡/ICMP，`ping-musl` 在 web 构建中走 lwIP 自身 loopback netif 验证 `127.0.0.1`；原生 `musl-sim` 的 `net-sim` 仍调用真实宿主网络栈。

### 打包与 Hub 分发

```bash
osa package --system arm64-microkernel-userdrivers-qemu
osa package --component hello-service
osa package --all                       # 批量打包 profile/component 到 hub/
osa hub verify                          # 校验所有包的 sha256 侧车
osa hub search paging                   # 搜索 hub/ 中的包
osa hub info hello-service
osa install hello-service               # 校验后安装到 components/
osa hub index                           # 刷新静态目录 index.json
```

`hub/` 是独立子模块（`osa-hub`），同时托管源码包、`.sha256` 侧车和静态检索页面（`index.html` + `index.json`）。详见 [hub/README.md](hub/README.md)。

---

## 文档

- [示例总览](examples/README.md)
- [产品 → OS 示例](examples/07-product-to-os/README.md)
- [DTS/DTB → OS 示例](examples/08-dts-to-os/README.md)
- [AIOS 架构 → OS 示例（规划）](examples/16-aios-architecture/README.md)
- [架构](docs/ARCHITECTURE.md)
- [端到端流程](docs/FLOW.md)
- [当前实现状态与已知限制](docs/STATUS.md)
- [板级开发与 bring-up](docs/BOARD_BRINGUP.md)
- [Hub 打包/分发](hub/README.md)
- [同类项目对照](docs/RELATED.md)
- [内核设计（microkernel family）](docs/system/KERNEL.md)
- [硬件适配（microkernel family）](docs/system/HARDWARE.md)
- [驱动开发 skill（microkernel）](docs/system/DRIVER.md)
- [Agent 协议（in-OS）](docs/system/PROTOCOL.md)
- [旧版设计归档](docs/archive/)

---

## License

Apache-2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).

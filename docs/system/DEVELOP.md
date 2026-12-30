# 如何开发 service 组件和 system 组件

状态：实现指南（2026-12-30 同步）
日期：2026-12-14（2026-12-30 更新第三方组件与音频/MP3 示例）
相关：`docs/system/ASSEMBLY.md`、`docs/system/SERVICE.md`、`docs/system/COMPOSITION.md`、`docs/ARCHITECTURE.md`、`docs/FLOW.md`、`docs/STATUS.md`

本文是一篇开发指南，回答两个问题：

1. 怎样新增一个 `service` 组件，并让它在 profile 里跑起来。
2. 怎样新增一个 `system` 组件（profile），把 family、组件、应用、驱动和验证串起来。

本文以当前 `microkernel` family 的 `system/vfs` 为例；其他 family 的
`build.kind` / `binding` 不同，但组件和 system 的声明方式一致。

---

## 1. 先分清 component、family、system

| 概念 | 文件 | 作用 |
|---|---|---|
| component | `components/<category>/<id>/component.yml` | 一个可构建实现：源码、`provides`、`requires`、`implementations` |
| family | `system/families/<id>/family.yml` | 一类 OS：接口插槽、启动方式、binding、build.kind |
| system | `profiles/<id>/system.yml` | 一次具体选型：family + components + apps + run + verify |

三者的关系：

```text
system.yml
  family: microkernel@0.1          # 选 OS 形态
  components:
    block: virtio-blk@0.1.0        # 选接口 provider
  build:
    user_apps: [console, vfs]      # 选 EL0 进程
```

`component.yml` 的 `provides` / `requires` 是**接口 id**，不是组件 id。
组件的具体实现由 profile 选择。

> 目标装配模型使用 `assembly.domains` + `assembly.instances` 描述所有 component 的
> 运行位置与依赖，binding 由 domain 关系自动推导；当前 `components:` / `build.user_apps`
> 是迁移期语法，详见 [`ASSEMBLY.md`](ASSEMBLY.md)。

---

## 2. 文件布局

新增组件时按角色放目录：

```text
components/
  runtime/<id>/       # 可链接库：runtime-core、service-core
  services/<id>/      # 接口/可链接库：vfs、oafs、block；只提供接口和实现，不放 main.c
  drivers/<id>/       # 驱动：virtio-blk、sdhci-rk3568；不放 main.c
  system/<id>/        # EL0 系统服务入口：main.c + IPC 循环（vfs、console、clock、block）
  user/<id>/          # 普通用户程序入口：main.c（shell、init、hello）
```

> 规则：`components/services/` 只提供接口/可链接实现，**不放 `main.c`**。
> 进程入口 `main.c` 放 `components/system/`（系统服务进程）或
> `components/user/`（普通用户程序）。`runtime/libuser/backend/ipc` 提供 `block.v1`
> IPC 客户端，`services/block` 是服务核心，`system/block/src/main.c` 是 EL0 进程入口。

一个 system 组件的最小目录：

```text
components/system/demo/
  component.yml
  src/main.c
  include/            # 可选
```

一个 system（profile）的最小目录：

```text
profiles/demo/
  system.yml
```

接口定义放在：

```text
system/shared/abi/<interface>.yml       # 系统/软件接口
system/shared/drivers/<interface>.yml   # 硬件驱动接口
```

### 2.1 架构与组件命名约定

为避免把 ARM 架构族、架构 profile 和具体平台实现混在一起，统一约定：

- 契约 `platform.arch` 和组件 `architectures:` 只使用粗粒度大类：
  `arm` / `arm64` / `x86` / `x86_64` / `riscv32` / `riscv64` / `xtensa`（以 schema 枚举为准）；
  `x86` 表示 32 位 x86（i686），`x86_64` 表示 64 位 x86。
  工具链用实际名称，例如 `arm-none-eabi` / `aarch64-none-elf` / `x86-64-none-elf`。
- 组件 id 中 `arm` / `arm64` 开头的表示跨具体 ISA 版本/平台复用的**通用大类**组件，
  例如 `exception-arm64`、`aspace-arm64`、`smp-arm64`；`cpu` 组件的 `arm`
  实现通过编译期宏同时支持 ARMv5TE 与 ARMv7-A。
- `armv5` / `armv7a` / `armv8a` 等开头的表示**具体架构版本 / profile 基线实现**，
  例如 `mmu-armv5`、`mmu-armv7a`、`mmu-armv8a`、`exception-armv5`、
  `exception-armv7a`、`boot-armv7a-raspi2`、`boot-armv8a-raspi3`。
  `mmu-armv8a` 实现 VMSAv8-64（ARMv8-A 基线），按 boot `mmu_map` 适配多个 ARM64 平台。
- 平台/板级专有驱动直接使用设备或平台名，如 `uart-pl011`、`vic-pl190`、
  `timer-sp804`、`bcm2836-intc`、`timer-bcm2836`，不强行加架构前缀。
- 不要用泛称 `armv7` 指代 ARMv7-A：ARMv7-A（Cortex-A7/A9 等应用处理器）写 `armv7a`，
  ARMv7-M（Cortex-M）写 `armv7m`，ARMv5 写 `armv5`。新增 64 位应用处理器组件时，
  跨平台通用组件用 `arm64`，以 ARMv8-A profile 为明确基线的实现用 `armv8a`。
- x86 组件按位宽区分：32 位使用 `exception-x86` / `mmu-x86` / `boot-x86-qemu`，
  64 位使用 `exception-x86-64` / `mmu-x86-64` / `boot-x86-64-qemu`；
  组件 id 仅允许小写字母、数字和 `-`，不要写 `x86_64` 下划线形式。

---

## 3. 接口先行

在写组件之前，先确定接口。

### 3.1 定义接口

例如 `system/shared/abi/demo.v1.yml`：

```yaml
apiVersion: osa/v0
kind: Interface
id: demo.v1
version: 1.0.0
status: draft
summary: demo 服务接口
author: "you <you@example.com>"
license: Apache-2.0
methods:
  - name: demo_ping
    summary: 返回 0 表示服务可用
    inputs: []
    output: i32
    side_effects: none
compatibility:
  abi: function-call
  languages: [c]
```

接口 id 用小写字母、数字、`.`、`-`，以 `.vN` 结尾。

### 3.2 在 family 里声明插槽

`system/families/microkernel/family.yml`：

```yaml
interfaces:
  demo: demo.v1
```

这一步不能忘。组件 `provides: [demo.v1]` 时，如果 family 没有声明
`demo.v1`，compose 会报：

```text
OA_CONFLICT: component demo provides demo.v1, which family microkernel does not define
```

### 3.3 provides / requires 规则

```yaml
provides: [demo.v1]       # 我实现哪些接口
requires: [mk.syscall.v1] # 我依赖哪些接口
```

- `provides` 和 `requires` 必须引用已经定义的接口。
- 同一个接口在一个 system 里只应有一个 provider。
- 纯库组件可以 `provides: []`，只被其他组件源码链接。
- 驱动组件通常 `provides: [block.v1]`。

### 3.4 适用范围（compatibility）

组件可以用 `compatibility` 声明适用的 OS family、运行域和 ISA 基线；
每个字段都支持单个值或列表，通用写法为 `"*"`（YAML 中星号需加引号），
`re:<pattern>` 表示按正则匹配，省略字段也表示不限制：

```yaml
compatibility:
  families: microkernel                 # 或 [baremetal, microkernel]
  domain: process                       # 或 [kernel, process]
  isa: armv7a                           # 或 [armv5, armv7a]

# 通用（不限 family / domain / isa）
compatibility:
  families: "*"
  domain: "*"
  isa: "*"

# 正则（re.search 语义）
compatibility:
  families: "re:^micro.*$"
  domain: "re:^(kernel|process)$"
  isa: "re:^armv"
```

- `families`：`system/families/<id>/family.yml` 的 id。
- `domain`：`assembly.domains.<name>.kind`，取值
  `kernel` / `process` / `host` / `remote`。
- `isa`：规范 ISA 基线，如 `armv5`、`armv7a`、`armv7m`、`armv8a`、
  `rv32imc`、`rv64gc`、`esp32`、`i686`、`x86_64`；平台在 `platform.yml` 的 `cpu.isa` 声明。
- compose 会校验 `platform.arch ∈ architectures`、family、
  instance 所在 domain，以及 `compatibility.isa` 与 `platform.cpu.isa`
  的匹配（任一侧未声明时跳过）；不匹配时报 `OA_CONFLICT`。

### 3.5 Binding 规范

Interface 标准（例如 `system/shared/drivers/block.v1.yml`）只定义方法/类型/语义，
与语言和传输无关。实现某接口的组件（如 `virtio-blk`）只遵守该标准，在
`component.yml` 中声明 `provides` / `requires`，不写 ops 符号名、binding
配置等代码生成专属元数据。

每种 binding 类型需要一份对应 Interface 的规范，放在 `system/shared/bindings/`：

```yaml
# system/shared/bindings/block.ipc.yml
apiVersion: osa/v0
kind: Binding
id: block.ipc          # 必须等于文件名 stem
interface: block.v1    # 必须引用已存在的 Interface 标准
binding: ipc
language: c
toolchain: c
operations: [...]
```

- 文件/id 命名遵守 `<interface-base>.<binding>[.<variant>]`，且包含实际
  `binding` 类型段（`direct` / `ipc` / `syscall` / `rpc`）。
- 通用 `bindings.py`/语言后端读取 `(Interface YAML, Binding YAML, AssemblyPlan)`
  生成 consumer 调用实现、provider 适配、dispatch 和路由配置。
- **不要为单个设备写独立生成器**或把设备名
  特判写进 harness 核心；新增 `wlan.v1` 只需补 `wlan.v1.yml`、`wlan.ipc.yml`
  和实现组件。
- `osa validate` / `osa run --all` 的检查器会验证 binding schema、命名、
  interface 引用和操作定义；`osa verify-interface <interface-id>` 还会检查
  所有实现组件的源码函数定义与 Interface YAML 的返回类型/参数签名是否一致
  （按 `compatibility.languages` 支持 C/C++、Rust）。完整约定见
  [`BINDING.md`](BINDING.md)。

### 3.6 第三方组件与多 URL 下载

组件源码不是本仓库维护的第三方库（如 lwIP）可以在 `component.yml` 中声明
`third_party`，构建时按顺序尝试多个下载 URL，校验 sha256 后解压到
`.cache/third_party/` 缓存目录：

```yaml
third_party:
  urls:
    - url: https://github.com/lwip-tcpip/lwip/archive/refs/tags/STABLE-2_2_1_RELEASE.tar.gz
      sha256: ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539
    - url: https://download-mirror.savannah.gnu.org/releases/lwip/lwip-2.2.1.zip
      sha256: 7b622662dba2383d71f874f2e494b54ae948531559c17acbe75797966d646878
  strip: 1
```

- `urls` 支持字符串或 `{url, sha256}` 对象；全局 `sha256` 是未单独指定时的默认值。
- 下载失败或 sha256 不匹配会继续尝试下一个 URL；全部失败才报错。
- 支持 `.zip` / `.tar` / `.tar.gz` / `.tgz` / `.tar.xz`，`strip` 表示解压时去掉的顶层目录数；tar 包里的符号链接/特殊条目会被安全忽略。
- 可选 `patches` 列出 unified diff 文件路径（相对组件目录），解压后按顺序
  用纯 Python 应用补丁；补丁内容参与缓存键。
- 可选 `overlay` 列出 overlay 目录（相对组件目录），目录内容在解压/补丁后
  按相对路径合并进源码根，适合提交生成的配置头、协议代码或 bison/gperf 产物；
  overlay 内容同样参与缓存键。
- 组件实现的 `source` / `sources` / `include` 可以用 `$third_party/<relpath>`
  引用解压后的文件，例如 `$third_party/src/core/init.c` 和
  `$third_party/src/include`。
- 用户态库可以用 `user.include_first: true` 让公开头文件优先于 runtime-c
  的 freestanding 头文件；`impl.include` 是库私有 include，
  `impl.user.include` 是暴露给用户程序的公开 include。
- 缓存由 manifest 中的 URL/哈希/strip/patch 决定；`osa fetch <component>`
  可预先下载并查看缓存路径，`OSA_HTTP_TIMEOUT` 可覆盖单次下载超时（默认 180 秒）。

仓库中的 `components/thirdparty/lwip/component.yml` 是完整示例：它把 lwIP
2.2.1 官方归档当作第三方源码下载，本地 `port/` 提供 `lwipopts.h`、`arch/cc.h`、
net.v1 netif 与 NO_SYS 适配；`components/user/ping` 通过 lwIP raw ICMP API 验证
DHCP 与 ICMP Echo。

`components/thirdparty/minimp3/` 是单头文件第三方库移植示例：下载固定 commit
`lieff/minimp3` 归档（sha256 校验），`port/minimp3_port.c` 定义
`MINIMP3_IMPLEMENTATION` / `MINIMP3_ONLY_MP3`，并在 `port/minimp3_port.h` 暴露
流式解码 + 重采样适配（24 KiB 输入缓冲、16 KiB lookahead、ID3v1 尾标签剥离、
输出 48 kHz 立体声 S16_LE、单声道自动复制）。`components/user/mp3-player`
通过 `requires: [audio.v1]` 播放 WAV/无头 PCM，并链接 minimp3 解码 MP3；组件的
`tests/test_minimp3.c` 是可运行 host 单测示例（`osa test --component minimp3`），
覆盖直接帧解码、流式跨缓冲读取、单声道重采样和非法输入。

QEMU 音频驱动 `components/drivers/virtio-snd/` 展示了同一份 EL0 `audio.v1`
驱动如何兼顾真实 virtio-mmio 与 host 单测：`src/virtio-snd.c` 在用户态构建时使用
`rt_dma_alloc`/`rt_phys`/`rt_cache_flush` 访问设备并通过 `OA_AUDIO_OPS_ONLY` 导出
`virtio_snd_ops`；定义 `OA_VIRTIO_SND_TEST` 时改由 `tests/test_virtio_snd.c` 提供
fake virtio-mmio 传输与 DMA 钩子，覆盖队列初始化、control 命令、TX used ring
回收、背压、音量、drain 与 stop 重启。`arm64-microkernel-qemu` 使用
`-audiodev wav,id=aud0,path=qemu-sound.wav -device virtio-sound-device,audiodev=aud0`
把 `sound` 服务与 `system/sound` 编译进 EL0 进程，并由 `sound-test`、`mp3-player`
经 `audio-service.v1` IPC 播放验证。

`components/thirdparty/libpng/` 与 `zlib/`、`cjson/`、`lz4/`、`lua/`、`libjpeg/`、`libwebp/`、`libffi/`、`libpixman/`、`libcmocka/`、`libuuid/`、`libfreetype/`、`libxml2/`、`libcairo/`、`libevdev/`、`libmtdev/`、`libudev/`、`libxkbcommon/`、`libwayland/`、`libinput/`、`libncurses/`、`libsdl2/`、`libsdl2-image/`、`libsdl2-ttf/`、`libsdl2-gfx/`、`libsdl/`、`libsdl-image/`、`libsdl-ttf/`、`libsdl-gfx/`、`libfoot/`、`libgpu/`、`libdrm/`、`wayland-protocols/`、`libetk/`、`libxcrypt/`、`libmbedtls/`、`libwolfssl/`、`libopenssl/`、`libdynsample/`、`libunwind/`、`libcxxabi/`、`libcxx/`、`cpython/`、`libffmpeg/`、`libgui/` 等展示了 ymake 第三方库接入或不适合 ymake 时的独立预构建接入：`ya.py` 保持 YiYiYa `eggs/` 兼容的普通目标脚本（`target`/`set_kind`/`add_packages(get_config('default_libc'))`/`add_deps("zlib")`/`add_files`/`add_cflags`/`add_includedirs`），不写项目脚手架；`components/thirdparty/ymake_build.py <component-dir>` 自动从 `component.yml` 的 `third_party` 获取源码、在提取源码根生成 project wrapper（工具链、`ARCH_CFLAGS`、`default_libc=musl`、依赖目标），并把组件 `ya.py` 原样复制为 `osa_targets.py` 执行。组件 `prebuild` 调用该入口，产出的 `$cache/thirdparty/<id>/osa-libs/lib<target>.a` 通过 `build.user_libs` 的 `user.archives` 自动链接到所有用户程序。依赖库若已有 `components/thirdparty/<dep>/deps.py` 就复用（如 `musl`、`zlib`）；其余 `add_deps("png")`/`add_deps("freetype")` 等由 `ymake_build.py` 扫描同级组件的 `ya.py` target 和 `component.yml` 公开 include，自动生成头文件依赖 target，不需要为每个库重复写源文件清单；没有 `ya.py` 的普通组件（如 `libgui`）按 `lib<target>` 目录名回退解析公开 include；仅存在于 YiYiYa eggs 的定制库（如 `libfoot`/`libgpu`/`libdrm`/`libetk`）可把源码放在组件目录内并通过 `third_party.urls` 的本地目录条目复制到缓存（相对路径相对仓库根解析），同时仍由 `ya.py`/ymake 构建；`wayland-protocols` 则在拉取上游 XML 后通过 `overlay` 合并 eggs 预生成的 `gen/` 协议源码；`libxcrypt` 通过 `overlay` 提交一组面向 musl/aarch64 的 configure 生成头（`config.h`、`crypt.h`、`crypt-hashes.h`、`crypt-symbol-vers.h`、`xcrypt.h`），再用 ymake 直接编译全部算法源码并启用 strong hashes；`libmbedtls` 通过 overlay 提供无平台熵/网络依赖的 `mbedtls_config.h`，`libwolfssl` 通过组件 `port/user_settings.h` + `-DWOLFSSL_USER_SETTINGS` 走裸机 wolfCrypt 配置；`libopenssl` 参考 eggs `libopenssl/ya.py` 的 linux-aarch64 裁剪选项，将 `Configure` 生成的配置头/DER 源文件放入 overlay，再由 ymake 编译全部 libcrypto 源文件（大量对象归档通过 ar response file 规避 Windows 命令行长度限制）。`libdynsample` 示范 `set_kind("shared")` 的 ET_DYN 共享库构建（`thirdparty_toolchain.py` 直接调用 `ld.lld -shared` 并补 `-fPIC`/`-z undefs`，兼容裸机 clang 驱动丢弃 `-shared` 的限制）；`libunwind` 12、`libcxxabi` 12、`libcxx` 12 通过固定 sha256 的独立 LLVM release tarball 构建，`libcxxabi` 依赖 `libunwind`、`libcxx` 使用 `#include_next` 的 wrapper 头时需要把 libc++ include 排在 musl 前并避免重复 `-I`（`thirdparty_toolchain.py` 会按规范化路径去重并保留 target 自己的 include 顺序）；`libcxx-test` 通过 app 级 `prebuild` 构建三库并按 `include_first` 把 libc++ 头排在 musl 前，`libdynsample` 的 `.so` 由 `user_files` 安装到 `/bin`。`libdynsample` 同时通过 `add_deps("dyndep")`/`-rpath=$ORIGIN` 构建依赖共享库 `libdyndep.so`（含 `__thread` 变量），`dynlib-test` 验证 `DT_NEEDED` 依赖与动态 TLS，主程序 `musl_compat.c` 在 `__init_tp()` 前初始化最小 DTV 供上游 dynlink 的 `install_new_tls()` 安装模块 TLS。动态加载复用 musl 上游 `ldso/dynlink.c`（补丁 `0003-static-dynlink.patch` 从 `-pie --export-dynamic-symbol` 主程序的 `.dynsym` 建立静态可执行文件的 dlopen 状态，并把 libc.so 视为自引用），`firmware_image` 支持 app 级 `export_dynamic`/`export_symbols` 以及按需复制的 PIC 用户库对象；`oa_execve` 和 shell 的 `spawn`/`exec` 都按 `fs_stat` 文件大小动态 mmap 读取 ELF。与全局 `user_libs` 会共享头文件/归档不同，用户 app 组件可在 `user` 段用 `include_from` 引入指定组件的 public include、用 `include_first` 把自身 include 放到 runtime 之前、用 `archives` 只给该 app 追加静态库；`sdl-test` 借此在同一 profile 中独立链接 SDL1 栈而不与全局 SDL2 冲突。`port/` 放私有配置头，`include/` 放生成的公开头。QuickJS 2021-03-27 也已作为组件移植并成功构建 `libquickjs.a`，但它与当前 YUI 内嵌的 mquickjs 共用 `JS_*`/`cutils` 符号，暂未加入同时链接 YUI 的 profile 的 `user_libs`。`cpython` 3.11.9 不适合直接改写成 ymake target，而是在 app 的 `prebuild` 中调用 `components/thirdparty/cpython/build.py`：从固定 SHA256 的上游 `Python-3.11.9.tar.xz` 提取源码，用 host Python 3.11 通过 `port/gen_deepfreeze.py` 生成 bootstrap/io/encodings 冻结模块，再用独立精简 `port/pyconfig.h` 与 EL0/musl 适配（`getpath_osa.c`、`cpython_osa.c`、`posixmodule.c`）交叉编译为 `$cache/thirdparty/cpython/osa-libs/libpython311.a`；`python-test` 使用 `python.ld` 把代码/数据放入扩展窗口，并通过强符号 `oa_musl_heap_region()` 提供 96 MiB demand-paged arena。为满足 CPython `posix` 模块，musl 组件补齐了 `flockfile`/`wcstok`/`getrandom`/`waitid`/`sched`/`statvfs` 等上游标准源文件。`libffmpeg` 4.4.3 同样不适合直接改写成 ymake target，而是在 `ffmpeg-test` 的 `prebuild` 中调用 `components/thirdparty/libffmpeg/build.py`：从固定 SHA256 的 `ffmpeg-4.4.3.tar.xz` 提取源码，通过 `port/overlay` 注入官方 configure 生成的 `config.h`/`avconfig.h` 与完整 codec/parser/bsf/demuxer/muxer/protocol 表，并用 `port/config.mak.in` 渲染 out-of-tree `ffbuild/config.mak`，再调用 FFmpeg Makefile 与 EL0 clang wrapper 编译 `libavformat/libswscale/libavcodec/libswresample/libavutil`（保留 YiYiYa eggs 的完整静态配置，裁剪 avdevice/avfilter/postproc/avresample/programs/doc/asm/pthreads），最后通过 `llvm-ar -M` 合并为 `$cache/thirdparty/libffmpeg/osa-libs/libffmpeg.a`；`port/ffmpeg_net_stubs.c` 把 EL0 尚无后端的 socket 接口实现为返回 `ENOSYS` 的 stub，使启用 network 的 FFmpeg 归档可完整链接。`ffmpeg-test` 使用独立 `ffmpeg.ld` 把约 12 MiB 的静态 ELF 放入扩展代码/数据窗口，验证版本、codec/容器/协议表与 WAV 解码、swresample/swscale。为满足 FFmpeg 编译，musl 组件补充了 `cbrt/erf/exp2/log2/sinh/cosh/tempnam/inet_aton/htonl/htons/ntohl/ntohs` 等上游源文件；`firmware_image` 在 aarch64/arm64 用户程序与内核链接时自动追加 compiler-rt builtins 归档，用于解析 FFmpeg `avsscanf.c` 产生的 `__addtf3`/`__multf3`/`__floatunsitf`/`__trunctfdf2` 辅助符号。

`third_party.urls` 的条目可以是镜像 URL，也可以是本地目录路径（或
`file://` 目录 URI）；本地目录会直接复制到 `.cache/third_party` 并跳过
`sha256`（配置了 `sha256` 时需改用压缩包），适合离线开发或本地已有源码树。

`components/thirdparty/musl/component.yml` 是 C 库移植示例：下载 musl 1.2.5
源码，使用 `port/patches/0001-disable-float-printf.patch` 关闭未启用的浮点
printf；`port/arch/syscall_arch.h` 把 `__syscallN` 转到
`port/musl_port.c` 的 libuser `oa_*` 适配层，因此同一套 musl 对象可用于
microkernel、kernel-posix（syscall backend）与 direct backend。

`components/thirdparty/lvgl/` 与 `components/thirdparty/yui/` 是第三方 UI
组件移植示例：前者下载 LVGL 9.6.1 并基于 `oa_clock_ms()` 刷新 tick、通过
`display.v1` 或内存帧缓冲显示；后者从 `evilbinary/yui` 的 `main` 分支归档
拉取源码并打两个小补丁，通过自有 backend 适配 `display.v1`/内存帧缓冲。
两者都提供截图接口（LVGL 为无 zlib 依赖的 PNG，YUI 为 PPM），并在
`components/user/lvgl-test`、`components/user/yui-test` 中通过 libuser 在
QEMU 验证；无显示 backend 的 `display_*` 接口返回 `-ENOSYS`，便于统一链接。

`components/thirdparty/ewokos-desktop/` 是协议 + UI 组件移植示例：从
`purefactory/ewokos-desktop` 固定 commit 归档下载 Desk Protocol v1.0/v1.1
头文件与 C 参考实现、libdui SDF 绘制和主题 token 加载器，通过两个最小补丁
适配 host/EL0 文件 IO 与无 libm 的 `sqrt`，并提供内置 8x16 字体回退、
`display.v1`/内存渲染 backend、桌面 Shell 演示和 PPM 截图；EL0 验证程序在
`components/user/ewokos-desktop-test`，同时保留上游 `test_geometry`/
`test_protocol` 作为 host 单测。

第三方库若带 `tests:` 段，也可以用 `osa test --component <id>` 直接运行 host 单测；
`components/thirdparty/minimp3` 同时支持 `targets: [host, qemu, metal]`，方便宿主验证
与 EL0 构建共用同一份源码。

---

## 4. 开发 service 组件

### 4.1 service 进程还是库？

| 形态 | role 建议 | 入口 | 例子 |
|---|---|---|---|
| EL0 服务进程 | `app` | `main()` + IPC 循环 | `system/vfs`、`system/console`、`system/block` |
| 可链接库 | `service` / `runtime` | 无 `main()` | `services/vfs`、`services/block`、`runtime/libuser`、`service-core` |
| 内核驱动 | `driver` | 无 `main()`，由内核调用 | `virtio-blk` |

规则：**`components/services/` 只放接口契约和可链接实现，不放 `main.c`**；
`main.c` 放在 `components/system/`（EL0 系统服务进程）或
`components/user/`（普通用户程序）。接口 provider 放 `services/<id>`，
进程入口放 `system/<id>`；`system` 进程通过 `requires` 链接 `services`
的接口实现。当前仓库里 `system/vfs` / `system/block` 使用 `role: app`，
入口 `main.c` 通过 `mk_service_register` 在运行时注册 endpoint。

### 4.2 component.yml 模板

`components/system/demo/component.yml`：

```yaml
apiVersion: osa/v0
kind: Component
id: demo
role: app
version: 0.1.0
status: experimental
description: "demo EL0 服务：通过 demo.v1 IPC 提供 ping。"
author: "you <you@example.com>"
license: Apache-2.0
language: c
targets: [qemu]
toolchains: [aarch64-none-elf]

provides: [demo.v1]
requires: [mk.syscall.v1, runtime.v1]

architectures: [arm64]

compatibility:
  families: microkernel
  domain: process
  isa: armv8a

implementations:
  default:
    source: src/main.c
    bindings: [ipc]
    description: demo EL0 IPC 服务
    user:
      source: src/main.c
      sources:
        - ../../runtime/runtime-c/src/string.c
      include:
        - ../../runtime/runtime-core/include
        - ../../runtime/runtime-c/include
```

> 注意：上面的 demo 模板展示字段。按本仓库规则，`provides: [demo.v1]`
> 的实现应放 `components/services/demo/`（无 `main.c`），
> `components/system/demo/` 只保留进程入口 `main.c` 并 `requires: [demo.v1]`，
> 不要把接口实现和 `main()` 混在同一个组件里。

几个关键点：

- `source` 是默认实现入口。
- `user.source` / `user.sources` / `user.include` 只用于 EL0 用户态构建。
- 如果同一个组件既要有内核实现又要有用户态实现，用 `user` 子段区分，
  不要复制成 `*-user.c`。
- `bindings: [ipc]` 表示这个服务通过 IPC 暴露。
- 用户态库的 `user.include` 对应用公开，`impl.include` 仅编译该库自身时使用；
  需要覆盖 runtime-c 头文件（如 musl libc）时在 `user` 中设置
  `include_first: true`。

### 4.3 service core 的发现循环

microkernel 里有一个独立的 `service` 进程，它才是服务发现的控制平面。
`components/system/service/src/main.c` 使用 `service-core`，不是自己维护
一张注册表：

```c
#include "mk.h"
#include "service_core.h"
#include "service_server.h"
#include "service_wire.h"

int main(void) {
    static service_t svc;
    static service_server_t server;

    service_init(&svc, SERVICE_RUNTIME_MICROKERNEL);

    service_server_hooks_t hooks = {
        .endpoint_owner = mk_endpoint_owner_hook,
        .grant = mk_grant_hook,
        .revoke = mk_revoke_hook,
        .authorize = mk_authorize_hook,
        .ctx = 0,
    };
    service_server_init(&server, &svc, &hooks);

    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(MK_EP_SERVICE, &msg) < 0) {
            break;
        }

        service_msg_t smsg = {
            .label = msg.label,
            .from = msg.from,
            .code = 0,
        };
        for (int i = 0; i < SERVICE_MSG_WORDS; i++) {
            smsg.words[i] = msg.words[i];
        }

        service_server_dispatch(&server, &smsg);

        msg.code = smsg.code;
        for (int i = 0; i < SERVICE_MSG_WORDS; i++) {
            msg.words[i] = smsg.words[i];
        }
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
}
```

这一层的职责：

- `service_init` 把 runtime 映射成默认 binding（microkernel → IPC）。
- `service_server_dispatch` 处理 `REGISTER / CAP_REQUEST / LIST / REVOKE`
  wire 消息。
- registry/cap 核心不直接调用 IPC；只有这个 adapter 做消息转换。

### 4.4 provider 如何注册自己

provider（例如 `vfs`、`console`、`clock`）不自己实现服务发现，而是通过
libuser 的 `mk_service_register` 把 endpoint 注册到 service core：

```c
int main(void) {
    mk_service_register("demo", 1, DEMO_EP);  /* service core discovery */

    for (;;) {
        mk_wait(MK_EVENT_IPC);

        mk_msg_t msg;
        while (mk_ipc_try_recv(DEMO_EP, &msg) == 0) {
            if (msg.label == DEMO_OP_PING) {
                msg.words[0] = 0;
            } else {
                msg.code = -22;
            }
            msg.label = MK_OP_REPLY;
            mk_ipc_reply(&msg);
        }
    }
}
```

要点：

- `mk_service_register` 是 microkernel 下对 service core 的注册入口，
  不是本地注册表。
- manifest 里的 `provides` 是构建期契约；运行时仍然要注册 endpoint。
- 一个 endpoint 对应一个 owner 进程；service core 会校验 owner。
- provider 只负责自己的 endpoint，不负责全局发现。
- direct/unikernel 没有独立 service 进程时，才直接调用
  `service_init` + `service_register`。

consumer 侧通过 service core 发现服务：

```c
service_cap_handle_t handle;
oa_service_cap_request("demo", 1, 0, &handle);
service_cap_bind(&handle, &demo_ipc_ops,
                 (void *)(unsigned long)handle.endpoint, &iface);
```

`oa_service_cap_request` / `service_cap_bind` 属于 service-core 的
控制平面；数据调用仍然直接走 provider 的 endpoint 或本地 ops。

### 4.5 声明依赖，不要手写供应商源码

`requires` 只声明接口。源码由 harness 根据 profile 选中的 provider 自动补：

```yaml
# components/system/vfs/component.yml
requires: [block.v1, runtime.v1]
```

```yaml
# profiles/arm64-microkernel-qemu/system.yml
components:
  block: virtio-blk@0.1.0
```

```yaml
# components/drivers/virtio-blk/component.yml
implementations:
  default:
    source: src/virtio-blk.c
    user:
      source: src/virtio-blk.c
      include:
        - include
```

构建 `system/vfs` 时，harness 会：

1. 在 `system.components` 里找 `block.v1` 的 provider；
2. 找到 `virtio-blk`；
3. 把它的 `implementations.default.user.source` / `sources` / `include`
   自动追加到 VFS 的编译单元。

所以 VFS 的 `component.yml` 不需要写：

```yaml
# 不要这样
sources:
  - ../../drivers/virtio-blk/src/virtio-blk.c
```

这条规则只在解析**用户 app 组件**时生效，并且只对 `requires` 里能在
profile 找到 provider 的接口生效。provider 没有 `user` 子段时，只补
`include`，不补源码。

### 4.6 把 service 放进 profile

在 `profiles/<id>/system.yml`：

```yaml
components:
  demo: system/demo@0.1.0
  service: service@0.1.0

build:
  user_apps:
    - console
    - { id: demo, component: system/demo }
```

如果服务需要共享库：

```yaml
build:
  user_libs: [runtime-core, runtime-user, service-core]
```

`user_libs` 会被链接进所有用户 app；`user_apps` 是实际进程。

### 4.7 service 自检清单

```text
[ ] 接口定义在 system/shared/abi 或 system/shared/drivers
[ ] family.interfaces 声明了接口插槽
[ ] component.yml provides 与接口 id 一致
[ ] component.yml requires 只写接口，不写组件路径
[ ] EL0 入口在 implementations.default.user.source
[ ] 服务注册走 service core（mk_service_register 或 service_register）
[ ] consumer 通过 oa_service_cap_request + service_cap_bind 发现服务
[ ] profile 的 build.user_apps 包含该组件
[ ] osa compose --build 通过
[ ] osa run 的 verify 能观察到服务输出
```

---

## 5. 开发 system 组件

system 组件就是 `profiles/<id>/system.yml`。它不写代码，只做选择。

### 5.1 最小 system.yml

```yaml
apiVersion: osa/v0
kind: System
metadata:
  name: demo
  version: 0.1.0
  channel: edge
  description: demo 微内核系统
  author: "you <you@example.com>"
  license: Apache-2.0

family: microkernel@0.1
target: qemu
platform: arm64-virt-qemu
toolchain: aarch64-none-elf

components:
  kernel: microkernel@0.1.0
  syscallmk: syscall-mk@0.1.0
  ipc: ipc@0.1.0
  usercopy: usercopy@0.1.0
  cpu: cpu@0.1.0
  pmm: pmm@0.1.0
  mmu: mmu-armv8a@0.1.0
  aspace: aspace-arm64@0.1.0
  loader: loader-elf@0.1.0
  process: process@0.1.0
  sched: sched@0.1.0
  cap: cap@0.1.0
  runtimecore: runtime-core@0.1.0
  runtimekernel: runtime-kernel@0.1.0
  syscall: syscall@0.1.0
  exception: exception-arm64@0.1.0
  irq: irq@0.1.0
  intc: gic-v2@0.1.0
  timer: timer@0.1.0
  timerh: timer-arm-generic@0.1.0
  block: virtio-blk@0.1.0

policy:
  network: deny

build:
  reproducible: true
  embed_all_users: true
  user_apps:
    - console
    - clock
    - init
    - { id: vfs, component: system/vfs }
    - service
    - shell

bindings:
  vfs: ipc

run:
  machine: "virt,gic-version=2"
  cpu: cortex-a53
  memory: 1G
  kernel: firmware.elf
  serial: stdio
  display: none
  extra_args:
    - "-global"
    - "virtio-mmio.force-legacy=false"
    - "-smp"
    - "2"
```

### 5.2 components 选择规则

```yaml
components:
  block: virtio-blk@0.1.0
```

- key 是别名，可以任意取；value 是 `component-id@version`。
- 所有 `role: kernel` / `runtime` / `driver` 的源码会链接进 firmware。
- 用户态进程由 `build.user_apps` 单独选择，不会因为写进 `components` 就自动
  变成 EL0 进程。
- 同一个接口只能选一个 provider；否则 compose 报冲突。
- 组件 `provides` 的接口必须出现在 family 的 `interfaces` 中。

### 5.3 build 段

| 字段 | 作用 |
|---|---|
| `user_apps` | EL0 进程列表；字符串或 `{id, component, embed}` |
| `user_libs` | 链接进所有用户 app 的库 |
| `embed_all_users` | `true` 把所有用户 ELF 嵌入内核镜像；`false` 只嵌入 app 配置 `embed: true` 的 ELF（未配置时兼容旧行为：init 或首个 app） |
| `user_files` | 安装到 ext2 的文件/程序：`source` 支持单文件或目录递归、`source_dir` 同目录递归、`text`/`app`/`data` 生成内容 |
| `ext2_files` | 生成指定大小/模式的 ext2 测试文件 |
| `reproducible` | 可复现构建标记 |

### 5.4 run 段与磁盘

```yaml
run:
  disks:
    - id: blk
      file: disk.img
      size: 96M
      interface: virtio
      cache: writethrough
      formats:
        - { type: oafs2, lba: 2048 }
        - { type: fat32, lba: 16384 }
        - { type: ext2, lba: 114688 }
  extra_args:
    - "-global"
    - "virtio-mmio.force-legacy=false"
```

- `formats` 的 LBA 必须和文件系统驱动里的基址一致。
- 使用 virtio-mmio 时加 `virtio-mmio.force-legacy=false`，驱动走 modern。
- 磁盘镜像在 `out/<system>/<version>/<target>/image/` 下；验证持久化行为时
  注意旧 `disk.img` 会影响下次启动。
- 需要干净启动时：

```bash
rm -f out/<system>/<version>/<target>/image/disk.img
```

### 5.5 verify 段

```yaml
verify:
  kind: image
  timeout: 30
  input_delay: 3
  input: |
    ls /
    cat /hello.txt
    ls /ext2
    cat /ext2/hello.txt
  artifacts:
    - path: /ext2/lvgl-ui.png
      output: lvgl-preview.png
  expect:
    - "[shell] ls /"
    - "hello.txt"
    - "hello from ext2"
```

- `input` 会按行发送给 QEMU 串口。
- `expect` 是输出中必须出现的片段；顺序也参与匹配。
- `artifacts` 在无头 QEMU（`display: none`）验证结束后，从 `run_config.disks`
  的 ext2 分区读取 guest 文件并导出到 image 产物目录（可用可选的 `disk`
  指定磁盘 id）；适合自动导出 guest 自己写入的截图/报告，不依赖 QEMU
  窗口或 monitor `screendump`。导出失败会使 verify 失败。
- 验证脚本会把串口输出写入 `verify-image.log`，失败时先看这个文件。

### 5.6 构建和验证

```bash
# 只解析并构建
PYTHONPATH=harness python3 -m osa compose profiles/demo/system.yml --build

# 构建 + 启动 QEMU + 验证
PYTHONPATH=harness python3 -m osa run --system demo

# harness 自测
PYTHONPATH=harness python3 -m osa test
```

---

## 6. 一个完整例子：VFS + virtio-blk

当前 `arm64-microkernel-qemu` 的链路：

```text
profiles/arm64-microkernel-qemu/system.yml
  components:
    block: virtio-blk@0.1.0
  build:
    user_apps:
      - { id: vfs, component: system/vfs }

components/system/vfs/component.yml
  requires: [block.v1, runtime.v1]
  user.sources: vfs + ext2 + fat32 + oafs

components/drivers/virtio-blk/component.yml
  provides: [block.v1]
  implementations.default:
    source: src/virtio-blk.c          # 内核驱动
    user:
      source: src/virtio-blk.c        # EL0 VFS 也链接同一份驱动
      include: [include]
```

构建结果：

```text
kernel:
  virtio-blk.c 作为内核驱动链接

system/vfs:
  vfs.c + ext2.c + fat32.c + oafs.c
  + 自动依赖的 virtio-blk.c
```

运行时：

```text
VFS 的 ext2/fat32/oafs 直接调用 block_read/block_write
驱动通过 MMIO + DMA 访问块设备
不需要 block service，也不需要 OA_IFACE_BLOCK
```

这就是“库方式”的核心：**provider 由 profile 选，源码由依赖自动链接，
消费方只调用接口**。

---

## 7. 常见错误

| 现象 | 原因 | 处理 |
|---|---|---|
| `interface not found: xxx.v1` | 没有 `system/shared/abi/xxx.v1.yml` | 补接口定义 |
| `component xxx provides yyy.v1, which family ... does not define` | family.interfaces 缺插槽 | 在 family.yml 里加 `yyy: yyy.v1` |
| `undefined symbol: block_read` | 消费方 `requires` 没有 provider，或 provider 没有 `user.source` | 检查 profile 的 `components` 和 provider 的 `user` 子段 |
| `user app link failed` | 用户 app 源码/头文件路径错误 | 看 `image/build.log` 的完整 clang 命令 |
| verify 少一条 | 旧 `disk.img` 恢复了上次状态 | 删除 `image/disk.img` 后重跑 |
| 服务没出现 | 忘记 `mk_service_register` 或没加 endpoint grant | 检查 service 主循环和 kernel grant |
| `OA_CONFLICT` | 同一接口两个 provider | profile 只保留一个 |

---

## 8. 反模式

- **不要**在消费方 `component.yml` 里硬编码 provider 的源码路径。
  用 `requires` + profile 的 `components` 自动解析。
- **不要**为同一驱动创建 `*-user.c` 副本。用 `implementations.default.user`
  区分内核实现和用户态实现；确实需要不同源码时再拆 implementation。
- **不要**把纯库包成 service。库用 `role: runtime`，直接链接。
- **不要**为了块设备引入 `OA_IFACE_BLOCK`。块设备是库 + 驱动，不是 runtime iface。
- **不要**在服务里自报 owner。owner 由内核 endpoint 所有权决定。
- **不要**把 `provides` 当成运行时注册。manifest 是构建期契约，运行时还要
  `mk_service_register`。
- **不要**依赖旧的 `disk.img` 做验证。需要干净状态时先删除镜像。

---

## 9. 最小验收流程

```bash
# 1. 构建
PYTHONPATH=harness python3 -m osa compose profiles/<id>/system.yml --build

# 2. 干净磁盘（如果 verify 依赖初始文件系统）
rm -f out/<id>/<version>/<target>/image/disk.img

# 3. 运行 + 验证
PYTHONPATH=harness python3 -m osa run --system <id>

# 4. 回归
PYTHONPATH=harness python3 -m osa run --system arm64-qemu
PYTHONPATH=harness python3 -m osa test
```

通过标准：

```text
compose: ok
verify: ok
osa test: 所有 unit ok
```

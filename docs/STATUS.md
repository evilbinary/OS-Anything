# 状态与验证

更新：2026-12-30
范围：当前仓库实现快照（旧的 2026-12-10 v0.1 数字已过时，以本文与各 profile README 为准）

---

## 当前实现快照（2026-12-30 同步）

- **规模**：374 components / 79 interfaces / 42 profiles / 24 platforms / 10 toolchains / 11 families（其中 6 个带 teaching seed）。
- **Family**：`sim`、`baremetal`、`microkernel`、`monolithic`、`unikernel`、`wasm`、`hypervisor` 均已落到可构建 profile；`sim` 为 stable，其余 6 个为 experimental；`exokernel`、`rtos`、`multikernel`、`distributed` 仍是 planned 契约。
- **QEMU 已验证链路**：`arm64-qemu`（baremetal + POSIX shell，含 lwIP DHCP/ICMP ping）、`arm64-microkernel-qemu`、`lib-arm64-microkernel-qemu`、`sc8280xp-microkernel-qemu`（EDK2/UEFI 引导 + 完整桌面）、`mono-musl-qemu` / `mono-posix-qemu` / `mono-user-qemu` / `process-mt-qemu` / `thread-qemu`、`yllm-mono-qemu`（monolithic 跑真实 TinyLlama）、`learning-os-qemu`（unikernel UEFI）。
- **metal / 固件镜像**：`firmware-image` 构建器已支持多架构 QEMU 与 metal 镜像（UEFI PE/COFF、SD 卡镜像、裸机固件等）；`sc8280xp-microkernel` 产出 `BOOTAA64.EFI + kernel.elf`，`luckfox-pico-mini-microkernel` 与 `t113-s3-microkernel` 已通过 `osa flash` 实机烧录/串口验证，另有 `rpi5`、`rk3568-z96a`、`esp32-c3-watch`、`esp32-camera` 等板级 profile。各板验证程度见对应 README 与 `docs/BOARD_BRINGUP.md`。
- **音频与媒体**：SC8280XP 已接入 `audio.v1` / `audio-service.v1` 服务栈与 `snd-sc8280xp`；QEMU 微内核 profile 通过 `virtio-snd`（virtio-mmio modern，control/event/TX/RX 队列、48 kHz 立体声 S16_LE、软件音量、drain/stop）接入同一服务栈，并在 `arm64-microkernel-qemu` 上以 QEMU `wav` 后端验证 `sound-test` 与 `mp3-player` 串口播放链路；`mp3-player` 支持 48 kHz 立体声 S16_LE WAV、无头 PCM 与基于 minimp3 的 MP3 解码播放（ID3v2 跳过、44.1/48 kHz 等采样率重采样、单声道转立体声）；并新增 `libpng 1.6.37` 及 cJSON、LZ4、Lua、QuickJS、libjpeg、libwebp、libffi、Pixman、cmocka、libuuid、FreeType、libxml2、Cairo、libevdev、mtdev、libudev、libxkbcommon、Wayland、libinput、ncurses、SDL2/SDL2_image/SDL2_ttf/SDL2_gfx、SDL1/SDL_image/SDL_ttf/SDL_gfx、libfoot/libgpu/libdrm、wayland-protocols、libetk、libxcrypt、Mbed TLS、wolfSSL、OpenSSL libcrypto、libunwind/libc++abi/libc++ 等 ymake 静态库（参考 YiYiYa eggs 移植），以及固定上游 tarball 交叉构建的最小静态 CPython 3.11.9 运行时与完整 FFmpeg 4.4.3 静态运行时（libavcodec/libavformat/libavutil/libswscale/libswresample，保留默认全部内置 codec/format/protocol 与 network，EL0 socket 暂以 ENOSYS stub 占位）；同时接入 musl 上游 `ldso/dynlink.c` 支持 EL0 `dlopen`/`dlsym`/`DT_NEEDED`/动态 TLS 共享库，并将 `oa_execve`/shell 的 ELF 读取改为按文件大小动态 mmap（可执行 >2 MiB ELF）；`png-test`、`thirdparty-test`、`thirdparty-gfx-test`、`thirdparty-input-test`、`thirdparty-term-test`、`sdl2-test`、`sdl-test`、`libdrm-test`、`wayland-protocols-test`、`etk-test`、`libxcrypt-test`、`mbedtls-test`、`wolfssl-test`、`openssl-test`、`dynlib-test`、`exec-size-test`、`libcxx-test`、`python-test`、`ffmpeg-test` 在专门的 `lib-arm64-microkernel-qemu` profile 上完成 EL0 端到端验证（当前 285/285）；SDL1 测试通过组件级 `include_from` 与独立归档链接，与 SDL2 共用同一镜像但互不干扰符号；libdrm-test 验证 libdrm 设备枚举/版本/能力查询并链接 libfoot/libgpu 归档；wayland-protocols-test 验证 xdg-shell/presentation-time 生成协议元数据，etk-test 验证 libetk canvas 像素与按钮控件绘制；libxcrypt-test 验证 SHA-512 crypt($6$) 生成与口令校验；mbedtls-test/wolfssl-test 分别验证 SHA-256 与 AES-GCM，openssl-test 验证 OpenSSL 3.5.9 libcrypto 的 SHA-256 与 AES-256-GCM；ffmpeg-test 验证完整 FFmpeg 4.4.3 静态库的 codec/容器/协议表、WAV 解封装+PCM 解码、swresample 与 swscale。
- **显示/UI**：`display-sim` 用户态 `display.v1` 驱动 + host 窗口 presenter；`lvgl` / `yui` / `ewokos-desktop` 已接入 host/QEMU 验证；SC8280XP 上跑通 xserver + ewokos-nsh 桌面。
- **Hub 分发**：`osa package` / `osa hub` / `osa hub verify` / `osa hub index` / `osa install` 已实现本地源码包和系统二进制发布包打包（`osa package --system <profile> --binary`）、sha256 校验、目录搜索与安装；`hub/` 子模块托管 250+ 源码包、`hub/binaries/` 二进制包和静态目录站点。远程市场、签名与评分生态仍在演进。
- **Web/WASM**：`osa build/run --system musl-sim-web` 将真实 musl 1.2.5 + `libuser/backend/wasm` + `musl-test` / `ping-musl`（lwIP loopback）编译为 `wasm-bundle`，输出可直接静态托管的浏览器终端（`out/musl-sim-web/0.1.0/host/web/index.html`），并支持 `--interactive` 启动本地预览、`osa verify-system` / Node `run.cjs` 校验 boot script；`osa package --system musl-sim-web --binary` 可发布 web 二进制包。

---

## 1. 当前规模

| 项目 | 数量 / 状态 |
|---|---|
| components | 374（drivers 75 / user 75 / kernel 49 / services 44 / system 28 / boot 21 / runtime 19 / thirdparty 54 / core 5 / platform 4） |
| interfaces | 79（`system/shared/abi` + `system/shared/drivers`） |
| profiles | 42（host / qemu / metal） |
| platforms | 24 |
| toolchains | 10 |
| families | 11：5 个有可构建实现，6 个 planned |
| teaching seeds | 6 |
| 本地 Hub | `hub/` 子模块，当前 258 个源码包，`.sha256` 侧车与静态目录站点 |

## 2. Family 状态

| family | status | build.kind | 已验证的典型 profile |
|---|---|---|---|
| `sim` | stable | `sim-bundle` | `learning-os-host`、`learning-os-rust-host`、`lvgl-sim`、`shell-sim` |
| `baremetal` | experimental | `firmware-image` | `arm64-qemu`、`basic-os-qemu`、`raspi2/3-qemu`、`versatilepb-qemu`、`riscv-virt-qemu`、`x86-qemu`、`x86-64-qemu`、`esp32-qemu`、`esp32-c3-qemu`、`esp32-c3-watch`、`esp32-camera`、`rk3568-z96a` |
| `microkernel` | experimental | `firmware-image` | `arm64-microkernel-qemu`、`arm64-microkernel-userdrivers-qemu`、`arm64-microkernel-devices-qemu`、`armv7a-microkernel-qemu`、`sc8280xp-microkernel-qemu`、`identity-qemu`、`yui-microkernel-qemu`、`yui-shell-qemu`；metal：`sc8280xp-microkernel`、`rpi5`、`luckfox-pico-mini-microkernel`、`t113-s3-microkernel` |
| `monolithic` | experimental | `firmware-image` | `mono-user-qemu`、`mono-posix-qemu`、`mono-musl-qemu`、`process-mt-qemu`、`thread-qemu`、`yllm-mono-qemu` |
| `unikernel` | experimental | `boot-image` | `learning-os-qemu`（x86_64 UEFI combined） |
| `wasm` | experimental | `wasm-bundle` | `musl-sim-web`（浏览器/Node wasm bundle，真实 musl + libuser/backend/wasm + lwIP loopback） |
| `hypervisor` | experimental | `vm-image` | `hypervisor-arm64-qemu`（QEMU virt EL2 独立 monitor，`exception.el2.v1` 异常入口 + `psci.v1` 电源管理 + `mmu.el2.v1` stage-2 隔离 + `serial.v1` 串口控制台，启动 Linux arm64 guest 到 initramfs shell） |
| `exokernel` / `rtos` / `multikernel` / `distributed` | planned | 各自契约 | 仅契约与 `osa plan`（`cluster-bundle` adapter 为占位） |

## 3. 已落地的关键链路

### QEMU 与内核

- `arm64-qemu`：ARM64 baremetal + POSIX/shell + ramfs/OAFS2/FAT32/ext2 + virtio-blk；117/117 串口断言，含 lwIP `ping`（DHCP + ICMP echo）。
- `arm64-microkernel-qemu` / `-userdrivers-qemu` / `-devices-qemu`：独立 `ipc` 组件、EL0 console/clock/init/vfs/service/shell、用户态 block 服务、多块设备、SHM/notification/cap、服务停止/重启与持久化；`arm64-microkernel-qemu` 还接入 EL0 `audio.v1` / `audio-service.v1` 服务栈与 `virtio-snd` 驱动，串口验证 `sound-test` 与 `mp3-player` 播放。
- `sc8280xp-microkernel-qemu`：EDK2 AArch64 UEFI 启动 `BOOTAA64.EFI` + `/kernel.elf`，GICv3、PSCI SMP、xserver + ewokos-nsh 桌面；25/25 串口断言。
- `mono-*` / `process-mt-qemu` / `thread-qemu`：monolithic `kernel-pro` + process-mt + syscall-mono(-posix) + ELF loader + musl；`mono-musl-qemu` 覆盖 stdio/文件/fd/mmap/fork/signal/pthread/C11 threads/TLS。
- `yllm-mono-qemu`：monolithic QEMU 上加载 OAFS2 模型盘中的 TinyLlama `.llf`，完成真实 prefill 与 token 采样。
- `musl-sim-web`：真实 musl 1.2.5 + libuser/backend/wasm 编译为 wasm32 模块，浏览器/Node 运行 `musl-test` 与 lwIP loopback `ping-musl 127.0.0.1`；`osa run --system musl-sim-web` 与 `osa package --system musl-sim-web --binary` 可用。
- `learning-os-qemu`：x86_64 UEFI unikernel，sched/paging + 用户 app + direct `fs.v1`。
- 多架构 baremetal：ARM64 / ARMv7-A / ARMv5TE / RISC-V 64 / RISC-V 32 / Xtensa / x86 / x86_64 的 QEMU 启动、PMM/MMU(或 nommu)/timer/exception/context 闭环。

### 图形、桌面与 UI

- `display-sim`：用户态 `display.v1` 共享帧缓冲驱动 + host 侧窗口 presenter（Windows Win32 / X11 / macOS），无显示环境回退无头。
- `lvgl`（LVGL 9.6.1）、`yui`、`ewokos-desktop`：host 与 QEMU 验证，支持 PNG/PPM 截图导出；`lvgl-sim` profile 直接链接真实 LVGL 用户库。
- SC8280XP：`display-gop` + EL0 `xserver` + `ewokos-nsh` 完整桌面、USB HID 键鼠/触摸屏、xclient 窗口；`gpu-sc8280xp` + `liboa-drm` + Mesa freedreno 已跑通离屏 3D/EGL/GLES 与茶壶。
- `virtio-gpu` 目前仍是 planned 契约，未作为 QEMU 桌面显示驱动实现。

### 网络

- `virtio-net`（virtio-mmio modern）+ lwIP 2.2.1 NO_SYS 端口：`arm64-qemu` 验证 DHCP、ICMP `ping`；`system/dev` HTTP 服务在 SC8280XP 使用 lwIP + RP1 GEM。
- `services/tcpip` 等通用网络服务契约仍有 planned 占位；不要把 `lwip` 端口等同于完整 POSIX socket/TLS 栈。

### 音频与多媒体（2026-12-30 更新）

- 音频服务栈：`audio.v1`（驱动 ABI）+ `audio-service.v1`（IPC 服务）、`components/services/audio`、`components/system/sound`、`components/user/sound-test`；驱动侧包括 SC8280XP `components/drivers/snd-sc8280xp` 与 QEMU `components/drivers/virtio-snd`。
- QEMU `virtio-snd`：virtio-mmio modern 驱动（device id 25），初始化 control/event/TX/RX 四个队列，选择首个支持 `S16` + 48000 Hz + 双声道的输出 PCM 流，8×8192 B 周期环，轮询 TX used ring 回收；支持软件音量缩放、drain 静默宽限、stop 后按需重启流。`arm64-microkernel-qemu` 通过 `-audiodev wav,id=aud0,path=qemu-sound.wav` + `-device virtio-sound-device,audiodev=aud0` 接入，`sound` 服务 boot 自启，`sound-test` 与 `mp3-player` 均通过同一 IPC 服务链播放成功。
- `components/user/mp3-player`：
  - 播放 48 kHz 立体声 S16_LE WAV、无头 PCM 与内置 440 Hz 测试音；
  - 接入 `components/thirdparty/minimp3`（固定 commit `928adbca79502dbeb4cd6dc8194c31c36228e221`）；
  - 支持 ID3v2 标签跳过、ID3v1 尾标签剥离、44.1/48/32 kHz 等采样率线性重采样到 48 kHz、单声道复制为立体声；
  - `components/thirdparty/minimp3/port/minimp3_port.c` 提供流式解码 + 重采样适配，`tests/test_minimp3.c` 覆盖直接帧解码、流式读取、单声道重采样和非法输入。
- 验证：
  - `osa test --component minimp3` 通过；
  - `osa test --component virtio-snd` 通过：fake virtio-mmio 传输覆盖 probe 失败/重试、四队列初始化、control 命令序列（PCM_INFO/SET_PARAMS/PREPARE/START/STOP）、8 槽背压、TX 完成回收、软件音量缩放、drain 宽限与 stop/重启；
  - `arm64-microkernel-qemu` 的 `osa verify-image` 以 167/167 条断言通过，串口日志包含 `[vsnd] virtio-snd ready 48000Hz S16_LE stereo`、`[sound-test] ok ... submitted=24 completed=24`、`[mp3-player] ok ... submitted=94 completed=94`，QEMU `wav` 输出写入镜像目录 `qemu-sound.wav`；第三方库验证不占用该基础 profile，转到下面的 `lib-arm64-microkernel-qemu`；
  - 真实 minimp3 测试向量（48 kHz 立体声）解码输出与上游 `.pcm` sha256 完全一致；
  - 带 ID3v2 的 MP3、WAV、无头 PCM 经 `mp3-player` 主机侧端到端逻辑输出均与参考 PCM 一致，44.1 kHz 单声道 MP3 重采样正常；
  - AArch64 EL0 交叉编译 `minimp3_port.c` 与 `mp3-player` 通过。
- 限制：Intel `hda` 与 USB Audio 仍只有计划；QEMU `virtio-snd` 当前只覆盖 48 kHz 立体声 S16_LE 播放输出（未实现 capture、control elements、jack/chmap 与中断通知），且自动化验证以串口日志为准，直接终止 QEMU 时 WAV 头部可能未最终回填。

### 第三方库（2026-12-30 更新）

- ymake 构建的 EL0 第三方静态库（`ya.py` 直接参考/兼容 YiYiYa `eggs/` 目标脚本）：
  - `zlib` 1.2.12、`libpng` 1.6.37；
  - `cjson` 1.7.19、`lz4` 1.8.3、`lua` 5.4.3、`quickjs` 2021-03-27、`libjpeg` 6b、`libwebp` 1.0.2、`libffi` 3.8.0、`libpixman` 0.42.2、`libcmocka` 1.1.5、`libuuid`（e2fsprogs 1.47.2）、`libfreetype` 2.14.3、`libxml2` 2.15.4、`libcairo` 1.18.6；
  - `libevdev` 1.14.0、`libmtdev` 1.1.6、`libudev`（libudev-zero 1.0.4）、`libxkbcommon` 1.7.0、`libwayland` 1.22.0、`libinput` 1.19.4、`libncurses` 5.7；
  - SDL2 栈：`libsdl2` 2.0.20、`libsdl2-image` 2.0.5、`libsdl2-ttf` 2.0.15、`libsdl2-gfx` 1.0.4（配 `libgui` 兼容 shim）；SDL1 栈：`libsdl` 1.2.15、`libsdl-image` 1.2.12、`libsdl-ttf` 2.0.11、`libsdl-gfx` 2.0.25（通过组件级 `include_from`/`include_first` 与独立归档链接，不与 SDL2 符号冲突）；GPU/DRM 客户端栈：`libfoot`、`libgpu`、`libdrm`（通过 ymake 构建为静态库，`libdrm-test` 验证设备枚举/版本/能力查询与归档链接）；`wayland-protocols` 1.48（上游 XML + eggs 生成协议 `gen/*` overlay，`wayland-protocols-test` 验证 xdg-shell/presentation-time 接口元数据）；`libetk`（YiYiYa UI toolkit，`etk-test` 验证 canvas 像素与按钮控件绘制，libgui shim 补齐 bitmap/screen_fill_rect/screen_show_bitmap）；`libxcrypt` 4.5.2（configure 生成头 overlay + 全源码 ymake 静态库，启用 yescrypt/bcrypt/scrypt/sha512crypt 等 strong hash，`libxcrypt-test` 验证 SHA-512 crypt($6$) 生成与口令校验）；`libmbedtls` 3.6.8（minimal TLS1.2 ECC/AES-GCM/SHA-2 配置，`mbedtls-test` 验证 SHA-256 与 AES-GCM）与 `libwolfssl` 5.9.6（bare-metal user_settings wolfCrypt，`wolfssl-test` 验证 SHA-256 与 AES-GCM）；`libopenssl` 3.5.9 libcrypto（linux-aarch64 裁剪配置：no-shared/no-dso/no-async/no-comp/no-afalgeng/no-apps/no-legacy/no-sock/no-asm，保留线程支持，`openssl-test` 验证 SHA-256 与 AES-256-GCM）；`libdynsample`（ymake `kind=shared` 构建 AArch64 ET_DYN 样例及 `DT_NEEDED` 依赖库 `libdyndep.so`，`dynlib-test` 加载验证依赖解析与动态 TLS）；C++ 运行时栈 `libunwind` 12.0.0（bare-metal DWARF unwinder，`_Unwind_*`/`unw_*`）、`libcxxabi` 12.0.0（依赖 libunwind）与 `libcxx` 12.0.0（`cstddef/stdlib` 等 wrapper 保持 `#include_next` 到 musl，基础容器/字符串/虚函数/`new`/`delete` 由 `libcxx-test` 验证）；`cpython` 3.11.9（固定上游 `Python-3.11.9.tar.xz` + SHA256，预构建脚本交叉编译最小静态 `libpython311.a`，内置精简 `pyconfig.h`、冻结 bootstrap/io/encodings 模块与 POSIX/musl 适配，`python-test` 通过扩展代码/数据窗口和 96 MiB demand-paged heap arena 验证嵌入解释器初始化与脚本执行）；`libffmpeg` 4.4.3（固定上游 `ffmpeg-4.4.3.tar.xz` + SHA256，经 `port/overlay` 注入官方 configure 生成的 `config.h`、`avconfig.h` 与完整 codec/parser/bsf/demuxer/muxer/protocol 表，`build.py` 调用 FFmpeg Makefile 交叉编译后把 `libavformat/swscale/avcodec/swresample/avutil` 合并为 `libffmpeg.a`，保持 YiYiYa eggs 的完整静态配置：保留默认全部内置 codec/format/parser/bsf/protocol 与 network，禁用 avdevice/avfilter/postproc/avresample/programs/doc/asm/pthreads；EL0 暂以 `ENOSYS` 网络 stub 补齐 socket 符号，`ffmpeg-test` 校验 4.4.3 版本、604 codecs/324 demuxers/168 muxers/27 protocols、WAV 解封装与 PCM_S16LE 解码、swresample 重采样和 swscale 像素转换）。
- 动态 ELF 与 exec：musl 组件接入上游 `ldso/dynlink.c`（静态 EL0 主程序可用 `export_dynamic`/`export_symbols` 导出 `.dynsym`，共享对象按 `PT_LOAD` 映射到 mmap 窗口并用 `DT_RELA`/`DT_JMPREL`/`DT_RELR` 重定位；`dlopen` 依赖 `DT_NEEDED` 与构造函数也走同一路径）；`loader-elf` 支持固定地址 ET_DYN 主程序的 `PT_DYNAMIC` 重定位（含 weak 未定义符号）；`oa_mmap_ex` 增加 `MAP_FIXED` 原位重映射以配合 musl `map_library`；`oa_execve`/shell 的 `spawn`/`exec` 改为按文件 stat 大小动态 mmap（`exec-size-test` 以约 2.67 MiB ELF 自替换验证）。
- `ymake_build.py` 自动拉取固定 sha256 的上游源码、生成 project wrapper、复制 `eggs` 风格 `ya.py` 为 `osa_targets.py`；简单 `add_deps(...)` 头文件依赖由同级组件 manifest 自动生成，不再需要逐库手写 `deps.py`。`third_party.patches` 保留 eggs 里的 CVE/兼容补丁（如 libjpeg `jdmarker.c`、cmocka aarch64 头修复、QuickJS `hasOwn`/弱终端路径、libmtdev/libwayland/libudev 的 EL0 适配）；新增 `third_party.overlay` 把生成的配置头/源码（libxkbcommon `parser.c/.h`、Wayland `gen/*`、libevdev `event-names.h`）合并进解压后的源码根。
- 为支撑这些库，musl 组件补齐 `clock`/`difftime`/`mktime`/`strcoll`/`tmpfile`/`tmpnam`/`freopen` 与 `atan/atan2/asin/acos/tan/hypot/rand` 等源码；shell 的 `spawn`/`exec` 改用 `fs_bulk_read` 读取 ELF（避免 40 字节 IPC 逐包读取大程序）。
- 验证：专门的 `lib-arm64-microkernel-qemu` profile 的 `osa verify-image` 以 285/285 条断言通过；`png-test` 验证 libpng，`thirdparty-test` 验证 cJSON/LZ4/Lua/libffi/pixman/libuuid/cmocka/libjpeg/libwebp/libxml2，`thirdparty-gfx-test` 验证 FreeType/Cairo，`thirdparty-input-test` 验证 libevdev/mtdev/libudev/libxkbcommon/Wayland/libinput，`thirdparty-term-test` 验证 libncurses，`sdl2-test` 验证 SDL2 窗口/软件 framebuffer、SDL_image PNG 解码、SDL_ttf 版本与 SDL2_gfx 缩放，`sdl-test` 验证 SDL1 窗口/软件 framebuffer、SDL_image PNG 解码、SDL_ttf 版本与 SDL_gfx 缩放，`libdrm-test` 验证 libdrm 设备枚举/版本/能力查询与 libgpu/libfoot 链接，`wayland-protocols-test` 验证 xdg-shell/presentation-time 生成协议，`etk-test` 验证 libetk canvas/widget，`libxcrypt-test` 验证 SHA-512 crypt($6$) 生成与口令校验，`mbedtls-test`/`wolfssl-test` 验证各自 SHA-256 与 AES-GCM，`openssl-test` 验证 libcrypto SHA-256/AES-256-GCM，`dynlib-test` 验证 musl `dlopen`/`dlsym`/`dlerror`/构造函数、外部符号解析、`DT_NEEDED` 依赖与动态 TLS，`exec-size-test` 验证 >2 MiB ELF 的 `execve` 动态分配路径，`libcxx-test` 验证 libc++/libc++abi/libunwind 基础 C++ 运行库，`python-test` 验证最小静态 CPython 3.11.9 初始化与表达式/容器脚本执行，`ffmpeg-test` 验证完整 FFmpeg 4.4.3 静态库的版本/codec/容器/协议表、WAV 解封装+PCM 解码、swresample 与 swscale；基础 `arm64-microkernel-qemu` 保持 167/167 通过；`osa test --component minimp3` 与 `virtio-snd` 通过；`pytest harness/tests` 149 passed、78 subtests passed。
- 限制：QuickJS 单独构建成功，但 YUI 内嵌 mquickjs 共用 `JS_*`/`cutils` 符号，暂不能与 YUI 链接进同一个 EL0 程序，因此未加入 `lib-arm64-microkernel-qemu` 的 `user_libs`；Cairo 在无 compiler-rt 的 EL0 上关闭 `HAVE_UINT128_T` 走 64 位软件实现；Weston、libchez 等更重的 eggs 栈尚未移植；FFmpeg 网络协议代码已完整编入但 EL0 暂未实现 socket 后端（相关调用返回 `ENOSYS`），且未启用依赖外部 zlib 的 codec（与 YiYiYa eggs 配置一致），当前只提供静态库而非 `ffmpeg` CLI；mbedTLS/wolfSSL 本轮先接通核心密码学原语，OpenSSL 目前先落 libcrypto（libssl/TLS 与 socket 支持后续再接），TLS 网络收发尚未在 EL0 验证；`libfoot`/`libgpu`/`libdrm` 已移植为静态库，但 OS-Anything 尚未实现 YiYiYa `/dev/foot` 服务，因此 GPU 提交/上屏路径暂无 EL0 运行时后端；libgui 目前为 320x180 内存 framebuffer 兼容 shim，尚未接 OS-Anything display.v1。动态库方面当前已支持 ymake `set_kind("shared")` 构建 ET_DYN 共享对象及 `DT_NEEDED`/动态 TLS 验证，但 musl `dlclose` 仅校验句柄不卸载映射，动态模块的异常展开尚未纳入本 profile 验证；C++ 基础运行库暂按 `-fno-exceptions -fno-rtti` 使用（libunwind 已作为 libcxxabi 的真实展开依赖），eggs 的 `libstdc++` 树是宿主机 x86_64/darwin 预配置且缺 generated target headers/ya.py，未在本轮改为 EL0 运行库；CPython 目前是最小静态嵌入运行时（bootstrap/io/encodings 冻结，动态扩展模块、完整标准库文件树、socket/ssl 与交互 REPL 后续再接），且构建期生成冻结字节码需要宿主 Python 3.11 解释器。

### 板级与 metal 镜像

- `firmware-image` 已支持 `arm64 / arm / riscv32 / riscv64 / xtensa / x86 / x86_64` 构建路径，产出 ELF、UEFI PE/COFF、SD 卡镜像、裸机固件等；`osa flash` 提供板级烧录后端。
- 已有实机/镜像记录的板级目标：`sc8280xp-microkernel`（UEFI `BOOTAA64.EFI` + `kernel.elf`）、`luckfox-pico-mini-microkernel`（`osa flash` + SD 回读校验 + 串口）、`t113-s3-microkernel`（FEL/UMS + SD 启动 + 双核 SMP）、`rpi5`、`rk3568-z96a`、`esp32-c3-watch`、`esp32-camera` 等；细节与验证边界见 `docs/BOARD_BRINGUP.md` 和各 profile README。
- 不是所有 metal profile 都有实机 HIL 验证；部分目标依赖本地交叉工具链（如 `arm-none-eabi-gcc`、`riscv32-esp-elf-gcc`、`xtensa-esp32-elf-gcc`）。

### Hub 分发

- `osa package --system/--component/--all`：生成可复现 `.tar.gz` + `.sha256` 侧车。
- `osa hub` / `osa hub search` / `osa hub info` / `osa hub verify` / `osa hub index`：列出、搜索、查看、校验源码包并生成静态目录 `index.json`。
- `osa install` / `osa uninstall`：从本地 `hub/` 或 `--from` 安装/卸载组件包（默认校验 sha256）。
- `hub/` 是 `osa-hub` 子模块，包含 250+ 源码包与静态 GitHub Pages 页面（`index.html` + `assets/`）。
- 限制：远程市场、发布评分、签名信任链和自动同步尚未完成；新组件（如本次 `minimp3`）需要重新执行 `osa package --all` / `osa hub index` 才会进入 Hub 包目录。

## 4. 工具链与测试

- `osa doctor` 检查 Python / clang / lld / 可选交叉 GCC / libusb；Windows 下推荐 MSYS2 clang/ld.lld 与 Python 3.11。
- `osa test` 运行组件 `tests:` host 单元测试；本次新增 `minimp3`、`virtio-snd` host 测试通过。部分既有测试依赖本地编译器/运行环境，单次全量结果以具体机器环境为准。
- `osa verify-image <out/.../image>` 按 profile `verify.expect` 验证 QEMU 镜像串口输出；`osa run --system <profile>` 一条命令完成 compose + build + run + verify。

## 5. 已知限制

- 4 个 planned family（`exokernel`、`rtos`、`multikernel`、`distributed`）仍只有契约；`cluster-bundle` adapter 未实现。`hypervisor` 已提供实验性 `vm-image` 实现（`hypervisor-arm64-qemu`，M1 单 VM 启动 Linux；多 VM/vGIC/virtio 仍待 M3/M4）。`wasm` 已提供 `wasm-bundle`（`musl-sim-web`）；浏览器无原始宿主网卡，web 构建的 `ping-musl` 走 lwIP loopback，原生 `musl-sim` 的 `net-sim` 仍走真实宿主网络。
- `boot-image` 目前只实现 x86_64 UEFI unikernel；其他 family/topology 用 `firmware-image`。
- Intel `hda` 与 USB Audio 尚未实现；QEMU 音频已通过 `virtio-snd` 播放链路（48 kHz 立体声 S16_LE 输出）端到端验证，SC8280XP 音频继续由 `snd-sc8280xp` 提供。
- `virtio-gpu` / `virtio-input` / `services/tcpip` 等部分契约仍是 planned 占位；QEMU 图形桌面主要使用 `display-sim`/内存渲染或平台专用驱动。
- metal 镜像能力已打通构建与部分板级烧录（Luckfox/T113 等），但并非所有板子完成实机验证；SC8280XP 的 WiFi/音频/蓝牙/摄像头等仅覆盖已记录的 bring-up 范围（例如 WPA2 需配置 `/fat/etc/wlan.json`）。
- Identity/Policy/Audit Phase 1–3 核心与 QEMU 验证已实现，但启动前图形登录、ACL/MAC 后端、多会话保活仍未完成（见 `docs/system/IDENTITY.md`）。
- ext2 尚无 triple indirect / 稀疏文件优化；FAT32 LFN 当前按 ASCII 编码；部分 POSIX 语义只在特定 monolithic/microkernel profile 覆盖，不等同完整 Linux 兼容。
- Hub 是本地源码包与静态目录：远程仓库生态、包签名、评分与自动更新仍属后续工作；`hub/` 目录需要重新打包才会包含最新组件变更。

## 6. 快速复现

```bash
export PYTHONPATH=harness

# 语言/规则与组件
python -m osa validate profiles/sc8280xp-microkernel/system.yml
python -m osa test --component minimp3
python -m osa test --component virtio-snd
python -m osa component minimp3

# QEMU 链路
python -m osa run --system arm64-qemu -j 8
python -m osa run --system arm64-microkernel-qemu -j 8
python -m osa run --system sc8280xp-microkernel-qemu -j 8
python -m osa run --system mono-musl-qemu -j 8
python -m osa run --system learning-os-qemu -j 8

# metal 镜像构建（部分需要本机交叉工具链/模型文件）
python -m osa build --system sc8280xp-microkernel -j 8
python -m osa build --system luckfox-pico-mini-microkernel -j 8
python -m osa build --system t113-s3-microkernel -j 8
python -m osa flash --system t113-s3-microkernel

# Hub
python -m osa hub verify
python -m osa hub search paging
python -m osa package --component minimp3
```

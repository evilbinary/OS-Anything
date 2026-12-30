# sc8280xp-microkernel

Huawei MateBook E Go（`gaokun3` / SC8280XP）的 OS-Anything UEFI 微内核移植。
启动链参考本机 YiYiYa `boot/uefi`、`duck/platform/sc8280xp` 与 `duck/modules/`
（gpu / usb / touch / spi / gpio），保留 OS-Anything 的 microkernel、EL0 服务、
`oa_boot_info_t`、`display.v1` / `block.v1` / `input.v1` 组件模型。

## 硬件事实

| 项目 | 值 |
|---|---|
| SoC | SC8280XP / Snapdragon 8cx Gen 3（4×Cortex-X1C + 4×Cortex-A78C，8 核） |
| 内存 | 16 GiB LPDDR4x（当前 PMM 使用 UEFI 报告在 4 GiB 以下的 conventional/loader RAM） |
| 固件 | UEFI（无 U-Boot / 无可用 DTB；需在设置中关闭 Secure Boot） |
| 内核入口 / 链接 | `0xF1000000`，loader 启动前预留 64 MiB UEFI 窗口 |
| 显示 | UEFI GOP 报 `2560x1600 format=1 ppsl=2560`；`FrameBufferBase=0` 时回退 `0xC6200000 / 0x02400000`，实际线性布局按 mainline `chosen/framebuffer0` 为 **1600×2560 stride 6400** ARGB8888（竖屏） |
| 中断控制器 | GICv3：GICD `0x17A00000`，GICR `0x17A60000`（每核 `0x20000`） |
| 定时器 | ARM generic timer，虚拟定时器 CNTV PPI 27 |
| SMP | PSCI via SMC，MPIDR Aff1 编核（`mpidr_shift=8`），当前内核支持 4 核 |
| 调试串口 | GENI UART17（QUP2）`0x00884000`，固件已配 115200；驱动仅 TX |
| 屏幕帧缓冲 | 以 `mk_map_device()` 映射为 Device-nGnRnE，`display-gop` 按 1600×2560/stride 6400 提供 `display.v1` |
| USB 控制器 | DWC3 xHCI：hc2 `0x0A400000`、hc0 `0x0A600000`、hc1 `0x0A800000`（各 128 KiB 窗口）；按 YiYiYa 顺序 `hc2 -> hc0 -> hc1` 初始化 |
| USB 存储 | USB 读卡器（BOT/SCSI，512 字节扇区）上的 SD 卡，单 FAT32 分区同时存放启动文件与桌面资源 |
| USB 输入 | 内置 FE1.1s hub 下游 HID 键盘/触摸板（Boot/Report 协议），中断端点轮询 |
| 触摸屏 | Himax HX83121A，QUPv3 SPI6（SE6 `0x00998000`）+ TLMM GPIO（`0x00F100000`：GPIO174=MODE、GPIO99=RESET、GPIO175=INT）+ GCC QUP0 时钟投票（`0x00100000`） |

## 构建（metal 真机 profile）

```bash
PYTHONPATH=harness python3 -m osa build --system sc8280xp-microkernel -j 8
```

产物：

```text
out/sc8280xp-microkernel/0.1.0/metal/image/
  EFI/BOOT/BOOTAA64.EFI   # PE32+ AArch64 EFI Application
  kernel.elf              # 链接在 0xF1000000 的 microkernel ELF（内嵌全部 EL0 app）
  apps/                   # ewokos-nsh TSX 桌面应用（桌面资源）
  etc/                    # desk 配置（etc/desk/*.json 等）
  usr/system/             # Sarasa 字体与壁纸
  tmp/
  firmware.elf / firmware.bin
  LOAD.txt / manifest.yml / build.log
```

`BOOTAA64.EFI` 由 `boot-sc8280xp` 的 `uefi_loader` 元数据用 Clang Windows AArch64 目标
编译 COFF，再由 `rust-lld -flavor link /subsystem:efi_application` 链接；构建器会校验
PE32+ / machine `0xAA64` / subsystem 10。`build.user_files` 在 metal 构建时直接复制到
`image/` 根目录，供用户整体拷入 FAT32 SD 卡。

## 放进 FAT32 SD 卡与启动

MateBook E Go 无 U-Boot/DTB，SD 卡为**单个 FAT32 分区**，通过 USB 读卡器接入
（与 YiYiYa 相同）。目录布局：

```text
/EFI/BOOT/BOOTAA64.EFI
/kernel.elf
/apps/...
/etc/desk/...
/etc/desk.json
/etc/display.json
/usr/system/fonts/SarasaMonoSC-Regular.ttf
/usr/system/wallpapers/starwars.jpg
```

1. 将 SD 卡格式化为单个 FAT32 分区。
2. 把 `out/sc8280xp-microkernel/0.1.0/metal/image/` 下的 `EFI/`、`kernel.elf`、`apps/`、
   `etc/`、`usr/`（可选 `tmp/`）复制到该分区根目录；不要只复制 `BOOTAA64.EFI` 与
   `kernel.elf`，否则真机 VFS 挂载根盘后找不到桌面资源。`firmware.elf`/`firmware.bin`/
   `build.log`/`manifest.yml` 是本地构建产物，无需复制到 SD 卡。
3. 将 SD 卡插入 USB 读卡器，接到 MateBook E Go；UEFI 设置关闭 Secure Boot。
4. 从 USB 设备启动 `BOOTAA64.EFI`（或选择 USB 设备）。
5. Loader 行为：
   - 预留 `0xF1000000` 内核窗口（64 MiB，失败时按 32 MiB…2 MiB 递减重试）；
   - 查询 GOP，`FrameBufferBase=0` 且分辨率 2560×1600 时回退 `0xC6200000`；
   - 从启动卷读取 `/kernel.elf`（ELF64 AArch64，按 `p_vaddr` 加载全部 `PT_LOAD`）；
   - 拷贝最终 UEFI memory map 到 loader BSS 块，**必须调用 `ExitBootServices`** 后清 cache、
     关 MMU/cache 跳入 EL1（`x0 = sc8280xp_boot_desc_t*`）；
     在 SC8280XP 上跳过 EBS 会导致固件/QHEE 不交接 PCIe endpoint inbound DMA，
     BHI doorbell 后 SBL 第一次 DMA 读固件即整机复位（详见
     `components/drivers/wlan-sc8280xp/README.md` 的“故障根因记录”）；
   - 内核 boot glue 构造 `oa_boot_info_t`，启动 GICv3 / timer PPI 27 / PSCI SMP /
     UART17；之后 EL0 启动顺序为 `service -> console -> clock -> usb -> vfs -> worker ->
     shell -> xserver -> desktop(ewokos-nsh)`。

## 启动后的真机架构

- `usb`（`components/system/usb`）：单个 EL0 系统服务进程通过 `mk_map_device()` 映射并独占
  hc2/hc0/hc1 三个 DWC3 xHCI 控制器，用 `mk_dma_alloc()` 分配物理连续、Normal
  Non-Cacheable 的 DMA 池；完成控制器复位、端口枚举、内置 hub、HID 键盘/触摸板与
  USB 读卡器 BOT/SCSI 探测。`components/drivers/touch-himax` 触摸屏驱动（SPI6/TLMM/GCC）
  在服务内初始化，HID 与触摸事件通过统一 sink 汇入服务进程的输入事件队列。
  - 同一进程在 endpoint 8 上提供 `block.v1` IPC 服务（device `usbblk`，512 字节扇区读写）
    与输入轮询 IPC（`OA_INPUT_IPC_OP_POLL=0x100` / `READ=0x101`，定义在
    `components/common/include/input_ipc.h`）。
- `vfs`（`system/vfs`）：通过块设备 IPC（endpoint 8）访问 `usbblk`，把 FAT32 根盘挂到
  `/fat`，随后由 `backend_bind_default_mounts()` 自动把 `/fat/apps`、`/fat/etc/desk`、
  `/fat/usr/system`（存在 `/bin` 时也包含）bind 到 `/apps`、`/etc/desk`、`/usr/system`。
  因此 `/etc/fstab` 不需要额外配置，桌面资源与启动文件都在同一张 FAT32 SD 卡上。
- `xserver` + `ewokos-nsh`：`display-gop` 输出 1600×2560 竖屏帧缓冲；`input-usb-ipc`
  客户端通过 `components/common/include/input.h` 的 `input.v1` API 向 `usb` 轮询键盘/触摸板
  与触摸屏事件，`ewokos-nsh` 在 xserver xclient 共享窗口内运行 `/apps/desktop` 完整桌面
  （Sarasa 字体、壁纸、desk 配置）。
- 触摸屏驱动把 Himax 原始电容帧（40×60）解析成绝对坐标，按 `TOUCH_ROTATE_MODE`
  宏（默认 0：`x=1599-ty, y=tx`）从触摸 IC 的 2560×1600 横屏坐标映射到 xserver 的
  1600×2560 竖屏坐标，再作为 `OA_INPUT_EVENT_TOUCH` 交给 xserver 做点击/拖动。

## 预期输出

完整清单见 `LOAD.txt` / `verify.expect`，核心输出包括：

```text
[uefi] OS-Anything SC8280XP loader
GOP: 2560x1600 format=1 ppsl=2560
FB: 0x0 size=16384000
kernel.elf size=...
kernel window 0xF1000000 size 0x04000000
kernel.elf entry=0xF1000000 ...
jumping to kernel

OS-Anything 0.1.0
system   sc8280xp-microkernel
board    Huawei MateBook E Go (SC8280XP)

[oa] sc8280xp uefi -> el1
[oa] sc8280xp gicd 0x17a00000 gicr 0x17a60000 timer irq 27
[oa] microkernel: boot
[oa] mk smp cpu1 ready
[oa] mk smp ipi ok
[oa] mk smp user cpu1
[console] microkernel console online
[clock] microkernel clock online
[init] microkernel service manager
[init] services ready
[init] starting shell
[shell] microkernel shell
[shell] ready
[usb] init mask=0x7 order=hc2,hc0,hc1
[usb] hc2 present ports=...
[usb] hc2 portN attached
[usb] device addr=... vid=... pid=... class=...
[usb] hub ports=...
[usb] keyboard ready if=... ep=...
[usb] mouse/touchpad ready if=... ep=... rid=...
[usb] storage '...' '...'
[usb] storage ... sectors x 512
[usb] block device ready
[usb] init done storage=1 kbd=1 mouse=1
[touch] raw mode ready
[usb] service online ep=8 sectors=... touch=1
[vfs] microkernel vfs online
[xserver] display phys=1600x2560 logical=1600x2560 scale=1000 bpp=32
[xserver] xserver online
nsh: loading shared font /usr/system/fonts/SarasaMonoSC-Regular.ttf
nsh: runtime ready (...)
nsh: launched 'desktop' from /apps/desktop in-process
```

> 真机若缺少某个 USB 设备（例如未接键盘/触摸板），`[usb] init done` 中对应计数为 0 属正常；
> 只要 `storage=1`、`[usb] service online`、VFS 挂载成功且 `nsh: launched 'desktop'` 出现，
> 桌面即可启动。触摸首次按下会打印最多 8 条 `[touch] down raw=...,... display=...,...`
> 日志，用于核对坐标旋转方向；若方向不对可调整
> `components/drivers/touch-himax/src/touch_himax.c` 的 `TOUCH_ROTATE_MODE`（0/1/2/3）后重编。

## QEMU EDK2 验证 profile

当前环境没有 MateBook E Go 真机，因此同时提供
`profiles/sc8280xp-microkernel-qemu` 验证整条 UEFI 引导链（loader、ExitBootServices、
ELF 加载、GICv3、CNTV PPI27、PSCI via HVC、2 核 SMP、PL011 console、EL0 display/vfs/shell/xserver
与 ewokos-nsh 完整桌面）：

```bash
PYTHONPATH=harness python3 -m osa build --system sc8280xp-microkernel-qemu -j 8
PYTHONPATH=harness python3 -m osa verify-image \
  out/sc8280xp-microkernel-qemu/0.1.0/qemu/image
# -> verify-image: 25/25 expectations
```

QEMU profile 使用 virtio-blk + ext2 根盘（`run.mounts` 把桌面资源 bind 到 `/apps`、
`/etc/desk`、`/usr/system`）并保留 `input-null` 桩，不模拟 SC8280XP xHCI/SPI6；
真机 USB/FAT32/触摸驱动只在该 metal profile 中编译与运行。

也可以交互运行（串口直连当前终端，退出用 QEMU `Ctrl-A x`）：

```bash
PYTHONPATH=harness python3 -m osa run --system sc8280xp-microkernel-qemu -i
# 或直接运行脚本：
sh out/sc8280xp-microkernel-qemu/0.1.0/qemu/image/run-qemu.sh
```

注意：`sc8280xp-microkernel` 是 `target: metal` 的真机 FAT32 SD profile，`osa run --system
sc8280xp-microkernel -i -c gui` 会被 harness 拒绝（`interactive QEMU is not available for
metal system`），真机请按上面的 SD 卡步骤启动；QEMU 验证请使用带 `-qemu` 后缀的 profile
（它没有可用的 GUI 显示设备，只提供串口终端验证，不要传 `-c gui`）。

## HTML dev 客户端

设备上的 `dev` HTTP 服务会在 `/fat` 提供 VFS 文件；镜像会把
`components/system/dev/client.html` 放到 SD 卡根 `/dev.html`。设备启动并连上 WiFi 后，
浏览器访问：

```text
http://<设备IP>:9004/fat/dev.html
```

客户端支持：

- `/run` 命令：`ps`、`spawn <app>`、`kill <pid>`、`reboot`（含命令历史和快捷按钮）
- `BOOTLOG.TXT` 查看、末尾行数、子串/正则过滤、2 秒自动刷新
- VFS 文件文本预览、下载、`PUT` 上传（带进度）、`/md5/` 查询、`/fatstat`
- 上传是原子替换：写入同目录临时文件 `UP<n>.TMP` → `fsync` → 回读 MD5 校验并与
  `X-Content-MD5` 对比 → `rename` 覆盖目标；任何失败只删除临时文件，原目标不变
- 设备地址可修改并保存在浏览器 localStorage

在线设备也可以直接用 `dev` 更新页面文件，无需重新烧卡：

```bash
curl -T components/system/dev/client.html http://192.168.0.104:9004/fat/dev.html
```

> dev 服务响应已带 CORS 头（并处理 `OPTIONS` 预检），因此直接打开本地 `client.html` 也可以用；
> 也可以访问设备上的 `http://<设备IP>:9004/fat/dev.html`。

## 当前范围与已知限制

已实现（QEMU EDK2 验证通过）：

- `boot-sc8280xp`：ARM64 UEFI PE/COFF loader + 0xF1000000 内核加载 + EL1 跳转；
- `uart-geni`：UART17 GENI raw TX（kernel/EL0 console 共用，TX-only）；
- `gic-v3`：可配置 GICD/GICR 基址，支持 SC8280XP Aff1 与 QEMU Aff0 的 redistributor 选择/SGI；
- `gic-v3` + `timer-arm-generic`：CNTV PPI 27 定时抢占；
- `smp-arm64`：PSCI CPU_ON / SGI IPI / 4 核上限（QEMU 2 核验证，metal 配置 4 核）；
- 内核 DMA/映射：`mk_dma_alloc(size, align)`（`MK_SYS_DMA_ALLOC`）分配物理连续 + 对齐的
  DMA 内存并映射为 Normal Non-Cacheable（MAIR attr2）；`aspace_map_phys(..., oa_aspace_map_type_t)`
  统一 NORMAL / NONCACHE / DEVICE 三种映射属性；
- `display-gop`：GOP 回退线性帧缓冲 1600×2560 stride 6400 ARGB8888（竖屏）`display.v1` EL0 驱动（Device 映射）；
- `services/xserver` + `system/xserver`（endpoint 12）+ `ewokos-nsh`：完整 Rust NSH 运行时与
  `/apps/desktop` TSX 桌面（共享字体、壁纸、desk 配置），xclient 共享窗口合成；支持键盘、
  相对鼠标/触摸板与绝对触摸事件（`OA_INPUT_EVENT_TOUCH`）；
- 真机 `usb-xhci-sc8280xp` + `system/usb` + `input-usb-ipc`：DWC3 xHCI
  （hc2/hc0/hc1）、内置 hub、HID Boot/Report 键盘与触摸板、BOT/SCSI USB 读卡器、
  block.v1 IPC + 输入轮询 IPC；
- 真机 `touch-himax` 驱动组件：Himax HX83121A SPI6 原始电容帧解析、40×60 基线/
  CMF/去孤点/质心坐标、触摸事件回调；`spi6_sc8280xp.c`/`touch_himax.c` 分层，
  GPIO 使用 `gpio-sc8280xp`（`gpio.v1` + 下降沿 IRQ 锁存扩展），SPI6/GCC 通过
  `mk_map_device()` 映射；详见 `components/drivers/touch-himax/README.md`；
- `services/vfs` + `fat32`：通过块设备 IPC 挂载单 FAT32 根盘到 `/fat`，自动 bind `/apps`、
  `/etc/desk`、`/usr/system`、`/bin`；
- 音频服务栈：`audio.v1` / `audio-service.v1` + `services/audio` + `system/sound` +
  `snd-sc8280xp`（ADSP firmware）+ `sound-test`；`mp3-player <file>` 支持 48 kHz 立体声
  S16_LE WAV、无头 PCM 与基于 `minimp3` 的 MP3（ID3v2 跳过、44.1/48 kHz 等采样率重采样、
  单声道转立体声），无参数时播放内置 440 Hz 测试音；`minimp3` 通过 profile `user_libs`
  链接，流式适配与 host 单测位于 `components/thirdparty/minimp3/`；
- 真机 `pcie-sc8280xp` + `wlan-sc8280xp`：在 loader 正确调用 `ExitBootServices`
  的前提下，WCN6855 已完成 PCIe4 复位建链、BHI/MHI 固件加载、QMI EEPROM/BDF/M3、
  WMI ready、country 设置与周期性 AP 扫描（真机日志 `scan complete aps=38/36/41`）；
  WPA2 关联等待配置 `/fat/etc/wlan.json` 中的 `ssid` 与 `psk` 后验证；详见
  `components/drivers/wlan-sc8280xp/README.md` 的故障根因与验证记录；
- loader 传入 GOP/RSDP/UEFI memory map，boot glue 构造 `oa_boot_info_t` 与 4 GiB 以下 MMU/PMM 视图。

真机 bring-up 需注意（尚未在 MateBook E Go 实机验证）：

- **USB 枚举**：`sc_usb.c` 的 hub 子设备枚举沿用 YiYiYa 的软件 SET_ADDRESS / 单 slot 逻辑
  （`g_active` 拦截 SET_ADDRESS，子设备共用父控制器 slot 的 endpoint 配置）。若真机内置
  FE1.1s hub 下游键盘/触摸板无法正确路由，需要改为每设备独立 xHCI slot + route string / 多 slot
  context；当前无热插拔扫描（仅启动时枚举，后续可加端口状态变化重扫）。
- **触摸坐标**：默认 `TOUCH_ROTATE_MODE=0`（`x=1599-ty, y=tx`）把触摸 IC 的 2560×1600 横屏
  坐标映射到 1600×2560 竖屏帧缓冲；真机需根据实际按压位置选择 0/1/2/3 之一。触摸屏依赖
  SPI6 FIFO 轮询与 UEFI 留下的 GENI 默认时钟源，若 UEFI 在该平台关闭 SE6 时钟或改写配置，
  日志会停在 `[touch] ... failed`，需要补充 GCC RCG/时钟配置。
- **显示布局**：UEFI GOP 文字模式报 `2560x1600 ppsl=2560`，但 `FrameBufferBase=0`，
  mainline `chosen/framebuffer0` 的实际线性缓冲是竖屏 `1600x2560`、`stride=6400`、`a8r8g8b8`。
  本版 `display-gop` 已按 1600×2560/6400 输出；后续若需要横屏桌面，应在 xserver/显示服务做
  旋转合成或接入 MDSS/DSI。
- **SD 卡文件系统**：FAT32 驱动通过 `usbblk` 只读/可写基本簇链；根盘必须为单个 FAT32 分区，
  且启动文件（`EFI/`、`kernel.elf`）与桌面资源（`apps/`、`etc/`、`usr/`）都在同一分区。
  VFS 自动 bind `/apps`、`/etc/desk`、`/usr/system`；如需其他路径可在 `/fat` 下自行创建或
  扩展 `backend_bind_default_mounts()`。
- **UART17 只有 TX 无 RX**：shell 交互与桌面输入来自 USB HID 键盘/触摸板与 Himax 触摸屏，
  不再使用 `input-null`；真机早期诊断依赖 UART17 日志。
- 当前内核 `OA_MK_CPUS=4`，仅启用 4 个核；SC8280XP 的另外 4 核待扩展。
- WiFi WCN6855、PCIe4/PCIe2A、NVMe、EC 电源、蓝牙、摄像头、音频与 Himax
  触摸屏均已接入并在真机验证，移植问题与验证记录见各自驱动目录的
  `README.md`；RTC（PMK8350/SDAM6）、VADC/thermal 与原生 DPU/DSI 尚未移植。
  Adreno 690 已通过 `gpu` 服务 + `liboa-drm` + Mesa freedreno 跑通离屏 3D、
  EGL/GLES 与窗口茶壶，踩坑记录见 `components/drivers/gpu-sc8280xp/README.md`。
- PMM 当前只接收 UEFI memory map 中 `0x40000000..0x100000000` 的可用 RAM；16 GiB 高地址区
  尚未纳入。`aspace-arm64` 为 0xF1000000 内核补了 `0xC0000000..0x100000000` 1 GiB Normal 映射。
- Loader 依赖 EDK2 `AllocateAddress` 在 `0xF1000000` 预留窗口（YiYiYa 真机已验证该地址可用）；
  若失败会尝试 32 MiB…2 MiB 窗口，ELF 必须放得下（当前 kernel.elf 约 35 MiB，上限 64 MiB）。
- Secure Boot 必须关闭；loader 未做签名。

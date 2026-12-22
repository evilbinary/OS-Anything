# sc8280xp-microkernel

Huawei MateBook E Go（`gaokun3` / SC8280XP）的 OS-Anything UEFI 微内核移植。
启动链参考本机 YiYiYa `boot/uefi` 与 `duck/platform/sc8280xp`、`duck/modules/gpu/sc8280xp.c`，
保留 OS-Anything 的 microkernel、EL0 服务、`oa_boot_info_t` 与 `display.v1` 组件模型。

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
| 屏幕帧缓冲 | 以 `mk_map_device()` 映射为 Device-nGnRnE，`display-gop` 按 1600×2560/stride 6400 提供 `display.v1`（GOP 的 2560×1600 ppsl 不能直接作为线性 stride） |

## 构建（metal 真机 profile）

```bash
PYTHONPATH=harness python3 -m osa build --system sc8280xp-microkernel -j 8
```

产物：

```text
out/sc8280xp-microkernel/0.1.0/metal/image/
  EFI/BOOT/BOOTAA64.EFI   # PE32+ AArch64 EFI Application
  kernel.elf              # 链接在 0xF1000000 的 microkernel ELF
  firmware.elf / firmware.bin
  LOAD.txt / manifest.yml / build.log
```

`BOOTAA64.EFI` 由 `boot-sc8280xp` 的 `uefi_loader` 元数据用 Clang Windows AArch64 目标
编译 COFF，再由 `rust-lld -flavor link /subsystem:efi_application` 链接；构建器会校验
PE32+ / machine `0xAA64` / subsystem 10。

## 放进 USB ESP 与启动

1. 准备 FAT32 ESP（USB 启动盘），目录布局：

```text
/EFI/BOOT/BOOTAA64.EFI
/kernel.elf
```

2. UEFI 设置关闭 Secure Boot。
3. 从 USB 启动 `BOOTAA64.EFI`（或选择 USB 设备）。
4. Loader 行为：
   - 预留 `0xF1000000` 内核窗口（64 MiB，失败时按 32 MiB…2 MiB 递减重试）；
   - 查询 GOP，`FrameBufferBase=0` 且分辨率 2560×1600 时回退 `0xC6200000`；
   - 从启动卷读取 `/kernel.elf`（ELF64 AArch64，按 `p_vaddr` 加载全部 `PT_LOAD`）；
   - 拷贝最终 UEFI memory map 到 loader BSS 块，`ExitBootServices` 后清 cache、
     关 MMU/cache 跳入 EL1（`x0 = sc8280xp_boot_desc_t*`）；
   - 内核 boot glue 构造 `oa_boot_info_t`，启动 GICv3 / timer PPI 27 / PSCI SMP /
     UART17 / `display-gop` 等 EL0 服务。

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
[vfs] microkernel vfs online
[init] microkernel service manager
[init] services ready
[shell] microkernel shell
[xserver] display phys=1600x2560 logical=1600x2560 scale=1000 bpp=32
[xserver] xserver online
[xserver] window create id=1 480x270 title=EWOKOS
[ewokos-desktop-test] backend xclient
[ewokos-desktop-test] window created 480x270
[ewokos-desktop-test] pixels ok
[ewokos-desktop-test] ready
[ewokos-desktop-test] render 1598x2540 ...
[xserver] present id=1 checksum=...
```

## QEMU EDK2 验证 profile

当前环境没有 MateBook E Go 真机，因此同时提供
`profiles/sc8280xp-microkernel-qemu` 验证整条 UEFI 引导链（loader、ExitBootServices、
ELF 加载、GICv3、CNTV PPI27、PSCI via HVC、2 核 SMP、PL011 console、EL0 display/vfs/shell/xserver
与 ewokos-desktop 桌面 Shell）：

```bash
PYTHONPATH=harness python3 -m osa build --system sc8280xp-microkernel-qemu -j 8
PYTHONPATH=harness python3 -m osa verify-image \
  out/sc8280xp-microkernel-qemu/0.1.0/qemu/image
# -> verify-image: 26/26 expectations
```

也可以交互运行（串口直连当前终端，退出用 QEMU `Ctrl-A x`）：

```bash
PYTHONPATH=harness python3 -m osa run --system sc8280xp-microkernel-qemu -i
# 或直接运行脚本：
sh out/sc8280xp-microkernel-qemu/0.1.0/qemu/image/run-qemu.sh
```

注意：`sc8280xp-microkernel` 是 `target: metal` 的真机 USB ESP profile，`osa run --system
sc8280xp-microkernel -i -c gui` 会被 harness 拒绝（`interactive QEMU is not available for
metal system`），真机请按上面的 USB ESP 步骤启动；QEMU 验证请使用带 `-qemu` 后缀的 profile
（它没有可用的 GUI 显示设备，只提供串口终端验证，不要传 `-c gui`）。

QEMU 命令由构建器生成：`-M virt,gic-version=3 -cpu cortex-a53 -m 3G
-bios <edk2-aarch64-code.fd> -drive file=fat:rw:<image_dir>,format=raw,if=virtio
-smp 2 -serial mon:stdio -display none -no-reboot`。boot glue 依据 loader 传入的
`board_kind` 选择 QEMU 常量（PL011/GICv3 `0x08000000`/`0x080a0000`/PSCI HVC）或
SC8280XP 常量（UART17 `0x00884000`/GICv3 `0x17a00000`/`0x17a60000`/PSCI SMC）；
QEMU 端没有 GOP（无显示设备），loader 结合 GOP 缺失与 ARM MIDR 判定为 QEMU 测试板。

## 当前范围与已知限制

已实现（QEMU EDK2 验证通过）：

- `boot-sc8280xp`：ARM64 UEFI PE/COFF loader + 0xF1000000 内核加载 + EL1 跳转；
- `uart-geni`：UART17 GENI raw TX（kernel/EL0 console 共用，TX-only）；
- `gic-v3`：可配置 GICD/GICR 基址，支持 SC8280XP Aff1 与 QEMU Aff0 的 redistributor 选择/SGI；
- `gic-v3` + `timer-arm-generic`：CNTV PPI 27 定时抢占；
- `smp-arm64`：PSCI CPU_ON / SGI IPI / 4 核上限（QEMU 2 核验证，metal 配置 4 核）；
- `display-gop`：GOP 回退线性帧缓冲 1600×2560 stride 6400 ARGB8888（竖屏）`display.v1` EL0 驱动（Device 映射）；
- `services/xserver` + `system/xserver`（endpoint 12）与 `ewokos-desktop-test`：xclient 共享窗口内渲染
  Desk Protocol + libdui 桌面 Shell（MenuBar/窗口/Dock），通过 `display-gop` 合成到真机帧缓冲；无字体时
  自动回退 8x16 点阵字；`input-null` 提供 `input.v1` 空输入桩；
- `system/console`、`system/vfs`、`system/shell` 等 EL0 服务；
- loader 传入 GOP/RSDP/UEFI memory map，boot glue 构造 `oa_boot_info_t` 与 4 GiB 以下 MMU/PMM 视图。

真机 bring-up 需注意（尚未在 MateBook E Go 实机验证）：

- **显示布局**：UEFI GOP 文字模式报 `2560x1600 ppsl=2560`，但 `FrameBufferBase=0`，
  mainline `chosen/framebuffer0` 的实际线性缓冲是竖屏 `1600x2560`、`stride=6400`、`a8r8g8b8`。
  若错误使用 GOP 的 2560×1600/stride 10240 画矩形，会在真实面板上表现为错位的绿色条纹方块。
  本版 `display-gop` 已按 1600×2560/6400 输出；后续若需要横屏桌面，应在 xserver/显示服务做
  旋转合成或接入 MDSS/DSI。loader 的 UEFI ConOut 日志与 UART17 TX 仍可用于早期诊断。
- UART17 当前只实现 TX，无 RX；当前 `input-null` 仅让 xserver 启动，不提供鼠标/键盘事件；
  shell 交互与桌面输入需要后续接入 USB DWC3/xHCI + HID 键盘/触摸板。
- 当前内核 `OA_MK_CPUS=4`，仅启用 4 个核；SC8280XP 的另外 4 核待扩展。
- 未接入 NVMe/PCIe、WiFi WCN6855、USB、触摸屏（I2C/SPI HID）、EC、RTC、音频、Adreno GPU 与
  原生 DPU/DSI；根文件系统使用内置用户镜像 + `ram-blk`/ramfs。
- PMM 当前只接收 UEFI memory map 中 `0x40000000..0x100000000` 的可用 RAM；16 GiB 高地址区
  尚未纳入。`aspace-arm64` 为 0xF1000000 内核补了 `0xC0000000..0x100000000` 1 GiB Normal 映射。
- Loader 依赖 EDK2 `AllocateAddress` 在 `0xF1000000` 预留窗口（YiYiYa 真机已验证该地址可用）；
  若失败会尝试 32 MiB…2 MiB 窗口，ELF 必须放得下。
- Secure Boot 必须关闭；loader 未做签名。

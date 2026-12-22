# sc8280xp-microkernel-qemu

SC8280XP UEFI 微内核引导链的 QEMU virt + EDK2 验证 profile，与真机 profile
`profiles/sc8280xp-microkernel` 共用 `boot-sc8280xp`、`display-gop`、GICv3/timer/SMP/EL0 服务，
只把板级常量切换为 QEMU virt：

- 平台：`sc8280xp-qemu`（`-M virt,gic-version=3`、Cortex-A53 ×2、3 GiB RAM）
- 固件：QEMU `edk2-aarch64-code.fd`；ESP 由镜像目录通过 `fat:rw:` 提供
- 串口：PL011 `0x09000000`（IRQ 33）代替真机 GENI UART17
- 中断：GICv3 `0x08000000`/`0x080a0000`，CNTV PPI 27，PSCI HVC
- 文件系统 / 桌面：virtio-blk 根盘为 ext2，`build.user_files` 把 ewokos-nsh 桌面资源写入
  根盘，`run.mounts` 把 `/ext2/apps`、`/ext2/etc/desk`、`/ext2/usr/system` bind 到
  `/apps`、`/etc/desk`、`/usr/system`，运行完整 `ewokos-nsh` 桌面（Sarasa 字体、壁纸、
  `/apps/desktop` TSX 应用）
- 输入：保留 `input-null` 输入桩（QEMU 不模拟 SC8280XP xHCI/SPI6 触摸屏）；真机 USB/FAT32/
  Himax 触摸驱动只在 metal profile 中编译与运行
- 显示：`display-gop` 仍使用 1600×2560 stride 6400 / `0xC6200000` 常量，boot glue 将该窗口从 PMM 保留出来，
  写入只落在保留 RAM 中（QEMU 无显示设备，不代表真实 scanout）；该 profile 同时验证 EL0 xserver +
  ewokos-nsh 完整桌面

## 构建与验证

```bash
PYTHONPATH=harness python3 -m osa build --system sc8280xp-microkernel-qemu -j 8
PYTHONPATH=harness python3 -m osa verify-image \
  out/sc8280xp-microkernel-qemu/0.1.0/qemu/image
# verify-image: 25/25 expectations
```

## 交互运行

```bash
PYTHONPATH=harness python3 -m osa run --system sc8280xp-microkernel-qemu -i
```

串口日志直连当前终端（QEMU 退出：`Ctrl-A x`）。本 profile 没有 `gui` run config；QEMU
`-M virt` 且不加显示设备是为了让 loader 识别为 QEMU 验证板并保持无 GOP 的路径。真机
`sc8280xp-microkernel` 不能使用 `osa run -i`（`target: metal`），请将 metal 镜像目录
`out/sc8280xp-microkernel/0.1.0/metal/image/` 中的 `EFI/`、`kernel.elf`、`apps/`、`etc/`、
`usr/` 复制到单个 FAT32 SD 卡分区根目录后启动 `EFI/BOOT/BOOTAA64.EFI`。

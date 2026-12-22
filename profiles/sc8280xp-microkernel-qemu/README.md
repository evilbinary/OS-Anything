# sc8280xp-microkernel-qemu

SC8280XP UEFI 微内核引导链的 QEMU virt + EDK2 验证 profile，与真机 profile
`profiles/sc8280xp-microkernel` 共用 `boot-sc8280xp`、`display-gop`、GICv3/timer/SMP/EL0 服务，
只把板级常量切换为 QEMU virt：

- 平台：`sc8280xp-qemu`（`-M virt,gic-version=3`、Cortex-A53 ×2、3 GiB RAM）
- 固件：QEMU `edk2-aarch64-code.fd`；ESP 由镜像目录通过 `fat:rw:` 提供
- 串口：PL011 `0x09000000`（IRQ 33）代替真机 GENI UART17
- 中断：GICv3 `0x08000000`/`0x080a0000`，CNTV PPI 27，PSCI HVC
- 显示：`display-gop` 仍使用 1600×2560 stride 6400 / `0xC6200000` 常量，boot glue 将该窗口从 PMM 保留出来，
  写入只落在保留 RAM 中（QEMU 无显示设备，不代表真实 scanout）；该 profile 同时验证 EL0 xserver +
  ewokos-desktop 桌面 Shell（input-null 输入桩）。

## 构建与验证

```bash
PYTHONPATH=harness python3 -m osa build --system sc8280xp-microkernel-qemu -j 8
PYTHONPATH=harness python3 -m osa verify-image \
  out/sc8280xp-microkernel-qemu/0.1.0/qemu/image
# verify-image: 26/26 expectations
```

## 交互运行

```bash
PYTHONPATH=harness python3 -m osa run --system sc8280xp-microkernel-qemu -i
```

串口日志直连当前终端（QEMU 退出：`Ctrl-A x`）。本 profile 没有 `gui` run config；QEMU
`-M virt` 且不加显示设备是为了让 loader 识别为 QEMU 验证板并保持无 GOP 的路径。真机
`sc8280xp-microkernel` 不能使用 `osa run -i`（`target: metal`），请将 ESP 目录中的
`EFI/BOOT/BOOTAA64.EFI` 与 `kernel.elf` 复制到 USB ESP 后启动。

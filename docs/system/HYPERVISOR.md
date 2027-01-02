# Hypervisor 设计与 Linux 客户机适配

状态：实现方案（2027-01-01）
范围：`hypervisor` family 的第一个可运行实现，目标是在 QEMU AArch64 `virt`
上以 EL2 运行独立 Type-1 hypervisor，并启动真实 Linux arm64 内核。

## 1. 目标与约束

- **独立组件**：不修改 `boot-arm64-virt`、`kernel-posix`、`cpu-arm64`、
  `mmu-armv8a`、`exception-arm64`、`serial`、`virtio-*` 等现有组件，也不
  改动现有 profile/platform。
- **可运行 Linux**：QEMU 以 EL2 启动 hypervisor，hypervisor 建立 stage-2
  映射并把 EL1 交给 Linux `Image`；Linux 使用 PL011 串口输出并运行
  initramfs `/init`。
- **可验证**：沿用 `osa verify-image` 的串口 `expect` 校验；可
  `osa run --system hypervisor-arm64-qemu --interactive` 交互运行。
- **先单 VM、后多 VM**：第一版单 vCPU、单客户机、物理设备直通；后续
  再引入多 VM、vGIC、虚拟 UART/virtio 和调度。

## 2. 目标平台

首个目标为 `arm64-virt-hypervisor-qemu`（QEMU `virt`，AArch64）：

- `-machine virt,virtualization=on,gic-version=3`
- `-cpu cortex-a57`（ARMv8.0，避免 `max` 暴露 S1PIE 等新扩展导致额外 EL2 陷入）
- `-m 1G`，RAM 基址 `0x40000000`
- PL011 UART `0x09000000`
- GICv3 distributor `0x08000000`、redistributor `0x080a0000`
- 单 vCPU（`-smp 1`），后续扩展到 SMP

QEMU TCG 支持 ARMv8 EL2、stage-2 和 GICv3，可在 Windows/Linux 宿主机
运行；x86 VMX/SVM 在 TCG 下不可用，因此不作为第一目标。

说明：QEMU 以 ELF 作为 `-kernel` 时不会把 DTB 指针放入 `x0`，也不会自动
加载 DTB；因此 guest DTB 由 `vm_image.py` 在构建期通过 QEMU `dumpdtb`
生成并 patch，再由 QEMU loader 加载到固定地址 `0x43F00000`。

## 3. 组件与代码边界

### 3.1 新增组件

1. `components/boot/boot-hypervisor-arm64/`
   - `role: boot`，`entry: elf`，`architectures: [arm64]`
   - EL2 入口 `_start`：保存 QEMU 传入的 DTB 指针、设置 EL2 栈、清 BSS、
     跳转 `hyp_boot_main()`。
   - `src/boot.c` 与 `include/hyp_boot.h` 定义并填充平台 boot info
     （`ram_base`、Linux 加载/内存范围、DTB/initrd 地址、PL011 基址与时钟），
     通过 `oa_hyp_boot_info_t` 传给 hypervisor 核心；平台常量不再放在
     hypervisor 核心里。
   - 自带 `linker.ld`，加载基址 `0x40000000`，尾部预留 EL2 栈与
     `__hypervisor_end` 符号。

2. `components/kernel/hypervisor-arm64/`
   - `role: kernel`，`language: c`，`architectures: [arm64]`
   - 按 role 归属 `components/kernel/`；`requires: [serial.v1]`，不再内置
     UART 驱动。
   - 自包含的 EL2 monitor 核心：
     - EL2 控制寄存器初始化
     - stage-2 页表与 guest 内存隔离（地址来自 `oa_hyp_boot_info_t`）
     - EL2 异常向量与陷入分发
     - 最小 PSCI 模拟
     - 最小 FDT 解析/修改
     - 基于 `serial.v1` 的日志输出包装
     - 跳转 EL1 启动 Linux

3. `components/drivers/uart-pl011/`
   - `role: driver`，`provides: [serial.v1]`，复用现有 PL011 驱动实现；
   - `compatibility.families` 增加 `hypervisor`，由 profile 与 hypervisor
     核心一起组合，负责 EL2 early console 的 PL011 初始化与字符输出。

### 3.2 新增平台与 profile

- `system/platforms/arm64-virt-hypervisor-qemu/platform.yml`
  - `arch: arm64`，`boot: boot-hypervisor-arm64`，1 GiB 内存，PL011/GICv3/timer。
- `profiles/hypervisor-arm64-qemu/system.yml`
  - `family: hypervisor@0.1`，`target: qemu`，`toolchain: aarch64-none-elf`
  - 组合 `hypervisor-arm64` 与 `uart-pl011`，`user_backend: none`，无普通 user app。
  - `run` 使用 `virt,virtualization=on,gic-version=3` 与 QEMU loader 加载
    Linux `Image` / initramfs。

### 3.3 唯一 harness 适配

- 实现目前为 stub 的 `harness/osa/families/vm_image.py`：
  - 内部复用 `firmware_image.build()` 完成编译、链接、QEMU 脚本生成和
    manifest 输出；不修改 `firmware_image.py` 或其它 builder。
  - 构建后把 guest 资产复制到镜像目录 `guest/`。
  - 把生成的 `run-qemu*.sh/.cmd` 中 `@DIR@` 替换为 `$DIR` / `%~dp0`。
- 只更新 hypervisor 自己的 `system/families/hypervisor/family.yml`
  （`boot` 指向 `boot-hypervisor-arm64`，状态推进到 experimental）。

## 4. 物理内存布局（1 GiB RAM）

```text
0x40000000  .. 0x40200000   hypervisor ELF / EL2 栈 / 页表（2 MiB）
0x40200000  .. 0x80000000   guest 可用 RAM（1022 MiB）
  0x40200000 +              Linux Image（raw 加载，入口为 0x40200000）
  0x43F00000 +              guest DTB（由 QEMU loader 加载）
  0x44000000 +              initramfs.cpio.gz（由 QEMU loader 加载）
```

- hypervisor 在 stage-2 中不映射 `0x40000000..0x40200000`，guest 无法访问
  hypervisor 代码、页表与栈。
- 修改 DTB 的 `/memory/reg`，将 guest 内存起始改为 `0x40200000`、
  大小改为 `0x3FE00000`，避免 Linux 覆盖 hypervisor。
- DTB `/chosen` 写入 `bootargs`、`linux,initrd-start/end`；`/psci` 的
  `method` 设为 `hvc`。
- DTB 中移除 virt PCIe host 节点，避免 Linux 访问当前 stage-2 尚未映射的
  `0x4010000000` ECAM；后续扩展 MMIO 映射时可恢复。

## 5. 启动流程

1. QEMU 以 EL2 进入 `boot-hypervisor-arm64` 的 `_start`，`x0` 在 ELF 启动
   场景下为 0；boot 组件构造 `oa_hyp_boot_info_t`（DTB 默认地址
   `0x43F00000`、PL011 基址 `0x09000000` 等）并调用 `hypervisor_main()`。
2. 设置 EL2 栈、清 BSS、安装 `VBAR_EL2`；通过 `uart-pl011`（`serial.v1`）
   初始化 PL011 并输出 `[hyp] ...`。
3. 校验并修改 DTB：调整 `/memory/reg` 为 guest 可见范围；读取 `/chosen`
   中 bootargs/initrd 并打印。
4. 建立 stage-2 页表（T0SZ=25，39-bit IPA，SL0=1，4 KiB granule，2 MiB
   block 映射，identity IPA=PA）：
   - 低 1 GiB `0x00000000..0x40000000`：Device nGnRnE（UART/GIC 等 MMIO）
   - `0x40000000..0x40200000`：不映射（hypervisor 私有）
   - `0x40200000..0x80000000`：Normal WB inner-shareable guest RAM
5. 配置 EL2 寄存器：
   - `HCR_EL2`: `RW=1`, `VM=1`, `TSC=1`, `E2H=0`, `IMO=0`, `FMO=0`
   - `CNTHCTL_EL2`: 允许 EL1 访问物理计数器与 timer
   - `CPTR_EL2`: 放行 FP/SIMD
   - `ICC_SRE_EL2`: 允许 EL1 访问 GICv3 系统寄存器
6. 校验 Linux Image 魔数（`MZ`/`ARMd`）；入口地址为 `0x40200000`
   （Image 头部 `code0/code1` 跳转到 `stext`，与 QEMU 直接启动一致）。
7. 设置 `ELR_EL2 = 0x40200000`、`SPSR_EL2 = EL1h`、`x0 = guest DTB`，
   `eret` 进入 Linux。
8. Linux 启动，PL011 输出内核日志，initramfs `/init` 输出 guest 标记。

## 6. EL2 异常与 PSCI

- **HVC/SMC**（`EC=0x16/0x17`）：PSCI 模拟，第一版支持：
  - `PSCI_VERSION` (0x84000000)
  - `CPU_OFF` (0x84000002)
  - `SYSTEM_OFF` (0x84000008)
  - `SYSTEM_RESET` (0x84000009)
  - `MIGRATE_INFO_TYPE` (0x84000006)
  - `FEATURES` (0x8400000A)
  - `AFFINITY_INFO` (0x84000004)
  - 未支持调用返回 `NOT_SUPPORTED` / `INVALID_PARAMS`。
- **Stage-2 fault**（`EC=0x24`）：打印 `ESR_EL2`、`FAR_EL2`、`HPFAR_EL2`
  和 guest PC，停止运行，便于调试。
- **WFI/WFE**：第一版不陷入，允许 guest 执行。
- **IRQ/FIQ**：`HCR_EL2.IMO/FMO=0`，物理中断直通 EL1；多 VM 阶段再启用
  GICv3 virtualization。
- **FP/SIMD**：`CPTR_EL2.TFP=0` 直通。

## 7. Guest 资产

- Linux `Image` 与 initramfs 不提交进仓库，构建/运行时通过以下位置查找：
  1. 环境变量 `OSA_HYPERVISOR_LINUX_IMAGE` / `OSA_HYPERVISOR_INITRD`
  2. profile 目录下 `guest/Image`、`guest/initramfs.cpio.gz`
  3. 仓库缓存 `.cache/guests/arm64/Image`、`.cache/guests/arm64/initramfs.cpio.gz`
- `vm_image.py` 将找到的资产复制到 `out/.../image/guest/`，并调用 QEMU
  `dumpdtb` 生成 `guest.dtb`（patch memory/chosen/psci、禁用 PCIe）。
- profile 的 QEMU loader 使用 `@DIR@/guest/Image`、
  `@DIR@/guest/initramfs.cpio.gz` 和 `@DIR@/guest/guest.dtb`，由
  `vm_image.py` 在生成的启动脚本中替换 `@DIR@`。
- 本仓库验证使用的 guest 资产可放在 `.cache/guests/arm64/`（已被忽略）：
  Alpine arm64 `vmlinuz-virt` 解压后的 `Image`，以及包含 `/init` 的
  `initramfs.cpio.gz`。

## 8. 验证计划

- **M0（已完成）**：QEMU 从 EL2 进入，串口打印 `[hyp] EL2 boot` 与 DTB 地址。
- **M1（已完成）**：启动 Linux `Image` + initramfs；`osa verify-image` 校验：
  - `[hyp] EL2 boot`
  - `[hyp] stage2 ready`
  - `[hyp] jumping to linux`
  - `Linux version`
  - `[guest] init`
  - `[guest] Linux userspace ok`
  - `[guest] shell ready`
- **M2**：PSCI SYSTEM_OFF/RESET、CPU_OFF、2 vCPU CPU_ON、stage-2 fault 诊断。
- **M3**：多 VM、vGIC、虚拟 UART/timer、`vm-exit.v1`。
- **M4**：virtio-blk/net/console 后端与真实硬件平台移植。

## 9. 已知边界

- 第一版不模拟 MMIO，guest 直接使用 QEMU 物理设备。
- 第一版不支持 `fork`/多客户机调度，不支持热迁移。
- QEMU TCG 性能仅用于功能验证。
- Linux 内核版本/配置以实际 guest 资产为准；initramfs 需包含 `/init`。
- 当前 early console 直接复用 `uart-pl011` 的轮询初始化/输出路径，不启用
  中断；后续多 VM/设备模型阶段会替换为虚拟 console 后端。
- `family.yml` 保留 `abi: vm-exit.v1` 与 `sched: sched.v1` 作为后续 M3
  契约；当前 M1 实际依赖并验证的是 `serial.v1`。

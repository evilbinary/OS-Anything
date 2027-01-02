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
生成并 patch，再由 QEMU loader 加载到固定地址 `0x43F00000`；运行时 boot
组件再按 boot info 调整 `/memory/reg` 并打印 `/chosen`。

## 3. 组件与代码边界

### 3.1 新增组件

1. `components/boot/boot-hypervisor-arm64/`
   - `role: boot`，`entry: elf`，`architectures: [arm64]`，`requires: [serial.v1]`
   - EL2 入口 `_start`：保存 QEMU 传入的 DTB 指针、设置 EL2 栈、清 BSS、
     跳转 `hyp_boot_main()`。
   - `src/boot.c` 与 `include/hyp_boot.h` 定义并填充平台 boot info
     （`ram_base`、Linux 加载/内存范围、DTB/initrd 地址、PL011 基址与时钟），
     通过 `oa_hyp_boot_info_t` 传给 hypervisor 核心；平台常量不再放在
     hypervisor 核心里。
   - boot 阶段初始化 PL011（`serial.v1`）并输出 `[hyp] EL2 boot` 等早期日志；
     `src/fdt.c` 在进入 hypervisor 前修补 guest DTB 的 `/memory/reg` 并打印
     `/chosen` 中的 bootargs/initrd。
   - 自带 `linker.ld`，加载基址 `0x40000000`，尾部预留 EL2 栈与
     `__hypervisor_end` 符号。

2. `components/kernel/hypervisor/`
   - `role: kernel`，`language: c`，`architectures: [arm64]`
   - 按 role 归属 `components/kernel/`；`requires: [serial.v1, exception.el2.v1, psci.v1, mmu.el2.v1]`，
     不内置 UART 驱动、异常向量表、PSCI 协议实现或 stage-2 页表，控制台直接
     复用 `serial.v1` 驱动组件。
   - 架构无关核心 `src/hypervisor.c` + `include/hyp.h`：
     - 定义 `hyp_arch_ops_t` 后端接口（`init`、`prepare_guest`、
       `enter_guest`、`hypercall`、`halt`、`power_off`、`reset`）；
     - 启动编排：调用后端 `init()`、输出 guest 入口并调用 `enter_guest()`；
     - guest 退出策略分发 `hyp_handle_exit()`：HVC/SMC 转 `hypercall`、
       MMIO/WFI/IRQ/FIQ/FATAL 统一日志与停机策略；
     - 通过 `serial.v1` 输出通用日志。
   - AArch64 EL2 后端 `src/arch/arm64/hyp_arch_arm64.c`：
     - 校验 `CurrentEL=2`，初始化 `exception.el2.v1`、`psci.v1`、`mmu.el2.v1`；
     - 配置 `HCR_EL2`（RW/TSC，VM 由 mmu.el2 设置）、`CNTHCTL_EL2`、
       `CPTR_EL2`、`ICC_SRE_EL2` 与 guest EL1 初始状态；
     - 把 `ESR_EL2.EC` 解码成通用 `hyp_exit_t`，交核心 `hyp_handle_exit()`；
     - 校验 Linux Image（`MZ`/`ARMd`），通过 `exception_el2_enter()` 进入 EL1；
     - semihosting 退出/复位与 `wfi` 停机实现。
   - 后续 RISC-V/x86 只需新增对应 `hyp_arch_ops_t` 后端和架构接口组件，
     核心启动/退出策略不变。

3. `components/kernel/exception-el2-arm64/`
   - `role: kernel`，`provides: [exception.el2.v1]`，`architectures: [arm64]`
   - 拥有 `VBAR_EL2` 向量表、EL2 trap frame
     （`x0-x30 + ELR_EL2 + SPSR_EL2 + SP_EL1`，272 字节）和异常分发入口；
   - `exception_el2_init()` 安装向量表，`exception_el2_set_dispatch()`
     注册分发函数，`exception_el2_enter()` 从 EL2 `eret` 进入 EL1；
   - 与 EL1 的 `exception-arm64`（`exception.v1`）分离：EL2 语义、trap frame、
     依赖和符号都不同，不修改现有 EL1 组件。

4. `components/kernel/psci-arm64/`
   - `role: kernel`，`provides: [psci.v1]`，`requires: [serial.v1]`
   - 实现 PSCI 0.2 协议：`VERSION`、`FEATURES`、`AFFINITY_INFO`、
     `CPU_ON`、`CPU_OFF`、`SYSTEM_OFF`、`SYSTEM_RESET`、`MIGRATE_INFO_TYPE`；
   - `psci_init()` 注册电源动作回调，`psci_handle()` 处理函数 ID 并返回
     PSCI 结果；真正的 halt/exit/vCPU 调度策略由 hypervisor 回调实现。

5. `components/kernel/mmu-el2-arm64/`
   - `role: kernel`，`provides: [mmu.el2.v1]`，`architectures: [arm64]`
   - 建立 EL2 stage-2 页表（2 MiB block，identity IPA=PA）：
     - 低 1 GiB Device MMIO；
     - guest RAM 区间映射为 Normal WB inner-shareable；
     - hypervisor 区域不映射，实现 guest 内存隔离；
   - `mmu_el2_init()` 写 `VTCR_EL2`/`VTTBR_EL2`，`mmu_el2_enable()` 置
     `HCR_EL2.VM` 并执行 TLB 失效。

6. `components/drivers/uart-pl011/`
   - `role: driver`，`provides: [serial.v1]`，复用现有 PL011 驱动实现；
   - `compatibility.families` 增加 `hypervisor`，由 profile 与 hypervisor
     组件一起组合，负责 EL2 early console 的 PL011 初始化与字符输出。

### 3.2 新增平台与 profile

- `system/platforms/arm64-virt-hypervisor-qemu/platform.yml`
  - `arch: arm64`，`boot: boot-hypervisor-arm64`，1 GiB 内存，PL011/GICv3/timer。
- `profiles/hypervisor-arm64-qemu/system.yml`
  - `family: hypervisor@0.1`，`target: qemu`，`toolchain: aarch64-none-elf`
  - 组合 `hypervisor`、`exception-el2-arm64`、`psci-arm64`、`mmu-el2-arm64`
    与 `uart-pl011`，`user_backend: none`，无普通 user app。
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
   场景下为 0；`_start` 保存 DTB 指针、设置 EL2 栈、清 BSS 并跳转
   `hyp_boot_main()`。
2. boot 组件构造 `oa_hyp_boot_info_t`（DTB 默认地址 `0x43F00000`、PL011 基址
   `0x09000000` 等），通过 `uart-pl011`（`serial.v1`）初始化 PL011 并输出
   `[hyp] EL2 boot`；修补 guest DTB 的 `/memory/reg` 为 guest 可见范围，并
   打印 `/chosen` 中 bootargs/initrd，然后调用 `hypervisor_main()`。
3. hypervisor 校验 `CurrentEL=2`；通过 `exception.el2.v1` 安装 `VBAR_EL2` 并
   注册陷入分发函数，通过 `psci.v1` 注册电源动作回调。
4. 通过 `mmu.el2.v1` 建立 stage-2 页表（T0SZ=25，39-bit IPA，SL0=1，4 KiB
   granule，2 MiB block 映射，identity IPA=PA）：
   - 低 1 GiB `0x00000000..0x40000000`：Device nGnRnE（UART/GIC 等 MMIO）
   - `0x40000000..0x40200000`：不映射（hypervisor 私有）
   - `0x40200000..0x80000000`：Normal WB inner-shareable guest RAM
   - `mmu_el2_init()` 写 `VTCR_EL2`/`VTTBR_EL2`，`mmu_el2_enable()` 置
     `HCR_EL2.VM` 并执行 TLBI
5. 配置 EL2 寄存器：
   - `HCR_EL2`: `RW=1`, `VM=1`, `TSC=1`, `E2H=0`, `IMO=0`, `FMO=0`
   - `CNTHCTL_EL2`: 允许 EL1 访问物理计数器与 timer
   - `CPTR_EL2`: 放行 FP/SIMD
   - `ICC_SRE_EL2`: 允许 EL1 访问 GICv3 系统寄存器
6. 校验 Linux Image 魔数（`MZ`/`ARMd`）；入口地址为 `0x40200000`
   （Image 头部 `code0/code1` 跳转到 `stext`，与 QEMU 直接启动一致）。
7. 通过 `exception_el2_enter(0x40200000, 0x3c5, dtb)` 设置
   `ELR_EL2`/`SPSR_EL2`/`x0 = guest DTB`，`eret` 进入 Linux。
8. Linux 启动，PL011 输出内核日志，initramfs `/init` 输出 guest 标记。

## 6. EL2 异常与 PSCI

- 向量表与 trap frame 由 `exception-el2-arm64`（`exception.el2.v1`）拥有；
  hypervisor 通过 `exception_el2_set_dispatch()` 注册策略分发函数，按
  异常类别（lower-EL sync/IRQ/FIQ/SError、current-EL、fatal）处理。
- **HVC/SMC**（`EC=0x16/0x17`）：hypervisor 将调用转发给 `psci-arm64`
  （`psci.v1`）处理，第一版支持：
  - `PSCI_VERSION` (0x84000000)
  - `CPU_OFF` (0x84000002)
  - `SYSTEM_OFF` (0x84000008)
  - `SYSTEM_RESET` (0x84000009)
  - `MIGRATE_INFO_TYPE` (0x84000006)
  - `FEATURES` (0x8400000A)
  - `AFFINITY_INFO` (0x84000004)
  - 未支持调用返回 `NOT_SUPPORTED` / `INVALID_PARAMS`。
  - `CPU_OFF`/`SYSTEM_OFF`/`SYSTEM_RESET` 通过 `psci_init()` 注册的回调交由
    hypervisor 执行 halt/exit 策略。
- **Stage-2 fault**（`EC=0x24`）：打印 `ESR_EL2`、`FAR_EL2`、`HPFAR_EL2`
  和 guest PC，停止运行，便于调试。
- **WFI/WFE**：第一版不陷入，允许 guest 执行。
- **IRQ/FIQ**：`HCR_EL2.IMO/FMO=0`，物理中断直通 EL1；多 VM 阶段再启用
  GICv3 virtualization。
- **FP/SIMD**：`CPTR_EL2.TFP=0` 直通。

## 7. 单 CPU 执行模型设计

### 7.1 EL2 常驻 + EL1 vCPU

单个 pCPU 上 EL2 与 EL1 是特权层而不是两个调度线程：EL2 拥有自己的
`SP_EL2` 栈、向量表和 stage-2 页表；guest Linux 在 EL1 原生运行，hypervisor
只在 HVC/SMC、stage-2 fault、WFI/WFE 陷入或路由到 EL2 的中断/定时器时进入。
同一时刻最多一个 vCPU 在 pCPU 上运行；多 vCPU 时由 EL2 时间片切换。

每个 pCPU 使用一份 per-CPU 数据（`TPIDR_EL2` 指向）：

```c
typedef struct hyp_percpu {
    unsigned long el2_stack_top;
    struct hyp_vcpu *current;
    int need_resched;
    unsigned long timeslice_ticks;
    unsigned int ipi_pending;
} hyp_percpu_t;
```

当前 `-smp 1` 只有一个实例；多 pCPU 时每个 CPU 独立 EL2 入口/栈/向量表。

### 7.2 单 VM 直通（当前 M1/M2）

- `HCR_EL2`: `RW=1, VM=1, TSC=1, IMO=0, FMO=0, TWI=0, TWE=0`
- `CNTHCTL_EL2=3`：guest 直接访问物理 counter/timer
- 物理 IRQ 直通 EL1，guest 直接执行 WFI 休眠
- EL2 只在陷入时运行，单 VM 无调度开销

### 7.3 单 pCPU 多 vCPU 时间片（M3）

- 使用 EL2 physical timer（`CNTHP_TVAL_EL2`/`CNTHP_CTL_EL2`，PPI 26）；
- 第一阶段把 PPI 26 配为 GIC Group 0 并设置 `HCR_EL2.FMO=1`（保持
  `IMO=0`）：hypervisor timer 以 FIQ 进入 EL2，guest 的 Group 1 IRQ 仍直通
  EL1；后续多 VM 设备隔离再切换为 `IMO=1` + GICv3 virtualization
  （`ICH_HCR_EL2`/`ICH_LR<n>_EL2`，注入虚拟 IRQ）；
- 多 vCPU 时设置 `HCR_EL2.TWI=1`、`TWE=1`，guest WFI/WFE 陷入 EL2 后让出
  pCPU；单 VM 保持 `TWI=0`；
- `hyp_vcpu_t` 保存 `exception_el2_frame_t`（x0-x30、ELR_EL2、SPSR_EL2、
  SP_EL1）以及 EL1 系统寄存器、FP/SIMD、`VTTBR_EL2`（含 VMID）、每 VM
  `HCR_EL2`，后续增加 vGIC 状态；
- 切换流程：陷入保存 guest frame → 分发/调度选 next → 保存 prev 的 EL1
  系统寄存器与 FP → 写 `VTTBR_EL2` 并 `tlbi vmalls12e1` → 恢复 next 状态 →
  重装 `CNTHP_TVAL_EL2` → 返回 next frame，由异常返回路径 `eret`；
- 只有一个 runnable vCPU 时不武装 `CNTHP`，走直通快路径；
- 调度策略先采用固定时间片 round-robin，后续再考虑优先级与时间虚拟化。

### 7.4 单 pCPU 下 PSCI 语义

| PSCI 调用 | 语义 |
|---|---|
| `PSCI_VERSION` | 返回 0.2 |
| `AFFINITY_INFO` | vCPU0 返回 ON；不存在的 vCPU 返回 INVALID_PARAMS |
| `CPU_OFF` | 当前 vCPU 置 OFF；有其他 runnable 则切走，否则 EL2 停机 |
| `CPU_ON` | 单 vCPU guest DTB 只描述 1 个 CPU，Linux 不调用；目标非 vCPU0 返回 INVALID_PARAMS/NOT_SUPPORTED；M3 多 vCPU 时可作为同一 pCPU 上的可调度实体 |
| `SYSTEM_OFF` | 停止所有 vCPU 并 semihosting 退出 |
| `SYSTEM_RESET` | 重置 vCPU 状态后重新进入；M2 先 semihosting 退出 |
| `MIGRATE_INFO_TYPE` / `FEATURES` | 维持当前最小实现 |

## 8. Guest 资产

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

## 9. 验证计划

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

## 10. 已知边界

- 第一版不模拟 MMIO，guest 直接使用 QEMU 物理设备。
- 第一版不支持 `fork`/多客户机调度，不支持热迁移。
- QEMU TCG 性能仅用于功能验证。
- Linux 内核版本/配置以实际 guest 资产为准；initramfs 需包含 `/init`。
- 当前 early console 直接复用 `uart-pl011`（`serial.v1`）的轮询初始化/输出
  路径，不启用中断；后续多 VM/设备模型阶段会替换为虚拟 console 后端。
- `family.yml` 保留 `abi: vm-exit.v1` 与 `sched: sched.v1` 作为后续 M3
  契约；当前 M1 实际依赖并验证的是 `exception.el2.v1`、`psci.v1`、`mmu.el2.v1`
  与 `serial.v1`。

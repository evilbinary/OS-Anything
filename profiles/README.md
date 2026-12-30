# profiles/

具体系统的定义。一个 profile 只描述“这次要拼一个什么 OS”，不写实现。

```yaml
apiVersion: osa/v0
kind: System
metadata:
  name: learning-os
  version: 0.1.0
family: sim@0.1
target: host
components:
  sched: sched@0.1.0
  paging: paging@0.1.0
services: []
apps: []
policy:
  network: deny
```

规则：

- `family` 决定架构（sim / microkernel / …）。
- `components` 选择 seed 版本；一个接口只能有一个 provider（v0.1）。
- `target` 决定跑在哪：`host` / `qemu` / `metal`。
- `policy` 决定能力边界（网络、文件、屏幕、麦克风）。
- `osa compose` 会检查 family 接口、seed provides、版本、target、ABI。
- `build.user_apps` 只写组件 id，源码从 `components/user/<id>/component.yml` 的 `implementations.default.source` 解析；需要别名时写 `{ id: init, component: sh, embed: true }`。
- `build.user_libs` 由 family 默认（microkernel=`cap + runtime-core + runtime-user + service-core`）；`libuser` 在 `user_apps` 非空时由 harness 自动加入。`crt0`/`linker`/`include` 由所选 `libuser` implementation 的 `user` 元数据推断，profile 不再重复。
- `bindings` 按组件覆盖 family 默认的 binding/delivery；接口 ABI 始终是 `function-call`，例如 `vfs: ipc`。
- `build.kernel_exclude`：firmware-image profile 中列出只参与 EL0 用户态构建的组件 key 或 component id，构建器跳过它们，避免把用户态服务编进 EL1。

当前 profile：

> 命名说明：`arm64-*-qemu` 使用 QEMU 通用 `virt` 机器（`arm64-virt-qemu` 平台），
> 不是 Raspberry Pi 5/BCM2712 硬件；真实 Raspberry Pi 5 使用 metal 平台 `rpi5`
> 与 `profiles/rpi5`。QEMU 也没有上游 `raspi5` 机器模型。

- `basic-os-qemu`：baremetal + aarch64-none-elf，平台 `arm64-virt-qemu`，组件 `kernel` + `cpu` + `uart-pl011` + `pmm` + `mmu-armv8a` + `exception-arm64` + `irq` + `gic-v2` + `timer` + `timer-arm-generic`；QEMU 最小内核闭环
- `learning-os`：sim + native/mainstream，组件 `sched` + `paging`
- `learning-os-rust`：sim + rust，组件 `sched-rust` + `paging-rust`
- `learning-os-qemu`：unikernel + native，组件 `unikernel` + `sched` + `paging` + `runtime-core` + `cap`，`user_apps: [args, echo, vfs-demo, fs-api-demo]`（带 argv），目标 qemu；`fs-api-demo` 用 direct `fs.v1` 复用 `services/vfs`
- `arm64-microkernel-qemu`：microkernel + aarch64-none-elf，平台 `arm64-virt-qemu`，`microkernel` + `syscall-mk` + `sched` + `smp-arm64` + console/clock/init/vfs/worker/service/shell 七个 EL0 任务，QEMU `-smp 2` 下 CPU0 跑 console/clock/init/vfs、service、CPU1 跑 worker/shell，SGI 1 做跨核 reschedule；console 是用户态 PL011 MMIO 驱动并通过 UART IRQ 33 接收输入，`vfs` 通过 IPC 提供 `fs.v1`，shell 支持 help/echo/ticks/cpu/sleep/ps/services/ls/cat/mkdir/write/rm/pwd/cd/spawn/exit；`osa run --system arm64-microkernel-qemu` 会通过串口输入执行命令、动态 spawn hello、停止/重启 vfs 服务、验证只读 cap 拒绝 mkdir，并断言 121 条输出（详见 `profiles/arm64-microkernel-qemu/README.md`）
- `arm64-microkernel-userdrivers-qemu`：在 `arm64-microkernel-qemu` 基础上把 `virtio-blk` 从 VFS 进程拆成独立 EL0 `block` 服务（`system/block` 入口 + `services/block` 核心）；显式 `assembly:` 声明 `blk`/`blocksvc` 进程域与 link，通用 C binding 后端生成 endpoint 8 的 IPC 设备表和 VFS cap grant；VFS 通过 `libuser` IPC backend 的 weak `block.v1` 客户端经 4 KiB 共享页访问块设备，`services restart block` 后通过 service registry 重新申请 endpoint cap 并 attach；其余 console/clock/init/service/shell/cap/SHM/notification 测试保持一致（详见 `profiles/arm64-microkernel-userdrivers-qemu/README.md`）
- `arm64-microkernel-devices-qemu`：在用户态 block 服务基础上部署多块设备：`root` 直连 VFS，`block` 进程（endpoint 8）托管 `data0`/`raw0`（device_id 0/1），`block2` 进程（endpoint 9）托管 `extra0`；VFS 按 `config.mounts` 挂载 `/ext2`(root)、`/mnt`(data0 oafs2)、`/fat`(extra0 fat32)，`blk-test` 同时访问两个 block 进程的设备并验证服务重启后重连，`ext2-meta-test` 验证 ext2 inode uid/mode/chmod/chown 与 uid=1001 非 root 磁盘 DAC/新建 inode 属主，断言 85 条串口输出（详见 `profiles/arm64-microkernel-devices-qemu/README.md`）
- `identity-qemu`：microkernel + aarch64-none-elf，平台 `arm64-virt-qemu`，EL0 `service`/`console`/`vfs`/`identity`/`policy`/`audit`/`login` + 嵌入式 `identity-selftest`；验证 identity/policy/audit 核心与 EL0 IPC 服务、服务 endpoint rights 与 service manager `authorize`（调用者 uid + BASIC/ADMIN）、`/etc/users.json` VFS 持久化与 `/users/<name>` home 创建、EL0 login/session manager（登录/锁屏/解锁/注销/按 uid 清理）、进程 uid/setuid/cap 丢弃、root-only `spawn_user` 非 root 最小 cap 启动、`ps` UID 列，`osa run --system identity-qemu` 断言 28 条串口输出（详见 `profiles/identity-qemu/README.md`）
- `microkernel-musl-qemu`：microkernel + aarch64-none-elf，平台 `arm64-virt-qemu`，在最小 EL0 服务栈（`service`/`console`/`clock`/`vfs`，VFS 使用 `ram-blk` 直连块设备）上由 `musl-posix-init` 拉起嵌入式 `musl-posix-test`；`syscall-mk` 新增 `getpid/gettid/exit_group` 与 per-process 匿名 `mmap/munmap/mprotect/brk`，libuser IPC backend 通过 `mk_*` 封装这些 syscall，并通过 `fs.v1` IPC（新增 `rmdir/dup/dup2/ftruncate/rename`）与本地 fd 元数据支持 `fstat/getdents/dup/dup2/rmdir`，fd0 读取接 console 服务；`musl` 的 stdio/文件/目录/scanf/内存/文件私有 mmap/时间/进程/环境变量/系统信息/进程内 pipe 能力与 monolithic 共用同一套 libuser 适配，验证 scanf、stdio 文件、fd/stat/dup/dup2、ftruncate/truncate/pread/pwrite/rename/access、环境变量、目录、内存、文件 mmap、pipe、时间、进程封装与 `exit/atexit`（21/21 串口断言）
- `stm32f407`：baremetal + arm-none-eabi，平台 `stm32f407`，目标 metal（构建占位）
- `build.users`：profile 可用账号清单生成初始账号种子；构建器计算 16 字符 salt + 1000 次迭代 SHA-256 PIN hash，生成 ext2 中 `<store_dir>/users.seed.json`（0600，无明文 PIN）和按 `auto_login` 账号生成的 `/etc/login.conf`（0600），并自动生成 `<store_dir>`（默认 `/etc`）与 `/users`（持久化用户 home）→ `/ext2...` bind mount；`store_dir` 来自 profile `identity.config.store_dir`。identity 服务首次启动从种子写出运行期 `<store_dir>/users.json`（0600），之后优先读写运行期文件，未配置/空文件时才回退核心默认管理员（供单测/identity-selftest）。
- `xiaoai-lx04`：baremetal + aarch64-none-elf，平台 `xiaoai-lx04-qemu`，小米小爱触屏音箱 LX04 风格系统；组件集与 `arm64-qemu` 基本相同（kernel 用 `kernel-posix`，CPU 用兼容入口 `cpu-arm64`），新增 `components/user/xiaoai` 语音助手 demo，启动计数写入 `/ext2/xiaoai.state`，`osa run --system xiaoai-lx04` 在 QEMU virt 上断言 19 条串口输出（详见 `profiles/xiaoai-lx04/README.md`）
- `moss-550w`：baremetal + aarch64-none-elf，平台 `arm64-virt-qemu`，《流浪地球》550W / MOSS 主题演示案例；`kernel-posix` 启动嵌入式 init `moss-splash`，输出“550W 您的 MOSS 系统正在生成中”等生成进度，QEMU 断言 7 条串口输出（详见 `profiles/moss-550w/README.md`）
- `rk3568-z96a`：baremetal + aarch64-none-elf，平台 `rk3568-z96a`，Sunniwell Z96A RK3568 真机最小 bring-up；`boot-rk3568` + UART2 + GICv3 + timer PPI 27 + eMMC SDHCI，`osa run --system rk3568-z96a` 构建 `firmware.bin`，通过 U-Boot `loady 0x40000000`/`go` 启动，串口打印 tick 和 eMMC 容量（详见 `profiles/rk3568-z96a/README.md`）
- `sc8280xp-microkernel`：microkernel + aarch64-none-elf，平台 `sc8280xp`，Huawei MateBook E Go（gaokun3 / SC8280XP）UEFI 真机 profile；`boot-sc8280xp` 产出 `BOOTAA64.EFI` 并加载 `/kernel.elf`，保留 GOP/内存映射/RSDP，GICv3 + CNTV PPI 27 + PSCI SMC SMP + GENI UART17 TX + EL0 console/display-gop/vfs/shell/xserver/ewokos-nsh 完整桌面；真机 DWC3 xHCI（hc2/hc0/hc1）+ hub + USB HID 键盘/触摸板 + BOT/SCSI USB 读卡器由 `usb` 独占（block.v1 + input IPC），VFS 通过块 IPC 挂载 USB 读卡器上的单 FAT32 分区为 `/fat` 并自动 bind `/apps`、`/etc/desk`、`/usr/system`；Himax HX83121A 触摸屏（SPI6/TLMM/GCC）经 `touch_himax` 接入输入队列；当前可构建，真机未验证（详见 `profiles/sc8280xp-microkernel/README.md`）
- `sc8280xp-microkernel-qemu`：同一 UEFI loader/boot glue 的 QEMU virt + EDK2 验证 profile；`osa build --system sc8280xp-microkernel-qemu` 构建 ext2 根盘（含 ewokos-nsh 桌面资源）与 EDK2 run 脚本，`osa verify-image` 断言 25 条输出（UEFI PE/COFF、ExitBootServices、ELF 加载、GICv3、2 核 PSCI HVC SMP、display.v1/VFS/shell/xserver/ewokos-nsh 完整桌面；input-null 输入桩）
- `esp32-qemu`：baremetal + xtensa-esp32-elf，平台 `esp32-qemu`（Espressif QEMU `-M esp32`，Xtensa LX6 单核，UART0 `0x3ff40000` + IRAM `0x40080000-0x400bffff`），组件 `kernel` + `cpu` + `uart-esp32` + `pmm` + `mmu-nommu` + `exception-xtensa` + `context-xtensa` + `irq` + `intc-esp32` + `timer` + `timer-esp32`；QEMU 最小内核闭环（TIMG0 4 Hz 中断抢占 + A/B/C 轮转调度自测）
- `esp32-c3-qemu`：baremetal + riscv32-esp-elf，平台 `esp32-c3-qemu`（Espressif QEMU `-M esp32c3`，RISC-V 32 RV32IMC + `-icount 3`，UART0 `0x60000000` + IRAM `0x4037c000-0x403dffff`），组件 `kernel` + `cpu` + `uart-esp32` + `pmm` + `mmu-nommu` + `exception-riscv32` + `context-riscv32` + `irq` + `intc-esp32` + `timer` + `timer-esp32`；QEMU 最小内核闭环（TIMG0 4 Hz 中断抢占 + A/B/C 轮转调度自测）
- `thread-qemu`：monolithic + riscv32-esp-elf，平台 `esp32-c3-qemu`，组件 `kernel-pro` + `process-mt` + `syscall-mono` + `futex` + `usercopy` + `thread` + `sched-thread` + `aspace-nommu` + `thread-demo` + `cpu` + `uart-esp32` + `pmm` + `mmu-nommu` + `exception-riscv32` + `context-riscv32` + `irq` + `intc-esp32` + `timer` + `timer-esp32`；`kernel-pro` 启动时初始化 `process-mt`/`futex`/`syscall-mono` 层，demo 直接通过 `thread.v1` 创建线程并验证 `sched-thread.v1` 定时抢占轮转
- `process-mt-qemu`：monolithic + aarch64-none-elf，平台 `raspi3-qemu`（Raspberry Pi 3B / Cortex-A53），组件 `kernel-pro` + `process-mt` + `syscall-mono` + `futex` + `usercopy` + `thread` + `sched-thread` + `aspace-arm64` + `process-mt-demo` + `cpu` + `uart-pl011` + `pmm` + `mmu-armv8a` + `exception-arm64` + `context-arm64` + `irq` + `bcm2836-intc` + `timer` + `timer-bcm2836`；在 `thread.v1` 线程表之上验证 `process-mt.v1` 父子进程、同 TGID 工作线程、阻塞 wait 回收、TLS（TPIDR_EL0）、定时抢占以及 `mono.syscall.v1` 的 write/getpid/gettid/TLS/clone/futex/exit syscall
- `mono-user-qemu`：monolithic + aarch64-none-elf，平台 `raspi3-qemu`（Raspberry Pi 3B / Cortex-A53），组件 `kernel-pro` + `process-mt` + `syscall-mono` + `futex` + `usercopy` + `thread` + `sched-thread` + `aspace-arm64` + `loader-elf` + `mono-user-loader`（内核域启动粘合）+ `mono-user-demo`（嵌入式 EL0 `oa_init_elf`）+ `cpu` + `uart-pl011` + `pmm` + `mmu-armv8a` + `exception-arm64` + `context-arm64` + `irq` + `bcm2836-intc` + `timer` + `timer-bcm2836`；启动时创建独立 TTBR0 地址空间，经 ELF loader 加载用户镜像、代码页设为 RO+X（W^X）、按需分页栈/数据，创建 EL0 主线程，EL0 经 SVC 验证 `getpid/gettid/write`（含 usercopy EFAULT 拒绝）、`set_tls/get_tls`、`clone` 工作线程与 `futex` 同步、`exit/exit_group` 回收
- `mono-posix-qemu`：monolithic + aarch64-none-elf，平台 `raspi3-qemu`（Raspberry Pi 3B / Cortex-A53），在 `mono-user-qemu` 基础上加入 `syscall-mono-posix`（`mono_posix_init` 注册匿名 `OA_SYS_MMAP/MUNMAP/MPROTECT` 与 mmap 区域 `OA_SYS_BRK`，基于 `aspace-arm64` 的按需分页）和 `musl` 用户库，运行嵌入式 `musl-test` EL0 程序；验证 musl `printf`/大块 `malloc`（走 `oa_mmap/oa_munmap`）、直接 `oa_mmap/oa_mprotect/oa_munmap` 以及进程回收
- `mono-musl-qemu`：monolithic + aarch64-none-elf，平台 `raspi3-qemu`（Raspberry Pi 3B / Cortex-A53），运行嵌入式 `musl-posix-test` EL0 程序（POSIX 测试后合并运行 pthread/C11 threads/信号量/TLS 测试套件）；`syscall-mono-posix` 复用共享 `vfs` ramfs 核心并注册文件/fd/symlink/statx syscall（fd0 读串口，fd1/2 写串口，fd>=3 映射 VFS 文件/目录，用户指针经 usercopy），`musl` 直接编译上游 1.2.5 源码（select/epoll/signal/time/stdio/thread/locale/mman/process 等），仅保留 `musl_port.c` syscall 翻译与 `musl_compat.c` 平台 glue；验证 scanf/stdio/fd/目录/malloc/mmap/brk/文件 mmap/共享 mmap/时间/进程/环境变量/pipe/wchar/links/poll/float/信号/fork 以及 pthread create/join/reclaim/detach/mutex/cond/timedwait/timedlock/rwlock/barrier/spin/once/TLS/C11 threads/sem（53/53 串口断言）
- `raspi2-qemu`：baremetal + arm-none-eabi，平台 `raspi2-qemu`（ARMv7-A Cortex-A7，`-M raspi2b`），组件 `kernel` + `cpu` + `uart-pl011` + `pmm` + `mmu-armv7a` + `exception-armv7a` + `irq` + `bcm2836-intc` + `timer` + `timer-bcm2836`；QEMU 最小内核闭环
- `raspi3-qemu`：baremetal + aarch64-none-elf，平台 `raspi3-qemu`（ARMv8-A Cortex-A53，`-M raspi3b`），组件 `kernel` + `cpu` + `uart-pl011` + `pmm` + `mmu-armv8a` + `exception-arm64` + `irq` + `bcm2836-intc` + `timer` + `timer-bcm2836`；QEMU 最小内核闭环
- `riscv-virt-qemu`：baremetal + riscv64-none-elf，平台 `riscv-virt-qemu`（QEMU `virt` RV64GC，OpenSBI + NS16550A UART0 + SBI timer + Sv39 MMU），组件 `kernel` + `cpu` + `uart-ns16550` + `pmm` + `mmu-riscv64` + `exception-riscv64` + `irq` + `intc-riscv-virt` + `timer` + `timer-sbi`；QEMU 最小内核闭环
- `versatilepb-qemu`：baremetal + arm-none-eabi，平台 `versatilepb-qemu`（ARMv5TE ARM926EJ-S，`-M versatilepb`），组件 `kernel` + `cpu` + `uart-pl011` + `pmm` + `mmu-armv5` + `exception-armv5` + `irq` + `vic-pl190` + `timer` + `timer-sp804`；QEMU 最小内核闭环
- `x86-64-qemu`：baremetal + x86-64-none-elf，平台 `x86-64-qemu`（QEMU `q35` x86-64，PVH 直接启动 + COM1 NS16550A + 8259A PIC + PIT 定时器 + 4 级分页 MMU），组件 `kernel` + `cpu` + `uart-ns16550` + `pmm` + `mmu-x86-64` + `exception-x86-64` + `irq` + `intc-i8259` + `timer` + `timer-pit`；QEMU 最小内核闭环
- `x86-qemu`：baremetal + x86-none-elf，平台 `x86-qemu`（QEMU `pc` i440fx x86 32 位，PVH 直接启动 + COM1 NS16550A + 8259A PIC + PIT 定时器 + 4 MiB PSE 分页 MMU），组件 `kernel` + `cpu` + `uart-ns16550` + `pmm` + `mmu-x86` + `exception-x86` + `irq` + `intc-i8259` + `timer` + `timer-pit`；QEMU 最小内核闭环
- `arm64-qemu`：baremetal + aarch64-none-elf，平台 `arm64-virt-qemu`，组件 `kernel-posix + cpu + uart-pl011 + pmm + mmu-armv8a + aspace-arm64 + loader-elf + process + syscall + usercopy + syscall-posix + vfs + oafs + virtio-blk + fat32 + ext2 + sched + timer + smp-arm64 + exception-arm64 + irq + gic-v2 + timer-arm-generic`，已能在 QEMU virt 开 MMU、跑定时器 IRQ 抢占，用 per-process TTBR0 调度 EL0 shell，支持 POSIX open/read/close/write/lseek/mkdir/unlink/rmdir/stat/getdents/chdir/getcwd/wait/mmap/spawn/execve/pipe/fork/exit（可写 ramfs + 可写 OA-FS v2 `/mnt`，per-process 路径 cwd/fd），并通过 virtio-mmio 读写 96 MiB 磁盘，可写 FAT32 挂到 `/fat`（8.3/LFN 创建、目录跨簇），可写 ext2 挂到 `/ext2`（双间接、目录跨块）；用户态程序来自 `components/user/`，构建时把 `/ext2/hello`、`/ext2/sh`、`/ext2/args`、`/ext2/echo`、`/ext2/cat`、`/ext2/forktest`、`/ext2/boot.sh` 写入 ext2

`learning-os-rust` 用来验证“同一个 sched.v1 接口，不同语言实现”。
`stm32f407` 用来验证平台/驱动/固件构建契约，`osa plan` 可完整解析。
`arm64-qemu` 用来验证 ARM64 的 timer IRQ -> process/exception 抢占组合，`osa plan` 可完整解析。

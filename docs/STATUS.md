# 状态与验证（v0.1）

日期：2026-12-10
平台：Windows / Git Bash / MSYS2
工具链：Python 3.11.9、gcc 15.2（mingw64）、GNU Make 4.4.1、ymake 1.0.0、cargo 1.81

> v0.1 已把 `seed.yml` 合并进 `component.yml` 的 `teaching:` 段。
> “seed” 现在是一种角色（可教学组件），不是文件类型。

## 已跑通

| 检查 | 命令 | 结果 |
|---|---|---|
| 环境 | `python -m osa doctor --json` | `ready` |
| 契约 | `osa validate components/core/sched/component.yml` | `valid Component` |
| 组件 | `osa list` / `osa components` / `osa component <id>` | 120 个组件（带描述）；`osa seeds` 5 个可教学（sched / paging + Rust + hello-service 示例） |
| 接口 | `osa interfaces` | 37 个：`aspace.v1` / `block.v1` / `cap.v1` / `console.v1` / `context.v1` / `cpu.v1` / `exception.v1` / `ext2.v1` / `fat32.v1` / `fs.v1` / `hello.v1` / `iface.v1` / `ipc.v1` / `notify.v1` / `irq.v1` / `kernel.v1` / `loader.v1` / `mk.syscall.v1` / `mmu.v1` / `oafs.v1` / `oafs2.v1` / `pmm.v1` / `posix.v1` / `process.v1` / `runtime.v1` / `sched.v1` / `service.v1` / `smp.v1` / `syscall.v1` / `task-factory.v1` / `usercopy.v1` / `vfs.v1` / `vm.paging.v1` / `irq-controller.v1` / `pcie.v1` / `serial.v1` / `timer.v1` |
| 接口校验 | `osa interfaces` | 全部接口 `valid`（含 `abi/` 与 `drivers/`） |
| context 接口 | `osa validate system/shared/abi/context.v1.yml` | valid；arm64 provider 已在 QEMU virt 跑通 |
| timer 接口 | `osa validate system/shared/drivers/timer.v1.yml` | valid；init/start/stop/freq/ticks/handler/tick |
| cpu 接口 | `osa validate system/shared/abi/cpu.v1.yml` | valid；`cpu`（arm64）提供 DAIF/WFI/屏障/计数器，`cpu-arm64` 保留兼容 |
| pmm / mmu | `osa validate system/shared/abi/pmm.v1.yml` | valid；位图页分配 + AArch64 identity mapping 已开启 |
| loader / EL0 | `osa compose profiles/raspi5-qemu/system.yml --build` | ELF 加载到 0x48000000；PT_LOAD/entry 限制在用户代码/数据区；非 ELF 返回 `exec: error -22` |
| process | `osa plan profiles/raspi5-qemu/system.yml` | 两个 EL0 进程，定时器 IRQ 抢占，支持 `exit` |
| serial / syscall | `osa plan profiles/raspi5-qemu/system.yml` | `uart-pl011` 提供 serial.v1；SVC 走 syscall 分发表 |
| aspace / mmap | `osa plan profiles/raspi5-qemu/system.yml` | per-process TTBR0 + 4 KiB 代码/栈/数据/mmap 页 + 页缓存 + 只读文件按需缺页 + 文件映射（私有 COW/MAP_SHARED 写回/msync）+ mprotect + W^X；magic 20481/20482，mmap 40961/40962 |
| posix | `osa plan profiles/raspi5-qemu/system.yml` | `syscall-posix` 实现 open/read/close/write/lseek/mkdir/unlink/rmdir/stat/fstat/getdents/chdir/getcwd/wait/wait_nohang/mmap/munmap/mprotect/msync/kill/sigaction/sigreturn/sigprocmask/dup/dup2/spawn/execve/pipe/fork/exit/pid/ticks/poweroff/ps |
| vfs | `osa plan profiles/raspi5-qemu/system.yml` | 可写 ramfs 树 + per-process 路径 cwd/fd：`/hello.txt`、`/motd`、`/tmp`；O_CREAT/O_TRUNC/O_APPEND/O_EXCL、lseek、stat、readdir、rmdir |
| oafs | `sh out/raspi5-qemu/0.1.0/qemu/image/run-qemu.sh` | VFS 快照持久化到 `disk.img`；`/persist.bin` 计数跨启动递增 |
| oafs2 | `sh out/raspi5-qemu/0.1.0/qemu/image/run-qemu.sh` | 可写 OA-FS v2 挂载 `/mnt`；文件写入/读回/unlink、mkdir/rmdir、`/mnt/persist.bin` 跨启动递增 |
| fat32 | `sh out/raspi5-qemu/0.1.0/qemu/image/run-qemu.sh` | 可写 FAT32 挂载 `/fat`；8.3/LFN 创建与读取、目录跨簇增长、创建/写入/unlink/mkdir/rmdir、`/fat/PERSIST.BIN` 跨启动递增 |
| fat32 lfn | boot script | `/fat/Long Created Name.txt` 创建/读回 `fat lfn writable`；长目录名 mkdir/rmdir |
| fat32 dir growth | boot script | `/fat/MANY` 40 个长文件名跨簇；`dir entries 40`、`dir done 0` |
| ext2 | `sh out/raspi5-qemu/0.1.0/qemu/image/run-qemu.sh` | 可写 ext2 挂载 `/ext2`；direct/单级/双间接块、目录跨块增长、创建/写入/unlink/mkdir/rmdir、`/ext2/PERSIST.BIN` 跨启动递增 |
| ext2 dir growth | boot script | `/ext2/MANY` 104 个长文件名跨目录块；`dir entries 104`、`dir done 0` |
| ext2 double indirect | boot script | 5 MiB `/ext2/HUGE.BIN` 在 4 MiB 偏移读 `bcdef0123456789a`，写 `double-write` 后恢复；size `5243003` |
| shell / exec | `osa run --system raspi5-qemu` | PID 1 启动 `sh`，读 `/ext2/boot.sh`；`spawn` 从 ext2 加载 `/ext2/hello`（带 argv/envp），`wait` 回收 PID，脚本结束后进入 `oa>` |
| argv / envp | boot script `args one two` | `argc 3`、`argv[1] one`、`argv[2] two`、`env PATH=/ext2` |
| pipe | boot script `echo pipe works \| cat` | 84/84 断言；2 段 `pipe works`、3 段 `multi stage`、阶段重定向 `stage file` 均通过；空/满时阻塞进程 |
| redirect | boot script `args redir > /ext2/args.out` + `cat < /ext2/args.out` | 外部命令 `<`/`>` 文件重定向通过；`argv[1] redir` |
| fork | boot script `forktest` | COW fork：`fork cpu 0`、`fork parent value 1`、`fork child value 2`、`fork data child 2 bss 7`、`fork data parent 1 bss 0`、`fork mmap2 child/parent 1214255104`、`fork cwd /`、`fork mmap 8738/4369`、`fork deep stack ok`、`fork code kill -1`、`fork mmap multi 1214259200 unmap 0`、`fork mmap reuse 1214259200`、`fork munmap kill -1`、`fork kill 0 code -9`、`fork orphan 6 ok`、`fork self-kill -9`、`fork sigpipe -13`、`fork sig seen`、`fork sig 0 code 0 act 0`、`fork sigpipe handled 13 -32`、`fork sigpipe2 0`、`fork sig blocked 0`、`fork sig unblocked 10`、`fork eintr -4 10`、`fork eintr exit 0 kill 0`、`fork blocked kill 0 -15`、`fork stop 0 cont 0 code 0`、`fork mprotect kill -1`、`fork mprotect rw 13107`、`fork filemap filemap-data`、`fork filemap rw F f`、`fork sharedmap S`、`fork msync M`、`fork fstat 0 1 10`、`fork bigmap ABC`、`fork dup 4 dup-data`、`fork dup2 dup2-ok`、`fork stress 8 ok`；代码只读（W^X），栈/数据/mmap 均为 4 KiB 页级 COW，四类区域均按需分页 |
| jobs / fg | boot script `sleep 4 &` + `jobs` + `stop 1` + `bg 1` + `fg 1` | `[1] started` / `[1] running` / `[1] stopped` / `[1] done` |
| jobs / fg | boot script `sleep 4 &` + `jobs` + `fg 1` | `[1] started` / `[1] running 2` / `[1] done`；`wait_nohang` 非阻塞回收 |
| SMP 用户调度 | boot script `sleep 4 &` + `fg 1` | `[oa] smp user cpu1`、`sleep cpu 1`；后台作业 pin 到 CPU1，CPU1 timer 调度并回收 |
| execve | interactive `exec /ext2/args` | 替换当前 shell 镜像，`argc 1`，退出后 `all processes exited` |
| interactive shell | 串口输入 | `help/ls/pwd/exit` 已通过 QEMU stdin 验证；`/ext2/interactive` 可跳过 boot script |
| repeat spawn | interactive `hello` x2 | 3 次 spawn（boot + 2 interactive）均返回 42，PID/aspace 可回收 |
| user files | `build.user_files` / `build.ext2_files` | 构建时把 `hello`、`sh`、`args`、`echo`、`cat`、`forktest`、`boot.sh` 写入 ext2，并生成 5 MiB `HUGE.BIN` 测试双间接块 |
| user components | `components/user/` / `components/system/` | user 全部有 component.yml；system 为 console/clock/init/service/vfs |
| block / virtio-blk | `sh out/raspi5-qemu/0.1.0/qemu/image/run-qemu.sh` | virtio-mmio modern block，196608 扇区；多次运行 `block counter` 持续递增，写盘持久化 |
| usercopy / fault | `osa plan profiles/raspi5-qemu/system.yml` | 用户指针范围校验；已验证 PID 1 写坏指针只打印 `[pid 1] fault`（当前 demo 改为 init/worker） |
| exception 接口 | `osa validate system/shared/abi/exception.v1.yml` | valid；AArch64 向量表/trap frame 已在 QEMU virt 跑通 |
| trap frame 寄存器 | `sh out/raspi5-qemu/0.1.0/qemu/image/run-qemu.sh` | 修复 `RESTORE_FRAME` 用 x1 写 SPSR 导致用户 x1 被覆盖；syscall 返回保留 x1-x30 |
| irq 接口 | `osa validate system/shared/abi/irq.v1.yml` + `system/shared/drivers/irq-controller.v1.yml` | valid；irq.v1 在 abi，控制器协议在 drivers |
| timer 核心 | `gcc timer.c timer_test.c && timer_test.exe` | `ticks=3 calls=3 freq=100 reinit=50` |
| 初始化 | `osa init sched --toolchain native` | 生成项目 + `.osa/` |
| 构建（yymake） | `osa build` | `build/None/None/None/sched.exe` |
| 基线验证 | `osa verify` | **1/4**，exit 5 |
| 改轮转后验证 | `osa verify` | **4/4**，exit 0 |
| paging 基线 | `osa init paging` + `osa verify` | **3/4**，exit 5（hot-cold 失败） |
| paging LRU | 改 `src/vm.c` 为 `solutions/lru.c` + `osa verify` | **4/4**，exit 0 |
| sched-rust 基线 | `osa init sched-rust --toolchain rust` + `osa verify` | **1/4**，exit 5 |
| sched-rust 轮转 | 改 `src/sched.rs` 为 `solutions/round_robin.rs` | **4/4**，exit 0 |
| paging-rust 基线 | `osa init paging-rust --toolchain rust` + `osa verify` | **3/4**，exit 5 |
| paging-rust LRU | 改 `src/vm.rs` 为 `solutions/lru.rs` | **4/4**，exit 0 |
| 构建（make） | `osa init ... --toolchain mainstream` + `osa build` | `build/sched.exe` |
| 基线验证（make） | `osa verify` | **1/4**，exit 5 |
| 关联查看 | `osa plan profiles/learning-os-qemu/system.yml` | target/family/toolchain/build/platform/interfaces/components/drivers 全部打印，`out/` 不生成 |
| 组装 | `osa compose profiles/learning-os/system.yml` | plan（含接口）+ `system.lock.yml` |
| sim 构建（native） | `osa compose ... --build` | `sim/sched/sched.exe` + `sim/paging/paging.exe`，built 2 |
| sim 构建（make） | `osa compose ... --toolchain mainstream --build` | 同上 |
| 系统运行 | `osa run-system out/learning-os/0.1.0/host/sim` | sched + paging 都 ok |
| 系统验证（C） | `osa verify-system out/learning-os/0.1.0/host/sim` | 2/2 组件，8/8 suites |
| 系统验证（Rust） | `osa verify-system out/learning-os-rust/0.1.0/host/sim` | 2/2 组件，8/8 suites |
| 一键系统 | `osa run --system learning-os` | compose --build + verify：2/2 组件，8/8 suites |
| 一键镜像 | `osa run --system raspi5-qemu` | compose --build + QEMU：84/84 串口断言 |
| SMP boot / IPI / timer / lock | QEMU `-smp 2` | `smp-arm64` 提供 `smp.v1`：CPU1 PSCI 启动 + MMU、独立栈、GIC CPU 接口、SGI/IPI、独立 CNTP/PPI 30 定时器、spinlock 互斥计数、per-CPU `current`/`aspace`/`cpu_id`/`getcpu`、SVC/IRQ/缺页递归 BKL、affinity 后台作业在 CPU1 运行；普通进程默认 CPU0 |
| 进程调度组件 | kernel-posix / microkernel | `sched.v1` 新增 `sched_pick_pid`：内核提供当前 CPU 可运行 PID 列表，组件按 CPU 独立轮转；timer/IPI/exit/yield 统一走该策略；`sched-pid-unit` 覆盖 per-CPU 轮转、稀疏 PID 和空列表 |
| B′ binding 生成 | `python -m osa.bindings ... --check` | 同一份 wire 注解生成 server dispatch、string/bytes 编解码器和完整 client；`fs.ipc` 生成 `fs_ipc_dispatch/wire/client.generated.h`，`block.ipc` 生成 `block_ipc_dispatch/wire/client.generated.h`（新增 `cap` 参数映射到 `msg->cap`，数据仍走 SHM 页）；`policy:` 驱动路径归一化与分块传输，`fs.c` 保留 cwd/transport，`block.c` 保留 SHM/attach/重连；`rpc`/`wasm`、Rust 语言/toolchain 预留；host test 防漂移 |
| fs.v1 direct | `osa run --system learning-os-qemu` | libuser direct 的 `fs.c` 把 `fs_*` 映射到 `services/vfs`（owner=1）；`vfs-demo` 的 `oa_*` 和 `fs-api-demo` 的 `fs_*` 共用同一 ramfs，不再维护 toy vfs |
| 全仓库回归 | `osa run --all` | 196/196 契约，9/9 host/qemu 系统；metal 目标跳过 |
| 宿主单元测试 | `osa test` | 9/9：paging 帧回收、sched PID 轮转、cap token/CNode 表、notify 对象、libuser core、libuser IPC fs、service-core、hello-service、harness unit |
| 组件 ABI 验证 | `osa verify-component pmm` | `pmm.v1/abi` 5/5 + 镜像 84/84 |
| 组件教学验证 | `osa verify-component sched` | `sched.v1/abi` + teaching 4/4 suites |
| 镜像验证 | `osa verify-image out/raspi5-qemu/0.1.0/qemu/image` | 84/84 串口断言，日志 `verify-image.log` |
| C/Rust 对比 | `osa compare ... --component sched --workload bursty` | 所有指标 delta 0 |
| baseline 构建 | `osa compose learning-os --build --implementation baseline` | `sim-baseline/`，built 2 |
| baseline vs default | `osa compare .../sim-baseline .../sim --component sched --workload bursty` | `max_wait 32 -> 7` |
| baseline 验证 | `osa verify-system .../sim-baseline` | 0/2 组件，4/8 suites（预期） |
| Tutor | `osa tutor .../sim --baseline .../sim-baseline` | 自动选 bursty/hot-cold，生成 trade-off 问题 |
| 单入口 launcher（C） | `sim.exe list` / `sim.exe sched ...` | sched/paging 可分发 |
| 单入口 launcher（Rust） | `sim.exe list` / `sim.exe paging ...` | sched-rust/paging-rust 可分发 |
| 单入口 launcher（baseline） | `sim-baseline/sim.exe sched ...` | 运行 baseline FIFO |
| family adapter | `compose --build` 按 `family.build.kind` 分发 | `sim-bundle` ok；`boot-image` unikernel；`firmware-image` 支持 baremetal 与 microkernel |
| boot components | `osa validate components/boot/*/component.yml` | boot-uefi / multiboot / uboot / opensbi / stm32 / arm64-virt 全部 valid |
| basic-os QEMU | `osa run --system basic-os-qemu` | 通用 `kernel` + PL011/PMM/MMU/GICv2/timer 最小闭环，7 条断言 |
| microkernel plan | `osa plan profiles/raspi5-microkernel/system.yml` | `microkernel` + `syscall-mk` + `sched` + `cap` + `iface` + `runtime-core` + `runtime-kernel` + 独立 `ipc` + 内核/驱动组件，family build=`firmware-image`，binding=ipc/delivery=service |
| microkernel build | `osa compose profiles/raspi5-microkernel/system.yml --build` | ARM64 `firmware.elf`，嵌入 console/clock/init/vfs/worker/service/hello/leak/rofs/shm/shm-peer/shell 等 EL0 ELF，built 30 |
| microkernel userdrivers build | `osa compose profiles/raspi5-microkernel-userdrivers/system.yml --build` | ARM64 `firmware.elf`，额外嵌入 EL0 `block` 设备进程（`system/block` 入口 + `services/block` 核心 + 由 `devices:` 注入的 `drivers/virtio-blk`）；VFS 链接统一 block client/core，按生成设备表经 IPC + 4 KiB SHM 访问 `block.v1`；profile 通过 `build.kernel_exclude` 跳过 EL1 用户态组件编译，built 25 |
| microkernel devices | `osa compose profiles/raspi5-microkernel-devices/system.yml --build` | 多设备 profile：`devices:` 描述 root direct→vfs、data0/raw0→`block` 进程、extra0→`block2` 进程；生成 `oa_device_config.generated.h`、per-app glue、kernel device app 表；`block.mounts` 按设备名挂载 ext2/fat32/oafs2 |
| microkernel QEMU | `osa run --system raspi5-microkernel` | 121/121 断言；QEMU `-smp 2`，console/clock/init/vfs/service 在 CPU0、worker/shell 在 CPU1；SGI 1 做跨核 reschedule IPI；console 通过用户态 PL011 MMIO 驱动并经 UART IRQ 33 接收输入；`vfs` 通过 IPC 提供 `fs.v1`，EL0 使用 `runtime-user`，内核使用 `runtime-kernel`；`paging` 通过 `vm.paging.v1` 给用户页分配帧（owner 区分地址空间，clean 页 LRU 回收，dirty 页保留）；shell 支持 `services check/stop/start/restart`，停止 vfs 后注销并递归撤销所有消费者的 cap token（派生 token 一起失效），重启后重新注册；统一内核 `cap.v1` 表采用每进程 CNode/slot（31 slot）与全局节点表，支持基础 cap、派生、GRANT/REVOKE 权限、slot 委托、父级递归撤销和对象级撤销，IPC/IRQ/SHM/notify 共用；console 通过 `mk_irq_attach(MK_IRQ_ROLE_UART, ...)` 按角色 attach，板级实际 IRQ 由内核 `mk_syscall_set_irq(role, irq)` 登记，支持 `mk_irq_revoke`；SHM cap 支持多页 create/grant/map/unmap/revoke/destroy，revoke/destroy/进程退出会解除远端映射；notification cap 支持 create/grant/signal/wait/try_wait/revoke/destroy、多等待者和 WAKE_ONE/WAKE_ALL 唤醒模式；endpoint 支持 4 槽消息队列；IPC 消息支持 `cap` 字段携带/委托 cap token，`cap_inspect`/`cap_transfer` 支持检查与传递，`captest` 验证 notification cap 传递、使用和父 token 撤销级联；`shm-peer` 跨地址空间写两页共享内存并通过 notification 唤醒父进程、连续发送两条异步 `ipc_send` 消息给 console；aspace 使用 8-bit ASID 并记录每个 ASID 运行过的 CPU 集合，页表变更只向目标 CPU 发 SGI 2 IPI 执行本地 `tlbi aside1`，本 CPU 本地失效，不再全局广播；`spawn` 从 `/bin` 读取 ELF 动态加载；VFS 清理退出客户端的 fd，fs stub 在 EPIPE/EINVAL 后自动重连并重新申请 cap；VFS 按 cap rights 强制 read/write/meta 权限；输入 help/echo/ticks/cpu/ps/services/ls/cat/mkdir/write/rm/pwd/cd/spawn hello 及 lifecycle/rights/cap-tree 自动验证 |
| microkernel userdrivers | `osa run --system raspi5-microkernel-userdrivers` | 135/135 断言；VFS 不映射 virtio MMIO，统一 `block.v1` client/core 按 profile `devices:` 打开 `root` IPC 设备，经 harness 分配的 endpoint（8）+ `device_id` + 4 KiB SHM 访问独立 EL0 `block` 设备进程；`services/block` 核心独占 virtio-blk MMIO 并使用生成的 driver ops 表；`services restart block` 后 VFS 通过 service registry 重新申请 endpoint cap 并重新 attach；`/after.txt` 仍可读、`/after-block.txt` 可写；VFS 停止/重启后 `/persist-mk.txt` 仍保留（`before-stopoa>` 校验真实 cat 输出）；VFS/OAFS/FAT32/ext2 mount 均绑定 `block_dev_t *` handle；`sys_task_info` 输出扩到 1024 字节以支持更多服务进程 |
| microkernel devices | `osa run --system raspi5-microkernel-devices` | 27/27 断言；root direct 驱动内嵌 VFS（ext2 挂 /ext2、fat32 挂 /fat）；data0（oafs2 挂 /mnt）和 raw0 由同一 `block` 进程经 `device_id` 0/1 管理；extra0 由 `block2` 进程管理（endpoint 9）；`blk-test` 通过 `block.v1` 打开 raw0（4096 扇区）和 extra0（6144 扇区）完成写/读/flush，随后 VFS 再次读取 `/mnt/hello.txt` 验证同一 block 服务多客户端各自独立 SHM 页；验证 direct + IPC 混合、单进程多设备、多进程与 VFS 多设备挂载 |
| unikernel plan | `osa compose profiles/learning-os-qemu/system.yml` | plan ok：sched + paging + runtime-core + iface，target qemu |
| unikernel build | 同上 `--build` | UEFI `BOOTX64.EFI`，built 9（libuser + runtime-core + iface + args + echo + vfs-demo + fs-api-demo） |
| unikernel QEMU | `osa run --system learning-os-qemu` | sched + paging metrics、runtime mem 初始化 + args/echo/vfs-demo/fs-api-demo 四个 user app（带 argv）从串口输出；fs-api-demo 走 direct `fs.v1` 复用 services/vfs |
| runtime component | `osa validate components/runtime/runtime-c/component.yml` | valid，`role: runtime` |
| libc standard | `osa validate system/shared/libs/libc/libc.v1.yml` | valid Library：`mem*`/`str*` ABI、约束和 `runtime-c` provider |
| family matrix | `osa validate system/families/*/family.yml` | 11 个 family 全部 valid |
| component catalog | `osa validate components/*/*/component.yml` | 120 个组件全部 valid |
| 契约元数据 | `osa validate ...` | 120 component + 37 interface + 1 library + 11 family + 9 platform + 6 toolchain + 12 profile 均有 description/summary + author + license=Apache-2.0 |
| component categories | `osa components --json` | kernel 19 / boot 8 / runtime 12 / core 4 / services 30 / drivers 22 / user 19 / system 6 |
| category path | `osa compose profiles/learning-os-qemu/system.yml` | plan source=`components/core/sched`，构建/QEMU 通过 |
| platform catalog | `osa validate system/platforms/*/platform.yml` | 7 个平台全部 valid |
| raspi5-qemu plan | `osa plan profiles/raspi5-qemu/system.yml` | baremetal / aarch64-none-elf / cpu+serial+pmm+mmu+aspace+loader+process+syscall+posix+vfs+oafs+oafs2+fat32+ext2+block+sched+timer+exception+irq+gic+timerh；run=virt,gic-version=2 + virtio-mmio blk |
| raspi5-qemu compose | `osa compose profiles/raspi5-qemu/system.yml` | plan + lock 成功，cpu/serial/pmm/mmu/aspace/loader/process/syscall/posix/vfs/oafs/oafs2/fat32/ext2/block/exception/irq/irq-controller/sched/timer 都有 provider |
| raspi5-qemu build | `osa compose profiles/raspi5-qemu/system.yml --build` | clang + rust-lld 生成 `firmware.elf` 和 96 MiB `disk.img`，built 22 |
| raspi5-qemu run | `sh out/raspi5-qemu/0.1.0/qemu/image/run-qemu.sh` | `block counter`/`persist`/`mnt persist`/`fat persist`/`ext2 persist` 递增；`/mnt`、`/fat`、`/ext2` 均可写；cwd/相对路径可用 |
| STM32 plan | `osa plan profiles/stm32f407/system.yml` | target metal / baremetal / boot-stm32 / usart-stm32 + gpio-stm32 |
| STM32 build | `osa compose profiles/stm32f407/system.yml --build` | 明确报 `firmware-image` 未实现，exit 3 |
| qemu platform | `osa compose profiles/learning-os-qemu/system.yml` | platform=qemu-q35，drivers=virtio-blk/net/gpu/input |
| Rust 系统构建 | `osa compose profiles/learning-os-rust/system.yml --build` | built 2：`sched-rust` + `paging-rust` |
| Rust 系统运行 | `osa run-system out/learning-os-rust/0.1.0/host/sim` | sched + paging 都 ok |
| 不兼容拒绝 | `osa compose ... --toolchain rust` | `OA_CONFLICT`，exit 7 |

基线 FIFO 的失败点是 `latency`、`fairness`、`mixed`；改成轮转后四项全过。
这说明“能跑但不对 → 改 → 通过”的教学闭环真的成立。

## 复现

```bash
export PYTHONPATH=harness
python -m osa doctor --json

python -m osa init sched --dir /tmp/my-sched --toolchain native --json
cd /tmp/my-sched
python -m osa build --json
python -m osa verify --json        # 1/4
# 改 src/sched.c 为轮转
python -m osa build --json
python -m osa verify --json        # 4/4
python -m osa diff --json
python -m osa explain --json
```

---

## 起步（v0.1）

已实现并验证：

- **6 个 toolchain**：`native`、`mainstream`、`rust`、`arm-none-eabi`、`aarch64-none-elf`、`riscv64-none-elf`（后三个构建待实现）
- **3 个核心 family**：`sim`（stable）、`unikernel`（experimental）、`microkernel`（experimental）
- **7 个 planned family**：`monolithic`、`exokernel`、`rtos`、`multikernel`、`hypervisor`、`wasm`、`distributed`；`baremetal` 已能构建 QEMU/metal 镜像
- **4 个领域组件**：`sched`（C）、`sched-rust`（Rust）、`paging`（C）、`paging-rust`（Rust）
- **kernel 版本**：`kernel`（最小 bring-up）、`kernel-posix`（QEMU POSIX/shell）、`unikernel`（sched+paging metrics）、`microkernel`（EL0 任务/地址空间/抢占）都实现同一 `kernel.v1`；family 模板不再写内核主体
- **可替换 IPC**：`ipc` 组件独立提供 `ipc.v1`（call/recv/reply、端点能力、阻塞/唤醒）；`microkernel` 只依赖接口和转发 syscall，后续可以换 IPC 实现
- **7 个 boot 组件**：`boot-uefi`、`boot-multiboot`、`boot-uboot`、`boot-opensbi`、`boot-stm32`、`boot-arm64-virt`、`boot-rk3568`（`role: boot`）
- **runtime-c**：freestanding C runtime（`role: runtime`），实现 `system/shared/libs/libc/libc.v1.yml` 的 `mem*`/`str*` 标准
- **context providers**：`context-arm64`（experimental，QEMU virt 已验证）、`context-x86` / `context-riscv64` / `context-armv7m`（planned）
- **cpu**：`components/kernel/cpu` 按 `platform.arch` 提供 DAIF/WFI/屏障/计数器（当前 arm64）；`cpu-arm64` 作为旧 profile 的兼容入口保留
- **timer / IRQ**：`timer` tick 核心、`exception-arm64` 异常入口、`irq` 分发、`gic-v2` 控制器、`timer-arm-generic` PPI 30
- **37 个接口**：`aspace.v1`、`block.v1`、`cap.v1`、`console.v1`、`context.v1`、`cpu.v1`、`exception.v1`、`ext2.v1`、`fat32.v1`、`fs.v1`、`hello.v1`、`iface.v1`、`ipc.v1`、`notify.v1`、`irq.v1`、`kernel.v1`、`loader.v1`、`mk.syscall.v1`、`mmu.v1`、`oafs.v1`、`oafs2.v1`、`pmm.v1`、`posix.v1`、`process.v1`、`runtime.v1`、`sched.v1`、`service.v1`、`smp.v1`、`syscall.v1`、`task-factory.v1`、`usercopy.v1`、`vfs.v1`、`vm.paging.v1`、`irq-controller.v1`、`pcie.v1`、`serial.v1`、`timer.v1`（YAML 定义）
- **pmm / mmu / loader**：PMM 按 `oa_mem_map_t` 动态管理 RAM（内核/DTB 为 reserved，metadata 自动放入空闲页）+ AArch64 identity mapping + ELF 加载；`paging` 提供 `vm.paging.v1`：host/sim 用 FIFO/LRU 教学实现，microkernel 用同一组件的 LRU 帧池（owner 区分地址空间）；帧耗尽时只回收 clean 页，dirty 页保留，受害者通过 `vm_take_evicted` 交给 `aspace_unmap_page` 解映射
- **EL0 / SVC / process**：shell ELF 加载到 0x48000000；用户 `.data/.bss` 加载到 0x48500000 数据块；`process.v1` 使用动态进程表（PMM 页分配，数量只受内存限制），有 per-PID 内核栈和独立地址空间，定时器 IRQ 抢占，支持 `spawn`/`execve`/`fork`/`wait`/`exit`/`mmap`/`kill`（含 self-kill、SIGPIPE、用户 handler/sigreturn、SIGSTOP/SIGCONT）和孤儿自动回收；`spawn` 从 ext2 读取 ELF 并传递 `argc/argv/envp`，`fork` 使用 COW，四类用户区域按需分页
- **serial / syscall**：`uart-pl011` 提供 `serial.v1` 输入/输出；`syscall` 组件提供 SVC 分发表
- **shell / exec**：`components/user/sh` 作为 PID 1 启动，执行 `/ext2/boot.sh`，可按名字从 `/ext2` 加载程序并传参；支持 `cmd1 | cmd2` 管道、`cmd &` 后台作业、`jobs`/`fg`/`stop`/`bg`、`<`/`>`/`2>` 重定向；`/ext2/interactive` 存在时进入交互 `oa>` shell
- **user components**：`components/runtime/libuser` 提供用户态 C 库 core、`backend/ipc` / `backend/syscall` / `backend/direct` 和 `crt0.S`/`user.ld`；`sh`、`args`、`fs-demo`、`echo`、`cat`、`forktest`、`sleep`、`xiaoai` 是用户态 app 组件；`runtime-user` + `service` / `console` / `clock` / `init` / `worker` / `hello` / `shell` 是 IPC 用户态服务、客户端和交互 shell；`service-core` 是 service 注册表链接的运行时库
- **microkernel（ARM64 QEMU）**：`microkernel` 只保留 EL0 任务、地址空间和定时抢占，IPC 由独立 `ipc` 组件提供；console/clock/init/vfs/worker/service/shell 是独立用户态任务，通过 `ipc.v1` 的 call/recv/reply 组合；QEMU `-smp 2` 下 CPU0 跑 console/clock/init/vfs/service，CPU1 跑 worker/shell，SGI 1 负责跨核 reschedule，跨核 IPC 由递归 BKL 串行化；`vfs` 通过 IPC 提供 `fs.v1` 的 open/read/write/stat/readdir/mkdir/unlink/chdir；shell 提供 `help/echo/ticks/cpu/sleep/ps/services/ls/cat/mkdir/write/rm/pwd/cd/spawn/exit`，`osa run --system raspi5-microkernel` 断言 121 条串口输出；`raspi5-microkernel-userdrivers` 变体把 virtio-blk 拆成独立 EL0 `block` 设备进程，VFS 通过统一 `block.v1` client/core + profile `devices:` 生成的设备表经动态 endpoint + `device_id` + 4 KiB SHM 访问块设备，并验证 block 服务重启后重新 attach，断言 135 条串口输出；`raspi5-microkernel-devices` 进一步验证 direct+IPC 混合、单 block 进程多设备（data0/raw0）与多 block 进程（block/block2）以及 `block.mounts` 多设备挂载，断言 27 条串口输出
- **xiaoai-lx04**：小爱触屏音箱 LX04 风格系统；`osa run --system xiaoai-lx04` 在 QEMU virt 上跑语音助手 demo，启动计数写入 `/ext2/xiaoai.state`，断言 19 条串口输出
- **SMP（kernel-posix / microkernel）**：QEMU virt `-smp 2`，`smp-arm64` 提供 `smp.v1`：CPU0 通过 PSCI HVC 启动 CPU1，CPU1 使用独立 16 KiB 栈、独立 MMU、GIC CPU 接口和 CNTP/PPI 30 定时器；SVC/IRQ/缺页入口使用 `smp_lock` 递归 BKL，per-CPU 维护 current/aspace。kernel-posix 用 affinity 调度后台作业；microkernel 让 console/clock/init 留在 CPU0、worker/shell 运行在 CPU1，跨核 IPC、`spawn` 和任务退出均验证通过
- **aspace / posix / vfs / oafs**：`aspace-arm64` 已实现 per-process TTBR0 + 按需加载的 4 KiB 代码页 + W^X + 按需分页的 4 KiB 栈/数据/mmap 页 + mmap VA 保留/复用/mprotect/文件映射（只读按需缺页/私有 COW/SHARED 写回/msync）+ 页级 COW；用户 `.data/.bss` 位于数据块；`syscall-posix` 已实现 `open/read/close/write/lseek/mkdir/unlink/rmdir/stat/fstat/getdents/chdir/getcwd/wait/wait_nohang/mmap/munmap/mprotect/msync/kill/sigaction/sigreturn/sigprocmask/dup/dup2/getpid/spawn/execve/pipe/fork/exit/pid/ticks/poweroff/ps`；`vfs` 是可写 ramfs 树（per-process 路径 cwd/fd、目录、相对路径、O_CREAT/O_TRUNC/O_APPEND、seek/stat/fstat/readdir/rmdir、跨进程 `vfs_dup`、32 页文件页缓存）；`oafs` 把 VFS 快照持久化到 `disk.img`，可写 OA-FS v2 挂到 `/mnt`，可写 FAT32 挂到 `/fat`，可写 ext2 挂到 `/ext2`；`usercopy` 校验用户指针，EL0 fault 只杀当前进程
- **DTS/DTB 入口**：`osa dts <file> --json` 提取 model / compatible / chosen / aliases / memory / cpus / devices；`--check-platform` 对照现有 `platform.yml`，`--emit-platform --base` 生成/刷新平台（写盘前按 platform schema 校验）
- **RK3568 真机 bring-up**：`osa run --system rk3568-z96a` 构建 `firmware.bin`（`boot-rk3568` + UART2 + GICv3 + timer PPI 27 + eMMC SDHCI），通过 U-Boot `loady 0x40000000` + `go` 启动；尚未做真机串口验证
- **1 条链路**：`init → build → verify → status → hint → diff → explain`
- **compose**：校验 + plan + lock；`--build` 按 `family.build.kind` 产出 sim bundle、UEFI boot image 或 ARM64 firmware image

## 已知限制

- `compose --build` 产出的是 **sim bundle** + `sim.exe` 单入口 dispatcher，还不是单地址空间链接。
- `family.build.kind=boot-image` 已支持 unikernel（UEFI combined）；monolithic 还没实现。
- `microkernel` 已在 ARM64 QEMU virt 跑通最小闭环：`microkernel`（任务/地址空间/抢占）+ 独立 `ipc` 组件 + `syscall-mk` service + EL0 console/clock/init/vfs/worker/service/shell。console 已改为用户态 PL011 MMIO 驱动（内核映射 0x48600000），UART IRQ 33 通过 event 通知 console；`vfs` 通过 IPC 提供 `fs.v1` 的内存 ramfs，支持目录和文件读写；shell 的 `spawn hello` 仍从嵌入式 ELF 通过 `task-factory.v1` 动态创建任务，还不是从文件系统加载。SMP 已支持 CPU0/CPU1 分工和 SGI 1 reschedule IPI。统一内核 `cap.v1` 表已支持 endpoint/IRQ/SHM 能力、派生和递归撤销；console 通过 IRQ cap attach UART IRQ；SHM cap 支持多页授权映射、撤销/退出清理和异步 IPC 通知；aspace 使用 8-bit ASID，并按目标 CPU IPI 做 ASID 级 TLB shootdown。已实现 notification 对象、4 槽 endpoint 消息队列、每进程 CNode/slot、GRANT/REVOKE 权限、IPC 消息 cap 传递与 inspect；VFS 通过用户态 virtio-blk + OAFS 快照持久化，已加入停止/重启 VFS 后读取持久化文件的回归；`ipc.v1`/`mk.syscall.v1` 已可替换实现。B′ 的 binding 元数据已进入契约，generic stub/adapter 生成还没实现，当前只为 `vfs` 手写了 `fs.v1` 的 IPC binding。
- 7 个 planned family（monolithic/exokernel/rtos/multikernel/hypervisor/wasm/distributed）只有契约；`vm-image`/`wasm-bundle`/`cluster-bundle` 还是占位。
- `firmware-image` 已实现 ARM64 QEMU virt；STM32 仍然只有契约，`arm-none-eabi-gcc` 未安装。
- `timer.v1` 核心已在 host 和 ARM64 QEMU 上验证；ARM generic timer 的 PPI 30 中断已接通，PIT / RISC-V timer 还没实现。
- `raspi5-qemu` 跑在 QEMU `virt,gic-version=2` 上；QEMU 没有 raspi5 机器模型，真实 Pi 5 还没验证。
- 中断路径目前只支持 GICv2；GICv3 / PLIC / APIC 还没实现。
- SMP 阶段 3c-3：CPU1 启用 MMU 后参与用户进程调度；新增 per-CPU aspace current、进程运行 CPU 标记、`process_set_affinity`/`posix_setaffinity`。默认进程只在 CPU0，shell 后台作业（`cmd &`）pin 到 CPU1，CPU1 timer 从 `process_next_runnable` 选 pinned 进程并完成用户态执行、退出和 idle 回收；`sleep 4 &` 在 CPU1 上输出 `sleep cpu 1`。
- microkernel SMP：CPU0 运行 console/clock/init，CPU1 运行 worker/shell；`ipc` 增加 idle/wake hook，阻塞任务所在 CPU 没有可运行任务时进入 WFI，IPC 唤醒通过 SGI 1 reschedule IPI 立即投递；跨核 IPC 由递归 BKL 串行化；TLB shootdown/远端 halt IPI 还没实现。
- `cpu.v1` 目前由 `cpu`（arm64）和兼容入口 `cpu-arm64` 提供；riscv64/x86_64/arm 实现还是 planned。
- `mmu-arm64` 负责内核 identity mapping 和 MMU 使能；用户地址空间由 `aspace-arm64` 的 per-process TTBR0 管理。
- `pmm` 现在接收 boot/kernel 归一化的 `oa_mem_map_t`：DTB/UEFI/默认配置由 boot 负责，PMM 不解析 DTB/ACPI；内核镜像和 DTB 作为 `OA_MEM_RESERVED` 区域加入 map，PMM 自动选择空闲页放 bitmap/refcount。
- EL0 启动 PID 1 shell；`spawn` 可动态创建子进程，每个进程有独立 TTBR0、代码块、用户栈、数据块和 4K mmap 区，共用最小 POSIX syscall 表；用户 `.data/.bss` 链接到 0x48500000 的数据块。
- `process` 改为动态进程表：描述符和内核栈从 PMM 页分配并回收，没有固定进程数上限；`process_exit` / `process_wait` 已实现，父进程阻塞等待时子进程退出即回收 PID。VFS/posix 的 per-PID 状态也改为按 PID 哈希分配，不再使用固定的 8 进程表。
- `loader-elf` 只处理 PT_LOAD，校验 segment/entry 必须落在用户代码/数据区，没有动态链接和重定位。
- `aspace-arm64` 已支持 per-process TTBR0、按需加载的 4 KiB 代码页、加载后 W^X、按需分页的 4 KiB 栈/数据页、页级 COW；代码区最后一页保留为 sigreturn trampoline；进程退出并切换后回收 aspace 和所有页。
- `posix_fork` 已实现页级 COW；代码共享只读，栈/数据和 mmap 页都在写 fault 时按 4 KiB 复制；只读文件映射页在 fork 后共享只读。
- `posix_wait` 已支持阻塞等待和 exit code 回收；父进程退出时子进程标记为孤儿，孤儿退出后自动回收槽位。
- `posix_kill` 支持 runnable/blocked/stopped 进程、self-kill、默认终止和用户 handler；SIGSTOP/SIGCONT 实现 stop/continue；阻塞进程收到未屏蔽的 handler 信号时返回 `-4`（EINTR）。还没有排队信号、`SA_RESTART` 和终端 Ctrl-Z 作业控制。
- `dup` 的文件 fd 共享 inode 但 offset 独立；`dup2` 跨类型目标仅支持 0–2 的 per-process 重定向。
- `sh` 已支持 `help/echo/pwd/cd/ls/cat/stat/mkdir/rm/rmdir/touch/run/exec/pid/ps/poweroff/jobs/fg/stop/bg/exit`、`cmd1 | cmd2`（外部命令）、`cmd &` 后台作业、`<`/`>`/`2>` 重定向和管道阶段级重定向；没有通配符。
- 管道是 512B 环形缓冲，空/满时阻塞进程并在对端操作后唤醒；无读端写入触发 SIGPIPE，有 handler 时投递并返回 EPIPE，否则终止写端。
- `components/runtime/` 已收纳 `libuser`（core + backend/ipc/syscall/direct）；`components/user/` 收纳 `sh`、`args`、`fs-demo`、`echo`、`cat`、`forktest`、`sleep`；`components/system/` 收纳 console/clock/init/service/vfs；`libuser` 提供 `crt0.S`/`user.ld`。
- `vfs` 是可写内存 ramfs（24 个节点、单文件 1 KiB），支持目录/per-process 路径 cwd+fd/O_CREAT/O_TRUNC/O_APPEND/O_EXCL/lseek/stat/readdir/rmdir；`oafs` 把整棵 VFS 树快照持久化到磁盘；`oafs2`、`fat32`、`ext2` 都是可写磁盘文件系统，分别挂到 `/mnt`、`/fat`、`/ext2`。
- `ext2` 支持 direct/单级/双间接块和目录跨块增长（最多 12 个直接目录块）；还没有 triple indirect、部分截断和稀疏文件优化。
- `fat32` 支持 8.3/LFN 创建和目录跨簇；LFN 当前按 ASCII 编码，非 ASCII 字符会显示为 `?`。
- `usercopy` 只校验 0x48000000–0x48800000 的固定用户区；还没有 per-page 权限校验；代码/栈/数据/mmap 均由缺页按需分配。
- `context-arm64` 已实现协作式切换；`raspi5-qemu` 的抢占式切换走 `exception.v1` 的 trap frame，不经过 `context.v1`。
- `context-x86` / `context-riscv64` / `context-armv7m` 还是 planned。
- 接口已用 YAML 定义，但还没有生成 C 头文件 / Rust trait。
- `rust` toolchain 已跑通 `sched-rust` 与 `paging-rust`；目前只支持 `host`。`paging-rust` 额外导出 `vm.paging.v1` 的 C ABI（`staticlib`/`rlib`），`cargo test` 覆盖 clean 页回收、dirty 保护和帧释放。
- 没有网络、MCP server。
- `qemu` target 已跑通 x86_64 UEFI unikernel 和 ARM64 baremetal；`metal` 还没有真实构建/烧录验证。
- Windows 下需要 MSYS2 的 gcc/make；`osa doctor` 会自动发现常见路径。

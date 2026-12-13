# raspi5-microkernel

在 `raspi5-qemu` 平台上运行的最小 ARM64 微内核。它和 `raspi5-qemu` 共用平台、UART、GICv2、timer 和 QEMU virt 启动链，但 family 是 `microkernel`，控制台/时钟/init/shell 都在 EL0。QEMU 以 `-smp 2` 启动：console/clock/init 在 CPU0，worker/shell pin 在 CPU1，跨核 IPC 通过共享端点完成。

## 跑起来

```bash
osa run --system raspi5-microkernel
```

交互式进入 shell：

```bash
osa run --system raspi5-microkernel --interactive
```

或直接运行生成的脚本：

```bash
sh out/raspi5-microkernel/0.1.0/qemu/image/run-qemu.sh
```

shell 支持：

```text
help
echo <text>
ticks
cpu
sleep <ms>
ps
spawn hello
exit
```

`osa run --system raspi5-microkernel` 会自动向串口输入
`help / echo shell input ok / ticks / cpu / ps / spawn hello`，并断言对应的
shell 输出和动态创建任务的输出。

产物：

```text
out/raspi5-microkernel/0.1.0/qemu/image/firmware.elf
out/raspi5-microkernel/0.1.0/qemu/image/firmware.bin
out/raspi5-microkernel/0.1.0/qemu/image/run-qemu.sh
```

预期串口：

```text
[oa] microkernel: boot
[oa] microkernel: task console pid=1
[oa] microkernel: task clock pid=2
[oa] microkernel: task init pid=3
[oa] microkernel: task worker pid=4
[oa] microkernel: task shell pid=5
[oa] mk smp mmu ok
[oa] mk smp gic ok
[oa] mk smp cpu1 ready
[oa] mk smp cpu1 id 1
[oa] mk smp ipi ok
[oa] microkernel: ipc ready, entering user mode
[oa] mk smp user cpu1
[console] microkernel console online
[clock] microkernel clock online
[init] microkernel service manager
[init] console ipc online
[worker] microkernel client online
[worker] client exiting
[oa] task exit pid=4 code=0
[init] clock ticks 1
[init] clock sleep ok
[init] ipc call/reply ok
[init] starting shell
[oa] task exit pid=3 code=0
[shell] microkernel shell
[shell] commands: help, echo, ticks, cpu, sleep, ps, spawn, exit
[shell] echo: microkernel shell
[shell] ticks: 16
[shell] ps:
pid=1 name=console state=blocked
pid=2 name=clock state=blocked
pid=5 name=shell state=runnable
[shell] ready
oa>
```

交互输入 `cpu` 会输出 `[shell] cpu: 1`，说明 shell 运行在 CPU1。

## 结构

```text
microkernel (EL1, CPU0 + CPU1)
  ├─ 任务/地址空间：process + aspace-arm64 + loader-elf
  ├─ 定时抢占：timer + timer-arm-generic + gic-v2（CPU0/CPU1 各自 PPI 30）
  ├─ 调度：sched.v1 的 sched_pick_pid（per-CPU PID 轮转）
  ├─ 同步：recursive BKL 串行化 SVC/IRQ/IPC/进程表
  ├─ IPI：SGI 1 跨核 reschedule；IPC wake 立即触发目标 CPU
  ├─ IPC：独立的 ipc 组件（ipc.v1）
  └─ 启动 5 个 EL0 任务
       ├─ console  端点 1，拥有 UART MMIO 页（0x48600000 -> 0x09000000），CPU0
       ├─ clock    端点 2，拥有 clock_get 能力，CPU0
       ├─ init     持有 console/clock/shell 能力，发起 IPC，CPU0
       ├─ worker   持有 console 能力，独立客户端，CPU1
       └─ shell    端点 3，持有 console/clock 能力，交互式命令行，CPU1
```

内核只保留：

- EL0 任务与内核栈、trap frame
- per-CPU `current` / aspace current 和进程运行 CPU 标记
- CPU1 PSCI 启动、独立栈、MMU、GIC CPU 接口和 CNTP timer
- timer IRQ 抢占和 round-robin 切换；SVC/IRQ 入口用递归 BKL；PID 轮转由 `sched` 组件决定
- 启动时把 5 个嵌入式 ELF 加载进独立地址空间

`ipc` 是独立组件：

- 提供 `ipc.v1`：`ipc_call` / `ipc_recv` / `ipc_reply`
- 负责端点表、端点能力位、消息拷贝、阻塞/唤醒
- 依赖 `process.v1`、`aspace.v1`、`syscall.v1`、`usercopy.v1`
- `microkernel` 只依赖 `ipc.v1`；`syscall-mk` 是同级 service，负责微内核 syscall ABI/handler
- `syscall-mk` 通过 `task-factory.v1` 调用内核特权 spawn，不直接持有镜像表

用户态提供：

- `mkuser`：IPC call/recv/reply、console RPC、clock RPC、yield/exit
- `mk-console`：直接读写映射到 0x48600000 的 PL011 MMIO，通过 IPC 提供 console write/read
- `mk-clock`：提供 tick 查询和 sleep
- `mk-init`：服务编排 demo，最后通过 IPC 启动 shell
- `mk-worker`：独立客户端任务
- `mk-shell`：交互 shell，支持 `help/echo/ticks/cpu/sleep/ps/spawn/exit`；输入通过 console IPC 读取；`cpu` 在 CPU1 上输出 `1`

## 能力边界

v0.1 是 bring-up 版本，能力表是内核启动时写死的 bootstrap 策略：

| 任务 | 能力 | CPU |
|---|---|---|
| console | UART MMIO 页、console 端点 | CPU0 |
| clock | clock_get、clock 端点、console 端点（用于启动日志） | CPU0 |
| init | console + clock + shell 端点 | CPU0 |
| worker | console 端点 | CPU1 |
| shell | console + clock + shell 端点 | CPU1 |

还没有实现的能力：

- 用户态 IRQ：console 通过固定的 UART IRQ 33 接收 event 通知，还没有通用 IRQ 能力分配
- 能力派生/撤销、共享内存、异步 notification
- 多端点队列、优先级继承
- TLB shootdown / 远端 halt IPI；当前只实现 reschedule IPI
- 用户态 ELF 动态加载（当前只 spawn 嵌入式镜像）

这些是后续 microkernel 阶段，不阻塞当前“内核 + 用户态服务 + IPC + 双核”的闭环。

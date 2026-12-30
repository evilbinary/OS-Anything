# arm64-microkernel-qemu

在 `arm64-virt-qemu` 平台上运行的最小 ARM64 微内核。它和 `arm64-qemu` 共用平台、UART、GICv2、timer 和 QEMU virt 启动链，但 family 是 `microkernel`，控制台/时钟/init/vfs/shell 都在 EL0。QEMU 以 `-smp 2` 启动：console/clock/init/vfs 在 CPU0，worker/shell pin 在 CPU1，跨核 IPC 通过共享端点完成。

> 用户态驱动变体见 `profiles/arm64-microkernel-userdrivers-qemu/`：VFS 不再内嵌 virtio-blk，而是通过 `libuser` IPC backend 的 weak `block.v1` 客户端访问独立 EL0 `block` 服务（核心在 `services/block`，进程入口在 `system/block`）。

## 跑起来

```bash
osa run --system arm64-microkernel-qemu
```

交互式进入 shell：

```bash
osa run --system arm64-microkernel-qemu --interactive
```

或直接运行生成的脚本：

```bash
sh out/arm64-microkernel-qemu/0.1.0/qemu/image/run-qemu.sh
```

shell 支持：

```text
help
echo <text>
ticks
cpu
sleep <ms>
ps
services [list|check <name>|stop <name>|start <name>|restart <name>]
ls [path]
cat <path>
mkdir <path>
write <path> <text>
rm <path>
pwd
cd <path>
spawn <name|path>
exit
```

`osa run --system arm64-microkernel-qemu` 会自动向串口输入
`help / echo shell input ok / ticks / cpu / ps / services / ls / / cat /hello.txt /
mkdir /tmp/oa-test / write /tmp/oa-test/note.txt hi-vfs / cat /tmp/oa-test/note.txt / cd /etc / pwd /
cat version / cd / / spawn hello / services stop vfs / services check vfs /
services start vfs / sleep 200 / services check vfs / write /after.txt ok / cat /after.txt /
spawn rofs`，并断言对应的 shell 输出、VFS 读写结果、
服务停止/重启结果和动态创建任务的输出。`spawn hello` 会解析为 `/bin/hello`，从 VFS 读取 ELF 后通过 `task-factory.v1` 动态创建任务，不再依赖内核内嵌镜像白名单。VFS 服务使用用户态 virtio-blk + OAFS 快照持久化，停止/重启 VFS 后仍可读取已写文件；VFS 服务会清理已退出客户端的 fd；`fs` stub 在 `EPIPE`/`EINVAL` 后自动重新 lookup 并绑定，因此 `services restart vfs` 后 shell 仍可继续读写文件。`spawn rofs` 申请只读 VFS cap 后尝试 `mkdir`，服务端按 `msg.rights` 返回拒绝，验证 capability rights 不只是元数据。

产物：

```text
out/arm64-microkernel-qemu/0.1.0/qemu/image/firmware.elf
out/arm64-microkernel-qemu/0.1.0/qemu/image/firmware.bin
out/arm64-microkernel-qemu/0.1.0/qemu/image/run-qemu.sh
```

预期串口：

```text
[oa] microkernel: boot
[oa] microkernel: task console pid=1
[oa] microkernel: task clock pid=2
[oa] microkernel: task init pid=3
[oa] microkernel: task vfs pid=4
[oa] microkernel: task worker pid=5
[oa] microkernel: task service pid=6
[oa] microkernel: task shell pid=7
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
[oa] task exit pid=5 code=0
[init] clock ticks 1
[vfs] microkernel vfs online
[init] clock sleep ok
[init] ipc call/reply ok
[init] starting shell
[oa] task exit pid=3 code=0
[shell] services online
[shell] microkernel shell
[shell] commands: help, echo, ticks, cpu, sleep, ps, services, ls, cat, mkdir, write, rm, pwd, cd, spawn, exit
[shell] echo: microkernel shell
[shell] ticks: 16
[shell] ps:
PID  PPID NAME      STATE     CPU LEVEL MEM     EXIT
7    0    shell     runnable  1   user  308K    0
5    0    vfs       blocked   0   user  280K    0
4    0    clock     blocked   0   user  44K     0
3    0    console   blocked   0   user  48K     0
2    0    service   blocked   0   user  48K     0
[shell] ready
oa> services
[shell] services:
console v1
clock v1
vfs v1
oa> ls /
[shell] ls /:
  readme.txt
  hello.txt
  etc/
oa> cat /hello.txt
hello from microkernel vfs
oa> mkdir /tmp/oa-test
[shell] mkdir /tmp/oa-test
oa> write /tmp/oa-test/note.txt hi-vfs
[shell] wrote 6 bytes
oa> cat /tmp/oa-test/note.txt
hi-vfs
oa> cd /etc
[shell] cwd: /etc
oa> pwd
[shell] cwd: /etc
oa> cat version
OS-Anything microkernel vfs 0.1
oa> cd /
[shell] cwd: /
oa> services stop vfs
[shell] stop vfs ok
oa> services check vfs
[shell] vfs missing
oa> services start vfs
[oa] microkernel: task vfs pid=
[shell] start vfs pid=
oa> sleep 200
[shell] sleep 200 ms
[shell] sleep ok
oa> services check vfs
[shell] vfs running v1
oa> write /after.txt ok
[shell] wrote 2 bytes
oa> spawn rofs
[shell] spawn /bin/rofs pid=
[rofs] mkdir denied
oa>
```

交互输入 `cpu` 会输出 `[shell] cpu: 1`，说明 shell 运行在 CPU1。

## 结构

```text
microkernel (EL1, CPU0 + CPU1)
  ├─ 任务/地址空间：process + aspace-arm64 + loader-elf
  ├─ 定时抢占：timer + timer-arm-generic + gic-v2（CPU0/CPU1 各自 PPI 30）
  ├─ 调度：sched.v1 的 sched_pick_pid（per-CPU PID 轮转）
  ├─ runtime：runtime-kernel 提供 pmm/spinlock/timer/serial/process/halt cap
  ├─ 同步：recursive BKL 串行化 SVC/IRQ/IPC/进程表
  ├─ IPI：SGI 1 跨核 reschedule；IPC wake 立即触发目标 CPU
  ├─ IPC：独立的 ipc 组件（ipc.v1）
  ├─ 文件服务：vfs 在 EL0 通过 fs.v1 的 IPC binding 提供内存 ramfs
  └─ 启动 7 个 EL0 任务
       ├─ console  端点 1，拥有 UART MMIO 页（0x48600000 -> 0x09000000），CPU0
       ├─ clock    端点 2，拥有 clock_get 能力，CPU0
       ├─ init     持有 console/clock/shell 能力，发起 IPC，CPU0
       ├─ vfs   端点 4，持有 console 能力，提供 fs.v1，CPU0
       ├─ worker   持有 console 能力，独立客户端，CPU1
       ├─ service  端点 5，服务注册表，CPU0
       └─ shell    端点 3，通过 service 查找 console/clock/vfs，交互式命令行，CPU1
```

内核只保留：

- EL0 任务与内核栈、trap frame
- per-CPU `current` / aspace current 和进程运行 CPU 标记
- CPU1 PSCI 启动、独立栈、MMU、GIC CPU 接口和 CNTP timer
- timer IRQ 抢占和 round-robin 切换；SVC/IRQ 入口用递归 BKL；PID 轮转由 `sched` 组件决定
- 启动时把 console/clock/init/vfs/worker/service/shell 7 个嵌入式 ELF 加载进独立地址空间

`ipc` 是独立组件：

- 提供 `ipc.v1`：`ipc_call` / `ipc_recv` / `ipc_reply`
- 负责端点表、端点能力位、消息拷贝、阻塞/唤醒
- 依赖 `process.v1`、`aspace.v1`、`syscall.v1`、`usercopy.v1`
- `microkernel` 只依赖 `ipc.v1`；`syscall-mk` 是同级 service，负责微内核 syscall ABI/handler
- `syscall-mk` 通过 `task-factory.v1` 调用内核特权 spawn，不直接持有镜像表

运行在 EL0 的服务与客户端：

- `runtime-user`：IPC/syscall、console/clock/fs/service client stub、arena mem、sync、fatal
- `runtime-user`：EL0 runtime iface：arena mem、sync、clock time、console log、fatal；`vfs` 用 mem iface 分配节点、用 log iface 输出启动日志
- `console`：直接读写映射到 0x48600000 的 PL011 MMIO，通过 IPC 提供 console write/read
- `clock`：提供 tick 查询和 sleep
- `init`：服务编排 demo，最后通过 IPC 启动 shell
- `vfs`：位于 `components/services/`，当前以 EL0 服务运行，通过 IPC 提供 `fs.v1` 的 open/read/write/seek/stat/readdir/mkdir/unlink
- `service`：通用服务注册表，提供 `service.v1`；console/clock/vfs 注册版本化服务，shell 通过 lookup 获取 endpoint cap；支持 `services stop/start/restart`，provider 退出会回收 endpoint 并撤销 grants
- `worker`：独立客户端任务
- `shell`：交互 shell，支持 `help/echo/ticks/cpu/sleep/ps/services/ls/cat/mkdir/write/rm/pwd/cd/spawn/exit`；输入通过 console IPC 读取；`cpu` 在 CPU1 上输出 `1`

## 能力边界

v0.1 是 bring-up 版本，能力表是内核启动时写死的 bootstrap 策略：

| 任务 | 能力 | CPU |
|---|---|---|
| console | UART MMIO 页、console 端点 | CPU0 |
| clock | clock_get、clock 端点、console 端点（用于启动日志） | CPU0 |
| init | console + clock + shell 端点 | CPU0 |
| vfs | console + clock + vfs + service 端点 | CPU0 |
| worker | console 端点 | CPU1 |
| service | service + console 端点 | CPU0 |
| shell | shell + service 端点；console/clock/vfs 由 lookup 授予 | CPU1 |

还没有实现的能力：

- 用户态 IRQ：console 通过固定的 UART IRQ 33 接收 event 通知，还没有通用 IRQ 能力分配
- cap token 已支持派生和递归撤销；共享内存、异步 notification 还未实现
- 多端点队列、优先级继承
- TLB shootdown / 远端 halt IPI；当前只实现 reschedule IPI
- VFS 目前是内存 ramfs，没有块设备、持久化和用户态 block 驱动
- 用户态 ELF 动态加载（当前只 spawn 嵌入式镜像，还不从 fs.v1 读取 ELF）

这些是后续 microkernel 阶段，不阻塞当前“内核 + 用户态服务 + IPC + 双核”的闭环。

## 文件系统独立应用示例

`profiles/arm64-microkernel-qemu/system.yml` 使用 `build.embed_all_users: false`：

- 启动所需服务在 assembly `apps` 里显式标注 `embed: true`：`console`、`clock`、`init`、`vfs`、`worker`、`service`、`shell`、`captest`、`shm-peer`
- `hello`、`leak`、`rofs`、`shm` 不嵌入内核，只通过 `build.user_files` 安装到 ext2 文件系统 `/bin`
- shell 的 `hello` / `spawn hello` / `spawn leak` / `spawn rofs` / `spawn shm` 从 VFS 读取 ELF，经 `mk_exec_image` 动态启动

因此 `oa_kernel_apps.generated.h` 中这些 app 的 `elf/size` 为 `0`，内核镜像不再包含它们的副本。

## QEMU 音频验证

该 profile 还接入 EL0 音频栈：`snd0`（`virtio-snd`）与 `audiosvc`（`services/audio`）
编译进 `sound` 服务进程，`snd0` 以 endpoint 21 暴露 `audio.v1`；QEMU 启动参数追加：

```text
-audiodev wav,id=aud0,path=qemu-sound.wav
-device virtio-sound-device,audiodev=aud0
```

`verify.input` 在 shell 启动 `sound` 后执行：

```text
services check sound
spawn sound-test
sleep 4000
spawn mp3-player
sleep 6000
spawn png-test
sleep 500
spawn thirdparty-test
sleep 1000
spawn thirdparty-gfx-test
sleep 1000
```

预期串口出现 `[vsnd] virtio-snd ready 48000Hz S16_LE stereo`、
`[sound-test] ok ... submitted=24 completed=24`、
`[mp3-player] ok ... submitted=94 completed=94`；随后 `spawn png-test` 验证
libpng 1.6.37 的 EL0 内存 PNG 编解码并输出 `[png-test] ok`，`spawn thirdparty-test`
验证 cJSON/LZ4/Lua/libffi/pixman/libuuid/cmocka/libjpeg/libwebp/libxml2，
`spawn thirdparty-gfx-test` 验证 FreeType/Cairo（均输出各自 `ok` 行）；`mp3-player` 播放内置约 3 秒
440 Hz 测试音，QEMU `wav` 输出写到镜像目录下 `qemu-sound.wav`（直接终止 QEMU 时
WAV 头可能尚未回填，自动化断言以串口日志为准）。`sound` 进程由默认启动表在 boot
时自动启动，不需要在 shell 再 `spawn sound`。

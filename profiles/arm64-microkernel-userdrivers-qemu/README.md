# arm64-microkernel-userdrivers-qemu

在 `arm64-virt-qemu` 平台上运行的用户态驱动变体：内核和 `arm64-microkernel-qemu`
相同，但 `virtio-blk` 从 VFS 进程里拆出来，变成独立的 EL0 `block` 服务。

## 和 arm64-microkernel-qemu 的区别

```text
arm64-microkernel-qemu
  VFS ELF
    ├─ system/vfs
    ├─ services/vfs / oafs / fat32 / ext2
    └─ virtio-blk.c          # 驱动和文件系统同进程

arm64-microkernel-userdrivers-qemu
  VFS ELF
    ├─ system/vfs
    ├─ services/vfs / oafs / fat32 / ext2
    └─ runtime/libuser/backend/ipc/src/block.c   # block.v1 IPC 客户端（weak）
          │ binding_plan/codegen_c 生成 endpoint 8 / device_id 0
          ▼
  block ELF
    ├─ system/block          # EL0 进程入口：按生成 endpoint recv/reply
    ├─ services/block        # attach/read/write/flush 服务核心（block-service.v1）
    └─ drivers/virtio-blk    # 独占 virtio MMIO 0x48600000
```

目录职责：

```text
components/runtime/libuser/backend/ipc/  # block.v1 客户端 stub（block.c + block_ipc.h）
components/services/block/               # block 服务核心（block-service.v1，无 main）
components/system/block/                 # EL0 进程入口 main.c
```

`libuser` 的 IPC 后端会被链接进所有 EL0 程序，因此 `block.c` 的 5 个
`block_*` 函数是 **weak**，供直接链接 driver 的 profile 覆盖；本 profile
的 VFS 没有 direct block 设备，使用 libuser 的 IPC 客户端。

VFS 仍然只有一份源码；`block.v1` 的函数 ABI 不变，替换的是 provider。
profile 用显式 `assembly:` 描述进程域和 link：

```yaml
assembly:
  instances:
    blk:       # virtio-blk@0.1.0，domain: block，提供 block.v1
    blocksvc:  # services/block@0.1.0，domain: block，提供 block-service.v1
  apps:
    block: { component: system/block, embed: true }
  links:
    - { from: vfs, requires: block.v1, to: blk }
    - { from: block, requires: block-service.v1, to: blocksvc }
```

`vfs` 到 `blk` 是跨进程 link，自动派生为 IPC binding；`block` 到
`blocksvc` 同域，为 direct binding。通用 C binding 后端从 AssemblyPlan
生成每进程设备表、服务设备表，并为 VFS 授予 endpoint 8 的 cap。只属于
EL0 的组件放在 process domain，不再需要 `build.kernel_exclude`；
内核通过嵌入的 ELF 镜像启动 `vfs` 和 `block` 进程。

## 跑起来

```bash
osa run --system arm64-microkernel-userdrivers-qemu
```

交互式进入 shell：

```bash
osa run --system arm64-microkernel-userdrivers-qemu --interactive
```

## 验证内容

profile 会在同一个 QEMU 启动里验证：

1. `block` 服务启动并报告 virtio 容量。
2. `services` 里同时出现 `block v1` 和 `vfs v1`。
3. VFS 通过 libuser 的 `block.v1` IPC 客户端读写 OAFS 快照，`/persist-mk.txt`
   跨 VFS 停止/重启仍然存在，且期望字符串使用 `before-stopoa>` 确保匹配的是
   `cat` 的真实输出。
4. `services restart block` 后，VFS 通过 service registry 重新申请
   endpoint cap 并重新 attach 共享页，`/after.txt` 仍可读，新文件
   `/after-block.txt` 可写。
5. 原有 shell、cap、SHM、notification、动态 spawn 测试继续通过。

## 进程结构

```text
microkernel (EL1)
  ├─ console   端点 1，UART MMIO + IRQ
  ├─ clock     端点 2
  ├─ init      服务编排
  ├─ block     端点 8，virtio-blk MMIO 0x48600000
  ├─ vfs       端点 4，fs.v1 + block.v1 IPC client
  ├─ worker    客户端
  ├─ service   端点 5，服务注册表
  └─ shell     端点 3
```

## 关键实现

- `components/runtime/libuser/backend/ipc/src/block.c` 保持
  `block_init/block_capacity/block_read/block_write/block_flush` 函数签名，
  实现为 weak 符号；VFS/OAFS/FAT32/ext2 不需要改。
- block IPC 的 wire/client/dispatch 由 `system/shared/bindings/block.ipc.yml`
  生成：`block_ipc_wire.generated.h`、`block_ipc_client.generated.h`、
  `block_ipc_dispatch.generated.h`；服务端用生成的 opcode dispatch，
  `block.c` 只保留 SHM、attach 和重连等有状态逻辑。
- 客户端通过 `mk_shm_create()` 创建 4 KiB 页，`msg.cap` 把 SHM cap
  传给 `block` 服务；服务用 `mk_cap_inspect()` 取得对象 id 后
  `mk_shm_map()` 到自己的地址空间。
- 每次最多传 8 个 512 字节扇区，参数走 IPC words，数据走共享页。
- 内核按生成的 app grants 把 endpoint 8 的 cap 授权给 VFS；`block`
  服务重启后旧 cap 被撤销，客户端回退到 `service` 注册表申请新的 endpoint cap。
- VFS 重启时，旧 VFS 的 SHM cap 会随进程退出被回收；新 VFS 的 cap
  可能复用同一个 CNode slot。`services/block` attach 时只 revoke
  “旧 token 且不等于本次 `msg.cap`” 的 cap，避免误撤销刚安装的新 cap。
- `block` 服务只持有 virtio MMIO，VFS 不再映射设备页。

## 产物

```text
out/arm64-microkernel-userdrivers-qemu/0.1.0/qemu/image/firmware.elf
out/arm64-microkernel-userdrivers-qemu/0.1.0/qemu/image/firmware.bin
out/arm64-microkernel-userdrivers-qemu/0.1.0/qemu/image/run-qemu.sh
```

## 预期串口片段

```text
[oa] microkernel: task block pid=
[block] block service online
[block] capacity 196608 sectors
[oa] microkernel: task vfs pid=
[vfs] microkernel vfs online
...
[shell] services:
console v1
clock v1
block v1
vfs v1
...
oa> services check block
[shell] block running v1
...
oa> services restart block
[shell] restart block pid=
oa> services check block
[shell] block running v1
oa> cat /persist-mk.txt
before-stopoa>
...
oa> cat /after-block.txt
ok
```

`block` 服务的容量取决于 profile 里的 `disk.img`（当前 96 MiB，
512 字节扇区，即 196608 扇区）。

# raspi5-microkernel-userdrivers

在 `raspi5-qemu` 平台上运行的用户态驱动变体：内核和 `raspi5-microkernel`
相同，但 `virtio-blk` 从 VFS 进程里拆出来，变成独立的 EL0 `block` 设备进程。

## 结构

```text
raspi5-microkernel-userdrivers
  devices:
    root:
      interfaces: [block.v1]
      driver: virtio-blk@0.1.0
      process: block
  block:
    mounts:
      - { path: /mnt,  device: root, fs: oafs2 }
      - { path: /fat,  device: root, fs: fat32 }
      - { path: /ext2, device: root, fs: ext2 }

  VFS ELF
    ├─ system/vfs + services/vfs/oafs/fat32/ext2
    └─ runtime/libuser/backend/ipc/src/block.c   # 统一 block.v1 client/core
          │ endpoint 8 + device_id 0 + 4 KiB SHM
          ▼
  block ELF
    ├─ system/block          # EL0 进程入口：生成的 endpoint + 服务名 block
    ├─ services/block        # 可链接核心：多设备表、attach/read/write/flush
    └─ drivers/virtio-blk    # 由 devices: 注入，独占 virtio MMIO 0x48600000
```

目录职责：

```text
components/runtime/libuser/backend/ipc/  # 统一 block.v1 client/core（direct + IPC）
components/services/block/               # block 设备进程核心库（无 main，无公共 YAML interface）
components/system/block/                 # EL0 进程入口 main.c
```

VFS/OAFS/FAT32/ext2 只依赖 `block_open/close/capacity/read/write/flush`
handle API；VFS 的 mount 表保存 `block_dev_t *`。direct 或 IPC 的选择由
harness 根据 profile `devices:` 生成的设备表与每 app glue 完成，不再使用
weak `block_*` 符号覆盖或固定的 `MK_EP_BLOCK` 端点。

## 验证内容

```bash
osa run --system raspi5-microkernel-userdrivers
```

1. `block` 进程按生成的 driver ops 表初始化 virtio-blk 并报告容量 196608
   扇区。
2. `services` 中出现 `block v1` 和 `vfs v1`。
3. VFS 通过 `block.v1` IPC 读写 OAFS 快照，`/ext2`、`/fat` 通过同一设备
   handle 挂载；`/persist-mk.txt` 跨 VFS 停止/重启保留。
4. `services restart block` 后，VFS 通过 service registry 重新申请 endpoint
   cap 并重新 attach 共享页，`/after.txt` 可读，`/after-block.txt` 可写。
5. 原有 shell、cap、SHM、notification、动态 spawn 测试继续通过。

## 产物

```text
out/raspi5-microkernel-userdrivers/0.1.0/qemu/image/firmware.elf
out/raspi5-microkernel-userdrivers/0.1.0/qemu/image/firmware.bin
out/raspi5-microkernel-userdrivers/0.1.0/qemu/image/run-qemu.sh
```

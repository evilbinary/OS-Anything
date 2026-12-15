# raspi5-microkernel-devices

在 `raspi5-qemu` 上验证新的 `devices:` profile 模型与多块设备接入：同一个
`block.v1` 设备 handle API 后面可以是 VFS 进程内的 direct driver，也可以是
一个或多个独立 block 设备进程。

## 拓扑

```text
devices:
  root:   direct, virtio-blk -> vfs      (disk.img: ext2 + fat32)
  data0:  ipc, virtio-blk -> block       (data.img: oafs2)
  raw0:   ipc, virtio-blk -> block       (raw0.img: raw)
  extra0: ipc, virtio-blk -> block2      (extra0.img: raw)
```

- `block` 进程：一个 endpoint、一个 service 名 `block`，管理 `data0`
  (`device_id=0`) 和 `raw0` (`device_id=1`)。
- `block2` 进程：独立 endpoint（9）、service 名 `block2`，管理 `extra0`
  (`device_id=0`)。
- VFS：`devices:` 的 direct `root` 被链接进 VFS ELF；`block.mounts` 指定
  `/ext2` 和 `/fat` 使用 `root`，`/mnt` 使用 IPC 设备 `data0`。
- `blk-test`：通过 `block_open("raw0")` / `block_open("extra0")` 同时打开
  两个不同 block 进程里的设备，校验容量、写入/读回和 flush；随后 VFS 再次读取
  `/mnt/hello.txt`，验证同一 block 服务对多个客户端分别保留独立 SHM 页。

## harness 生成物

构建目录 `out/raspi5-microkernel-devices/0.1.0/qemu/build/` 会生成：

- `oa_device_config.generated.h`：设备表（binding、endpoint、device_id、
  driver instance、process/target）与 `block.mounts`。
- `user-glue-<app>.c`：每个 app 的 direct driver ops 查找与 block 服务设备表。
- `oa_kernel_device_config.generated.h`：内核启动的 device app 表、endpoint 和
  MMIO 映射。

## 验证

```bash
osa run --system raspi5-microkernel-devices
```

断言包括 direct 挂载的 `/ext2`、`/fat`，IPC 挂载的 `/mnt`，两个 block
服务注册（`block v1`、`block2 v1`），以及 `blk-test` 对 `raw0`（4096 扇区）
和 `extra0`（6144 扇区）的读写结果。

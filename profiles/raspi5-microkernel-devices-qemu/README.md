# raspi5-microkernel-devices

ARM64 微内核多 block 设备 profile：`root` 直连在 VFS 进程里，
`block` 进程通过同一个 endpoint 托管 `data0`/`raw0` 两个设备，
`block2` 进程占用独立 endpoint 托管 `extra0`。

```text
vfs     : root (direct virtio-blk ops instance 0) + data0/raw0/extra0 (IPC)
block   : endpoint 8, device_id 0=data0, 1=raw0
block2  : endpoint 9, device_id 0=extra0
blk-test: 同时打开 data0/raw0/extra0 验证 IPC routing
```

VFS 挂载：`/ext2` -> `root`，`/mnt` -> `data0`(oafs2)，
`/fat` -> `extra0`(fat32)。`blk-test` 由 shell 通过
`spawn blk-test` 动态加载，验证每个块服务进程独立 SHM、设备句柄和
跨进程 `device_id` 路由。

构建与验证：

```bash
PYTHONPATH=harness python3 -m osa compose profiles/raspi5-microkernel-devices-qemu/system.yml --build
PYTHONPATH=harness python3 -m osa verify-image out/raspi5-microkernel-devices/0.1.0/qemu/image
```

# arm64-microkernel-devices-qemu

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

`ext2-meta-test` 由 shell 通过 `spawn ext2-meta-test` 启动：root 阶段
验证 ext2 inode mode/uid/gid 读取、chmod/chown 写回与新建文件属主；随后
以 `mk_spawn_user("ext2-meta-test", 1001)` 拉起自身非 root 分支，验证
uid=1001 对磁盘文件的 DAC（读 0644、拒绝读 0600/他人文件、拒绝写 root
文件/chown、在自有 0700 目录创建文件/目录并 chmod），并校验子进程创建
inode 的属主/权限。`osa run --system arm64-microkernel-devices-qemu`
断言 85 条串口输出。

构建与验证：

```bash
PYTHONPATH=harness python3 -m osa compose profiles/arm64-microkernel-devices-qemu/system.yml --build
PYTHONPATH=harness python3 -m osa verify-image out/arm64-microkernel-devices-qemu/0.1.0/qemu/image
```

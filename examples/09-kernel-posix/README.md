# 09 · kernel-posix：POSIX/宏内核

## 1. 这个例子证明什么

`kernel-posix` 把进程、地址空间、syscall、POSIX personality、VFS、块设备和 SMP 组合成一个可交互的宏内核，并在 QEMU 上跑 EL0 shell。

## 2. 前置条件

- aarch64 工具链
- QEMU
- 已完成 [04-compose-learning-os](../04-compose-learning-os/README.md)

## 3. 一条复现命令

```bash
osa run --system raspi5-qemu
```

交互运行：

```bash
osa run --system raspi5-qemu -i
```

## 4. 预期输出

关键行：

```text
[oa] kernel-posix
hello from posix
[oa] smp cpu1 ready
[oa] smp ipi ok
[oa] smp timer ok
[oa] smp lock ok
[sh] OS-Anything shell
```

磁盘与 POSIX：

```text
block capacity=196608
fat persist
ext2 dir entries ...
```

## 5. 对应 ABI / 组件 / binding

- 内核：`kernel-posix`
- POSIX：`syscall-posix`（open/read/write/mmap/fork/execve/pipe/...）
- VFS：`services/vfs`，`vfs.v1`
- 存储：`virtio-blk`、`oafs2`、`fat32`、`ext2`
- SMP：`smp-arm64` / `smp.v1`
- binding：`direct`、`syscall`

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| 没有 shell | 内核是否进入 `[sh]` |
| 没有 ext2/fat | `disk.img` 与 `virtio-blk` 配置 |
| SMP timeout | `-smp 2` 与 GIC/CNTP 配置 |

下一步：[10-microkernel](../10-microkernel/README.md)。

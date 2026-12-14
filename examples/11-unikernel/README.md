# 11 · unikernel：direct fs.v1

## 1. 这个例子证明什么

同一个 `fs.v1` 函数调用 ABI 可以走 direct binding：应用和 `services/vfs` 在同一个地址空间，`fs_open/read/write/readdir` 直接调用 `vfs_*`，不需要 IPC。

## 2. 前置条件

- native/clang + lld
- QEMU x86_64 UEFI
- 已完成 [04-compose-learning-os](../04-compose-learning-os/README.md)

## 3. 一条复现命令

```bash
osa run --system learning-os-qemu
```

## 4. 预期输出

```text
[oa] runtime mem ok
[oa] metrics done
[oa] unikernel: app start
hello from microkernel vfs
fs-api: hello from microkernel vfs
fs-api: dirent note.txt
fs-api: ok
[oa] unikernel: app exit 0
```

`vfs-demo` 走 `oa_*`，`fs-api-demo` 走 `fs.v1`，两者共享同一个 ramfs（owner=1）。

## 5. 对应 ABI / 组件 / binding

- 组件：`unikernel`、`runtime-core`、`cap`、`libuser` direct、`services/vfs`
- ABI：`kernel.v1`、`fs.v1`、`runtime.v1`
- binding：`direct`
- 关键实现：`components/runtime/libuser/backend/direct/src/fs.c`

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `fs-api: open failed` | `runtime_default` 是否已初始化、`vfs_init` 是否成功 |
| 读到的内容不符 | `services/vfs` 的种子文件 |
| 链接冲突 | 是否还残留 toy `backend/direct/src/vfs.c` |

下一步：[12-smp](../12-smp/README.md)。

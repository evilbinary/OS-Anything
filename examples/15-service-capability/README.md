# 15 · 服务能力：rights、grant/revoke、重启

## 1. 这个例子证明什么

capability 不只是元数据：VFS 按 `FS_RIGHT_READ/WRITE/META` 校验请求；只读 cap 的 `mkdir` 会被拒绝；停止服务会撤销 grants，重启后重新注册。

## 2. 前置条件

- 已完成 [10-microkernel](../10-microkernel/README.md)
- QEMU `-smp 2`

## 3. 一条复现命令

```bash
osa run --system arm64-microkernel-qemu
```

交互 shell：

```bash
osa run --system arm64-microkernel-qemu -i
```

在 shell 里执行：

```text
services check vfs
spawn rofs
services stop vfs
services start vfs
write /after.txt ok
cat /after.txt
```

## 4. 预期输出

```text
[rofs] mkdir denied
[oa] task exit pid=... code=0
[shell] stop vfs ok
[shell] vfs missing
[shell] start vfs pid=...
[shell] vfs running v1
[shell] wrote 2 bytes
ok
```

`rofs` 只申请 `FS_RIGHT_READ`，所以 `mkdir` 被 VFS 拒绝（`-13`）。

## 5. 对应 ABI / 组件 / binding

- ABI：`cap.v1`、`fs.v1`、`service.v1`
- 组件：`rofs`、`system/vfs`、`service`
- 权限：`FS_RIGHT_READ` / `FS_RIGHT_WRITE` / `FS_RIGHT_META`
- binding：`ipc`

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `stop vfs` 失败 | 服务是否在线、kernel 是否支持 kill-pending |
| 重启后 shell 卡住 | fs stub 是否在 `EPIPE/EINVAL` 后重新 lookup |
| `mkdir` 没被拒绝 | cap rights 是否真的传到 `msg.rights` |

参考：`docs/system/SERVICE.md`、`components/user/rofs/src/main.c`。

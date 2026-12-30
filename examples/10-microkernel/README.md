# 10 · microkernel：EL0 服务、IPC 与 shell

## 1. 这个例子证明什么

微内核只保留任务、地址空间、抢占和同步 IPC；console、clock、init、vfs、service、worker、shell 都是独立 EL0 任务，通过 `fs.v1` / `mk.syscall.v1` 协作。

## 2. 前置条件

- aarch64 工具链
- QEMU（`-smp 2`）

## 3. 一条复现命令

```bash
osa run --system arm64-microkernel-qemu
```

交互 shell：

```bash
osa run --system arm64-microkernel-qemu -i
```

## 4. 预期输出

- profile 断言 100/100
- 串口出现 `[oa] microkernel: boot`、`[oa] mk smp ...`
- shell 支持：

```text
help echo ticks cpu sleep ps services ls cat mkdir write rm pwd cd spawn
```

关键自动验证：

```text
[shell] stop vfs ok
[shell] vfs missing
[shell] start vfs pid=
[shell] vfs running v1
[shell] wrote 2 bytes
```

## 5. 对应 ABI / 组件 / binding

- 内核：`microkernel`
- 服务：`system/vfs`（`fs.v1` IPC）、`service`、`console`、`clock`
- IPC：`ipc.v1`
- syscall：`syscall-mk`
- binding：`ipc`、`message-passing`、`direct`
- SMP：`smp-arm64`

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `vfs missing` 后无法恢复 | `services start vfs` 是否重新注册 |
| `spawn` 失败 | `/bin` 下的 ELF 是否存在 |
| IPC 卡住 | endpoint 是否 grant、服务是否在线 |

下一步：[11-unikernel](../11-unikernel/README.md)。

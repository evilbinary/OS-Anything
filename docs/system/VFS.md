# 微内核 VFS：fs.v1 + IPC binding

状态：experimental（v0.1）

本文记录 microkernel family 里用户态文件服务的当前实现。它遵循
`docs/adr/0001-function-call-bindings.md` 的 B′ 模型：

```text
fs.v1       函数调用 ABI（稳定）
fs IPC      当前 binding 的 wire protocol（细节）
vfs      服务端实现（当前 runtime=user）
```

组件位置：`components/services/vfs`。

它是 `role: service`，不按内核态/用户态放在不同目录；当前 profile 选择
`runtime=user + binding=ipc`，以后可以增加其他 runtime adapter。

## 1. 分层

```text
shell / 其他 EL0 服务
  └─ fs_open/read/write/...        # fs.h，本地函数调用
       └─ runtime-user client stub       # fs_ipc.h，IPC binding
            └─ MK_EP_VFS 端点
                 └─ vfs       # ramfs 服务
                      └─ runtime-user  # mem/sync/time/log/fatal caps
```

`fs.v1` 的接口定义在 `system/shared/abi/fs.v1.yml`，ABI 固定为
`function-call`。`fs.v1` 不包含 pid、endpoint、消息布局等 binding 细节。

## 2. 服务启动

当前 profile 下 kernel 启动 `vfs` 服务任务，并建立端点：

```c
ipc_create(MK_EP_VFS, vfs_pid);
ipc_grant(vfs_pid, MK_EP_VFS);
ipc_grant(vfs_pid, MK_EP_CONSOLE);
ipc_grant(shell_pid, MK_EP_VFS);
```

`vfs` 启动后阻塞在 `mk_ipc_recv(MK_EP_VFS, &msg)`，等待文件请求。

## 3. 当前 ramfs 能力

| 项 | 限制 |
|---|---|
| 节点数 | 24 |
| 单文件大小 | 512 字节 |
| 名称长度 | 31 字节 |
| 路径长度 | 39 字节（IPC 限制） |
| fd 数 | 16 |
| 持久化 | 无，重启即清空 |
| 挂载 | 无，只有内存根 `/` |

启动时预置：

```text
/
├─ etc/
│  └─ version
├─ hello.txt
└─ readme.txt
```

已支持：

- `fs_open` / `fs_read` / `fs_write` / `fs_lseek` / `fs_close`
- `fs_stat` / `fs_readdir`
- `fs_mkdir` / `fs_unlink`
- 客户端 cwd：`fs_chdir` / `fs_getcwd`
- 相对路径、`.`、`..`
- 写合并：VFS 为写 fd 懒分配 4 KiB 写缓冲（4 个静态槽位），顺序写先合并，
  在缓冲满、`read`/`seek`/`stat`/`close`/进程退出或 `dup`/`dup2` 前 flush 到
  节点后端，避免 IPC 32 字节小块写反复触发 ext2 块 I/O

## 4. IPC wire protocol

端点：`MK_EP_VFS`（4）

消息固定 6 个 word（48 字节），应答把结果写回同一个 `mk_msg_t`：

| 字段 | 含义 |
|---|---|
| `msg.label` | 操作码 |
| `msg.words[]` | 参数/数据 |
| `msg.code` | 0 或负错误码 |
| `msg.from` | 服务端看到的调用者 pid |

操作码：

```text
1 OPEN
2 READ
3 WRITE
4 LSEEK
5 CLOSE
6 STAT
7 READDIR
8 MKDIR
9 UNLINK
```

编码约定：

- `OPEN`：`words[0]=flags`，路径从 `words[1]` 开始
- `READ`：`words[0]=fd`，`words[1]=len`；应答 `words[0]=n`，数据从 `words[1]`
- `WRITE`：`words[0]=fd`，`words[1]=len`，数据从 `words[2]`
- `LSEEK`：`words[0]=fd`，`words[1]=offset`，`words[2]=whence`
- `CLOSE`：`words[0]=fd`
- `STAT`：路径从 `words[0]`；应答 `words[0]=type`，`words[1]=size`
- `READDIR`：`words[0]=cursor`，路径从 `words[1]`；应答 `words[0]=type`，
  `words[1]=name_len`，名称从 `words[2]`
- `MKDIR` / `UNLINK`：路径从 `words[0]`

单次读最多 40 字节，单次写最多 32 字节；client stub 负责循环分块。

## 5. 客户端语义

- fd 由服务端分配，按 `msg.from` 隔离
- offset 保存在服务端 handle 里
- cwd 保存在每个 EL0 进程自己的 `runtime-user` 静态区里
- 因此每个服务有自己的 cwd，共享同一个文件树

示例：

```c
#include "fs.h"

fs_mkdir("/tmp");
long fd = fs_open("/tmp/note.txt",
                  FS_O_CREAT | FS_O_TRUNC | FS_O_WRONLY);
fs_write(fd, "hello", 5);
fs_close(fd);

char buf[64];
fd = fs_open("/tmp/note.txt", FS_O_RDONLY);
long n = fs_read(fd, buf, sizeof(buf));
fs_close(fd);
```

## 6. 生命周期与限制

当前没有进程退出通知，因此：

- 客户端异常退出且没有 `fs_close` 时，服务端 handle 会泄漏
- 没有 open-file refcount / unlink-while-open 语义
- 没有权限模型；能拿到 `MK_EP_VFS` capability 就能访问整棵树
- 没有并发请求队列；端点同一时间只保存一个请求
- 没有块设备、页缓存、持久化

这些属于后续 service manager / capability / block driver 阶段。

## 7. 后续路线

1. 进程退出时通知 VFS 关闭该 pid 的全部 fd（已完成：`vfs_process_cleanup` + fs stub 重连）
2. 不抽 `vfs-core`：`services/vfs` 已经同时服务 kernel `vfs.v1` 和 EL0 `system/vfs`；direct 的 `fs.c` 直接复用同一实现（owner=1）
3. 增加用户态 virtio-blk binding，挂载 oafs2/fat32/ext2
4. 从 VFS 读取 ELF，替换嵌入式 `spawn`（已完成：`spawn` 从 `/bin` 动态加载）
5. 用 B′ 的 `bindings` 自动选择 `direct` 或 `ipc`

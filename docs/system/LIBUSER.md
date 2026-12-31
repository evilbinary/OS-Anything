# libuser 统一设计（microkernel / unikernel / POSIX）

状态：experimental（ipc/syscall/direct backend 已实现；direct 先支持 x86_64 UEFI 单 app）  
日期：2026-12-13  
相关：`docs/system/RUNTIME.md`、`docs/system/SERVICE.md`、`components/runtime/libuser/`

## 1. 目标

同一份应用源码（`sh` / `cat` / `service` / 未来的 app）不改代码，只通过
family/profile 选择 binding，就能构建到：

| family | 运行位置 | binding | 入口 |
|---|---|---|---|
| microkernel | EL0 用户进程 | `ipc` | `_start` → `main` |
| unikernel | 内核地址空间 | `direct` | kernel → `main` |

目标：

1. **应用只依赖一个稳定 API**：`libuser.h`，不出现 `mk_*`、`vfs_*`、SVC 细节。
2. **backend 在链接期选择**：family 的 `build.binding` 决定链接哪个 backend，
   应用源码不写 `#ifdef`。
3. **服务访问统一走 `oa_iface_t`**：microkernel 用 IPC stub，unikernel 用
   direct ops，应用只调 `iface.ops`。
4. **入口统一**：EL0 用 `crt0.S`，unikernel 由 kernel 直接调用 `main`；
   应用不需要知道自己是不是 EL0。
5. **不伪造能力**：backend 不支持的 syscall 返回 `-ENOSYS`，不静默降级。

非目标：

- 不要求一个 ELF 同时跑 microkernel 和 unikernel；一个构建只选一个 backend。
- 不做跨地址空间的函数指针传递。
- 不在 libuser 里实现 VFS/console/clock 业务逻辑。

## 2. 现状与问题

当前 `components/runtime/libuser/` 是一个混合体：

```text
libuser/
├─ include/libuser.h        POSIX 常量 + oa_* API
├─ src/libuser.c            ARM64 SVC 封装 + string/output/path
├─ crt0.S                  EL0 入口
└─ user.ld                 EL0 链接脚本
```

问题：

1. `oa_syscall*` 直接写死 `svc #0`，unikernel 根本不能链接。
2. 旧实现把 `mkbase.c` / `mkfs.c` / `mkservice.c` 和 `mk.h` 混在同一个
   组件里，microkernel 与 unikernel 无法共用边界。现在已拆成
   `backend/ipc`（`ipc.c` / `fs.c` / `service.c`）和 `backend/syscall`。
3. `libuser.h` 把 libc、POSIX、IPC、路径工具混在一个头文件里。
4. `crt0.S` / `user.ld` 只适用于 EL0；unikernel 需要 `run()` 入口。
5. family 只通过 `build.user_libs` 选组件，无法表达“同一个 libuser 选不同
   backend”。
6. service consumer 仍然用 `lookup → endpoint`，没有走
   `service_cap_request → bind`，rights/binding 被忽略。

## 3. 推荐架构

### 3.1 分层

```text
应用 (sh/cat/service/...)
        |
        | 只包含 libuser.h
        v
+-------------------------------+
| libuser core                  |
| string / mem / format / path  |
| oa_* POSIX facade             |
+---------------+---------------+
                |
                | 链接期选一个 backend
                v
+-------------------------------+
| libuser/backend/ipc                   |  microkernel: SVC + IPC + service stub
| libuser/backend/direct                |  unikernel: 直接函数调用
| libuser/backend/syscall               |  kernel-posix: SVC syscall table
+---------------+---------------+
                |
                v
+-------------------------------+
| kernel / runtime / service    |
+-------------------------------+
```

### 3.2 一个 libuser 目录，backend 分子目录

`libuser` 是一个组件、一个目录，backend 是目录内的实现变体，不是独立组件：

```text
components/runtime/libuser/
├─ component.yml
├─ include/
│  └─ libuser.h             公共 API，应用只包含这个
├─ src/
│  └─ libuser.c             core + POSIX facade
├─ crt0.S                   EL0 入口
├─ user.ld                  EL0 链接脚本
└─ backend/
   ├─ ipc/                  microkernel backend
   │  ├─ include/
   │  │  ├─ mk.h            mk syscall/IPC
   │  │  ├─ fs.h            fs.v1 函数调用 ABI
   │  │  ├─ fs_ipc.h        fs.v1 wire
   │  │  └─ service.h       service consumer
   │  └─ src/
   │     ├─ ipc.c           mk_* + console helpers
   │     ├─ fs.c            fs.v1 client stub
   │     └─ service.c       mk_service_* + cap grant/derive/revoke/owner
   ├─ syscall/
   │  └─ src/
   │     └─ syscall.c       oa_syscall* + POSIX 包装
   └─ direct/
      └─ src/
         └─ direct.c       unikernel direct backend（x86_64 UEFI）
```

`component.yml` 用 `implementations` 表达 backend：

```yaml
implementations:
  default:                   # 默认 = syscall
    source: src/libuser.c
    user:
      crt0: crt0.S
      linker: user.ld
      include: [include]

  syscall:
    source: src/libuser.c
    user:
      crt0: crt0.S
      linker: user.ld
      include: [include]

  ipc:
    source: src/libuser.c
    sources:
      - backend/ipc/src/ipc.c
      - backend/ipc/src/fs.c
      - backend/ipc/src/service.c
    user:
      crt0: crt0.S
      linker: user.ld
      include:
        - include
        - backend/ipc/include
        - ../../services/syscall-mk/include

  direct:
    source: src/libuser.c
    user:
      include: [include]
```

family 不写 backend，harness 按 `build.kind` + `interfaces` 自动推导；`user_libs`
也不写 `libuser`，`user_apps` 非空时自动补：

```yaml
# microkernel
build:
  user_libs: [cap, runtime-core, runtime-user, service-core]

# unikernel
build:
  user_libs: [service-core, runtime-c]

# baremetal / kernel-posix
build:
  user_libs: []
```

profile 只写应用，不写 backend：

```yaml
build:
  user_apps: [console, clock, init, service, worker, hello, shell]
```

### 3.3 为什么一个目录、多 implementation

- **组件 id 不变**：应用只依赖 `libuser`，不会出现 `libuser-ipc` 这种按类型
  分裂的组件；用户目录不区分 microkernel/unikernel。
- **backend 是构建变体**：`ipc` / `syscall` / `direct` 只是同一个库的不同
  implementation，由 family 的 `build.user_backend` 选择。
- **链接边界清晰**：falcon family 不会把 SVC 和 IPC 代码同时链进来。
- **扩展成本低**：新增 `backend/wasm` 只需要加子目录和一个 implementation。
- **harness 改动小**：`firmware_image` 在编译 `libuser` 时按
  `build.user_backend` 选 `implementations.<backend>`；其他 user lib 不变。

不使用 `#ifdef` 的原因：应用和 core 不需要知道 backend；选择发生在
component.yml + family，而不是每个 `.c` 文件里。

## 4. 公共 API

### 4.1 稳定头文件：`libuser.h`

应用只包含这一个头：

```c
/* 字符串/内存 */
unsigned long oa_strlen(const char *s);
int oa_str_eq(const char *a, const char *b);
void *oa_memcpy(void *dst, const void *src, unsigned long n);
void *oa_memset(void *dst, int c, unsigned long n);

/* 控制台/文件 */
long oa_write(int fd, const void *buf, unsigned long len);
long oa_read(int fd, void *buf, unsigned long len);
long oa_open(const char *path, int flags, int mode);
long oa_close(int fd);
long oa_seek(int fd, long off, int whence);
long oa_stat(const char *path, oa_stat_t *st);
long oa_fstat(int fd, oa_stat_t *st);
long oa_getdents(int fd, oa_dirent_t *out, int max);
long oa_mkdir(const char *path);
long oa_unlink(const char *path);
long oa_rmdir(const char *path);
long oa_chdir(const char *path);
long oa_getcwd(char *buf, unsigned long len);

/* 进程/时间 */
long oa_fork(void);
long oa_execve(const char *path, char *const argv[], char *const envp[]);
long oa_spawn(const char *path, char *const argv[], char *const envp[]);
long oa_wait(long pid, int *status);
long oa_wait_nohang(long pid);
void oa_exit(int code);
long oa_pipe(int fds[2]);
long oa_dup(int fd);
long oa_dup2(int oldfd, int newfd);
long oa_kill(long pid, int sig);
long oa_getpid(void);
long oa_getcpu(void);
long oa_yield(void);
long oa_clock_get(int id, unsigned long *out);
long oa_clock_ms(void);                 /* 启动后的毫秒时间，失败返回负 errno */

/* 网络（net.v1 handle ABI，backend 提供实现，无网络服务时返回 -ENOSYS） */
#include "net.h"

/* 内存 */
void *oa_mmap(unsigned long len);
void *oa_mmap_file(int fd, unsigned long len, unsigned long off, int prot);
void *oa_mmap_shared(int fd, unsigned long len, unsigned long off, int prot);
long oa_munmap(void *addr, unsigned long len);

/* 工具 */
void oa_puts(const char *s);
void oa_put_num(long value);
long oa_read_line(char *buf, int max);
int oa_split_line(char *line, char **argv, int max);
void oa_make_path(char *out, unsigned long size, const char *name);
```

约定：

- 返回值统一 `long`：`>= 0` 成功，`< 0` 是负 errno。
- `oa_open` 使用 `OA_O_*`，不直接暴露 backend 标志。
- `oa_mmap` 返回地址；失败返回 `-ENOMEM`（不是 `NULL`）。
- 错误码定义在 `libuser.h` 或 `libuser_errno.h`。
- 第三方用户态库（lwIP、musl）只依赖 `libuser.h` / `net.h` 等公共抽象，
  不直接包含 `mk.h`；因此同一组件可按 backend 复用到 microkernel、
  kernel-posix（syscall）和 direct。
  - `oa_clock_ms()`：libuser 毫秒时钟（IPC backend 直接调用
    `MK_SYS_MONOTONIC_MS` 系统调用，不依赖 clock 服务 IPC；
    kernel-posix 由 `SYS_TICKS` 换算）。
  - `net.v1`：IPC backend 走 net 服务/direct ops；syscall/direct backend
    当前提供 `-ENOSYS` 占位，便于组件统一链接。
  - `display.v1`：IPC backend 走 display 服务；syscall/direct backend
    提供返回 `-ENOSYS` 的 `display_*` 占位，第三方 UI 库（LVGL/YUI）
    可据此回退到应用提供的内存帧缓冲，在无显示设备的 QEMU 中也能运行和截图。

### 4.2 服务 API：`libuser_service.h`

应用如果需要直接拿服务：

```c
#include "libuser_service.h"
#include "iface.h"

int oa_service_open(const char *interface_id, int min_version,
                    oa_u64_t rights, oa_iface_t *out);
int oa_service_derive(const oa_iface_t *parent, oa_u64_t rights,
                      oa_iface_t *out);
```

`oa_service_open` 内部完成：

```text
IPC:       wire CAP_REQUEST -> service_cap_handle -> service_cap_bind(stub)
DIRECT:    service_cap_request(registry) -> service_cap_bind(provider ops)
SYSCALL:   查内核内置服务表 -> 构造 oa_iface_t，或返回 -ENOSYS
```

应用只拿到 `out->ops / out->ctx`，不关心 provider 在哪个地址空间。

当前实现：`libuser/backend/ipc/service.c` 提供
`oa_service_cap_request()` 和 `oa_service_open()`；`oa_service_open()` 支持
`fs.v1` / `console.v1` / `clock.v1`，会 `CAP_REQUEST` + `service_cap_bind`，
返回带对应 `*_ipc_ops` 的 `oa_iface_t`。shell 启动时用
`oa_service_open` 打开 console/clock/vfs，console/clock endpoint 缓存到
`libuser` backend。

### 4.3 backend 直接实现 `oa_*`，不经过 wrapper

只有一个公共头文件：`include/libuser.h`。**没有** `libuser_backend.h`，
也没有 `oa_write → oa_write` 这种多一层调用。

规则：

1. `libuser.h` 声明公共 `oa_*`。
2. 每个 backend 直接实现自己需要的 `oa_*`，链接时只能有一个定义。
3. core 只放与 backend 无关的纯函数：`oa_strlen`、`oa_str_eq`、
   `oa_puts`、`oa_put_num`、`oa_split_line`、`oa_make_path`。
4. `oa_puts` / `oa_put_num` 只调用一次 `oa_write`，不再包一层 backend 函数。
5. 选择 backend 发生在链接期：family 的 `build.user_backend` 决定编译哪个
   implementation，不需要运行时 dispatch。

示例：

```c
/* core: 纯函数，无 syscall */
void oa_puts(const char *s) {
    oa_write(1, s, oa_strlen(s));
}
```

```c
/* backend/syscall: 直接实现接口 */
long oa_write(int fd, const void *buf, unsigned long len) {
    return oa_syscall3(OA_SYS_WRITE, fd, (long)buf, (long)len);
}
```

```c
/* backend/ipc: 同样直接实现接口 */
long oa_write(int fd, const void *buf, unsigned long len) {
    if (fd == 1 || fd == 2) {
        return mk_console_write(buf, len);
    }
    return fs_write(fd, buf, len);
}
```

这样调用链是：

```text
app -> oa_write -> backend 的 oa_write
```

而不是：

```text
app -> oa_write -> oa_write -> 真正实现
```

## 5. backend 设计

### 5.1 `libuser/backend/ipc`（microkernel）

组成：

```text
libuser/backend/ipc/
├─ include/libuser_ipc.h
├─ src/ipc.c          mk_syscall / mk_ipc_* / console
├─ src/fs.c           fs.v1 client stub（走 oa_service_cap_request 解析 vfs）
├─ src/service.c      mk_service_* + oa_service_cap_request/open
└─ src/entry_el0.S    _start -> main -> exit
```

入口：

```asm
_start:
  ldr x0, [sp]          ; argc
  add x1, sp, #8        ; argv
  add x2, x1, x0, lsl #3
  add x2, x2, #8        ; envp
  bl main
  bl oa_exit
```

服务访问：

```text
oa_service_cap_request(id, ver, rights, out):
  msg.label = SERVICE_OP_CAP_REQUEST
  msg.words[0] = min_version
  msg.words[1] = rights
  put_id(msg, 2, interface_id)
  mk_ipc_call(MK_EP_SERVICE, &msg)
  if msg.code < 0: return msg.code
  handle = {
    interface_id = id,
    endpoint = msg.words[0],
    version = msg.words[1],
    rights = msg.words[2],
    binding = msg.words[3],
    cap = msg.words[5],
  }
  if handle.cap != 0: mk_ipc_bind_cap(handle.endpoint, handle.cap)
  if rights 不是 handle.rights 的子集: return -1
  return 0

oa_service_open(id, ver, rights, out):
  oa_service_cap_request(...) -> handle
  service_cap_bind(&handle, stub_ops, endpoint, out)
```

`oa_service_cap_request` 第一次调用时注册 derive hook：IPC handle 的
`service_cap_derive` 走 `mk_cap_derive` 分配内核子 token；direct handle
仍在本地收窄。`mk_ipc_call` 会自动带上绑定到 endpoint 的 token，
`mk_ipc_call_cap` 用于显式使用某个派生 token。

文件/控制台：

- `oa_write`：优先走 `console.v1` / `fs.v1` 的 `oa_iface_t`。
- `oa_open/read/...`：走 `fs.v1` stub。
- `oa_fork/execve/...`：走 `mk.syscall`。
- `oa_yield/clock_get`：走 mk syscall 或 clock 服务。

职责边界：

- 不直接调用 `vfs_*` / `serial_*`。
- 不把 provider `ops` 写进 wire。
- 只持有 endpoint + 本地 stub。

### 5.2 `libuser/backend/direct`（unikernel）

组成：

```text
libuser/backend/direct/
└─ src/
   └─ direct.c         直接调用 kernel/serial；暂未接 vfs
```

特点：

- 没有 SVC、没有 IPC、没有 crt0。
- 当前 x86_64 UEFI 起步：`oa_write` 走 `oa_serial_putc`；`oa_open/read/write`
  通过 weak `vfs_*` hook 接到 unikernel 的 vfs（未链接 vfs 时返回 `-ENOSYS`）。
- unikernel build 支持多个 user app：每个 app 的 `main` 编译期重命名，
  生成 `oa_app_entry` 顺序调用；profile 可给每个 app 配 `args` / `env`。
- `main` 由 kernel 的 task trampoline 直接调用：

```c
/* 内核侧 */
extern int main(int argc, char **argv, char **envp);
int app_runner(void *arg) {
    return main(g_argc, g_argv, g_envp);
}
```

- `oa_write` 直接调 `console_write` / `serial_puts`。
- `oa_open` 直接调 `vfs_open`。
- `oa_fork` 如果 unikernel 没有进程模型，返回 `-ENOSYS`；如果调度器
  支持 task，则调 `task_create`。
- `oa_service_open` 直接调
  `service_cap_request(&g_service_registry, ...)` + `service_cap_bind`。

### 5.3 `libuser/backend/syscall`（kernel-posix）

组成：

```text
libuser/backend/syscall/
└─ src/
   └─ syscall.c        oa_syscall* + OA_SYS_* + POSIX 包装

libuser/crt0.S          EL0 _start
libuser/user.ld         EL0 linker
```

这是当前 `libuser.c` 的 syscall 部分，保留给 kernel-posix。它不链接 IPC，
也不依赖 service。

## 6. 入口与 crt0

| backend | 入口 | crt0 | linker |
|---|---|---|---|
| `libuser/backend/ipc` | `_start` → `main` → `oa_exit` | `crt0.S` | `user.ld` |
| `libuser/backend/syscall` | `_start` → `main` → `oa_exit` | `crt0.S` | `user.ld` |
| `libuser/backend/direct` | kernel trampoline → `main` | 无 | 由 boot/firmware linker 决定 |

规则：

- 应用只写 `int main(int argc, char **argv, char **envp)`。
- `libuser/backend/ipc` / `libuser/backend/syscall` 的 crt0 负责构造 argv/envp。
- `libuser/backend/direct` 的 kernel trampoline 负责构造 argv/envp；没有 `_start`。
- `oa_exit` 在 unikernel 里是 `task_exit`/`halt`，不是 syscall。

## 7. 构建集成

### 7.1 user backend 自动推导，可显式覆盖

`binding` 描述组件之间怎么调用，不等于 user app 的 ABI。为了避免每个 family
重复写 `user_backend`，由 `spec.resolve_user_backend(family)` 统一推导：

| 条件 | 推导结果 |
|---|---|
| `build.kind: firmware-image` 且 interfaces 有 `posix` | `syscall`（baremetal） |
| `build.kind: firmware-image` 且 interfaces 有 `ipc` | `ipc`（microkernel） |
| `build.kind: boot-image` | `direct`；`binding: message-passing` 时为 `ipc` |
| `build.kind: sim-bundle` / `vm-image` | `none` |
| `build.kind: cluster-bundle` | `rpc` |
| `build.kind: wasm-bundle` | `wasm` |
| 显式 `build.user_backend` | 覆盖推导结果 |

`user_libs` 也不再要求写 `libuser`：`firmware_image` 在 `user_apps` 非空时
自动把 `libuser` 插到列表最前面。family 只写额外的库：

```yaml
# microkernel
build:
  user_libs: [cap, runtime-core, runtime-user, service-core]

# baremetal
build: {}        # libuser 自动加入
```

规则：

1. `user_apps` 非空时 backend 不能是 `none`。
2. `user_backend` 与 `build.kind` 的合法组合由 schema + compose 校验。
3. profile 不能改 backend；需要例外时在 family 上写 `build.user_backend`。
4. `user_libs` 只列额外库，`libuser` 自动补。

### 7.2 family 矩阵

| family | 状态 | build.kind | binding | user_backend | libuser 组件 | 入口 | user_apps |
|---|---|---|---|---|---|---|---|
| `microkernel` | experimental | firmware-image | ipc | `ipc` | `libuser`（backend=ipc） | crt0 | 支持 |
| `unikernel` | experimental | boot-image | direct | `direct` | `libuser`（backend=direct） | kernel run | 支持（单 app） |
| `baremetal` | experimental | firmware-image | direct | `syscall` | `libuser`（backend=syscall） | crt0 | 支持 |
| `monolithic` | experimental | firmware-image | direct | `syscall` | `libuser`（backend=syscall） | crt0 | 支持 |
| `sim` | stable | sim-bundle | host | `none` | 不需要 | host main | 不需要 |
| `exokernel` | planned | boot-image | direct | `direct` | `libuser`（backend=direct） | kernel run | planned |
| `rtos` | planned | boot-image | direct | `direct` | `libuser`（backend=direct） | kernel run | planned |
| `multikernel` | planned | boot-image | message-passing | `ipc` | `libuser`（backend=ipc） | crt0 | planned |
| `hypervisor` | planned | vm-image | vm | `none` | 不需要 | guest | planned |
| `distributed` | planned | cluster-bundle | rpc | `rpc` | `libuser`（backend=rpc） | process main | planned |
| `wasm` | experimental | wasm-bundle | wasm-import | `wasm` | `libuser`（backend=wasm） | wasm start | 支持（`musl-sim-web`） |

关键点：

- `baremetal` / `monolithic` 的 `binding: direct` 且 interfaces 包含 `posix`
  时推导出 `user_backend: syscall`，这是 family 层最重要的区分；两者都产出
  `firmware-image`，并在 EL0 运行用户镜像（loader + crt0）。
- `microkernel` 的 `binding: ipc` 推导出 `user_backend: ipc`；如果以后改
  binding，需要显式写 `user_backend` 防止误伤 user ABI。
- `unikernel` 没有 EL0、没有 crt0；`user_backend: direct` 不是“另一种
  binding”，而是“把 app 链进内核”的构建模式。
- `multikernel` 的 `binding: message-passing` 是 kernel 之间；user app 仍按
  `ipc` 处理，后续可增加 `rpc` backend。
- `hypervisor` 不运行普通 user app，`user_backend: none`。
- `sim` 不构建 user app；如果以后要跑 host app，再增加 `host` backend。

### 7.3 family 配置目标

microkernel：

```yaml
build:
  kind: firmware-image
  boot: boot-arm64-virt
  runtime: runtime-c
  user_libs: [cap, runtime-core, runtime-user, service-core]
  topology: combined
  binding: ipc
  delivery: service
```

baremetal：

```yaml
build:
  kind: firmware-image
  runtime: runtime-c
  user_libs: []          # libuser 自动加入
  topology: combined
  binding: direct        # 组件之间 direct，不等于 user ABI
  delivery: library
```

unikernel：

```yaml
build:
  kind: boot-image
  boot: boot-uefi
  runtime: runtime-c
  user_libs: [service-core, runtime-c]
  topology: combined
  binding: direct
  delivery: library
```

sim：

```yaml
build:
  kind: sim-bundle
  launcher: dispatcher
  layout: component-binaries
```

profile 仍然只写应用：

```yaml
# arm64-microkernel-qemu
build:
  user_apps: [console, clock, init, vfs-ramfs, worker, service, hello, shell]
```

### 7.4 family.interfaces 也要补

user app 虽然不在 `system.components` 里，但如果它通过 service/fs/console
参与 compose 语义，family 应该声明对应接口，否则契约层看不到：

| family | 需要补的 interfaces | 原因 |
|---|---|---|
| `microkernel` | `service: service.v1`, `libuser: libuser.v1` | user app 通过 service 注册/查找；libuser 是公共 ABI |
| `unikernel` | `service: service.v1`, `fs: fs.v1`, `console: console.v1` | direct backend 直接绑定 vfs/console；service consumer 直连 registry |
| `baremetal` | `posix: posix.v1`, `syscall: syscall.v1` 已有 | user app 走 SVC |
| `sim` | 不变 | 不构建 user app |
| planned families | 按 backend 补 | 先声明再实现 |

`libuser.v1` 目前可以只是组件契约；如果要在 compose 里强校验，再补
`system/shared/abi/libuser.v1.yml`。不建议在 v0.1 就把 libuser 做成
provider/consumer 接口，避免所有 app 都被 compose 当成系统组件。

### 7.5 harness 改动

| 文件 | 改动 |
|---|---|
| `contracts/family.schema.yml` | 增加 `build.user_backend` 枚举；校验 `build.kind` 组合 |
| `harness/osa/compose.py` | 把 `user_backend` 写进 plan/lock；非法组合直接失败 |
| `harness/osa/families/firmware_image.py` | 编译 `libuser` 时按 `user_backend` 选 `implementations.<backend>`；crt0/linker/include 从该 implementation 读取 |
| `harness/osa/families/boot_image.py` | 新增 `user_libs` / `user_apps`：按 `user_backend=direct` 选 libuser implementation、链接 app、生成 trampoline |
| `harness/osa/spec.py` | `resolve_user_backend(family)` 统一推导 backend；`user_apps` 非空时自动补 `libuser` |
| `harness/osa/image_verifier.py` | 校验 EL0 镜像没有 kernel 符号；unikernel 镜像没有 `svc #0` |

`firmware_image` 伪代码：

```text
backend = spec.resolve_user_backend(family)  # ipc | syscall
lib = spec.load_component("libuser")
impls = lib.implementations
assert backend in impls
impl = impls[backend]
user_includes += impl.user.include
crt0, linker = impl.user.crt0, impl.user.linker
compile [impl.source] + impl.sources
for app in user_apps:
    compile app with user_includes
    link with crt0 + compiled libuser objects + app objects
```

`boot_image` 伪代码：

```text
backend = spec.resolve_user_backend(family)  # direct
assert backend == "direct"
lib = spec.load_component("libuser")
impl = lib.implementations[backend]
compile [impl.source] + impl.sources
for app in user_apps:
    compile app with impl.user.include
    add app object to kernel link
generate app_main.c:
    extern int main(int, char **, char **);
    int oa_app_entry(...) { return main(...); }
link boot + kernel + runtime + apps into one image
```

关键点：`user_libs` 里只有一次 `libuser`，不写 `libuser-ipc` 之类；backend
只通过 `user_backend` 和 `implementations` 选择。

### 7.6 组件元数据

```yaml
# components/runtime/libuser/component.yml
id: libuser
role: runtime
provides: []
requires: []

implementations:
  default: &syscall
    source: src/libuser.c
    sources: [backend/syscall/src/syscall.c]
    user:
      crt0: crt0.S
      linker: user.ld
      include: [include]

  syscall: *syscall

  ipc:
    source: src/libuser.c
    sources:
      - backend/ipc/src/ipc.c
      - backend/ipc/src/fs.c
      - backend/ipc/src/service.c
    user:
      crt0: crt0.S
      linker: user.ld
      include:
        - include
        - backend/ipc/include
        - ../../services/syscall-mk/include

  direct:
    source: src/libuser.c
    user:
      include: [include]
```

`libuser` 仍然是一个组件 id；`backend/ipc`、`backend/direct` 不是组件，不会
出现在 `osa components` 里，也不会被 compose 当成 provider。

## 8. 兼容矩阵

| API 组 | microkernel | unikernel | kernel-posix |
|---|---|---|---|
| string/mem/format | core | core | core |
| console | console/fs service | direct serial/vfs | SVC |
| file open/read/write | fs.v1 IPC | direct vfs | SVC |
| fork/exec/spawn | mk.syscall | task API 或 `-ENOSYS` | SVC |
| mmap | mk.syscall | kernel heap/arena 或 `-ENOSYS` | SVC |
| clock/yield | mk.syscall / clock service | direct timer/sched | SVC |
| service | CAP_REQUEST + bind | registry + bind | 内置表或 `-ENOSYS` |
| 入口 | crt0 + `_start` | kernel trampoline | crt0 + `_start` |
| 地址空间 | 独立 EL0 | 内核共享 | 独立 EL0 |

## 9. 迁移步骤

1. **保持单一公共头**：所有 `oa_*` 都声明在 `libuser.h`，不再拆
   `libuser_backend.h`；backend 直接实现这些符号。
2. **抽 core**：`src/libuser.c` 只保留 string/path/output 等纯函数，不依赖
   SVC/IPC。
3. **抽 syscall backend**：把 `oa_syscall*` 和 `OA_SYS_*` 移到
   `libuser/backend/syscall`，保持 kernel-posix 可构建。
4. **IPC backend**：已在 `libuser/backend/ipc` 实现 `ipc.c` / `fs.c` /
   `service.c`；后续把 service consumer 改为
   `service_cap_request` + `service_cap_bind`。
5. **direct backend**：已实现 x86_64 UEFI 起步版（serial write + 其余
   `-ENOSYS`）；下一步补 vfs direct 和 task/process direct。
6. **改 harness**：`boot_image` 支持 `user_libs` / `user_apps`；`firmware_image`
   按 `build.user_backend` 选择 `libuser` 的 implementation，crt0/linker 从该
   implementation 读取。
7. **迁移应用**：先让 `hello` 在 microkernel 和 unikernel 两边编译通过，
   再迁移 `cat` / `echo` / `shell`。
8. **回归**：microkernel 57 条断言、arm64-qemu shell、unikernel metrics。

## 10. 测试方案

| 测试 | 目标 |
|---|---|
| 同一 `hello.c` 用 `libuser/backend/ipc` 构建并跑 QEMU | EL0 入口、console、exit |
| 同一 `hello.c` 用 `libuser/backend/direct` 构建并跑 unikernel | kernel trampoline、无 crt0 |
| `libuser/backend/syscall` 跑 kernel-posix shell | SVC 兼容 |
| `oa_service_open("fs.v1")` IPC 路径 | CAP_REQUEST + bind + stub |
| `oa_service_open("fs.v1")` direct 路径 | registry + bind + direct ops |
| backend 缺能力（fork on unikernel） | 返回 `-ENOSYS`，不崩溃 |
| 错误码一致性 | 三个 backend 同一 API 返回同一 errno |
| 链接检查 | unikernel 镜像不包含 `svc #0` / `mk_ipc_*` |

## 11. 风险与决策

| 问题 | 决策 |
|---|---|
| 一个 ELF 同时支持两种 backend？ | 不做；构建期选择，避免运行时分支和架构代码混入 |
| 用 ops table 还是直接符号？ | 直接符号 `oa_*`；零间接调用，链接期选实现 |
| crt0 放哪？ | 放 backend 组件的 `user.crt0`，core 不带 EL0 假设 |
| unikernel 的 fork/mmap 怎么办？ | 有对应内核能力就实现，没有就 `-ENOSYS`；不伪造 |
| service consumer 缓存 iface？ | 允许按接口缓存；revoke 传播未实现前，缓存生命周期等于进程 |
| 是否保留 `mk_*` API？ | 不作为应用 API；只存在于 `libuser/backend/ipc` 内部 |
| 是否新建 `libuser.v1` ABI？ | 先作为组件契约；需要 compose 校验时再补 YAML |

## 12. 最小落地顺序

```text
1. libuser core + libuser/backend/syscall        （保证现有 kernel-posix 不回归）
2. libuser/backend/ipc                           （恢复 microkernel build）
3. libuser/backend/direct                        （已支持 x86_64 UEFI 单 app）
4. oa_service_open 统一服务入口           （microkernel + unikernel）
5. harness 的 unikernel user_apps 支持
6. 同一 hello 双 backend 验证
```

前 3 步不需要改应用源码；第 4 步之后应用只依赖 `libuser.h` 和
`libuser_service.h`。

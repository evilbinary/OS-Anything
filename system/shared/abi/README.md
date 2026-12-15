# system/shared/abi/

内核/系统级 ABI 契约，每个接口一个 YAML。硬件驱动协议在
`system/shared/drivers/`：

```
kernel.v1.yml
sched.v1.yml
vm.paging.v1.yml
block.v1.yml
block-service.v1.yml
fs.v1.yml
cap.v1.yml
iface.v1.yml
notify.v1.yml
runtime.v1.yml
service.v1.yml
console.v1.yml
context.v1.yml
cpu.v1.yml
pmm.v1.yml
mmu.v1.yml
loader.v1.yml
process.v1.yml
syscall.v1.yml
ipc.v1.yml
mk.syscall.v1.yml
task-factory.v1.yml
aspace.v1.yml
posix.v1.yml
vfs.v1.yml
oafs.v1.yml
oafs2.v1.yml
fat32.v1.yml
ext2.v1.yml
usercopy.v1.yml
exception.v1.yml
irq.v1.yml
```

驱动协议：

```text
system/shared/drivers/block.v1.yml
system/shared/drivers/serial.v1.yml
system/shared/drivers/irq-controller.v1.yml
system/shared/drivers/timer.v1.yml
```

一条接口定义包含：

- `id` / `version` / `status`：`sched.v1`、`1.0.0`、`stable`；
- `types`：结构体、枚举、别名；
- `methods`：参数、返回值、副作用、错误；
- `invariants`：provider 必须满足的语义约束；
- `conformance`：接口级契约测试；
- `compatibility`：固定为 `abi: function-call`；IPC/RPC/VM 属于 binding，
  消息布局放在单独的 wire protocol 里。

规则：

- component 的 `provides` / `requires` 必须引用 `abi/` 或 `drivers/` 里已定义的接口。
- family 的 `interfaces` 是“插槽 → 接口 id”的映射。
- 破坏性变更必须升接口 major（`sched.v1` → `sched.v2`）。
- 后续可以从 YAML 生成 C 头文件 / Rust trait；v0.1 先以 YAML 为事实源。

```bash
osa interfaces
osa validate system/shared/abi/sched.v1.yml
```

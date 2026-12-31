# system/shared/abi/

内核/系统级 ABI 契约，每个接口一个 YAML。硬件驱动协议在
`system/shared/drivers/`：

```
kernel.v1.yml
sched.v1.yml
sched-thread.v1.yml
vm.paging.v1.yml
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
process-mt.v1.yml
signal-mt.v1.yml
mono.syscall.v1.yml
mono.posix.v1.yml
futex.v1.yml
thread.v1.yml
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

- Interface 标准与语言、binding、传输无关；一个接口类别只有一个公共 id。
- Interface 文件名的 stem 必须等于 YAML 的 `id`，且 id 以 `.vN` 结尾。
- component 的 `provides` / `requires` 引用 `abi/` 或 `drivers/` 里已定义的接口；具体实现只面对标准，不写 binding/代码生成专属元数据。
- family 的 `interfaces` 是“插槽 → 接口 id”的映射。
- Binding 规范（如 `block.ipc.yml`、`fs.ipc.yml`）放在 `system/shared/bindings/`，必须引用对应 Interface id；生成器读取 Interface 标准 + Binding 规范 + AssemblyPlan，按语言后端生成 binding 调用实现，不为单个设备维护独立生成器。详见 [`docs/system/BINDING.md`](../../../docs/system/BINDING.md)。
- 破坏性变更必须升接口 major（`sched.v1` → `sched.v2`）。
- `osa validate` / `osa run --all` 校验 Interface/Binding 命名、引用与生成器输入。

```bash
osa interfaces
osa validate system/shared/abi/sched.v1.yml
```

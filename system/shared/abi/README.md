# system/shared/abi/

组件之间的 ABI 契约，每个接口一个 YAML：

```
sched.v1.yml
vm.paging.v1.yml
block.v1.yml
fs.v1.yml
console.v1.yml
context.v1.yml
timer.v1.yml
cpu.v1.yml
pmm.v1.yml
mmu.v1.yml
loader.v1.yml
process.v1.yml
serial.v1.yml
syscall.v1.yml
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
irq-controller.v1.yml
```

一条接口定义包含：

- `id` / `version` / `status`：`sched.v1`、`1.0.0`、`stable`；
- `types`：结构体、枚举、别名；
- `methods`：参数、返回值、副作用、错误；
- `invariants`：provider 必须满足的语义约束；
- `conformance`：接口级契约测试；
- `compatibility`：ABI 形式（function-call/ipc/syscall）与语言绑定。

规则：

- component 的 `provides` / `requires` 必须引用这里已定义的接口。
- family 的 `interfaces` 是“插槽 → 接口 id”的映射。
- 破坏性变更必须升接口 major（`sched.v1` → `sched.v2`）。
- 后续可以从 YAML 生成 C 头文件 / Rust trait；v0.1 先以 YAML 为事实源。

```bash
osa interfaces
osa validate system/shared/abi/sched.v1.yml
```

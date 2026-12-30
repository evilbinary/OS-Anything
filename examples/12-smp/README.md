# 12 · SMP：从核、IPI、timer、BKL

## 1. 这个例子证明什么

` smp.v1` / `smp-arm64` 把 PSCI 启动、从核栈、MMU/GIC/timer、IPI 自检和递归 BKL 从内核里抽出来；kernel-posix 和 microkernel 共用同一实现。

## 2. 前置条件

- QEMU 支持 `-smp 2`
- 对应 profile 已通过单核基线

## 3. 一条复现命令

```bash
osa run --system arm64-qemu
osa run --system arm64-microkernel-qemu
```

## 4. 预期输出

kernel-posix：

```text
[oa] smp cpu1 ready
[oa] smp cpu1 id 1
[oa] smp mmu ok
[oa] smp gic ok
[oa] smp ipi ok
[oa] smp timer ok
[oa] smp lock ok
```

microkernel：

```text
[oa] mk smp mmu ok
[oa] mk smp gic ok
[oa] mk smp cpu1 ready
[oa] mk smp cpu1 id 1
[oa] mk smp ipi ok
[oa] mk smp user cpu1
```

kernel-posix 的后台作业还会输出 `sleep cpu 1`。

## 5. 对应 ABI / 组件 / binding

- ABI：`smp.v1`
- 组件：`smp-arm64`
- 依赖：`cpu.v1`、`serial.v1`、`mmu.v1`、`irq-controller.v1`
- 使用方：`kernel-posix`、`microkernel`
- binding：`direct`

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `smp cpu1 timeout` | PSCI `hvc`、CPU target MPIDR |
| `smp gic timeout` | GIC CPU interface 初始化 |
| `smp timer timeout` | CNTP PPI 30 与 timer Hz |
| `smp lock failed` | 递归 BKL 的 owner/depth 与 spinlock |

下一步：[13-new-component](../13-new-component/README.md)。

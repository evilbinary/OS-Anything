# moss-550w

550W / MOSS 主题演示案例：在 QEMU `virt`（ARM64）上启动 `baremetal` family 的
`kernel-posix`，由 EL0 init 程序 `moss-splash` 输出开机生成过程：

```text
[moss] 550W 量子计算机已唤醒
[moss] 550W 您的 MOSS 系统正在生成中
[moss] 加载量子核心 ... OK
...
[moss] 550W 您的 MOSS 系统已生成
[moss] MOSS: 您好，我是 MOSS。愿人类文明延续。
```

`moss-splash` 只使用 `libuser` 公共 API，可直接复用到其他具备 `process` /
`libuser` 的 baremetal profile。

```bash
PYTHONPATH=harness python -m osa build --system profiles/moss-550w/system.yml
PYTHONPATH=harness python -m osa run --system moss-550w
# verify-image: 7/7 expectations
```

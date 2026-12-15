# system/shared/drivers/

跨 family 的硬件驱动协议。这里先放 YAML 契约，后续可以放用户态驱动实现。

当前协议：

| 文件 | 作用 |
|---|---|
| `serial.v1.yml` | 串口/字符设备：按字符收发 |
| `irq-controller.v1.yml` | 中断控制器：ACK/EOI/使能 |
| `timer.v1.yml` | 周期 tick 源 |
| `pcie.v1.yml` | PCIe 根复合体：链路、配置空间、窗口、下游总线 |

块设备文件系统/客户端 ABI 在 `system/shared/abi/block.v1.yml`；后续拆分硬件
驱动接口时使用独立的 `block-driver.v1.yml`，不要重复定义 `block.v1.yml`。

规则：

- 驱动协议只描述硬件能力和语义，不依赖某个 family 的内核。
- 驱动组件通过 `matches` 匹配 `dt:` / `mmio:` / `pci:` 设备。
- 驱动实现仍放在 `components/drivers/`，例如 `uart-pl011`、`gic-v2`、`virtio-blk`。
- 非硬件接口（进程、地址空间、IPC、文件系统服务）继续放在 `system/shared/abi/`。

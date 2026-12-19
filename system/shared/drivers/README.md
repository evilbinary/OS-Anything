# system/shared/drivers/

跨 family 的硬件驱动协议。这里先放 YAML 契约，后续可以放用户态驱动实现。

当前协议：

| 文件 | 作用 |
|---|---|
| `block.v1.yml` | 块设备：512 字节扇区读写 |
| `serial.v1.yml` | 串口/字符设备：按字符收发 |
| `irq-controller.v1.yml` | 中断控制器：ACK/EOI/使能 |
| `timer.v1.yml` | 周期 tick 源 |
| `pcie.v1.yml` | PCIe 根复合体：链路、配置空间、BAR、窗口、下游总线 |
| `rp1.v1.yml` | RP1 南桥：BAR/inbound 窗口、MIP0 MSI-X 向量配置与基址 |
| `net.v1.yml` | 以太网设备：原始帧收发、MAC/链路/统计查询 |
| `wlan.v1.yml` | 无线局域网设备：初始化/轮询、自动扫描与 AP 列表、开关/自动扫描设置、连接/断开 |
| `rtc.v1.yml` | 实时时钟：初始化、读取/设置年月日时分秒 |
| `display.v1.yml` | 显示设备：帧缓冲几何/格式、模式设置、填充与刷新 |
| `gpio.v1.yml` | GPIO 控制器：复用/方向、上下拉、输出与输入读取 |
| `gpio-matrix.v1.yml` | SoC GPIO 信号矩阵（ESP32 等）：内部外设信号与引脚路由 |
| `i2c.v1.yml` | I2C 主控制器：总线初始化、原始读写、寄存器读写 |

规则：

- 驱动协议只描述硬件能力和语义，不依赖某个 family 的内核。
- 驱动组件通过 `matches` 匹配 `dt:` / `mmio:` / `pci:` 设备。
- 驱动实现仍放在 `components/drivers/`，例如 `uart-pl011`、`gic-v2`、`virtio-blk`。
- 非硬件接口（进程、地址空间、IPC、文件系统服务）继续放在 `system/shared/abi/`。

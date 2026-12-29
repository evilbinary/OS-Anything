# gpio-sc8280xp — SC8280XP TLMM GPIO 驱动

Huawei MateBook E Go（`gaokun3` / SC8280XP）的 EL0 TLMM GPIO 驱动，提供
`gpio.v1`，供 camera/power/bt/pcie/touch 等驱动共享。

## 结构

- `src/gpio_sc8280xp.c`：实现 `gpio_sc8280xp_ops`（`gpio.v1`），映射 TLMM
  `0x00F100000`（1 MiB，每个引脚一个 `0x1000` 寄存器窗口）并导出 SC8280XP
  专用扩展。
- `include/gpio_sc8280xp.h`：`gpio.v1` 无法表达的 TLMM 能力：
  - `gpio_sc8280xp_config_mux(pin, func, pull, drive, output_enable)`：一次配置
    func/pull/drive/OE；
  - `gpio_sc8280xp_set_drive(pin, drive)`：单独调整驱动强度；
  - `gpio_sc8280xp_output_level(pin)`：读取输出锁存电平（`IO[1]`）；
  - `gpio_sc8280xp_irq_falling(pin)` / `gpio_sc8280xp_irq_take(pin)`：配置和消费
    TLMM raw falling-edge 状态锁存，不向 CPU 路由汇总 IRQ。

## 移植问题

- **重复的 TLMM 实现与抽象边界**：原 `camera-sc8280xp`、`power-gaokun3`、
  `bt-sc8280xp`、`pcie-sc8280xp`、`touch-himax` 各自映射 `0x0F100000` 并复制
  寄存器操作。现统一收敛到本组件；消费者只保留引脚号与初始化顺序，板级
  寄存器语义留在后端扩展中，不污染通用 `gpio.v1`。
- **输出锁存与 OE 时序**：output latch 必须在切换为输出前写入；PCIe2A 的
  PERST/NVMe 电源、PCIe4 radio 使能都依赖该顺序，且状态检查读的是输出锁存位
  `IO[1]` 而不是输入位 `IO[0]`（使用 `gpio_sc8280xp_output_level()`）。
- **drive/pull 编码不能混用**：BT reset 需要 `drive=7`，UART CTS/RX 使用不同
  原始 pull 编码；camera MCLK 为 `func=1/drive=2` 且不使能 OE。这些通过
  `config_mux`/`set_drive` 保持原寄存器值。
- **触摸 IRQ 低脉冲只有约 25 us**：轮询 `gpio_input()` 会漏掉边沿，触摸
  驱动调用 `gpio_sc8280xp_irq_falling()` 启用 raw 下降沿状态锁存；
  `gpio_sc8280xp_irq_take()` 为同组扩展提供的状态消费接口。
- **per-app direct provider 绑定遗漏间接依赖**：profile 的 direct link 是
  `driver -> gpio0`，但 `binding_plan.py` 原先只遍历 `consumer == app entry`
  的 link；当 app 的直接 provider（如 `cam0`）自身 `requires` `gpio.v1` 时，
  生成的 `oa_gpio_app.c` 不包含 `gpio0`，`gpio.v1` 调用会静默 no-op
  （没有编译错误）。修复为从 app entry 沿 link 图遍历所有可达 provider，
  再把 direct 绑定写入每个 app 的生成表。
- profile 中只使用一个 `gpio0` direct provider 实例，通过显式 direct links
  链接到 `cam0`、`pwr0`、`bt0`、`touch0`、`pcie4`、`pcie2a` 等消费者。

## 验证

抽取后真机重启回归，power/bt/camera/touch/pcie/nvme 路径均通过
`gpio.v1` 配置引脚，相关测试（`power-test`、`bt-test`、`camera-test`、
触摸坐标事件、PCIe4/WLAN 与 NVMe）正常。

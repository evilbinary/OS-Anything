# 07 · DTS/DTB → OS：RK3568 Z96A 实例

> **输入**：`/Users/evil/Downloads/rk3568-z96a.dts`
> **目标**：把板级设备树变成 OS-Anything 能用的硬件清单、platform 和后续 profile。
> **实例产物**：`system/platforms/rk3568-z96a/platform.yml` + `profiles/rk3568-z96a/system.yml`（最小 metal bring-up，可构建 `firmware.bin`）。

> 输入文件不在仓库内；本文保留本机路径和提取结果。换一台机器时把路径换成你的板级
> `.dts`/`.dtb` 即可。YiYiYa 的引用也是本机路径，没有该仓库时按表里的 Linux 驱动/TRM
> 对应关系查找。

本示例把“用户给一个 DTS/DTB，Agent 生成 OS”固化成流程。

结论先说：**DTS/DTB 能告诉你板子上有什么，但不能替代 boot、驱动和 family 适配。**

---

## 1. 先提取硬件清单

新增的 `osa dts` 同时支持 `.dts` 和 `.dtb`：

```bash
osa dts /Users/evil/Downloads/rk3568-z96a.dts
osa dts /Users/evil/Downloads/rk3568-z96a.dts --json > rk3568-z96a.hardware.json
```

### 生成/校验 platform

`osa dts` 还可以把硬件清单直接对到 `platform.yml`：

```bash
# 对照现有 platform：列出 DTS 里有、platform 没接的 MMIO/已知驱动节点
osa dts /Users/evil/Downloads/rk3568-z96a.dts \
  --check-platform system/platforms/rk3568-z96a/platform.yml

# 以现有 platform 为底稿，用 DTS 刷新 MMIO 设备；保留手写 driver/note
osa dts /Users/evil/Downloads/rk3568-z96a.dts \
  --emit-platform /tmp/rk3568-z96a.platform.yml \
  --base system/platforms/rk3568-z96a/platform.yml --force
```

生成结果会先按 `contracts/platform.schema.yml` 校验再写入。`--base` 保留人工整理的
`description/cpu/memory/note`，DTS 只补充或更新带 `reg` 的 MMIO 设备；因此不会把
板级 regulator、panel 之类的 overlay 叶子全部塞进平台。

如果输入是展开后的 DTB，`--emit-platform` 还会从 `/memory`、`/cpus` 生成
`memory.default` 和 `cpu.model/cores`。只有 `.dts` 且 includes 未展开时，这两项
必须来自 `--base` 或板级文档，工具会在 `warnings` 里明确提示。

本次输出的关键部分：

```text
/Users/evil/Downloads/rk3568-z96a.dts  (dts)
model      Sunniwell Z96A RK3568 DDR4 Laptop
compatible rockchip,rk3568
chosen     bootargs=earlycon=uart8250,mmio32,0xfe660000 console=ttyFIQ0 root=PARTUUID=614e0000-0000 rw rootwait
aliases    mmc0=&sdhci mmc1=&sdmmc0 mmc2=&sdmmc1 mmc3=&sdmmc2

serial
  /fiq-debugger  rockchip,fiq-debugger
  /&uart1  from-include

storage
  /&sdhci  from-include
  /&sdmmc0  from-include
  /&sdmmc1  from-include

network
  /wireless-wlan  wlan-platdata
  /&uart1/bluetooth  realtek,rtl8821cs-bt

display
  /backlight  pwm-backlight
  /edp-panel  simple-panel
  /&edp  from-include
  /&hdmi  from-include

audio
  /rk817-sound  rockchip,multicodecs-card
  /&i2c0/pmic@20/codec  rockchip,rk817-codec

usb
  /&i2c0/fusb30x@22  fcs,fusb302
  /&usbdrd30  from-include
  /&usb_host0_ohci  from-include
```

完整列表在 `--json` 的 `data.hardware.devices`，本次 DTS 视图提取到 129 个节点。

### DTS 和 DTB 的区别

这次输入是 `.dts`，它包含：

```c
#include "rk3568.dtsi"
```

本地没有配套的 `rk3568.dtsi`，所以 `osa dts` 会告警：

```text
- DTS includes are not expanded: ... "rk3568.dtsi"
- 79 override(s) target nodes from included DTSI files
- no /memory node in this view; RAM size must come from DTSI, DTB or board docs
- no /cpus in this view; CPU model/count must come from DTSI, DTB or board docs
```

因此：

- 板级节点、overlay、`chosen`、`aliases` 可以从 `.dts` 看；
- `reg` 地址、CPU、内存这些通常在 `rk3568.dtsi` 里，最好用 **DTB** 或 `dtc -I dtb -O dts` 得到展开后的视图；
- 不要因为 `.dts` 里没写 `/memory` 就猜一个 RAM 大小。本例的 4 GiB 来自板级 README。

如果手上有同板 DTB（例如从原机固件提取），优先：

```bash
osa dts /path/to/rk3568-z96a.dtb
```

本次输入只有 `.dts`，所以内存/CPU 这类 DTSI 内容来自板级 README，并在后文明确标注。

---

## 2. 本次板子的硬件事实

来源：`rk3568-z96a.dts` + 板级 README + YiYiYa 的 `zdata/rk3568.md`。

| 模块 | 事实 |
|---|---|
| 型号 | Sunniwell Z96A（RK3568 云笔电） |
| SoC | Rockchip RK3568B2 |
| CPU | 4 × Cortex-A55 2.0 GHz，PSCI SMP |
| 内存 | 4 GiB LPDDR4X（最大验证 8 GiB） |
| 存储 | 32 GiB eMMC 5.1 |
| 调试串口 | UART2 @ `0xfe660000`，1500000 8N1，`earlycon` |
| 中断 | GICv3：GICD `0xfd400000`，GICR `0xfd460000` |
| eMMC | `sdhci` @ `0xfe310000` |
| SD | `sdmmc0` @ `0xfe2b0000` |
| WiFi | RTL8821CS，SDIO，`sdmmc1` @ `0xfe2c0000` |
| 蓝牙 | RTL8821CS，UART1，3-wire HCI |
| 内置屏 | eDP BOE NV140FHM-N48，1920×1080，PWM10 背光 |
| 外接显示 | mini HDMI 2.0 |
| 音频 | RK817 codec + PDM mic array + BT SCO |
| USB | USB3 OTG + USB2 host + Type-C（FUSB302/HUSB311）+ USB HID 键盘/触摸板 |
| PMIC | RK817（I2C0 @ `0xfdd40000`，地址 `0x20`） |
| 键盘/触摸板 | USB2 OHCI（`0xfd840000` / `0xfd8c0000`） |
| 电池/充电 | CN3705 + ADC 采样（非 RK817 充电管理） |

注意：DTS 里的 `wireless-bluetooth` 根节点是 `disabled`，真正的蓝牙子节点在 `&uart1` 下且 `okay`。提取工具会把两者都列出来，Agent 必须看 `status` 和层级关系。

---

## 3. 映射成 OS-Anything platform

已生成平台和最小 bring-up profile：

**`system/platforms/rk3568-z96a/platform.yml`**
**`profiles/rk3568-z96a/system.yml`**

关键字段：

```yaml
arch: arm64
firmware: uboot
boot: boot-rk3568
dtb: true
cpu:
  model: cortex-a55
  cores: 4
  clock: 2.0GHz
memory:
  default: 4GiB
devices:
  - match: "mmio:0xfe660000"   # UART2
    driver: uart-dw-apb
  - match: "mmio:0xfd400000"   # GICv3 distributor
    driver: gic-v3
  - match: "mmio:0xfe310000"   # eMMC
    driver: sdhci-rk3568
  - match: "mmio:0xfe2c0000"   # SDIO WiFi（待接入）
  - match: "mmio:0xfe0c0000"   # eDP（待接入）
```

现在可以构建：

```bash
osa run --system rk3568-z96a
```

产物：

```text
out/rk3568-z96a/0.1.0/metal/image/firmware.elf
out/rk3568-z96a/0.1.0/metal/image/firmware.bin
```

已实现的最小闭环：

- `boot-rk3568`：EL2/EL3 → EL1，链接 `0x40000000`，U-Boot payload；从 FDT `/memory` 读取 RAM base/size
- `uart-dw-apb`：UART2 `0xfe660000`，1500000 8N1
- `gic-v3`：GICD `0xfd400000` + GICR `0xfd460000`
- `timer-arm-generic-rk3568`：CNTV + PPI 27
- `pmm` + `mmu-armv8a`：按 boot memmap 动态管理的页池和 identity mapping

串口预期：

```text
[oa] rk3568 z96a bring-up
[oa] uart2 0xfe660000 1500000 8n1
[oa] dtb ram base=1073741824 size=...
[oa] gicv3 ready
[oa] pmm ok, free pages=...
[oa] pmm alloc ok
[oa] mmu ok
[oa] emmc capacity=...
[oa] emmc read ok
[oa] timer irq 4 Hz
[oa] tick 4
```

仍然缺：文件系统/vfs、进程和 shell、eDP/HDMI、USB、RK817、WiFi/BT。
这些不会阻塞第一阶段“串口 + tick”的真机验证。加载步骤见
`profiles/rk3568-z96a/README.md`。

---

## 4. 缺什么组件，去哪里参考

`/Users/evil/dev/c/YiYiYa` 已经在本机 RK3568 Z96A 上跑通过一批驱动，可以直接作为移植参考。

不要直接复制整个文件；OS-Anything 需要把它们拆成 `component.yml` 契约 + `provides/requires`。

| 功能 | OS-Anything 接口 | 状态 / 缺口 | YiYiYa 参考 |
|---|---|---|---|
| 调试串口 UART2 | `serial.v1` | 已实现 `uart-dw-apb`（16550 兼容） | `duck/platform/rk3568/init.c` 的 `uart_init/send/receive`，`duck/modules/serial/16450.c` |
| 中断控制器 | `irq-controller.v1` | 已实现 `gic-v3` | `duck/libs/include/archcommon/gic3.h`、`libs/libarchcommon/arm64/gic3.c`、`duck/platform/rk3568/init.c` |
| 定时器 PPI 27 | `timer.v1` | 已实现 `timer-arm-generic-rk3568`（CNTV + PPI 27） | `duck/platform/rk3568/init.c` 的 `timer_init` |
| eMMC / SD / SDIO | `block.v1` | 已实现 `sdhci-rk3568`（DWCMSHC/PIO） | `duck/modules/mmc/rk3568.c`、`sdhci.h` |
| eDP / VOP2 | `display.v1` | 新增 `vop2-rk3568` + `edp-rk3568` | `duck/modules/gpu/rk3568.c`（内置屏已点亮） |
| HDMI | `display.v1` | 新增 `hdmi-rk3568` | 先从 YiYiYa/内核 DRM 的 rockchip HDMI 驱动对照 |
| RK817 PMIC/codec | `i2c.v1` / `audio.v1` | 新增 `i2c-rk3x`、`rk817` | `duck/modules/i2c/rk3568.c`、DTS 的 `&i2c0/pmic@20` |
| USB3/2 | `usb.v1` | 新增 `usb-rk3568`（DWC3 + OHCI） | `duck/modules/usb/rk3568.c` |
| WiFi RTL8821CS | `net.v1` | 新增 SDIO WiFi 驱动 | YiYiYa 当前只有 GMAC（`duck/modules/net/rk3568_gmac.c`），WiFi 仍缺 |
| 蓝牙 RTL8821CS | `net.v1` / BT | 新增 HCI-UART 驱动 | 参考 DTS `&uart1/bluetooth` 和 Linux `hci_ldisc` |
| 键盘/触摸板 | `input.v1` | 新增 USB HID + OHCI 输入 | `duck/modules/usb/rk3568.c`、`keyboard/`、`mouse/` |
| PMIC/电池/充电 | `policy` / `audio` | 新增 RK817 regulator/battery + ADC | `duck/modules/i2c/rk3568.c`，DTS 的 `rk817,battery` |
| 多核启动 | `cpu.v1` / `exception.v1` | PSCI `CPU_ON` + 每核 GIC 初始化 | `duck/platform/rk3568/init.c` 的 `lcpu_send_start` / `psci_call` |
| 内存范围 | `pmm.v1` | `boot-rk3568` 从 DTB `/memory` 读取 RAM base/size 并生成 memmap；`pmm_init_map` 动态管理可用区域，当前默认限制在 MMU 已映射的 `0x40000000-0xC0000000` 安全窗口 | `osa dts` 的 `memory` 输出；YiYiYa 也仍是写死范围 |
| Boot | `boot-rk3568` | 已实现 combined payload；U-Boot `loady 0x40000000` + `go` | `zdata/rk3568.md` 里的 U-Boot + rkbin 流程 |

### 建议 bring-up 顺序

1. ✅ `uart-dw-apb`：UART2 1500000 8N1 打印
2. ✅ `gic-v3` + timer PPI 27：收中断、tick
3. ✅ `boot-rk3568`：U-Boot payload、EL2/EL3 → EL1
4. ✅ `sdhci-rk3568`：读 eMMC，接 `block.v1`
5. ⏳ `vfs` + `ext2` + shell：用户态最小闭环
6. ⏳ 显示/输入/音频/USB/WiFi：产品层

不要反过来先写显示驱动：没有串口和中断，显示问题无法定位。

---

## 5. 真机启动链路

YiYiYa 的 `zdata/rk3568.md` 记录了本机验证过的 U-Boot/串口路径。OS-Anything 的
最小 bring-up 镜像可以直接用 U-Boot 的 `loady` / `go` 验证，不需要先写 eMMC：

```bash
osa run --system rk3568-z96a
# out/rk3568-z96a/0.1.0/metal/image/firmware.bin
```

U-Boot 里：

```text
loady 0x40000000
```

然后用 YMODEM 发送 `firmware.bin`，再：

```text
go 0x40000000
```

串口预期：

```text
[oa] rk3568 z96a bring-up
[oa] uart2 0xfe660000 1500000 8n1
[oa] dtb ram base=1073741824 size=...
[oa] gicv3 ready
[oa] pmm ok, free pages=...
[oa] pmm alloc ok
[oa] mmu ok
[oa] emmc capacity=...
[oa] emmc read ok
[oa] timer irq 4 Hz
[oa] tick 4
```

补充：

1. U-Boot：`generic-rk3568_defconfig`，UART2 `0xfe660000`，1500000 8N1；
2. 串口：macOS 需要 `IOSSIOSPEED` 才能设 1500000；普通 termios 最高 230400；
3. OS-Anything 的 payload 链接在 `0x40000000`；YiYiYa 的旧内核链接在 `0x02080000`，两者是不同 load 地址；
4. 写入 eMMC 前先确认 loader 模式，不要随手整盘 `wl 0x0`；
5. 先验证 UART + tick + eMMC 读取，再谈文件系统/显示/音频/USB。

OS-Anything 要做的是把这些能力拆成 family 可组合的 components，而不是把 YiYiYa 的 monolith 直接复制进来。

---

## 6. 可复用 Prompt（给下一个 Agent）

```text
输入：一个 .dts 或 .dtb 文件。

请按 examples/08-dts-to-os/README.md 执行：

1. 运行 `osa dts <file> --json`，记录 model、compatible、chosen、aliases、
   memory、cpus、devices；不要跳过 warnings。
2. 如果输入是 .dts 且有 #include，优先让用户提供 .dtb，或用
   `dtc -I dtb -O dts` 得到展开后的视图；缺失的 reg/内存/CPU 不要猜。
3. 把 devices 按 serial/storage/network/display/audio/usb/power/input/
   interrupt/timer 分类，映射到 family 的接口槽位。
4. 缺组件时先找本机参考（如 YiYiYa）和 Linux 驱动，列清楚“接口/缺口/参考文件”；
   不要为了 compose 通过而伪造 driver。
5. 先生成 design platform；最小闭环（boot/serial/interrupt/timer）齐了就先建
   `target: metal` 的 bring-up profile，再逐步补文件系统/显示等。
6. 验证：osa validate platform → osa plan profile → `osa run --system <name>`
   构建 → U-Boot `loady`/`go` → 串口证据。
7. 汇报：提取到的硬件、已实现/缺口、参考实现、真机风险和加载地址。
```

---

## 7. 检查清单

- [ ] 用 `osa dts` 提取过硬件，并保留 warnings
- [ ] `.dts` 的 include 缺失时没有猜 `reg` / memory / CPU
- [ ] 每个 `mmio` 地址都来自 DTS/DTB/TRM，不是凭感觉写
- [ ] platform 的 `boot` / `firmware` / `arch` 与 family 约束匹配
- [ ] 没有驱动时只写 `match` + `note`，不挂假 driver
- [ ] 最小 bring-up 是否明确写了 U-Boot load 地址和串口预期
- [ ] 缺组件有参考来源（YiYiYa / Linux / TRM）
- [ ] 没有真机串口证据时，明确写“已构建，未上机验证”

---

## 8. 相关文件

- `system/platforms/rk3568-z96a/platform.yml`
- `profiles/rk3568-z96a/system.yml` + `profiles/rk3568-z96a/README.md`
- `components/boot/boot-rk3568/`
- `components/drivers/uart-dw-apb/`
- `components/drivers/gic-v3/`
- `components/drivers/timer-arm-generic-rk3568/`
- `components/drivers/sdhci-rk3568/`
- `components/kernel/kernel/`（通用 `kernel.v1`）
- `components/boot/boot-rk3568/src/boot.c`（板级 boot_info / eMMC hook）
- `harness/osa/dts.py`（DTS/DTB 摘要）
- `examples/07-product-to-os/README.md`（产品名 → OS 的上一个场景）
- `/Users/evil/Downloads/rk3568-z96a.dts`（本次输入）
- `/Users/evil/dev/c/YiYiYa`（RK3568 驱动/启动参考）
- `/Users/evil/dev/c/YiYiYa/zdata/rk3568.md`（U-Boot/串口/真机记录）

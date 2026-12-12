# 07 · DTS/DTB → OS：RK3568 Z96A 实例

> **输入**：`/Users/evil/Downloads/rk3568-z96a.dts`
> **目标**：把板级设备树变成 OS-Anything 能用的硬件清单、platform 和后续 profile。
> **实例产物**：`system/platforms/rk3568-z96a/platform.yml`（设计平台，尚不可 compose 成真机镜像）。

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

已生成设计平台：

**`system/platforms/rk3568-z96a/platform.yml`**

关键字段：

```yaml
arch: arm64
firmware: uboot
boot: boot-uboot
dtb: true
cpu:
  model: cortex-a55
  cores: 4
  clock: 2.0GHz
memory:
  default: 4GiB
devices:
  - match: "mmio:0xfe660000"   # UART2
  - match: "mmio:0xfd400000"   # GICv3 distributor
  - match: "mmio:0xfe310000"   # eMMC
  - match: "mmio:0xfe2c0000"   # SDIO WiFi
  - match: "mmio:0xfe0c0000"   # eDP
```

这是一个 **design platform**：

```bash
osa validate system/platforms/rk3568-z96a/platform.yml
# valid Platform
```

但它现在还不能 compose 成可运行镜像，原因是：

1. `baremetal` family 的 `topology: combined` 和 `boot-uboot` 的 `topologies: [separate-loader, payload]` 不匹配；
2. 没有 RK3568 的 UART/GICv3/eMMC/显示/USB 组件；
3. `pmm` 仍固定管理 128 MiB，需要从 DTB 的 `/memory` 读取真实内存范围；
4. `timer-arm-generic` 固定 PPI 30，RK3568 用 PPI 27（CNTVIRQ）。

所以当前只登记 platform，不建 `target: metal` 的 profile；否则 `osa compose` 会正确拒绝。
未来的 profile 骨架会是这样（先留着，等 boot/family/driver 补齐）：

```yaml
family: baremetal@0.1
target: metal
platform: rk3568-z96a
toolchain: aarch64-none-elf
# BLOCKED: baremetal topology=combined
#          boot-uboot topologies=[separate-loader, payload]
```

---

## 4. 缺什么组件，去哪里参考

`/Users/evil/dev/c/YiYiYa` 已经在本机 RK3568 Z96A 上跑通过一批驱动，可以直接作为移植参考。

不要直接复制整个文件；OS-Anything 需要把它们拆成 `component.yml` 契约 + `provides/requires`。

| 功能 | OS-Anything 接口 | 缺口 | YiYiYa 参考 |
|---|---|---|---|
| 调试串口 UART2 | `serial.v1` | 新增 `uart-dw-apb`（16550 兼容），现有 `uart-pl011` 不适用 | `duck/platform/rk3568/init.c` 的 `uart_init/send/receive`，`duck/modules/serial/16450.c` |
| 中断控制器 | `irq-controller.v1` | 新增 `gic-v3`，现有只有 `gic-v2` | `duck/libs/include/archcommon/gic3.h`、`libs/libarchcommon/arm64/gic3.c`、`duck/platform/rk3568/init.c` |
| 定时器 PPI 27 | `timer.v1` | `timer-arm-generic` 参数化 PPI | `duck/platform/rk3568/init.c` 的 `timer_init` |
| eMMC / SD / SDIO | `block.v1` | 新增 `sdhci-rk3568` / DWCMSHC | `duck/modules/mmc/rk3568.c`、`sdhci.h` |
| eDP / VOP2 | `display.v1` | 新增 `vop2-rk3568` + `edp-rk3568` | `duck/modules/gpu/rk3568.c`（内置屏已点亮） |
| HDMI | `display.v1` | 新增 `hdmi-rk3568` | 先从 YiYiYa/内核 DRM 的 rockchip HDMI 驱动对照 |
| RK817 PMIC/codec | `i2c.v1` / `audio.v1` | 新增 `i2c-rk3x`、`rk817` | `duck/modules/i2c/rk3568.c`、DTS 的 `&i2c0/pmic@20` |
| USB3/2 | `usb.v1` | 新增 `usb-rk3568`（DWC3 + OHCI） | `duck/modules/usb/rk3568.c` |
| WiFi RTL8821CS | `net.v1` | 新增 SDIO WiFi 驱动 | YiYiYa 当前只有 GMAC（`duck/modules/net/rk3568_gmac.c`），WiFi 仍缺 |
| 蓝牙 RTL8821CS | `net.v1` / BT | 新增 HCI-UART 驱动 | 参考 DTS `&uart1/bluetooth` 和 Linux `hci_ldisc` |
| 键盘/触摸板 | `input.v1` | 新增 USB HID + OHCI 输入 | `duck/modules/usb/rk3568.c`、`keyboard/`、`mouse/` |
| PMIC/电池/充电 | `policy` / `audio` | 新增 RK817 regulator/battery + ADC | `duck/modules/i2c/rk3568.c`，DTS 的 `rk817,battery` |
| 多核启动 | `cpu.v1` / `exception.v1` | PSCI `CPU_ON` + 每核 GIC 初始化 | `duck/platform/rk3568/init.c` 的 `lcpu_send_start` / `psci_call` |
| 内存范围 | `pmm.v1` | 从 DTB `/memory` 取 RAM，不能写死 128 MiB | `osa dts` 的 `memory` 输出；YiYiYa 也仍是写死范围 |
| Boot | `boot-uboot` / family adapter | `baremetal` + `boot-uboot` 拓扑不匹配，需要新的 family/adapter | `zdata/rk3568.md` 里的 U-Boot + rkbin 流程 |

### 建议 bring-up 顺序

1. `uart-dw-apb`：先能在 1500000 8N1 上打印
2. `gic-v3` + timer PPI 27：能收中断、能 tick
3. `pmm` 从 DTB `/memory` 取范围 + `mmu-arm64` 映射
4. `sdhci-rk3568`：读 eMMC，接 `block.v1`
5. `boot-uboot` family/adapter：FIT/`go` 启动链
6. 显示/输入/音频/USB/WiFi：产品层

不要反过来先写显示驱动：没有串口和中断，显示问题无法定位。

---

## 5. 真机启动链路

YiYiYa 的 `zdata/rk3568.md` 记录了本机验证过的路径，后续 OS-Anything 可以参考：

1. U-Boot：`generic-rk3568_defconfig`，UART2 `0xfe660000`，1500000 8N1；
2. 固件：`rkbin` 的 BL31 + DDR TPL，产出 `idbloader.img` / `u-boot.itb`；
3. 内核：YiYiYa 当前链接在 `0x02080000`，用 U-Boot `go 0x02080000`；
4. 串口：macOS 需要 `IOSSIOSPEED` 才能设 1500000；普通 termios 最高 230400；
5. 写入 eMMC 前先确认 loader 模式，不要随手整盘 `wl 0x0`；
6. 先把 UART、GICv3、timer、eMMC 跑通，再谈显示/音频/USB。

OS-Anything 要做的是把这些能力拆成 family 可组合的 components，而不是把 YiYiYa 的 monolith 直接复制进来。

---

## 6. 可复用 Prompt（给下一个 Agent）

```text
输入：一个 .dts 或 .dtb 文件。

请按 examples/07-dts-to-os/README.md 执行：

1. 运行 `osa dts <file> --json`，记录 model、compatible、chosen、aliases、
   memory、cpus、devices；不要跳过 warnings。
2. 如果输入是 .dts 且有 #include，优先让用户提供 .dtb，或用
   `dtc -I dtb -O dts` 得到展开后的视图；缺失的 reg/内存/CPU 不要猜。
3. 把 devices 按 serial/storage/network/display/audio/usb/power/input/
   interrupt/timer 分类，映射到 family 的接口槽位。
4. 缺组件时先找本机参考（如 YiYiYa）和 Linux 驱动，列清楚“接口/缺口/参考文件”；
   不要为了 compose 通过而伪造 driver。
5. 生成 design platform；只有当 boot/family/driver 都齐了，才生成
   `target: metal` 的 profile 并跑 `osa plan`。
6. 验证：osa validate platform → osa plan profile → QEMU/真机串口证据。
7. 汇报：提取到的硬件、缺口、参考实现、真机风险。
```

---

## 7. 检查清单

- [ ] 用 `osa dts` 提取过硬件，并保留 warnings
- [ ] `.dts` 的 include 缺失时没有猜 `reg` / memory / CPU
- [ ] 每个 `mmio` 地址都来自 DTS/DTB/TRM，不是凭感觉写
- [ ] platform 的 `boot` / `firmware` / `arch` 与 family 约束匹配
- [ ] 没有驱动时只写 `match` + `note`，不挂假 driver
- [ ] 真机不可运行时，文档明确写“design platform，不能 compose”
- [ ] 缺组件有参考来源（YiYiYa / Linux / TRM）
- [ ] 只有 boot/family/driver 齐了才声称“可以上真机”

---

## 8. 相关文件

- `system/platforms/rk3568-z96a/platform.yml`
- `harness/osa/dts.py`（DTS/DTB 摘要）
- `examples/06-product-to-os/README.md`（产品名 → OS 的上一个场景）
- `/Users/evil/Downloads/rk3568-z96a.dts`（本次输入）
- `/Users/evil/dev/c/YiYiYa`（RK3568 驱动/启动参考）
- `/Users/evil/dev/c/YiYiYa/zdata/rk3568.md`（U-Boot/串口/真机记录）

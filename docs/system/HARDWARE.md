# 硬件适配与可移植性

版本：v0.1（2026-12-30 同步实现状态）
适用：**microkernel family** 及其他固件镜像 family 的硬件层。profile/harness 负责把系统映射到目标硬件；
本文定义“适配任何硬件”在 microkernel family 里的真实含义、接口、顺序与验收标准。

---

## 1. 先把话说清楚

**“任何硬件”不是一个内核特性，而是三层东西的乘积：**

1. **可移植的接口**：arch / platform / bus / driver 四层边界清晰。
2. **用户态驱动模型**：新硬件只需要写驱动，不需要改内核。
3. **认证与社区**：参考设备、支持矩阵、移植文档、测试套件。

Linux 有三十年和上千名驱动开发者。OS-Anything 不会在短期“通吃”。
现实目标是：

- **Tier 0**：QEMU 三架构，CI 每次必跑。
- **Tier 1**：2–3 台认证真机，日常可用。
- **Tier 2**：通用 PC 的基本可用（显示、键鼠、存储、有线网）。
- **Tier 3**：社区移植，按文档自助适配。

“适配”的验收标准是：**新板子只写 platform + 驱动，不改内核核心。**

---

## 2. 可移植性分层

```
┌──────────────────────────────────────────────┐
│ drivers/     用户态驱动：PCI/DT/ACPI 匹配      │
│              只拿 MMIO / IRQ / DMA 能力        │
├──────────────────────────────────────────────┤
│ bus/         PCIe(ECAM) · USB · platform bus  │
│              枚举、BAR、MSI、DMA 域            │
├──────────────────────────────────────────────┤
│ platform/    ACPI / DTB · 中断控制器 · RTC     │
│              电源 · watchdog · 时钟            │
├──────────────────────────────────────────────┤
│ arch/        页表 · 上下文 · 系统调用 · SMP    │
│              定时器 · IPI · 原子/屏障          │
├──────────────────────────────────────────────┤
│ boot/        UEFI · U-Boot · OpenSBI           │
└──────────────────────────────────────────────┘
```

规则：

- 内核核心（cap/ipc/sched/vm）**不允许**出现 `#ifdef x86_64`。架构差异只在 `arch/`。
- 设备差异只在 `platform/` 与 `drivers/`。
- 驱动不能直接访问全局物理地址；只能用它拿到的 MMIO 能力。
- 总线枚举负责把“设备”变成“资源能力包”，交给设备管理器。

---

## 3. 三种引导路径

### 3.1 x86_64（首选）

```
UEFI → \EFI\OA\BOOTX64.EFI → kernel.elf → init
```

- 固件：OVMF（QEMU）、真实主板 UEFI。
- 需要：memory map、GOP framebuffer、ACPI RSDP、ExitBootServices。
- 兼容：UEFI 2.x；Secure Boot 可选（后期）。
- 不支持：Legacy BIOS（v1 不做）。

### 3.2 arm64

```
UEFI → BOOTAA64.EFI → kernel.elf
或
U-Boot → FIT image (kernel + dtb + initrd) → kernel
```

- QEMU `virt` 用 UEFI（AAVMF）或 `-kernel` 直启。
- 真机（RK3568/Pi 类）多用 U-Boot + DTB。
- 需要：PSCI（CPU 启动/关机）、GIC、ARM generic timer。
- 设备树是主要硬件描述；ACPI 仅在服务器类设备上支持。

### 3.3 riscv64

```
OpenSBI → U-Boot → FIT → kernel
或
UEFI → BOOTRISCV64.EFI
```

- QEMU `virt` 用 OpenSBI + U-Boot。
- 需要：SBI（timer/IPI/HSM）、PLIC、Sv39/Sv48 页表。
- 参考板：VisionFive 2 一类。

---

## 4. 硬件支持分级

| 级别 | 含义 | 验收 |
|---|---|---|
| T0 | QEMU 虚拟平台 | CI 启动到 shell；三架构 |
| T1 | 认证真机 | 安装、启动、显示、键鼠、存储、网络、休眠（基础） |
| T2 | 通用 PC | UEFI + GOP + AHCI/NVMe + 有线网 + HID |
| T3 | 社区移植 | 按移植文档可启动；驱动可用性自评 |

### 4.1 T0：QEMU（开发主战场）

| 架构 | 机器 | 设备 |
|---|---|---|
| x86_64 | `q35` | virtio-blk/net/gpu/keyboard、AHCI、NVMe、e1000 |
| arm64 | `virt` | virtio-*、GIC、generic timer |
| riscv64 | `virt` | virtio-*、PLIC、SBI timer |

QEMU 是唯一能保证“每天都能启动”的平台。所有合并必须先过 T0。

### 4.2 T1：参考真机（建议，不是承诺）

| 类型 | 目标 | 原因 |
|---|---|---|
| x86_64 笔记本 | 一款常见商务本（如 ThinkPad T/X 系列） | ACPI/电源/键盘/触控板资料多 |
| arm64 开发板 | RK3568 或 Raspberry Pi 4/5 | 社区大、DTB 全、价格低 |
| riscv64 开发板 | VisionFive 2 一类 | 生态活跃、文档较全 |

T1 的策略是“少而深”：一台机器做到日常可用，比十台机器能开机更有价值。

### 4.3 T2：通用 PC 的最低目标

- UEFI 启动。
- GOP 帧缓冲显示。
- USB HID 键鼠（或 PS/2）。
- AHCI 或 NVMe 启动盘。
- 有线网（e1000/rtl8169/Intel 常见型号之一）。
- 关机/重启。
- 不要求：Wi-Fi、蓝牙、独显、摄像头、指纹、雷电。

### 4.4 T3：社区移植

提供：

- `docs/porting/`：新板移植步骤。
- `platform/template/`：最小平台骨架。
- `driver/template/`：最小驱动骨架。
- QEMU 之外的串口调试指南。
- 支持矩阵（哪些设备已验证、哪些只是理论上）。

---

## 5. 驱动路线图

按“先能跑，再能用，再好用”排序。

### 5.1 显示

| 阶段 | 驱动 | 说明 |
|---|---|---|
| v1 | UEFI GOP framebuffer | 所有 UEFI 机器都有，先能显示 |
| v1 | virtio-gpu (2D) | QEMU 主显示 |
| v2 | Intel i915（简化） | 量大，但极复杂；先做 modeset + 2D |
| v2 | AMDGPU（简化） | 同上 |
| v3 | NVIDIA | 文档与固件限制最多，最后 |

v1/v2 的 UI 用软件渲染：合成、alpha、字体、滚动都在 CPU。
现代 CPU 跑 1080p UI 足够；GPU 加速是体验优化，不是前提。

### 5.2 存储

| 阶段 | 驱动 | 说明 |
|---|---|---|
| v1 | virtio-blk | QEMU |
| v1 | AHCI (SATA) | 大量老机器 |
| v1 | NVMe | 现代机器 |
| v2 | USB mass storage | U 盘安装/恢复 |
| v3 | SD/MMC (ARM) | 开发板 |

### 5.3 网络

| 阶段 | 驱动 | 说明 |
|---|---|---|
| v1 | virtio-net | QEMU |
| v1 | e1000/e1000e | QEMU + 常见 Intel |
| v2 | rtl8169/rtl8125 | 常见 Realtek |
| v2 | Intel I225/I226 | 新主板 |
| v3 | Wi-Fi | 固件 + 802.11 + WPA，单独项目 |
| v3 | 蓝牙 | 后置 |

Wi-Fi 是“任何硬件”的最大缺口之一。策略：

- v1/v2 用有线 + USB 网卡 + 手机 USB 网络共享。
- Wi-Fi 作为独立里程碑，先支持 1–2 款常见芯片。
- 不在内核里做 802.11；用户态驱动 + 固件加载。

### 5.4 输入

| 阶段 | 驱动 | 说明 |
|---|---|---|
| v1 | PS/2 键盘 | QEMU/老机器 |
| v1 | virtio-keyboard/mouse | QEMU |
| v1 | USB HID | 真机键鼠 |
| v2 | I2C HID 触控板 | 笔记本 |
| v2 | 触摸屏 | 平板/一体机 |

### 5.5 音频

| 阶段 / 状态 | 驱动 / 服务 | 说明 |
|---|---|---|
| 已实现（SC8280XP） | `snd-sc8280xp` + `services/audio` + `system/sound` | EL0 `audio.v1` 驱动（ADSP firmware + SoundWire/扬声器）与 `audio-service.v1` IPC；`sound-test`、`mp3-player` 验证。`mp3-player` 支持 WAV/无头 PCM 与 minimp3 解码 MP3（48 kHz 立体声输出）。 |
| 已实现（QEMU virt） | `virtio-snd` + `services/audio` + `system/sound` | EL0 virtio-mmio modern 声卡驱动（device id 25）：control/event/TX/RX 队列、48 kHz 立体声 S16_LE PCM 输出、软件音量、drain/stop；`raspi5-microkernel-qemu` 通过有头/无头 `audiodev wav` 后端验证 `sound-test` 与 `mp3-player`。 |
| planned | Intel HDA | 当前 `components/drivers/hda` 只有契约 |
| planned | USB Audio | 外置声卡 |

### 5.6 电源与平台

| 阶段 | 能力 |
|---|---|
| v1 | 重启、关机、CPU 频率读取 |
| v2 | 睡眠/唤醒（S3 或 s2idle）、电池、温度、风扇 |
| v3 | 现代待机、雷电/USB4、指纹 |

---

## 6. 固件与硬件描述

### 6.1 ACPI（x86_64，部分 arm64）

需要解析：

- MADT：CPU、IOAPIC、GIC。
- MCFG：PCIe ECAM。
- FADT：电源管理寄存器、复位。
- DSDT/SSDT：设备树式描述（按需，不追求完整解释器）。
- HPET/TSC：定时器。
- SPCR：串口（调试）。

策略：先写一个“够用”的 ACPI 解析器，不做完整 AML 解释器；
设备发现优先 PCIe 枚举，ACPI 只取关键表。

### 6.2 Device Tree（arm64/riscv64）

需要：

- 解析 `/memory`、`/chosen`、`/cpus`、`/soc`、`/pci`。
- `compatible` 匹配驱动。
- `interrupts`/`interrupt-parent` 映射到 IRQ 能力。
- `reg` 映射 MMIO。
- `/chosen/bootargs` 与 initrd。

策略：DTB 解析器只做只读，不修改；overlay 支持后置。

### 6.3 PCIe

- ECAM（MCFG）优先；legacy 配置空间兜底。
- BAR 分配、MSI/MSI-X、DMA 域。
- 热插拔后置。
- SR-IOV 后置。

---

## 7. 移植一块新板：检查清单

### 7.1 最小可启动

- [ ] 固件能加载 loader（UEFI app / FIT）。
- [ ] loader 能拿到内存映射与串口。
- [ ] 内核能建立页表并打开 MMU。
- [ ] 异常/中断向量能工作。
- [ ] 定时器能 tick。
- [ ] 能进入用户态 init。

### 7.2 能用到桌面

- [ ] 显示（GOP/DPU/HDMI）。
- [ ] 输入（USB HID/PS2/I2C）。
- [ ] 存储（NVMe/AHCI/MMC）。
- [ ] 网络（有线/USB）。
- [ ] 关机/重启。

### 7.3 日常可用

- [ ] 睡眠/唤醒。
- [ ] 电池/温度/风扇。
- [ ] 音频。
- [ ] Wi-Fi/蓝牙（若目标设备需要）。
- [ ] 摄像头（可选）。

---

## 8. 认证流程（T1）

1. 提交设备型号、固件版本、配置。
2. 跑 `oa-hwtest`：启动、显示、输入、存储、网络、电源、压力。
3. 记录支持矩阵：哪些功能通过、哪些降级。
4. 发布认证报告与已知问题。
5. 回归：每次内核/驱动大版本重跑。

认证不是营销，是“用户买了这台机器能预期什么”。

---

## 9. 驱动从哪里来

三条路：

1. **自己写**：virtio、NVMe、AHCI、HID、HDA、e1000 这些协议清晰，适合从零写。
2. **移植 BSD/MIT 驱动**：FreeBSD/netbsd 的很多驱动是 BSD 许可，可作为用户态驱动起点。
3. **厂商文档 + 固件**：Wi-Fi/GPU 需要厂商配合；没有文档的硬件不承诺支持。

**不移植 Linux 内核驱动**：GPL 许可与内核 API 依赖都不合适。
用户态驱动可以借鉴 Linux 的寄存器操作思路，但不复制代码。

---

## 10. 支持矩阵（模板）

| 设备 | 架构 | 显示 | 输入 | 存储 | 网络 | 音频 | 电源 | 级别 |
|---|---|---|---|---|---|---|---|---|
| QEMU q35 | x86_64 | - | - | virtio-blk | - | planned | 关机 | T0（最小裸机已验证） |
| QEMU virt | arm64 | display-virt/内存渲染 | virtio/input-null | virtio-blk | virtio-net + lwIP | virtio-snd | PSCI | T0 |
| QEMU virt | riscv64 | - | - | virtio-blk | - | planned | SBI | T0（最小裸机已验证） |
| 参考笔记本 | x86_64 | GOP/i915? | USB HID | NVMe | e1000e? | HDA? | ACPI | T1 目标 |
| 参考 ARM 板 | arm64 | DPU/HDMI | USB/GPIO | MMC | GMAC | - | PSCI | T1 目标 |
| 参考 RISC-V 板 | riscv64 | HDMI | USB | MMC | GMAC | - | SBI | T1 目标 |

`?` 表示“计划支持，未验证”。矩阵必须诚实，不能把“能开机”写成“支持”。

---

## 11. 性能预算（T1 目标）

| 指标 | 目标 |
|---|---|
| 冷启动到 shell | < 5s（SSD） |
| 中断延迟 | < 50µs（非 RT） |
| IPC round-trip | < 5µs（小消息） |
| 窗口拖动 | 60fps（1080p，软件合成） |
| 文本渲染 | 60fps 滚动 |
| 模型加载 | 1B int4 < 2s（NVMe） |
| 推理 | 1B int4 ≥ 5 tok/s（4 核 CPU） |
| 空闲功耗 | 尽量接近同代 Linux（不承诺） |

---

## 12. 风险

| 风险 | 说明 | 对策 |
|---|---|---|
| 驱动工作量被低估 | 这是十年工程 | 先 virtio + 2–3 真机；用户态驱动；BSD 移植 |
| 固件/ACPI 怪癖 | 每台机器都不一样 | 认证机型；quirk 表；社区矩阵 |
| GPU | 现代 GPU 驱动巨大 | 软件渲染优先；GPU 后置 |
| Wi-Fi | 固件 + 法规 + WPA | 有线/USB 优先；Wi-Fi 独立里程碑 |
| 电源 | 休眠/调频/散热 | 先关机/重启；S3 后置 |
| 硬件文档缺失 | 厂商不公开 | 不承诺无文档硬件；选社区友好型号 |

---

## 13. 一句话

**内核可移植靠 arch/platform 两层薄接口；硬件覆盖靠用户态驱动和认证分级。**
“任何硬件”是路线图，不是发布会口号。

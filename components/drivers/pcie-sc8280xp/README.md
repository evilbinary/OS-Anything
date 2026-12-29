# pcie-sc8280xp — SC8280XP / gaokun3 PCIe4 root complex

EL0 `pcie.v1` driver for the SC8280XP PCIe4 controller used by the soldered
WCN6855 on the Huawei MateBook E Go.

## 结构

- `src/pcie_sc8280xp.c`：PCIe4 主机控制器 bring-up、pcie.v1 标准接口和 WCN6855
  端点适配（BAR 映射、DMA/MSI 恢复）。
- `src/pcie-qmp-v5.h`：QMP v5 PHY 初始化表。
- `include/pcie.h`：`pcie.v1` 函数声明。
- `include/pcie_sc8280xp.h`：供同进程 WLAN 驱动使用的 WCN6855 设备快照与
  PCIe4 专用辅助接口（probe/map_bar/prepare_wlan_dma）。

## 代码来源

本组件从 Q8B 参考驱动
`RadxaQ8B/vendor/drivers/q8b-pcie/pcie.c` 与 `pcie-qmp-v5.h` 移植而来；其
PCIe4 PARF/DBI/QMP v5、PMR735a 3.9V、RPMh 电源投票、GCC/TLMM 引脚和 ATU
时序沿用 Q8B 的 SC8280XP 实现，QMP v5 表来自 Linux
`drivers/phy/qualcomm/phy-qcom-qmp-pcie.c`。移植时替换为 OS-Anything EL0 的
`mk_map_device()`、`mk_map_noncache()`、`mk_dma_alloc()` 与 `mk_monotonic_ms()`，
并新增 `pcie.v1` 标准方法封装（配置空间访问、能力链表、BAR 分配、inbound/
outbound 窗口和下游总线使能）。

## 移植问题与修复

- **GPIO 迁移到 `gpio.v1`**：原先驱动直接映射 `0x0f180000` 的 TLMM 窗口并
  使用私有 `gpio_reg()`；现改用 `gpio-sc8280xp` 的 `gpio.v1` 与
  `gpio_sc8280xp_*` 扩展，删除本地 GPIO 映射。
- **保留 PCIe 引脚精确配置**：
  - PCIe4：PERST GPIO141、WAKE GPIO139（输入上拉）、CLKREQ GPIO140
    （`func=1` + 上拉）、radio 控制 GPIO132..134；使能输出前先锁存电平，
    状态检查读取输出锁存位 `IO[1]`，使用 `gpio_sc8280xp_output_level()`；
  - PCIe2A：PERST GPIO143、NVMe 电源使能 GPIO135、CLKREQ GPIO142
    （`func=1`）、WAKE GPIO145；需要保留 `drive=2`、对应 pull 值和 OE
    配置，使用 `gpio_sc8280xp_config_mux()`。
- PCIe2A 继续依赖固件交接保持链路，供 `nvme-sc8280xp` 完成 NVMe 初始化；
  PCIe4 继续服务板载 WCN6855，启动日志依次出现 `pcie: PCIe4 link up` 和
  `[wlan] service online ep=9 net.v1`。

## 说明

- `pcie_status()` 在 SC8280XP 上返回 PARF_LTSSM 原始寄存器值；`pcie_link_up()`
  依据已完成 PHY/电源上电且根端口链路训练成功（DLL active）返回 1。
- WLAN 驱动通过 `requires: [pcie.v1]` 依赖本组件，并在同一 EL0 进程内直接调用
  `pcie_sc8280xp.h` 中的端点辅助函数。
- **启动前提**：metal UEFI loader 必须调用 `ExitBootServices`。若保留 UEFI
  Boot Services，固件/QHEE 不会完成 PCIe endpoint inbound DMA（`pcie_smmu`）
  的 OS 交接；PCIe 建链、BAR、门铃 outbound 写都正常，但 BHI doorbell 后
  WCN SBL 第一次 DMA 读固件会触发整机复位。该根因与完整验证记录见
  `components/drivers/wlan-sc8280xp/README.md` 的“故障根因记录”。不要在保留
  Boot Services 的状态下继续调试 ATU、DMA 地址或固件参数。

## 验证

GPIO 迁移后真机重启，PCIe4 建链与 WCN6855/网络服务正常（`pcie: PCIe4 link up`、
`[wlan] service online ep=9 net.v1`）；PCIe2A 经固件交接保持链路，NVMe 初始化
成功。

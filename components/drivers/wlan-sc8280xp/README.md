# wlan-sc8280xp — Huawei MateBook E Go (gaokun3) WCN6855 WLAN

EL0 `wlan.v1` driver for the soldered Qualcomm WCN6855 on SC8280XP PCIe4.

## 结构

- 依赖独立组件 `pcie-sc8280xp`（`components/drivers/pcie-sc8280xp`，
  `provides: [pcie.v1]`）：PCIe4 的 PARF/DBI/QMP v5 PHY、GCC GDSC/时钟、TLMM
  PERST/WAKE/CLKREQ/WLAN_EN/BT_EN/SWCTRL、PMR735a E-key 3.9V 与 RPMh
  1.8V/0.984V/1.272V/0.88V/1.2V 电源投票、ATU/ECAM 枚举、BAR 分配及 SOC
  reset 后的 DMA/MSI 恢复均由该组件负责；WLAN 驱动在同一个 EL0 服务进程中
  直接调用 `pcie_sc8280xp.h` 的端点辅助接口。
- `src/wcn_*.c`：移植自 Q8B `q8b-wlan` 的 MHI 固件引导、QMI 校准/板级文件、
  WMI、CE、HTT、数据路径、Station 与 WPA2-PSK/CCMP 状态机。
- `src/wcn_dma.c`：基于 `mk_dma_alloc()` 的低 4 GiB 非缓存 DMA arena 分配器
  （16 MiB 对齐 arena，支持 QMI 段对齐），支持控制器重启复用。
- `src/wcn_crypto.c`：自包含 SHA-1/HMAC-SHA1/PBKDF2/AES-128-CBC 解密，替代
  参考实现的 mbedTLS/wolfCrypt 适配。
- `components/system/wlan`：EL0 服务进程，周期调用 `wlan_poll()` 并注册
  `MK_EP_WLAN` 端点（状态/扫描/断开/AP 列表标量 IPC）。

## 固件与配置

镜像通过 profile `user_files` 部署到 FAT 根：

```text
/etc/firmware/ath11k/WCN6855/hw2.1/amss.bin
/etc/firmware/ath11k/WCN6855/hw2.1/m3.bin
/etc/firmware/ath11k/WCN6855/hw2.1/board-2.bin   # 仅保留 0108 子系统/regdb 条目的裁剪版
/etc/firmware/ath11k/WCN6855/hw2.1/regdb.bin
/etc/wlan.country                                # CN
```

可选自动连接配置（任选，不需要可不存在）：

```text
/etc/wlan.ssid   # 单行 SSID（1..32 字节）
/etc/wlan.psk    # 单行 WPA2-PSK 口令（8..63 字符或 64 个十六进制 PMK）
```

无线电就绪后首次进入空闲状态时读取上述两个文件并发起扫描/关联；没有文件时
默认自动扫描并把 AP 列表写入 BOOTLOG。可选调试文件：`/etc/wlan.mac`（固定
MAC）、`/etc/wlan.board`（强制 board-2 variant）、`/etc/wlan.width`、
`/etc/wlan.phy`。

## 预期 BOOTLOG

```text
[wlan] service online ep=14
wcn: WCN6855 driver starting
pcie: controller windows mapped ...
pcie: Wi-Fi power preflight complete, endpoint settled
pcie: PHY ready
pcie: PCIe4 link up
pcie: 01:00.0 17cb:1103 sub=17cb:0108 BAR0=... link=2/1
wcn: attach ok ...
wcn: firmware loaded bytes=4988928
wcn: BHI ready
wcn: MHI contexts ready
wcn: downloading AMSS
wcn: starting IPCR
wcn: QMI memory segment ... size=... align=... pa=...
wcn: BDF variant=HW_GK3 (QMI chip=2 board=255 default)
wcn: MHI/QMI/WMI ...
wcn: WMI READY extra_macs=... MAC=... country=CN
wcn: country applied=CN
wcn: radio ready ...
wcn: scan complete seq=1 aps=...
wcn: ap[0] ssid="..." ... mhz=... rssi=... auth=... cipher=...
```

连接 WPA2 网络后出现 `wcn: link up ssid="..."` 与 `wcn: WPA2 connected`。

## 已知边界

- 仅支持 WPA2-PSK/CCMP；开放网络、WPA3/SAE、企业网未实现（沿用 Q8B 栈）。
- 驱动提供原始 802.11 转换后的以太帧队列（`wcn_net_*`）；DHCP/IP 由上层
  网络栈负责，本驱动目前未接 `net.v1` 服务。
- 不支持热拔插（板载模块），失败时按 5 秒退避重启控制器。

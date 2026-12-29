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

镜像通过 profile `user_files` 部署到 SD 卡 FAT 根（在 macOS 读卡器上即
`/Volumes/OA FAT32/etc/...`）；系统内 VFS 把 FAT 分区挂载在 `/fat`，因此
服务与驱动实际访问 `/fat/etc/...`：

```text
/fat/etc/firmware/ath11k/WCN6855/hw2.1/amss.bin
/fat/etc/firmware/ath11k/WCN6855/hw2.1/m3.bin
/fat/etc/firmware/ath11k/WCN6855/hw2.1/board-2.bin   # 仅保留 0108 子系统/regdb 条目的裁剪版
/fat/etc/firmware/ath11k/WCN6855/hw2.1/regdb.bin
/fat/etc/wlan.json                                   # 默认仅 country，可覆盖/自动连接
```

配置由 `components/system/wlan/src/main.c` 通过 VFS 读取 `/fat/etc/wlan.json`，
使用 `components/runtime/runtime-c` 的零堆分配 JSON 解析器解析后，把
`wlan_config_t` 传给驱动；驱动本身不再读取配置文本文件（只读取固件/board
二进制）。JSON 字段均可选：

```json
{
  "ssid": "example",
  "psk": "passphrase-or-64-hex-pmk",
  "country": "CN",
  "width": 20,
  "phy": "he",
  "board": "HW_GK3",
  "mac": "02:11:22:33:44:55"
}
```

- `ssid` / `psk`：同时存在时自动扫描并连接 WPA2-PSK 网络（`psk` 8..63 字符或 64 位十六进制 PMK）。
- `country`：2 位大写国家码；省略则不额外下发 country。
- `width`：`20` / `40` / `80` / `160` MHz 上限，省略默认 `160`。
- `phy`：`he` 或 `vht`，省略默认 `he`。
- `board`：强制 `board-2.bin` variant（`[A-Za-z0-9_-]`，最多 31 字节）。
- `mac`：可选的本地单播 MAC 覆盖（仅当固件只给出生成回退地址时使用）。

配置缺失或只有 `country` 时默认自动扫描并把 AP 列表写入 BOOTLOG。

## 故障根因记录：BHI doorbell 后整机复位

**结论：根因不在 WCN6855 或 PCIe4 驱动参数，而是 metal UEFI loader 跳过了
`ExitBootServices`，固件/QHEE 没有完成 PCIe endpoint inbound DMA 的 OS 交接。**

### 现象与定位

- PCIe4 复位/建链、端点枚举、BAR 分配、软件 reset、BHI 寄存器读写全部成功，
  日志可以稳定走到软件复位完成和 BHI 门铃；写入 BHI TXDB（doorbell）后 `<1ms`
  整机复位，从未出现 `BHI ready`（定位期间临时加入的 marker/SDAM 记录已移除）。
- 关闭 endpoint 的 PCIe bus master（Command.MEMORY/MASTER）后，写 doorbell 不会
  复位，只是 BHI 状态一直为 0/超时。因此触发复位的是 **WCN SBL 通过 BHI 启动后的
  第一次 inbound DMA 读固件**，不是 doorbell 的 outbound MMIO 写本身。
- 历史 A/B（PCIe4 full reset、UEFI reuse、ATU inbound/outbound、DMA 地址
  `0xebc00000`/`0xa0000000`/`0xa0010000`/`0xa1000000`、common/nfa765 固件、
  MSI 开关、延时与日志异步化）都不能消除复位。

### 根因

- `components/boot/boot-sc8280xp/uefi/loader.c` 在提交 `69e896d` 中为了绕过
  USB hc2 键盘/触摸板问题，在 metal 上保留了 UEFI Boot Services，跳过了
  `ExitBootServices`；WLAN 驱动是在此之后才加入的，之前从未在正常 EBS
  启动链下运行过。YiYiYa 的 `boot/uefi/main.c` 同样设置了
  `YIYIYA_KEEP_BS=1`。
- 能正常使用 WLAN 的实现（Linux EFI、Gaokun3 TranquilOS loader、Q8B EwokOS
  loader）全部都会调用 `ExitBootServices`。
- SC8280XP 的 `pcie_smmu@14f80000` 在本地 DTS 中标注为由 QHEE 控制，
  `slbounce`/Secure Launch 也在 `ExitBootServices()` 完成平台交接。跳过 EBS
  时平台仍保持启动期的 PCIe 设备 DMA 所有权/配置，endpoint 发起的第一笔
  inbound DMA 触发平台级错误并整机复位；outbound 的配置空间、BAR、门铃 MMIO
  访问仍然可用，所以表面上 PCIe“已经正常”。
- 因此复制可工作的驱动代码也无法解决：驱动配置相同，但启动交接状态不同。

### 验证

单变量验证只修改 loader 让 metal 调用 `ExitBootServices`，kernel 与驱动代码
（包括仍然使用的 `DevCtl 0x200f`、AER/L1SS/SIDCFG 等配置）保持不变，成功日志：

```text
wcn: firmware loaded bytes=4988928
wcn: software reset begin
wcn: reset cause=...
wcn: reset complete bhi=00000100 bhie=00000224 ...
wcn: RDDM prepared
wcn: BHI ready
wcn: MHI contexts ready
wcn: SBL running ee=1
wcn: downloading AMSS
wcn: AMSS running ee=2
wcn: starting IPCR
wcn: host boot complete
```

继续运行后，同一真机版本完成 QMI/WMI 初始化与扫描：

```text
wcn: QMI memory segment 0 size=690000 type=1 align=800000 pa=a2000000
wcn: QMI memory segment 1 size=39c000 type=4 align=400000 pa=a2800000
wcn: QMI cap chip=18 board=255 num_macs=2 otp=absent/00000000 eeprom_timeout=absent/0
wcn: regdb selected bytes=24310 lookup=bus=pci,vendor=17cb,device=1103,...
wcn: BDF selected bytes=60036 lookup=...
wcn: QMI EEPROM calibration not advertised; using WMI MAC
wcn: M3 loaded /fat/etc/firmware/ath11k/WCN6855/hw2.1/m3.bin bytes=266684
wcn: WMI READY extra_mac_count=1
wcn: WMI READY extra_macs=1 MAC=... country=CN
wcn: WLAN MAC source=deterministic hardware identity seed
wcn: radio ready 7414 ms after the firmware load mac=...
wcn: country applied=CN
wcn: DP RX filter ring=0 pdev=2 rc=0
wcn: scan complete aps=38 reason=0 events=22
wcn: scan complete seq=1 aps=8
wcn: ap[0] ssid="..." ... auth=wpa2-psk cipher=ccmp
```

整机不再复位。由此确认 `DevCtl 0x200f`/AER/L1SS 等与参考实现的差异不是本次
门铃复位的阻塞项；后续如继续对齐参考寄存器，应作为独立改动验证。

### 注意事项

- **metal 启动不得再跳过 `ExitBootServices`**。loader 不再提供保留 Boot
  Services 的开关；EBS 后 UEFI Boot Services（含 ConOut）不再可用，不能再通过
  保留 Boot Services 解决 USB hc2 键盘/触摸板问题，该问题需要在保持 EBS 的前提下
  单独修复。
- 真机已验证到 QMI 校准、M3 加载、WMI ready、country 设置、DP 初始化和周期性
  AP 扫描（日志中 `scan complete aps=38/36/41`）；WPA2 关联需在
  `/fat/etc/wlan.json` 配置 `ssid` 与 `psk` 后实测，不能仅凭扫描成功假定已经
  完成连接。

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
- 驱动通过 `system/wlan` 服务注册 `wlan.v1`/`net.v1`（真机日志
  `[wlan] service online ep=9 net.v1`），原始 802.11 帧转换为以太帧队列
  （`wcn_net_*`）；DHCP/IP 由上层网络栈负责，重启后网络恢复可访问 dev 服务。
- 不支持热拔插（板载模块），失败时按 5 秒退避重启控制器。

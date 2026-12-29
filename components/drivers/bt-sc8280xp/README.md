# bt-sc8280xp — SC8280XP WCN6855 蓝牙驱动

SC8280XP / MateBook E Go 上 WCN6855 的 EL0 `bluetooth.v1` 驱动，通过 QUP0
SE2（GENI UART2）115200 RTS/CTS 完成 QCA H4/HPS UART patch/NVM 下载与 HCI
命令/事件交互。

## 结构

- `src/bt_sc8280xp.c`：GENI UART、QCA UART 下载协议、HCI 初始化与事件轮询。
- GPIO/引脚复用使用 `gpio.v1`（`gpio-sc8280xp`），不再直接映射 TLMM。
- 测试应用 `bt-test`。

## 移植问题与修复

- **QCA NVM 文件头长度偏移**：由 `buf + pos_off` 修正为
  `buf + pos_off - 3`，否则 NVM 解析错误导致下载失败。
- **GPIO 迁移保持原始引脚语义**：
  - `BT_GPIO_EN`（GPIO133）复位脚先写输出电平再切为输出，保留 `drive=7`；
  - UART CTS/RTS/TX/RX（GPIO121..124）切到 `func=1`，CTS pull 值 2、RX pull
    值 3，通过 `gpio_sc8280xp_config_mux()` 保持原始 TLMM 编码。

## 验证

真机测试通过：

```text
[bt-test] ok ready=1 board=0000 product=13 soc=400c1211 rom=201 patch=38e6 addr=02:d5:08:da:e4:5e hci=02:d5:08:da:e4:5e hci_rc=12 cmds=33 events=33 fw=wcnhpbtfw21.tlv nvm=wcnhpnv21g.bin err=
```

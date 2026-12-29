# power-gaokun3 — Huawei MateBook E Go EC 电源驱动

SC8280XP / MateBook E Go（`gaokun3`）的 EL0 `power.v1` 驱动，通过 EC
（TLMM GPIO36 SDA / GPIO37 SCL 的开漏 I2C，地址 `0x38`）采样电池容量、电压、
电流、AC 与充电状态，并校验采样一致性；测试应用 `power-test`。

## 结构

- `src/power_gaokun3.c`：EC 帧协议、电池状态解析、采样一致性检查与
  `power.v1` 接口。
- GPIO 使用 `gpio.v1`（`gpio-sc8280xp`），I2C 使用 `i2c.v1`
  （`i2c-sc8280xp`），不再直接映射 TLMM 或复制 bit-bang I2C。

## 移植问题与修复

- **EC 组合帧传输**：EC 请求需要写 4 字节命令帧后 repeated-start 读取响应，
  原 `i2c.v1` 缺少组合事务；通过新增的 `i2c_transfer()`（`i2c.v1 1.1.0`）
  实现，bus 0 / SDA GPIO36 / SCL GPIO37。
- **EC 使能/电池初始化时序**：`EC_EN_GPIO`（GPIO173）必须保持高电平，不能
  拉低复位 EC；`EC_BAT_INIT_GPIO`（GPIO41）初始为低时需输出高电平并等待，
  使用 `gpio.v1` 的输入/输出接口保持原行为。
- `component.yml` 声明 `requires: [runtime.v1, gpio.v1, i2c.v1]`。

## 验证

真机测试通过（充电状态）：

```text
[power-test] ok ready=1 present=1 ac=1 charging=1 state=2/charging cap=27% 8134mV 5116mA rc=0/0 polls=2 err=
```

RTC（PMK8350/SDAM6）与 VADC/thermal 尚未移植。

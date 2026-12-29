# i2c-sc8280xp — SC8280XP 开漏 GPIO bit-bang I2C 主控制器

Huawei MateBook E Go（`gaokun3` / SC8280XP）的 EL0 `i2c.v1` provider，
基于 `gpio.v1` 用开漏 GPIO bit-bang 实现 7-bit 地址 I2C 主控制器。

## 结构

- `src/i2c_sc8280xp.c`：实现 `i2c_init`、`i2c_write`、`i2c_read`、
  `i2c_write_reg`、`i2c_read_reg` 与 `i2c_transfer`。最多 4 条总线；释放总线
  时将引脚切为输入并启用上拉，拉低时先写输出 0 再切为输出；支持从机时钟
  拉伸（25 ms 超时）和 100 ms 传输超时。NACK 归一化为 `-5`，其他总线错误为
  `-16`，参数错误为 `-22`。
- 依赖 `gpio.v1`（`gpio-sc8280xp`）操作 SDA/SCL，不直接映射 TLMM。

## 移植问题

- **原有多份 bit-bang I2C 实现**：`camera-sc8280xp`（HI846）与
  `power-gaokun3`（EC）原先各自保留 TLMM 映射、延时、起始/停止和 ACK 处理。
  抽取到本组件后，消费者只保留引脚号、目标地址和事务内容。
- **`i2c.v1` 缺少组合传输**：原接口只有独立 read/write/read_reg，无法表达
  “写若干字节 → repeated-start → 读若干字节、中间不发 STOP”。HI846 的
  16-bit 寄存器访问和 EC 4 字节帧都需要这种事务。因此将 `i2c.v1` 升到
  `1.1.0`，在 `i2c.h` 与接口定义中新增通用
  `i2c_transfer(bus, addr, tx, tx_len, rx, rx_len)`；`i2c-esp32` 同步补齐了
  该接口实现以保持跨平台接口一致。
- HI846 使用 bus 0 / SDA GPIO12 / SCL GPIO13；EC 使用 bus 0 / SDA GPIO36 /
  SCL GPIO37（两个消费者位于不同进程，各自持有独立的 bus 状态）。

## 验证

- `power-test`：通过 EC `0x38` 的组合传输采样电池状态，真机
  `[power-test] ok ready=1 present=1 ac=1 charging=1 state=2/charging
  cap=27% 8134mV 5116mA rc=0/0 polls=2 err=`。
- `camera-test`：通过 `i2c_transfer` 访问 HI846 16-bit 寄存器，真机
  `[camera-test] ok ready=1 sensor=1 capture=1 chip=0846 stage=7/streaming ... bytes=1152000 err=`。

# touch-himax — Himax HX83121A SPI6 触摸屏驱动

Huawei MateBook E Go（`gaokun3` / SC8280XP）的 EL0 Himax HX83121A 触摸屏
驱动：SPI6 原始电容帧读取、40×60 基线/CMF/去孤点/质心坐标计算与触摸事件
上报。应用内嵌在 `kernel.elf` 中，验证触摸需要刷写内核并重启。

## 结构

- `src/touch_himax.c`：Himax AHB-over-SPI 协议、帧解析、触摸坐标与事件回调。
- `src/spi6_sc8280xp.c`：QUPv3 SPI6（SE6）与 GCC 时钟/QUP 配置，SPI 引脚
  （154..157）通过 `gpio.v1` 配置为 `func=1`。
- GPIO 使用 `gpio-sc8280xp` 的 `gpio.v1` 与 SC8280XP 扩展；原
  `tlmm_gpio_sc8280xp.c/.h` 已删除。

## 移植问题与修复

- **模式/复位引脚**：GPIO174（MODE）输出低电平选择 SPI 而非 I2C-HID；
  GPIO99（RESET）按面板时序拉低 50 ms 后拉高并等待 200 ms。
- **中断低脉冲过窄**：GPIO175（INT）为低有效开漏信号，每约 8 ms 只拉低约
  25 us；轮询 `gpio_input()` 容易漏掉边沿。驱动配置上拉使空闲电平为高，并
  调用 `gpio_sc8280xp_irq_falling()` 在 TLMM 中启用 raw falling-edge 状态
  锁存（raw_status_en + falling edge）；帧读取以 SPI6 轮询有效帧为主，
  `gpio_sc8280xp_irq_take()` 为同组扩展提供的状态消费接口。
- SPI6 四条引脚通过 `gpio.v1` 配置 `GPIO_FUNC_ALTF1` 和各自上下拉，不再
  依赖本地复制的 TLMM 寄存器实现。

## 验证

新内核重启后启动日志出现 `[touch] raw mode ready`，并能记录到真实触摸坐标
事件，例如：

```text
[touch] down raw=314,196 display=1403,314 pressure=1153
```

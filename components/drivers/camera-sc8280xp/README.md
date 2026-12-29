# camera-sc8280xp — SC8280XP HI846 摄像头驱动

Huawei MateBook E Go（`gaokun3` / SC8280XP）的 EL0 `camera.v1` 驱动：
HI846 传感器（CCI2 位模拟 I2C）+ CAMCC + CSIPHY3/CSID3/VFE3 RDI0 + APPS SMMU，
输出 RAW10 1280x720 图像。

## 结构

- `src/cam_sensor.c`：HI846 寄存器初始化与采集控制，通过 `i2c.v1` 访问传感器。
- `src/cam_hw.c` / `src/cam_rails.c` / `src/cam_cc.c`：CAMSS MMIO、电源、
  时钟与 MCLK 引脚配置。
- GPIO 使用 `gpio.v1`（`gpio-sc8280xp`），传感器与 MCLK 的板级细节保留在
  摄像头驱动中。
- 测试应用 `camera-test`（输出 `/fat/CAMERA_TEST.PPM`）。

## 移植问题与修复

- **移除本地 TLMM/I2C 重复实现**：I2C 迁移到 `i2c.v1`，通过
  `i2c_transfer()` 完成 HI846 16-bit 寄存器所需的写寄存器地址 →
  repeated-start → 读数据事务（bus 0，SDA GPIO12 / SCL GPIO13）。
- **Sensor reset 与 MCLK 引脚**：
  - HI846 reset GPIO15 使用 `gpio.v1` 的输入/输出与上下拉操作；
  - MCLK GPIO17 需要 `func=1`、`drive=2`、不使能 OE，通过
    `gpio_sc8280xp_config_mux(17, 1, 0, 2, 0)` 保持原始配置。
- `camera-sc8280xp` 的 `component.yml` 声明 `requires: [runtime.v1, gpio.v1,
  i2c.v1]`，由 profile 的 direct links 提供 `gpio0`/`i2c0`。

## 验证

真机捕获通过：

```text
[camera-test] ok ready=1 sensor=1 capture=1 chip=0846 stage=7/streaming cap_rc=1152000 mean=147 min=57 max=1009 ppm=0 bytes=1152000 err=
```

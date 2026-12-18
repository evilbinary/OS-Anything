# toolchains/

工具链预设。语言、构建系统、应用框架都是可选的，但**组合必须是真实支持的**，不能假装支持。

| preset | 语言 | 构建 | UI | 定位 |
|---|---|---|---|---|
| `native`（默认） | C11 | yymake | YUI | OS-Anything 原生栈，最快闭环 |
| `mainstream` | C11 | GNU Make | LVGL | 主流 C/嵌入式栈，便于外部贡献 |
| `rust` | Rust | Cargo | Slint | 语言轴的第二选择，内存安全 |
| `arm-none-eabi` | C11 | GNU Make | console | Cortex-M 裸机；目前只接通契约和 plan，构建待实现 |
| `aarch64-none-elf` | C11 | clang + rust-lld | console | ARM64 裸机；`raspi3-qemu` / `raspi5-qemu` 已在 QEMU 验证 |
| `riscv64-none-elf` | C11 | clang + rust-lld | console | RISC-V 64 裸机；`riscv-virt-qemu` 已在 QEMU virt 验证 |
| `x86-64-none-elf` | C11 | clang + rust-lld | console | x86-64 裸机；`x86-64-qemu` 已在 QEMU q35 验证 |
| `x86-none-elf` | C11 | clang + rust-lld | console | x86（i686）裸机；`x86-qemu` 已在 QEMU pc 验证 |
| `xtensa-esp32-elf` | C11 | xtensa-esp32-elf-gcc | console | ESP32 Xtensa LX6 裸机；`esp32-qemu` 已在 Espressif QEMU esp32 验证 |
| `riscv32-esp-elf` | C11 | riscv32-esp-elf-gcc | console | ESP32-C3 RISC-V 32 裸机；`esp32-c3-qemu` 已在 Espressif QEMU esp32c3 验证 |

前三个都是正式 preset；后面几个是 ARM/RISC-V/x86 方向的实验 preset。区别是组件是否已经提供对应模板：

- `sched` / `paging` 提供 `native` + `mainstream` 的 C 模板；
- `sched-rust` / `paging-rust` 提供 `rust` 模板；
- 没有模板的组合会被明确拒绝。

规则：

- `toolchain.yml` 只声明“怎么构建/跑/用哪个 UI”，不写业务逻辑。
- seed 声明 `language` 和 `toolchains`；family 声明它接受哪些 toolchain。
- 三者的交集才是可选组合；没有模板的组合直接拒绝，不静默降级。
- 新增一个 preset，必须同时提供：模板、构建适配器、最小 verify。

```bash
osa toolchains
osa init sched --toolchain mainstream
osa compose profiles/learning-os/system.yml --toolchain native
```

# system/boot/

引导形式（boot provider）。**不是 `components/` 的运行期组件**，而是平台入口契约。

| provider | 架构 | entry | firmware | 产物 |
|---|---|---|---|---|
| `uefi` | x86_64 / arm64 | `pe-coff` | UEFI | `BOOTX64.EFI` / `BOOTAA64.EFI` |
| `multiboot` | x86_64 | `elf` | QEMU | `kernel.elf` |
| `uboot` | arm64 / riscv64 | `fit` | U-Boot | `image.itb` |
| `opensbi` | riscv64 | `sbi` | OpenSBI | `fw_payload.elf` |

`family.yml` 选择 boot form：

```yaml
build:
  kind: boot-image
  boot: uefi
  wiring: ipc
```

规则：

- boot 发生在 init/IPC 之前，所以它不实现运行期 `provides/requires`。
- 不同 boot form 是**入口契约**，不是可互换的服务实现。
- 新增 boot form：在 `system/boot/<id>/boot.yml` 声明，再加 `harness/osa/families/boot_image.py` 的 provider 适配。
- boot provider 不放进 `components/`；组件是运行期服务，boot 是平台入口。

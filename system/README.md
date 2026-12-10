# system/

系统层。不是“一个 OS”，而是：

- `shared/`：跨 family 复用的 ABI、库、驱动、工具；
- `boot/`：引导形式（UEFI / multiboot / U-Boot / OpenSBI），不是运行期组件；
- `families/`：多个 OS 实现，每个实现自己的 boot/kernel/servers/apps。

| family | 定位 | build.kind | 状态 |
|---|---|---|---|
| `sim` | 确定性教学模拟器，5 分钟闭环 | `sim-bundle` | v0.1 |
| `microkernel` | 能力制微内核，QEMU/真机 | `boot-image` | 占位 |
| `monolithic` | 性能/兼容优先 | — | 以后 |
| `unikernel` | 单地址空间，云/嵌入式 | `boot-image` | 以后 |
| `rtos` | 实时，控制/机器人 | `boot-image` | 以后 |

规则：

1. 内核/服务/应用的差异只放在 family 内部。
2. 跨 family 的接口放 `shared/abi/`，不允许 family 私自改 ABI。
3. 新 family 必须通过同一套 contract tests：build、boot、service、capability、verify。
4. 不在 `system/` 里放教学空白；教学空白属于 `components/` 的 `teaching` 段。
5. `family.yml` 必须声明 `build.kind`；harness 按它选 adapter（`sim-bundle`、`boot-image`）。
6. 引导形式放 `system/boot/<id>/boot.yml`，由 `family.build.boot` 选择；不要放进 `components/`。

```bash
osa new-family <name> --base sim
osa verify-family sim
```

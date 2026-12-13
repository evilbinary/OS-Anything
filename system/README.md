# system/

系统层。不是“一个 OS”，而是：

- `shared/`：跨 family 复用的 ABI、库、驱动、工具；
- `platforms/`：机器/板级描述：arch、firmware、boot、设备列表；
- `families/`：多个 OS 实现，每个实现自己的 boot/kernel/servers/apps。

| family | 组合方式 | build.kind | binding | delivery | 状态 |
|---|---|---|---|---|---|
| `sim` | 进程级 | `sim-bundle` | n/a | `process` | stable |
| `unikernel` | 链接级 | `boot-image` | `direct` | `library` | experimental |
| `microkernel` | 服务级 | `firmware-image` | `ipc` | `service` | experimental |
| `monolithic` | 内核内 | `boot-image` | `direct` | `library` | planned |
| `exokernel` | 库级 | `boot-image` | `direct` | `library` | planned |
| `rtos` | 静态任务 | `boot-image` | `direct` | `library` | planned |
| `baremetal` | 单地址空间 | `firmware-image` | `direct` | `library` | experimental |
| `multikernel` | 多核消息 | `boot-image` | `message-passing` | `service` | planned |
| `hypervisor` | VM | `vm-image` | `vm` | `module` | planned |
| `wasm` | WASM 模块 | `wasm-bundle` | `wasm-import` | `module` | planned |
| `distributed` | 多节点 RPC | `cluster-bundle` | `rpc` | `process` | planned |

规则：

1. 内核/服务/应用的差异只放在 family 内部。
2. 跨 family 的内核接口放 `shared/abi/`，硬件驱动协议放 `shared/drivers/`；不允许 family 私自改 ABI。
3. 新 family 必须通过同一套 contract tests：build、boot、service、capability、verify。
4. 不在 `system/` 里放教学空白；教学空白属于 `components/` 的 `teaching` 段。
5. `family.yml` 必须声明 `build.kind`；harness 按它选 adapter（`sim-bundle`、`boot-image`、`firmware-image`、`vm-image`、`wasm-bundle`、`cluster-bundle`）。
6. 引导形式放 `components/boot/boot-*`（`role: boot`），由 `family.build.boot` 选择。

```bash
osa new-family <name> --base sim
osa verify-family sim
```

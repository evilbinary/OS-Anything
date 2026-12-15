# system/shared/

跨 family 复用层。这里的东西不应该知道具体是哪个 family。

| 目录 | 放什么 |
|---|---|
| `abi/` | 内核/系统级 YAML 接口契约：`kernel.v1.yml`、`sched.v1.yml`、`vm.paging.v1.yml`、`process.v1.yml` 等 |
| `drivers/` | 硬件驱动协议：`serial.v1.yml`、`irq-controller.v1.yml`、`timer.v1.yml`；块设备 ABI 在 `abi/block.v1.yml`，后续 driver 接口拆为 `block-driver.v1` |
| `libs/` | 公共库标准：`libc/libc.v1.yml` 定义 freestanding `mem*`/`str*` ABI 与约束；实现放 `components/` |
| `tools/` | 构建、镜像、mkfs、qemu 脚本 |

规则：

- `abi/` 是契约，破坏性变更必须升 major；每个接口必须有 YAML 定义。
- `libs/` 是公共库标准（YAML），不是实现；实现放 `components/`，例如 `runtime-c`。
- family 不能改 `abi/`，只能实现或消费。
- `drivers/` 只依赖 `abi/` 和能力接口，不依赖某个 family 的内核。
- `tools/` 不包含教学逻辑；教学逻辑在 `harness/teach/`。

# system/shared/

跨 family 复用层。这里的东西不应该知道具体是哪个 family。

| 目录 | 放什么 |
|---|---|
| `abi/` | YAML 接口契约：`sched.v1.yml`、`vm.paging.v1.yml`、`block.v1.yml`、`fs.v1.yml` |
| `libs/` | libc、liboa、libgui、libknow 等公共库 |
| `drivers/` | 可被多个 family 复用的用户态驱动 |
| `tools/` | 构建、镜像、mkfs、qemu 脚本 |

规则：

- `abi/` 是契约，破坏性变更必须升 major；每个接口必须有 YAML 定义。
- family 不能改 `abi/`，只能实现或消费。
- `drivers/` 只依赖 `abi/` 和能力接口，不依赖某个 family 的内核。
- `tools/` 不包含教学逻辑；教学逻辑在 `harness/teach/`。

# docs/system/

`microkernel` family 的深设计（`ASSEMBLY.md` 为跨 family 的通用组件装配模型）。
这里的文档不描述整个 OS-Anything，只描述一个 family 或通用装配规则。

| 文件 | 内容 |
|---|---|
| `KERNEL.md` | 能力制微内核：对象、能力、IPC、调度、内存、HAL、驱动模型 |
| `HARDWARE.md` | 硬件适配：引导路径、支持分级、驱动路线、移植清单 |
| `PROTOCOL.md` | in-OS Agent 协议（`oa/0`）：能力、租约、证据、审计 |
| `DEVELOP.md` | 如何开发 service 组件和 system 组件：manifest、自动依赖、profile、磁盘与验证 |
| `DRIVER.md` | 驱动开发 skill：EL0 用户态驱动的接口、binding、驱动、libuser 客户端、服务、profile 接线与验证 |
| `SERVICE.md` | service 核心设计：注册表、cap/bind、wire、server dispatch |
| `BINDING.md` | Interface 标准、Binding 规范、具体实现与语言后端生成器的边界约定 |
| `ASSEMBLY.md` | 通用组件装配：domain / instance / link、binding 推导、内核与运行形态配置 |
| `COMPOSITION.md` | 组件装配、cap 获取、direct/ipc/syscall 调用时序 |

规则：

- 其他 family（`sim`、`unikernel`、`RTOS`）各写各的，不共用这里的实现细节。
- 跨 family 的内核接口放 `system/shared/abi/`，硬件驱动协议放 `system/shared/drivers/`，不放这里。
- 文档里的 `seed` 一词若出现，指教学单元；内核本身属于 `system/families/microkernel/`。

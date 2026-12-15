# system/shared/include/

跨组件共享的 C ABI / binding 契约头文件，和 `system/shared/{abi,drivers,bindings}`
中的 YAML 契约一一对应：

- `block.h`：`block.v1` 公共设备句柄 API；
- `block_driver.h`：驱动适配 ops 与 binding glue 声明（内部 C 契约，不是新的 YAML interface）；
- `block_ipc.h`：`block.ipc` 协议常量。

组件只能依赖这里的契约头；runtime、service、driver 不互相 include 内部头文件。

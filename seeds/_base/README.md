# seeds/_base/

所有 seed 共享的最小底座：

- 启动/串口/时钟/panic；
- 最小测试框架；
- 确定性事件 trace；
- `osa` 需要的构建入口。

它不是教学 seed，不提供领域概念，也不该被学习者修改。

规则：

- `_base` 只依赖 `system/shared/abi/`；
- 领域 seed 只实现自己的空白，不复制 `_base`；
- `_base` 的破坏性变更要同步所有 seed。

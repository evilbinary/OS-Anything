# components/_base/

所有可教学组件共享的最小脚手架：

- 启动/串口/时钟/panic；
- 最小测试框架；
- 确定性事件 trace；
- `osa` 需要的构建入口。

它不是组件，没有 `component.yml`，也不该被学习者修改。

规则：

- `_base` 只依赖 `system/shared/abi/`；
- 领域组件只实现自己的空白，不复制 `_base`；
- `_base` 的破坏性变更要同步所有可教学组件。

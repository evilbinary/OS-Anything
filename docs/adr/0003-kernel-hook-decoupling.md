# ADR 0003: 内核与 personality 的钩子解耦

- 状态：已接受（implemented）
- 日期：2026-12-31
- 范围：monolithic / `kernel-pro` 及其上层服务组件

## 背景

`kernel-pro` 曾通过 weak 符号直接调用 `mono_posix_*`、`mono_syscall_*` 等具体
组件符号，还直接 includes `futex.h` 并调用 `futex_init`、`futex_wake_expired`、
`futex_remove_pid`。这带来几个问题：

- 内核入口依赖具体 personality，无法独立替换 syscall/POSIX/futex 实现；
- 组件依赖关系隐含在链接器 weak 符号中，源码和 manifest 看不出真实边界；
- 多个模块需要共享 IRQ 结束、timer tick、进程退出等生命周期时，容易把策略写进
  内核或使用单槽位接口造成互相覆盖；
- 上层服务无法在不修改内核代码的情况下扩展。

## 决策

采用 **依赖倒置（DIP）+ 控制反转（IoC）+ 钩子/回调注册（Hook/Callback）**
模式，必要时使用多槽位 handler 列表作为轻量 **notifier chain**：

1. **内核只依赖通用接口**
   - `kernel-pro` 只保留调度、trap/IRQ、基础内存/地址空间职责；
   - 通过 `syscall.v1`、`irq.v1`、`timer.v1`、`process-mt.v1` 等通用接口协作；
   - 不再依赖 `mono.syscall.v1`、`mono.posix.v1`、`futex.v1`，不出现具体
     personality 的 include、weak 声明或符号引用。

2. **服务在初始化时注册回调**
   - `oa_subsystem_init()` 提供通用子系统初始化入口，由 personality 提供 strong
     实现（例如 `syscall-mono-posix` 转发到 `mono_posix_init`）；
   - `irq_set_end_hook()` 注册 IRQ 分发结束后的 frame 回调，由
     `mono_posix_init()` 注册异步信号帧注入；
   - `timer_add_handler()` 允许 POSIX timer 与 futex 超时等多个消费者注册 tick；
     保留 `timer_set_handler()` 兼容旧单槽位调用；
   - `process_mt_add_cleanup_hook()` 允许 futex 与 POSIX 资源等注册进程退出清理；
     保留 `process_mt_set_cleanup_hook()` 兼容旧调用；
   - `process_mt_add_lifecycle_hook()` 提供进程/线程生命周期事件（create/fork/
     remove/exit/parent-status/thread-copy/thread-exit），由上层 `syscall-mono` 注册
     signal 状态维护和 `SIGCHLD` 转发，`process-mt` 不依赖 `signal-mt.v1`。

3. **生命周期由通用层触发**
   - SVC：`kernel-pro` 只调用 `syscall_init/dispatch/take_switch_frame`；
     `syscall-mono` 实现 `syscall.v1` 并注册核心 handler；
   - IRQ：`irq_dispatch(irq)` 处理设备 handler；调度完成确定最终 frame 后调用
     `irq_dispatch_end(irq, frame)`，触发已注册的 end hook；
   - timer：`timer_tick()` 统一驱动单槽位 handler 和已注册的 handler 列表；
   - 进程退出：`process-mt` 在退出清理点依次执行单槽位和已注册的 cleanup hook。

4. **策略留在所属组件**
   - `syscall-mono` 负责 syscall 表、futex 初始化/超时唤醒/进程清理，以及通过
     process-mt 生命周期 hook 维护 signal 状态生命周期和 `SIGCHLD` 转发；
   - `syscall-mono-posix` 负责 POSIX syscall、timer/IRQ hook、异步信号投递；
   - `process-mt` 不依赖 `signal-mt.v1` 或 `futex.v1`；
   - `signal-mt` 仅维护信号状态，不操作 trap frame；
   - `futex` 仅维护等待队列；
   - `kernel-pro` 不认识上述任何具体策略。

5. **契约与文档约束**
   - 新增 hook 时同时提供 ABI/接口说明与单测；
   - 源码契约测试应检查 `kernel-pro` 不包含 `mono_*`、`futex_*` 等具体依赖；
   - 需要多消费者时使用 `*_add_handler`/`*_add_*_hook` 列表并保留旧单槽位 API，
     不把新策略写回内核入口。

## 结果

- `kernel-pro` 可以独立替换 syscall/POSIX/futex 组件；
- 新 personality 只需在初始化阶段注册 hook，不修改内核代码；
- 依赖关系显式、可测试，组件职责边界清晰；
- 代价是增加少量通用 hook/注册 API，并需要维护单槽位与多槽位兼容语义。

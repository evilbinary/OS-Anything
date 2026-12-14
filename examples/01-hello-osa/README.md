# 01 · Hello OS-Anything

## 1. 这个例子证明什么

先确认本机环境、仓库契约和可教学组件都能被 `osa` 识别。它不构建镜像，只建立后续示例的共同基线。

## 2. 前置条件

- 在仓库根目录执行
- Python 与 `harness/` 可用
- 已安装所选工具链（至少 native）

## 3. 一条复现命令

```bash
osa doctor
osa status
osa interfaces
osa components
osa seeds
```

如果 `osa` 不在 PATH，使用：

```bash
PYTHONPATH=harness python -m osa doctor
```

## 4. 预期输出

- `doctor`：环境 `ready`
- `interfaces`：当前 34 个接口，包含 `sched.v1`、`fs.v1`、`ipc.v1`、`smp.v1`
- `components`：组件清单，包含 `sched`、`paging`、`kernel`、`kernel-posix`、`microkernel`
- `seeds`：`sched`、`paging`、`sched-rust`、`paging-rust`

具体计数会随仓库增长变化；以 `docs/STATUS.md` 为准。

## 5. 对应 ABI / 组件 / binding

- ABI：`sched.v1`、`vm.paging.v1`、`kernel.v1` 等
- binding：本示例只读元数据，不涉及构建

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `osa: command not found` | 使用 `PYTHONPATH=harness python -m osa ...` |
| `doctor` 不是 ready | 按提示安装缺失工具链 |
| 组件/接口数量不符 | 先更新到最新提交，再运行 |

下一步：[02-first-seed](../02-first-seed/README.md)。

# 14 · B′ binding 生成器

## 1. 这个例子证明什么

同一份 interface YAML 可以生成 server dispatch、wire codec 和 client stub；生成文件与 YAML 保持同步，避免手写消息布局。

## 2. 前置条件

- `PYTHONPATH=harness`
- 已完成 [10-microkernel](../10-microkernel/README.md) 或 [11-unikernel](../11-unikernel/README.md)

## 3. 一条复现命令

```bash
export PYTHONPATH=harness

python -m osa.bindings --list

python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind dispatch \
  --check components/system/vfs/src/fs_ipc_dispatch.generated.h

python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind codec \
  --check components/runtime/libuser/backend/ipc/include/fs_ipc_wire.generated.h

python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind client \
  --check components/runtime/libuser/backend/ipc/include/fs_ipc_client.generated.h

python -m osa.bindings system/shared/bindings/ping.echo.ipc.yml
```

## 4. 预期输出

```text
ok: components/system/vfs/src/fs_ipc_dispatch.generated.h
ok: components/runtime/libuser/backend/ipc/include/fs_ipc_wire.generated.h
ok: components/runtime/libuser/backend/ipc/include/fs_ipc_client.generated.h
```

`ping.echo.ipc.yml` 会生成带 string 参数/返回值的 C client。

## 5. 对应 ABI / 组件 / binding

- 接口：`fs.v1`
- binding：`ipc`（`direct` / `syscall` 也支持 C client）
- 生成器：`harness/osa/bindings.py`
- 模式：`--kind dispatch|codec|client`
- 预留：`rpc`、`wasm`、`message-passing`、Rust

## 6. 常见失败与延伸阅读

| 现象 | 检查 |
|---|---|
| `out of date` | YAML 改了但没重新生成 |
| `reserved` | 该 binding/语言还没实现 |
| `unsupported scalar type` | 参数类型不在支持列表 |

参考：`system/shared/bindings/README.md`、`docs/adr/0001-function-call-bindings.md`。

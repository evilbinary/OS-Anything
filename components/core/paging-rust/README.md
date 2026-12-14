# paging-rust

同一个 `vm.paging.v1` 接口的 Rust 实现。

- `language: rust`
- `toolchains: [rust]`
- `targets: [host]`
- baseline：`src/vm.rs`（FIFO）
- default：`solutions/lru.rs`（LRU）

## 构建

```bash
cargo build --release
./target/release/paging-rust --workload hot-cold --seed 1 --json
```

## C ABI

`src/kernel.rs` 用 `#[no_mangle] extern "C"` 导出与 C 版一致的：

```c
vm_init
vm_handle_page_fault
vm_on_access
vm_release_frame
vm_set_eviction
vm_take_evicted
```

Cargo 同时构建 `staticlib`/`rlib`，供 C 或 Rust 内核链接。ABI 行为测试：

```bash
cargo test
```

## 教学

与 C 版 `paging` 相同：

| 测试 | 工作负载 | 预算 |
|---|---|---|
| correctness | sequential | 所有访问都有结果 |
| sequential | sequential | `fault_rate <= 0.40` |
| hot-cold | hot-cold | `fault_rate <= 0.30` |
| random | random | `fault_rate <= 0.10` |

FIFO baseline 3/4，LRU 4/4。

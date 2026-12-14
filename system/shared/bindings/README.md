# Bindings

B′ binding declarations.  An interface YAML describes the function-call ABI;
this directory describes how a binding reaches an implementation.

Current scope:

- `fs.ipc.yml` — `fs.v1` IPC opcode/handler table.  `harness/osa/bindings.py`
  generates `components/system/vfs/src/fs_ipc_dispatch.generated.h`.
- `ping.direct.yml` / `ping.ipc.yml` / `ping.syscall.yml` — generator
  conformance fixtures for the three implemented bindings.
- Binding modes: `direct`, `ipc`, `syscall`.  Reserved: `rpc`, `wasm`,
  `message-passing`, `vm`, `wasm-import`.
- Languages/toolchains: C implemented; Rust reserved.
- Regenerate/check:

```bash
PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind dispatch \
  --output components/system/vfs/src/fs_ipc_dispatch.generated.h
PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind dispatch \
  --check components/system/vfs/src/fs_ipc_dispatch.generated.h
PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/ping.ipc.yml
```

Next steps: generate client stubs with string/pointer argument annotations;
add direct binding metadata for the same interface; add Rust backend.

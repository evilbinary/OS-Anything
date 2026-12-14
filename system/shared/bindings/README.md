# Bindings

B′ binding declarations.  An interface YAML describes the function-call ABI;
this directory describes how a binding reaches an implementation.

Current scope:

- Binding modes: `direct`, `ipc`, `syscall`.  Reserved: `rpc`, `wasm`,
  `message-passing`, `vm`, `wasm-import`.
- Languages/toolchains: C implemented; Rust, C++, Python and Zig reserved.
- Argument annotations: scalar words, `string` (NUL-terminated, bounded by
  `max`) and `bytes` (bounded by `max`, length taken from `len_arg`).
- Generated artifacts:
  - `--kind client` — full client functions for a binding.
  - `--kind dispatch` — IPC opcode → handler table.
  - `--kind codec` — IPC wire helpers plus request encoders/decoders.
- `fs.ipc.yml` is the wire source of truth for `fs.v1`:
  - `components/system/vfs/src/fs_ipc_dispatch.generated.h`
  - `components/runtime/libuser/backend/ipc/include/fs_ipc_wire.generated.h`
- `ping.direct.yml` / `ping.ipc.yml` / `ping.echo.ipc.yml` /
  `ping.syscall.yml` — generator conformance fixtures, including string
  request/response.

Regenerate/check:

```bash
PYTHONPATH=harness python -m osa.bindings --list

PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind dispatch \
  --output components/system/vfs/src/fs_ipc_dispatch.generated.h
PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind dispatch \
  --check components/system/vfs/src/fs_ipc_dispatch.generated.h

PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind codec \
  --output components/runtime/libuser/backend/ipc/include/fs_ipc_wire.generated.h
PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind codec \
  --check components/runtime/libuser/backend/ipc/include/fs_ipc_wire.generated.h

PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/ping.echo.ipc.yml
```

`fs.c` and `system/vfs` include the generated wire header; the dispatch table
is generated separately.  No hand-written `switch (label)` remains in the VFS
service.  Next steps: direct binding metadata for the same interface, pointer
lifetime annotations, and a Rust backend.

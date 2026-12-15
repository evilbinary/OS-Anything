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
  - `--kind client` — full client functions.  With a `policy:` block, the
    generator emits the public `fs_*` calls including path normalization,
    chunked transfers and reconnect-aware transport.
  - `--kind dispatch` — IPC opcode → handler table.
  - `--kind codec` — IPC wire helpers plus request encoders/decoders.
- `fs.ipc.yml` is the wire source of truth for `fs.v1`:
  - `components/system/vfs/src/fs_ipc_dispatch.generated.h`
  - `components/runtime/libuser/backend/ipc/include/fs_ipc_wire.generated.h`
  - `components/runtime/libuser/backend/ipc/include/fs_ipc_client.generated.h`
- `block.ipc.yml` is the wire source of truth for `block.v1` IPC:
  - `components/services/block/src/block_ipc_dispatch.generated.h`
  - `components/runtime/libuser/backend/ipc/include/block_ipc_wire.generated.h`
  - `components/runtime/libuser/backend/ipc/include/block_ipc_client.generated.h`
  - `cap` argument type maps to `msg->cap`; block.c keeps the stateful
    SHM/attach/retry transport and the generated client covers request words/cap.
- Client policy annotations:
  - `transport` — function that performs one IPC call (`fs_call`).
  - `normalize` / `path_size` / `fits` — path normalization and capacity check.
  - result kinds — `word`, `status`, `fields`, `read`, `write`, `dirent`.
  - `extra_params` — client-only parameters such as output buffers.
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
  system/shared/bindings/fs.ipc.yml --kind client \
  --output components/runtime/libuser/backend/ipc/include/fs_ipc_client.generated.h
PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/fs.ipc.yml --kind client \
  --check components/runtime/libuser/backend/ipc/include/fs_ipc_client.generated.h

PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/ping.echo.ipc.yml
```

`fs.c` includes the generated client and wire headers; the dispatch table is
generated separately.  No hand-written `switch (label)` or chunk loop remains
in `fs.c`, and per-operation path normalization is emitted from the policy —
only cwd bookkeeping, transport and the ops adapter stay hand-written.  Next
steps: direct binding metadata for the same interface, pointer lifetime
annotations, and a Rust backend.

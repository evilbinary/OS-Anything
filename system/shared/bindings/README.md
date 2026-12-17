# Bindings

B′ binding declarations.  An interface YAML describes the function-call ABI;
this directory describes how a binding reaches an implementation.

## Interface / Binding convention

- See [`docs/system/BINDING.md`](../../../docs/system/BINDING.md).
- Each `*.yml` here is a `kind: Binding` spec for exactly one existing
  `kind: Interface` standard (`interface: block.v1` etc.).
- `id` must equal the filename stem; filename/id must be
  `<interface-base>.<binding>[.<variant>]` (e.g. `block.ipc.yml`,
  `fs.ipc.yml`, `ping.echo.ipc.yml`), and must contain the declared
  `binding` type segment (`direct` / `ipc` / `syscall` / `rpc`).
- The Interface YAML is the language/binding-neutral standard; concrete
  implementations only declare `provides` / `requires` and obey that
  standard. Binding specs + language backends generate the binding call
  implementation (C/Rust/...) from `(Interface YAML, Binding YAML,
  AssemblyPlan)`.
- Do not add per-device Python generators or binding/codegen metadata fields
  to component manifests. The checker validates binding schema, naming,
  interface references, and binding operation definitions via `osa validate`
  and `osa run --all`.

Current scope:

- Binding modes: `direct`, `ipc`, `syscall`, `rpc`.  Reserved: `wasm`,
  `message-passing`, `vm`, `wasm-import`.
- Languages/toolchains: C implemented; Rust, C++, Python and Zig reserved.
- Argument annotations: scalar words, `string` (NUL-terminated, bounded by
  `max`) and `bytes` (bounded by `max`, length taken from `len_arg`).
- Generated artifacts:
  - `--kind client` — full client functions.  With a `policy:` block, the
    generator emits the public `fs_*` calls including path normalization,
    chunked transfers and reconnect-aware transport.
  - `--kind dispatch` — IPC opcode → handler table, or RPC opcode decoder/handler/encoder dispatcher.
  - `--kind codec` — IPC/RPC wire helpers plus request encoders/decoders.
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
- `display.ipc.yml` is the wire source of truth for `display.v1` IPC:
  - `components/system/display/src/display_ipc_dispatch.generated.h`
  - `components/runtime/libuser/backend/ipc/include/display_ipc_wire.generated.h`
  - `components/runtime/libuser/backend/ipc/include/display_ipc_client.generated.h`
  - `display.c` keeps the per-process handle table and decodes the packed
    `display_info_t` reply fields; `display.direct.yml` covers the internal
    service-to-driver direct binding.
- `net.ipc.yml` is the wire source of truth for `net.v1` IPC:
  - `components/system/net/src/net_ipc_dispatch.generated.h`
  - `components/runtime/libuser/backend/ipc/include/net_ipc_wire.generated.h`
  - `components/runtime/libuser/backend/ipc/include/net_ipc_client.generated.h`
  - `net.c` keeps the per-process handle table and attaches one 4 KiB SHM
    page for raw Ethernet frames and info/stats arrays.
- Client policy annotations:
  - `transport` — function that performs one IPC call (`fs_call`).
  - `normalize` / `path_size` / `fits` — path normalization and capacity check.
  - result kinds — `word`, `status`, `fields`, `read`, `write`, `dirent`.
  - `extra_params` — client-only parameters such as output buffers.
- `ping.direct.yml` / `ping.ipc.yml` / `ping.echo.ipc.yml` /
  `ping.syscall.yml` / `ping.rpc.yml` — generator conformance fixtures,
  including string request/response.
- `rpc.h` defines `oa_rpc_transport_ops_t` and the in-process loopback
  transport.  RPC `*.rpc.yml` operations serialize scalars as little-endian
  `u64` and string/bytes as `u32` length + bytes; pointers and local caps are
  rejected.  The generated client exposes `<prefix>_bind(ops, conn, timeout)`
  and the generated dispatcher is `int <prefix>_dispatch(op, req, req_len,
  resp, resp_cap, resp_len)`.  Transport/address are selected by
  `assembly.links[].binding: rpc` or a `remote` domain.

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

PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/ping.rpc.yml --kind client

PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/ping.rpc.yml --kind dispatch

PYTHONPATH=harness python -m osa.bindings \
  system/shared/bindings/ping.rpc.yml --kind codec
```

`fs.c` includes the generated client and wire headers; the dispatch table is
generated separately.  No hand-written `switch (label)` or chunk loop remains
in `fs.c`, and per-operation path normalization is emitted from the policy —
only cwd bookkeeping, transport and the ops adapter stay hand-written.  Next
steps: direct binding metadata for the same interface, pointer lifetime
annotations, and a Rust backend.

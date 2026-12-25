# identity-qemu

ARM64 微内核 QEMU 验证 profile：EL0 拉起 `service` / `console`，由嵌入式 `identity-selftest` 运行 Phase 1 `identity` / `policy` / `audit` 核心闭环。

## 验证

```bash
PYTHONPATH=harness python -m osa test --component policy
PYTHONPATH=harness python -m osa test --component audit
PYTHONPATH=harness python -m osa test --component identity
PYTHONPATH=harness python -m osa run --system identity-qemu --quiet
```

`verify-image` 断言 20 条串口输出，包括：

- `[identity-selftest] default-admin ok=1`
- `login-fail` / `admin-login` / `create-user` / `admin-policy`
- `alice-login` / `standard-denied` / `self-pin` / `pin-change-relogin`
- `lock-unlock` / `guest` / `audit` / `done ok=1`
- 审计 JSONL 行（`[identity-audit] {...}`）及 `"reason":"policy_denied"`

## 范围

本 profile 验证身份/策略/审计核心逻辑与微内核 EL0 兼容性，不包含内核 `process.uid`、VFS DAC、xserver owner、login manager setuid/cap 丢弃等 Phase 2 强制隔离（见 `docs/system/IDENTITY.md`）。

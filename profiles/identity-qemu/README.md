# identity-qemu

ARM64 微内核 QEMU 验证 profile：EL0 拉起 `service` / `console`，由嵌入式 `identity-selftest` 运行 Phase 1 `identity` / `policy` / `audit` 核心闭环。

## 验证

```bash
PYTHONPATH=harness python -m osa test --component policy
PYTHONPATH=harness python -m osa test --component audit
PYTHONPATH=harness python -m osa test --component identity
PYTHONPATH=harness python -m osa run --system identity-qemu --quiet
```

`verify-image` 断言 24 条串口输出，包括：

- `[identity-selftest] default-admin ok=1`
- `login-fail` / `admin-login` / `create-user` / `admin-policy`
- `alice-login` / `standard-denied` / `self-pin` / `pin-change-relogin`
- `lock-unlock` / `guest` / `audit` / `services` / `process-uid` / `login-spawn` / `done ok=1`
- `[identity-userprobe] uid=1001 cap=1 setuid_deny=1 kill_deny=1 spawn_deny=1 ps_uid=1 ok=1`
- 审计 JSONL 行（`[identity-audit] {...}`）及 `"reason":"policy_denied"`

## 范围

本 profile 验证身份/策略/审计核心逻辑、微内核 EL0 兼容性与进程隔离闭环：

- EL0 `identity` / `policy` / `audit` 独立服务进程（`MK_EP_IDENTITY=15`、`MK_EP_POLICY=16`、`MK_EP_AUDIT=17`），通过紧凑 `oa_auth_wire` IPC 完成认证、会话、账号管理（session 绑定内核 sender uid）、policy check、audit emit/count/last
- `fork` 后 `getuid/setuid`、非 root `setuid(0)` 拒绝、`setuid` 丢弃 root caps
- root 身份认证后通过 `mk_spawn_user` 以目标 uid + 最小 endpoint cap 拉起 `userprobe`
- 非 root 进程持有 console cap 可输出，但 `setuid(0)`、`kill(root)`、`spawn_user` 均被拒绝

仍待后续：`/system/users.json` VFS 持久化、专用 login/session manager 服务、service manager `authorize` 的 rights/uid/session 检查、ACL/MAC 后端等（见 `docs/system/IDENTITY.md`）。

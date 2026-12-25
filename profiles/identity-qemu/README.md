# identity-qemu

ARM64 微内核 QEMU 验证 profile：EL0 拉起 `service` / `console`，由嵌入式 `identity-selftest` 运行 Phase 1 `identity` / `policy` / `audit` 核心闭环。

## 验证

```bash
PYTHONPATH=harness python -m osa test --component service
PYTHONPATH=harness python -m osa test --component policy
PYTHONPATH=harness python -m osa test --component audit
PYTHONPATH=harness python -m osa test --component identity
PYTHONPATH=harness python -m osa run --system identity-qemu --quiet
```

`verify-image` 断言 28 条串口输出，包括：

- `[identity-selftest] default-admin ok=1`
- `login-fail` / `admin-login` / `create-user` / `admin-policy`
- `alice-login` / `standard-denied` / `self-pin` / `pin-change-relogin`
- `lock-unlock` / `guest` / `audit` / `services` / `storage` / `home` / `login-manager` / `process-uid` / `login-spawn` / `done ok=1`
- `[identity-userprobe] uid=1001 cap=1 setuid_deny=1 kill_deny=1 spawn_deny=1 ps_uid=1 auth=1 ok=1`
- 审计 JSONL 行（`[identity-audit] {...}`）及 `"reason":"policy_denied"`

## 范围

本 profile 验证身份/策略/审计核心逻辑、微内核 EL0 兼容性与进程/文件/登录会话隔离闭环：

- EL0 `vfs`（ramfs/块设备）与 `identity` / `policy` / `audit` / `login` 独立服务进程（`MK_EP_IDENTITY=15`、`MK_EP_POLICY=16`、`MK_EP_AUDIT=17`、`MK_EP_LOGIN=18`），通过紧凑 `oa_auth_wire` IPC 完成认证、会话、账号管理（session 绑定内核 sender uid）、policy check、audit emit/count/last
- `/system/users.json` VFS 持久化：identity 服务创建/更新用户后写 JSON（仅 salt/hash/iters）、chmod 0600；`RELOAD` 从 VFS 重新加载后认证持久化用户；`storage` 检查文件内容与权限；`home` 校验 `/users/<name>`、`Files`、`config.json` 的 owner/mode
- EL0 login/session manager：认证、`mk_spawn_user` 以目标 uid+最小 cap 启动用户应用、单会话占用拒绝、锁屏/解锁/注销与按 uid 进程清理、状态查询；PEP 审计事件经 audit 服务记录
- `fork` 后 `getuid/setuid`、非 root `setuid(0)` 拒绝、`setuid` 丢弃 root caps
- root 身份认证后通过 `mk_spawn_user` 以目标 uid + 最小 endpoint cap 拉起 `userprobe`
- 非 root 进程持有 console/service cap 可输出并申请 service cap，但 `setuid(0)`、`kill(root)`、`spawn_user` 均被拒绝；通过 service manager 验证 uid=1001 申请 identity BASIC 成功、ADMIN 拒绝，policy 拒绝，audit BASIC 成功、ADMIN 拒绝，login BASIC 成功（`auth=1`）；`ps` 输出 UID 列且探测进程验证 `ps_uid=1`

仍待后续：VFS ext2 inode uid 映射、桌面登录/锁屏 UI 接入与多用户窗口切换、auth 服务 handler 级操作/session/role 校验、ACL/MAC 后端等（见 `docs/system/IDENTITY.md`）。

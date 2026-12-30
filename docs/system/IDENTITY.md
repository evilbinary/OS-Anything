# Identity / Policy / Audit 最小设计

- 日期：2026-12-25
- 状态：Phase 1–3 核心已实现（Phase 1 核心 + Phase 2 进程/文件/窗口强制隔离 + Phase 3 EL0 identity/policy/audit 服务、login/session manager、用户 home `/users` 磁盘持久化、账号种子/运行期 `/etc/users.json` 分离、服务 endpoint rights/service manager `authorize`、ext2 inode uid/mode/chmod/chown、yui-shell 桌面 uid=1000 会话与多用户锁屏/头像/解锁/注销/切换 UI；QEMU `identity-qemu` 验证。待实现：启动前图形登录界面、ACL/MAC 与多会话保活）
- 关联组件：`components/services/identity`、`components/services/policy`、`components/services/audit`、`components/kernel/cap`
- 关联约束：进程按 uid 隔离；JSON UI 不写样式；跨微内核/POSIX/direct 形态

---

## 1. 目标与非目标

### 目标

1. 明确 `identity`、`policy`、`audit` 三个组件的边界，不相互混杂。
2. 与进程 uid 隔离配合，做到真正的本地多用户：
   - 每个进程有 `uid`，`fork/exec` 继承，只有 root 可以 `setuid`。
   - 用户私有文件、配置、进程、窗口按 uid 检查。
3. 首期实现尽量小：
   - 账号和 PIN 登录
   - 登录、锁屏、切换用户（同一时间一个前台会话）
   - 管理员/标准用户/访客
   - 任务、窗口、设置、Store 的基本权限
   - 最小审计日志
4. 同一套 API 适配不同内核形态：
   - 微内核：三个组件作为 root 用户态服务，cap 继续由内核强制
   - 单内核/POSIX：三个组件作为内核内服务或 root 服务，映射到 uid/gid
   - direct/unikernel：只支持单用户/逻辑模式，明确不支持进程级多用户隔离
5. 定义统一的授权决策契约（`authz`: allow/deny/abstain + 可插拔后端），明确 DAC/ACL/RBAC/MAC/cap 各自的强制点；不把认证与所有授权模型混进 `identity`。

### 非目标（首期不做）

- 不做 PAM/LDAP/网络账号
- 不做文件加密、磁盘加密
- 不做 SELinux/ACL 完整实现与细粒度 capability 策略语言（首期只定义 authz 契约和后端接口，DAC/RBAC-lite/cap 落地）
- 不做后台多会话同时保活（快速用户切换放第二阶段）
- 不做资源配额（CPU/内存/磁盘限额放第二阶段）
- 不做完整防篡改审计/远程日志

---

## 2. 三个组件一句话职责

| 组件 | 回答的问题 | 拥有的数据 | 产出 |
|---|---|---|---|
| `identity` | 你是谁？有没有登录？ | 账号、PIN hash、角色、会话表 | `oa_principal_t` / `session_id` / `uid` |
| `policy` | 你允许做这个操作吗？ | authz 核心、内置 RBAC-lite 规则表、可插拔后端注册；可选 `/system/policy.json` | `allow / deny / abstain + reason` |
| `audit` | 刚刚发生了什么？ | 只追加的审计日志 | 事件记录 / 查询结果 |

记忆：

- `identity` = 身份证 + 门禁发卡
- `policy` = 门禁规则
- `audit` = 监控录像

---

## 3. 组件依赖关系

```text
                     process / kernel
                   (uid 存储、继承、setuid)
                          ▲
                          │ fork + setuid + exec
                     login / session manager (root)
                          │
                          ▼
   yui-shell / yui-app ──► identity.v1 ──► policy.v1
          │                   │
          │                   ├─► 账号存储 /etc/users.json
          │                   └─► 运行时 session 表（内存）
          │
          └──────────────► audit.v1（事件上报；用户进程通过可信服务上报）

   VFS ── 直接按 uid + owner/mode 检查（必需，快速路径）
   xserver/Store/Settings/TaskManager ──► policy.v1 检查语义动作
   VFS/xserver/identity/policy ──► audit.v1 上报安全事件
```

约束：

1. **identity 核心不依赖 process**：
   - identity 只维护账号、凭据、会话和 uid 分配。
   - 不调用 `process_fork/setuid/exec`、不遍历进程表。
   - 微内核上作为独立 root 服务运行时，只依赖平台 runtime/service/IPC 和文件存储适配器。
2. **login/session manager 依赖 identity + process**：
   - 验证 PIN、拿 uid/session 后执行 `fork → setuid(uid) → exec yui-shell`。
   - 负责结束会话对应的进程树。
3. **process/kernel 不依赖 identity**：
   - 进程里只存整数 `uid`；无需知道用户名、角色。
4. **policy 不依赖 identity**：
   - policy 接收调用者传入的 `oa_principal_t` 值对象；不读账号文件、不校验 PIN。
5. **audit 是汇点**：
   - 其他组件向 audit 上报事件；audit 不回调身份/策略/进程来改变系统状态。
   - audit 查询权限由调用入口（root/管理员）保证，audit 自身不保存账号或策略。
6. **VFS 必需检查不依赖 policy 服务可用性**：
   - 文件 owner/mode 检查在 VFS/内核强制完成；policy 用于角色/语义动作。
   - 这样 policy 服务挂掉也不会让基础文件隔离失效。
7. **cap 与 uid/policy 分层**：
   - kernel cap 只做 IPC endpoint/SHM/IRQ/device 等对象准入；uid + owner/mode 做用户资源归属检查；policy 做 RBAC/语义动作决策。
   - identity 作为 root 服务可持有/使用自身所需的 caps（如 VFS、console、service lookup），但不签发任意内核 caps；session 不放进 cap。
   - DAC/ACL 由对象服务（VFS/xserver）强制，MAC 作为后续 authz 后端的硬拒绝层；cap 不作为 RBAC 角色或登录凭证。

---

## 4. Identity 设计

### 4.1 数据模型

```c
#define OA_UID_ROOT       0
#define OA_UID_SYSTEM_MIN 1      /* 系统服务 1..999 */
#define OA_UID_USER_MIN   1000
#define OA_UID_GUEST      65534

typedef enum {
    OA_ROLE_STANDARD = 0,
    OA_ROLE_ADMIN    = 1,
    OA_ROLE_GUEST    = 2
} oa_role_t;

typedef struct {
    uint32_t uid;        /* 1000+id；guest=65534 */
    char     name[32];   /* 登录名，唯一 */
    char     display[40];/* 显示名 */
    uint8_t  role;
    uint8_t  auto_login;
    uint8_t  disabled;
    char     avatar[16]; /* 头像字/颜色 */
    char     pin_salt[17];
    char     pin_hash[65]; /* 只保存 salted hash，不保存明文 PIN */
    uint64_t pin_iters;  /* 简单迭代 hash，防止直接读明文 */
} oa_user_t;

typedef struct {
    uint32_t uid;
    uint8_t  role;
    uint32_t session_id;
} oa_principal_t;

typedef enum {
    OA_SESSION_ACTIVE = 1,
    OA_SESSION_LOCKED = 2,
    OA_SESSION_ENDED  = 3,
    OA_SESSION_BACKGROUND = 4 /* 二期快速切换预留 */
} oa_session_state_t;

typedef struct {
    uint32_t id;
    uint32_t uid;
    uint8_t  role;
    uint8_t  state;
    uint8_t  guest;
    uint8_t  auth_method; /* pin / auto / guest */
    uint64_t created_at;
    uint64_t locked_at;
} oa_session_t;
```

### 4.2 持久化布局

```text
/<store_dir>/users.seed.json  root:root 0600   # 构建期账号种子（仅盐+哈希，默认 /etc/users.seed.json）
/<store_dir>/users.json       root:root 0600   # 运行期账号表；首次启动由种子生成，之后持久化修改
/etc/login.conf               root:root 0600   # 构建期生成的自动登录凭据（user/pin/uid/app）
/etc/active-user              root:root 0644   # 登录/切换用户时由 login manager 更新的当前用户名
/system/auth-policy.json      root:root 0644   # 可选：PIN 长度/失败次数/自动锁屏
/users/                       root:root 0755   # ext2 磁盘 bind mount（/users → /ext2/users）
/users/<name>/                uid:uid  0700
/users/<name>/config.json     uid:uid  0600   # 首次创建，后续重启保留已有内容
/users/<name>/Files/          uid:uid  0700
/users/Public/                root     0777
/users/guest/                 guest    0700   # 访客运行时创建，退出清理（规划）
```

`users.json` 版本化（seed 与运行期文件格式一致）：

```json
{
  "version": 1,
  "next_uid": 1002,
  "default_uid": 1000,
  "users": [
    {
      "uid": 1000,
      "name": "yui",
      "display": "evil",
      "role": "admin",
      "auto_login": true,
      "disabled": false,
      "avatar": "#89b4fa",
      "pin_salt": "....",
      "pin_hash": "....",
      "pin_iters": 1000
    }
  ]
}
```

`users.seed.json` 由 `build.users` 在构建期生成；identity 启动时优先读取运行期 `<store_dir>/users.json`，仅当其不存在时读取种子并在 VFS 写入运行期文件（0600），因此运行期修改的 PIN/账号在重启后保留。需要恢复初始账号或重新构建镜像时，删除运行期 `users.json`（或删除/重建 root 磁盘镜像）即可从种子重新生成。`/users` 通过自动生成的 `/etc/fstab` bind 到 `/ext2/users`，用户 home、`Files`、`config.json` 与 `yui-shell-config.json` 均随 ext2 持久化；每次启动由 identity 重新校正目录属主/权限，不覆盖已有 `config.json`。启动日志输出 `[identity] users source=seed` 或 `source=runtime` 以标识本次加载来源。

首次启动若运行期文件与种子文件均不存在，创建唯一管理员账号 `yui / uid=1000`，默认 PIN `1234`（文档/界面提示首次修改）。

### 4.3 会话存放

- `session` 是运行时状态，**放 identity 服务内存**，不写 `/etc/users.json`。
- 重启后所有 session 失效；若有 `auto_login`，启动时重新创建 session。
- 同一时间最多一个前台 ACTIVE/LOCKED 会话（首期）；锁屏是 `ACTIVE → LOCKED → ACTIVE`，不新建会话。
- 锁屏会话可通过 `identity_session_switch()` 校验目标账号 PIN：同用户等价解锁；不同用户先结束旧会话（`ENDED`），再为目标账号新建 `ACTIVE` 会话；失败不改动旧会话，仍保持单前台会话。
- 会话结构只保留在 root identity 服务中；返回给用户进程的是不透明 `session_id`/ticket，用户进程不能直接读 `users.json`。
- `OA_IDW_OP_USER_LIST` 按序号返回公开用户资料（uid/role/头像颜色/内置头像 ID/name/display），供锁屏渲染当前用户主头像与左下角账号切换列表，不暴露 hash/salt/disabled。

### 4.4 API 契约（`identity.v1`）

```c
int identity_init(const char *store_path);

/* 只读查询（需要可信调用者；普通进程通常只查询自己） */
int identity_get_user(uint32_t uid, oa_user_t *out);
int identity_list_users(oa_user_t *out, int max);
int identity_uid_home(uint32_t uid, char *buf, unsigned long cap);

/* 登录/会话：由 root identity 服务或 login manager 调用 */
int identity_authenticate(const char *name, const char *pin,
                          oa_principal_t *out_principal,
                          uint32_t *out_session_id);
int identity_session_create(uint32_t uid, uint8_t method,
                            oa_principal_t *out_principal,
                            uint32_t *out_session_id);
int identity_session_lock(uint32_t session_id);
int identity_session_unlock(uint32_t session_id, const char *pin,
                            oa_principal_t *out_principal);
int identity_session_switch(uint32_t old_session_id, const char *name,
                            const char *pin,
                            oa_principal_t *out_principal);
int identity_session_logout(uint32_t session_id);
int identity_session_get(uint32_t session_id, oa_session_t *out);
int identity_principal_from_session(uint32_t session_id,
                                    oa_principal_t *out);

/* 账号管理：需要 policy 检查通过后才能执行 */
int identity_user_create(const oa_principal_t *actor,
                         const oa_user_t *user, const char *pin);
int identity_user_update(const oa_principal_t *actor,
                         uint32_t uid, const oa_user_t *patch);
int identity_user_delete(const oa_principal_t *actor, uint32_t uid);
int identity_user_set_pin(const oa_principal_t *actor,
                          uint32_t uid, const char *new_pin);
```

实现约定：

- identity 服务运行在 `uid=0`。
- 账号变更 API 内部先调用 `policy_check(actor, OA_ACT_USER_ADMIN, target_uid, ...)`；拒绝则返回 `-EPERM`。
- `identity_user_delete` 不能删除最后一个管理员；删除用户时标记/清理 `/users/<name>`（是否清文件通过参数决定，首期保留数据仅禁用）。
- PIN 不落日志、不返回、不写入 audit 事件的 raw 字段。

### 4.5 Identity 不负责什么

- 不决定文件读写是否允许（VFS 按 uid/mode）
- 不决定 Store 安装/系统设置/窗口操作（policy + 执行点）
- 不 fork/exec 进程、不 kill 进程（login/session manager 或 launcher）
- 不绘制登录/锁屏界面（UI 表现层）
- 不向其他进程签发任意内核 cap token；会话用不透明 `session_id` 表示，不把 session/role 塞进 kernel cap（微内核 cap 边界见 7.5）

---

## 5. Policy 设计

### 5.1 职责

policy 是**纯决策组件**：

```c
typedef enum {
    OA_ACT_NONE = 0,
    OA_ACT_USER_ADMIN,        /* 创建/修改/删除账号、改 PIN */
    OA_ACT_USER_SET_PIN_SELF, /* 修改自己的 PIN */
    OA_ACT_SYSTEM_SETTINGS,   /* 修改系统设置/音量亮度全局项 */
    OA_ACT_APP_INSTALL,       /* Store 安装/删除应用 */
    OA_ACT_TASK_KILL_OTHER,   /* 结束其他 uid 的进程 */
    OA_ACT_WINDOW_CONTROL_OTHER, /* 移动/关闭/聚焦其他会话窗口 */
    OA_ACT_SCREENSHOT_OTHER,  /* 截取其他用户/会话画面 */
    OA_ACT_AUDIT_READ,        /* 读取审计日志 */
    OA_ACT_GUEST_START,       /* 启动访客会话 */
    OA_ACT_FILE_READ,
    OA_ACT_FILE_WRITE,
    OA_ACT_FILE_EXEC,
    OA_ACT_FILE_DELETE,
    OA_ACT_MAX
} oa_policy_action_t;

typedef enum {
    OA_POLICY_ALLOW = 1,
    OA_POLICY_DENY  = 0
} oa_policy_decision_t;

int policy_init(const char *store_path); /* 可选 /system/policy.json */
int policy_check(const oa_principal_t *actor,
                 uint32_t action,
                 uint32_t resource_uid,
                 uint32_t flags,
                 oa_policy_decision_t *decision,
                 char *reason, unsigned long reason_cap);
```

### 5.2 内置最小规则表

| Action | root | Admin | Standard | Guest |
|---|---|---|---|---|
| 读/写自己的 `/users/<name>` | allow | allow | allow | allow(guest) |
| 读 `/users/Public` | allow | allow | allow | allow |
| 写 `/users/Public` | allow | allow | allow | allow(可限制) |
| 读 `/apps` | allow | allow | allow | allow |
| 写 `/apps` / 安装应用 | allow | allow | deny | deny |
| 读 `/system` | allow | allow | deny | deny |
| 读 `/users/<other>` | allow | deny(默认) | deny | deny |
| `USER_ADMIN` | allow | allow | deny | deny |
| `USER_SET_PIN_SELF` | allow | allow | allow | deny |
| `SYSTEM_SETTINGS` | allow | allow | deny | deny |
| `APP_INSTALL` | allow | allow | deny | deny |
| `TASK_KILL_OTHER` | allow | allow | deny | deny |
| `WINDOW_CONTROL_OTHER` | allow | allow | deny | deny |
| `SCREENSHOT_OTHER` | allow | allow | deny | deny |
| `AUDIT_READ` | allow | allow | deny | deny |
| `GUEST_START` | allow | allow | allow | deny |

说明：

- **文件路径权限不全部集中到 policy**：
  - VFS 对 `/users/<name>`、`/apps`、`/system`、`/tmp`、`/users/Public` 执行 owner/mode 检查（见第 7 节）。
  - policy 的 `FILE_*` 动作是留给未来细粒度/动态策略的扩展位；首期 VFS 直接用 uid+mode，避免每次 read/write 都 IPC 到 policy。
- **角色规则**内置于 policy 组件；可选 `/system/policy.json` 只允许 root 修改，且只支持简单覆盖项（首期可不落盘，编译期表即可）。
- policy **无状态决策**：不写审计日志，不认证，不修改账号/会话。
- 对 `resource_uid` 相同的资源（自己的进程/窗口/文件类语义动作）允许标准用户操作自己资源；管理员可操作其他用户资源。
- root 放行全部操作；guest 默认受限，走 `resource_uid == OA_UID_GUEST` 的规则。

### 5.3 执行点（PEP）分布

| 操作 | 执行点 | 检查方式 |
|---|---|---|
| 读取/写入文件 | VFS | uid + owner/mode（必需），不依赖 policy IPC |
| 创建/删除/改名 | VFS | 父目录 write + 目标 owner/mode |
| chown/chmod | VFS/kernel | root；chmod 允许 owner |
| 创建/删除账号、改 PIN | identity 服务 | 调 policy `USER_ADMIN` / 自身 PIN 规则 |
| Store 安装应用 | Store/installer | 写 `/apps` 前调 policy `APP_INSTALL` + VFS `0555` |
| 修改系统设置 | Settings/Settings service | policy `SYSTEM_SETTINGS` |
| 杀进程 | syscall/kill 或 TaskManager 调用 | kernel uid 检查 + policy `TASK_KILL_OTHER` |
| 操作其他窗口/截图 | xserver | 窗口 owner_uid + policy 对跨用户动作 |
| 读取审计日志 | audit 查询入口 | root/admin，policy `AUDIT_READ` |
| 启动访客会话 | login manager/identity | policy `GUEST_START` |

### 5.4 失败策略

- `policy_check` 服务不可用：
  - 影响权限判断的动作 **fail-closed**（拒绝）：账号管理、安装应用、系统设置、跨用户任务/窗口操作、审计查询。
  - 普通用户读写自己文件仍由 VFS uid/mode 保证，不受 policy 服务挂掉影响。
  - 登录/锁屏只依赖 identity，不依赖 policy。
- 未识别 action 或非法参数：默认 deny。
- 不在 policy 里保存密码/会话内容，避免把身份数据复制到策略组件。

### 5.5 统一授权契约（authz）与模型边界

把 DAC / ACL / RBAC / MAC / cap 统一成**统一决策契约 + 不同强制层的可插拔后端**，而不是把所有权限模型放进 `identity`：

- `identity`：认证 + 主体属性（uid、session、角色、后续标签），不直接做 allow/deny。
- `policy`：`authz` 决策核心；内置 RBAC-lite，后续可注册 ACL/MAC 后端。
- 对象服务（VFS/xserver）：DAC/ACL 元数据与本地强制检查（PEP）。
- kernel（`kernel/cap`）：cap 对象准入与 IPC 强制（PEP），不能被用户态组件替代。

| 模型 | 依据 | 数据归属 | 主要强制点 | 首期 |
|---|---|---|---|---|
| DAC | owner uid + mode（rwx） | VFS 节点/inode | VFS 本地快速检查 | 做 |
| ACL | 对象上的 `(主体, 权限)` 条目 | 对象服务（VFS/xserver） | 对象服务；ACL 后端辅助决策 | 预留 |
| RBAC | 角色 → 动作/权限 | identity 保存角色分配；policy 保存角色权限表 | service handler / policy | 做（RBAC-lite） |
| MAC | 主体标签 + 对象标签 + 全局规则 | 主体标签来自 identity/session；对象标签在对象；规则在 MAC 后端 | 强制检查点；hard deny 不可被 owner/admin 覆盖 | 预留 |
| Cap | 持有不可伪造 cap + rights | 内核 CNode / 对象表 | 内核 IPC/对象访问 | 做（已有 `kernel/cap`） |

统一请求/结果接口：

```c
typedef enum {
    OA_AUTHZ_ABSTAIN = 0,  /* 模型不适用或无规则 */
    OA_AUTHZ_ALLOW   = 1,
    OA_AUTHZ_DENY    = 2
} oa_authz_result_t;

typedef struct {
    uint32_t subject_uid;    /* 来自可信 IPC/进程，不接受消息体伪造 */
    uint32_t subject_role;   /* 可信主体角色，来自 identity/principal */
    uint32_t session_id;
    uint32_t target_uid;     /* 资源 owner，可选 */
    uint32_t action;         /* READ / WRITE / ADMIN / INSTALL ... */
    uint32_t resource_type;  /* FILE / WINDOW / PROCESS / USER */
    const char *resource;    /* 路径/对象 id，后端按需解析 */
    uint32_t flags;
} oa_authz_request_t;

typedef struct oa_authz_backend_ops {
    const char *id;          /* "rbac" / "acl" / "mac" ... */
    int (*check)(const oa_authz_request_t *req,
                 oa_authz_result_t *result,
                 char *reason, unsigned long reason_cap);
} oa_authz_backend_ops_t;

int authz_register_backend(const oa_authz_backend_ops_t *ops);
int authz_check(const oa_authz_request_t *req,
                oa_authz_result_t *result,
                char *reason, unsigned long reason_cap);
```

约定：

1. **模型细节不进入公共请求结构**：ACL 数组、MAC 标签、cap token 由各自后端/执行点查询，避免抽象泄漏。
2. **快路径本地检查**：VFS 的 DAC owner/mode 检查不 IPC 到 policy；kernel cap 在 IPC 入口完成；policy 只处理语义动作/RBAC 或显式挂载的 ACL/MAC 后端。
3. **三态结果用于组合**：`ABSTAIN` 表示该模型不适用或无规则；未识别动作或非法参数默认拒绝。
4. **组合优先级**（后续模型叠加时不推翻首期）：

   ```text
   1) kernel cap gate：无 endpoint/object cap 或 rights 不足 → 内核直接拒绝
   2) MAC：命中 deny → hard deny（root/owner/admin 不可覆盖）
   3) DAC/ACL：对象 owner/mode/ACL 检查
   4) RBAC：角色 → 动作/权限检查（管理、安装、设置、跨用户操作）
   5) audit：记录拒绝或安全敏感事件
   ```

   合并规则：**有 DENY 即拒绝；无 DENY 时只有 applicable 模型返回 ALLOW 才放行；没有模型允许则默认拒绝**。不同资源类型/动作启用哪些模型由 PEP/策略配置决定。
5. **主体属性必须可信**：微内核下 `subject_uid` 必须来自内核填充的发送者 uid（见 7.5）；角色/会话由 identity 认证产生。`policy_check` 的 principal/role 只能由可信 PEP（identity、launcher、Store/设置后端等）提供，或由 policy 基于可信 `sender_uid + session_id` 取得；普通应用不能在消息体里自报 uid/role 来获得管理员动作放行。

### 5.6 组件划分与命名

```text
components/services/identity/   # authn：账号、PIN、session、主体属性/角色分配
components/services/policy/     # authz 核心：请求路由、后端注册、组合决策、内置 RBAC-lite
components/policy/rbac/         # 可选：后续拆出的 RBAC 后端
components/policy/acl/          # 可选：后续拆出的 ACL 决策后端（ACL 元数据仍在对象服务）
components/policy/mac/          # 可选：后续拆出的 MAC 标签与硬拒绝规则
components/services/vfs/        # DAC owner/mode + ACL 元数据 + PEP
components/system/xserver/      # 窗口 owner/PEP（后续窗口标签/ACL）
components/kernel/cap/          # 内核 cap 机制（endpoint/IRQ/SHM/device/notify）
```

- 不建议 `identity-rbac` / `identity-acl` / `identity-cap`：
  - 前两者是**授权模型（authz）**，与 `identity` 的认证职责不同，统一叫 `authz-*`；
  - `identity-cap` 不可行：cap 必须在**内核**做 IPC/对象强制，用户态组件只能决定是否签发/派生，不能替代内核检查。
- 首期不拆独立 `authz-*` 组件：RBAC-lite 内置在 `policy`，DAC 内置在 VFS，cap 使用现有 `kernel/cap`；只先定义 `authz_*` 契约和后端接口。等需要第三方/多策略后端时再拆。

---

## 6. Audit 设计

### 6.1 职责

- 只接收/保存/查询事件，**不参与任何 allow/deny 决策**。
- 事件由执行点或 identity/policy 调用方上报；不反向阻塞关键路径。
- 首期存储：追加式文件 `/system/audit.log`（root 0600）或受限内存环形缓冲；掉电丢失可接受。
- 不记录 PIN、完整 token、文件内容；只记录元数据/结果/原因码。

### 6.2 事件结构

```c
typedef enum {
    OA_AUDIT_INFO = 0,
    OA_AUDIT_WARN = 1,
    OA_AUDIT_SECURITY = 2
} oa_audit_level_t;

typedef struct {
    uint64_t timestamp_ms;
    uint32_t actor_uid;
    uint32_t actor_role;
    uint32_t session_id;
    int32_t  pid;
    uint16_t action;       /* oa_policy_action_t 或内部事件码 */
    uint16_t result;       /* OK / DENIED / FAILED */
    uint32_t target_uid;   /* 资源 owner，可选 */
    char     resource[64]; /* "/apps", "window:12", "user:1001" 等 */
    char     reason[48];   /* "policy_denied", "wrong_pin", "owner_check" */
} oa_audit_event_t;

int audit_init(const char *store_path);
int audit_emit(const oa_audit_event_t *event);
int audit_query(const oa_principal_t *actor,
                const oa_audit_filter_t *filter,
                oa_audit_event_t *out, int max);
int audit_flush(void);
```

### 6.3 最小事件集

- `LOGIN_OK` / `LOGIN_FAIL` / `LOGIN_LOCKED`
- `SESSION_START` / `SESSION_LOCK` / `SESSION_UNLOCK` / `SESSION_END`
- `ACCOUNT_CREATE` / `ACCOUNT_UPDATE` / `ACCOUNT_DELETE` / `PIN_CHANGE`
- `POLICY_DENY`（管理类/跨用户操作被拒时记录）
- `FILE_DENY`（VFS 权限拒绝，可采样/限流避免日志洪泛）
- `TASK_KILL` / `WINDOW_CONTROL` / `SCREENSHOT`
- `APP_INSTALL` / `APP_REMOVE`
- `GUEST_START` / `GUEST_CLEANUP`

### 6.4 存储与访问

```text
/system/audit.log   root:root 0600   # 追加写 JSONL/二进制记录
```

- 只有 root 服务或通过 `policy_check(AUDIT_READ)` 的管理员视图可以读取。
- 普通用户应用不能读 `/system/audit.log`（VFS `/system` 权限挡住）。
- 简单轮转上限，例如最多 256KB/4096 条，满后覆盖最旧记录（首期 KISS）；不实现远程/不可篡改审计。
- `audit_emit` 失败不阻塞登录/文件操作，只做计数器/控制台告警；安全敏感的管理拒绝仍由 policy 返回。

---

## 7. 进程与文件隔离（和三个组件配套）

### 7.1 进程 uid

- `oa_process_info_t` 增加 `uid`；`process_fork` 继承父 uid；`exec` 保持 uid。
- init/task-factory 启动的服务（VFS/xserver/identity/policy/audit）默认 `uid=0`。
- `MK_SYS_GETUID/GETEUID/SETUID`；`setuid` 仅 root 可调。
- `sys_task_info` 输出增加 `UID`；`sys_kill` 仅允许 root 或同 uid。
- libuser `oa_getuid/oa_geteuid` 改为 backend 实现（不再硬编码 0）；ipc backend 调 mk syscall，syscall backend 调内核，direct 返回单用户 0。

### 7.2 login -> 用户 shell

```text
init(uid 0)
  └─ root services: vfs, xserver, identity, policy, audit
  └─ login manager / yui-shell --login (uid 0)
        │ identity_authenticate(name, pin) → principal{uid, role}, session
        │ audit_emit(LOGIN_OK)
        ▼
      fork()
        ├─ child: setuid(uid)（内核丢弃 root caps）→ 安装最小用户 cap 集
        │         → execve("/bin/yui-shell", ["--user", session])
        └─ parent: wait; 收到 shell 退出后 audit_emit(SESSION_END), 回登录层
```

- `yui-shell` 以普通用户 uid 运行，只持有最小用户 cap 集；`fork/exec` 启动的 `yui-app` 自动继承同一个 uid 和用户 caps（见 7.5）。
- 用户 shell 无法读取 `/etc/users.json`；锁屏/解锁/切换用户需要请求 root 的 identity/login 服务验证 PIN。
- 同一时间一个前台会话；注销 = 结束旧用户进程树再回登录层；切换用户 = 校验目标账号后结束旧会话并新建目标会话，login manager 启动新 uid 桌面再清理旧 uid 进程。
- 多用户扩展：锁屏经 `OA_IDW_OP_USER_LIST` 读取公开账号列表，`OA_LGW_OP_SWITCH` → identity `SESSION_SWITCH` 完成锁屏切换；同一用户直接解锁不重启桌面，不同用户重建目标 uid 的 yui-shell，失败保留原锁定会话。
- 会话/快速切换二期扩展：多会话保活、session_id 记录在进程/窗口元数据，由 launcher/xserver 管理显示隐藏。

### 7.3 VFS 权限

VFS 节点已有 `uid/gid/mode`，增加一个最小检查：

```c
int vfs_perm(int caller_uid, const vfs_node_t *node, int want);
/* want: OA_VFS_READ / WRITE / EXEC */
```

- `caller_uid == 0` 放行。
- 否则检查 `owner` 位（`node->uid == caller_uid`）或 `other` 位；首期不做 group。
- `chown` 仅 root；`chmod` root 或 owner。
- 创建文件/目录时设置 `uid = caller_uid`（root 创建可显式指定 owner）。
- 符号链接解析和 `..` 路径逐级检查目标权限，防止越权逃逸。
- 微内核 IPC：VFS 使用内核/IPC 可信提供的发送方 `uid`（建议 `mk_msg_t` 增加内核填充的 `uid`，与现有 `from` 同源），不信任应用消息体里的 uid。
- ext2 后端保留并读写 inode 的 `uid/gid/mode`（`ext2_stat`/`ext2_chmod`/`ext2_chown`），挂载后 VFS 按节点真实元数据检查；新建 inode 归属调用者；`vfs_fs_ops_t`/`vfs_node_ops_t` 提供 chmod/chown 分发。FAT32/OAFS2 无 Unix 属主元数据，stat 返回确定性的 root:0 默认权限（目录 0755、文件 0644），不支持 chmod/chown（返回 ENOTSUP）。

### 7.4 xserver 窗口

- `window.owner_uid` 在创建窗口时由可信调用者 uid 记录。
- 普通用户只能操作/关闭/截图自己 uid 的窗口；跨用户操作走 `policy_check(SCREENSHOT_OTHER/WINDOW_CONTROL_OTHER)`。
- 窗口列表/任务管理器展示 owner。

### 7.5 微内核 cap 与 identity

cap 与 uid 正交，二者同时使用：

- **cap**：进程能不能调用某个 endpoint / 访问 IRQ/SHM/device/notify 对象，以及具备哪些 rights；由内核 `kernel/cap` + `kernel/ipc` 强制。
- **uid**：进程属于哪个用户，某个文件/窗口/进程归谁所有；由 process/VFS/xserver/kill 强制。
- **identity**：认证账号、创建 session、提供主体属性与角色；不是 kernel cap 的签发者。

现有机制与约束：

1. `kernel/cap`：每进程 CNode，对象类型包括 `ENDPOINT/IRQ/SHM/DEVICE/NOTIFY`，支持 rights、derive、transfer、revoke、fork 继承。
2. `kernel/ipc`：`ipc_send_common()` 用 `msg->reserved`（cap slot token）调用 `cap_lookup()` 校验，并把可信的 `msg.from`、`msg.rights` 填入消息；应用无法伪造。VFS 现有 `FS_RIGHT_READ/WRITE/META` 只是服务通道粗权限，不等于文件权限。
3. **可信发送者 uid**：`mk_msg_t` 增加内核填充的 `sender_uid`（在 `ipc_send_common()` 中与 `msg.from` 同源，由 `process_uid(pid)` 得到）。VFS/xserver/identity/policy 使用该值，不接受消息体里的 uid。
4. **identity 可以持有/使用 cap**：identity 作为 root 服务，通过 profile grant 或 `oa_service_open()` 获取所需服务 endpoint cap（例如 VFS 只读/读写），可用 `mk_cap_derive()` 派生更小权限。identity 访问 VFS 时 VFS 仍按 uid=0 + 节点权限检查。
5. **session 不是 cap**：
   - cap 不携带 uid、role、session 状态、过期时间；fork 时 `cap_inherit()` 会复制全部 caps，exec 保留 caps；把 session 塞进 cap 会导致锁屏/注销无法按会话撤销，并扩散到所有 app。
   - `session_id` 保留为 identity 内存中的不透明句柄；身份相关操作由 handler 校验 `sender_uid` + session 归属 + 角色/策略。
   - identity 只能派生/转移自己拥有的 cap，不能凭空发放 VFS/xserver 或其他服务 cap；`sys_cap_grant` 仍只允许 `MK_EP_SERVICE` owner 调用。
6. **identity endpoint 的 cap 权限**：
   - 若 identity 注册 `identity.v1` endpoint，可由 service manager/launcher 发放带 rights 的 cap（如 `SELF` / `ADMIN`），identity handler 再校验 `sender_uid` + session + 角色/策略；cap 只是第一道门。
   - 服务端点支持声明 rights 上限：`mk_service_register_rights()`（旧 `mk_service_register()` 等价 ALL，兼容既有服务）；service manager `authorize` hook 按 provider 注册 rights 子集 + requested rights + 调用者内核 uid 判定：`policy` 仅 root，`identity`/`audit`/`login` 的 `ADMIN` rights 仅 root、`BASIC` 开放（identity 注册 `BASIC|ADMIN`，policy 注册 `BASIC`，audit 注册 `BASIC|ADMIN`，login 注册 `BASIC`）；handler 仍按 sender uid + session + 角色/策略二次校验。
   - 默认不让 identity 作为全局 cap 签发者（不做 cap CA）；需要时只允许其对自己拥有的 endpoint 派生/转移。
7. **登录时必须丢弃 root caps**：
   - 当前 `sys_fork()` 调用 `cap_inherit(pid, child)` 复制父进程全部 caps，`sys_exec_replace()` 保留 caps；root login manager 若直接 fork 用户 shell 会把 root caps 继承给 shell 和 yui-app。
   - 规则：`setuid(0 → 非 0)` 时内核原子丢弃原 caps（`cap_release(pid)`）；或由 task-factory/启动器提供 `spawn_user(uid, caps)` 直接以目标 uid + 最小 cap 集创建用户 shell。
   - 建议用户 shell 初始 cap 集仅包含当前 profile 必需的 `console/clock/vfs/xserver/service lookup`；不授予 identity/policy/audit 管理权限及设备/IRQ/SHM（除非明确需要）。yui-shell fork/exec yui-app 只继承这份用户 cap 集。
   - 后续增强：per-app cap 集 / exec 时裁剪（避免 admin 用户 shell 的 caps 被所有 app 继承）；跨 uid 的 `cap_transfer` 需要 root 或同 uid 约束。
8. **一次检查顺序**：

   ```text
   yui-app(uid=1000) → ipc_call(MK_EP_VFS)
     → kernel cap_lookup（无 VFS endpoint cap 直接拒绝）
     → kernel 填 msg.from / sender_uid=1000 / rights
     → VFS: msg.rights 粗检查 + caller_uid vs node.uid/mode（DAC）
     → 拒绝返回 EACCES，必要时 audit_emit(FILE_DENY)
   ```

---

## 8. 跨内核落地

| 形态 | identity | policy | audit | 进程/文件强制点 |
|---|---|---|---|---|
| 微内核 | 独立 root 用户态服务 `identity.v1` | 独立 root 服务或本地库 | root 服务，写 `/system/audit.log` 或内存环 | kernel/process uid + kernel cap 准入 + IPC 可信 `sender_uid` + VFS 服务 check + xserver owner |
| POSIX/单内核 | root 服务或内核内模块，映射 uid/gid | 内核内/本地库 | root 服务/内核内 | 标准 uid/gid/mode + syscall 权限；沿用 identity/policy API |
| direct/unikernel | 单用户/默认 profile 本地库 | 单用户 allow 表 | 内存/串口输出 | 无进程隔离：仅逻辑模式，`multi_user` 明确返回 `-ENOTSUP` |

组件实现形态：

```text
components/services/identity/
  component.yml          provides: [identity.v1]; requires: [policy.v1]
  include/identity.h
  src/identity_core.c    # 账号/认证/会话/存储
  src/identity_service.c # ipc/posix/direct 薄适配
  tests/test_identity.c

components/services/policy/
  component.yml          provides: [policy.v1]
  include/policy.h
  src/policy.c           # 角色规则表 + policy_check
  tests/test_policy.c

components/services/audit/
  component.yml          provides: [audit.v1]
  include/audit.h
  src/audit.c            # 事件序列化、追加文件/内存环、查询
  tests/test_audit.c
```

> 当前 `identity`、`policy`、`audit` 组件已实现并通过 `identity-qemu` 验证（`policy/component.yml`、`audit/component.yml` 为 experimental）；`audit` 保持为汇点，避免与 `policy` 形成依赖环。

---

## 9. 关键流程

### 9.1 启动

1. init/task-factory 以 root uid=0 启动 VFS、xserver、policy、audit、identity。
2. identity 初始化账号库（首次生成默认管理员账号）；VFS 确保 `/system` `/apps` `/users` 目录和权限。
3. policy 加载内置角色表（可选读取 `/system/policy.json`）。
4. audit 打开 `/system/audit.log`（或内存环）。
5. 启动 root login manager / 登录 UI（不是用户 shell）。

### 9.2 登录

```text
login UI → identity_authenticate(name, pin)
  ├─ 失败：返回错误，audit_emit(LOGIN_FAIL)，限流计数
  └─ 成功：principal{uid, role}, session_id
       → audit_emit(LOGIN_OK, SESSION_START)
       → login manager fork + setuid(uid) + exec yui-shell
```

### 9.3 文件访问

```text
yui-app(uid=1000) write("/users/alice/config.json")
  → VFS: caller_uid=1000, node.uid=1001, node.mode=0600
  → vfs_perm(1000, node, WRITE) == 0
  → 返回 -EACCES
  → 必要时 audit_emit(FILE_DENY, security)
```

### 9.4 管理员操作

```text
Settings(uid=1000, role=admin) → identity_user_create(actor,...)
  → identity 调 policy_check(actor, USER_ADMIN, ...)
  → allow → 写运行期 users.json + 创建 /users/<name> 目录/chown
  → audit_emit(ACCOUNT_CREATE)
```

普通用户调用同一 API：

```text
policy_check → deny
→ 返回 -EPERM
→ audit_emit(POLICY_DENY, SECURITY)
```

### 9.5 锁屏 / 注销 / 切换用户

- 锁屏：用户会话进入 LOCKED；root 登录层覆盖显示并校验 PIN；解锁恢复 ACTIVE。用户进程仍以自己的 uid 运行（锁屏不是进程冻结）。
- 多用户锁屏：锁屏为全屏页面（非居中卡片），使用 `assets/lock_bg.jpg` 风景照作为锁屏背景，叠加半透明暗色 scrim 保证文字可读；界面保持极简：中央仅显示当前选中用户的一个无边框圆形头像（80×80，为初版 160×160 的 1/2）、显示名与角色；头像来自内置 `assets/avatars/` 13 张正方形真实照片（猫/狗/翠鸟/狐狸/花/向日葵/绿植/雪山/森林/海滩/湖山/沙漠/秋林），头像键取自账号资料 `users.json` 的 `avatar` 字段（由 profile `build.users[].avatar` 在构建镜像时生成；本 profile 中 `evil`=plant、`alice`=bird，未配置/未知头像回退默认 `cat.png`），YUI 以圆角纹理裁剪显示为圆形，原图保持正方形；图片不可用时回退为彩色底+首字母。下方为 PIN Input（高 32），输入框内部右侧嵌有一个透明背景的实体箭头图标（无独立按钮底色），无 Unlock/Sign In/Logout 按钮，在输入框按 Enter 或点击内部箭头均可提交解锁/切换（Logout 保留在 Control Center）。左下角 Accounts 列表显示 identity 公开账号（最多 8 个，4×2 紧凑账号项，圆形小头像+显示名+角色，无边框），点击账号项切换选中用户并实时更新中央头像与名称，选中项使用柔和主题色填充高亮。错误 PIN 显示 `Invalid PIN` 并保持锁定。
- 注销：结束该 session 关联的 yui-shell/yui-app 进程树（launcher 记录/按 uid+session 清理），identity 标记 SESSION_ENDED，audit 记录，回登录层。
- 切换用户：锁屏选中其他用户并输入正确 PIN → login manager `OA_LGW_OP_SWITCH` 调用 identity `SESSION_SWITCH`；`mk_spawn_user` 以新 uid 启动 yui-shell，随后按旧 uid 清理旧进程；`session-launcher` 轮询 STATUS 输出 `[session] switch ok=1 uid=<new>`。首期结束旧会话，不保活旧用户进程。

---

## 10. 验收用例（最小）

1. **账号/登录**
   - 首次启动自动生成 admin uid=1000
   - 错误 PIN 登录失败并记录 `LOGIN_FAIL`
   - 正确 PIN 创建 session 并启动 uid=1000 的 yui-shell
2. **进程继承**
   - yui-shell fork 的 yui-app `getuid()==1000`
   - 普通进程 `setuid(0)` 返回 EPERM
   - `task_info` 返回 uid
   - `setuid(1000)` 后原 root caps 全部失效，不能再调用仅 root 可用的 endpoint
   - 无 VFS endpoint cap 的进程在 IPC 层被拒
3. **文件权限**
   - uid 1000 读 `/users/alice/config.json` 失败
   - uid 1000 写 `/apps/x` 失败
   - uid 1000 写 `/users/evil/config.json`、`/users/Public/a` 成功
4. **进程/窗口**
   - uid 1000 不能 kill uid 1001 的进程
   - uid 1000 不能关闭/截图 uid 1001 的窗口
   - root 可以
5. **Policy**
   - 标准用户调 `USER_ADMIN` / `APP_INSTALL` / `SYSTEM_SETTINGS` 返回 deny
   - 管理员允许
   - policy 服务不可用时管理动作 fail-closed
6. **Audit**
   - 登录成功/失败、账号创建、越权操作写入日志
   - 标准用户无法读取 `/system/audit.log`
   - 管理员可以查询最近事件
7. **访客**
   - 访客 uid=65534 可登录、使用 `/users/guest`
   - 退出后 `/users/guest` 清理或重置
   - 访客不能改管理员账号、不能读私有目录
8. **Authz 与 cap**
   - `authz_check`：`ABSTAIN` 不覆盖其他后端；任一 `DENY` 覆盖 `ALLOW`；无 applicable allow 默认拒绝
   - 标准用户读自己文件由 DAC 允许，但 `APP_INSTALL` 仍被 RBAC deny（两层独立）
   - identity 通过 VFS cap 读 `/etc/users.json` 成功（uid=0）；普通用户即使持有 VFS 读 cap 也读不到
   - 普通进程不能申请 identity 的 `ADMIN` rights，也不能调用 `cap_grant`
   - MAC 后端接入后，MAC deny 不能被 owner/admin 覆盖（后续阶段）

---

## 11. 分阶段实现

1. **Phase 1 — 组件核心 + 单测（已实现）**
   - `identity`：users.json（存储适配器接口预留，当前内存默认为管理员 yui/1234）、salted iterated SHA-256 PIN hash（`src/sha256.c`）、session 状态机、API 头文件
   - `policy`：动作枚举、角色表、policy_check、单测；定义 `authz_request/result` 与后端注册接口（先内置 RBAC-lite）
   - `audit`：事件结构、追加/环缓冲、查询、JSONL 序列化、单测
   - 不接 UI/内核，主机/单测可跑；已由 `identity-qemu` 在 QEMU EL0 验证（见第 13 节）
2. **Phase 2 — 进程/文件隔离 + cap 边界（已实现）**
   - kernel/process uid + fork/exec 继承 + getuid/setuid（0→非0 原子丢弃 root caps）+ task_info UID + kill uid 限制
   - 微内核 IPC 内核填 `sender_uid`（`mk_msg_t.uid`）；VFS service 每请求设置 caller uid 并执行 DAC
   - VFS owner/other DAC + 新建 inode 归属调用者 + chmod/chown/parent write 检查 + host 单测；磁盘后端接入 `vfs_fs_ops_t.chmod/chown`：ext2 读写 inode `mode/uid/gid`，FAT32/OAFS2 stat 输出默认 root:0 权限，新建磁盘 inode 由调用者 uid 拥有
   - xserver 窗口 `owner_uid` 与跨用户窗口操作拒绝
   - root-only `MK_SYS_SPAWN_USER` / `task_spawn_image_uid` / `mk_spawn_user`：先设置 uid，再按 profile descriptor 安装最小 endpoint caps，最后唤醒；`identity-selftest` 作为 login/session launcher 原型完成“认证 → 目标 uid + 最小 cap 启动用户进程”闭环
   - EL0 `identity` / `policy` / `audit` / `login` 服务进程与 `oa_auth_wire` 紧凑 IPC（`MK_EP_IDENTITY/POLICY/AUDIT/LOGIN`，身份服务用 session + 内核 sender uid 绑定管理操作）；`/etc/users.json` 持久化、用户 home provision、专用 login/session manager 已实现
3. **Phase 3 — 策略执行 + UI**
   - policy 接入 identity 管理操作、Store 安装、系统设置、任务/窗口控制
   - 服务管理器 `authorize` 已检查注册/请求 rights 与调用者 uid（auth 服务 BASIC/ADMIN 分层）；ext2 inode uid/mode/chmod/chown 与磁盘 DAC、yui-shell 锁屏/解锁/注销 UI 已实现；启动前图形登录界面与 handler session/role 动态校验待补齐
   - xserver 窗口 owner
   - 登录/锁屏 UI、Settings 用户管理、Task Manager Owner 列
   - audit 事件接入与查询
4. **Phase 4 — 增强**
   - 访客清理、快速用户切换、多会话后台保活
   - 按需接入 ACL/MAC authz 后端、拆分 `authz-*` 组件（不做 `identity-cap`）
   - per-app cap 集 / exec cap 裁剪、跨 uid cap transfer 约束
   - 资源配额、审计轮转/持久化增强、可选 policy.json

---

## 12. 最小结论

- `identity` 拥有：账号、PIN hash、角色、uid、运行时 session；**不依赖 process，不直接 fork/exec**，也不签发任意内核 cap；session 用不透明 `session_id`，不塞进 cap。
- `policy` 拥有：统一 `authz` 决策契约（allow/deny/abstain + 可插拔后端）与动作 × 角色/资源归属规则；**不读密码、不写日志、不登录**。
- 授权模型按强制点分层：DAC 在 VFS/对象服务、RBAC 在 policy、cap 在内核 `kernel/cap`，ACL/MAC 后续作为 `authz-*` 后端接入；不做 `identity-rbac` / `identity-acl` / `identity-cap` 这种混合认证与授权的组件。
- `audit` 拥有：事件追加与查询；**不做决策、不回调改状态**。
- 进程 `uid` 由内核/process 保存并继承；`fork/exec` 自动携带；`setuid` 仅 root，且 `0 → 非 0` 必须原子丢弃 root caps；微内核 IPC 携带内核可信 `sender_uid`。
- 登录时由 root launcher 以目标 uid + 最小用户 cap 集启动 `yui-shell`；用户 shell 与 `yui-app` 只持有用户 caps（console/clock/vfs/xserver/service lookup 等），不包含 root 管理 caps。
- identity 作为 root 服务可持有/使用自身所需 caps（如 VFS），用户态不能凭空签发 VFS/xserver/device caps；`sys_cap_grant` 仍只允许 `MK_EP_SERVICE` owner 调用。
- VFS 强制 owner/mode（DAC）权限；xserver/kill 强制 uid 检查；identity 管理接口按 cap rights + 可信 uid/session/role + policy 二次校验。
- 三个组件都做成“可移植核心 + 薄内核/平台适配器”，既可跑在微内核，也可映射到 POSIX uid/gid；direct 明确单用户降级。

---

## 13. 当前实现状态与 QEMU 验证

Phase 1 核心已落地，代码遵循“service 核心库 + host 单测 + EL0 自测应用”结构：

```text
components/common/include/oa_auth_types.h  # uid/role/principal/错误码共享值类型
components/services/policy/                # authz 契约 + 可插拔后端 + RBAC-lite
components/services/audit/                 # 事件环 + 过滤查询 + JSONL + sink/clock 钩子
components/services/identity/              # 账号/PIN 哈希/session + policy 门禁
  src/sha256.c / src/sha256.h              # 独立 SHA-256（FIPS 180-4），无外部 crypto 依赖
  tests/                                   # identity / sha256 host 单测
components/user/identity-selftest/         # identity-qemu 嵌入式 init 自测应用
components/user/identity-userprobe/        # root spawn_user 以 uid=1001+console cap 拉起的非 root 探测进程
components/system/identity/                # EL0 identity IPC 服务（MK_EP_IDENTITY）
components/system/policy/                  # EL0 policy IPC 服务（MK_EP_POLICY）
components/system/audit/                   # EL0 audit IPC 服务（MK_EP_AUDIT）
components/system/login/                   # EL0 login/session manager（MK_EP_LOGIN=18）
components/services/identity/src/identity_store_json.c  # users.json v1 编解码（仅盐/哈希）
components/system/vfs/user.ld              # VFS 使用完整 2 MiB data window（0x48400000）
profiles/identity-qemu/system.yml          # QEMU arm64-virt-qemu 验证 profile
system/shared/abi/{identity,policy,audit}.v1.yml
```

已实现行为：

- `identity`：默认管理员（profile 配置为 `evil / 1234 (uid=1000, admin)`；无文件时核心回退 `yui`），首次初始化生成；PIN 只保存 16 字符 salt + 迭代 1000 次 SHA-256 的 64 字符 hex；错误 PIN 拒绝；同一时间只允许一个 ACTIVE/LOCKED 前台 session；锁屏 `ACTIVE ↔ LOCKED`、解锁校验 PIN、注销 `ENDED`；`identity_session_switch` 在 LOCKED 会话上校验目标账号 PIN，同用户等价解锁，不同用户结束旧会话并新建目标 ACTIVE 会话（失败不改旧会话）；`USER_LIST`/`SESSION_SWITCH` 经 `MK_EP_IDENTITY` 暴露给锁屏（`USER_LIST` words[1] 低 8 位 role、bits8-31 头像颜色、bits32-39 内置头像 ID）；`policy_check(USER_ADMIN/USER_SET_PIN_SELF)` 控制账号创建/更新/删除/改 PIN；禁止降级/禁用/删除最后一个管理员；guest 固定 uid=65534；EL0 identity 服务通过 VFS 适配器优先读取运行期 `<store_dir>/users.json`，不存在时从 profile `build.users` 生成的种子 `<store_dir>/users.seed.json` 载入并写回运行期文件（0600），运行期文件与适配器均不存在时核心回退内置默认管理员供单测/identity-selftest 使用；时钟可注入。
- `policy`：统一 `authz` 三态（ALLOW/DENY/ABSTAIN）契约与后端注册；内置 RBAC-lite 覆盖管理员/标准/访客语义动作；DENY 优先、无适用 ALLOW 默认拒绝；后端异常/非法结果 fail-closed；FILE_* 留给 VFS DAC/ACL。
- `audit`：64 条环形事件缓冲（满覆盖最旧）；过滤查询（level/actor/action/result/session）；仅 root/admin 可查询；可选 sink/clock；JSONL 有界格式化与转义；不阻塞调用方。
- `identity-qemu`：ARM64 微内核 + EL0 `service`/`console`/`vfs`/`identity`/`policy`/`audit`/`login` + 嵌入式 `identity-selftest` 启动自测；串口断言 28/28（init、default-admin、login-fail、admin-login、create-user、admin-policy、alice-login、standard-denied、self-pin、pin-change-relogin、lock-unlock、guest、audit、services、storage、home、login-manager、process-uid、login-spawn、done、`identity-userprobe` 及 audit JSON `"reason":"policy_denied"`）。`services` 通过真实 EL0 IPC 验证 `MK_EP_IDENTITY` 认证/会话/账号创建与越权拒绝、`MK_EP_IDENTITY` `RELOAD` 重载持久化文件后重新认证、`MK_EP_POLICY` allow/deny、`MK_EP_AUDIT` emit/count/last，并通过 service manager 验证 `oa_service_cap_request` 的 rights/uid 授权；`/etc/users.json` 通过 VFS 写入/读取，`storage` 校验 JSON `"version":1`、`"svcuser"`、`"pin_hash"`、无明文 PIN，且文件为 root:0600；`home` 校验 identity 服务创建 `/users/alice`、`Files` 为 `uid=1001 0700`，`config.json` 为 `uid=1001 0600`；`login-manager` 通过 `MK_EP_LOGIN` 验证认证→`mk_spawn_user("userprobe",1001)`→单会话占用拒绝→锁屏/错误 PIN 解锁拒绝/正确解锁→注销清理→`IDLE` 状态；`process-uid` 子进程验证 `fork` 继承 uid=0、`setuid(1000)` 成功、`getuid/geteuid=1000`、非 root `setuid(0)` 被拒、退出 root 后 endpoint cap 被清空；`login-spawn` 在身份认证成功后用 `mk_spawn_user("userprobe", 1001)` 以 uid=1001 + console/service cap 启动 `identity-userprobe`，探测进程验证 `uid=1001`、console cap 可用、`setuid(0)`/`kill(1)`/`spawn_user` 均被拒绝、service cap rights/uid 授权（identity BASIC 可/ADMIN 拒、policy 拒、audit BASIC 可/ADMIN 拒、login BASIC 可），并通过 `mk_task_info` 校验 `ps` 输出包含 UID 列与自身 `userprobe`/`1001` 行（`ps_uid=1`）；Task Manager app 解析 `ps` 第 10 列 UID，在表格与详情中显示 Owner UID。
- Phase 2 已实现：`oa_process_info_t.uid` 与 process 继承；`MK_SYS_GETUID/GETEUID/SETUID/GETGID/GETEGID` 与 libuser IPC/syscall/direct backend（direct/syscall 保持单用户显式语义）；`oa_ipc_msg_t/mk_msg_t.uid` 由内核在 `ipc_send_common()` 填充；VFS service 将 `msg->uid` 设置为 caller uid，VFS core 执行 owner/other DAC、路径遍历 EXEC、父目录 WRITE/EXEC、删除 owner/root、chmod owner/root、chown root-only、新建 inode 归属调用者，并新增 `vfs-perm-unit` host 测试；xserver 窗口记录 `owner_uid` 并拒绝对其他用户窗口的修改/销毁/事件读取；kill 普通进程仅允许 root 或同 uid；root-only `MK_SYS_SPAWN_USER` 经 `task_spawn_image_uid()` 在唤醒前设置 uid 并安装 app descriptor 最小 caps。
- Phase 3 进展：新增 `components/system/{identity,policy,audit}` EL0 服务进程与 `oa_auth_wire.h` 紧凑消息协议（固定 word 字段 + 定长字符串窗口，不使用跨进程用户指针）；identity 服务以 active session + 内核 `msg.uid` 校验管理操作，policy 服务首期只接受 root 可信 PEP，audit 服务对非 root 调用者覆写 actor 为发送者 uid 并限制 LAST 查询为 root。
- 服务 endpoint rights：`oa_auth_types.h` 定义 `OA_AUTH_RIGHT_BASIC/ADMIN`，`mk_service_register_rights()` 扩展注册消息 `words[0] low16 endpoint | high16 rights`；service manager 保存 provider rights 上限，`handle_cap_request` 先校验请求 rights 是提供者子集，再由 `authorize` hook 解析调用者进程名/uid 判定：`policy` 仅 root；`identity`/`audit`/`login` 的 ADMIN 仅 root、BASIC 开放；block provider 保持白名单；其他服务兼容 `SERVICE_RIGHTS_ALL`。`identity`/`audit` 注册 `BASIC|ADMIN`，`policy`/`login` 注册 `BASIC`；`identity-selftest` 验证 root 可请求 identity BASIC/ADMIN、policy/audit BASIC，`identity-userprobe` 以 uid=1001 验证 identity BASIC 可、ADMIN 拒，policy 拒，audit BASIC 可、ADMIN 拒，login BASIC 可（`auth=1`）。
- 账号文件与用户 home 布局：profile `identity.config.store_dir`（默认 `/etc`）决定虚拟路径 `<store_dir>/users.seed.json` 与 `<store_dir>/users.json`；harness 从同一配置读取并在 ext2 生成种子 `<store_dir>/users.seed.json`，自动在 `/etc/fstab` 中生成 `/etc`、`/users`（以及非默认的 `<store_dir>`）→ `/ext2...` bind mount。profile 的 `build.users`（uid/name/display/pin/role/auto_login/avatar）在构建期生成种子文件（version 1 紧凑 JSON，仅 16 字符 salt + 1000 次迭代 SHA-256 的 64 字符 hex + iters，无明文 PIN）。identity 服务通过 VFS 存储适配器启动时优先加载运行期 `<store_dir>/users.json`；不存在时加载种子并写回运行期文件（chmod 0600），账号变更后写回运行期文件，因此运行期账号/PIN 修改可跨重启保留；删除 root 磁盘镜像或运行期文件即可回到种子状态。同时由 auto_login 账号与 `session-launcher.config.login.app` 生成 root-only `/etc/login.conf`（0600，含 user/pin/uid/app），明文 PIN 不再编译进 session-launcher 的 `oa_instance_config.c`/ELF；`session-launcher` 启动时从 VFS 读取 `/etc/login.conf`。`identity_store_json.c` 负责编解码；`OA_IDW_OP_RELOAD` 供 root 重载运行期文件（QEMU 验证重载后仍可认证持久化用户）。`/users` 现由 ext2 持久化，identity 启动/建号时确保 `/users/<name>`、`Files`、`config.json` 的属主与权限（已有 `config.json` 不再覆盖）；VFS 初始化提供 `/users`（0755）、`/users/Public`（0777）路径，生成的 ext2 中以占位文件确保挂载点目录存在；为容纳 VFS ramfs/snapshot BSS，VFS ELF 使用自定义 `user.ld` 将 data 放到 2 MiB 数据窗起始 `0x48400000`，loader 相应放宽 data 区下界。
- 用户 home 与 login/session manager：identity 创建用户及启动加载时自动创建/校正 `/users/<name>`、`/users/<name>/Files`（`uid:uid 0700`）与 `config.json`（`uid:uid 0600`，新建时写入 `{"version":1}`，已存在则保留）；新增 EL0 `components/system/login`（`MK_EP_LOGIN=18`），经 identity 服务认证后调用 root-only `mk_spawn_user` 启动用户 app，维护单前台会话状态（IDLE/ACTIVE/LOCKED），支持锁屏、PIN 解锁、注销时按 uid 清理用户进程并通知 identity/audit；首期桌面 yui-shell 登录 UI 接入待后续。
- `ps` UID：`sys_task_info` 表头/行追加 `UID`（`... CPU% UID`），shell `ps` 与 HTTP `/ps` 直接输出；`yui-shell` Task Manager 增加 `UID` 列与详情 `UID` 字段，`identity-userprobe` 在非 root 下验证 `mk_task_info` 返回自身 uid=1001。
- VFS 磁盘 inode 元数据：`oa_ext2_stat_t` 增加 `mode/uid/gid`，`ext2_stat` 读取 inode，新增 `ext2_chmod`/`ext2_chown` 写回 inode（保留文件类型位）；`vfs_node_ops_t`/`vfs_fs_ops_t` 增加 `chmod/chown`，ramfs 原有逻辑迁到 ramfs ops，disk adapter 转发到后端；`backend_create` 在创建磁盘文件/目录后按调用者 uid 设置属主（gid=0）。新增 host 单测 `vfs-disk-meta-unit`（fake disk fs 验证 stat/DAC/chmod/chown/新建属主）；`arm64-microkernel-devices-qemu` 新增 `ext2-meta-test`：验证既有 ext2 inode 的 mode/uid/gid、root chmod/chown 持久化、新建 inode 归属，并以 `mk_spawn_user("ext2-meta-test", 1001)` 验证非 root 可读 0644 文件、拒绝读取 0600/1002 文件、拒绝写 root 文件/chown，可在自有目录创建文件/目录并 chmod；该 profile 85/85 通过。FAT32/OAFS2 无属主元数据，stat 返回 root:0 0755/0644，chmod/chown 返回 ENOTSUP。
- 桌面会话接入：`components/system/session-launcher` 作为 QEMU 无交互 root 登录启动器加入 `yui-shell-qemu`，等待 `vfs`/`identity`/`policy`/`audit`/`login`/`xserver`/`console` 就绪；登录凭据不再是代码常量，profile 只配置 `session-launcher.config.login.app`；构建器根据 `build.users` 中 `auto_login: true` 的账号生成 root-only `/etc/login.conf`（本 profile 为 `evil/1234/uid=1000/yui-shell`），`session-launcher` 经 VFS 读取该文件；login manager 在登录/切换用户前把当前用户名写入 `/etc/active-user`（0644），`yui-shell`/`yui-app` 通过 libuser `oa_active_user`/`oa_user_home_path` 与 JS `YUI.readFile("/etc/active-user")` 动态定位 `/users/<当前用户>/yui-shell-config.json`。账号种子与初始密码由 profile `identity.config.store_dir=/etc` + `build.users` 在镜像构建时生成 ext2 中的 `/etc/users.seed.json`（0600，仅盐+哈希），经自动 fstab bind `/etc`→`/ext2/etc` 后由 identity 服务经 VFS 读取；首次启动从中写出运行期 `/etc/users.json`，之后以运行期文件为准（QEMU 二次启动验证修改保留）；`/users` 同时经 fstab bind 到 `/ext2/users`，home 与主题配置跨重启保留。本 profile 预置两个账号：`evil`（admin, uid=1000, avatar plant）与 `alice`（standard, uid=1001, avatar bird）——无任何启动后 seed 写死逻辑。`session-launcher` 准备 `/ext2/uhome`（profile `login.uid` 属主 0700）与 root-only `/system/rootkey`，经 `MK_EP_LOGIN` 以配置凭据登录并查询 `STATUS`；login manager 认证后 `mk_spawn_user("yui-shell", 1000)` 启动桌面（不再由 init 直接 root 启动 yui-shell）。`yui-shell` 与所有 `yui-app` 日志验证 `uid=1000`，`yui-shell` 读取 `/system/rootkey` 被 VFS DAC 拒绝（`system_deny=1`）；桌面截图/marker 输出到 `/ext2/uhome`，主题配置写入 `/users/evil/yui-shell-config.json`；`yui-shell-qemu` 70/70 通过（含 `[yui-shell] active user=evil` 与切换后的 `[yui-shell] active user=alice`）。identity 服务启动时增加等待 VFS 服务注册，避免与 VFS 启动竞态。
- 锁屏/注销/多用户切换 UI：yui-shell Control Center 增加 Lock/Logout 按钮；锁屏为全屏极简页面，背景使用 `assets/lock_bg.jpg` 风景照 + 主题半透明 scrim（深色/亮色各一套，图片仍保留为底图），中央无边框圆形头像（80×80，为初版的 1/2）显示当前选中用户的显示名与角色；头像内置 13 张正方形真实照片（`assets/avatars/*.png`），由账号 `users.json` 的 `avatar` 字段经 `USER_LIST` 头像 ID 映射（profile 配置 evil=plant、alice=bird，缺省/未知回退默认 cat），通过 `backend_render_texture_rounded` 圆形裁剪显示，原图保持正方形不透明；头像容器背景透明以避免边缘色晕，图片加载失败时保留彩色底+首字母回退。下方 PIN Input（高 32）内部右侧嵌有透明背景的实体箭头图标，无其余按钮；PIN 输入框支持 Enter 提交，内部箭头/Enter 均执行解锁或切换；左下角 Accounts 列表提供最多 8 个无边框紧凑账号项（圆形小头像+显示名+角色），点击账号项切换选中用户并实时更新中央头像/名称（选中项以柔和主题色填充高亮）。Settings 页个人头像同步使用 `plant.png` 圆形显示。提示文字默认中性、错误 PIN 显示红色 `Invalid PIN`。`yui-shell` 以 `oa_service_cap_request("login"/"identity", BASIC)` 请求 `MK_EP_LOGIN`/`MK_EP_IDENTITY`；锁屏拉取 `OA_IDW_OP_USER_LIST`，同用户调用 `LOCK/UNLOCK/LOGOUT`，其他用户调用 `OA_LGW_OP_SWITCH`（`name+pin`）→ login `handle_switch` → identity `SESSION_SWITCH`；切换成功时 `mk_spawn_user` 以新 uid 启动 yui-shell，新进程输出 `[yui-shell] uid=1001`/`[yui-shell] switched uid=1001` 并自动 LOGOUT，旧进程按旧 uid 清理。`evil`/`alice` 账号与头像均来自 profile 生成文件，不再按用户名写死；主题配置路径动态跟随 `/etc/active-user`。`service-core` 增加 `alive` hook 与 grant 去重/失效消费者回收。`yui-shell-qemu` 验证：锁屏 `lock users=2`/`lock avatars ok=1`/`lock bg ok=1`/`lock photo ok=1`/选 alice、YUI 用户并校验中央主头像名称与图片切换（`lock select uid=1001/1000`、`lock hero ok=1`）→ Enter 提交错误 PIN `0000` 被拒 → 内部箭头提交正确 PIN `1234` 解锁 → 再次锁屏选 alice 输入 `2468` 切换（`[yui-shell] switch request uid=1001`、`[session] switch ok=1 uid=1001`、`[yui-shell] switched uid=1001`、`[session] logout ok=1`）；**70/70 expectations 通过**，锁屏截图 `yui-shell-lock.png`。
- 进程名长度：`OA_PROCESS_NAME_MAX` 放宽为 64，`sys_spawn`/`sys_spawn_user`/`sys_app_image`/`sys_exec_image` 使用逐字节有界 `copy_user_name()` 读取调用者字符串（不再固定 `char name[16]` 截断 15 字符）；`sys_task_info` 保持 16 列 ps 排版并安全截断显示，进程内部保留完整名称。`session-launcher`（16 字符）已实际经 `mk_spawn` 启动验证。

验证命令：

```bash
PYTHONPATH=harness python -m osa test --component service
PYTHONPATH=harness python -m osa test --component service-core
PYTHONPATH=harness python -m osa test --component policy
PYTHONPATH=harness python -m osa test --component audit
PYTHONPATH=harness python -m osa test --component identity
PYTHONPATH=harness python -m osa test --component vfs
PYTHONPATH=harness python -m osa run --system identity-qemu --quiet
PYTHONPATH=harness python -m osa run --system arm64-microkernel-devices-qemu --quiet
PYTHONPATH=harness python -m osa run --system yui-shell-qemu --quiet
```

当前明确尚未实现（后续 Phase 3）：启动前图形登录界面（当前 QEMU profile 由 root `session-launcher` 自动登录并运行 uid=1000 桌面；桌面多用户锁屏/解锁/注销/切换已接入 `MK_EP_LOGIN`/`MK_EP_IDENTITY`）、多会话保活/快速切换（当前切换结束旧会话并新建目标会话）、auth 服务 handler 级更细粒度操作/session/role 校验、ACL/MAC 后端；FAT32/OAFS2 的挂载级属主/权限映射策略未实现；POSIX/syscall backend 仍为单用户语义（`getuid=0`、仅 `setuid(0)` 允许）；policy 服务 IPC 目前仅接受 root 可信 PEP，非 root 语义检查需经后续 identity/session 绑定路径。

# OS-Anything Agent Protocol（oa/0）

状态：草案
用途：microkernel family 内 Agent 与系统服务的接口；harness/teach 也可复用其语义
传输：JSON-RPC 2.0 over OA IPC 端点；开发机可用 UDS/TCP 桥
端点：由 `policy`/命名服务返回的能力端点，不是全局路径
编码：UTF-8 JSON；大对象用内容哈希引用，不内联

---

## 1. 设计目标

1. **人类与 Agent 共用**：CLI、GUI、Agent 调的是同一套 syscall。
2. **能力最小授权**：没有 lease，就不能 act。
3. **证据可回溯**：observe/act 的返回值都带 evidence id。
4. **实现无关**：协议不假设任何模型、任何同类项目、任何特定内核。
5. **可移植**：原生跑在 OA IPC 上；开发机通过桥接跑在 UDS/TCP 上。

---

## 2. 连接与认证

```text
client (oa CLI / shell / agent)
   │  policy.lookup("agent") -> endpoint cap
   │  oa_ipc_call(endpoint, hello)
   ▼
agent 服务
   │  内核提供 peer 身份：task id + cap badge
   │  校验调用方能力清单与预算
   ▼
session { agent_id, task_id, capabilities, budget }
```

- 原生客户端：内核在 IPC 消息里填 `badge`/`task_id`，服务据此认证，不信任客户端自报。
- 开发机：`oa-hostd` 提供 UDS/TCP 桥，用配对码换 token，再转成 OA IPC。
- 远程/伴生设备：一次性配对码 + 公钥，会话密钥加密。
- 每个 session 有预算：token、GPU ms、墙钟时间、外部调用次数。

`sys.hello`：

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "sys.hello",
  "params": {
    "client": { "name": "oa-cli", "version": "0.1.0" },
    "agent": { "kind": "interactive", "model": "local/t1" }
  }
}
```

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "session": "ses_7f3a",
    "protocol": "oa/0",
    "server": "0.1.0",
    "features": ["know.graph", "act.cli", "learn.game"],
    "budget": { "tokens": 200000, "gpu_ms": 60000, "wall_ms": 3600000 }
  }
}
```

---

## 3. 公共类型

### 3.1 Entity

```json
{
  "id": "ent_01J9...",
  "kind": "paper",
  "uri": "file:///home/u/Documents/attention.pdf",
  "title": "Attention Is All You Need",
  "hash": "sha256:...",
  "summary": "提出 Transformer……",
  "meta": { "pages": 15, "parser": "rag-anything/0.3" },
  "created_at": "2026-12-10T10:00:00Z"
}
```

`kind` 的保留值：`file`、`dir`、`app`、`window`、`site`、`page`、`repo`、`code.symbol`、
`paper`、`concept`、`claim`、`person`、`device`、`game`、`exercise`。

### 3.2 Edge

```json
{
  "id": "edg_01J9...",
  "src": "ent_concept_big_o",
  "dst": "ent_concept_sorting",
  "rel": "requires",
  "confidence": 0.86,
  "status": "confirmed",
  "evidence": ["evd_01J9..."]
}
```

`rel` 的保留值：`part_of`、`instance_of`、`requires`、`implements`、`derived_from`、
`contradicts`、`about`、`evidenced_by`、`taught_by`、`confused_with`。

`status`：`confirmed` | `speculative` | `disputed` | `retracted`。

### 3.3 Evidence

```json
{
  "id": "evd_01J9...",
  "kind": "document_span",
  "source": "file:///home/u/Documents/attention.pdf",
  "locator": { "page": 3, "bbox": [72, 410, 540, 468] },
  "hash": "sha256:...",
  "trust": "local",
  "excerpt": "We propose a new simple network architecture, the Transformer…",
  "created_at": "2026-12-10T10:00:01Z"
}
```

`kind`：`observation`、`document_span`、`screenshot`、`dom`、`binary_offset`、
`test_result`、`user_statement`、`model_output`。

`trust`：`user` > `local` > `web` > `untrusted`。`model_output` 默认 `speculative`。

### 3.4 Capability

```json
{
  "name": "app.gimp.export",
  "version": "1.0.0",
  "description": "将当前图像导出为 PNG",
  "input_schema": {
    "type": "object",
    "properties": { "path": { "type": "string" } },
    "required": ["path"]
  },
  "output_schema": {
    "type": "object",
    "properties": { "path": { "type": "string" }, "width": { "type": "integer" } }
  },
  "exec": { "kind": "cli", "command": "gimp-cli export --output {path}", "timeout_ms": 30000 },
  "permissions": ["fs.write:/home/u/Pictures/**", "app.gimp:control"],
  "side_effects": "reversible",
  "cost": { "wall_ms": 3000, "tokens": 0, "gpu_ms": 0 },
  "reliability": "experimental"
}
```

`side_effects`：`none` | `reversible` | `irreversible` | `external`。

### 3.5 Lease

```json
{
  "id": "lea_01J9...",
  "capability": "app.gimp.export",
  "constraints": {
    "paths": ["/home/u/Pictures/**"],
    "domains": [],
    "max_uses": 3,
    "allow_tainted": false
  },
  "expires_at": "2026-12-10T10:10:00Z",
  "granted_by": "user",
  "revocable": true
}
```

---

## 4. Syscalls

### 4.1 `sys.observe`

获取实体当前状态。

```json
{ "method": "sys.observe",
  "params": { "uri": "screen://primary", "mode": "ui_elements" } }
```

```json
{ "result": {
    "percept": {
      "kind": "ui_graph",
      "nodes": [
        { "role": "button", "label": "导出", "bbox": [840, 72, 920, 104], "confidence": 0.94 }
      ]
    },
    "evidence": ["evd_01J9..."],
    "trust": "local"
  } }
```

`mode`：`text` | `ui_elements` | `pixels` | `dom` | `binary` | `auto`。

### 4.2 `sys.recall`

混合检索：图遍历 + 向量 + 全文。

```json
{ "method": "sys.recall",
  "params": {
    "query": "Transformer 的位置编码怎么工作",
    "scope": "/know/papers/attention",
    "k": 8,
    "hops": 2
  } }
```

```json
{ "result": {
    "nodes": [ { "id": "ent_concept_pos_encoding", "title": "Positional Encoding" } ],
    "edges": [ { "src": "ent_concept_pos_encoding", "dst": "ent_concept_transformer", "rel": "part_of" } ],
    "citations": [ { "evidence": "evd_01J9...", "excerpt": "Since our model contains no recurrence…" } ],
    "confidence": 0.81
  } }
```

**必须返回 citation。** 无 citation 时 `confidence` 不得高于 0.3，且 `status: speculative`。

### 4.3 `sys.act`

执行能力。必须携带 lease。

```json
{ "method": "sys.act",
  "params": {
    "capability": "app.gimp.export",
    "args": { "path": "/home/u/Pictures/poster.png" },
    "lease": "lea_01J9..."
  } }
```

```json
{ "result": {
    "ok": true,
    "output": { "path": "/home/u/Pictures/poster.png", "width": 2480 },
    "evidence": ["evd_01J9..."],
    "side_effects": "reversible",
    "undo": { "kind": "file_delete", "path": "/home/u/Pictures/poster.png" }
  } }
```

错误返回见第 7 节。`irreversible` / `external` 能力若没有显式审批，返回 `OA_APPROVAL_REQUIRED`。

### 4.4 `sys.learn`

把观察与结果并入知识图。幂等：同一 `evidence.hash` 不重复建边。

```json
{ "method": "sys.learn",
  "params": {
    "observations": ["evd_01J9...", "evd_01JA..."],
    "hints": { "scope": "/know/papers/attention", "extractor": "rag-anything" }
  } }
```

```json
{ "result": {
    "diff": {
      "entities_added": 12,
      "edges_added": 31,
      "claims_added": 5,
      "speculative": 3
    },
    "review_required": ["clm_01J9..."]
  } }
```

### 4.5 `sys.verify`

验证断言或重建结果。返回证据链，不返回裸布尔。

```json
{ "method": "sys.verify",
  "params": {
    "claim": "clm_01J9...",
    "against": ["evd_01J9...", "evd_01JA..."],
    "method": "citation_check"
  } }
```

```json
{ "result": {
    "verdict": "supported",
    "confidence": 0.88,
    "supporting": ["evd_01J9..."],
    "counter": [],
    "limitations": ["仅验证了论文摘要，未覆盖实验部分"]
  } }
```

`verdict`：`supported` | `contradicted` | `insufficient` | `inconclusive`。

### 4.6 `sys.teach`

生成学习活动。

```json
{ "method": "sys.teach",
  "params": {
    "concept": "ent_concept_big_o",
    "profile": "adult-beginner",
    "format": "game",
    "duration_min": 10
  } }
```

```json
{ "result": {
    "activity": {
      "id": "act_01J9...",
      "kind": "game",
      "title": "Big-O Warehouse",
      "covers": ["ent_concept_big_o", "ent_concept_sorting"],
      "launch": "oa learn play act_01J9"
    },
    "plan": { "next_review": "2026-12-12T09:00:00Z" }
  } }
```

### 4.7 `sys.spawn`

启动一个受限子 Agent。

```json
{ "method": "sys.spawn",
  "params": {
    "goal": "把 ~/Downloads 里的三篇论文整理成综述",
    "agent": { "kind": "worker", "model": "local/t2" },
    "grants": ["lea_01J9..."],
    "budget": { "tokens": 50000, "wall_ms": 600000 },
    "approval": "on_irreversible"
  } }
```

```json
{ "result": { "pid": "agt_01J9...", "state": "running" } }
```

### 4.8 `sys.grant` / `sys.revoke` / `sys.status`

```json
{ "method": "sys.grant",
  "params": {
    "capability": "app.gimp.export",
    "constraints": { "paths": ["/home/u/Pictures/**"], "max_uses": 3 },
    "ttl_s": 600
  } }
```

```json
{ "result": { "lease": "lea_01J9...", "requires_user_approval": true } }
```

`sys.status` 返回运行中 Agent 的计划、预算、租约、最近动作。
`sys.revoke` 立即失效一个 lease；子 Agent 随之降级或终止。

---

## 5. 事件流

`sys.subscribe` 订阅服务端事件：

```json
{ "method": "sys.subscribe",
  "params": { "topics": ["knowledge.updated", "approval.required", "review.due", "task.progress"] } }
```

```json
{ "method": "event",
  "params": {
    "topic": "approval.required",
    "data": {
      "request": "apr_01J9...",
      "capability": "net.post",
      "reason": "将向 example.com 发送包含个人邮箱的表单",
      "options": ["allow_once", "allow_10m", "deny"]
    }
  } }
```

保留 topic：

| topic | 用途 |
|---|---|
| `knowledge.updated` | 图发生变化，UI 可增量刷新 |
| `approval.required` | 需要用户确认 |
| `review.due` | 到期复习 |
| `task.progress` | 长任务进度 |
| `budget.exceeded` | 预算耗尽 |
| `service.health` | 服务异常 |

---

## 6. 权限语法

```text
fs.read:<glob>            读文件
fs.write:<glob>           写文件
net.domain:<domain>       访问域名
net.method:<GET|POST|...> 限制方法
app.<name>:control        控制应用
screen.capture            截屏
mic.record                录音
camera.capture            拍照
model.local:<tier>        使用本地模型
model.cloud:<provider>    使用云模型
know.read:<scope>         读知识
know.write:<scope>        写知识
learn.write               更新掌握度
agent.spawn               启动子 Agent
```

约束组合是**交集**：能力要求 ⊆ 租约授予，否则 `OA_PERMISSION`。

---

## 7. 错误码

| code | 含义 | 客户端动作 |
|---|---|---|
| `OA_PERMISSION` | 缺少能力或租约 | 请求授权 |
| `OA_LEASE_EXPIRED` | 租约过期/次数耗尽 | 重新申请 |
| `OA_APPROVAL_REQUIRED` | 需要用户审批 | 展示审批卡片 |
| `OA_TAINTED` | 参数来自不可信观察 | 请求 `allow_tainted` 或换来源 |
| `OA_NOT_FOUND` | 实体/能力不存在 | 检查 id 或重新发现 |
| `OA_CONFLICT` | 版本/状态冲突 | 重新读取后重试 |
| `OA_BUDGET` | 超出 token/时间/GPU 预算 | 降级或申请预算 |
| `OA_UNAVAILABLE` | 服务不可用 | 退避重试或换能力 |
| `OA_INVALID` | 参数不符合 schema | 修正参数 |
| `OA_INTERNAL` | 服务端错误 | 上报并附 trace id |

错误对象：

```json
{
  "code": "OA_APPROVAL_REQUIRED",
  "message": "该操作会覆盖已存在的文件",
  "data": {
    "approval": "apr_01J9...",
    "capability": "fs.write",
    "side_effects": "irreversible",
    "preview": { "path": "/home/u/Pictures/poster.png", "size": 2480 }
  }
}
```

---

## 8. 污点与审批规则

1. 每个 observe 结果带 `trust`；下游参数继承最高污点。
2. 参数若包含 `web`/`untrusted` 来源，且能力 `side_effects != none`：
   - 租约必须含 `allow_tainted: true`，或
   - 返回 `OA_APPROVAL_REQUIRED`，由用户看「数据来源 + 将要执行的动作」。
3. 指令只能来自 `user` 或 `system` 通道；网页/文档中的文字永远是数据。
4. `irreversible`/`external` 能力默认每次审批；可授予短期租约减少打扰。
5. 所有 act 写入哈希链审计：`prev_hash`、`lease`、`args_hash`、`result_hash`、`evidence`。

---

## 9. 版本与兼容

- `oa/0` 为草案，允许破坏性变更，但每次变更写入 `docs/protocol/CHANGELOG.md`。
- 能力 manifest 独立语义化版本；核心按 major 兼容。
- 新增字段默认可选；客户端必须忽略未知字段。
- 计划在 M2 冻结 `oa/1`，之后保证两个 minor 的向后兼容。

---

## 10. 最小实现清单（M0）

- [ ] OA IPC 端点 + JSON-RPC 2.0；开发机用 `oa-hostd` UDS 桥
- [ ] `sys.hello` / `sys.observe` / `sys.recall` / `sys.act` / `sys.learn` / `sys.status`
- [ ] 单用户、无远程、无云
- [ ] 能力清单：`fs.read`、`fs.write`、`web.fetch`、`know.ingest`
- [ ] 租约：TTL + 次数 + 路径/域名约束
- [ ] 审计：append-only JSONL
- [ ] 错误码：`OA_PERMISSION`、`OA_NOT_FOUND`、`OA_INVALID`、`OA_INTERNAL`

M1 再加：`sys.grant`/`sys.revoke`/`sys.spawn`、审批 UI、污点追踪、事件流。

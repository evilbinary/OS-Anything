# SKILL: OS-Anything

> 让 Agent 知道什么时候、怎么用 `osa` 来写 OS、学 OS、组装 OS。

## 这个技能能做什么

- 发现 seed：列出可学的领域（调度、页面置换、文件系统…）
- 初始化项目：把一个 seed 复制成可编辑的工作区
- 构建/运行/验证：在 `sim`、`qemu`、`metal` 上跑
- 给提示：按层级给 nudge / concept / pseudocode，不直接给答案
- 组装系统：把多个 seed + family 拼成一个 OS
- 从产品生成系统：用户只给产品名/型号时，按 `examples/06-product-to-os/README.md` 调研硬件、映射平台、生成 profile 并验证
- 从 DTS/DTB 生成系统：用 `osa dts <file>` 提取硬件清单，再按 `examples/07-dts-to-os/README.md` 映射 platform 和后续 profile
- 解释：通过后解释为什么，失败时指出概念缺口

## 何时使用

| 用户说 | 你做什么 |
|---|---|
| “我想学调度 / 页面置换 / 文件系统” | `osa seeds` → `osa init <seed>` |
| “帮我看看这个 seed 为什么不过” | `osa status --json` → `osa verify --json` → `osa hint` |
| “把调度和分页拼成一个 OS” | `osa compose <profile> --build` |
| “给我生成 XX 电子产品的 OS” | 先读 `examples/06-product-to-os/README.md`，再按产品→platform→profile→verify 的流程生成 |
| “根据这个 dts/dtb 生成 OS” | `osa dts <file> --json`，再按 `examples/07-dts-to-os/README.md` 映射 platform、标出驱动缺口 |
| “一条命令构建并跑通这个系统” | `osa run --system <profile>` |
| “构建后交互式跑 image 系统” | `osa run --system <profile> --interactive` |
| “构建真机 metal 镜像” | `osa run --system rk3568-z96a`，产物在 `out/.../metal/image/firmware.bin`；按 profile README 用 U-Boot `loady`/`go` 验证 |
| “全仓库回归” | `osa run --all` |
| “跑一下构建好的系统” | `osa run-system <sim-dir>` |
| “验证一下构建好的系统” | `osa verify-system <sim-dir>` |
| “对比 C 和 Rust 实现” | `osa compare <sim-a> <sim-b> --component <id> --workload <w>` |
| “把 baseline/default 差异变成题” | `osa tutor <sim-dir> --baseline <sim-baseline>` |
| “跑 bundle 里的某个组件” | `<sim-dir>/sim.exe <component> ...` |
| “比较一下微内核和 unikernel” | `osa compare <family-a> <family-b>` |
| “把这个 seed 发布出去” | `osa publish <seed>`（v0.5） |

## 命令契约

所有命令都支持 `--json`，返回统一信封：

```json
{
  "ok": true,
  "command": "verify",
  "run_id": "run_01J...",
  "data": {},
  "error": null,
  "next": "hint"
}
```

失败时 `ok=false`，`error.code` 是稳定字符串，`error.fix` 是下一步建议。

## 工作循环

```
status → hint → edit → build → run → verify → diff → explain
```

规则：

1. 先 `status`，不要猜。
2. 只改 `component.yml` 里 `teaching.blank.file` 指向的文件；不要改 `_base`。
3. `verify` 失败时，先看 `data.concepts`，再看 `data.suites`。
4. `hint` 有层级：1 = nudge，2 = concept，3 = pseudocode。先要 1。
5. 通过后必须 `explain`，否则不算掌握。
6. 不要为了让测试通过而改测试；测试是契约。

## 安全边界

- 不要执行 `component.yml` 之外的脚本。
- 不要访问未声明的能力/网络。
- 不要修改 `contracts/`、`system/shared/abi/`。
- 不要跳过 `verify` 直接 `run` 真机。

## 最小示例

```bash
osa list --json
osa component paging --json
osa seeds --json
osa interfaces --json
osa init paging --dir my-paging --json
cd my-paging
osa status --json
osa hint --level 1 --json
osa build --json
osa verify --json
osa explain --json
osa compose profiles/learning-os/system.yml --build --json
osa compose profiles/learning-os/system.yml --build --implementation baseline --json
osa compare out/learning-os/0.1.0/host/sim-baseline out/learning-os/0.1.0/host/sim --component sched --workload bursty --json
osa run-system out/learning-os/0.1.0/host/sim --json
osa verify-system out/learning-os/0.1.0/host/sim --json
osa run --system xiaoai-lx04 --json
osa run --system xiaoai-lx04 --interactive
osa dts /path/to/board.dts --json
osa dts /path/to/board.dtb --json
osa run --system rk3568-z96a --json
```

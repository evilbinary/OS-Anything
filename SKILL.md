# SKILL: OS-Anything

> 让 Agent 知道什么时候、怎么用 `osa` 来写 OS、学 OS、组装 OS。

## 这个技能能做什么

- 发现 seed：列出可学的领域（调度、页面置换、文件系统…）
- 初始化项目：把一个 seed 复制成可编辑的工作区
- 构建/运行/验证：在 `sim`、`qemu`、`metal` 上跑
- 给提示：按层级给 nudge / concept / pseudocode，不直接给答案
- 组装系统：把多个 seed + family 拼成一个 OS
- 从产品生成系统：用户只给产品名/型号时，按 `examples/07-product-to-os/README.md` 调研硬件、映射平台、生成 profile 并验证
- 从 DTS/DTB 生成系统：用 `osa dts <file>` 提取硬件清单，再按 `examples/08-dts-to-os/README.md` 映射 platform 和后续 profile
- 开发驱动：按接口 → binding → EL0 驱动 → libuser 客户端 → EL0 服务 → profile → 验证的顺序新增硬件驱动，见 `docs/system/DRIVER.md`
- 打包与分发：把 system/profile 或 component 打成可复现源码包，写入 `hub/`（osa-hub 子仓库），生成静态搜索页索引并支持本地安装
- 解释：通过后解释为什么，失败时指出概念缺口

## 何时使用

| 用户说 | 你做什么 |
|---|---|
| “我想学调度 / 页面置换 / 文件系统” | `osa seeds` → `osa init <seed>` |
| “帮我看看这个 seed 为什么不过” | `osa status --json` → `osa verify --json` → `osa hint` |
| “把调度和分页拼成一个 OS” | `osa compose <profile> --build` |
| “给我生成 XX 电子产品的 OS” | 先读 `examples/07-product-to-os/README.md`，再按产品→platform→profile→verify 的流程生成 |
| “根据这个 dts/dtb 生成 OS” | `osa dts <file> --json`，再按 `examples/08-dts-to-os/README.md` 映射 platform、标出驱动缺口 |
| “加一个驱动 / 让这个硬件跑起来” | 读 `docs/system/DRIVER.md`，按接口、binding、EL0 驱动、libuser 客户端、服务、profile 的顺序落地并验证 |
| “一条命令构建并跑通这个系统” | `osa run --system <profile>` |
| “构建后交互式跑 image 系统” | `osa run --system <profile> --interactive`（QEMU 串口接当前终端，Ctrl-A x 退出） |
| “选择具名运行配置 / 切 QEMU GUI” | `osa run --system <profile> --interactive -c gui`（或 `--config gui`）；临时覆盖用 `--display cocoa`、`--serial none`、`--qemu-arg=-s`（优先级 CLI > run.configs > 默认 run） |
| “编译太慢 / 调整并行编译数” | 系统构建默认按 CPU 核数并行编译；`osa build --system <profile> -j <n>`、`osa run --system <profile> -j <n>` 或 `osa compose ... --build --jobs <n>` 指定并发数，`-j 1` 串行 |
| “构建真机 metal 镜像” | `osa run --system rk3568-z96a`，产物在 `out/.../metal/image/firmware.bin`；按 profile README 用 U-Boot `loady`/`go` 验证 |
| “全仓库回归” | `osa run --all` |
| “跑一下构建好的系统” | `osa run-system <sim-dir>` |
| “验证一下构建好的系统” | `osa verify-system <sim-dir>` |
| “对比 C 和 Rust 实现” | `osa compare <sim-a> <sim-b> --component <id> --workload <w>` |
| “把 baseline/default 差异变成题” | `osa tutor <sim-dir> --baseline <sim-baseline>` |
| “跑 bundle 里的某个组件” | `<sim-dir>/sim.exe <component> ...` |
| “比较一下微内核和 unikernel” | `osa compare <family-a> <family-b>` |
| “把这个 seed 发布出去” | `osa publish <seed>`（v0.5） |
| “把这个系统/组件打包分发” | `osa package --system <profile>` / `osa package --component <id>` / `osa package --all`，默认输出到 `hub/` |
| “看看 hub 里有哪些包 / 搜索包” | `osa hub` / `osa hub --kind system\|component` / `osa hub search <query>` / `osa hub info <package>` |
| “校验 hub 包 / 更新搜索页索引” | `osa hub verify`；`osa hub index` 生成 `hub/index.json` 供 GitHub Pages 页面搜索 |
| “安装/卸载 hub 里的组件” | `osa install <component>[@version]` 或 `osa install --from <archive>`；`osa uninstall <component>`，安装后 `osa test --component <id>` |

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

## 架构与组件命名约定

- 契约 `arch` / 组件 `architectures:` 使用粗粒度大类：`arm`、`arm64`、`x86`、`x86_64`、`riscv32`、`riscv64`、`xtensa`；`x86` 为 32 位 x86（i686），`x86_64` 为 64 位 x86。
- 组件用 `compatibility.families`（适用 OS family，如 `microkernel`）、`compatibility.domain`（`kernel` / `process` / `host` / `remote`）和 `compatibility.isa`（规范 ISA 基线，如 `armv5` / `armv7a` / `armv8a` / `rv64gc` / `i686` / `x86_64`）声明适用范围；字段都支持单值或列表，通用写 `"*"`，正则写 `"re:<pattern>"`（YAML 中含 `*` 等正则字符时需加引号）。
- 组件 id 以 `arm` / `arm64` 开头：跨具体 ISA 版本/平台复用的**通用大类**组件，例如 `exception-arm64`、`aspace-arm64`。
- 组件 id 以 `armv5` / `armv7a` / `armv8a` 开头：具体架构版本 / profile 基线实现，例如 `mmu-armv5`、`mmu-armv7a`、`mmu-armv8a`、`boot-armv7a-raspi2`、`boot-armv8a-raspi3`。
- 平台/板级专用驱动直接使用设备或平台名，例如 `uart-pl011`、`bcm2836-intc`、`timer-bcm2836`。
- 不要用 `armv7` 泛指 ARMv7-A：应用处理器写 `armv7a`，微控制器（Cortex-M）写 `armv7m`。
- x86 组件按位宽区分：32 位用 `exception-x86` / `mmu-x86` / `boot-x86-qemu`，64 位用 `exception-x86-64` / `mmu-x86-64` / `boot-x86-64-qemu`。

## 驱动开发

新增硬件驱动先读 [docs/system/DRIVER.md](docs/system/DRIVER.md)。最小闭环：

1. 定义接口 `system/shared/drivers/<iface>.v1.yml`，并在 `family.yml` 的 `interfaces` 声明插槽。
2. 写 `system/shared/bindings/<iface>.ipc.yml`，用 `osa.bindings` 生成 wire/client/dispatch 与已提交的生成头。
3. 写 EL0 驱动（`components/drivers/<id>`，`role: driver`，`user.source`，`OA_*_OPS_ONLY` 保护）、libuser 客户端（`components/runtime/libuser/backend/ipc/src/<iface>.c`）、EL0 服务（`components/system/<svc>`，`mk_service_register` + endpoint）。
4. profile 增加驱动实例（同 domain → direct）和服务 app（endpoint/startup），`platform.yml` 加 dt 匹配。
5. 用 `osa validate`、`osa verify-interface`、`harness/tests/test_bindings.py`、`osa build --system ...` 验证；真机上传内核前校验 md5。

关键约束：能用 EL0 就不改内核；驱动只暴露接口，不暴露 binding；额外设备页用 `mk_map_device`，mailbox/DMA 用 `mk_phys` + 收发前后 `mk_cache_flush`；周期任务用 `mk_sleep_ticks`，不要忙等。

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

## OSHub 打包、检索与安装

`hub/` 是 `osa-hub` git 子仓库，默认仓库地址为
`https://github.com/evilbinary/osa-hub.git`，静态搜索页为
`https://evilbinary.github.io/osa-hub/`。GitHub Pages 会展示 `index.json`
中的包目录；`index.json`、`index.html`、`assets/`、`previews/` 等站点文件
不会被当成包。

包预览图：在 system profile 目录放置 `preview.png` / `preview.jpg` /
`preview.webp`（或 `cover.*`），或在 component 目录放置同名文件；也可以在
`system.yml` 的 `metadata.preview` / `component.yml` 的 `preview` 指定
相对路径或 `https://` URL。打包会自动包含图片，`osa hub index` 会提取到
`hub/previews/` 并写入 `index.json` 的 `preview` 字段，页面卡片和详情会显示。

发布时自动运行并记录文字结果：`osa package ... --verify`（别名 `--run`）。
system 会运行现有验证流程（截取验证日志/期望结果），component 会运行 host
tests（没有测试记为 `skipped`），并在归档旁生成 `<package>.result.json` 和
`<package>.result.log`。`osa hub index` 会把结果写入 `index.json` 的
`result` 字段，页面显示验证状态、摘要、checks 和日志。`osa package --all --verify`
可批量采集。

自动运行截图：`osa package --system <profile> --verify` 在 QEMU image 或 host
sim 系统没有 preview 时会自动用验证日志渲染终端风格 PNG 并写入 profile 的
`preview.png`（随包打包）；加 `--screenshot` 会强制重新生成并覆盖已有 preview，
同时自动触发 `--verify`。截图渲染使用 Pillow（缺失时仅记录文字结果，不中断打包）。
`--screenshot` 仅支持 system 包。

也可以直接运行并刷新 profile 截图（不打包）：

```bash
osa run --system <profile> --screenshot
osa run --all --screenshot
```

`osa run --system ... --screenshot` 要求 verify 开启（不能和 `--no-verify` 或
`--interactive` 同用），成功后写入 `profiles/<profile>/preview.png`；如果
`system.yml` 的 `metadata.preview` 指定了本地相对路径，则写入该路径。QEMU image
系统使用真实运行日志，host sim 系统使用 `verify.json` 的组件/suite 指标摘要；
metal 镜像只构建、没有本机运行日志，会标记为跳过。截图位置是 profile 目录内，
会随 `osa package` 打包并被 `osa hub index` 提取。

页面截图预览支持点击放大，放大弹窗可复制分享链接和图片地址。
`index.json` 已为每个包预留 `binaries: []` 字段（未来 system/component 二进制
产物下载），但当前打包和页面都不显示二进制下载。

打包（默认写入 `hub/<name>-<version>-src.tar.gz` 和 `.sha256`，不生成
`package.yml`）：

```bash
osa package --system raspi5-microkernel-userdrivers-qemu
osa package --component hello-service
osa package --component services/vfs --output hub/vfs-custom.tar.gz
osa package --all
osa package --all --kind system
osa package --all --kind component
```

查看、搜索与校验：

```bash
osa hub
osa hub --kind system
osa hub --kind component
osa hub --json
osa hub search paging
osa hub search hello --kind component
osa hub info hello-service
osa hub info learning-os-0.1.0-src.tar.gz
osa hub verify
osa hub verify --kind component
```

生成/更新 GitHub Pages 搜索索引：

```bash
osa hub index
osa hub index --hub-dir hub --output hub/index.json
osa hub index --repo https://git.example.com/team/osa-hub.git
osa hub index --source-repo https://git.example.com/team/OS-Anything.git
OSA_HUB_REPO=https://git.example.com/team/osa-hub.git osa hub index
OSA_SOURCE_REPO=https://git.example.com/team/OS-Anything.git osa hub index
```

`index.json` 会记录 `repository`（hub 仓库）与 `source_repository`（源码仓库，
默认 `https://github.com/evilbinary/OS-Anything.git`）；页面“查看源码”根据
每个包的 `source_path` 跳转 GitHub，详情支持复制 `?pkg=<包名>` 分享链接。

发布流程：

```bash
osa package --all
osa hub index
cd hub
git add -A && git commit -m "publish packages" && git push
cd ..
git add hub && git commit -m "hub: update packages"
```

`osa-hub` 推送后由 `.github/workflows/pages.yml` 自动部署；首次需在
GitHub 仓库 Settings → Pages 将 Source 设为 GitHub Actions。本地预览可执行
`cd hub && python -m http.server 8080`。

安装/卸载组件包：

```bash
osa install hello-service
osa install hello-service@0.1.0
osa install --from hub/hello-service-0.1.0-src.tar.gz
osa install --from /tmp/out/hello-service-src.zip
osa install hello-service --force
osa install hello-service --no-verify
osa uninstall hello-service
osa test --component hello-service
```

`osa install` 默认校验 `.sha256` 侧车哈希，校验 `component.yml` 后安装到
`components/<category>/<id>/`；`--no-verify` 可跳过哈希校验。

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
osa run --system armv7a-microkernel-qemu --interactive -c gui --display cocoa
osa build --system raspi5-microkernel-qemu -j 8 --json
osa dts /path/to/board.dts --json
osa dts /path/to/board.dtb --json
osa run --system rk3568-z96a --json
osa package --system xiaoai-lx04 --json
osa package --component hello-service --json
osa hub --kind component --json
osa hub search paging --json
osa hub verify --json
osa hub index --json
osa install hello-service --json
osa uninstall hello-service --json
```

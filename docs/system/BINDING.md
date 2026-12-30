# Interface 与 Binding 规范约定

状态：实现约定（生成器与校验已落地，持续同步）
日期：2026-12-16（2026-12-30 同步）
相关：[ASSEMBLY.md](ASSEMBLY.md) · [DEVELOP.md](DEVELOP.md) · `contracts/README.md` · `system/shared/abi/README.md` · `system/shared/bindings/README.md`

本文固定 OS-Anything 中 **interface 标准、具体实现、binding 规范与生成器** 的边界。新增 `wlan.v1`、`display.v1` 等接口时遵循同一约定，不再增加按设备类命名的 Python 生成器。

## 1. 三层职责

```text
Interface 标准 YAML
  system/shared/abi/<interface>.yml 或 system/shared/drivers/<interface>.yml
        │  方法、类型、错误、语义；与语言、binding、传输无关
        ▼
Binding 规范 YAML
  system/shared/bindings/<interface-base>.<binding>[.<variant>].yml
        │  该 interface 在一种 binding 类型下的 wire/操作映射/provider 适配/策略
        ▼
语言后端生成器
  读取 Interface YAML + Binding 规范 YAML + AssemblyPlan
        │
        ▼
   生成对应语言/工具链的 binding 调用实现、provider 适配、dispatch 与路由配置
```

### 1.1 Interface 标准

- 一个接口类别只有一个公共 id（例如 `block.v1`），定义在 `system/shared/abi/` 或 `system/shared/drivers/`。
- 文件名为 `<id>.yml`，YAML 的 `id` 必须与文件名一致，id 以 `.vN` 结尾。
- Interface YAML 只描述函数调用 ABI、类型、方法、错误和语义；不写 IPC message 布局、不写 direct ops 符号、不写 endpoint/cap/SHM 等绑定细节。
- 具体实现（例如 `virtio-blk`、`sdhci-rk3568`）必须遵守对应 Interface 标准，组件清单只声明 `provides` / `requires`、实现源码、资源和语言无关约束。
- 组件清单不得写 binding 专属或代码生成专属元数据（如某驱动导出的 ops 符号名、某服务的绑定配置）；严格 schema 会拒绝未知字段。

### 1.2 Binding 规范

- 每个 Binding YAML 只描述 **一个 Interface + 一种 binding 类型**。
- 文件名/id 约定：
  - `id` 必须等于文件名去掉 `.yml`；
  - `interface` 必须是已存在的 Interface 标准 id；
  - 文件名以 `<interface-base>.` 开头（`block.v1` 的 base 是 `block`，`fs.v1` 的 base 是 `fs`）；
  - 文件名/ id 必须包含 binding 类型段（`direct`、`ipc`、`syscall`、`rpc`），允许附加变体段，例如 `ping.echo.ipc.yml`。
- Binding YAML 必须包含 `apiVersion: osa/v0`、`kind: Binding`、`id`、`interface`、`binding`、`operations`，并由对应语言的 generator 校验/消费。
- Binding 规范描述该 binding 类型需要的操作、opcode/参数/结果、wire/codec 布局、transport/session/SHM 策略、provider ops 适配和语言/工具链后端字段。它不能反向替代 Interface 标准。
- 同一 Interface 可以有多份 Binding 规范，例如 `block.ipc.yml`、`block.direct.yml`、`block.rpc.yml`；每份规范各自对应一种 binding 类型。

### 1.3 生成器与实现

- 通用生成流程由三部分组成：
  1. 语言无关的 Assembly/binding 规划（读取 `AssemblyPlan` 的 domain/instance/link 与 interface/binding 规范）；
  2. Interface 标准校验（方法/类型/错误的一致性）；
  3. 按 `language` / `toolchain` 选择的语言后端，从同一组 `(Interface YAML, Binding YAML)` 生成该语言 binding 调用实现、provider 适配、server dispatch 和路由配置。
- C 是当前已实现的语言后端；Rust 等语言以后增加自己的通用语言后端，而不是为每个设备复制一份 C/Python 生成器。
- **禁止**为单个接口/设备增加独立生成器，或在 harness 核心写死某个接口的 symbol/类型/路由特例；历史过渡生成器已移除，新接口统一复用通用 binding 规划与语言后端。
- 接口专属的运行时语义（如 handle 表、session 生命周期、错误映射）放在对应接口/binding 的可复用运行时库或 Binding 规范 policy 中，不放进通用装配核心。

## 2. 当前仓库对应关系

以 block 为例：

```text
system/shared/drivers/block.v1.yml        # Interface 标准（唯一公共 block id）
system/shared/bindings/block.ipc.yml      # block.v1 的 IPC binding 规范
components/drivers/virtio-blk/            # 实现 block.v1 标准的 provider
components/drivers/sdhci-rk3568/          # 实现 block.v1 标准的 provider
components/services/block/                # block 服务核心（回链接实现）
components/system/block/                  # block 服务进程入口 main.c
```

- `virtio-blk` / `sdhci-rk3568` 不声明 ops 符号或绑定元数据；它们遵守 `block.v1` 标准，由语言后端按 `block.v1` + direct binding 规范生成 adapter。
- `block.ipc.yml` 由通用 binding 生成器读取，生成 IPC client/wire/dispatch 等绑定实现。
- AssemblyPlan 只提供实例/链接/端点/device_id 等拓扑信息；binding 调用实现来自 `(block.v1.yml, block.ipc.yml, language)`。

以后新增 WLAN：

```text
system/shared/abi/wlan.v1.yml             # 新 Interface 标准
system/shared/bindings/wlan.ipc.yml       # wlan.v1 的 IPC binding 规范
components/drivers/<wlan-driver>/         # 实现 wlan.v1 标准
```

只需补充标准、binding 规范和实现，由通用生成器/语言后端生成调用实现；不新增 `wlangen.py`，不改 harness 核心。

## 3. 检查器约定

以下规则由 `osa validate` 和 `osa run --all` 的契约校验（`harness/osa/spec.py`、`harness/osa/pipeline.py`、`harness/osa/bindings.py`）强制：

- `contracts/binding.schema.yml` 校验 `kind: Binding` YAML 的基本结构与字段；
- Binding YAML 的 `id` 必须与文件名一致；
- Binding YAML 的 `interface` 必须指向已存在的 Interface YAML，且符合 `.vN` 命名；
- Binding YAML 的 `id`/文件名必须以对应 `<interface-base>.` 开头并包含实际 `binding` 类型段；
- Interface YAML 的 `id` 必须以 `.vN` 结尾且与文件名一致；
- `bindings.py` 的 `load_binding` 检查 `apiVersion`/`kind`/`id`/`interface` 与操作定义（opcode、参数 word、长度等）；
- `contracts/component.schema.yml` 使用严格模式（`additionalProperties: false`），组件清单不能加入 `adapters.*.ops` 等代码生成/绑定专属字段；
- 所有 binding 规范及其对应 interface 都会进入 `osa run --all` 的契约校验计数；
  对声明了 binding 规范的 interface，`osa run --all` 还会自动执行
  `verify-interface` 源码函数签名校验（无活跃 provider 的规范记为 skipped）。

实现代码校验：

`osa verify-interface <interface-id>` 读取 Interface YAML，检查所有活跃的
provider 组件（`status != planned`，也可用 `--component` 指定单个组件）：

- 按 `compatibility.languages` 校验组件 language；
- 解析实现源码中的函数定义（C/C++、Rust），要求 Interface 的每个方法都存在，
  返回类型、参数个数和参数类型（含 `const`、指针、类型别名归一化）与 Interface
  YAML 一致；
- 缺失实现、`static` 函数、语言不匹配或签名不匹配都会使命令失败；
- `status: planned` 的占位组件会跳过并在结果中列出。

```bash
osa verify-interface block.v1
```

相关命令：

```bash
osa validate system/shared/abi/block.v1.yml
osa validate system/shared/bindings/block.ipc.yml
osa verify-interface block.v1
osa run --all
```

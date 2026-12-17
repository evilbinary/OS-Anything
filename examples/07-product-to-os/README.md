# 06 · 产品 → OS：从一句产品名生成可运行系统

> **用户原话**：生成小米 的小爱 lx04 系统
>
> **Agent 产出**：一个可构建、可验证、可交互运行的 OS-Anything profile。
> **不是**：可刷入真机的 Android / 固件镜像。

本示例把“用户只说一个电子产品，Agent 自动生成 OS”这件事固化成可复用的流程。
实例就是仓库里的 `profiles/xiaoai-lx04/`；先读这一页，再照着做下一个产品。

---

## 1. 先明确边界

| 情况 | 正确做法 |
|---|---|
| 仓库里已有该架构的 boot、驱动和 family | 可以做 `target: metal` 的 profile，`osa plan` 能完整解析 |
| 没有 boot / 显示 / 音频 / Wi-Fi 驱动 | 做 `<product>-qemu` 替身平台，在 QEMU `virt` 上复刻软件形态 |
| 用户要求“能刷进真机” | 明确说明还缺什么；不要把 QEMU 替身说成真机固件 |

LX04 属于第二种：QEMU 没有 LX04 机器模型，仓库也没有 MT8167A 的显示/音频/Wi-Fi 驱动，
所以平台 id 是 `xiaoai-lx04-qemu`，并在 profile 的 `hardware.note` 里写明不可刷机。

---

## 2. 调研硬件规格

至少确认：SoC、CPU、内存、存储、显示、音频、网络、启动链。

LX04（小米小爱触屏音箱）的本次调研结果：

| 项目 | 规格 |
|---|---|
| 型号 | LX04 |
| SoC | MediaTek MT8167A 级 |
| CPU | 4 × Cortex-A35 |
| 内存 | 1 GiB |
| 存储 | 4 GiB eMMC |
| 显示 | 3.97 英寸 800×480 触摸屏 |
| 音频 | 麦克风阵列 + 扬声器 |
| 网络 | Wi-Fi 2.4/5 GHz + 蓝牙 |
| 原厂系统 | Android 8.1 |

把这些写进 profile 的 `hardware` 段，而不是只写在聊天里：

```yaml
hardware:
  model: LX04
  product: 小米小爱触屏音箱
  soc: MediaTek MT8167A
  cpu: 4x Cortex-A35
  ram: 1GiB
  storage: 4GiB eMMC
  display: 3.97in 800x480 touch
  audio: microphone array + speaker
  wireless: Wi-Fi 2.4/5 GHz + Bluetooth
  note: "QEMU 没有 LX04 机器模型；本 profile 在 virt 上复刻其软件形态，不是可刷入真机的固件。"
```

规则：型号不确定时标注“级/约”，不要编造精确型号。

---

## 3. 映射 platform

不要从零发明一个 platform。先找仓库里能跑通的架构和 family：

```text
xiaoai-lx04
  → baremetal@0.1
  → target: qemu
  → platform: xiaoai-lx04-qemu
  → toolchain: aarch64-none-elf
```

平台 YAML 的关键点：

```yaml
apiVersion: osa/v0
kind: Platform
id: xiaoai-lx04-qemu
arch: arm64
firmware: baremetal
boot: boot-arm64-virt
dtb: true
cpu:
  model: cortex-a35
  cores: 4
memory:
  default: 1GiB
  emmc: 4GiB
devices:
  - match: mmio:0x09000000
    driver: uart-pl011
  - match: mmio:0x08000000
    driver: gic-v2
  - match: dt:arm,armv8-timer
    driver: timer-arm-generic
  - match: mmio:0x0a000000
    driver: virtio-blk
    note: QEMU virtio-mmio 块设备；disk.img 按 ext2 布局自动定容
  - match: dt:panel,lx04
    note: 触摸屏；display/input 驱动仍为 planned
```

规则：

- `devices[].driver` 必须是真实存在的 driver 组件，且 `match` 命中它的 `matches`。
- 还没实现的硬件（屏幕、音频、Wi-Fi）可以只写 `match` + `note`，不要挂一个假的 driver。
- QEMU 替身平台用 `-qemu` 后缀，和真机 profile 区分。

---

## 4. 选 components

最稳的起点是复制一个已经验证过的同类 profile，而不是从“最小集合”猜。
LX04 直接沿用了 `raspi5-qemu` 的 ARM64 baremetal 组件集：

```text
kernel-posix, cpu-arm64, uart-pl011, pmm, mmu-armv8a, aspace-arm64, loader-elf,
process, syscall, usercopy, syscall-posix, vfs, oafs, virtio-blk,
fat32, ext2, sched, timer, exception-arm64, context-arm64,
irq, gic-v2, timer-arm-generic
```

注意：`vfs` 的 `requires` 包含 `oafs.v1 / oafs2.v1 / fat32.v1 / ext2.v1`，
所以这些组件必须一起选；少一个会在 `osa compose` 阶段报 unresolved requirement。

选完先跑：

```bash
osa plan profiles/xiaoai-lx04/system.yml
```

检查 `interfaces` 里每个槽位都有 provider，`devices` 里没有指向不存在的 driver。

---

## 5. 写产品行为

OS 不能只有内核。给 LX04 增加的“产品层”是：

```text
components/user/xiaoai/src/xiaoai.c   语音助手 demo + 交互 REPL
profiles/xiaoai-lx04/system.yml       build.user_apps / user_files / boot.sh
```

能力：

- 唤醒词（小爱同学）、天气、音乐、智能家居、时间、状态；
- 启动计数写入 `/ext2/xiaoai.state`，验证 ext2 持久化；
- `xiaoai demo` 自动演示，`xiaoai` 进入交互 REPL；
- 演示结束后进入 `oa>` shell。

`boot.sh` 保持可重复验证：

```text
xiaoai demo
xiaoai status
echo xiaoai shell ready
```

---

## 6. 加 verify 断言

`verify.expect` 用**稳定**的 ASCII 标记，不要把每次都变化的启动计数写进去：

```yaml
verify:
  kind: image
  timeout: 45
  expect:
    - "[oa] kernel-posix"
    - "[oa] block capacity=196608"
    - "[xiaoai] Xiao Ai LX04 system 0.1.0"
    - "[xiaoai] storage: boot counter ok"
    - "[xiaoai] weather ok"
    - "[xiaoai] music ok"
    - "[xiaoai] demo done"
    - "[xiaoai] status model=LX04"
    - "[sh] ready"
    - "oa>"
```

完整列表是 19 条；见 `profiles/xiaoai-lx04/system.yml`。

---

## 7. 验证与运行

```bash
# 契约
osa validate profiles/xiaoai-lx04/system.yml

# 解析
osa plan profiles/xiaoai-lx04/system.yml

# 构建 + QEMU 断言
osa run --system xiaoai-lx04
# => verify-image: 19/19 expectations

# 交互式：构建后把 QEMU 接到当前终端
osa run --system xiaoai-lx04 --interactive
# 已构建过可以加 --no-build
# 退出 QEMU：Ctrl-A 然后 x
```

交互输出：

```text
[sh] ready
oa> xiaoai
[xiaoai] Xiao Ai LX04 system 0.1.0
[xiaoai] soc MT8167A cpu 4x Cortex-A35 ram 1GiB storage 4GiB
[xiaoai] you> 小爱同学
[xiaoai] xiaoai> 我在
[xiaoai] you> 播放音乐
[xiaoai] xiaoai> 正在播放《星际漫游》（演示）。
[xiaoai] you> 退出
[xiaoai] xiaoai> 再见
```

---

## 8. 可复用 Prompt（给下一个 Agent）

```text
用户：生成 <产品名/型号> 的 OS。

请按 examples/07-product-to-os/README.md 的流程执行：

1. 调研并记录 SoC / CPU / 内存 / 存储 / 显示 / 音频 / 网络 / 启动链；
   不确定的规格标注“级/约”，不要编造。
2. 判断真机支持：没有 boot 和驱动时，创建 <product>-qemu 平台，
   在 profile.hardware.note 写明“QEMU 替身，不是可刷机固件”。
3. 从一个已验证的同类 profile 复制组件集；platform 的 driver 必须存在且 match 命中。
4. 生成 profile + 用户态产品 demo + boot.sh；把持久化状态写到 ext2。
5. verify.expect 用稳定 ASCII 标记，不绑定每次变化的计数。
6. 依次运行：osa validate → osa plan → osa run --system <name>；
   最后用 osa run --system <name> --interactive 验证交互。
7. 汇报：新增文件、验证证据（x/y assertions）、交互方式、真机限制。
```

---

## 9. 检查清单

- [ ] 硬件规格查过并写进 `hardware`
- [ ] 明确区分真机平台和 QEMU 替身平台
- [ ] `platform.devices[].driver` 都存在且 `match` 命中
- [ ] 组件覆盖全部 `requires`（尤其 `vfs` 的四个文件系统依赖）
- [ ] 有产品行为（app + boot script），不只是空内核
- [ ] `verify.expect` 是稳定字符串
- [ ] `osa plan` 通过
- [ ] `osa run --system <name>` 断言全部通过
- [ ] `osa run --system <name> --interactive` 可进入 shell 并正常退出
- [ ] 文档写明“不可刷真机”的边界

---

## 10. 这次踩到的坑

| 现象 | 原因 | 处理 |
|---|---|---|
| 能输入字符，Enter 不提交 | QEMU raw 模式发 `\r`，`oa_read_line()` 只认 `\n` | `\r`/`\n` 都结束一行，并吞掉 CRLF 的后一个 LF |
| QEMU 里不知道咋退出 | `-serial stdio` 不提供 Ctrl-A escape | image 运行脚本改用 `-serial mon:stdio`，`Ctrl-A x` 退出 |
| 启动计数断言不稳定 | 每次启动计数递增 | 断言 `[xiaoai] storage: boot counter ok`，不绑数值 |
| 盘容量断言 | 按 ext2 布局自动取 96 MiB，块大小 512B | `96M / 512 = 196608`，断言 `block capacity=196608` |
| 少选 fs 组件 | `vfs` 同时 require oafs/oafs2/fat32/ext2 | 直接复制已验证组件集 |

---

## 11. 相关文件

- `profiles/xiaoai-lx04/system.yml`
- `profiles/xiaoai-lx04/README.md`
- `system/platforms/xiaoai-lx04-qemu/platform.yml`
- `components/user/xiaoai/`
- `components/runtime/libuser/src/libuser.c`
- `harness/osa/pipeline.py`（`--interactive`）
- `harness/osa/image_verifier.py`（交互式 image 会话）

# xiaoai-lx04

小米小爱触屏音箱 LX04 风格的 OS-Anything profile。

这不是可刷入真机的固件，也不是 Android 系统镜像。它把 LX04 的硬件规格和产品形态映射到
OS-Anything 现有的 ARM64 baremetal 栈上，在 QEMU `virt` 上跑一个可验证的“小爱助手”系统：

- 4 英寸触屏、麦克风阵列、扬声器和 Wi-Fi 以 profile 的 `hardware` / `policy` 元数据描述；
- 串口控制台作为屏幕和语音通道的替身；
- `xiaoai` 用户态应用演示唤醒、天气、音乐、智能家居和运行状态；
- 启动计数写入 `/ext2/xiaoai.state`，验证 ext2 持久化；
- 演示结束后进入 `oa>` shell，可继续输入命令或再次运行 `xiaoai`。

## 硬件对照

| 项目 | LX04 | 本 profile |
|---|---|---|
| SoC | MediaTek MT8167A | QEMU `cortex-a35` |
| CPU | 4 × Cortex-A35 | 单核调度，QEMU `virt` |
| 内存 | 1 GiB | 1 GiB |
| 存储 | 4 GiB eMMC | 按 ext2 布局自动生成 96 MiB sparse `disk.img` |
| 屏幕 | 3.97 英寸 800×480 触摸屏 | `hardware.display` 元数据，串口替身 |
| 音频 | 麦克风阵列 + 扬声器 | `hardware.audio` 元数据，串口替身 |
| 网络 | Wi-Fi 2.4/5 GHz + 蓝牙 | `policy.network: planned` |
| 启动 | LX04 原厂引导链 | `boot-arm64-virt`（QEMU 专用） |

QEMU 没有 LX04 机器模型，所以平台 id 是 `xiaoai-lx04-qemu`，与 `arm64-virt-qemu` 一样用
`-M virt,gic-version=2` 模拟。

## 运行

```bash
# 只解析关联链
osa plan profiles/xiaoai-lx04/system.yml

# 构建并跑 QEMU，断言 19 条串口输出
osa run --system xiaoai-lx04

# 交互式：构建后把 QEMU 接到当前终端（跳过自动 verify）
osa run --system xiaoai-lx04 --interactive

# 已经构建过时，直接进入交互
osa run --system xiaoai-lx04 --interactive --no-build

# 也可以直接跑镜像脚本
sh out/xiaoai-lx04/0.1.0/qemu/image/run-qemu.sh
```

交互模式会停在 `oa>`；输入 `xiaoai` 进入助手 REPL。退出 QEMU 用 `Ctrl-A` 再按 `x`
（`-serial mon:stdio` 的 QEMU escape）。

交互示例：

```text
oa> xiaoai
[xiaoai] Xiao Ai LX04 system 0.1.0
[xiaoai] status model=LX04 ...
[xiaoai] you> 小爱同学
[xiaoai] xiaoai> 我在
[xiaoai] you> 播放音乐
[xiaoai] xiaoai> 正在播放《星际漫游》（演示）。
[xiaoai] you> 退出
[xiaoai] xiaoai> 再见
```

## 当前边界

- 语音识别、TTS、音频编解码没有真实驱动；`xiaoai` 的回复是用户态演示数据。
- 触摸屏、Wi-Fi/蓝牙、电源管理和真机启动链都还没有实现。
- 不修改、不刷写真实 LX04；真机固件需要反向工程硬件并补齐驱动/引导链后才能讨论。
- 组件集与 `arm64-qemu` 共用同一套 ARM64 baremetal 内核、POSIX 最小实现和 ext2。

## 相关文件

- `profiles/xiaoai-lx04/system.yml`
- `system/platforms/xiaoai-lx04-qemu/platform.yml`
- `components/user/xiaoai/`

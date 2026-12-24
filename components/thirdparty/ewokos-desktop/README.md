# ewokos-desktop

第三方 [purefactory/ewokos-desktop](https://github.com/purefactory/ewokos-desktop)
（commit `5bbb9cf01fb29b56bf3bb35e3a7f4823658764ac`）的 OS-Anything 移植。

上游是面向 EwokOS 的原生桌面环境：Desk Protocol v1.0/v1.1 合成器 `deskd`、
多流音频混音 `audiod`、X 兼容桥 `xdeskd`、Subsurface 媒体/3D 引擎、Rust
`/bin/nsh` 运行时和 TSX 应用。本组件先移植其中**可跨 OS 复用的 C 核心**，
并提供 OS-Anything 的 `display.v1`/内存渲染后端与桌面 Shell 演示：

- **Desk Protocol v1.0/v1.1/v1.2/v1.3**（`$third_party/libs/protocol`）：
  - 完整协议头 `desk/desk.h`、`geometry.h`、`display.h`、`surface.h`、
    `window.h`、`input.h`、`protocol.h`、`transport.h`、`version.h`
  - 几何/显示形状裁剪参考实现 `desk_geometry.c`（矩形、圆形/圆角显示、
    safe rect、damage clip）
  - 线协议校验/版本协商/能力位/UTF-8 截断与事件环辅助 `desk_protocol.c`
- **libdesk 协议客户端头**（`$third_party/libs/libdesk`）：
  - `desk/client.h` 完整声明 Desk Protocol 各版本连接、surface、窗口、
    theme/WM/IME/剪贴板与事件 API，便于应用共享协议定义（其 EwokOS
    `/dev/desk` 传输实现本次未编译，见“限制”）
- **libdui 绘制与主题 token 子系统**（`$third_party/libs/libdui`）：
  - SDF 抗锯齿圆角矩形、描边、圆形、阴影、毛玻璃渐变等
    `dui_draw.c` 原样保留（仅打一个可移植 `sqrt` 补丁去掉 libm 依赖）
  - `desk_simd.h` 新增 ARM64 NEON BT.601 NV12→ARGB8888 转换与带不透明度
    的直通 alpha blend 行内核（带标量回退）
  - CSS 变量风格主题 token 加载 `dui_theme.c`（支持 `extends` 继承链、
    `#RGB/#RRGGBB/#RRGGBBAA`、px 值、字体 token 下限和编译期内置
    macos-light 默认值）
  - `gfx.h` 的 ARGB8888 填充/渐变/8x16 点阵文字辅助
- **协议更新**：`desk_rep_query_gpu_t.reserved` 更名为
  `compositor_fps`（实时合成器帧率），新增
  `DESK_WIN_SHOW_GENIE_RESTORE=2`（Dock 恢复/休眠唤醒 Genie 映射）。
- **OS-Anything port 层**（`port/`）：
  - `desk_compat.c`：上游 `dui_theme.c` 的文件读取/环境变量适配。Host
    单测走 stdio；EL0 走 libuser `oa_open/oa_lseek/oa_read/oa_close`，
    没有 `/etc/desk` 时自动回退到编译期内置主题
  - `dui_font_osa.c`：保持上游 `dui_font.h` / `dui_text_*` API，用内置
    8x16 点阵字体的回退实现，不依赖 EwokOS fontd/FreeType/TTF
  - `desk_port.h` / `desk_port.c`：提供内存 XRGB8888 表面和 32bpp
    `display.v1` 映射后端、刷新、FNV 校验和、P6 PPM 截图接口
  - `desk_demo.c`：使用上游主题 token 和 libdui 图元绘制 480x270 桌面
    Shell 示例（壁纸渐变、MenuBar、带阴影/圆角标题栏/红黄绿交通灯按钮的
    窗口、Dock 图标栏）；无像素输出时仍可走 host 单测截出预览图

## 上游补丁

`port/patches/` 只包含与 OS-Anything 可移植性相关的两个最小补丁：

1. `0001-osa-theme-io.patch`：`dui_theme.c` 的 EwokOS `vfs_readfile`/
   `getenv` 路径改为调用 `desk_compat.h` 的 `desk_read_text_file`/
   `desk_getenv`，让同一份主题加载器在 host 和 EL0 都可工作。
2. `0002-osa-portable-sqrt.patch`：`dui_draw.c` 将 `__builtin_sqrtf`
   替换为内联 fast-inverse-sqrt + Newton 迭代的 `f_sqrt`，避免
   freestanding EL0 目标链接 libm。

## 使用

在 profile 的 `build.user_libs` 中加入 `ewokos-desktop`，应用包含
`desk_port.h`（同时可使用上游 `desk/*.h`、`dui/dui_draw.h`、
`dui/theme.h`）：

```c
#include "libuser.h"
#include "desk_port.h"

static uint32_t fb[OA_DESKTOP_DEMO_WIDTH * OA_DESKTOP_DEMO_HEIGHT];

oa_desktop_port_init();
oa_desktop_display_t disp;
if (oa_desktop_mem_display_create(&disp, OA_DESKTOP_DEMO_WIDTH,
                                  OA_DESKTOP_DEMO_HEIGHT, fb,
                                  sizeof(fb) / sizeof(fb[0])) != 0) {
    /* 初始化失败 */
}
oa_desktop_render_demo(&disp);
oa_desktop_refresh(&disp);
```

有 `display.v1` 设备时可用 `oa_desktop_display_create(&disp, 0)` 直接
映射 32bpp 显存；无显示服务的 backend 返回负值，可回退到内存表面。

直接使用上游主题/图元：

```c
dui_theme_load_default();
uint32_t accent = dui_theme_color("--color-accent");
dui_draw_rrect_fill(&disp.gfx, 10, 10, 120, 32, 8, accent);
```

## 截图与验证

`components/user/ewokos-desktop-test` 同时是常驻桌面示例：在
`raspi3-microkernel-qemu` 中通过 xclient 创建窗口并最大化铺满屏幕，持续
渲染桌面 Shell（进程名 `ewokos-desktop`，可在 `ps` 看到）；收到
`RESIZE`/`RESTORE` 会重建表面并按新尺寸重绘，收到 `CLOSE` 才退出。
没有 xserver 时回退到 480x270 内存渲染、像素校验和 PPM 截图
`/ext2/ewokos-desktop.ppm`。

Host 单测覆盖三组：

- `ewokos-desktop-port-unit`：协议校验、事件环、主题文件加载、libdui
  SDF 绘制、字体回退、桌面 demo 像素与 PPM 截图（默认写
  `out/ewokos-desktop-preview.ppm`；仓库 `preview.png` 由该截图转换）
- `desk-geometry-unit`：直接运行上游 `tests/test_geometry.c`（89 checks）
- `desk-protocol-unit`：直接运行上游 `tests/test_protocol.c`（557 checks）

```bash
PYTHONPATH=harness python -m osa test --component ewokos-desktop
```

## 限制

- 上游 `native/deskd`、`audiod`、`xdeskd`、`media/*`、`taskmgr`、
  Rust `nsh/runtime` 与 TSX 应用依赖 EwokOS vdevice `/dev/desk`、
  displayman/libgraph/g2d、FreeType/fontd 和 EwokOS ABI，本次未编译；
  后续如接入需在 OS-Anything 上另写 transport/compositor 适配。
- 本次没有编译 `libs/libdesk/src/client.c` 的 EwokOS `/dev/desk` 传输层
  （依赖 ewoksys vfs/shm/proto ABI），但 `desk/client.h` 协议客户端接口、
  协议头与参考编解码/几何/校验 API 已全部可用。
- 字体使用内置 8x16 点阵回退；上游 FreeType 抗锯齿字体与
  `/etc/desk/fonts.json` 未加载。
- 上游仓库未声明独立许可证文件；本组件 `port/` 与测试适配代码按
  Apache-2.0 提供，使用上游源码请遵循其仓库约定。

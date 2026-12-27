# yui

第三方 [evilbinary/yui](https://github.com/evilbinary/yui)（`main`
`76c60f0c`）声明式 JSON UI 引擎的 OS-Anything EL0 完整移植。

## 特性

- 通过 `third_party.urls` 优先使用本地目录 `/Users/evil/dev/c/yui`，不存在时
  回退到上游 commit `76c60f0c` 归档下载并校验 sha256，应用
  `port/patches/0001-osa-embedded-backend.patch` 启用上游
  `YUI_BACKEND_EMBEDDED` 类型系统。
- 此前通用修复（本地 style 覆盖主题/焦点状态、终端 UTF-8 渲染、
  `text_syntax_c` 嵌入式头文件顺序、截图父目录检测、Tab 内容层重绘、
  embed 字体 weight 合成粗体，以及 `M_PI` 可移植定义）均已同步到上游
  `evilbinary/yui` `main`；OS-Anything 不再保留额外补丁。
- 已同步的上游渲染/交互优化（`76c60f0c`）：
  - 上游仓库补充 `docs/images/logo.png` 并在 `README.md` 顶部展示
  - Label 不再跨过半透明/毛玻璃/图片父层用更上层的纯色擦旧字，避免暗色
    Shell 菜单栏、快捷面板上出现黑色文字底块
  - List / Treeview 默认内置 4px 内边距，统一读取 layer/theme `padding`，
    并让 Treeview 渲染、选中背景、点击命中与滚动区域保持一致
  - 默认组件尺寸/间距优化（统一 26px 控件与行高）：List / Treeview
    （缩进 16）/ Select / Menu（最小宽 120）/ Tab / Dialog 按钮 /
    Pagination 项 / Draggable 手柄统一 26px；Input 无显式尺寸时默认
    160×26、内边距 4×8 与圆角 6；Button 无显式尺寸时默认 88×26、圆角 6、
    图标间距 6；Menu 圆角 6；Dialog 按钮间距 12/圆角 6；Checkbox 标签间距 8
    与圆角 4；Pagination 间距 6/圆角 6/字号 12；Text 默认内边距 8/行号区 44；
    Loading 线宽 3；Scrollbar 厚度 6；Clock 指针与中心点细化
  - 上游 `mocha` 主题同步默认圆角、字号与组件尺寸/间距（含 List/Treeview/
    Table/Pagination/Dialog/Menu 等）
  - Terminal 改为按连续同色文本批量渲染，使用统一行基线，修复字形高低不平
  - 嵌入式字体合成粗体按字形 advance 增加 1px，配合真实 Bold 字体回退
  - Clock 仅设置 `radius` 时按比例缩放默认指针长度，并让 `handWidth` 生效
  - Radiobox 修复为真正的圆形单选按钮并解析 `style` 颜色
  - Checkbox 支持圆角并按填充亮度自动选择勾选标记颜色
  - Select 修正下拉箭头方向；Sash 修正纵横方向圆点并改为圆形
  - Menu 自动宽度改为真实字体测量，并保留显式宽度为最小宽度
  - Text 行高按字号自动计算并支持 `lineHeight`，单行垂直居中保持按字形高度
  - Terminal 以字体实际等宽步进计算单元格，输出后自动重新显示 prompt
  - Dialog 圆角不再残留直角背景；Scrollbar 支持显式矩形、`target` 指定目标
  - Tab 内容层可被 `find_layer_by_id` 找到（Connector/Sash 端点解析）
  - 修复 Tab 等组件析构时共享字体/资源过早释放导致的重复释放
  - 主题规则支持 `fontWeight`，层析构/组件析构顺序更安全
- 完整编译上游 YUI C 核心与 mquickjs JavaScript 运行时：
  - 加入上游 `lib/mquickjs`（mquickjs/cutils/dtoa/libm）与
    `lib/jsmodule-mquickjs` + `lib/jsmodule/js_common.c`，注册 `YUI.*`
    JS API（`setText/getText/show/hide/setBgColor/update/renderFromJson/
    themeLoad/themeSetCurrent/...`），支持 JSON 根级 `"js": [...]`、
    `events`（`onClick`/`onLoad` 等）与 `js_module` 事件桥接；`port/yui_js.c`
    仅提供 Socket/Game/Timer/Perf 未使用入口的空实现与 `js_yuistdlib` ROM 表
    （AArch64 使用 64 位 `yui_stdlib.h`），`port/yui_port.c` 在应用初始化时
    加载 JSON 中的 JS 并保留原有 C API；EL0 musl 补充
    `gmtime/gmtime_r/strftime/langinfo/__tm_to_secs` 与 AArch64 `setjmp/longjmp`。
  - 全部 26 个内置组件：`View` / `Label` / `Button` / `Progress` / `Input` /
    `Image` / `List` / `Grid` / `Checkbox` / `Radiobox` / `Text` / `Treeview` /
    `Tab` / `Slider` / `Select` / `Scrollbar` / `Menu` / `Dialog` / `Clock` /
    `Sash` / `Table` / `Pagination` / `Loading` / `Connector` / `Draggable` /
    `Terminal`
  - 核心模块：JSON Layer 解析、布局、渲染、事件、焦点、弹窗、主题、动画、
    input state、perf、截图、主题管理器
  - 文本辅助：`text_edit_history`、`text_style_runs`、`text_syntax(_c)`
  - 游戏运行时 `src/game/*`（`port/game_audio_os.c` 提供无声卡环境下的
    `game_audio_*` 空实现）
  - 终端组件使用上游 `lib/libtsm`
- `port/backend_os.c` 实现完整 `backend.h`：
  - 渲染目标：调用者提供的 XRGB8888 内存帧缓冲、32bpp `display.v1`
    映射帧缓冲、EL0 xserver/xclient 窗口（弱链接，无 xclient 时自动降级）
  - TTF 字体：复用上游 `src/backend/backend_embed_font.c` + `stb_truetype`，
    支持字重、UTF-8、LRU 文本纹理缓存与字位图缓存；无 TTF 时回退内置 3×5
    点阵字体
  - 图片：`port/stb_image.h`（v2.30，public domain）解码 PNG/JPEG/BMP/GIF/
    TGA/PSD/HDR 等到 RGBA8888 纹理，支持文件路径与 `data:image/...;base64`
  - 绘制：矩形、圆角、边框、阴影、多色/水平/垂直渐变、抗锯齿线段/圆弧/
    贝塞尔、裁剪、双线性纹理缩放/裁剪/tint、毛玻璃 backdrop filter（盒式
    模糊+饱和度/亮度）
  - 输入：xclient 鼠标/滚轮/键盘事件分发到 Layer 树，支持直接注入事件、
    tap、wheel、key、text 输入；键盘码兼容 usb-hid ASCII 与 X11 方向键码
  - 截图：复用上游 `screenshot.c` + `stb_image_write` 输出 PNG；保留
    `oa_yui_screenshot_ppm()` PPM 接口
  - 剪贴板（进程内）、IME 状态记录、纹理缓存预热/失效等接口
- `port/yui_port.c` 提供稳定 port API：
  - `oa_yui_init()` / `oa_yui_init_file()` / `oa_yui_init_display()` /
    `oa_yui_init_xclient()` / `oa_yui_init_backend()`：
    内存 / `display.v1` / xclient 初始化与运行时后端切换
  - `oa_yui_load_theme()` / `oa_yui_set_theme()`：加载上游主题 JSON 并应用
    （例如上游自带 `app/lib/themes/mocha.json`）
  - `oa_yui_render()` / `oa_yui_tick()` / `oa_yui_pump_events()` /
    `oa_yui_dispatch_event()` / `oa_yui_pointer_move()` /
    `oa_yui_mouse_button()` / `oa_yui_wheel()` / `oa_yui_key_event()` /
    `oa_yui_text_input()` / `oa_yui_tap()`
  - `oa_yui_update_json()`：运行时 JSON 更新
  - `oa_yui_layer_rect()` / `oa_yui_root()` / `oa_yui_find_layer()` /
    `oa_yui_checksum()` / `oa_yui_pixel()` / `oa_yui_count_color()`
  - `oa_yui_screenshot_ppm()` / `oa_yui_screenshot_png()`
  - `oa_yui_on_click()` / `oa_yui_shutdown()`

## 使用

```c
#include "libuser.h"
#include "yui_port.h"

static uint32_t fb[320 * 180];

if (oa_yui_init_file("/apps/demo/ui.json", 320, 180, fb, sizeof(fb)) != 0) {
    /* 初始化失败 */
}
oa_yui_on_click("go", on_click, NULL);
oa_yui_render();
oa_yui_tap(50, 130);
```

`oa_yui_init_display(ui_json, NULL)` 会尝试通过 `display.v1` 打开并映射
32bpp 帧缓冲；`oa_yui_init_xclient(ui_json, w, h, "title")` 使用 EL0 xserver
窗口，适合桌面场景。资源相对路径以 JSON 根节点的 `assets` 目录解析，
`font` 可使用绝对路径或 assets 相对路径。

## 桌面与测试

- 组件单元测试：`components/thirdparty/yui/tests/test_yui.c`（宿主入口
  `tests/test_yui_host.c` 同时编译 `port/yui_port.c`，`osa test --component yui`
  可直接运行）
- EL0 验证应用：
  - `components/user/yui-test`：QEMU baremetal/microkernel 基础渲染、点击、
    PPM 截图验证
  - `components/user/yui-xserver-test`：memory ↔ xclient 后端切换验证
  - `components/user/yui-demo`：完整 26 组件桌面 + 上游 mocha 主题 +
    TTF（Roboto + JetBrainsMono 终端字体）+ 图片 + 全部标签页 + 对话框 +
    PNG 截图验证
  - `components/user/yui-shell`：JSON + JS 桌面应用（桌面背景图、顶部菜单栏、
    右侧 Wi-Fi/蓝牙/音量/电池/时间、底部 Dock、JS 驱动的 Dock 点击与快捷设置
    面板），配套 `profiles/yui-shell-qemu` 验证
- 桌面 profile：`profiles/yui-microkernel-qemu`（QEMU Raspberry Pi 3B 微内核 +
  EL0 xserver/xclient + `yui-demo` 应用），`verify.artifacts` 会导出
  `yui-demo.png` 和 `yui-demo-dialog.png` 截图：

```bash
PYTHONPATH=harness python -m osa run --system yui-microkernel-qemu -j 8 --quiet
```

## 限制

- 已包含并验证 mquickjs JS 引擎与 `YUI.*` JS API；未包含其他可选 JS 引擎
  （QuickJS/Mario）与应用宿主（`platform/*`、`app/*`、YAML 配置加载）。
  Socket/Game JS 入口在 EL0 下提供安全空实现（当前桌面应用不使用网络/游戏）。
- `port/yui_compat.c` 保留少量 libm 兜底实现，供未包含这些符号的最小
  libc 配置使用。
- `backend_*` 的部分桌面平台接口（音频、窗口图标、IME、spawn）在 EL0
  上没有对应系统服务，保持安全空实现。

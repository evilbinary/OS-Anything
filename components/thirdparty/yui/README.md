# yui

第三方 [evilbinary/yui](https://github.com/evilbinary/yui)（`main` 分支
`4d1a33ed`）声明式 JSON UI 引擎的 OS-Anything EL0 移植。

## 特性

- 通过 `third_party.urls` 优先使用本地目录 `/Users/evil/dev/c/yui`，不存在时
  回退到上游 `main` 分支归档下载并校验 sha256，再应用 `port/patches/` 中的
  两个最小补丁：
  - `0001-osa-embedded-backend.patch`：启用上游 `YUI_BACKEND_EMBEDDED`
    类型系统
  - `0002-osa-define-m-pi.patch`：为 `src/animate.c` 补充 `M_PI`
- 保留上游 `src/*` 核心（JSON layer 解析、布局、渲染、事件、焦点、
  theme、popup 等）与 `lib/cjson/cJSON.c`，仅编译
  `View` / `Label` / `Button` / `Progress` 组件
- `port/backend_os.c` 实现上游 `backend.h` 的绘制/文本/裁剪/圆角/渐变/
  线段/弧/贝塞尔/事件接口，可渲染到：
  - 调用者提供的 XRGB8888 内存帧缓冲
  - 32bpp `display.v1` 映射帧缓冲（无显示服务时返回 `-ENOSYS`，由应用回退）
- 字体使用 `port/yui_font3x5.c` 内置 3x5 点阵并按字号缩放，不依赖 TTF
  或文件系统
- `port/yui_compat.c` 为 musl 子集补充 `strtod` / `sscanf` / 数学函数与
  基于 libuser 的最小 `fopen/fread/fseek/...` 包装
- `port/yui_port.c` 提供稳定 port API：
  - `oa_yui_init()` / `oa_yui_init_display()`：解析 JSON UI 并初始化
  - `oa_yui_render()`、`oa_yui_tap()`、`oa_yui_on_click()`
  - `oa_yui_layer_rect()`、`oa_yui_checksum()`
  - `oa_yui_screenshot_ppm()`：导出当前帧缓冲为二进制 PPM（P6）
  - `oa_yui_shutdown()`

## 使用

```c
#include "libuser.h"
#include "yui_port.h"

static uint32_t fb[320 * 180];

if (oa_yui_init(ui_json, 320, 180, fb, sizeof(fb)) != 0) {
    /* 初始化失败 */
}
oa_yui_on_click("go", on_click, NULL);
oa_yui_render();
oa_yui_tap(50, 130);
```

`oa_yui_init_display(ui_json, NULL)` 会尝试通过 `display.v1` 打开并映射
32bpp 帧缓冲；在无显示设备的 QEMU/headless 环境返回负值，此时回退到
`oa_yui_init(..., fb, ...)` 内存渲染。

## 截图与无头验证

`components/user/yui-test` 在 QEMU 中渲染 320×180 demo UI，校验像素和
点击回调，并把 PPM 截图写到 `/ext2/yui-ui.ppm`。profile 可以在
`verify.artifacts` 中声明 guest 文件到宿主产物的映射，无头 QEMU 验证结束
后 `verify-image` 会从 ext2 磁盘镜像自动导出截图（无需 QEMU 窗口或
monitor `screendump`）：

```yaml
verify:
  kind: image
  artifacts:
    - path: /ext2/yui-ui.ppm
      output: yui-preview.ppm
  expect:
    - "[yui-test] done"
```

host 单测会输出 `out/yui-preview.ppm`，仓库中的 `preview.png` 即由该截图
转换而来。

## 测试

```bash
PYTHONPATH=harness python -m osa test --component yui
# yui/yui-render-unit ok

PYTHONPATH=harness python -m osa run --system raspi5-qemu
# [yui-test] ... 106/106 expectations，并导出 lvgl-preview.png / yui-preview.ppm
```

## 限制

- 目前只注册 `View` / `Label` / `Button` / `Progress` 组件；未编译
  image/input/list/menu/dialog 等组件。
- 未包含 QuickJS/JS 逻辑、主题 JSON 加载、game/audio、terminal 等模块。
- 复用 `lib/cjson` 解析完整 JSON，但内置字体只支持 3x5 点阵缩放，
  不解析 TTF。
- 截图接口输出未压缩 PPM P6；如需 PNG 可在 host 侧转换，或复用 LVGL 的
  PNG 编码器。

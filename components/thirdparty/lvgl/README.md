# lvgl

第三方 [LVGL](https://github.com/lvgl/lvgl) 9.6.1 的 OS-Anything EL0 移植。

## 特性

- 通过 `third_party.urls` 自动下载 LVGL 9.6.1（GitHub tag 归档 + sha256）
- 使用 LVGL 内置分配器/字符串/sprintf，不依赖 libc，可直接链接到
  `microkernel`（IPC backend）和 `baremetal`/`kernel-posix`（syscall backend）
- 单线程 `LV_OS_NONE`、软件渲染（`LV_COLOR_FORMAT_XRGB8888`）、
  `LV_USE_FLOAT=0`
- `port/lv_conf.h` 启用一组常用控件：
  `label` / `button` / `bar` / `slider` / `switch` / `arc` / `image` / `canvas`，
  以及 flex/grid 布局和内置 Montserrat 14 字体
- `port/lvgl_port.c` 提供：
  - `oa_lvgl_port_init()`：初始化 LVGL，并把 `lv_tick` 绑定到 `libuser`
    的 `oa_clock_ms()`
  - `oa_lvgl_mem_display_create()`：渲染到调用者提供的内存 XRGB8888 帧缓冲
  - `oa_lvgl_display_create()`：通过 `display.v1` 打开/映射真实帧缓冲并 flush
  - `oa_lvgl_refresh()` / `oa_lvgl_checksum()`
  - `oa_lvgl_screenshot_png()`：把 LVGL 当前画面编码为 8 位 RGB PNG
    （无 zlib 依赖，使用 deflate stored block + CRC32/Adler32）
- `port/lvgl_demo.c` 提供 320×180 示例界面（标题栏、卡片、进度条、按钮），
  同时用于 host 单测截图和 EL0 验证程序

## 使用

在 profile 中把 `lvgl` 加入 `user_libs`，应用包含头文件即可：

```c
#include "libuser.h"
#include "lvgl_port.h"

static uint32_t fb[320 * 180];
static uint8_t render_buf[320 * 8 * 4];

oa_lvgl_port_init();
oa_lvgl_port_display_t disp;
oa_lvgl_mem_display_create(&disp, 320, 180, fb, 320 * 180,
                           render_buf, sizeof(render_buf));
lv_obj_t *scr = lv_display_get_screen_active(disp.display);
lv_obj_t *label = lv_label_create(scr);
lv_label_set_text(label, "Hello LVGL");
lv_obj_center(label);
oa_lvgl_refresh(&disp);
```

有 `display.v1` 设备时可用 `oa_lvgl_display_create(&disp, 0, ...)`；无显示服务
的 backend 返回 `-ENOSYS`，可回退到内存显示。

## 截图

```c
static int write_cb(const void *data, unsigned long len, void *ctx) {
    /* 将 data 写入文件或内存缓冲区，成功返回 0 */
}
oa_lvgl_screenshot_png(&disp, write_cb, ctx);
```

`components/user/lvgl-test` 在 QEMU 中渲染示例界面并把截图写到
`/ext2/lvgl-ui.png`。profile 通过 `verify.artifacts` 声明无头验证后自动把
该文件导出到 image 目录的 `lvgl-preview.png`（无需 QEMU 窗口或
monitor `screendump`）。host 单测会把同一界面写到 `out/lvgl-preview.png`，
仓库中的 `preview.png` 即由该接口生成（可在 Hub 中查看）。

## 测试

```bash
PYTHONPATH=harness python -m osa test --component lvgl
# lvgl/lvgl-render-unit ok

PYTHONPATH=harness python -m osa run --system raspi5-qemu
# [lvgl-test] ... 106/106 expectations，并导出 lvgl-preview.png / yui-preview.ppm
```

## 限制

- 目前只配置了上述控件子集；需要其他 LVGL 控件时在 `port/lv_conf.h` 打开
  对应 `LV_USE_*`，并把 `$third_party/src/widgets/...` 源文件加入
  `component.yml` 的 `lvgl_sources` 即可。
- 未启用浮点变换/矩阵（`LV_USE_FLOAT=0`、`LV_USE_MATRIX=0`）、图片解码器库
  （PNG/JPEG/WebP）、OS 多线程与 GPU 后端。
- 截图宽度上限 1024 像素（PNG 行缓冲固定大小）。

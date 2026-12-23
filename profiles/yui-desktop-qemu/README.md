# yui-desktop-qemu

YUI 完整 C 核心的 EL0 桌面验证系统：QEMU Raspberry Pi 3B（ARM64 微内核）+
`display-bcm2837` + `usb-hid` + EL0 `xserver`/`xclient` + `yui` 运行时。

`yui-desktop` 应用加载 `/apps/yui-desktop/ui.json`，使用上游 YUI 自带主题
`app/lib/themes/mocha.json` 的 Catppuccin Mocha 配色，在 760×540 xserver
窗口中渲染全部 26 个 YUI 组件，并验证：

- TTF 字体（Roboto Regular/Bold 子集 + JetBrainsMono 终端等宽子集）与图片加载（PNG）
- 按钮点击、Checkbox、Radiobox、Slider、Input 文本输入、List 滚轮
- Tab 四个页面（Editor / Table / Terminal / Diagram）
- Dialog 弹出/关闭、Terminal 输出
- PNG 截图导出到 guest `/ext2/yui-desktop*.png`

资源文件：`components/user/yui-desktop/resources/assets/`；
`JetBrainsMono-Regular.ttf` 为 ASCII 子集，附 `JetBrainsMono-OFL.txt`
（SIL Open Font License 1.1）。

## 运行

```bash
PYTHONPATH=harness python -m osa run --system yui-desktop-qemu -j 8 --quiet
```

## 截图

验证通过后，截图会从 guest ext2 盘导出到
`out/yui-desktop-qemu/0.1.0/qemu/image/`：

- `yui-desktop.png`：Editor 主页
- `yui-desktop-table.png`
- `yui-desktop-terminal.png`
- `yui-desktop-diagram.png`
- `yui-desktop-dialog.png`

预览：`preview.png`、`preview-dialog.png`。

# yui-microkernel-qemu

YUI 完整 C 核心的 EL0 桌面验证系统：QEMU Raspberry Pi 3B（ARM64 微内核）+
`display-bcm2837` + `usb-hid` + EL0 `xserver`/`xclient` + `yui` 运行时。

`yui-demo` 应用加载 `/apps/yui-demo/ui.json`，使用上游 YUI 自带主题
`app/lib/themes/mocha.json` 的 Catppuccin Mocha 配色，在 760×540 xserver
窗口中渲染全部 26 个 YUI 组件，并验证：

- TTF 字体（Roboto Regular/Bold 子集 + JetBrainsMono 终端等宽子集）与图片加载（PNG）
- 按钮点击、Checkbox、Radiobox、Slider、Input 文本输入、List 滚轮
- Tab 四个页面（Editor / Table / Terminal / Diagram）
- Dialog 弹出/关闭、Terminal 输出
- PNG 截图导出到 guest `/ext2/yui-demo*.png`

资源文件：`components/user/yui-demo/resources/assets/`；
`JetBrainsMono-Regular.ttf` 为 ASCII 子集，附 `JetBrainsMono-OFL.txt`
（SIL Open Font License 1.1）。

## 运行

```bash
PYTHONPATH=harness python -m osa run --system yui-microkernel-qemu -j 8 --quiet
```

## 截图

验证通过后，截图会从 guest ext2 盘导出到
`out/yui-microkernel-qemu/0.1.0/qemu/image/`：

- `yui-demo.png`：Editor 主页
- `yui-demo-table.png`
- `yui-demo-terminal.png`
- `yui-demo-diagram.png`
- `yui-demo-dialog.png`

预览：`preview.png`、`preview-dialog.png`。

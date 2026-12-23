# yui-shell-qemu

YUI Shell 桌面系统：QEMU Raspberry Pi 3B（ARM64 微内核）+ 全志/BCM 显示 +
EL0 xserver/xclient + YUI（含 mquickjs JS 模块）。

`yui-shell` 应用由 `ui.json` + `shell.js` 驱动，窗口与 display0 分辨率为 1280×720：

- 桌面背景 `wallpaper.jpg`
- 顶部菜单栏：YUI logo、应用名、File/Edit/View/Window/Help 菜单
- 右侧状态区：Wi-Fi、蓝牙、音量、电池图标 + 电量百分比 + 时间
- 底部 Dock：Files / Terminal / Editor / Browser / Music / Gallery / Settings
- JS 交互：Dock 点击更新顶部应用名，状态图标点击开关 Quick Settings 面板

## 运行

```bash
PYTHONPATH=harness python -m osa run --system yui-shell-qemu -j 8 --quiet
```

## 截图

导出到 `out/yui-shell-qemu/0.1.0/qemu/image/`：

- `yui-shell.png`：桌面主页
- `yui-shell-panel.png`：打开 Quick Settings 面板

预览：`preview.png`、`preview-panel.png`。

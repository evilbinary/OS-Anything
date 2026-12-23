# yui-shell-qemu

YUI Shell 桌面系统：QEMU Raspberry Pi 3B（ARM64 微内核）+ 全志/BCM 显示 +
EL0 xserver/xclient + YUI（含 mquickjs JS 模块）。

桌面 UI 与各应用均为 JSON + JS（`ui.json` / `apps/*/app.json` + `app.js`），
display0 与窗口分辨率 1280×720：

- 桌面背景 `wallpaper.jpg` + 淡暗色蒙版（更明亮）
- 黑色毛玻璃顶部菜单栏：YUI logo、当前应用名、File/Edit/View/Window/Help
- 右侧状态区：蓝牙、音量、Wi-Fi、电池图标 + 电量百分比 + 时间
- 底部透明毛玻璃 Dock（513×68，48px 图标，真实模糊软阴影）：
  Files / Terminal / Editor / Browser / Music / Gallery / Store / Settings
- iOS 风格 Control Center 快捷面板：2×2 圆角磁贴（Wi-Fi / Battery /
  Volume / Bluetooth）
- `registry.js`：`ShellAppRegistry` 在 `onLoad` 扫描 `apps/*/app.json`
  元数据动态注册应用与 Dock 槽位，并读取本地 `store/catalog.json`
- 7 个内置应用，每个独立 `app.json + app.js`，通过 `YUI.renderFromJson`
  在 `app_outlet` 中打开：
  - **Files**：真实 `YUI.listDir`/`readFile` 文件浏览、目录进入/返回、
    选中高亮、文本内容预览
  - **Terminal**：可输入命令 + 快捷命令按钮（help/ls/uname/date/echo/
    apps/about/clear）
  - **Editor**：多行 Text 编辑器、行号、JSON 语法高亮、示例切换、
    实时行数/字符统计与 JSON 格式化
  - **Browser**：本地 `yui://` 页面（文档/组件/平台）、地址栏、后退/主页/
    刷新/重载
  - **Music**：专辑封面、播放/暂停、上一首/下一首、选曲、随机/循环、
    进度条与共享音量
  - **Gallery**：6 张本地照片网格 + 大图预览、上一张/下一张、收藏
  - **Settings**：Wi-Fi/蓝牙开关、音量/亮度调节、设备信息、恢复默认
  - **App Store**：本地应用市场，安装 Calculator / Notes 本地包并由
    同一窗口运行（EL0 会话内注册表）
- 应用窗口统一标题栏、关闭按钮、活动 Dock 高亮与运行小圆点

## 运行

```bash
PYTHONPATH=harness python -m osa run --system yui-shell-qemu -j 8 --quiet
```

## 截图

导出到 `out/yui-shell-qemu/0.1.0/qemu/image/`：

- `yui-shell.png`：桌面主页
- `yui-shell-panel.png`：打开 Control Center 面板
- `yui-shell-files.png` / `yui-shell-terminal.png` /
  `yui-shell-editor.png` / `yui-shell-browser.png` /
  `yui-shell-music.png` / `yui-shell-gallery.png` /
  `yui-shell-settings.png`：内置应用
- `yui-shell-store.png` / `yui-shell-calculator.png`：应用市场与已安装计算器

预览：`preview.png`、`preview-panel.png`。

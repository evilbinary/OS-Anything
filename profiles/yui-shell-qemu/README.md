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
- 多窗口架构：`yui-shell` 是一个全屏无边框 xclient 桌面窗口；点击 Dock 后
  由 `fork + execve("/bin/yui-app")` 启动通用 `yui-app` 进程，后者直接调用
  `xclient_window_create()` 创建自己的 1200×544 headless 窗口（`XCLIENT_DECOR_HEADLESS`），
  用 YUI memory backend 渲染应用内容，并在客户端自绘 Catppuccin Mocha
  iOS 风格窗口顶部区域（36px 标题栏、左侧红黄绿窗口控制按钮、居中标题、圆角与描边），
  再通过 `xclient` 提交整窗表面；xserver 负责窗口合成、z-order、焦点等交互
- 7 个内置应用，每个独立 `app.json + app.js`，可同时在独立进程中运行：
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
  - **App Store**：本地应用市场，安装 Calculator / Notes 本地包后以新的
    `yui-app` 子进程窗口打开
- 应用窗口由 xclient 自绘 iOS 风格顶部区域、圆角与窗口控制按钮；Dock 高亮与
  运行小圆点由桌面壳层维护；桌面截图与应用窗口截图分别输出（后者 1200×544）

## 运行

```bash
PYTHONPATH=harness python -m osa run --system yui-shell-qemu -j 8 --quiet
```

## 截图

导出到 `out/yui-shell-qemu/0.1.0/qemu/image/`：

- `yui-shell.png`：桌面主页
- `yui-shell-panel.png`：打开 Control Center 面板
- `yui-shell-multi.png`：Files 与 Terminal 两个应用窗口同时打开时的
  合成桌面截图（1280×720；xserver 在 `XCLIENT_OP_DISPLAY_INFO` 中返回
  display0 扫描输出帧缓冲信息，xclient 直接映射并本地编码 PNG）
- `yui-shell-files.png` / `yui-shell-terminal.png` /
  `yui-shell-editor.png` / `yui-shell-browser.png` /
  `yui-shell-music.png` / `yui-shell-gallery.png` /
  `yui-shell-settings.png`：内置应用窗口内容（1200×544，含客户端自绘
  iOS 风格顶部区域）
- `yui-shell-store.png` / `yui-shell-calculator.png`：应用市场与独立进程
  打开的已安装计算器窗口（1200×544）

预览：`preview.png`、`preview-panel.png`。

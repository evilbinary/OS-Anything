# yui-shell-qemu

YUI Shell 桌面系统：QEMU Raspberry Pi 3B（ARM64 微内核）+ 全志/BCM 显示 +
EL0 xserver/xclient + YUI（含 mquickjs JS 模块）。

桌面 UI 与各应用均为 JSON + JS（`ui.json` / `apps/*/app.json` + `app.js`），
display0 与窗口分辨率 1280×720：

- 桌面背景 `wallpaper.jpg` + 淡暗色蒙版（更明亮）
- 黑色毛玻璃顶部菜单栏：YUI logo、当前应用名、File/Edit/View/Window/Help
- 右侧状态区：蓝牙、音量、Wi-Fi、电池图标 + 电量百分比 + 时间
- 底部透明毛玻璃 Dock（571×68，48px 图标，真实模糊软阴影）：
  Files / Terminal / Editor / Browser / Music / Gallery / Store / Task Manager / Settings
- iOS 风格 Control Center 快捷面板：2×2 圆角磁贴（Wi-Fi / Battery /
  Volume / Bluetooth）+ Lock / Logout 会话操作；多用户锁屏为全屏极简页面，
  使用 `assets/lock_bg.jpg` 风景照作锁屏背景并叠加深色/亮色半透明 scrim，
  中央只显示当前选中用户的一个无边框圆形头像（80×80，为初版的 1/2）、
  显示名与角色；头像来自 `assets/avatars/` 内置 13 张正方形真实照片
  （猫/狗/翠鸟/狐狸/花/向日葵/绿植/雪山/森林/海滩/湖山/沙漠/秋林），
  原图保持正方形，YUI 通过 `backend_render_texture_rounded` 在显示时裁剪为
  圆形（evil 使用 plant，alice 使用 bird，缺省/未知头像回退默认 cat，头像键来自 `build.users[].avatar` 生成的账号种子 `users.seed.json` / 运行期 `users.json`）；下方 PIN Input 高 32，输入框
  内部右侧嵌有透明背景的实体箭头图标，锁屏无其他按钮，输入框支持 Enter
  提交（内部箭头/Enter 均触发解锁或切换）；左下角 Accounts 列表提供最多
  8 个无边框账号项（圆形小头像+名称+角色），点击切换选中用户并更新中央
  头像与名称，经 `MK_EP_LOGIN` 执行 LOCK/UNLOCK/LOGOUT/SWITCH
- 两套主题（`themes/dark.json` + `themes/light.json`，`lib/theme.js` 提供
  watch-os 风格 Theme API）：JSON UI（`ui.json`、`apps/*/app.json`、Store 包）
  不再包含内联样式，全部由主题选择器 / `variant` 定义；Control Center 与
  Settings 可实时切换暗色/亮色并写入 `config.json`，新启动的应用继承当前主题，
  客户端自绘的窗口顶部栏也随主题变为亮色/暗色
- `registry.js`：`ShellAppRegistry` 在 `onLoad` 扫描 `apps/*/app.json`
  元数据动态注册应用与 Dock 槽位，并读取本地 `store/catalog.json`
- 多窗口架构：`yui-shell` 是一个全屏无边框 xclient 桌面窗口（尺寸取自
  `ui.json` 根 `size`）；点击 Dock 后由 `fork + execve("/bin/yui-app")` 启动
  通用 `yui-app` 进程，后者直接调用 `xclient_window_create()` 按 app.json 根
  `size` 创建 headless 窗口（`XCLIENT_DECOR_HEADLESS`，高度另加 36px 标题栏），
  用 YUI memory backend 渲染应用内容，并在客户端自绘随主题变化的窗口顶部区域
  （36px 标题栏、左侧红黄绿窗口控制按钮、居中标题、圆角与描边），
  再通过 `xclient` 提交整窗表面；xserver 负责窗口合成、z-order、焦点等交互
- 9 个内置应用，每个独立 `app.json + app.js`，可同时在独立进程中运行：
  - **Files**：macOS Finder 风格布局与样式（统一工具栏、半透明侧边栏、
    列表视图列头、预览检查器、底部路径栏），真实 `YUI.listDir`/`readFile`
    浏览、前进/后退、搜索过滤、目录进入/返回与文本内容预览
  - **Task Manager**：macOS Activity Monitor 风格任务管理器，通过
    `YUI.readFile("/proc/ps")` 读取实时任务表（`oa_ps`），展示 CPU / 内存 /
    任务数 / 内核任务摘要卡片、进程列表、选中详情、All/User/Kernel 过滤与刷新
  - **Terminal**：可输入命令 + 快捷命令按钮（help/ls/uname/who/date/echo/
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

## 会话与非 root 桌面

`yui-shell-qemu` 启动 `identity` / `policy` / `audit` / `login` EL0 服务与 root
`session-launcher`：profile 的 `identity.config.store_dir: /etc`（可改为其他绝对目录）和 `build.users` 在构建期生成 ext2 中的
`/etc/users.seed.json`（version 1 紧凑 JSON，仅 16 字符 salt + 1000 次迭代
SHA-256 PIN hash，文件权限 0600），并自动将 `/etc` 与 `/users` bind 到
`/ext2/etc`、`/ext2/users`；profile 预置两个账号：`evil`（admin, uid=1000, avatar plant）与
`alice`（standard, uid=1001, avatar bird），不再在运行时用 `seed_user` 写死
创建。identity 首次启动读取种子并经 VFS 写出运行期 `/etc/users.json`
（0600），之后启动优先读取运行期文件，账号/PIN 修改跨重启保留；
`/users/<name>`、`Files`、`config.json` 与主题配置均位于持久化 `/users`，
其中已有 `config.json` 不会被启动流程覆盖。

构建器同时根据 `build.users` 的 `auto_login` 账号与
`session-launcher.config.login.app` 生成 root-only `/etc/login.conf`
（0600，`user/pin/uid/app`），明文 PIN 不再编进 ELF。`session-launcher`
准备 `/ext2/uhome` 和 root-only `/system/rootkey`，从 `/etc/login.conf`
读取登录凭据（`evil/1234/1000/yui-shell`），经 `MK_EP_LOGIN` 认证；login manager
通过 `mk_spawn_user("yui-shell", 1000)` 启动桌面，因此 `yui-shell` 以及全部
`yui-app` 子进程都以 uid=1000 运行（日志验证 `[yui-shell] uid=1000`、
`[yui-app] uid=1000`），且 `yui-shell` 访问 `/system/rootkey` 被 VFS DAC
拒绝（`[yui-shell] system_deny=1`）。login manager 登录/切换时写
`/etc/active-user`（0644），`yui-shell`/`yui-app` 与 JS 动态读取当前用户名，
主题配置写入 `/users/<当前用户>/yui-shell-config.json`；桌面截图/marker
输出到 `/ext2/uhome`。

锁屏页通过 `OA_IDW_OP_USER_LIST` 拉取公开用户列表，中央显示当前选中用户
（默认管理员 `evil`）的 80×80 无边框圆形头像/名称/角色，
头像键来自账号文件 `users.json` 的 `avatar` 字段（evil=plant、alice=bird，
缺省/未知回退默认 cat），对应 `assets/avatars/` 内置正方形真实照片，显示时
按圆形裁剪；下方 PIN 输入框支持 Enter 提交或点击输入框内部右侧的
透明背景实体箭头；左下角 Accounts 列表显示 `evil` 与 `alice`
（标准用户）的圆形小头像/名称/角色并支持点击切换选中用户（中央头像与
名称同步更新）。锁屏验证：切换选中用户 & Enter 提交错误 PIN `0000` 被拒 →
内部箭头提交 `1234` 解锁当前用户；再次锁屏选 `alice` 输入 `2468` →
`OA_LGW_OP_SWITCH` → identity `SESSION_SWITCH` → login manager 以 uid=1001
启动新 yui-shell 并按旧 uid 清理进程，日志输出
`[yui-shell] switch request uid=1001`、`[session] switch ok=1 uid=1001`、
`[yui-shell] uid=1001`、`[yui-shell] switched uid=1001`、`[session] logout ok=1`。

## 运行

```bash
# 自动自测/截图验证（无头）
PYTHONPATH=harness python -m osa run --system yui-shell-qemu -j 8 --quiet

# GUI 交互桌面（可点击 Dock 并使用 Terminal 输入）
PYTHONPATH=harness python -m osa run --system yui-shell-qemu --interactive -c gui
```

## 截图

导出到 `out/yui-shell-qemu/0.1.0/qemu/image/`（guest 内位于 `/ext2/uhome/`）：

- `yui-shell.png`：桌面主页（暗色主题）
- `yui-shell-panel.png`：打开 Control Center 面板
- `yui-shell-panel-light.png`：亮色主题下的 Control Center 与桌面
- `yui-shell-lock.png`：全屏极简多用户锁屏（风景照背景 + 半透明 scrim、
  中央 80×80 无边框圆形自然头像/显示名/角色、PIN 输入框+内部透明实体箭头、
  左下角 Accounts 无边框账号列表与选中高亮）
- `yui-shell-multi.png`：Files 与 Terminal 两个应用窗口同时打开时的
  合成桌面截图（1280×720；xserver 在 `XCLIENT_OP_DISPLAY_INFO` 中返回
  display0 扫描输出帧缓冲信息，xclient 直接映射并本地编码 PNG）
- `yui-shell-files.png` / `yui-shell-tasks.png` / `yui-shell-terminal.png` /
  `yui-shell-editor.png` / `yui-shell-browser.png` /
  `yui-shell-music.png` / `yui-shell-gallery.png` /
  `yui-shell-settings.png`：内置应用窗口内容（1200×544，含客户端自绘
  随主题变化的顶部区域）
- `yui-shell-settings-light.png`：Settings 在亮色主题下的窗口与亮色标题栏
- `yui-shell-store.png` / `yui-shell-calculator.png`：应用市场与独立进程
  打开的已安装计算器窗口（1200×544）

预览：`preview.png`、`preview-panel.png`。

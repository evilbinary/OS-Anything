# lib-arm64-microkernel-qemu

在 `arm64-microkernel-qemu` 的 ARM64 QEMU 微内核环境上专门验证 ymake 构建的 YiYiYa eggs 第三方静态库，避免把不断增加的库测试塞进基础 profile。

## 覆盖的库与测试程序

- `png-test`：libpng 1.6.37 内存 PNG 编解码（zlib 1.2.12）。
- `thirdparty-test`：cJSON 1.7.19、LZ4 1.8.3、Lua 5.4.3、libffi 3.8.0、Pixman 0.42.2、libuuid、cmocka 1.1.5、libjpeg 6b、libwebp 1.0.2、libxml2 2.15.4。
- `thirdparty-gfx-test`：FreeType 2.14.3、Cairo 1.18.6。
- `thirdparty-input-test`：libevdev 1.14.0、mtdev 1.1.6、libudev-zero 1.0.4、libxkbcommon 1.7.0、Wayland 1.22.0、libinput 1.19.4。
- `thirdparty-term-test`：ncurses 5.7（`curses_version()`/生成头与源码 overlay）。
- `sdl2-test`：SDL2 2.0.20 软件窗口/ARGB8888 填充，SDL_image 2.0.5 PNG 内存解码，SDL_ttf 2.0.15，SDL2_gfx 1.0.4 缩放；底层由 `libgui` 320x180 内存 framebuffer 兼容 shim 提供 screen/event API。
- `sdl-test`：SDL 1.2.15 软件窗口/ARGB8888 填充，SDL_image 1.2.12 PNG 内存解码，SDL_ttf 2.0.11，SDL_gfx 2.0.25 缩放；通过 app 级 `include_from`/`include_first` 与独立 `archives` 链接，避免与 SDL2 的同名 `SDL_*` 符号冲突。
- `libdrm-test`：libdrm 设备枚举（`drmGetDevices2`/`drmDevicesEqual`/`drmGetDeviceNameFromFd2`）、`drmGetVersion`（v3d/panfrost adapter 切换）与 `drmGetCap(DRM_CAP_PRIME)`；同时链接 `libgpu`/`libfoot` 归档验证 GPU 客户端栈。
- `wayland-protocols-test`：wayland-protocols 1.48 生成的 `xdg-shell`/`presentation-time` 协议头与 `wl_interface` 元数据（版本、方法数）。
- `etk-test`：libetk 初始化、16x16 canvas 矩形绘制像素校验，以及按钮控件创建/绘制路径。
- `libxcrypt-test`：libxcrypt 4.5.2 `crypt_gensalt_rn($6$)` 生成 SHA-512 setting，`crypt()` 校验正确口令一致、错误口令不匹配。
- `mbedtls-test` / `wolfssl-test`：Mbed TLS 3.6.8 与 wolfSSL 5.9.6 版本号、SHA-256 已知向量及 AES-GCM 加解密自检。
- `openssl-test`：OpenSSL 3.5.9 libcrypto 版本号、EVP SHA-256 与 AES-256-GCM 加解密自检。

## 构建与验证

```bash
export PYTHONPATH=harness
CC="E:/soft/msys2/ucrt64/bin/clang.exe" python -m osa build --system profiles/lib-arm64-microkernel-qemu/system.yml
python -m osa verify-image out/lib-arm64-microkernel-qemu/0.1.0/qemu/image
```

当前 `osa verify-image` 为 **246/246** 条断言通过，其中基础 QEMU 音视频/桌面链路断言与 `arm64-microkernel-qemu` 相同，另外包含上述库验证程序的串口输出。SDL2 栈作为全局 `user_libs` 提供给 `sdl2-test`；SDL1 栈不加入全局 `user_libs`，仅由 `sdl-test` 在组件 `user` 段声明 `prebuild`、`include_from` 与 `archives` 单独链接。QuickJS 已作为独立静态库组件移植并通过构建，但因与 YUI 内嵌 mquickjs 共用 `JS_*`/`cutils` 符号，暂未加入该 profile 的 `user_libs`。

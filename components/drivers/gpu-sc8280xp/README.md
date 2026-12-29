# gpu-sc8280xp — SC8280XP / Adreno 690 (A690) EL0 GPU 驱动

Huawei MateBook E Go（`gaokun3` / SC8280XP）的 EL0 GPU 驱动，提供
`gpu.v1`（桌面合成）与 `gpu-low.v1`（BO/提交/fence）接口。硬件驱动只负责
SC8280XP / A690 的电源、GMU/SMMU、CP 提交与 A2D 合成；通用 GPU ABI、
BO/fence/job 状态、DRM 兼容层和 Mesa 适配分别在 `system/gpu`、
`runtime/gpu-low-core`、`runtime/liboa-drm`、`thirdparty/mesa`。

## 结构

- `src/gpu_sc8280xp.c`：RPMh `cx.lvl`/`gfx.lvl` 与总线投票、GCC GPU 分支、
  GPUCC CX GDSC/RCG/leaf 上电、GMU SMMU CB1、`a660_gmu.bin`/`a660_sqe.fw`
  加载与 CM3/HFI/GX 启动、A690 身份与调试参数。
- `src/gpu_smmu.c`：SMMU CB0/CB1 配置与上下文映射。
- `src/gpu_low.c`：`gpu-low.v1` 底层后端（参数、BO 导入、CP 命令提交、
  fence 轮询/等待）；通用 BO/fence/job 状态管理在 `runtime/gpu-low-core`。
- `src/gpu_a2d.c`：A2D fill/blit/rotate 合成路径。
- `components/system/gpu`：EL0 `gpu` 服务，把 `gpu.v1`/`gpu-low.v1` 请求
  转发给直接绑定的 `gpu-sc8280xp`，客户端通过 IPC 访问。
- `components/runtime/liboa-drm`：用户态 DRM 兼容层（`/dev/dri/*` 虚拟设备 +
  msm 薄 ioctl adapter）；Linux DRM UAPI 只存在于用户态，不进入内核或 gpu 服务。
- `components/thirdparty/mesa`：freedreno/msm winsys 与 Mesa 构建配置。

硬件/ABI 关键值：

- GPU ID：`690`；Chip ID：`0x06090000`；GMEM：`0x400000`；
- GPU VA 位数：`36`；当前 SMMU CB0 为 identity map（`gpuva = phys`）；
- 固件：`firmware/a660_gmu.bin`、`firmware/a660_sqe.fw`；
- 调试导出：IB 十六进制 dump（`/tmp/IB.TXT`）、离屏读回图
  （`/tmp/RENDER.PPM`、`/tmp/RENDER.RGBA`），以及 `oa_mesa_last_image()`
  与 `oa_drm_msm_dump_buf` 接口。

## 踩坑记录

### 1. 内核 TLB shootdown IPI 从未启用，GPU 服务被误杀 / IPC 返回请求自身数据

- **现象**：第一次运行 `mesa-test` 成功，后续运行偶发：
  - `MESA: error: fd_pipe_new2: unsupported GPU id 0x30757067 / chip id 0x30757067`
    （`0x30757067` 是小端 ASCII `"gpu0"`）；或 `unsupported GPU id 0x3 / chip id 0x3`；
  - 也出现过 `gpu` 服务被内核杀死：`[oa] fault pid=14 esr=96000043 far=483ff658
    elr=...`（或 `esr=96000046`），之后客户端 `open=-19`。
- **根因不在 GPU 硬件，也不在 `gpu_low_get_param`**：微内核用 SGI 2
  （`OA_MK_IPI_TLB`）通知其它 CPU 执行 `tlbi aside1`，但启动时只
  `intc_enable(g_ipi_irq)` 启用了 SGI 1（调度 IPI），**SGI 2 在所有 CPU 上
  从未 enable**。远端 CPU 的 TLB/walk cache 不会失效；旧进程退出释放 ASID
  后新进程复用同一 ASID（如 ASID 2），GPU 服务在另一 CPU 上执行 `ipc_reply`
  的 `copy_to_user` 时，硬件按旧翻译/旧页表缓存写客户端栈，命中缺页或地址
  大小错误（`translation/address size fault`）；而 `aspace_handle_fault`
  读取当前 aspace 的 PTE 是有效可写，返回 `-13`，最终 `sync_entry` 杀掉当前
  进程（GPU 服务）。客户端侧则表现为 IPC 回复没写回，`gpu_low_get_param`
  返回请求自身的 `words[0]`（`"gpu0"` 或设备句柄 `3`）。
- **修复**：
  - `smp_init()` 增加 `tlb_ipi_irq` 参数；`smp_start()` 在 CPU0、`smp_secondary_main()`
    在 AP 上分别 `intc_enable(tlb_ipi_irq)`；
  - microkernel 传 `OA_MK_IPI_TLB`（SGI 2），kernel-posix 传 `0`；
    arm64 与 armv7a 的 SMP 实现同步更新；
  - `aspace_tlb_flush_asid()` 失效前加 `dsb ishst`，`tlb_flush_pending()`
    处理前加 `dsb ish`，保证页表写入对硬件页表遍历可见且失效完成。
- **验证**：连续 6 次运行 `mesa-test` 全部成功，`gpu` 服务全程存活：
  `gpu=690 chip=0x6090000`，`mesa offscreen ok ... tri=ff0000ff corner=ff0000ff`。
- **排查提示**：遇到 `open=-19` 先看 BOOTLOG 是否 `fault pid=14`、以及返回
  值是否恰好等于请求里的 handle/字符串；不要先怀疑 A690 硬件掉电。

### 2. Mesa `-fno-strict-aliasing` 缺失导致 VS 输出被错误折叠为 0

- **现象**：Mesa 离屏三角形提交后挂起/输出异常；IB dump 中
  `SP_VS_OUTPUT[0]` 为 0。`SP_VS_OUTPUT` 为空本来可能是寄存器合并优化，
  但这里根因是编译器别名优化把输出映射 compmask 折叠成 0。
- **根因**：freedreno `fd6_program.cc` 对 `uint16_t`/`uint32_t` 做类型双关
  读取，strict-aliasing（TBAA）下行为未定义，优化后编译结果错误。
- **修复**：`components/thirdparty/mesa/ya.py` 的 C/C++ 编译选项统一加入
  `-fno-strict-aliasing` 与 `-DNDEBUG`；修复后 IB 中
  `SP_VS_OUTPUT[0] = 0x00000f00`，三角形不再挂起。
- **后续**：如再更新 Mesa 源码，需要保留这两个选项；上游源码中的类型双关
  读取应作为 `component.yml` 的 `third_party.patches` 补丁长期维护。

### 3. 64×64 离屏测试的 scissor 排他边界

- Gallium 的 scissor 上限是排他边界，freedreno 内部会自行减 1；离屏 64×64
  测试必须设 `maxx = maxy = OA_TEST_SIZE`，否则画不全或裁剪错误。
- 离屏 sysmem 路径使用 `FD_MESA_DEBUG=notile`；读回 64×64 RGBA 时
  `transfer->stride = 256`。

### 4. 进程退出未清理 brk 槽，PID 复用时第二次运行崩溃

- **现象**：第一次 `mesa-test` 成功；随后新进程复用同一 PID 时，
  `esr=92000047 far=486df010...`（每次缺页地址 +0x1000）崩溃。
- **根因**：`syscall-mk` 的 `g_brk_slots` 只在 `exec` 重置，进程退出/被 kill
  后未清理；新 PID 复用旧 brk 槽地址，但新地址空间未预留对应页。
- **修复**：复用 `syscall-mk` 已有的 per-pid 释放钩子 `shm_release(pid)`，
  在末尾调用 `brk_reset_pid(pid)`；`mk_exit_current()` 与 `task_kill()` 的
  退出路径都会走到，不需要在 `task-factory` 增加额外钩子。

### 5. GPU 身份与参数查询

- Mesa `fd_pipe_new2()` 通过 `fd_pipe_get_param(FD_GPU_ID/FD_CHIP_ID)` 判断
  设备支持性；A690 必须返回 GPU ID `690`、Chip ID `0x06090000`、GMEM
  `0x400000`，否则报 `unsupported GPU id ... / chip id ...`。
- `get_param` 类调用链为：
  `Mesa msm winsys -> liboa-drm msm ioctl -> gpu_low_get_param -> IPC -> gpu 服务 ->
  gpu_sc8280xp`。出现异常 ID（例如 `"gpu0"` 或句柄值）时优先检查 IPC 回复
  是否正确落到客户端栈，而不是只看参数表。
- 所有芯片参数/固件/寄存器都在 `gpu-sc8280xp` 后端；`gpu` 服务不包含板级
  地址或厂商 UAPI。

### 6. 真实 Mesa EGL/GBM/GLES 前端与茶壶窗口链路

- **目标**：应用不再直接调用 Gallium 内部结构，而是链接 Mesa 自带的
  EGL/GLESv2/GBM + GLAPI/GLSL/NIR/state tracker/freedreno 静态库
  （`liboa_mesa.a`），通过 `liboa-drm` 的 msm 薄 ioctl adapter 进入
  `gpu-low.v1`。
- **构建**：`components/thirdparty/mesa/ya.py` 生成 freedreno 头文件并
  编译完整 Mesa 前端；必须保留 `-fno-strict-aliasing` 与 `-DNDEBUG`；
  A690 通过 `FD_GPU_ID=690`/`GPUId(690)` 识别；应用使用
  `port/mesa_user.ld` 链接。
- **GBM 静态后端**：OSA 不使用动态库加载。`component.yml` 通过
  `third_party.patches` 应用 `port/patches/0001-osa-static-gbm-backend.patch`，
  使 `load_backend_by_name("dri")` 直接调用进程内 `gbmint_get_backend()`，
  不再 `dlopen("dri_gbm.so")`。
- **musl `dlopen/dlsym/dlerror/dl_iterate_phdr`**：使用 musl 自带
  `src/ldso` 的静态 stub（真实符号，无自定义兼容层）；删除
  `nsh_os_shim.c` 中重复的 `dlsym/dl_iterate_phdr` 定义；补齐 musl
  `thread/__tls_get_addr.c` 与 `math/log_data.c`。
- **`fstat` 字符设备**：`gbm_create_device()` 要求
  `S_ISCHR(st_mode)`；libuser 虚拟 fd 的 `oa_fd_stub_fstat()` 返回
  `type=5`，musl `stat_from_oa()`/`statx` 将 `type==5` 映射为 `S_IFCHR`。
- **测试路径**：`mesa-egl-test` 使用
  `eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, ...)` + pbuffer +
  GLES2 clear/readback；`mesa-gles-test` 使用真实
  `gbm_create_device()` + `GBM_FORMAT_XRGB8888` + `eglGetPlatformDisplay(
  EGL_PLATFORM_GBM_MESA, ...)` + `eglCreateWindowSurface()` + shader/VBO
  三角形并校验 `gbm_surface_lock_front_buffer()` 元数据；
  `mesa-teapot` 用真实 Gallium 管线渲染 Utah 茶壶（512x512 离屏 RGBA，
  VS MVP/法线旋转、FS 逐像素光照、深度缓冲），读回后通过 xclient 显示在
  桌面窗口，并保留 `/fat/TEAPOT.PPM` 与截图 dump。
- **注意**：`FD_MESA_DEBUG=notile` 仍用于当前未验证的 tiled/staging 路径
  规避；teapot 读回纹理使用 `PIPE_BIND_LINEAR`；`liboa-drm` 提交前回收已完成
  GPU fence（`msm_fences_reap`）。真机已重新验证 EGL/GLES 与窗口茶壶。

### 7. 红线与调试约定

- Q8B 驱动只作为硬件行为和寄存器参考，不搬运其实现代码。
- 不要读取 3D block 寄存器 `idx >= 32`：会锁死 SoC 总线并触发整机复位。
- 不把 Linux DRM ioctl 搬进内核或 `gpu` 服务；`/dev/dri/*` 由用户态
  `liboa-drm` 注册为 libuser 虚拟设备。
- 公共 GPU ABI 使用通用术语（command buffer / cmd / job / queue / fence / BO），
  不引入 Adreno/厂商术语。
- 保留离屏/IB dump 能力，不要为临时 brk 清理额外增加钩子或函数；调试完成后
  清理临时探针。

## 验证

真机 profile：`sc8280xp-microkernel`（`components/drivers/gpu-sc8280xp` +
`components/system/gpu` + `components/runtime/liboa-drm` + Mesa freedreno）：

```text
mesa ok rc=0 open=16 ver=1.9 dev=1 pipe=1 param=1 bo=1 map=1 gpu=690 chip=0x6090000 gmem=0x400000 magic=0x1234abcd
mesa offscreen ok rc=0 screen=1 ctx=1 tex=1 clear=1 read=1 pixel=4080bfff stride=256 draw=1 tri=ff0000ff corner=ff0000ff
```

## 当前边界

- 已跑通 A690 上电/GMU/CP、`gpu.v1` 桌面合成、`gpu-low.v1` BO/提交/fence，
  Mesa freedreno 离屏 3D，以及 Gallium 茶壶连续帧渲染和 xclient 窗口上屏；
- 真实 Mesa EGL surfaceless / GBM+EGL+GLES 前端与 Gallium 茶壶窗口已在真机
  重新验证通过；xclient 直接 EGL 渲染尚未接入；
- 调试用临时诊断代码（内核/用户态）不要留在最终镜像中。

## 相邻外设驱动（2026-12-29 新增，已真机验证）

- `components/drivers/gpio-sc8280xp`：SC8280XP TLMM GPIO 驱动，提供
  `gpio.v1`，集中承载 camera/power/bt/pcie/touch 的引脚配置、上下拉和输入
  输出，并导出触摸屏所需的边沿锁存扩展接口。
- `components/drivers/i2c-sc8280xp`：SC8280XP 开漏 GPIO bit-bang I2C 主控制器
  驱动，基于 `gpio.v1` 提供 `i2c.v1`，扩展 `i2c_transfer` 组合写读供 HI846
  16-bit 寄存器访问与 EC 帧协议使用。
- `components/drivers/nvme-sc8280xp`：SC8280XP PCIe2A（NVMe M.2）轮询块
  驱动，提供 `block.v1`；PCIe2A 主机控制器复用 `pcie-sc8280xp`（支持
  PCIe4 + PCIe2A）。
  真机 `[nvme-test] ok dev=0 capacity=2000409264 read=0 sig=aa55 first=00000000`。
  根因：Create I/O CQ 的 admin opcode 误用 `0x04`（Delete I/O CQ），修正为 `0x05`。
- `components/drivers/snd-sc8280xp`：ADSP PAS 1 固件启动、GLINK/AudioReach
  48 kHz 立体声 S16_LE 播放图、LPASS SoundWire + WSA8835-v2、APPS SMMU PCM
  DMA；`audio.v1`，测试应用 `sound-test`。真机
  `[sound-test] ok ready=1 failed=0 stage=3/active sent=24 submitted=24
  completed=24 queued=0 polls=343 error=0`，同一次启动内连续重复运行均通过，
  WSA8835 双扬使能状态 `ctrl=1 state=d err=0`。关键修复：
  - PAS metadata 经非缓存 DMA 映射写入前先 `mk_cache_flush()`，清除 PMM 复用
    物理页残留的脏 cache line，避免写回覆盖 metadata；SCM PAS 1/2/5 认证成功。
  - AudioReach SPF 查询 token 从 0 开始，250 ms 重试并消费首个
    `GPR_BASIC_RSP_RESULT` 错误；播放阶段 `audio_poll()` 继续泵 GLINK 接收。
  - SoundWire v1.6 DP `HCTRL` 为只写寄存器（读回恒为 0），跳过读回校验；
    重复运行时把 slave port bank 与 master 同步后再切到下一 bank。
  - 进程退出残留的音频 SMMU SMR/S2CR 与旧 context bank 按音频 SID 回收；
    ADSP 已在运行时用 SCM PAS shutdown（`0x206`）后重新认证加载。
- `components/drivers/bt-sc8280xp`：WCN6855 GENI UART2 115200 RTS/CTS、
  QCA H4/HPS UART patch/NVM 下载与 HCI 命令/事件；`bluetooth.v1`，测试应用
  `bt-test`。真机
  `[bt-test] ok ready=1 ... cmds=33 events=33 fw=wcnhpbtfw21.tlv nvm=wcnhpnv21g.bin err=`。
  根因：QCA NVM 文件头长度偏移由 `buf + pos_off` 修正为 `buf + pos_off - 3`。
- `components/drivers/camera-sc8280xp`：HI846（CCI2 位模拟 I2C）+ CAMCC +
  CSIPHY3/CSID3/VFE3 RDI0 + APPS SMMU RAW10 1280x720；`camera.v1`，测试应用
  `camera-test`。真机
  `[camera-test] ok ready=1 sensor=1 capture=1 chip=0846 stage=7/streaming
  cap_rc=1152000 ... bytes=1152000 err=`，`/fat/CAMERA_TEST.PPM` md5
  `bd4593e017e042de88ba2e9db318b440`。
- `components/drivers/power-gaokun3`：GPIO36/37 位模拟 I2C15 访问 0x38 EC，
  采样电池容量/电压/电流/AC/充电状态；`power.v1`，测试应用 `power-test`。
  真机
  `[power-test] ok ready=1 present=1 ac=0 charging=0 state=1/discharging
  cap=32% 7387mV -1055mA rc=0/0 polls=2 err=`。RTC（PMK8350/SDAM6）与
  VADC/thermal 尚未移植。

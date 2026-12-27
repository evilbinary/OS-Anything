# ADR 0002：Mesa 多 GPU 接入——用户态 DRM 兼容层 + 统一 GPU ABI

- 状态：Accepted
- 日期：2026-12-27
- 相关：`system/shared/drivers/gpu-low.v1.yml`、`components/common/include/gpu_low.h`、`components/drivers/gpu-sc8280xp/`、`components/system/gpu/`、`components/runtime/libuser/backend/ipc/src/gpu_low.c`

## 背景

目标是在 SC8280XP / Adreno 690（msm/freedreno）上接入 Mesa Gallium（EGL/GLES），并为后续 Mali（panfrost/panthor）、V3D、etnaviv、lima 等 GPU 留出统一接入方式。

当前 GPU 侧已有：

- `gpu.v1`：桌面合成使用的高级接口（A2D fill/blit、present 等）；
- `gpu-low.v1`：面向未来 3D/compute UMD 的低级接口（BO 导入、GPU VA、命令提交、fence），目前是 bring-up 级实现：
  - 仅支持外部物理地址导入，最多 32 个 BO；
  - 单命令 BO、最大 64KB 命令；
  - 提交在 gpu 服务内部同步等待完成；
  - GPU VA 暂用 SMMU CB0 identity map（`gpuva = phys`）。

Mesa 的 Linux 驱动通过 DRM/msm、DRM/v3d、DRM/panthor 等内核 UAPI 访问 GPU，假设存在：

- DRM fd、GEM 句柄、mmap offset；
- submitqueue、reloc/VM_BIND、fence/syncobj；
- CPU cache prep/finish、dma-buf/PRIME 等对象与生命周期语义。

OS-Anything 没有 Linux DRM 内核层，也不应该把 Linux DRM ioctl 搬进微内核或 gpu 服务。需要决定 Mesa 与 OSA GPU 服务之间的适配边界。

## 决策

**采用方案 A：用户态通用 DRM 兼容层（`liboa-drm`）+ 每厂商薄 ioctl 适配器 + 统一 OSA GPU 服务 ABI。**

**方案 B（每个厂商单独实现原生 Mesa winsys/backend，直接对接统一 GPU ABI）作为备选和个别驱动的逃生通道，不作为整体策略。**

核心原则：

1. **Mesa 上游驱动尽量不改**，各厂商复用上游 `freedreno`、`v3d`、`panfrost/panthor`、`etnaviv`、`lima`。
2. **Linux DRM UAPI 只存在于用户态 `liboa-drm`**；内核、微内核服务和 `gpu` 服务不感知 DRM ioctl。
3. **`gpu` 服务只提供一套通用 GPU ABI**：BO、队列、提交、fence、设备能力与资源生命周期；各 GPU 的寄存器、固件、电源、SMMU、硬件队列留在各自硬件驱动后端。
4. **新 GPU 只新增一个薄的厂商 ioctl adapter 和对应的硬件后端**，不复制整套 OS 适配代码。
5. 任何厂商若兼容层过重或影响性能，可以单独切换到方案 B，底层 GPU ABI 不变。

## 方案 A：通用 DRM 兼容层（选定）

### 分层

```text
应用 / EGL / GLES / xclient
              │
              ▼
Mesa 上游驱动（NIR / ir3 / Gallium / winsys）
  freedreno/msm   v3d   panfrost/panthor   etnaviv   lima
              │  Linux DRM ioctl / libdrm API
              ▼
liboa-drm（用户态通用 DRM 兼容框架）
  - 伪 DRM fd / render node / 设备枚举 / 每进程每 fd 上下文
  - 通用对象：GEM handle、BO、mmap、submitqueue、fence/syncobj
  - 统一 dispatch：DRM core ioctl 走公共实现，厂商 ioctl 走 adapter
  - OS shim：集中处理 open/close/ioctl/mmap/poll 等入口
              │
              ▼
厂商 ioctl adapter（每 GPU 一个薄层）
  msm.c（A690）   v3d.c   panthor.c   etnaviv.c   lima.c
  - 只做 UAPI 结构体到 OSA GPU ABI 的参数翻译
  - 不初始化硬件、不访问寄存器、不含板级地址
              │
              ▼
libuser gpu 客户端 / IPC binding
              │
              ▼
gpu 服务（统一 GPU ABI，泛化的 gpu-low）
              │  按 device/chip 分发到硬件后端
     ┌────────┴────────┐
gpu-sc8280xp       gpu-mali / gpu-v3d ...
（GMU/CP/SMMU）    （各自上电、固件、MMU、调度）
```

```
Mesa / libc open/mmap/ioctl/close
            │ musl 只翻译 syscall
            ▼
libuser 统一 fd 层（native fd + virtual fd）
            │ 通过 oa_fd_ops_t 分发
            ▼
liboa-drm / msm adapter
            │
            ▼
gpu_low -> gpu 服务
```


### `liboa-drm` 的职责

`liboa-drm` 是一个用户态库（建议放在 `components/runtime/liboa-drm/`），向 Mesa 提供 libdrm 兼容符号和最薄的 OS 入口适配：

1. **设备与上下文**
   - 枚举 OSA GPU 设备，向上游 Mesa 呈现 renderD128/card0 风格的逻辑设备；
   - 每次 `drmOpen`/`dup` 创建独立的打开上下文，句柄、BO、队列和 fence 均按上下文隔离；
   - 禁止使用单一全局 `g_gpu_fd`、固定全局 BO 表；
   - 进程退出时由 gpu 服务回收该客户端持有的 BO、队列和 fence。

2. **通用 DRM/GEM 语义**
   - 对象表：DRM 句柄 ↔ OSA BO 句柄；
   - `GEM_NEW` / `GEM_INFO` / `GEM_CLOSE` / `GEM_CPU_PREP` / `GEM_CPU_FINISH` / `GEM_MADVISE`；
   - `mmap`：把 BO 映射到调用进程地址空间，维护 mmap offset 到 BO 的映射；
   - `submitqueue` 与提交对象；
   - fence/syncobj：对 Mesa 呈现为句柄或伪 fd，底层落到 OSA fence；
   - 需要时提供 PRIME/dma-buf 的句柄导入导出，但第一版不依赖真实 Linux dma-buf fd。

3. **OS 入口集中适配**
   - 对 Mesa 需要的 `open` / `close` / `ioctl` / `mmap` / `poll` 做一层集中封装，避免每个厂商各自散落拦截逻辑；
   - 优先通过链接期替换 libdrm 符号和在 Mesa port 目录提供薄头文件/wrapper 解决；不依赖系统级全局符号劫持；
   - 伪设备 fd 的所有权、阻塞/非阻塞、超时语义在 `liboa-drm` 内统一定义。

4. **厂商 adapter dispatch**
   - DRM core 通用命令由 `liboa-drm` 公共层处理；
   - 厂商 ioctl 按编号分发到已注册的 adapter；
   - adapter 只翻译参数并调用 `liboa-drm` 内部的 GPU ABI client；不直接访问 MMIO、不包含硬件寄存器初始化或板级地址。

### 厂商 adapter 的最小范围

第一版按需实现，不追求覆盖完整 Linux UAPI：

| 厂商 | 主要 ioctl/能力 | 复杂度 | 说明 |
|---|---|---|---|
| msm / freedreno（A690） | `GET_PARAM`、`GEM_NEW`、`GEM_INFO`、`CPU_PREP/FINISH`、`SUBMIT`、`SUBMITQUEUE_*`、`WAIT_FENCE`、`GEM_CLOSE`；后续 VM_BIND/syncobj | 中高 | 首先支持 A690 所需最小子集；reloc/VM_BIND 先能工作再扩展 |
| v3d | `GET_PARAM`、`CREATE_BO`、`MMAP_BO`、`SUBMIT_CL/TFU/CSD`、`WAIT_BO` | 中低 | 接口简单，适合作为通用框架的第二个验证对象 |
| panthor / panfrost（Mali） | CSF group/queue、VM_BIND、syncobj、tiler heap 等 | 高 | 先用最小渲染路径验证；若兼容层膨胀，可单独切方案 B |
| etnaviv / lima | GEM、submit、wait fence | 中低 | 按需接入 |

约束：

- 所有 UAPI 结构布局、ioctl 编号来自对应厂商 UAPI 头，不搬运 GPL 内核实现代码，不参考/搬运 Q8B 驱动代码；
- adapter 只做“翻译”，不得把策略、缓存一致性或权限检查散落在 adapter 里，这些由通用层和 gpu 服务统一处理；
- 每个 adapter 必须有独立单元测试，至少覆盖 ioctl 参数校验、句柄生命周期和错误返回。

### 统一 GPU ABI 需要补齐的能力

`gpu-low.v1` 当前是 draft，面向 Mesa 需要演进为通用低级 ABI（沿用 function-call 接口契约，向后兼容地扩展或发布新 revision）：

1. **设备能力与参数**
   - `chip_id` / `gpu_id` / 设备名、GMEM 大小、VA 位数、优先级队列数量；
   - 可查询参数表，对应 Mesa 的 `GET_PARAM`；
   - 多设备枚举（可用 device id 或独立端点），不写死 SC8280XP。

2. **BO 生命周期**
   - BO 创建/销毁/导入/导出、64 位物理/GPU VA、对齐与大小；
   - 缓存属性（CPU cached/write-combine/coherent、GPU read-only）、用途标记（scanout、command、image、hint）；
   - CPU 映射/解映射、CPU prep/finish（flush/invalidate）；
   - 每客户端句柄表与进程退出自动回收；
   - 第一版允许 identity map（`gpuva = phys`）；后续再支持独立 GPU VA 分配和 VM_BIND，ABI 预留字段。

3. **异步提交与 fence**
   - 创建提交队列（engine / priority）；
   - 一次 job 携带命令缓冲列表和 BO 列表（命令缓冲 BO + 引用 BO），提交立即返回 fence；
   - fence poll/wait(timeout)/destroy；
   - 后续扩展 timeline syncobj、与 CPU 线程的睡眠/唤醒绑定；
   - A2D 合成和 3D 提交共享队列/调度策略，避免 3D 阻塞桌面合成。

4. **内存与共享**
   - 用户态通过共享/连续内存分配器创建 BO 再导入 gpu 服务（延续当前 `gpu_low_bo_import` 模型）；
   - 后续需要零拷贝上屏时，提供 BO 句柄/物理页描述给 xserver/display，通过现有 GPU blit 或 scanout 路径展示；
   - 不假设 Linux dma-buf fd。

5. **错误与恢复**
   - 提交超时、GPU fault、队列复位、客户端资源清理；
   - 错误码与 `gpu_low_status` 语义明确，adapter 只向上翻译错误码，不自行重试硬件。

### gpu-low.v1 术语与 Ops 分层

**术语统一为 GPU 通用词，不把厂商术语放进公共 ABI：**

- 公共接口统一使用 command buffer / cmd（命令缓冲）、job、queue、fence、BO；
- IB（Indirect Buffer）、PM4、CP 只允许出现在 Adreno/SC8280XP 驱动内部注释和实现里；
- CL、job descriptor、CSF 等各厂商术语同样只留在各自驱动内；
- 后端命令描述使用通用的 `gpu_low_cmd_t { addr, size }`（地址和字节数），不暴露 PM4 dword 单位。

**提交接口只保留一套语义：job builder。** 移除旧的单命令 `gpu_low_submit` / `gpu_job_t` 公共入口：

```text
gpu_low_job_begin(dev, engine, flags, wait_fence, &job)
gpu_low_job_add_cmd(dev, job, cmd_bo, cmd_offset, cmd_size)
gpu_low_job_add_bo(dev, job, bo, flags)
gpu_low_job_commit(dev, job, &fence)
gpu_low_job_abort(dev, job)
```

- 单命令提交只是“一个 command 的 job”；不再保留第二套公共提交 ABI/ops/IPC；
- 客户端头文件提供 `gpu_low_submit_one()` inline 便捷封装（内部执行 `job_begin` + `job_add_cmd` + `job_commit`），只方便单命令调用，不进入 `oa_gpu_low_ops_t`、IPC 或后端。

**`oa_gpu_low_ops_t` 按职责分成四组（嵌入式子结构，不拆散文件/生成器）：**

| 组 | 操作 | 职责 |
|---|---|---|
| `device` | `caps`、`get_param`、`status` | GPU 能力、参数、状态 |
| `memory` | `bo_import`、`bo_destroy`、`bo_gpuva`、`bo_cpu_prep`、`bo_cpu_finish` | BO 导入/生命周期/GPU VA/CPU 访问同步 |
| `submit` | `job_begin`、`job_add_cmd`、`job_add_bo`、`job_commit`、`job_abort` | job 构造与提交 |
| `sync` | `fence_poll`、`fence_wait`、`fence_destroy` | fence 查询、等待与释放 |

**通用状态管理与硬件后端分离：**

- `components/runtime/gpu-low-core/` 提供 `gpu_low_core_ops`，负责所有厂商无关状态：BO/fence/job 句柄表、参数校验、job 构造、BO 依赖序列、CPU prep 等待；
- 驱动只实现最小 `oa_gpu_low_backend_t` 回调：`caps`、`get_param`、`bo_import`、`submit`（命令缓冲数组 → 硬件序列号）、`fence_poll`、`fence_wait`、`ready`；
- `oa_gpu_low_ops_t` 对外，`oa_gpu_low_backend_t` 对驱动，`gpu_low_core` 在中间适配；不把两套接口合并成一个。

### 数据流示例

**BO 创建与映射（Mesa `fd_bo_new`）：**

```text
Mesa fd_bo_new
  -> liboa-drm: GEM_NEW(msm adapter)
  -> 分配共享内存/DMA buffer（用户态公共分配器）
  -> gpu_low_bo_import(phys, size, flags) -> OSA BO 句柄
  -> 记录 DRM handle <-> OSA BO <-> mmap offset
  <- Mesa mmap() 得到 CPU VA
```

**命令提交（Mesa ringbuffer flush）：**

```text
Mesa 写 PM4 到命令 BO
  -> liboa-drm: MSM SUBMIT(cmds[], bos[], fence)
  -> msm adapter: job_begin -> job_add_cmd* -> job_add_bo* -> job_commit
  -> gpu 服务入队/提交硬件队列，立即返回 fence
  <- liboa-drm 把 OSA fence 包装成 DRM fence/syncobj
```

**上屏：**

```text
Mesa EGL 渲染完成
  -> EGL platform 调用 xclient 共享缓冲 present
  -> xserver 使用现有 present/blit 路径交给 gpu.v1 合成
  -> desktop 合批 present
```

第一版不做 GBM/DRM modeset 上屏，EGL 使用 surfaceless 或自定义 OSA EGL platform；窗口展示通过 xclient 共享 buffer + xserver present 完成。

## 方案 B：原生 Mesa winsys/backend（Plan B）

### 思路

不模拟 Linux DRM UAPI，直接在 Mesa 各驱动已有的内核抽象层下面接 OSA GPU ABI，通过 libuser gpu 客户端调用 gpu 服务：

```text
Mesa 驱动核心
  ├─ freedreno: fd_device / fd_pipe / fd_bo / fd_ringbuffer 的 osa 后端
  ├─ etnaviv:   etna_device 后端
  ├─ panfrost/panthor: pan_kmod 后端
  ├─ v3d:       在 winsys 增加薄的 osa 调用层
  └─ liboa-drm 不再需要
              │
              ▼
      统一 OSA GPU ABI / gpu 服务
```

各驱动的接入点和改造量不同：

- **freedreno**：`src/freedreno/drm/` 已有清晰的 `fd_device` 等接口，可新增 `drm/osa` 后端替代 `drm/msm`，共享 `freedreno_ringbuffer_sp.c` 等逻辑；
- **etnaviv**：与 freedreno 类似，替换设备/BO 后端；
- **panfrost/panthor**：Mesa 已有 `pan_kmod` 抽象，可新增 Osa 后端；
- **v3d**：更直接地调用 `v3d_ioctl`/libdrm，需要整理出薄接口或直接改 winsys；
- **lima**：按实际 Mesa 版本的设备接口接入。

### 优点

- 语义最干净：64 位、异步提交、fence、BO 生命周期直接映射到 OSA GPU ABI；
- 无 Linux ioctl/fd/mmap/dma-buf 语义包袱，无伪 fd 和全局符号拦截；
- 热路径少一层翻译，调试链路短；
- 对有清晰内核抽象的驱动（freedreno、etnaviv、pan_kmod）改造量可控。

### 缺点

- 每个厂商都要改 Mesa 内部接口，而且各驱动的抽象层不同；
- 需要跟随 Mesa 内部接口变化维护多个后端；
- 新 GPU 接入成本随厂商数量线性增长；
- 对直接依赖 libdrm/ioctl 的驱动（如 v3d）改造可能比写 adapter 更大。

### 适用条件与逃生通道

方案 B 不作为整体策略，但保留以下触发条件：

- 某厂商的 DRM 兼容层复杂度失控（典型如 panthor 的 CSF/VM_BIND/syncobj，或后续 msm 的 VM_BIND/syncobj 语义）；
- 兼容层在提交/等待热路径上成为性能瓶颈；
- 该驱动需要依赖伪 fd、dma-buf、poll 等难以自然模拟的 Linux 语义；
- 该驱动在 Mesa 中已有稳定清晰的 kernel 抽象，原生后端代码量小于兼容层。

触发时只切换该厂商的 Mesa 适配方式，统一 GPU 服务 ABI 和硬件后端不变，`liboa-drm` 继续服务其他厂商。

## 方案对比

| 维度 | A：通用 DRM 兼容层（选定） | B：原生 Mesa 后端（Plan B） |
|---|---|---|
| Mesa 上游复用 | 高，驱动基本不改 | 中，按驱动修改内部接口 |
| 新增 GPU 成本 | 一个薄 ioctl adapter | 一套 Mesa 后端 |
| Mesa 升级维护 | 集中在稳定 DRM UAPI 边界 | 跟随各驱动内部接口变动 |
| OS 语义洁净度 | 中，用户态模拟部分 Linux DRM 语义 | 高，直接对接 OSA ABI |
| 性能 | 有翻译层开销，可批量优化 | 最优，少一层翻译 |
| 复杂驱动（panthor/msm） | 兼容层较重，受控 | 后端工作量也大，但语义直接 |
| 多厂商扩展性 | 好 | 随厂商数量增长成本高 |

## 非目标

- 不把 Linux DRM/msm/panthor ioctl、syncobj、dma-buf 实现搬进内核或 gpu 服务；
- 不实现完整 Linux DRM 子系统、DRM modeset、GBM 平台（第一版）；
- 不支持 Vulkan/Turnip（后续可基于同一 GPU ABI 再接）；
- 不复制 Q8B/Linux 内核驱动实现代码；
- 不写死 SC8280XP 地址、板级 MMIO 或设备参数。

## 实施阶段与验收

### 阶段 0：通用 GPU ABI 扩展

- 在现有 `gpu-low.v1` 基础上补齐：64 位 BO 句柄/GPU VA、放大 BO 表、多命令缓冲/大命令缓冲、BO 列表提交、异步 submit + fence、CPU prep/finish、参数查询、per-client 回收；
- 公共提交统一为 job builder；术语统一为 command buffer/job/fence，厂商词只留在驱动内部；
- `oa_gpu_low_ops_t` 按 device/memory/submit/sync 四组划分；通用 BO/fence/job 状态管理上移到 `gpu-low-core`，驱动只保留最小硬件后端；
- 保持 function-call 接口契约和生成 binding 流程，不手写 wire 布局；
- 扩展 `gpu-test` 覆盖多 BO、异步 fence、失败与超时路径。

验收：不依赖 Mesa，用 gpu-test 完成异步提交、fence 顺序、BO 生命周期和错误路径验证。

### 阶段 1：`liboa-drm` 通用框架

- 已落地 `components/runtime/liboa-drm/` 核心：设备注册/查找、每 open 文件上下文、每上下文 GEM 句柄表、模拟 mmap offset、adapter open/close/ioctl 分发和关闭回收；
- 已用 mock adapter 的 host 单测验证句柄隔离、mmap 查找、ioctl 转发、释放顺序和句柄表耗尽；
- 待继续：fence/syncobj 包装、集中式 OS 入口适配（伪 fd / mmap）和 msm adapter 接入。

验收：同一套 core 测试通过，多个打开上下文互不串句柄，关闭后无残留对象。

### 阶段 2：msm adapter + A690 首个三角形

- 实现 msm 最小 ioctl 子集：`GET_PARAM`、`GEM_NEW/INFO/CLOSE`、`CPU_PREP/FINISH`、`SUBMIT`、`WAIT_FENCE`、必要的 submitqueue；
- 引入 Mesa freedreno/Gallium 最小构建（GLES2/3 + EGL surfaceless，后续再评估 GLSL 编译器所需的 C++/libc++ 支持）；
- 先走 `pipe_context` 离屏渲染，CPU readback 校验三角形/清屏结果；
- 验证 A690 的 GMU/SQE 固件与 Mesa a6xx 命令流兼容性。

验收：A690 上离屏渲染结果正确，提交异步返回 fence，超时/错误可恢复，桌面合成不受阻塞。

### 阶段 3：EGL/GLES 与窗口集成

- EGL surfaceless/FBO 渲染稳定；
- 用 xclient 共享缓冲作为 EGL 输出目标，`eglSwapBuffers` 触发 `xclient_window_present`；
- xserver 复用现有 present/blit 到 gpu.v1 合成，desktop 继续合批 present；
- 不引入 GBM/DRM modeset。

验收：一个 GLES 测试窗口在桌面显示并稳定刷新，窗口尺寸/旋转/缩放正确。

### 阶段 4：多厂商扩展

- 新增 V3D adapter 作为通用框架的第二个验证对象；
- 按硬件可用性逐步加入 panthor/etnaviv/lima adapter；
- 每个 adapter 配套最小渲染测试和回归测试；
- 任一驱动满足方案 B 触发条件时，单独切换为原生 Mesa 后端，保持统一 GPU ABI 不变。

验收：同一 `liboa-drm` 框架下至少两个厂商驱动可独立工作，gpu 服务不包含厂商 DRM UAPI 细节。

## 风险与待确认

- Mesa 版本对 Adreno 690 的支持情况，以及现有 GMU/SQE 固件与 Mesa a6xx 的兼容性；
- Mesa GLSL 前端 C++ 运行时（libc++/libc++abi）与静态链接/动态加载策略；
- 用户态伪 DRM fd 与 Mesa loader 的 `open`/`mmap`/`poll` 适配边界，避免全局符号劫持带来的不确定性；
- 低层异步提交已具备，但多队列调度仍需与 A2D 合成共存；
- 多客户端 BO 共享与上屏零拷贝路径的物理内存/句柄传递方式。

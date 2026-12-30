# 驱动开发 skill：microkernel EL0 用户态驱动

状态：实现指南（持续同步）
日期：2026-12-19
相关：`docs/system/DEVELOP.md`、`docs/system/BINDING.md`、`docs/system/SERVICE.md`、`docs/system/ASSEMBLY.md`、`docs/system/HARDWARE.md`
参考实现：`gpio.v1`（`gpio-rp1` + `system/gpio`）、`fan.v1`（`fan-bcm2712` + `system/fan`）、`audio.v1`（`virtio-snd` + `services/audio` + `system/sound`，同一驱动源码支持 `OA_VIRTIO_SND_TEST` fake virtio-mmio host 单测）

本文回答：给 microkernel family 新增一个硬件驱动时，从接口到真机要改哪些文件、
按什么顺序改、如何验证，以及已经踩过的坑。

---

## 1. 先选驱动形态

| 形态 | 适用场景 | 例子 |
|---|---|---|
| **EL0 用户态驱动 + EL0 服务（首选）** | 设备寄存器能映射到用户态，轮询或用户态可处理的设备 | `gpio-rp1` + `system/gpio`、`fan-bcm2712` + `system/fan`、`rp1-gem` + `system/net` |
| 内核直连驱动 | 启动早期必需、或必须在内核态完成的设备路径 | `virtio-blk`、`sdhci-bcm2712` |
| 纯库/第三方端口 | 没有独立硬件接口 | `lwip`、`runtime-c` |

规则：

- **能放 EL0 就不改内核**。内核只提供机制（MMIO 窗口、device cap、`mk_map_device`、
  `mk_cache_flush`、`mk_sleep_ticks`），设备逻辑放 `components/drivers/`。
- 内核代码不裸写 asm，沿用 `components/kernel/cpu` 的 helper；EL0 驱动或第三方端口
  允许必要的 inline asm（屏障、寄存器访问）。
- 驱动只通过接口暴露能力，调用方不感知 direct/IPC binding、寄存器布局和硬件地址。

---

## 2. 新增一个驱动涉及的文件

以接口 `<name>.v1`、驱动组件 `<drv>`、服务进程 `<svc>` 为例：

```text
system/shared/drivers/<name>.v1.yml            # 1. 接口契约
system/shared/bindings/<name>.ipc.yml          # 2. IPC binding 声明
components/common/include/<name>.h             # 3. 公共函数 ABI
components/common/include/<name>_ops.h         #    C 级 ops 表（内部）
components/drivers/<drv>/component.yml         # 4. 驱动组件清单
components/drivers/<drv>/src/<drv>.c           #    EL0 驱动实现 + ops 表
components/runtime/libuser/backend/ipc/include/<name>_ipc.h
components/runtime/libuser/backend/ipc/include/<name>_ipc_{wire,client}.generated.h
components/runtime/libuser/backend/ipc/src/<name>.c   # 5. libuser 客户端（direct/IPC 分发）
components/system/<svc>/component.yml          # 6. EL0 服务进程
components/system/<svc>/src/main.c
components/system/<svc>/src/<name>_ipc_dispatch.generated.h
system/families/microkernel/family.yml         # 7. 接口插槽
profiles/rpi5/system.yml                       #    实例、app、启动顺序、verify
system/platforms/rpi5/platform.yml             #    dt match -> driver
harness/osa/families/firmware_image.py         #    USER_CFLAGS 加 OA_<NAME>_OPS_ONLY
components/runtime/libuser/component.yml       #    ipc 实现 sources 加客户端源文件
```

---

## 3. 步骤

### 3.1 接口先行

在 `system/shared/drivers/<name>.v1.yml` 定义方法、标量参数与返回值：

- 方法返回 `i32`（成功 `0`，失败负 errno），不要返回裸指针。
- 能塞进 IPC 6 个 word 的参数/结果保持标量；大块数据才使用共享内存页。
- 在 `system/families/microkernel/family.yml` 的 `interfaces:` 增加：

```yaml
interfaces:
  <name>: <name>.v1
```

否则 compose 会报 `component ... provides <name>.v1, which family microkernel does not define`。

### 3.2 Binding 与生成代码

在 `system/shared/bindings/<name>.ipc.yml` 声明 binding：

- `id` 必须等于文件名 stem（如 `gpio.ipc`）；`interface` 引用已存在的接口。
- `endpoint: MK_EP_<NAME>`、`prefix: <name>_ipc`、`dispatch_type`、`dispatch_symbol`、
  `dispatch_count`、`policy.invalid` 按现有 `gpio.ipc.yml` / `fan.ipc.yml` 填写。
- 每个 operation 绑定 `op` 常量、`handler: op_<method>`、参数 `word` 下标与结果 word。

生成三份头文件（生成结果要提交，之后不要手改）：

```bash
PYTHONPATH=harness python3 -m osa.bindings system/shared/bindings/<name>.ipc.yml \
  --kind codec --output components/runtime/libuser/backend/ipc/include/<name>_ipc_wire.generated.h
PYTHONPATH=harness python3 -m osa.bindings system/shared/bindings/<name>.ipc.yml \
  --kind client --output components/runtime/libuser/backend/ipc/include/<name>_ipc_client.generated.h
PYTHONPATH=harness python3 -m osa.bindings system/shared/bindings/<name>.ipc.yml \
  --kind dispatch --output components/system/<svc>/src/<name>_ipc_dispatch.generated.h
```

### 3.3 公共 ABI 与 ops 表

- `components/common/include/<name>.h`：公开 `fan_*` / `gpio_*` 风格的函数和常量，
  不包含 binding、endpoint 或寄存器信息。
- `<name>_ops.h`：C 级 `oa_<name>_ops_t`，包含 `init` 与各硬件操作函数指针。
- 驱动导出 `const oa_<name>_ops_t <component_id>_ops`（连字符转下划线），
  binding 生成器按组件 id 推导这个名字，不要改。

### 3.4 驱动组件与编译接入

`components/drivers/<drv>/component.yml` 关键字段：

```yaml
apiVersion: osa/v0
kind: Component
id: gpio-rp1
role: driver
version: 0.1.0
language: c
targets: [metal]
toolchains: [aarch64-none-elf]
provides: [gpio.v1]
requires: []
architectures: [arm64]
protocol: platform          # 必须是 schema 枚举值，不要写接口名（如 gpio）
matches:
  - "dt:raspberrypi,rp1-gpio"
  - "mmio:0x1f00000000"
resources:
  mmio: true
  mmio_size: 0x110000
  irq: 0
  dma: false
compatibility:
  families: microkernel
  domain: process
  isa: armv8a
implementations:
  default:
    source: src/gpio_rp1.c
    include:
      - ../../common/include
    user:
      source: src/gpio_rp1.c
      include:
        - ../../common/include
```

注意：

- `protocol` 填 schema 允许的值（`platform`、`display` 等），不是任意接口名。
- 驱动源码用 `#ifndef OA_<NAME>_OPS_ONLY` 包住公共 API，只暴露 ops 表和硬件实现；
  公共 API 由 libuser 客户端统一提供，避免和 app 里的定义冲突。
- 在 `harness/osa/families/firmware_image.py` 的 `USER_CFLAGS` 加
  `-DOA_<NAME>_OPS_ONLY`（如 `-DOA_GPIO_OPS_ONLY`、`-DOA_FAN_OPS_ONLY`）。
- 在 `components/runtime/libuser/component.yml` 的 `ipc` 实现 `sources` 里加入
  `backend/ipc/src/<name>.c`。
- 在 `system/platforms/<platform>/platform.yml` 加同样的 `dt:`/`mmio:` 匹配项，
  确保平台文档和匹配检查能看到该驱动。

### 3.5 EL0 驱动实现

寄存器访问模板：

```c
#if defined(OA_USER_MODE)
#define X_BASE 0x48600000UL          /* app MMIO 资源窗口 */
#else
#define X_BASE 0x1F00000000UL        /* 物理地址（内核/参考） */
#endif

static inline u32 x_rd(u32 off) {
    return *(volatile u32 *)(unsigned long)(X_BASE + off);
}
static inline void x_wr(u32 off, u32 val) {
    *(volatile u32 *)(unsigned long)(X_BASE + off) = val;
    __asm__ volatile("dsb sy" ::: "memory");
}
```

规则：

- **app MMIO 窗口**：profile 把该 app domain 中唯一 MMIO provider 的设备地址映射到
  `0x48600000`，大小来自 `resources.mmio_size`。一个 app 只有一个窗口；第二个设备
  要么通过 IPC 访问，要么用下面的 `mk_map_device`。
- **额外设备页**：用 `mk_map_device(pa, size)` 映射页对齐的物理页，返回 VA（>0 成功）。
  它要求调用进程有 `OA_CAP_OBJ_DEVICE`；app 拥有 MMIO 资源时 task factory 会自动授予。
  该映射使用 Device 属性（非缓存），适合 mailbox/控制寄存器页。
- **固件 mailbox / DMA 一致性**：
  - 消息缓冲区必须 16 字节对齐（建议 256），并通过 `mk_phys()` 取物理地址，
    mailbox 只接受 `< 4GiB` 的物理地址。
  - 发送前调用 `mk_cache_flush(va, len)`（`dc civac`，clean+invalidate）。
  - 收到响应后**必须再次** `mk_cache_flush(va, len)`，否则 CPU cache 里的旧行会遮蔽
    固件写入的新响应。
  - Pi5 mailbox 在 CPU 侧地址 `0x107c013880`（页 `0x107c013000` + `0x880`），
    不是旧的 `PERI_BASE + 0xB880`。
- **禁止忙等**：周期任务/控制循环用 `mk_sleep_ticks()`；忙等会推高 `ps` 的 CPU%，
  并拖慢网络/IPC。
- 硬件初始化失败要能降级：返回错误、记录一次日志，不影响系统继续启动。

### 3.6 libuser 客户端

`components/runtime/libuser/backend/ipc/src/<name>.c` 负责对调用者隐藏 binding：

- include 顺序：`<name>.h`、`<name>_ops.h`、`<name>_ipc.h`、`mk.h`、`oa_<name>_app.generated.h`，
  再定义 `call` 助手并 include `<name>_ipc_client.generated.h`。
- `oa_<name>_app.generated.h` / `oa_<name>_app_config_t` 由 `codegen_c.py` 按 app 自动生成，
  不要手写。设备项 `binding == OA_<NAME>_BINDING_DIRECT` 时调 `device->ops`；
  IPC 时取 `device->endpoint`（或通过 service core 查询）再 `mk_ipc_call`。
- 公共函数加 `__attribute__((weak))`，允许 direct 场景覆盖。
- 每个 app 都会生成一份 `oa_<name>_app.c` 配置表，所以所有 app 都能链接该客户端；
  没有被 `requires` 链到的 app 得到空设备表，调用返回无设备错误。

### 3.7 EL0 服务进程

以 `system/gpio`、`system/fan` 为模板：

```c
int main(void) {
    /* 初始化/打开硬件，打印一行可 verify 的启动摘要 */
    mk_service_register("<svc>", 1, MK_EP_<NAME>);
    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(MK_EP_<NAME>, &msg) < 0) {
            break;
        }
        handle_request(&msg);          /* 查生成的 dispatch 表 */
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
}
```

- endpoint 常量加到 `components/services/syscall-mk/include/mk_syscall.h`（`MK_EP_*`），
  profile 里 app 的 `endpoint:` 必须一致。
- 需要周期性策略（如风扇每 2 秒按温度调档）时，不要阻塞在 `mk_ipc_recv`：
  用 `mk_sleep_ticks(slice)` 睡眠，醒来后 `while (mk_ipc_try_recv(...) == 0)` 处理消息。
  当前 tick = 1000 Hz（`OA_MK_TIMER_HZ = 1000`），20 tick = 20ms，2000 tick = 2s。
- `mk_sleep_ticks` 依赖内核的定时睡眠支持：`process_sleep_ticks` 设置 `wake_tick`，
  两个 CPU 的 timer IRQ 路径都要调用 `process_wake_expired(timer_ticks())`。
  IPC 发送会给 owner 置事件位，但睡眠中若 `wait_mask == 0` 不会被立刻唤醒，
  因此服务主循环要靠 slice 轮询 `try_recv`（slice 足够小即可保证响应延迟）。
- handler 内做参数范围检查，错误通过 `msg->code = -errno` 返回；不要让服务崩溃。

### 3.8 Profile / 平台接线

1. `system/families/microkernel/family.yml`：`interfaces:` 加 `<name>: <name>.v1`。
2. `profiles/<id>/system.yml`：
   - 实例放驱动组件，domain 与对应 app 同名以得到 direct binding，例如：

     ```yaml
     instances:
       fan0:
         component: fan-bcm2712@0.1.0
         domain: fan
     apps:
       fan:
         component: system/fan
         endpoint: 11
         grants: [1, 5]
         startup: true
     ```

   - app 的 `component.yml` 里 `requires: [<name>.v1, ...]` 会驱动 assembly 自动建 link；
     domain 相同推导 direct，不同 process domain 推导 IPC。
   - `verify.expect` 加一条驱动/服务的启动日志，真机或 QEMU 启动即可验证。
3. 需要匹配新设备时在 `system/platforms/<platform>/platform.yml` 加 `match` + `driver`。

---

## 4. 常见坑

| 现象 | 原因 | 处理 |
|---|---|---|
| `protocol` schema 校验失败 | 把接口名（如 `gpio`）填进了 `protocol` | 用枚举值（`platform`、`display` 等） |
| 服务调不通、客户端返回无设备 | app 没有 `requires` 对应接口，或 profile 没有实例/链接 | 检查 app component.yml 与 profile instances/apps |
| `mk_map_device` 返回负值 | 进程没有 `OA_CAP_OBJ_DEVICE` | 给 app 声明 MMIO 资源（`resources.mmio: true`） |
| mailbox 读回旧数据/失败 | 响应后没做 cache invalidate；或 buffer 未 16 字节对齐/超过 4GB | 收发前后都 `mk_cache_flush`；对齐静态 buffer；查 `mk_phys` |
| 写 `/fat/kernel8.img` 超时后文件消失 | 上传被中断，dev 服务删除未完成文件 | 用 `curl --max-time 900 -H 'Expect:' -T ...` 重传，先 md5 校验 |
| 真机网络卡顿/丢包 | 开机自启的 `display-test` 占 CPU | 通过 `/run` kill display-test 后再测网络 |
| `ps` 某进程 CPU% 很高 | 用户态忙等轮询 | 改用 `mk_sleep_ticks` + `mk_ipc_try_recv` |
| 两个设备抢同一个 app MMIO 窗口 | app 只有一个 `0x48600000` 窗口 | 拆到不同 app domain/服务，或用 `mk_map_device` 映射额外页 |
| 生成表里的 ops 符号不存在 | 组件 id 与 `_ops` 符号不一致 | 组件 id `<a>-<b>` 对应 `<a>_<b>_ops` |

Pi5 已知硬件参数（来自 YiYiYa 对照与实测）：

- RP1 寄存器物理窗口 `0x1f00000000`，app 映射到 `0x48600000`，大小 `0x110000`。
- RP1 GPIO：`IO_BANK +0xD0000`、`SYS_RIO +0xE0000`、`PADS_BANK +0xF0000`，
  全局引脚 0-53，bank 0=0-27 / 1=28-33 / 2=34-53。
- RP1 PWM1：`0x9C000`，时钟块 `0x18000`，风扇 PWM 用通道 3 / GPIO45
  （`ALTF0` + pull-down，反相，~24kHz）。
- BCM2712 固件 mailbox 属性页 `0x107c013000`，寄存器基址 `0x107c013880`；
  `GET_TEMPERATURE` tag `0x00030006`，响应 `data_size` 置 bit31 表示有效，
  值在响应结构体 `value` 字段（毫摄氏度）。

---

## 5. 验证清单

```bash
# 1. YAML / 接口 / 生成器回归
PYTHONPATH=harness python3 -m osa validate system/shared/drivers/<name>.v1.yml
PYTHONPATH=harness python3 -m osa validate system/shared/bindings/<name>.ipc.yml
PYTHONPATH=harness python3 -m osa validate components/drivers/<drv>/component.yml
PYTHONPATH=harness python3 -m osa verify-interface <name>.v1
PYTHONPATH=harness python3 harness/tests/test_bindings.py

# 2. 构建目标 profile
PYTHONPATH=harness python3 -m osa build --system profiles/rpi5/system.yml
```

真机（Pi5）上传与验证：

```bash
curl --max-time 900 -H 'Expect:' \
  -T out/rpi5/0.1.0/metal/image/kernel8.img \
  http://192.168.1.250:9004/fat/kernel8.img
md5 out/rpi5/0.1.0/metal/image/kernel8.img
curl http://192.168.1.250:9004/md5//fat/kernel8.img
curl -X POST http://192.168.1.250:9004/reboot
# 启动后（稳定网络/调试）：
curl -X POST -d ps http://192.168.1.250:9004/run
curl -X POST -d 'kill <display-test pid>' http://192.168.1.250:9004/run
```

最小验收：

- [ ] 接口 YAML、binding YAML、组件 YAML 校验通过，`verify-interface` 通过。
- [ ] `test_bindings.py` 与目标 profile 构建通过。
- [ ] 生成的 per-app 表里，本 app 是 direct、其他消费者是 IPC（或按设计全 IPC）。
- [ ] 真机启动日志出现驱动/服务摘要；`ps` 中服务存活且 CPU% 不异常。
- [ ] 通过 IPC 客户端或服务日志验证至少一次读/写硬件操作，并校验上传内核 md5。

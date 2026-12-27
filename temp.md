建议不要再继续只靠缩小 SPI 超时来“止血”，应该按分层解耦来改。目标架构是：
业务进程/驱动
   │ 异步、非阻塞
   ├──> console 服务 ──> UART/KFB（只增内存缓冲，不碰磁盘）
   │        │ 异步发日志记录（满则丢/覆盖）
   │        └──> log 服务 ──> VFS -> FAT32 -> USB（慢/失败只影响日志）
   │
   ├──> input 服务（输入聚合）
   │        ▲              ▲
   │        │ HID 事件     │ touch 事件
   │      usb 服务       touch 服务（SPI6/Himax 独立进程）
   │        │
   │        └── block.v1 -> VFS（带超时/错误）
   │
   └──> xserver/gpu/desktop（不依赖 VFS/USB 存活）
第一阶段：切断日志依赖（优先级最高）
要解决的依赖链：console -> VFS -> FAT32 -> USB。
改动
1. 新增独立 log 服务
- log 服务唯一负责打开 /fat/BOOTLOG.TXT、fs_write、fs_fsync。
- 使用异步 IPC 接收日志记录；队列满直接丢弃或覆盖。
- 批量写盘，例如 4KB 或 1 秒触发一次 fs_fsync，不再每条日志 fsync。
- VFS/USB 卡住时，log 服务阻塞在自己进程里，不影响别人。
2. console 服务去掉所有文件操作
- 删除 g_log_fd、g_log_buf 的落盘逻辑。
- console 只做三件事：写 UART、写 KFB、把日志行异步发给 log 服务。
- 发给 log 服务使用 one-way ipc_send，不等待 reply。
- log 服务未启动时，console 在内存里保留一小段启动日志，服务上线后补发。
3. mk_console_write / mk_console_puts 改为非阻塞
- 目前 console_write_ep() 使用 mk_ipc_call()，会一直等 console reply。
- 改成 mk_ipc_send() one-way；console 不再回复。
- 额外保留一个 mk_console_write_sync()，仅给崩溃/最后关机日志使用。
4. 日志限流
- 调试日志、xserver perf、USB diag 等高频率日志应可配置关闭/降采样。
- BOOTLOG.TXT 不再每条同步强制写入磁盘，系统卡死时最多丢最后几行，但不会再消失。
验收标准
- 让 log 服务不启动，或让 VFS/USB 阻塞：gpu/xserver/init 仍能正常打印并继续运行，不会卡在 console IPC。
- 启动时间不再受 fsync 每条日志影响。
第二阶段：拆分 usb 和 touch
要解决的问题：usb 一个进程同时做 xHCI、块设备、HID、触摸 SPI，触摸超时会把块请求和输入一起卡死。
改动
1. 新增独立 touch 服务
- 把 touch_himax、spi6_sc8280xp、tlmm_gpio_sc8280xp 从 usb 组件移出，单独编译成 touch 进程。
- touch 服务自己映射 SE6/GCC/TLMM MMIO，自己轮询触摸帧。
- 触摸驱动卡死、SPI 超时、Himax 初始化失败，都只影响 touch 进程。
- 先把触摸事件通过 one-way IPC 发到输入队列，可暂时复用 USB 服务的输入端点，避免大改 xserver。
2. usb 服务职责收窄为 xHCI + HID + block
- 主循环只处理 IPC 和 xHCI，不再调用 touch_poll()。
- usb_service_yield() 删除 touch 相关 defer 逻辑；所有块请求、输入请求及时处理。
- 保留 xHCI 传输超时和恢复（bulk_recover），确保一次块操作失败不会长时间占住 USB 主循环。
3. SPI 驱动修复
- 短期使用已经稳定的小块 FIFO 传输，每个块不超过 GENI FIFO 容量，避免 CPU 抢占时 FIFO 溢出。
- 所有等待循环都有短超时和错误状态检查；超时后能 abort/reinit，不再进入百万次空转。
- 后续再考虑 DMA 或中断驱动实现 5KB 单命令流式传输。
4. 输入聚合（可选后续）
- 如果以后键盘、触摸板、触摸屏来源更多，再增加统一的 input 服务，xserver 只 poll input 服务，不直接依赖 usb。
验收标准
- kill/卡住 touch 服务：USB 块设备、键盘、触摸板、VFS、桌面仍然正常。
- 触摸读取失败时 USB 服务 IPC 延迟保持毫秒级。
第三阶段：VFS / 块服务超时与失败隔离
要解决的问题：一次块操作不返回会锁死整个 VFS。
改动
1. 块请求有界超时
- usb 的 block 请求超时后必须返回错误，不能无限等待 xHCI 完成事件。
- 超时后执行 endpoint reset/recover，报错给 VFS。
2. VFS 不因单个失败请求永久阻塞
- fat32_sync/write/read 失败返回错误，由调用者处理。
- 日志写失败只丢日志；桌面启动文件读取失败要能重试/报错，而不是死机。
- 后续如果需要，给 mk_ipc_call 增加带超时版本或为 VFS 请求加 deadline。
3. /fat 启动依赖弱化
- Console、vfs、usb、wlan、dev、xserver、gpu 等小二进制可以继续 embedded 或放入 initramfs。
- desktop 和资源文件仍可在 SD 卡，但启动失败时应降级到 shell/提示界面，而不是整个系统无响应。
- BOOTLOG 日志绝对不能放在启动关键路径上。
验收标准
- 拔卡/块设备超时后，内核和已加载 UI 服务仍能运行并给出明确错误，而不是全局卡死。
第四阶段：SMP 锁与调度重构
要解决的问题：全局 BKL 被一个核长时间持有，阻塞所有其他 CPU 的 IRQ；未绑定任务全挤 CPU0。
改动
1. IRQ 路径不抢长 BKL
- irq_entry() 不应在进入时无条件 smp_lock()。
- timer IRQ 的 rearm、tick 计数、唤醒到期任务用短的调度锁或 per-CPU 数据处理。
- 避免一个 CPU 的 syscall 持 BKL 时让另一个 CPU 的 timer IRQ 自旋等锁。
2. 拆分全局锁
- 至少拆成：
- 调度/进程状态锁
- IPC 端点锁
- capability/shm 锁
- 或者在大块数据拷贝/ELF 加载期间释放 BKL，避免长 critical section。
- sys_spin_delay_us() 已改成忙等前释放 BKL，这个方向继续保留。
3. 多核任务布局
- 解除“未绑定任务只能跑 CPU0”的限制，允许任务在空闲核运行。
- 用 profile 做服务隔离，例如：
- CPU0：UI / xserver / desktop / gpu
- CPU1：shell / worker / 后台服务
- CPU2：wlan
- CPU3：usb / 块设备（前提是 IRQ/BKL 已不再互相阻塞）
- 修复 process_raise_event() 缺 IPI/wake hook、全局 g_switch_frame 等 SMP 隐患。
验收标准
- 在一个核跑长用户运算、另一个核执行 wlan 长延时、第三个核做 USB I/O 时，任意 CPU 的 timer IRQ 延迟保持微秒~毫秒级，不再出现十几毫秒级停顿。
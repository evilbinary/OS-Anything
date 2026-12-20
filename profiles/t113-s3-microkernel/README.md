# Allwinner T113-S3（MangoPi MQ-Dual）microSD 烧录与启动说明

本 profile 面向 **MangoPi MQ-Dual（Allwinner T113-S3，双核 Cortex-A7）**，使用
Allwinner SPL + U-Boot 从 microSD 卡启动，再加载支持双核 SMP 的 OS-Anything
ARMv7-A 微内核；同时支持通过 USB **FEL** 直接烧录整张 `sdcard.img`，无需拔插 SD 卡。

## 硬件事实

| 项目 | 值 |
|---|---|
| SoC | Allwinner T113-S3（sun8iw20p1 / R528），双核 Cortex-A7（ARMv7-A） |
| CPU | 2 × Cortex-A7 @ 1.008GHz，支持 SMP（CPU0 + CPU1 online） |
| 内存 | 128 MiB DDR3 |
| 存储 | microSD（SMHC0 @ `0x04020000`，4-bit，PF0..PF5，PIO FIFO） |
| 调试串口 | UART0 @ `0x02500000`，115200 8N1（PE2 TX / PE3 RX） |
| 中断控制器 | GIC-400：GICD `0x03021000`，GICC `0x03022000` |
| 定时器 | ARM generic timer 虚拟定时器 PPI 11（INTID 27，24 MHz） |
| 内核入口 | `0x41000000`（U-Boot `kernel_addr_r`，`go` 进入 Thumb 再切 ARM） |
| 启动固件 | `components/boot/boot-t113-s3/assets/u-boot-sunxi-with-spl.bin` |

## microSD 分区布局

`disk.img` 的固定 LBA 与 VFS 服务一致，`sdcard.img` 在 LBA 0 增加 DOS MBR，
并在 8 KiB 写入 Allwinner SPL+U-Boot：

| 偏移 / LBA | 大小 | 名称 | 内容 |
|---|---|---|---|
| 0（LBA 0） | 512 B | MBR | 分区表：p1 FAT32（bootable）@ LBA 16384，p2 ext2 @ 114688，p3 OAFS2 @ 2048 |
| 8 KiB（LBA 16） | ~547 KiB | uboot | 预编译 `u-boot-sunxi-with-spl.bin`（SPL + legacy uImage U-Boot） |
| 1 MiB（LBA 2048） | 7 MiB | oafs | OAFS2 可写快照区 |
| 8 MiB（LBA 16384） | 48 MiB | fat | FAT32（`/fat`，根目录含 `firmware.bin`、`boot.scr`） |
| 56 MiB（LBA 114688） | 32 MiB | ext2 | ext2（`/ext2`，含 `/bin` 与启动文件） |

FAT32 根目录的 `boot.scr` 为 legacy U-Boot script 镜像，内容：

```text
echo Loading OS-Anything firmware...
fatload mmc 0:1 0x41000000 firmware.bin
go 0x41000000
```

## 构建

```bash
osa build --system t113-s3-microkernel
# 产物：out/t113-s3-microkernel/0.1.0/metal/image/sdcard.img
# 校验：out/t113-s3-microkernel/0.1.0/metal/image/LOAD.txt
```

## 烧录

### 1. 不拔插 SD 卡：通过 Allwinner FEL 直接烧录

板子进入 FEL 模式（按住 FEL/BOOT 键上电，或拔掉可启动 SD 卡/短接 FEL 后复位，
USB 应出现 `1f3a:efe8`）后：

```bash
osa flash --system t113-s3-microkernel
```

`osa flash` 使用 platform 配置的 `flash.method: allwinner-fel` 后端：

1. 通过 BROM FEL USB 协议读取版本并确认 SoC ID 为 `0x1859`（R528/T113-S3）；
2. 按 T113 SRAM swap-buffer 规则上传 eGON SPL 并执行，初始化 DRAM 后返回 FEL；
3. 上传主 U-Boot（legacy uImage，入口 `0x42e00000`）；上传前在内存镜像里做两项
   运行时修补：把 U-Boot `printf` 入口改为直接返回（预编译 U-Boot 在 USB 枚举
   关键路径带同步串口调试打印，115200 串口阻塞会导致 EP0 取描述符超时），并把
   UMS 接口描述符的 `bInterfaceClass` 从 `0x08` 改为 `0xFF`（避免宿主 OS 自动
   绑定大容量存储驱动，由 libusb 直接接管）；
4. 把 uEnv（`#=uEnv` + `bootcmd=ums 0 mmc 0`、`preboot=`、`bootdelay=0`）写到
   `0x41900000`，修补 SPL 头的 `fel_script_address`/`fel_uEnv_length` 字段后执行
   U-Boot；U-Boot 导入 uEnv 并枚举 USB Mass Storage BOT 设备（`1f3a:1010`）；
5. 主机通过 SCSI `WRITE(10)` 写入整张 `sdcard.img` 到 LBA 0，通过 `READ(10)`
   回读校验平台配置的切片（`verify_ranges`: MBR/SPL/U-Boot、FAT32 元数据、
   ext2 超级块），发送 `START STOP UNIT` 结束 UMS。预编译 U-Boot 在该平台不支持
   `reset` 命令，且 eject 后可能仍停在 UMS 等待循环；烧录完成后请手动断电重启
   （或按硬件复位键）让板子从刚写入的 microSD 卡启动。

可选参数：`--method allwinner-fel`、`--timeout`、`--image`、`--loader`、
`--option KEY=VALUE`（如 `script_addr=0x41900000`、`soc_id=0x1859`、
`write_chunk_sectors=128`、`verify_full=true`、`ums_timeout=30`）、
`--no-verify`、`--no-reset`。

### 2. 直接写卡

macOS：

```bash
diskutil list
diskutil unmountDisk /dev/diskN
sudo dd if=out/t113-s3-microkernel/0.1.0/metal/image/sdcard.img \
        of=/dev/rdiskN bs=1m conv=fsync
```

Linux：

```bash
sudo dd if=out/t113-s3-microkernel/0.1.0/metal/image/sdcard.img \
        of=/dev/sdX bs=1m conv=fsync
```

## 串口与启动流程

UART0 接 USB-TTL（板子 PE2 TX 接 USB-TTL RX，板子 PE3 RX 接 USB-TTL TX，GND 共地，
115200 8N1），上电后应依次看到：

1. Allwinner BROM / SPL / U-Boot 日志；
2. `fatload` 读取 `firmware.bin` 并 `go 0x41000000`；
3. `OS-Anything 0.1.0` / `platform t113-s3` 启动横幅（`cpu Cortex-A7 x2 @ 1.008GHz`）；
4. 微内核打印 `ram=128 MiB cpus=2`，CPU1 依次输出
   `[oa] mk smp cpu1 enter`、`mmu ok`、`gic ok`、`cpu1 ready`、`cpu1 id 1`、
   `ipi ok`、`user cpu1`；
5. EL0 console/clock/init/vfs 服务在 CPU0，worker/shell 被固定到 CPU1；
6. `oa>` shell（`cpu` 应返回 `[shell] cpu: 1`）。

完整预期串口输出见构建产物中的 `LOAD.txt`（`verify.expect` 清单）。

## 已知边界与移植参考

- microkernel 已启用 T113 双核 SMP（Cortex-A7 CPU0/CPU1），并开启 D-cache/I-cache
  （`mmu-armv7a` 统一设置 `ACTLR.SMP`、`SCTLR.C/I=1`）。`mmu_enable()` 在打开
  cache 前按 CLIDR/CCSIDR 对全部 D-cache 做 clean+invalidate、用 `ICIALLUIS`/
  `BPIALLUIS` 失效 I-cache/分支预测；`TTBR0` 的页表遍历属性设为 Inner/Outer
  WBWA、Inner Shareable（`0x6a`，等价 Linux `TTB_FLAGS_SMP`），与 D-cache 和
  SMP 页表遍历保持一致。
- 平台钩子 `oa_smp_platform_start_cpu()` 按 R528 寄存器序列启动 CPU1：写 soft
  entry `0x070005c8`（`R_CPUCFG+0x1c8`），先清 reset `0x09010000` bit1 与
  `CTRL_REG0 0x09010010` bit1，再拉高 reset 释放 CPU1；`0x07000000` 与
  `0x09000000` 各 1 MiB 已加入内核 MMIO identity map。释放 CPU1 前 CPU0 会先做
  D-cache clean+invalidate，确保从核以 cache-off 启动时能读到已初始化的全局变量
  和页表。
- `smp-armv7a` 为 CPU1 设置 `ACTLR.SMP`、独立 16 KiB 栈、VBAR 与每核
  `TPIDRPRW` 异常 scratch、MMU、GIC CPU 接口、CNTV 虚拟定时器与 SGI 1 IPI，
  并提供递归 BKL；`exception-armv7a` 使用 `TPIDRPRW(c13,c0,4)` 保存 per-CPU
  异常临时现场，microkernel ARM32 IRQ 入口用 `cpu_id()` 区分 CPU1 调度路径。
- `aspace-armv7a` 已接入 8-bit ASID（`CONTEXTIDR`）和按 CPU mask 的定向 TLB
  shootdown：页表修改通过通用 `tlb_hook` 向曾运行该 ASID 的远端 CPU 发 SGI2
  （`OA_MK_IPI_TLB`），微内核复用与 ARM64 相同的 pending bitmap + `irq_entry`
  刷新流程，ARMv7 本地执行 `TLBIASID`；地址空间切换只更新 `TTBR0`/`CONTEXTIDR`
  并做屏障，不再全量刷新 TLB，销毁地址空间前先失效其 ASID 再回收 ASID。
- 负载代码加载时 `task-factory` 只对页表中实际已映射的页执行 D-cache clean，
  随后 `cpu_icache_invalidate()` 通过 inner-shareable `ICIALLUIS`/`BPIALLUIS`
  同步所有核，再由 `aspace_protect_code()` 标记只读可执行。
- 启动任务分配：`init`/`console`/`clock`/`vfs` 留在 CPU0，默认 `worker`/`shell`
  固定到 CPU1；从 shell `spawn` 的普通任务默认在 CPU0 运行，用于覆盖跨核调度、
  IPC 与任务退出。
- SMHC0 驱动为 PIO FIFO 模式、单扇区 CMD17/CMD24，通过
  `mk_map_device()` 在 EL0 映射 CCU 页进行 400 kHz 初始化与 24 MHz 传输时钟切换；
  含 T113/D1 必需的 `SAMP_DL.SW_EN` 与 HWRST 卡复位。
- 调试串口复用 `uart-dw-apb`（包含 DesignWare busy-detect 修复）；中断控制器复用
  `gic-v2`；定时器复用 `timer-arm-generic`（virtual timer，INTID 27）。
- T113 时钟/引脚/SD 驱动寄存器序列参考了本地 YiYiYa `duck` 的
  `platform/t113-s3/`、`modules/mmc/sunxi-sdhci.c` 与 xboot `mach-t113s3`。
- 预编译启动资产见 `components/boot/boot-t113-s3/assets/README.md`。
- 真机验证（MangoPi MQ-Dual + 2 GiB microSD）：
  - FEL 上传 SPL/U-Boot、uEnv 启动 `ums 0 mmc 0`，写入完整 96 MiB `sdcard.img`
    （196,608 扇区，约 7.8 MiB/s）并全盘回读校验通过；
  - 断电重启后 U-Boot 从 SD 卡识别 `boot.scr`，加载 `firmware.bin` 并
    `go 0x41000000`，成功进入 `OS-Anything 0.1.0` 横幅、EL0 各服务与 `oa>` shell；
  - 双核 SMP + cache 开启镜像真机串口确认：横幅 `cpu Cortex-A7 x2 @ 1.008GHz`、
    `ram=128 MiB cpus=2`，CPU1 依次输出 `cpu1 enter/mmu ok/gic ok`、`cpu1 ready`、
    `cpu1 id 1`、`ipi ok`、`user cpu1`；`oa>` 下 `cpu` 返回 `[shell] cpu: 1`，
    `ps` 显示 shell 运行在 CPU1 且内存统计正确（shell 544K、vfs 272K、clock 24K、
    console 16K）；`spawn hello`、`spawn leak`、`spawn rofs`、`spawn shm`
    在 CPU0 创建/执行/退出，跨核 IPC、共享内存、VFS 与 `exec /ext2/notelf` 错误
    路径均正常，证明 ASID TLB shootdown 与开启 cache 后的跨核路径稳定。

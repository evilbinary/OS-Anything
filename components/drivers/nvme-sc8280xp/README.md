# nvme-sc8280xp — SC8280XP PCIe2A NVMe 轮询块驱动

SC8280XP / MateBook E Go 的 EL0 `block.v1` 驱动，通过 PCIe2A 控制器访问
NVMe M.2 SSD；PCIe 部分复用 `pcie-sc8280xp`（`pcie.v1`）。

## 结构

- `src/nvme_sc8280xp.c`：管理 PCIe2A 控制器初始化、NVMe admin/IO 队列、
  轮询提交与完成、块读写和 `block.v1` 接口。
- PCIe2A 主机控制器及引脚由 `pcie-sc8280xp` 提供，GPIO 使用
  `gpio-sc8280xp` 的 `gpio.v1`。

## 移植问题

- **Create I/O CQ 的 admin opcode 写错**：曾误用 `0x04`（Delete I/O CQ），
  正确值为 `0x05`（Create I/O CQ），否则 IO 队列无法建立。
- **PMM 复用页脏 cache line 覆盖非缓存 DMA**：`mk_dma_alloc()` 返回 Normal
  Non-Cacheable 映射，但 PMM 复用的物理页可能在 cache 中残留旧所有者的脏行。
  `memset` 初始化 `ctrl`/`bounce` 队列后，旧 cache line 的后续写回会覆盖
  DMA 内存，表现为间歇性队列初始化失败或
  `[nvme] cmd op=6 ... status=6002`、`[nvme] identify controller failed`。
  修复为在 `memset` 前对 `ctrl` 与 `bounce` 调用 `mk_cache_flush()`，清除复用
  页残留脏行后再初始化并加屏障；其他使用 `mk_dma_alloc()` 的驱动也应遵循
  “先 clean，再初始化”。
- PCIe2A 依赖固件交接保持链路；驱动初始化时打印
  `pcie: PCIe2A firmware handoff kept link up`，随后完成 NVMe 控制器的
  identify/队列初始化。

## 验证

重启后首次启动即可完成 NVMe 初始化并上线块服务：

```text
[nvme] BAR0 01:00.0 1987:5021 phys=3c300000 size=4000
[nvme] queues available=983056
[nvme] ready model=... nsze=2000409264 bs=512 max_xfer=262144 mdts=6
[nvme] device0 capacity 2000409264 sectors
[nvme] block service online
```

手动 `spawn nvme` + `spawn nvme-test`：

```text
[nvme-test] ok dev=0 capacity=2000409264 read=0 sig=aa55 first=00000000
```

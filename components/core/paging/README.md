# paging

页面置换组件：在一个确定性模拟器里实现页面置换策略。

## 你要做什么

只改 `src/vm.c` 的 `map_page` / `paging_sim_access`：

- 命中时更新 `last_used` / `referenced`；
- 缺页时选一个帧换入；
- 尽量别把热页换出去。

当前是 **FIFO**：按帧号轮转，不管页最近有没有被访问。

## 怎么看结果

```bash
make
./build/paging --workload hot-cold --seed 1 --json
```

## 目标

| 测试 | 工作负载 | 预算 |
|---|---|---|
| correctness | sequential | 所有访问都有结果 |
| sequential | sequential | `fault_rate <= 0.40` |
| hot-cold | hot-cold | `fault_rate <= 0.30` |
| random | random | `fault_rate <= 0.10` |

FIFO 在 `hot-cold` 下会失败；LRU/Clock 能过。

## 构建

```bash
make            # mainstream: GNU Make + gcc
ya -b paging    # native: yymake
```

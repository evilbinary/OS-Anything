# sched

调度 seed：在一个确定性模拟器里实现调度策略。

## 你要做什么

只改 `src/sched.c`：

- `sched_pick_next(now, current)`：选下一个要跑的任务。
- `sched_on_tick(now, task_id)`：时间片/虚拟运行时间更新。
- `sched_on_spawn` / `sched_on_exit`：任务生命周期。

当前是**非抢占式 FIFO**：先到的长任务会堵住后面的短任务。
它能跑，但 `max_wait` 和 `p99` 会超标。

## 怎么看结果

```bash
make
./build/sched --workload bursty --seed 1 --json
```

输出：

```json
{
  "ok": true,
  "workload": "bursty",
  "seed": 1,
  "tasks": 8,
  "completed": 8,
  "makespan": 37,
  "throughput": 216.216,
  "avg_latency_ms": 31.0,
  "p99_latency_ms": 32.0,
  "max_wait_ms": 30.0,
  "fairness": 0.86
}
```

## 目标

| 测试 | 工作负载 | 预算 |
|---|---|---|
| correctness | two-tasks | 所有任务完成 |
| latency | two-tasks | `max_wait_ms <= 10` |
| fairness | bursty | `max_wait_ms <= 12`，`p99_latency_ms <= 40` |
| mixed | mixed | `max_wait_ms <= 20`，`throughput >= 120` |

## 提示

1. 先让短任务有机会跑，再回到长任务。
2. 时间片不要太小，否则上下文切换会拖低吞吐。
3. 用 `last_id` 做轮转，用 `on_tick` 累计 quantum。

## 构建

```bash
make            # mainstream: GNU Make + gcc
ya -b sched     # native: yymake
```

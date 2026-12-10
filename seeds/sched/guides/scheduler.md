# 调度：从 FIFO 到公平

## 1. 三个指标

- `max_wait_ms`：任务从到达到第一次/完成前的最大等待。用户感知最强。
- `p99_latency_ms`：99% 任务的最长完成时间。尾部延迟。
- `throughput`：每 1000 tick 完成多少任务。别为了公平把 CPU 空转。

## 2. FIFO 为什么不行

FIFO 不抢占：一个长任务跑完，后面的短任务只能等。
在 `bursty` 负载里，一个 30 tick 的长任务会让 7 个短任务全部等 26–30 tick。

## 3. 轮转（RR）

每个任务一个时间片 `quantum`：

```
pick_next:
  从 last_id + 1 开始，找第一个就绪任务
on_tick:
  slice++
  if slice == quantum:
     slice = 0
     last_id = current
```

- `quantum` 太小：切换多，吞吐降。
- `quantum` 太大：退化成 FIFO，等待高。
- 从 4 tick 开始试，再看指标调。

## 4. 优先级/虚拟时间（进阶）

给每个任务维护 `vruntime`：

```
vruntime += weight / (now - last_run)
pick_next: 选 vruntime 最小的
```

这就是 CFS 的简化版。它能让短任务自然优先，同时不饿死长任务。

## 5. 思考题

1. 为什么 `max_wait` 和 `throughput` 会互相拉扯？
2. 如果把 `quantum` 设成 1，`mixed` 的吞吐会怎样？为什么？
3. 如果任务有优先级，Jain 公平性还适用吗？该换什么指标？

# 页面置换：从 FIFO 到 LRU

## 1. 三个指标

- `hits` / `faults`：命中与缺页次数。
- `fault_rate`：缺页 / 总访问。越低越好。
- 工作集：一段时间内真正活跃的页集合。

## 2. FIFO 为什么会换掉热页

FIFO 只看“谁先进来”，不看“谁最近被用”。
如果热页很早就装入，然后来了一串冷页，FIFO 会按顺序把热页换出去。

在 `hot-cold` 负载里：

- 6 个热页反复访问；
- 每轮再访问 1 个冷页；
- 8 个帧。

LRU 会把 6 个热页留住；FIFO 会被冷页推着走，热页下次访问就缺页。

## 3. LRU

维护每页的 `last_used`：

```
命中：last_used = now
缺页：
  有空帧 → 用空帧
  否则   → 换掉 last_used 最小的帧
```

代价：每次访问都要更新/扫描。真实系统通常用近似 LRU。

## 4. Clock（近似 LRU）

每页一个 `referenced` 位：

```
扫描：
  referenced == 1 → 置 0，跳过
  referenced == 0 → 选它
```

命中时置 1。它比 LRU 便宜，效果接近。

## 5. 思考题

1. 为什么 `sequential` 在 32 页 / 8 帧下 fault_rate 是 1.0？
2. 如果把帧数从 8 改成 32，`sequential` 的 fault_rate 会变成多少？
3. `hot-cold` 里冷页只访问一次；LRU 为什么仍然比 FIFO 好？

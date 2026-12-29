# snd-sc8280xp — SC8280XP ADSP / AudioReach / SoundWire 音频驱动

Huawei MateBook E Go（`gaokun3` / SC8280XP）的 EL0 `audio.v1` 驱动，完成 ADSP
PAS 1 固件启动、GLINK/AudioReach 48 kHz 立体声 S16_LE 播放图、LPASS SoundWire
与 WSA8835-v2 功放控制，以及 APPS SMMU PCM DMA。

## 结构

- `src/snd_adsp.c`：ADSP PAS 认证/加载、GLINK、AudioReach SPF 图与播放控制。
- `src/snd_graph.c`：PCM DMA 获取、音频图配置与提交。
- 测试应用 `sound-test`，真机验证 WSA8835 双扬使能状态
  `ctrl=1 state=d err=0`。

## 移植问题与修复

- **PAS metadata 被脏 cache line 覆盖**：metadata 经非缓存 DMA 映射写入前
  先 `mk_cache_flush()`，清除 PMM 复用物理页残留的脏 cache line，避免写回
  覆盖 metadata；修复后 SCM PAS 1/2/5 认证成功。
- **AudioReach SPF 查询**：查询 token 从 0 开始，250 ms 重试并消费首个
  `GPR_BASIC_RSP_RESULT` 错误；播放阶段 `audio_poll()` 继续泵 GLINK 接收。
- **SoundWire v1.6 DP `HCTRL` 只写**：读回恒为 0，跳过读回校验；重复运行时
  先把 slave port bank 与 master 同步，再切到下一 bank。
- **进程退出残留音频 SMMU 状态**：按音频 SID 回收残留的 SMMU SMR/S2CR 与旧
  context bank；ADSP 已在运行时先用 SCM PAS shutdown（`0x206`）再重新认证
  加载。

## 验证

真机 `sound-test` 单次与同一次启动内连续重复运行均通过：

```text
[sound-test] ok ready=1 failed=0 stage=3/active sent=24 submitted=24 completed=24 queued=0 polls=343 error=0
```

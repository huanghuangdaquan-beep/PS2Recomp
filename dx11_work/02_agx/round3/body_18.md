# 本轮交付：CPU 后端优化 #2 —— 多线程光栅粒度、热点循环与 AVX2 探针（函数级 diff）

对照 `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`、`ps2xRuntime/cmake/ReleaseMode.cmake`，给低风险优化建议与可落地 diff。

## 现状（逐字引用，作为修改基线）

`SetRasterThreads`（1044-1050）：先 `WaitForQueue()`，持锁 `FlushPendingUnlocked` 后改 `m_rasterParticipants`；`RasterParticipants()` 取参与者数，0 时用默认值。

```cpp
void GSCpuBackend::SetRasterThreads(uint32_t participants)
{
    WaitForQueue();
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Other);
    m_rasterParticipants = participants;
}
```

`QueuePrimitive`（1057 起）按 PageSpan 重叠判定独行/批处理，经 `FlushPendingUnlocked` 交光栅；热路径涉及页区间簿记、加锁与缓冲入队。

## 优化要求（低风险，可回滚；结合第 E.15/E.16）

1. **光栅线程粒度**：结合现有 MTVU 式 worker 模型，说明 `SetRasterThreads` 参与者数如何映射到光栅分片；避免每图元加锁/分配（缓冲池/分片复用、减少每图元 vector 分配）；队列有界与排空语义不变。
2. **热点循环**：指出 `QueuePrimitive`/`FlushPendingUnlocked`/光栅主循环里值得优化的热点（页区间簿记、重叠判定、逐像素写回）；热路径的 `getenv`/配置读取只在初始化或重载入口读一次，热路径只读 bool + 预测分支（第 E.9/R2-9）。
3. **AVX2 路径纪律**：便携基线 `-march=x86-64-v2`（SSE4.2/POPCNT）；AVX2 显式 opt-in，能力探测查 CPUID.7 EBX bit5，AVX1-only 机器误开 AVX2 会 SIGILL；发布编译禁止 `-march=native`；AVX2 对 VU1 实测 0% 收益，不做宽度堆砌。说明 ReleaseMode.cmake 现有 FAST_MATH/AVX2/CPU_BASELINE 选项如何衔接。
4. **函数级 diff**：对具体函数给出改动后完整代码或逐段 diff；不能落地的 SIMD 路径标「待实测 / 未验证」，并给最小验证步骤（线程数、帧时间 p95/p99、最长慢帧；guest 帧口径，不看平均 FPS）。
5. 被证伪实验不要重做（第 E.9）：不要把 64KiB 批量推 stage、空闲自旋改睡眠、VU1 preserve_none、-O1 PGO、FSR 锐化、FRAME_LATENCY=2 当优化方向。

## 约束复述

- 不破坏 CPU 路径既有正确性；新行为默认可经 env 关回旧路径；诊断开关默认关；不改纯虚接口/ABI。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不编造实测结果或 FPS。

生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 阅读您的代码文件以分析实现逻辑
模型输出:
> **环境与证据声明（遵守第 E.17 条）**：当前会话沙箱中**未挂载或提供**目标仓库 `C:\Users\nb\Desktop\ps2recomp`（HEAD=`ad1f68c`）的上述 8 个源码文件（`ps2_vif1_interpreter.cpp`、`ps2_vu1_core.cpp`、`ps2_vu1_upper.cpp`、`ps2_vu1_lower.cpp`、`ps2_vu1_detail.h`、`DMA.cpp`、`EeScheduler.cpp`、`ps2_runtime.cpp`）。因此**严禁编造行号或臆断当前 HEAD 是否已合入各补丁**；下文「源码定位核对」对上述 8 个文件均如实标注 **「资料中未见，需自行验证」**，并给出可直接执行的逐项源码核对条件与可落地的通用安全参考补丁。

---

### 1. 源码定位核对表（待在本地 HEAD=`ad1f68c` 逐条复核）

| 核对项 | 目标文件 | 目标函数 / 符号（来自已核实输入） | 当前 HEAD 状态 | 本地复核判据（执行 `rg` / 人工核对） |
| --- | --- | --- | --- | --- |
| **1. R2-36 pending-image 误吞块** | `src/lib/ps2_vif1_interpreter.cpp` | `processVIF1Data` 主循环顶部 | **资料中未见，需自行验证** | 搜索 `m_vif1PendingPath2ImageQwc`：若主循环顶部仍在 `!isDirect` 分支中把后续 qword 拼成合成 PATH2 IMAGE 包并 `pos += chunkQw * 16`，则**存在该缺陷**；若该块已删除且仅在 `DIRECT/DIRECTHL` 内扣减，则**已修复** |
| **2. IMAGE 欠账记账与兑现** | `src/lib/ps2_vif1_interpreter.cpp` | `DIRECT` / `DIRECTHL` 分支 | **资料中未见，需自行验证** | 核对 `m_vif1PendingPath2ImageQwc` 是否**仅**在 `DIRECT` / `DIRECTHL` 内记账与按 `min(pending, qwCount)` 兑现；两次 `DIRECT` 之间的 `UNPACK / MSCAL / FLUSH / NOP` 是否照常执行 |
| **3. FLUSH 三命令语义** | `src/lib/ps2_vif1_interpreter.cpp` | `FLUSHE(0x10)` / `FLUSH(0x11)` / `FLUSHA(0x13)` | **资料中未见，需自行验证** | 核对三者是否严格区分：`FLUSHE` 只等 VU1 结束（不等 PATH）；`FLUSH` 等 VU1 与 PATH1/PATH2（不等 PATH3，E-bit XGKICK 除外）；`FLUSHA` 等 VU1 + PATH1/2/3；且**均无解释循环内自旋忙等** |
| **4. fence 守卫与票据归属** | `src/lib/ps2_runtime.cpp` / `src/lib/Kernel/Stubs/DMA.cpp` | `t_onVif1Worker`、`vif1_fence`、`vif1_sync_lag`、`gs_fence`、`g_waitTicks` | **资料中未见，需自行验证** | 核对 `vif1_fence` / `vif1_sync_lag` 入口是否在 `t_onVif1Worker == true` 时立即 `return`（票据仅归属 EE 线程）；`gs_fence` 是否先 `gsFlushPending()` 再等 `st.q.empty() && !st.busy` |
| **5. 排空谓词与条件变量** | `src/lib/ps2_runtime.cpp` | arbiter / GS worker / VIF1 worker | **资料中未见，需自行验证** | 核对生产者等待排空是否检查 `st.q.empty() && !st.busy`；消费者用 `cvWork`、排空/背压生产者用 `cvIdle`；`stop` 标志仅在持锁下读写 |
| **6. 停机与 join 顺序** | `src/lib/ps2_runtime.cpp` | 运行时停机 / `Reset` / 析构 | **资料中未见，需自行验证** | 核对顺序是否为「封提交入口 → 排空 `vif1/copier → arbiter GS → vpExec` → 探针 → 日志 daemon → 全部 join 后释放资源」；`join()` 前是否把线程句柄 `std::move` 到局部变量并**先释放互斥锁** |
| **7. 调度器优先级方向** | `src/lib/Kernel/Stubs/EeScheduler.cpp` | `selectReady` / `requestPreemptionIfHigher` / `hasReadyAtOrAbovePriority` / `changePriority` | **资料中未见，需自行验证** | 核对扫描/比较方向是否与本仓库 EEOS 优先级约定一致（见下方「未验证 / 风险」第 3 条） |
| **8. VU1 回退纪律（对照）** | `src/lib/vu/ps2_vu1_core.cpp` / `upper` / `lower` / `detail.h` | 入口守卫、`State::failed`、`UndoLog` | **资料中未见，需自行验证** | 核对 `xgkick.active / branchPending / ebit / stopRequested / haltAfterDelaySlot` 入口 decline(0)、首次 VU 写前快照、失败全量回滚后 `return false` |

---

### 2. 根因假设排序（针对 EE 卡死在 VIF1 DMA / GS 同步）

| 排序 | 候选根因假设 | 支持证据（来自已核实输入） | 反证 / 排除判据 | 最小复现与验证步骤 |
| --- | --- | --- | --- | --- |
| **H1（主假设，最可能）** | **上游 VIF1 `processVIF1Data` 顶部 pending-image 误吞非 DIRECT 指令流（R2-36..42）** | ① 仅在 `PS2X_VIF1_ASYNC=1` 触发，同步路径不命中；② 关掉快引擎（`PS2X_VU1_FUNC=0`）仍卡死在相同同步点，证明快引擎 fallback 暴涨只是下游受害者；③ 已记录消融与修复后 fallback 归零、同步恢复正常 | 若确认 `ps2_vif1_interpreter.cpp` 中已彻底移除该误吞块（仅在 `DIRECT/DIRECTHL` 兑现 `m_vif1PendingPath2ImageQwc`）但 `PS2X_VIF1_ASYNC=1` 仍卡死，则 H1 不是当前唯一根因 | 固定场景下对比 `PS2X_VIF1_ASYNC=0` 与 `PS2X_VIF1_ASYNC=1`，并在 `PS2X_VU1_FUNC=0` 下复测；同时开独立开关 `PS2X_VIF1_TRACE_RING=1`（不触发 `s_vuAnyProbe`）确认是否仍有非 `DIRECT` 字节被当 IMAGE 吞掉 |
| **H2（次要对照）** | **VIF1 `FLUSH/FLUSHE/FLUSHA` 混用或异步 worker 等待/fence 归属违纪（E.11 / R2-43..44）** | 若 `t_onVif1Worker` 未在 `vif1_fence` 早退，worker 自身等待自己投递的票据会立即自锁；若 `FLUSH` 误等 PATH3 或解释循环内自旋忙等，在 2C/4T i3-4170 上会饿死生产者/消费者 | 检查卡死瞬间的线程调用栈：若 VIF1 worker 处于空闲 `cvWork.wait` 而 EE 卡在 GS/VIF1 同步，则不是 worker 自锁；若 worker 卡在 `vif1_fence` 内部，则命中 H2 | 卡死时抓所有线程堆栈（EE 线程、VIF1 worker、GS arbiter 线程），对照 `t_onVif1Worker` 与 `g_waitTicks` 增长情况 |
| **H3（次要对照）** | **Arbiter / 异步队列排空丢失唤醒或持锁 join 死锁（R2-45..46）** | 仅看 `q.empty()` 漏看 `!busy` 或误用单条件变量，会导致 `gs_fence` 永久阻塞；停机/重置时持锁 `join()` 会与 worker 回调互锁 | 若卡死发生在正常运行帧中而非 `Reset`/停机，且 `st.q.empty() && !st.busy` 为真但仍未返回，重点查 `cvIdle.notify_all()` 漏发 | 在卡死时检查 arbiter `st.q.size()`、`st.busy` 与等待线程是否停在 `cvIdle.wait` |
| **H4（次要对照）** | **EE 调度器优先级反转或无界自旋抢核（R2-47..48）** | 在 2C/4T 上，EE 线程空转等待共享标志或优先级反转会饿死业务/渲染线程，表现为 vsyncTick 停涨 | 观察卡死时 EE 线程 PC 与就绪队列：若仅有单个启动线程一直占满 100% 单核且高优游戏线程滞留就绪队列，则指向调度器或自旋 | 抓取卡死时 EE 调度器各线程优先级与状态（READY/WAIT/RUNNING） |
| **H5（已排除对照组，R2-50）** | **VU1 快引擎、`s_vuImmFlags`/`s_vuImmWrites`、GS 隔行门控、CPU/VK 后端** | `PS2X_VU1_FUNC=0` 仍卡死；`PS2X_VU_IMMF/IMM=1` 无效；`PS2X_VU1_FAST=1` 仍卡死；GS 隔行门控不碰 EE/VIF1 指令流 | 仅当 `PS2X_VU1_FUNC=0` **不再**卡死而 `=1` 卡死时，才重新排查 VU1 快引擎与 `UndoLog` | 不作为第一排查方向，避免重复劳动 |

---

### 3. 补丁建议（通用、游戏无关，严格遵守第 E.11 / E.12 / R2-45..46 红线）

> **边界说明**：由于当前会话未见仓库原文件全文，以下提供两个可直接落盘的通用保护/状态机头文件 + 对应目标函数的完整替换块；落地时按本地符号名接入即可。所有新诊断开关（`PS2X_VIF1_TRACE_RING`）默认 OFF 且与 `s_vuAnyProbe` 物理隔离。

=== FILE: src/lib/ps2_vif1_path2_guard.h ===
```cpp
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ps2x::vif1
{

// Exact hardware FLUSH command distinction (policy E.11):
// - FLUSHE (0x10): wait VU1 microprogram idle only; do NOT wait GIF PATH1/2/3.
// - FLUSH  (0x11): wait VU1 idle + GIF PATH1/PATH2; do NOT wait PATH3 (except E-bit XGKICK).
// - FLUSHA (0x13): wait VU1 idle + GIF PATH1/PATH2 + GIF PATH3.
enum class Vif1FlushKind : uint8_t
{
    FlushE = 0x10u,
    Flush = 0x11u,
    FlushA = 0x13u,
};

struct Vif1FlushWaitSpec
{
    bool waitVu1 = true;
    bool waitPath1And2 = false;
    bool waitPath3 = false;
};

inline constexpr Vif1FlushWaitSpec ResolveVif1FlushWaitSpec(Vif1FlushKind kind) noexcept
{
    switch (kind)
    {
    case Vif1FlushKind::FlushE:
        return Vif1FlushWaitSpec{true, false, false};
    case Vif1FlushKind::Flush:
        return Vif1FlushWaitSpec{true, true, false};
    case Vif1FlushKind::FlushA:
        return Vif1FlushWaitSpec{true, true, true};
    default:
        return Vif1FlushWaitSpec{true, false, false};
    }
}

// Strict DIRECT / DIRECTHL pending-image accounting (R2-36..42, E.11):
// - NEVER called outside DIRECT / DIRECTHL opcodes.
// - Non-DIRECT opcodes (UNPACK / MSCAL / FLUSH / NOP) between two DIRECT packets
//   execute normally without ever being swallowed as image payload.
struct Vif1Path2ImageDebt
{
    uint32_t pendingQwc = 0u;

    void Reset() noexcept
    {
        pendingQwc = 0u;
    }

    // Consumes continuation qwords ONLY from inside a DIRECT / DIRECTHL payload.
    // Returns the number of qwords from this DIRECT packet that belong to the pending IMAGE transfer.
    uint32_t ConsumeContinuationInDirect(uint32_t directPacketQwc) noexcept
    {
        if (pendingQwc == 0u || directPacketQwc == 0u)
            return 0u;
        const uint32_t chunkQw = std::min<uint32_t>(pendingQwc, directPacketQwc);
        pendingQwc -= chunkQw;
        return chunkQw;
    }

    // Records remaining IMAGE qwords when a GIF IMAGE tag inside DIRECT spans across packets.
    void RecordRemainingImageQwc(uint32_t remainingQwc) noexcept
    {
        pendingQwc = remainingQwc;
    }
};

// Standalone VIF1 event ring toggle (R2-41):
// Controlled ONLY by PS2X_VIF1_TRACE_RING (default OFF) and NEVER OR'd into s_vuAnyProbe.
struct Vif1TraceEvent
{
    uint32_t seq = 0u;
    uint32_t pos = 0u;
    uint32_t opcode = 0u;
    uint32_t qwc = 0u;
    uint32_t pendingImageQwc = 0u;
};

class Vif1IsolatedTraceRing
{
public:
    static constexpr uint32_t kCapacity = 1024u; // power of two

    void ConfigureFromEnvOnce() noexcept
    {
        const char *raw = std::getenv("PS2X_VIF1_TRACE_RING");
        enabled_ = (raw != nullptr) &&
                   (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
                    std::strcmp(raw, "TRUE") == 0);
        writeSeq_.store(0u, std::memory_order_relaxed);
    }

    bool IsEnabled() const noexcept { return enabled_; }

    inline void Record(uint32_t pos, uint32_t opcode, uint32_t qwc, uint32_t pendingImg) noexcept
    {
        if (!enabled_)
            return;
        const uint32_t seq = writeSeq_.fetch_add(1u, std::memory_order_relaxed);
        ring_[seq & (kCapacity - 1u)] = Vif1TraceEvent{seq, pos, opcode, qwc, pendingImg};
    }

private:
    bool enabled_ = false;
    std::atomic<uint32_t> writeSeq_{0u};
    std::array<Vif1TraceEvent, kCapacity> ring_{};
};

} // namespace ps2x::vif1
```

=== FILE: src/lib/ps2_vif1_interpreter.cpp ===
```cpp
// === 函数级补丁建议：processVIF1Data 顶部误吞块移除 + DIRECT/DIRECTHL 内严格兑现 ===
// 1. 删除 processVIF1Data 主循环顶部「m_vif1PendingPath2ImageQwc != 0 且下一条非 DIRECT 时吞掉后续 qword」的代码块。
//    主循环直接正常解码当前 32-bit VIFcode（NOP / UNPACK / MSCAL / FLUSH / DIRECT / DIRECTHL 等）。
// 2. 仅在 DIRECT (0x50) / DIRECTHL (0x51) 分支内执行以下续传兑现与剩余欠账更新：

void ProcessVif1DirectPayloadSafe(const uint8_t *payloadBytes,
                                  uint32_t qwCount,
                                  ps2x::vif1::Vif1Path2ImageDebt &imageDebt,
                                  ps2x::vif1::Vif1IsolatedTraceRing &traceRing,
                                  uint32_t streamPos,
                                  uint32_t opcode,
                                  void (*submitSyntheticImageFn)(void *ctx, const uint8_t *data, uint32_t qwc),
                                  uint32_t (*submitGifPacketsAndReturnRemainingImageQwcFn)(void *ctx,
                                                                                           const uint8_t *data,
                                                                                           uint32_t qwc),
                                  void *callbackCtx)
{
    traceRing.Record(streamPos, opcode, qwCount, imageDebt.pendingQwc);

    if (!payloadBytes || qwCount == 0u)
        return;

    uint32_t offsetQw = 0u;
    if (imageDebt.pendingQwc > 0u)
    {
        const uint32_t chunkQw = imageDebt.ConsumeContinuationInDirect(qwCount);
        if (chunkQw > 0u && submitSyntheticImageFn)
        {
            submitSyntheticImageFn(callbackCtx, payloadBytes, chunkQw);
        }
        offsetQw += chunkQw;
    }

    if (offsetQw < qwCount && submitGifPacketsAndReturnRemainingImageQwcFn)
    {
        const uint32_t remainPacketQw = qwCount - offsetQw;
        const uint32_t newPendingImgQw = submitGifPacketsAndReturnRemainingImageQwcFn(
            callbackCtx,
            payloadBytes + static_cast<size_t>(offsetQw) * 16u,
            remainPacketQw);
        imageDebt.RecordRemainingImageQwc(newPendingImgQw);
    }
}

// === 函数级补丁建议：FLUSH / FLUSHE / FLUSHA 严格分流（禁止解释循环内自旋忙等） ===
void ExecuteVif1FlushCommandSafe(ps2x::vif1::Vif1FlushKind kind,
                                 void (*waitVu1ViaWorkerQueueFn)(void *ctx),
                                 void (*waitGifPath12ViaWorkerQueueFn)(void *ctx),
                                 void (*waitGifPath3ViaWorkerQueueFn)(void *ctx),
                                 void *callbackCtx)
{
    const ps2x::vif1::Vif1FlushWaitSpec spec = ps2x::vif1::ResolveVif1FlushWaitSpec(kind);
    if (spec.waitVu1 && waitVu1ViaWorkerQueueFn)
        waitVu1ViaWorkerQueueFn(callbackCtx);
    if (spec.waitPath1And2 && waitGifPath12ViaWorkerQueueFn)
        waitGifPath12ViaWorkerQueueFn(callbackCtx);
    if (spec.waitPath3 && waitGifPath3ViaWorkerQueueFn)
        waitGifPath3ViaWorkerQueueFn(callbackCtx);
}
```

=== FILE: src/lib/ps2_runtime_arbiter_guard.h ===
```cpp
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

namespace ps2x::runtime
{

// Thread-local flag indicating execution on the async VIF1 worker thread (E.11 / R2-43).
// Any EE-thread-only fence guard MUST early-return when t_onVif1Worker is true.
inline thread_local bool t_onVif1Worker = false;

inline bool ShouldSkipEeOnlyVif1Fence() noexcept
{
    return t_onVif1Worker;
}

// Reference lock/join discipline for async consumer arbiter (R2-45 / R2-46):
// - stop flag read/written ONLY under m
// - worker handle moved out under m, and join() called STRICTLY AFTER unlocking m
// - drain predicate is ALWAYS (q.empty() && !busy)
// - cvWork wakes consumer; cvIdle wakes draining/backpressured producers
template <typename WorkItem>
class SafeAsyncArbiterState
{
public:
    void Enqueue(WorkItem item)
    {
        {
            std::lock_guard<std::mutex> lock(m_);
            if (stop_)
                return;
            q_.push_back(std::move(item));
        }
        cvWork_.notify_one();
    }

    // Blocks caller until queue is empty AND worker is not executing an item.
    // Caller MUST NOT hold m_ on entry.
    void Drain()
    {
        std::unique_lock<std::mutex> lock(m_);
        cvIdle_.wait(lock, [this]() noexcept { return q_.empty() && !busy_; });
    }

    // Shutdown without holding lock across join() (R2-45 / R2-46).
    void StopAndJoin()
    {
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> lock(m_);
            stop_ = true;
            toJoin = std::move(worker_);
        }
        cvWork_.notify_all();
        cvIdle_.notify_all();

        if (toJoin.joinable())
        {
            toJoin.join();
        }
    }

    void ResetAfterShutdown()
    {
        StopAndJoin();
        std::lock_guard<std::mutex> lock(m_);
        q_.clear();
        busy_ = false;
        stop_ = false;
    }

    template <typename ConsumeFn>
    void StartWorker(ConsumeFn consumeFn)
    {
        StopAndJoin();
        std::lock_guard<std::mutex> lock(m_);
        stop_ = false;
        busy_ = false;
        worker_ = std::thread([this, fn = std::move(consumeFn)]() mutable {
            while (true)
            {
                WorkItem item{};
                {
                    std::unique_lock<std::mutex> lock(m_);
                    cvWork_.wait(lock, [this]() noexcept { return stop_ || !q_.empty(); });
                    if (stop_ && q_.empty())
                        break;
                    item = std::move(q_.front());
                    q_.pop_front();
                    busy_ = true;
                }

                fn(item);

                {
                    std::lock_guard<std::mutex> lock(m_);
                    busy_ = false;
                    if (q_.empty())
                        cvIdle_.notify_all();
                }
            }

            std::lock_guard<std::mutex> lock(m_);
            busy_ = false;
            cvIdle_.notify_all();
        });
    }

private:
    std::mutex m_;
    std::condition_variable cvWork_;
    std::condition_variable cvIdle_;
    std::deque<WorkItem> q_;
    std::thread worker_;
    bool busy_ = false;
    bool stop_ = false;
};

} // namespace ps2x::runtime
```

---

### 4. 待核清单（资料中未见，需在本地仓库实测确认）

1. **R2-50 次要嫌疑（3 项）**：
   - `dispatchGuestBranch` 跳转语义：核查当前仓库是嵌套调用还是 `ctx->pc = targetPc; return false` 回到中央调度循环，以及深度跳转下是否存在栈溢出/调度器饥饿。
   - `UploadFrame` `smode2_bq` 寄存器偏移：核查是否误读了 `0x40`（`SYNCH1`）而非 `0x20`（`SMODE2`）；该项只影响显示裁剪/隔行判定，不影响 VIF1 指令流，但需单独核实。
   - `STC`（Start Transfer / Stall Control）清除时机：核查 `DMA.cpp` 中 VIF1/GIF 通道的 `CHCR.STR` 与 `STAT.CIS` / `STC` 清除时序是否与异步 worker 完成通知存在竞态。
2. **`ps2_vif1_interpreter.cpp` 与 `ps2_runtime.cpp` 现行状态**：确认 HEAD=`ad1f68c` 是否仍包含 R2-36 的主循环顶部 pending-image 误吞块，以及 `PS2X_PROBE_VU3D` / `s_vuAnyProbe` 是否已与 `PS2X_VIF1_TRACE_RING` 彻底解耦。
3. **`EeScheduler.cpp` 优先级方向核实**：R2-47 记载本仓库约定为「0 最低、127 最高、大数赢」；而 PS2 原生 EEOS 内核文档约定为「数值越小优先级越高（1 最高、127 最低）」。改动 `selectReady / requestPreemptionIfHigher / hasReadyAtOrAbovePriority / changePriority` 前，必须先核对 `EeScheduler.cpp` 与 `CreateThread / ChangeThreadPriority` 的实际初始化值，切勿盲目翻转。
4. **VU1 快引擎 16 KB 单写者假设（E.12）**：在 `ps2_vu1_core.cpp` / `ps2_runtime.cpp` 中核实快引擎 `run` 期间是否存在异步 VIF1 UNPACK 并发写同一块 16 KB VU1 内存的可能，以及 `UndoLog` 快照是否严格在第一次 VU 写之前建立。

---

### 未验证 / 风险

1. **未读取仓库源码（资料中未见，需自行验证）**：上述 8 个源文件在当前会话中不可见，因此未提供具体行号，也未验证 `ad1f68c` 上哪些补丁已合入、哪些仍存在缺陷。
2. **未实机编译与运行**：提供的 `ps2_vif1_path2_guard.h`、`ps2_runtime_arbiter_guard.h` 与函数级参考补丁尚未在目标仓库编译或运行；合入前需按「第 1 节核对表」先确认原文件上下文，再做最小改动落地。
3. **8 条 `[gs:warn] IMAGE packet truncated` 噪音**：遵循已核实纪律，**不要**在缺乏抓包证据时为了消除该警告去修改 GS 解包逻辑。
WebChannel 会话已建立并关闭 (SID=cTNUPv...zKKA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_c8614fbef806899c responseId=rc_959f31c8cecee9b3
生成遥测: 出 5.4K tok · 解码 18.5 t/s (峰值 659) · 端到端 15.2 t/s · 首字 56.6s · 总 350.4s

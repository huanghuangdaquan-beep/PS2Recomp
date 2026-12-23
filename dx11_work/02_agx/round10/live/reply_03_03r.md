生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 整理接续内容以恢复中断的回应结构
模型输出:
### 续接结论：第 3 点 D9（DX11 present helper 一期集成）裁决

3. **D9（DX11 `gs_dx11_present_helper` 一期集成）**：当前 HEAD DX11 后端的 `Present(const GSPresentationRequest &request)` 仍为 **CPU-delegate 路径**，且**尚无 GPU 侧线性 RGBA 帧源**、`GSDx11Backend` 尚未持有 `presentHelper_`、`GSDx11Config` 亦无 `usePresentHelper` 配置位。本阶段在 `GSDx11Config` 新增默认 0 开关 `usePresentHelper`（env `PS2X_DX11_PRESENT_HELPER`），在 `GSDx11Backend` 挂载 `presentHelper_` 与 `vramWriteEpoch_`：开关为 0 时直接返回原 CPU-delegate 路径，零额外拷贝与行为漂移；开关为 1 时一期仅对 CPU-delegate 产出的线性 RGBA8888 帧执行能力封装与自检（SSE2 全不透明探测、epoch+signature 缓存复用、宽度收缩/尾行清零校验），不改变默认呈现像素，待后续 GPU 线性帧源就绪后再无缝切换零拷贝直传。

### ① S2：最小 recompiled-function 分派/查表层

#### 接口边界说明
- **接入的 HEAD 真实链路**：`PS2Runtime::lookupFunction` / `hasFunction` / `replaceFunction` / `notifyEeCodeModified`、`PS2Runtime::dispatchGuestBranch`、`EeScheduler::run`（经 `PS2Runtime::resolveSchedulerFunction`）与 `EeScheduler::markSmcDirty` / `CommitReadyPromotionsOnMainThread`。
- **明确边界**：HEAD `EeScheduler` 为协作式线程调度器，不存在 `runSlice` / `runSliceBaseline`；本补丁不臆造切片基础设施。查询顺序严格为：`RecompFeedbackEngine::LookupPromoted`（promoted artifact）→ `EeFastDispatchTable`（S2 直映 4096 槽）→ `g_ps2RecompiledFunctionTable`（现有稠密表）。

=== FILE: ps2xRuntime/include/runtime/ee_fast_dispatch_table.h ===
```h
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace ps2x::ee
{

// S2 最小 EE 重编译函数直映分派表：
// - 4096 槽直映（~96KB，落在 Haswell L2/L3 与 12GB UMA 预算内，零堆分配）
// - 键为 4 字节对齐 EE PC：(guestPc >> 2) & kSlotMask
// - 全表失效采用 O(1) 单调代数递增；单槽失效用于 replaceFunction 精准剔除
class EeFastDispatchTable
{
public:
    static constexpr std::size_t kSlotCount = 4096u;
    static constexpr uint32_t kSlotMask = static_cast<uint32_t>(kSlotCount - 1u);

    struct Entry
    {
        uint32_t guestPc = 0u;
        uint32_t generation = 0u;
        void *fn = nullptr;
        uint8_t isPromoted = 0u;
        uint8_t reserved[7]{};
    };

    struct Stats
    {
        uint64_t lookups = 0ull;
        uint64_t hits = 0ull;
        uint64_t promotedHits = 0ull;
        uint64_t misses = 0ull;
        uint64_t inserts = 0ull;
        uint64_t singleInvalidations = 0ull;
        uint64_t fullInvalidations = 0ull;
    };

    EeFastDispatchTable() noexcept = default;

    // 显式开关状态（由 PS2Runtime 按 fastDispatch && !eeKillSwitch 同步，便于 headless 单测）
    void setEnabled(bool enabled) noexcept;
    [[nodiscard]] bool isEnabled() const noexcept;

    // 原始指针查表/插入/失效核心接口
    [[nodiscard]] void *lookupRaw(uint32_t guestPc, bool *outIsPromoted = nullptr) noexcept;
    [[nodiscard]] bool contains(uint32_t guestPc) const noexcept;
    void insertRaw(uint32_t guestPc, void *fn, bool isPromoted = false) noexcept;
    void invalidate(uint32_t guestPc) noexcept;
    void invalidateAll() noexcept;

    // 类型安全便捷包装（供 PS2Runtime::RecompiledFunction 与单测函数指针调用）
    template <typename FnPtr>
    [[nodiscard]] FnPtr lookup(uint32_t guestPc, bool *outIsPromoted = nullptr) noexcept
    {
        return reinterpret_cast<FnPtr>(lookupRaw(guestPc, outIsPromoted));
    }

    template <typename FnPtr>
    void insert(uint32_t guestPc, FnPtr fn, bool isPromoted = false) noexcept
    {
        insertRaw(guestPc, reinterpret_cast<void *>(fn), isPromoted);
    }

    [[nodiscard]] uint32_t generation() const noexcept { return m_generation; }
    [[nodiscard]] const Stats &stats() const noexcept { return m_stats; }
    void resetStats() noexcept { m_stats = Stats{}; }

private:
    std::array<Entry, kSlotCount> m_slots{};
    uint32_t m_generation = 1u;
    std::atomic<bool> m_enabled{false};
    Stats m_stats{};
};

} // namespace ps2x::ee
```

=== FILE: ps2xRuntime/src/lib/ee_fast_dispatch_table.cpp ===
```cpp
#include "runtime/ee_fast_dispatch_table.h"

namespace ps2x::ee
{

void EeFastDispatchTable::setEnabled(bool enabled) noexcept
{
    m_enabled.store(enabled, std::memory_order_release);
}

bool EeFastDispatchTable::isEnabled() const noexcept
{
    return m_enabled.load(std::memory_order_acquire);
}

void *EeFastDispatchTable::lookupRaw(uint32_t guestPc, bool *outIsPromoted) noexcept
{
    if (outIsPromoted != nullptr)
    {
        *outIsPromoted = false;
    }
    // 开关关闭或非 4 字节对齐 PC 立即返回 nullptr，不触碰槽数组且不递增 lookups
    if (!isEnabled() || (guestPc & 3u) != 0u)
    {
        return nullptr;
    }

    ++m_stats.lookups;
    const Entry &slot = m_slots[(guestPc >> 2u) & kSlotMask];
    if (slot.generation == m_generation && slot.guestPc == guestPc && slot.fn != nullptr)
    {
        ++m_stats.hits;
        if (slot.isPromoted != 0u)
        {
            ++m_stats.promotedHits;
            if (outIsPromoted != nullptr)
            {
                *outIsPromoted = true;
            }
        }
        return slot.fn;
    }

    ++m_stats.misses;
    return nullptr;
}

bool EeFastDispatchTable::contains(uint32_t guestPc) const noexcept
{
    if (!isEnabled() || (guestPc & 3u) != 0u)
    {
        return false;
    }
    const Entry &slot = m_slots[(guestPc >> 2u) & kSlotMask];
    return slot.generation == m_generation && slot.guestPc == guestPc && slot.fn != nullptr;
}

void EeFastDispatchTable::insertRaw(uint32_t guestPc, void *fn, bool isPromoted) noexcept
{
    if ((guestPc & 3u) != 0u)
    {
        return;
    }
    // 写入空指针时等价于单槽失效，禁止在表内缓存 nullptr
    if (fn == nullptr)
    {
        invalidate(guestPc);
        return;
    }

    Entry &slot = m_slots[(guestPc >> 2u) & kSlotMask];
    slot.guestPc = guestPc;
    slot.generation = m_generation;
    slot.fn = fn;
    slot.isPromoted = isPromoted ? 1u : 0u;
    ++m_stats.inserts;
}

void EeFastDispatchTable::invalidate(uint32_t guestPc) noexcept
{
    if ((guestPc & 3u) != 0u)
    {
        return;
    }
    Entry &slot = m_slots[(guestPc >> 2u) & kSlotMask];
    if (slot.generation == m_generation && slot.guestPc == guestPc)
    {
        slot.fn = nullptr;
        slot.generation = 0u;
        slot.isPromoted = 0u;
        ++m_stats.singleInvalidations;
    }
}

void EeFastDispatchTable::invalidateAll() noexcept
{
    ++m_generation;
    // 32 位代数回绕保护：归零时物理清槽并从 1 重启，保证 0 永为无效代数
    if (m_generation == 0u)
    {
        for (Entry &slot : m_slots)
        {
            slot = Entry{};
        }
        m_generation = 1u;
    }
    ++m_stats.fullInvalidations;
}

} // namespace ps2x::ee
```

#### 函数级补丁 1：`ps2xRuntime/include/ps2_runtime.h`
- **落点 A**：`#include "runtime/ps2_vfs.h"` 之后插入：
```h
#include "runtime/ee_fast_dispatch_table.h"
```
- **落点 B**：`PS2Runtime` `public:` 区（`bool hasFunction(uint32_t address) const;` 之后）插入：
```h
    RecompiledFunction resolveSchedulerFunction(const R5900Context &ctx, bool *outUsedPromoted = nullptr);
    bool isEeFastDispatchActive() const noexcept;
    ps2x::ee::EeFastDispatchTable &fastDispatchTable() noexcept { return m_fastDispatchTable; }
    const ps2x::ee::EeFastDispatchTable &fastDispatchTable() const noexcept { return m_fastDispatchTable; }
```
- **落点 C**：`PS2Runtime` `private:` 区（`std::atomic<uint64_t> m_eeDispatchCounter{0ull};` 之后）插入：
```h
    ps2x::ee::EeFastDispatchTable m_fastDispatchTable{};
```

#### 函数级补丁 2：`ps2xRuntime/src/lib/ps2_runtime.cpp`
- **落点 A**：`PS2Runtime::initialize` 中 S1 `recompGate.initializeOnce()` 块末尾（`return true;` 之前）插入：
```cpp
        // 将 S2 表开关与 S1 熔断器同步：默认 PS2X_RECOMP_FAST_DISPATCH=0 时为 false
        m_fastDispatchTable.setEnabled(isEeFastDispatchActive());
```
- **落点 B**：完整替换 `replaceFunction`、`hasFunction`、`lookupFunction`、`dispatchGuestBranch`、`notifyEeCodeModified`，并新增 `isEeFastDispatchActive` 与 `resolveSchedulerFunction`：

```cpp
bool PS2Runtime::isEeFastDispatchActive() const noexcept
{
    // 严格复用 ee_recomp_config.h 的 fastDispatch (PS2X_RECOMP_FAST_DISPATCH)，不得新造并存开关
    const auto &eeCfg = ps2x::ee::GetEeRecompConfigOnce();
    if (!eeCfg.fastDispatch)
    {
        return false;
    }
    return !ps2x::runtime::GetGlobalRecompGate().eeKillSwitch.isTripped();
}

bool PS2Runtime::replaceFunction(uint32_t address, RecompiledFunction func)
{
    uint32_t slot = 0u;
    if (!generatedFunctionTableSlot(address, slot))
    {
        std::cerr << "[function-table] cannot replace guest PC 0x" << std::hex << address
                  << ": outside generated dense table [0x" << g_ps2RecompiledFunctionTableBase
                  << ", 0x" << g_ps2RecompiledFunctionTableEnd << ")"
                  << std::dec << std::endl;
        return false;
    }

    g_ps2RecompiledFunctionTable[slot] = func;
    // 改写基线稠密表时同步失效 S2 对应槽，防止旧指针残留
    m_fastDispatchTable.invalidate(address);
    return true;
}

bool PS2Runtime::hasFunction(uint32_t address) const
{
    // fastDispatch=0 时完全不查 S2 表，与 HEAD 逐项等价
    if (isEeFastDispatchActive() && m_fastDispatchTable.contains(address))
    {
        return true;
    }
    uint32_t slot = 0u;
    return generatedFunctionTableSlot(address, slot) && g_ps2RecompiledFunctionTable[slot] != nullptr;
}

PS2Runtime::RecompiledFunction PS2Runtime::lookupFunction(uint32_t address)
{
    pushDispatchPc(address);

    const bool fastActive = isEeFastDispatchActive();
    if (fastActive)
    {
        m_fastDispatchTable.setEnabled(true);
        if (RecompiledFunction cached = m_fastDispatchTable.lookup<RecompiledFunction>(address);
            cached != nullptr)
        {
            return cached;
        }
    }

    uint32_t slot = 0u;
    if (generatedFunctionTableSlot(address, slot))
    {
        RecompiledFunction fn = g_ps2RecompiledFunctionTable[slot];
        if (fn != nullptr)
        {
            if (fastActive)
            {
                // S2 未命中时回填基线稠密表函数指针
                m_fastDispatchTable.insert(address, fn, false);
            }
            return fn;
        }
    }

    std::cerr << "Error: No exact recompiled function for guest PC 0x" << std::hex << address
              << " tableBase=0x" << g_ps2RecompiledFunctionTableBase
              << " tableEnd=0x" << g_ps2RecompiledFunctionTableEnd
              << " codeRegion=" << (m_memory.isCodeAddress(address) ? "yes" : "no")
              << " trace=" << formatDispatchHistory()
              << std::dec << std::endl;

    static RecompiledFunction missingFunction = [](uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t badPc = ctx->pc;
        runtime->reportMissingFunction(rdram,
                                       ctx,
                                       badPc,
                                       0u,
                                       PS2Runtime::GuestBranchKind::IndirectJump,
                                       "dispatch");
    };

    return missingFunction;
}

PS2Runtime::RecompiledFunction PS2Runtime::resolveSchedulerFunction(const R5900Context &ctx,
                                                                    bool *outUsedPromoted)
{
    if (outUsedPromoted != nullptr)
    {
        *outUsedPromoted = false;
    }

    const uint32_t targetPc = ctx.pc;
    // 默认 0 开关：直接走原 lookupFunction，不触碰 S2 表与反馈 promoted 分支
    if (!isEeFastDispatchActive())
    {
        return lookupFunction(targetPc);
    }

    ps2x::feedback::RecompFeedbackEngine *const fb = m_feedbackEngine.get();
    const bool exlActive = (ctx.cop0_status & COP0_STATUS_EXL) != 0u;

    // 1) 优先查反馈引擎 promoted artifact（带延迟槽与 EXL 异常态守卫）
    if (fb != nullptr)
    {
        const uint64_t blockHash = makeEeBlockHash64(m_codeImageHash64, targetPc);
        const ps2x::feedback::PromotedArtifact *const artifact =
            fb->LookupPromoted(ps2x::feedback::BlockDomain::EeFunction, targetPc, blockHash);
        if (artifact != nullptr)
        {
            const bool guardOk = !ctx.in_delay_slot && !exlActive && artifact->fastEntryPtr != nullptr;
            if (guardOk)
            {
                pushDispatchPc(targetPc);
                auto promotedFn = reinterpret_cast<RecompiledFunction>(artifact->fastEntryPtr);
                m_fastDispatchTable.setEnabled(true);
                m_fastDispatchTable.insert(targetPc, promotedFn, true);
                if (outUsedPromoted != nullptr)
                {
                    *outUsedPromoted = true;
                }
                return promotedFn;
            }
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::GuardReject);
        }
        else
        {
            // promoted 未命中：记录回退后依次落入 S2 直映表 -> 现有稠密表
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::GuardReject);
        }
    }

    // 2) S2 直映表 -> 3) 现有稠密表（均在 lookupFunction 内完成）
    return lookupFunction(targetPc);
}

bool PS2Runtime::dispatchGuestBranch(uint8_t *rdram,
                                     R5900Context *ctx,
                                     uint32_t targetPc,
                                     uint32_t sourcePc,
                                     uint32_t fallthroughPc,
                                     GuestBranchKind kind,
                                     const char *debugName)
{
    ctx->pc = targetPc;
    const bool isCall = (kind == GuestBranchKind::DirectCall || kind == GuestBranchKind::IndirectCall);

    if (m_eeScheduler && m_eeScheduler->checkpointDue(EeScheduler::kGuestDispatchCycles))
    {
        return false;
    }

    ps2x::feedback::RecompFeedbackEngine *const fb = m_feedbackEngine.get();
    if (fb != nullptr)
    {
        m_eeDispatchCounter.fetch_add(1u, std::memory_order_relaxed);
    }

    if (!isCall)
    {
        if (!hasFunction(targetPc))
        {
            if (fb != nullptr)
            {
                fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                        targetPc,
                                        ps2x::feedback::FallbackReason::ReservedOp);
            }
            reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);
        }
        else if (fb != nullptr)
        {
            fb->RecordBlockHit(ps2x::feedback::BlockDomain::EeFunction,
                               targetPc,
                               makeEeBlockHash64(m_codeImageHash64, targetPc),
                               EeScheduler::kGuestDispatchCycles,
                               true,
                               true);
        }

        ctx->pc = targetPc;
        return false;
    }

    if (!hasFunction(targetPc))
    {
        if (fb != nullptr)
        {
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::ReservedOp);
        }
        reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);

        const MissingFunctionPolicy policy = missingFunctionPolicy();

        if (policy == MissingFunctionPolicy::SkipCallDebug && isCall)
        {
            ctx->pc = fallthroughPc;
            return true;
        }

        if (policy == MissingFunctionPolicy::ContinueToTarget)
        {
            ctx->pc = targetPc;
            return false;
        }

        return false;
    }

    RecompiledFunction targetFn = nullptr;
    bool usedPromotedFastPath = false;
    const bool fastActive = isEeFastDispatchActive();
    const uint64_t blockHash = (fb != nullptr) ? makeEeBlockHash64(m_codeImageHash64, targetPc) : 0ull;
    const bool exlBefore = (ctx->cop0_status & COP0_STATUS_EXL) != 0u;

    // 查询顺序：1) promoted artifact -> 2) S2 直映表 -> 3) 现有稠密表
    if (fb != nullptr)
    {
        const ps2x::feedback::PromotedArtifact *const artifact =
            fb->LookupPromoted(ps2x::feedback::BlockDomain::EeFunction, targetPc, blockHash);
        if (artifact != nullptr)
        {
            const bool guardOk = !ctx->in_delay_slot &&
                                 !exlBefore &&
                                 artifact->fastEntryPtr != nullptr;
            if (guardOk)
            {
                pushDispatchPc(targetPc);
                targetFn = reinterpret_cast<RecompiledFunction>(artifact->fastEntryPtr);
                usedPromotedFastPath = true;
                if (fastActive)
                {
                    m_fastDispatchTable.setEnabled(true);
                    m_fastDispatchTable.insert(targetPc, targetFn, true);
                }
            }
            else
            {
                fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                        targetPc,
                                        ps2x::feedback::FallbackReason::GuardReject);
            }
        }
        else if (fastActive)
        {
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::GuardReject);
        }
        else
        {
            fb->RecordBlockHit(ps2x::feedback::BlockDomain::EeFunction,
                               targetPc,
                               blockHash,
                               EeScheduler::kGuestDispatchCycles,
                               true,
                               true);
        }
    }

    if (targetFn == nullptr)
    {
        targetFn = lookupFunction(targetPc);
    }

    const uint32_t entryPc = ctx->pc;
    targetFn(rdram, ctx, this);

    if (fb != nullptr && usedPromotedFastPath)
    {
        const bool exlAfter = (ctx->cop0_status & COP0_STATUS_EXL) != 0u;
        if (!exlBefore && exlAfter)
        {
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::GuestException);
            if (fastActive)
            {
                m_fastDispatchTable.invalidate(targetPc);
            }
        }
        else
        {
            fb->RecordBlockHit(ps2x::feedback::BlockDomain::EeFunction,
                               targetPc,
                               blockHash,
                               EeScheduler::kGuestDispatchCycles,
                               true,
                               true);
        }
    }

    if (isStopRequested() || ctx->pc == 0u)
    {
        return false;
    }

    if (ctx->pc == entryPc)
    {
        ctx->pc = fallthroughPc;
    }

    return ctx->pc == fallthroughPc;
}

void PS2Runtime::notifyEeCodeModified() noexcept
{
    // SMC 代码页写/SYNCI 失效入口：O(1) 全表失效 S2 分派表，并沿 HEAD 原链路通知调度器与反馈引擎
    m_fastDispatchTable.invalidateAll();
    if (m_eeScheduler)
    {
        m_eeScheduler->markSmcDirty();
    }
    if (m_feedbackEngine)
    {
        m_feedbackEngine->NotifyCodeInvalidated();
    }
}
```

#### 函数级补丁 3：`ps2xRuntime/src/lib/Kernel/EeScheduler.cpp`
- **落点 A**：`EeScheduler::run()` 顶部 `if (m_feedback != nullptr)` 块中替换 `(void)m_feedback->CommitReadyPromotionsOnMainThread();` 为：
```cpp
            if (m_feedback->CommitReadyPromotionsOnMainThread())
            {
                // 主线程安全点提交新提升/降级产物后立即失效旧 S2 缓存
                m_runtime.fastDispatchTable().invalidateAll();
            }
```
- **落点 B**：`EeScheduler::run()` 中 `PS2Runtime::RecompiledFunction function = m_runtime.lookupFunction(context.pc);` 至 `catch (const EeDispatcherTransfer &)` 之前替换为：
```cpp
        bool usedPromotedFastPath = false;
        const uint32_t dispatchPc = context.pc;
        const bool exlBefore = (context.cop0_status & 0x00000002u) != 0u;
        PS2Runtime::RecompiledFunction function =
            m_runtime.resolveSchedulerFunction(context, &usedPromotedFastPath);

        // 记录进入客机函数前的 COP0 Status，供 checkpointDue 检测异常/状态变更
        m_sliceEntryCop0Status = context.cop0_status;

        if (checkpointDue(kGuestDispatchCycles))
        {
            continue;
        }

        try
        {
            m_insideInterrupt = !running->invocations.empty() && running->invocations.back().kind == GuestInvocationKind::Interrupt;
            m_guestExecuting.store(true, std::memory_order_release);
            function(m_rdram, &context, &m_runtime);
            m_guestExecuting.store(false, std::memory_order_release);
            m_insideInterrupt = false;

            // 若在 promoted 快路径执行期间新进入 EXL 异常态，记录回退并失效该槽
            if (usedPromotedFastPath && m_feedback != nullptr)
            {
                const bool exlAfter = (context.cop0_status & 0x00000002u) != 0u;
                if (!exlBefore && exlAfter)
                {
                    m_feedback->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                                    dispatchPc,
                                                    ps2x::feedback::FallbackReason::GuestException);
                    m_runtime.fastDispatchTable().invalidate(dispatchPc);
                }
            }
        }
```
- **落点 C**：`EeScheduler::checkpointDue` 中 `if (m_smcDirty.load(std::memory_order_acquire))` 块内 `m_feedback->NotifyCodeInvalidated();` 之后补一行：
```cpp
            m_runtime.fastDispatchTable().invalidateAll();
```

#### S2 Headless 单测文件
=== FILE: ps2xRuntime/tests/ee_fast_dispatch_smoke.cpp ===
```cpp
#include "runtime/ee_fast_dispatch_table.h"

#include <cassert>
#include <cstdint>
#include <cstdio>

namespace
{
using FakeFn = int (*)(int);

int BaselineFn(int x) { return x + 1; }
int PromotedFn(int x) { return x + 100; }
int PatchedFn(int x) { return x + 200; }

FakeFn LookupBaseline(uint32_t pc)
{
    return (pc == 0x00100000u) ? &BaselineFn : nullptr;
}
} // namespace

int main()
{
    ps2x::ee::EeFastDispatchTable table;

    // S2-1：默认开关关（0）时不查表，直接回退基线
    assert(!table.isEnabled());
    table.insert(0x00100000u, &PromotedFn, true);
    bool isPromoted = true;
    assert(table.lookup<FakeFn>(0x00100000u, &isPromoted) == nullptr);
    assert(!isPromoted && table.stats().lookups == 0ull);
    assert(LookupBaseline(0x00100000u)(5) == 6);

    // S2-2：空表开启查找 -> 未命中回退基线
    table.invalidateAll();
    table.setEnabled(true);
    assert(table.lookup<FakeFn>(0x00100000u, &isPromoted) == nullptr);
    assert(table.stats().misses == 1ull);

    // S2-3：插入基线后命中，promoted 覆盖后优先命中
    table.insert(0x00100000u, &BaselineFn, false);
    assert(table.lookup<FakeFn>(0x00100000u, &isPromoted) == &BaselineFn && !isPromoted);
    table.insert(0x00100000u, &PromotedFn, true);
    assert(table.lookup<FakeFn>(0x00100000u, &isPromoted) == &PromotedFn && isPromoted);
    assert(table.stats().promotedHits == 1ull);

    // S2-4：单槽失效（replaceFunction）与全表失效（SMC/SYNCI）清槽
    table.invalidate(0x00100000u);
    assert(table.lookup<FakeFn>(0x00100000u) == nullptr);
    table.insert(0x00100000u, &PatchedFn, false);
    assert(table.lookup<FakeFn>(0x00100000u)(5) == 205);
    assert(table.lookup<FakeFn>(0x00100002u) == nullptr); // 非 4 字节对齐必未命中
    table.invalidateAll();
    assert(table.lookup<FakeFn>(0x00100000u) == nullptr);
    assert(table.stats().fullInvalidations == 2ull);

    std::printf("[PASS] ee_fast_dispatch_smoke\n");
    return 0;
}
```

### ② S3：`ps2_vu1_core` 成员与签名补全 + native 槽接入

#### 函数级补丁 1：`ps2xRuntime/include/runtime/ps2_vu1.h`
- **落点 A**：`#include <cstdint>` 后增加 `#include <memory>`；`namespace ps2x::feedback { class RecompFeedbackEngine; }` 后增加：
```h
namespace ps2x::vu1 { struct Vu1NativeRunStats; }
```
- **落点 B**：`VU1Interpreter` `public:` 区，`explicit VU1Interpreter(Unit unit = Unit::VU1);` 后新增析构声明，并在 `feedbackStats()` 后新增 native 统计只读接口：
```h
    ~VU1Interpreter();
```
```h
    const ps2x::vu1::Vu1NativeRunStats *nativeStats() const noexcept;
```
- **落点 C**：`VU1Interpreter` `private:` 区，`uint64_t m_lastVu1FeedbackCodeGen = 0ull;` 之后补全成员与方法签名：
```h
    // S3 VU1 native 嵌套 Pimpl：在 ps2_vu1_core.cpp 定义，避免与 ps2_vu1_native_blocks.h 循环包含；
    // PS2X_VU1_NATIVE=0 时恒为 nullptr，零 512KB 块缓存内存占用
    struct NativeState;
    std::unique_ptr<NativeState> m_native;
    uint64_t m_microCodeGeneration = 0ull; // 最近观测的微码代次，变更时全表失效 m_nativeBlockCache
    uint8_t *m_vuData = nullptr;           // 与 m_activeVuData 同步的 16KB VU 数据区指针

    bool hasPendingFmacOrDivOrEfuPipeline() const noexcept;
    bool hasPendingXgkick() const noexcept;
    NativeState &ensureNativeState();
    bool tryExecuteNativeBlock(uint8_t *vuCode,
                               uint32_t codeSize,
                               uint8_t *vuData,
                               uint32_t dataSize,
                               GS &gs,
                               PS2Memory *memory,
                               uint64_t budgetEnd);
```

#### 函数级补丁 2：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`
- **落点 A**：`#include "ps2_vu1_safety_guards.h"` 之后增加：
```cpp
#include "ps2_vu1_native_blocks.h"
#include "runtime/recomp_runtime_gate.h"
#include <atomic>
```
- **落点 B**：在 `VU1Interpreter::VU1Interpreter(Unit unit)` 之前插入 `struct VU1Interpreter::NativeState` 与全部新增成员函数完整实现：

```cpp
struct VU1Interpreter::NativeState
{
    static constexpr uint32_t kMaxUnexpectedNativeRollbacks = 8u;

    ps2x::vu1::Vu1CompiledBlockCache m_nativeBlockCache{};
    ps2x::vu1::Vu1QwordUndoLog m_undoLog{}; // 仅用 HEAD BeginRun() / RollbackAndReturnFalse(vuData)
    ps2x::vu1::Vu1NativeRunStats m_nativeStats{};
    std::atomic<bool> m_nativeInFlight{false};
    uint32_t m_unexpectedRollbacks = 0u;
    bool m_nativeStickyDisabled = false;

    static bool isLowerFlagOrSpecialOp(const DecodedInstructionPair &decoded) noexcept
    {
        if (decoded.iBit)
        {
            return false;
        }
        const uint8_t opHi = static_cast<uint8_t>((decoded.lower >> 25u) & 0x7Fu);
        // 0x10..0x17 与 0x1C 为 FMAC/CLIP/Status 标志读写指令，依赖 4 拍精确标志管线
        if ((opHi >= 0x10u && opHi <= 0x17u) || opHi == 0x1Cu)
        {
            return true;
        }
        return decoded.lowerUsage.readsClip || decoded.lowerUsage.writesClip ||
               decoded.upperUsage.writesClip || decoded.lowerUsage.waitQ || decoded.lowerUsage.waitP;
    }

    static const ps2x::vu1::Vu1CompiledBlock *compileOrLookupBlock(
        VU1Interpreter &self,
        const uint8_t *vuCode,
        uint32_t codeSize,
        PS2Memory *memory,
        uint32_t startPc,
        uint64_t codeGen,
        const ps2x::vu1::Vu1NativeConfig &cfg) noexcept
    {
        NativeState &ns = *self.m_native;
        if (auto *hit = ns.m_nativeBlockCache.lookup(startPc, codeGen, cfg.tier); hit != nullptr)
        {
            return hit;
        }

        ps2x::vu1::Vu1CompiledBlock &block = ns.m_nativeBlockCache.allocateSlot(startPc);
        block.codeGeneration = codeGen;
        block.compiledTier = cfg.tier;

        std::array<ps2x::vu1::Vu1PairFlags, ps2x::vu1::Vu1CompiledBlock::kMaxPairsPerBlock> pairFlags{};
        std::array<uint32_t, 32> vfWriteCycle{};
        std::array<uint32_t, 16> viWriteCycle{};
        uint32_t accWriteCycle = 0u;
        bool seenStoreInBlock = false;

        uint32_t pc = startPc;
        uint32_t count = 0u;
        while (count < ps2x::vu1::Vu1CompiledBlock::kMaxPairsPerBlock && pc + 8u <= codeSize)
        {
            const DecodedInstructionPair decoded = self.getDecodedInstructionPairForPc(vuCode, codeSize, memory, pc);
            // 守卫截断：保留指令、E/D/T 停机位、上下校 VF 冲突、分支、FDIV/EFU/XGKICK、标志读写一律交解释器
            if (decoded.upperUsage.reserved || decoded.lowerUsage.reserved ||
                decoded.eBit || decoded.dBit || decoded.tBit ||
                decoded.upperVfShadowReg != 0u || decoded.suppressedLowerVf != 0u ||
                decoded.lowerUsage.pipeline == PipelineBranch ||
                decoded.lowerUsage.pipeline == PipelineFdiv ||
                decoded.lowerUsage.pipeline == PipelineEfu ||
                decoded.lowerUsage.pipeline == PipelineXgkick ||
                isLowerFlagOrSpecialOp(decoded))
            {
                break;
            }

            const uint32_t curPairCycle = count + 1u;
            bool hasHazard = false;
            const InstructionUsage *usages[2] = {&decoded.upperUsage, &decoded.lowerUsage};
            for (const InstructionUsage *u : usages)
            {
                // 4 拍 FMAC/LSU 冒险检测（RAW / WAW），确保不跳过硬件延迟语义
                for (uint32_t r = 0u; r < u->vfReadCount; ++r)
                {
                    const uint8_t reg = u->vfRead[r].reg;
                    if (reg != 0u && vfWriteCycle[reg] != 0u && (curPairCycle - vfWriteCycle[reg]) < kFmacLatency)
                        hasHazard = true;
                }
                if (u->vfWrite.reg != 0u && vfWriteCycle[u->vfWrite.reg] != 0u &&
                    (curPairCycle - vfWriteCycle[u->vfWrite.reg]) < kFmacLatency)
                    hasHazard = true;
                if (u->viRead != 0u)
                {
                    for (uint32_t vi = 1u; vi < 16u; ++vi)
                    {
                        if ((u->viRead & (1u << vi)) != 0u && viWriteCycle[vi] != 0u &&
                            (curPairCycle - viWriteCycle[vi]) < kFmacLatency)
                            hasHazard = true;
                    }
                }
                if (u->accRead != 0u && accWriteCycle != 0u && (curPairCycle - accWriteCycle) < kAccForwardLatency)
                    hasHazard = true;
            }

            const ps2x::vu1::Vu1LowerStoreDesc storeDesc =
                ps2x::vu1::DecodeVu1LowerStoreOp(decoded.lower, decoded.iBit);
            const bool isStore = (storeDesc.kind != ps2x::vu1::Vu1LowerStoreKind::None);
            if (seenStoreInBlock && decoded.lowerUsage.pipeline == PipelineLsu && !isStore)
            {
                hasHazard = true; // 写后读内存别名保守截断，交精确解释器
            }
            if (hasHazard)
            {
                break;
            }

            bool writesDataMem = false;
            pairFlags[count] = ps2x::vu1::BuildPairFlagsFromRaw(
                decoded.upper, decoded.lower, decoded.iBit, decoded.eBit,
                decoded.dBit, decoded.tBit, decoded.upperUsage.writesClip, false, writesDataMem);

            ps2x::vu1::Vu1CompiledPairDesc &dst = block.pairs[count];
            dst.pc = pc;
            dst.lower = decoded.lower;
            dst.upper = decoded.upper;
            dst.upperDstVf = decoded.upperUsage.vfWrite.reg;
            dst.upperDestMask4 = ps2x::vu1::VuDestFieldToLaneMask(decoded.upperUsage.vfWrite.lanes);
            dst.lowerDstVf = decoded.lowerUsage.vfWrite.reg;
            dst.effectiveLowerVfMask4 = ps2x::vu1::VuDestFieldToLaneMask(decoded.lowerUsage.vfWrite.lanes);
            dst.staticStallCycles = 0u;
            dst.iBit = decoded.iBit;
            dst.eBit = decoded.eBit;
            dst.dBit = decoded.dBit;
            dst.tBit = decoded.tBit;
            dst.isBranch = false;
            dst.writesDataMem = writesDataMem;
            dst.storeDesc = storeDesc;

            if (decoded.upperUsage.vfWrite.reg != 0u)
                vfWriteCycle[decoded.upperUsage.vfWrite.reg] = curPairCycle;
            if (decoded.lowerUsage.vfWrite.reg != 0u)
                vfWriteCycle[decoded.lowerUsage.vfWrite.reg] = curPairCycle;
            for (uint32_t vi = 1u; vi < 16u; ++vi)
            {
                if ((decoded.lowerUsage.viWrite & (1u << vi)) != 0u)
                    viWriteCycle[vi] = curPairCycle;
            }
            if (decoded.upperUsage.accWrite != 0u)
                accWriteCycle = curPairCycle;
            if (isStore)
                seenStoreInBlock = true;

            ++count;
            pc = (pc + 8u) & self.microAddressMask();
            if (pc == startPc)
                break;
        }

        block.pairCount = count;
        block.totalCycles = count;
        block.endsWithBranch = false;

        if (count < 2u)
        {
            block.rejectReason = ps2x::vu1::Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
            block.valid = false;
            ++ns.m_nativeStats.blocksRejected;
            return nullptr;
        }

        const auto reject = ps2x::vu1::ValidateBlockPairsForTier(block, pairFlags, cfg.tier);
        block.rejectReason = reject;
        if (reject != ps2x::vu1::Vu1TranslateRejectReason::Supported)
        {
            block.valid = false;
            ++ns.m_nativeStats.blocksRejected;
            return nullptr;
        }

        block.valid = true;
        ++ns.m_nativeStats.blocksCompiled;
        return &block;
    }

    // 单对执行桥接：所有 16KB 数据写必须经 WriteVu1DataQwordWithUndo 落盘，严禁绕过 UndoLog
    static bool ExecuteCompiledPairBridge(VU1State &state,
                                          uint8_t *vuData,
                                          uint32_t dataSize,
                                          const ps2x::vu1::Vu1CompiledPairDesc &pair,
                                          ps2x::vu1::Vu1QwordUndoLog &undoLog,
                                          void *userCtx)
    {
        auto *self = static_cast<VU1Interpreter *>(userCtx);
        if (self == nullptr || vuData == nullptr || dataSize < ps2x::vu1::kVu1DataMemBytes)
        {
            return false;
        }

        self->m_currentUpperInstruction = pair.upper;
        self->execUpper(pair.upper);
        state.vf[0][0] = 0.0f;
        state.vf[0][1] = 0.0f;
        state.vf[0][2] = 0.0f;
        state.vf[0][3] = 1.0f;

        if (pair.iBit)
        {
            float immediate = 0.0f;
            std::memcpy(&immediate, &pair.lower, sizeof(immediate));
            state.i = self->normalizeOperand(immediate);
        }
        else if (pair.writesDataMem && pair.storeDesc.kind != ps2x::vu1::Vu1LowerStoreKind::None)
        {
            const uint32_t qwordIdx =
                ps2x::vu1::ComputeAndApplyLowerStoreQwordIndex(state, pair.storeDesc);
            if (pair.storeDesc.kind == ps2x::vu1::Vu1LowerStoreKind::Sqi ||
                pair.storeDesc.kind == ps2x::vu1::Vu1LowerStoreKind::Sqd)
            {
                // 与精确解释器 int16_t 符号扩展口径位级对齐
                const uint8_t reg = pair.storeDesc.baseViReg;
                if (reg != 0u && reg < 16u)
                {
                    state.vi[reg] = static_cast<int16_t>(state.vi[reg] & 0xFFFFu);
                }
            }

            uint32_t words[4]{};
            if (pair.storeDesc.kind == ps2x::vu1::Vu1LowerStoreKind::Isw)
            {
                const uint32_t viWord = static_cast<uint32_t>(
                    static_cast<uint16_t>(state.vi[pair.storeDesc.srcReg & 0xFu] & 0xFFFFu));
                words[0] = viWord;
                words[1] = viWord;
                words[2] = viWord;
                words[3] = viWord;
            }
            else
            {
                std::memcpy(words, state.vf[pair.storeDesc.srcReg & 0x1Fu], sizeof(words));
            }
            ps2x::vu1::WriteVu1DataQwordWithUndo(
                vuData, dataSize, qwordIdx, words, pair.storeDesc.laneMask4, undoLog);
        }
        else
        {
            self->execLower(pair.lower, vuData, dataSize, *self->m_activeGs, self->m_activeMemory, pair.upper);
        }

        state.vf[0][0] = 0.0f;
        state.vf[0][1] = 0.0f;
        state.vf[0][2] = 0.0f;
        state.vf[0][3] = 1.0f;
        state.vi[0] = 0;

        if (self->m_stopRequested)
        {
            return false;
        }

        // 推进单拍并提交到期 FMAC 标志，防止 m_flagPipeline[8] 溢出
        state.pc = (pair.pc + 8u) & self->microAddressMask();
        ++self->m_cycle;
        state.cycles = self->m_cycle;
        self->commitReadyPipelines();
        return true;
    }
};

VU1Interpreter::~VU1Interpreter() = default;

const ps2x::vu1::Vu1NativeRunStats *VU1Interpreter::nativeStats() const noexcept
{
    return m_native ? &m_native->m_nativeStats : nullptr;
}

VU1Interpreter::NativeState &VU1Interpreter::ensureNativeState()
{
    if (!m_native)
    {
        m_native = std::make_unique<NativeState>();
    }
    return *m_native;
}

bool VU1Interpreter::hasPendingFmacOrDivOrEfuPipeline() const noexcept
{
    if (m_fdiv.valid)
        return true;
    for (const ScalarPipelineEntry &entry : m_efu)
        if (entry.valid)
            return true;
    for (const FlagPipelineEntry &entry : m_flagPipeline)
        if (entry.valid)
            return true;
    for (const PendingStore &store : m_storePipeline)
        if (store.valid)
            return true;
    for (const PendingVfWrite &write : m_vfWritePipeline)
        if (write.valid)
            return true;
    for (const PendingViWrite &write : m_viWritePipeline)
        if (write.valid)
            return true;
    for (const PendingAccWrite &write : m_accWritePipeline)
        if (write.valid)
            return true;
    return false;
}

bool VU1Interpreter::hasPendingXgkick() const noexcept
{
    return m_xgkick.active;
}

bool VU1Interpreter::tryExecuteNativeBlock(uint8_t *vuCode,
                                           uint32_t codeSize,
                                           uint8_t *vuData,
                                           uint32_t dataSize,
                                           GS &gs,
                                           PS2Memory *memory,
                                           uint64_t budgetEnd)
{
    (void)gs;
    const auto &cfg = ps2x::vu1::GetVu1NativeConfigOnce();
    if (!cfg.enabled || m_unit != Unit::VU1)
    {
        return false;
    }
    if (!ps2x::runtime::GetGlobalRecompGate().isVu1FastPathAllowed())
    {
        return false;
    }

    NativeState &ns = ensureNativeState();
    if (ns.m_nativeStickyDisabled)
    {
        return false;
    }

    const bool hasActivePipe = hasPendingFmacOrDivOrEfuPipeline() || hasPendingXgkick();
    if (hasActivePipe || vuCode == nullptr || vuData == nullptr ||
        dataSize < ps2x::vu1::kVu1DataMemBytes || (m_state.pc & 7u) != 0u)
    {
        return false;
    }

    const ps2x::vu1::Vu1EntryGuardState guardState = BuildVu1EntryGuardState(
        m_xgkick.active, m_state.branchPending, m_state.ebit,
        m_stopRequested, m_state.haltAfterDelaySlot);
    if (ps2x::vu1::ShouldDeclineNativeEntry(guardState))
    {
        ++ns.m_nativeStats.entryDeclinedByGuard;
        return false;
    }

    const uint64_t codeGen = memory != nullptr ? memory->getVU1CodeGeneration() : 0ull;
    if (codeGen != m_microCodeGeneration)
    {
        m_microCodeGeneration = codeGen;
        ns.m_nativeBlockCache.invalidateAll();
    }

    const ps2x::vu1::Vu1CompiledBlock *block =
        NativeState::compileOrLookupBlock(*this, vuCode, codeSize, memory, m_state.pc, codeGen, cfg);
    if (block == nullptr || !block->valid || m_cycle + block->totalCycles > budgetEnd)
    {
        return false;
    }

    const uint64_t entryCycle = m_cycle;
    // 内部严格调用 undoLog.BeginRun() 与 undoLog.RollbackAndReturnFalse(vuData)
    const ps2x::vu1::Vu1BlockExecOutcome outcome = ps2x::vu1::ExecuteVu1NativeBlockWithUndo(
        m_state,
        vuData,
        dataSize,
        *block,
        cfg,
        hasActivePipe,
        ns.m_nativeInFlight,
        ns.m_undoLog,
        ns.m_nativeStats,
        &NativeState::ExecuteCompiledPairBridge,
        this);

    if (outcome == ps2x::vu1::Vu1BlockExecOutcome::Committed)
    {
        // 同步末尾最多 4 对写寄存器的就绪周期，保证块边界交还精确解释器无周期漂移
        const uint32_t tailStart = block->pairCount > kFmacLatency ? (block->pairCount - kFmacLatency) : 0u;
        for (uint32_t i = tailStart; i < block->pairCount; ++i)
        {
            const DecodedInstructionPair decoded =
                getDecodedInstructionPairForPc(vuCode, codeSize, memory, block->pairs[i].pc);
            const uint64_t savedCycle = m_cycle;
            m_cycle = entryCycle + i;
            markPairWrites(decoded);
            m_cycle = savedCycle;
        }
        return true;
    }

    if (outcome == ps2x::vu1::Vu1BlockExecOutcome::RolledBackFallback)
    {
        // 16KB 数据区与 VU1State 已由 ExecuteVu1NativeBlockWithUndo 无损还原，此处同步还原时钟与管线
        m_cycle = entryCycle;
        m_state.cycles = entryCycle;
        resetScheduler();
        if (!cfg.safety.forceFallbackReplay)
        {
            ++ns.m_unexpectedRollbacks;
            if (ns.m_unexpectedRollbacks >= NativeState::kMaxUnexpectedNativeRollbacks)
            {
                // 粘性硬熔断：连续非预期回滚超阈值，进程剩余期间永久回退精确解释器
                ns.m_nativeStickyDisabled = true;
                ps2x::runtime::GetGlobalRecompGate().tripVu1FastPath();
            }
        }
    }
    return false;
}
```

- **落点 C**：`VU1Interpreter::run` 中同步 `m_vuData = vuData;`（紧跟 `m_activeVuData = vuData;`），并完整替换 `ps2_vu1_core.cpp:1682-1699` 区域的占位门控：
```cpp
    // S3 VU1 native 槽：默认 PS2X_VU1_NATIVE=0 直接跳过；命中合法直线块走 bridge，
    // 任一守卫/编译/执行违例或强回放均无损回滚并立即落入下方精确解释器循环。
    if (IsVu1NativeEntryEnabledOnce() && m_unit == Unit::VU1)
    {
        while (m_cycle < budgetEnd && !m_stopRequested &&
               tryExecuteNativeBlock(vuCode, codeSize, vuData, dataSize, gs, memory, budgetEnd))
        {
            if (m_state.pc + 8u > codeSize)
            {
                break;
            }
        }
    }
```

#### `Vu1NativeRunStats` 分类口径（Headless 断言 vs 仅遥测）
- **纳入 Headless 确定性断言**：`entryDeclinedByGuard`（守卫拒绝必递增）、`entryDeclinedByConcurrency`（并发重入必递增）、`blocksCompiled` / `blocksRejected`（合法直线块与非法块分流必确定）、`blocksCommitted`（合法块正常提交 > 0）、`rollbacksTriggered` 与 `forceReplayRollbacks`（`PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 下必须满足 `rollbacksTriggered == forceReplayRollbacks > 0` 且 `blocksCommitted == 0`）。
- **仅作遥测诊断（不设绝对值硬断言）**：`entryAttempts`、`pairsExecutedNative`（随具体游戏微码块长度与调度切片波动，仅用于性能回归对照）。

#### V00–V12b 位级断言清单
| 编号 | 断言名称 | 位级判定与期望条件 |
|---|---|---|
| V00 | 默认关零扰动 | `PS2X_VU1_NATIVE=0` 时 `nativeStats()==nullptr`，`VU1State` 与 16KB `vuData` 逐字节等于基线 |
| V01 | VF0/VI0 常量 | 写 `vf0`/`vi0` 后恒保持 `vf0={0,0,0,1}`（`0x3F800000`）、`vi0=0` |
| V02 | VI 16-bit 回绕 | `SQI`/`SQD` 越界回绕 `0xFFFF+1->0`、`0-1->0xFFFF`，符号扩展与解释器位级一致 |
| V03 | FTZ 与 INF 钳位 | 非规格化数清零保留符号、`±Inf/NaN` 钳位 `±0x7F7FFFFF`、`FE_TOWARDZERO` |
| V04 | FMAC Z/S/U/O + Sticky | `mac`、`status[5:0]` 与 `status[11:6]`（含乘积 sticky）位级一致 |
| V05 | 4 拍 FMAC / 1 拍 ACC 冒险 | 4 拍内 VF/VI RAW/WAW 块被静态截断或拒收，无提前可见错误 |
| V06 | 上下校同 VF 冲突 | `upperVfShadowReg!=0` 或 `suppressedLowerVf!=0` 拒收交解释器 |
| V07 | CLIP 24-bit 与 FCSET 冲突 | 含 CLIP/FCSET/标志读对拒收交解释器，24-bit 历史无分叉 |
| V08 | 16KB Qword 回绕写 | `SQ`/`ISW`/`SQI`/`SQD` 地址 `& 0x3FF` 回绕写，lane 掩码精确匹配 X/Y/Z/W |
| V09 | UndoLog 强回放无损回滚 | `PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 下 `RollbackAndReturnFalse(vuData)` 后 16KB 与寄存器还原入口快照，重跑结果与基线逐位一致 |
| V10 | XGKICK / E/D/T 守卫 | 含 XGKICK 或停机位块被拒绝，无重复 GIF 提交 |
| V11 | 并发重入守卫 | `m_nativeInFlight` 已置位时 CAS 失败，零副作用回退解释器 |
| V12a | 微码代次失效 | `getVU1CodeGeneration()` 递增后 `m_nativeBlockCache.invalidateAll()` 生效 |
| V12b | 粘性硬熔断 | 非预期回滚达 8 次或 `tripVu1FastPath()` 后 `m_nativeStickyDisabled=true`，后续恒走解释器 |

### ③ D9：DX11 `gs_dx11_present_helper` 集成补丁

#### 函数级补丁 1：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`
- **落点 A**：`struct GSDx11Config` 字段列表末尾新增：
```h
    bool usePresentHelper = false; // PS2X_DX11_PRESENT_HELPER=1：启用 D9 present helper 一期封装/自检（默认 0）
```
- **落点 B**：`LoadGSDx11ConfigFromEnv()` 末尾新增：
```cpp
    if (const char *raw = std::getenv("PS2X_DX11_PRESENT_HELPER"); raw != nullptr)
    {
        cfg.usePresentHelper = (std::strcmp(raw, "1") == 0 ||
                                std::strcmp(raw, "true") == 0 ||
                                std::strcmp(raw, "TRUE") == 0 ||
                                std::strcmp(raw, "on") == 0);
    }
```

#### 函数级补丁 2：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.h`
- **落点 A**：顶部 `#include` 区新增：
```h
#include "gs_dx11_present_helper.h"
```
- **落点 B**：`GSDx11Backend` `public:` 区新增诊断访问器，`private:` 区新增成员：
```h
    const ps2x::gs::dx11::PresentHelperStats &PresentHelperStats() const noexcept
    {
        return presentHelper_.Stats();
    }
```
```h
    ps2x::gs::dx11::GSDx11PresentHelper presentHelper_{};
    uint64_t vramWriteEpoch_ = 0ull; // VRAM/帧缓冲写入代数，驱动 D9 复用判定
```

#### 函数级补丁 3：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`
- **落点 A**：`Initialize(...)` 与 `Reset()` 末尾新增：
```cpp
    presentHelper_.Reset();
    vramWriteEpoch_ = 0ull;
```
- **落点 B**：`Submit(...)`、`UploadImage(...)`、`WriteVram(...)`、`ClearFramebuffer(...)` 修改 VRAM/帧缓冲处递增：
```cpp
    ++vramWriteEpoch_;
```
- **落点 C**：完整替换 `GSDx11Backend::Present(const GSPresentationRequest &request)`：
```cpp
PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    // 默认 0 开关：直走现有 CPU-delegate 路径，零额外拷贝与行为变化
    PresentationFrame frame = cpuDelegate_.Present(request);
    if (!config_.usePresentHelper)
    {
        return frame;
    }

    // D9 一期事实边界：HEAD DX11 尚无 GPU 线性 RGBA 帧源，helper 仅对 CPU-delegate 产出的
    // 线性 RGBA8888 缓冲执行能力封装、SSE2 全不透明探测与 epoch/收缩自检，不改变默认呈现结果
    if (frame.pixels.empty() || frame.width == 0u || frame.height == 0u)
    {
        return frame;
    }
    const size_t expectedBytes =
        static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height) * sizeof(uint32_t);
    if (frame.pixels.size() < expectedBytes)
    {
        return frame;
    }

    uint64_t displaySig = (static_cast<uint64_t>(frame.width) << 32u) | static_cast<uint64_t>(frame.height);
    displaySig ^= static_cast<uint64_t>(frame.displayFbp) * 0x9E3779B97F4A7C15ull;

    ps2x::gs::dx11::PresentFrameInput helperIn{};
    helperIn.srcPixels = reinterpret_cast<const uint32_t *>(frame.pixels.data());
    helperIn.width = frame.width;
    helperIn.height = frame.height;
    helperIn.srcStridePixels = frame.width;
    helperIn.surfaceWidth = frame.width;
    helperIn.surfaceHeight = frame.height;
    helperIn.vramWriteEpoch = vramWriteEpoch_;
    helperIn.displaySignature = displaySig;
    helperIn.isLinearRgba32 = true;

    const ps2x::gs::dx11::PresentFrameResult helperOut = presentHelper_.PreparePresent(helperIn);
    if (helperOut.pixels != nullptr &&
        helperOut.width == frame.width &&
        helperOut.height == frame.height &&
        helperOut.path == ps2x::gs::dx11::PresentPathTaken::StagedConverted)
    {
        std::memcpy(frame.pixels.data(), helperOut.pixels, expectedBytes);
    }
    return frame;
}
```
（注：若 HEAD `GSDx11Backend` 私有成员命名为 `m_cpuBackend`/`m_config` 或 `PresentationFrame` 字段为 `rgba`/`fbp`，按 `gs_dx11_backend.h` 与 `gs_backend.h` 实际标识符 1:1 对齐即可。）

### ④ 自检断言与验证命令

#### 断言矩阵与环境分工
| 模块 | 断言 ID | 判定条件 | 期望条件 | 验证环境 |
|---|---|---|---|---|
| S2 | `S2-1` | `fastDispatch=0` 查表 | 返回 `nullptr`，`lookups==0`，走基线表 | Headless |
| S2 | `S2-2` | 空表 `fastDispatch=1` 查找 | 返回 `nullptr`，`misses==1`，回退基线 | Headless |
| S2 | `S2-3` | 插入基线/promoted 后命中 | `hits>=1`，promoted 优先且 `promotedHits==1` | Headless |
| S2 | `S2-4` | `replaceFunction` / SMC 失效 | 单槽与 `invalidateAll()` 后 `lookup==nullptr` | Headless |
| S3 | `S3-1` | `PS2X_VU1_NATIVE=0` 默认态 | `nativeStats()==nullptr`，逐字节等价基线 | Headless |
| S3 | `S3-2` | `PS2X_VU1_NATIVE=1` + `PS2X_VU1_FORCE_FALLBACK_REPLAY=1` | `rollbacksTriggered == forceReplayRollbacks > 0`，`blocksCommitted==0`，16KB+寄存器位级等价基线 | Headless |
| S3 | `S3-3` | V00–V12b 位级集 | 14 项全过，无 XGKICK 重复提交、无管线溢出 | Headless |
| D9 | `D9-1` | `PS2X_DX11_PRESENT_HELPER=0` 默认态 | `usePresentHelper==false`，helper 统计全 0 | Headless |
| D9 | `D9-2` | 全不透明直传 / 同 epoch 复用 / 宽度收缩与尾行清零 | `DirectZeroCopy` / `ReusedCached` / `widthShrinkClears==1` / `tailRowClears==1` | Headless |
| 真机 | `HW-1` | i3-4170 + HD 4400（驱动 20.19.15.4531）实跑 ELF | 全 0 开关与 HEAD 零回归；逐项开 1 核验 `black_frames==0`、画面像素一致、无 UMA 带宽退化 | 待真机复核 |

#### Windows MSVC 编译与离线 Smoke 命令
```powershell
# 1) S2 最小分派表独立 Headless Smoke（无窗口/无 GPU/无 ELF）
cl /std:c++20 /EHsc /W4 /O2 /I ps2xRuntime/include `
   ps2xRuntime/src/lib/ee_fast_dispatch_table.cpp `
   ps2xRuntime/tests/ee_fast_dispatch_smoke.cpp `
   /Fe:build\ee_fast_dispatch_smoke.exe
.\build\ee_fast_dispatch_smoke.exe

# 2) 构建 ps2xRuntime 与全量 CTest
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target ps2xRuntime
ctest --test-dir build -C Release --output-on-failure

# 3) S3 VU1 离线开关矩阵 Smoke（默认 0 / native 开 / 强回放回滚闭环）
$env:PS2X_VU1_NATIVE="0"; ctest --test-dir build -C Release -R "vu1" --output-on-failure
$env:PS2X_VU1_NATIVE="1"; $env:PS2X_VU1_FORCE_FALLBACK_REPLAY="0"; ctest --test-dir build -C Release -R "vu1" --output-on-failure
$env:PS2X_VU1_NATIVE="1"; $env:PS2X_VU1_FORCE_FALLBACK_REPLAY="1"; ctest --test-dir build -C Release -R "vu1" --output-on-failure
Remove-Item Env:PS2X_VU1_NATIVE, Env:PS2X_VU1_FORCE_FALLBACK_REPLAY -ErrorAction SilentlyContinue

# 4) D9 present helper 离线开关矩阵 Smoke
$env:PS2X_DX11_PRESENT_HELPER="0"; ctest --test-dir build -C Release -R "dx11|present" --output-on-failure
$env:PS2X_DX11_PRESENT_HELPER="1"; ctest --test-dir build -C Release -R "dx11|present" --output-on-failure
Remove-Item Env:PS2X_DX11_PRESENT_HELPER -ErrorAction SilentlyContinue
```
WebChannel 会话已建立并关闭 (SID=RuPY2M...G3og)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_594891f3739e70a4 requestId=r_c54f159c9e4c7602 responseId=rc_f35312a4063eab17
生成遥测: 出 13.9K tok · 解码 130.0 t/s (峰值 898) · 端到端 112.2 t/s · 首字 15.0s · 总 124.1s

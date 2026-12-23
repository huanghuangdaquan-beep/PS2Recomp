#include "runtime/ps2_runtime.h"
#include "runtime/recomp_feedback.h"
#include <cstring>

namespace
{
inline uint64_t ComputeEeBlockFingerprint64(const uint8_t *eeRam, uint32_t eeRamSize, uint32_t pc) noexcept
{
    constexpr uint64_t kFnvOffset = 14695981039346656037ull, kFnvPrime = 1099511628211ull;
    const uint32_t phys = pc & 0x01FFFFFFu;
    uint64_t h = kFnvOffset ^ static_cast<uint64_t>(phys);
    if (eeRam != nullptr && phys + 16u <= eeRamSize)
    {
        uint32_t w[4]{};
        std::memcpy(w, eeRam + phys, sizeof(w));
        for (uint32_t insn : w) h = (h ^ insn) * kFnvPrime;
    }
    return h;
}
} // namespace

void PS2Runtime::DispatchEeBlock(uint32_t pc, uint32_t estimatedBlockCycles)
{
    using EeFastBlockFn = bool (*)(PS2Runtime *, uint32_t);
    const bool fbEnabled = feedbackEngine_.IsEnabled(); // 关闭时仅 1 次 relaxed bool 读
    uint64_t blockHash64 = 0ull;

    if (fbEnabled)
    {
        blockHash64 = ComputeEeBlockFingerprint64(m_memory.getRDRAM(), m_memory.getRDRAMSize(), pc);
        if (const auto *art = feedbackEngine_.LookupPromoted(
                ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64))
        {
            if (art->fastEntryPtr != nullptr)
            {
                if (reinterpret_cast<EeFastBlockFn>(art->fastEntryPtr)(this, pc))
                {
                    feedbackEngine_.RecordBlockHit(
                        ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64, estimatedBlockCycles);
                    return;
                }
                feedbackEngine_.RecordBlockFallback(
                    ps2x::feedback::BlockDomain::EeBasicBlock, pc, ps2x::feedback::FallbackReason::GuardReject);
            }
        }
    }

    const uint64_t cyclesBefore = m_cpuContext.cycleCount;
    ExecuteBaselineEeBlock(pc);
    const uint64_t execCycles = (m_cpuContext.cycleCount > cyclesBefore)
        ? (m_cpuContext.cycleCount - cyclesBefore) : static_cast<uint64_t>(estimatedBlockCycles);
    if (fbEnabled)
    {
        feedbackEngine_.RecordBlockHit(
            ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64, execCycles);
    }
}
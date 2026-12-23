#include "runtime/vu1/ps2_vu1_core.h"
#include "runtime/vu1/ps2_vu1_safety_guards.h"
#include "runtime/recomp_feedback.h"
#include <cstring>

namespace
{
inline uint64_t ComputeVu1MicroHash64(const uint8_t *vu1CodeMem, uint32_t vu1CodeSize, uint32_t entryPcBytes) noexcept
{
    constexpr uint64_t kFnvOffset = 14695981039346656037ull, kFnvPrime = 1099511628211ull;
    uint64_t h = kFnvOffset ^ static_cast<uint64_t>(entryPcBytes);
    if (vu1CodeMem == nullptr || vu1CodeSize < 8u) return h;
    const uint32_t mask = vu1CodeSize - 1u;
    for (uint32_t i = 0u; i < 8u; ++i)
    {
        uint64_t insn = 0ull;
        const uint32_t off = (entryPcBytes + i * 8u) & mask;
        if (off + 8u <= vu1CodeSize) std::memcpy(&insn, vu1CodeMem + off, sizeof(insn));
        h = (h ^ insn) * kFnvPrime;
    }
    return h;
}
} // namespace

void PS2Vu1Core::ExecuteMicroBlock(uint32_t entryPcBytes, ps2x::feedback::RecompFeedbackEngine *feedbackEngine)
{
    const bool fbEnabled = (feedbackEngine != nullptr && feedbackEngine->IsEnabled());
    const uint32_t vuBlockKey = entryPcBytes & 0x3FF8u;
    const uint64_t vuBlockHash64 = fbEnabled ? ComputeVu1MicroHash64(m_microMem, sizeof(m_microMem), vuBlockKey) : 0ull;

    bool guardRejectedOrFallback = false;
    uint64_t vuCycles = 0ull;

    if (m_enableNativeFastPath)
    {
        if (TryExecuteNativeWithUndoLog(vuBlockKey, vuCycles) == Vu1SafetyGuardResult::Completed)
        {
            if (fbEnabled)
                feedbackEngine->RecordBlockHit(ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey, vuBlockHash64, vuCycles);
            return;
        }
        guardRejectedOrFallback = true;
    }

    vuCycles = ExecuteInterpreterMicroBlock(vuBlockKey);
    if (fbEnabled)
    {
        if (guardRejectedOrFallback)
            feedbackEngine->RecordBlockFallback(ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey, ps2x::feedback::FallbackReason::GuardReject);
        else
            feedbackEngine->RecordBlockHit(ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey, vuBlockHash64, vuCycles);
    }
}
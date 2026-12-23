// === PATCH TARGET A: ps2xRuntime/include/ps2_runtime.h (class PS2Runtime public/private 增补) ===
#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"

// 在 class PS2Runtime 的 public: 区域增补：
    inline bool hasPendingRecompSafepoint() const noexcept
    {
        return m_eeSafepoint.hasUrgentEvent();
    }

    // 返回 true 表示调用函数必须立刻 return 交还给 EeScheduler/中央调度器
    bool handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles);

    inline ps2x::ee::EeSafepointControl &eeSafepointControl() noexcept
    {
        return m_eeSafepoint;
    }

// 在 class PS2Runtime 的 private: 区域增补：
    ps2x::ee::EeSafepointControl m_eeSafepoint{};
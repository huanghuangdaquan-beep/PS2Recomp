// === 插入位置 1：ps2xRuntime/include/ps2_runtime.h 头文件 include 区 ===
#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"

// === 插入位置 2：class PS2Runtime public: 区域尾部 ===
    inline bool hasPendingRecompSafepoint() const noexcept
    {
        return m_eeSafepoint.hasUrgentEvent();
    }

    // 返回 true 表示当前重编译函数必须立即 return 交还 EeScheduler/中央调度器
    bool handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles);

    inline ps2x::ee::EeSafepointControl &eeSafepointControl() noexcept
    {
        return m_eeSafepoint;
    }

// === 插入位置 3：class PS2Runtime private: 区域尾部 ===
    ps2x::ee::EeSafepointControl m_eeSafepoint{};
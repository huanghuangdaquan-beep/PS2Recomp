// === PATCH TARGET: ps2xRuntime/src/lib/ps2_runtime.cpp (初始化末尾接入离线自检熔断检查) ===
#include "runtime/recomp_selfcheck.h"

namespace
{
ps2x::selfcheck::SelfCheckKillSwitch g_recompSelfCheckKillSwitch{};
}

// 在 PS2Runtime::initialize(...) 末尾插入：
{
    const auto scCfg = ps2x::selfcheck::LoadSelfCheckConfigOnce();
    if (scCfg.enabled && g_recompSelfCheckKillSwitch.isTripped())
    {
        // 若离线自检曾触发熔断，立即抬升安全点强制回退标志，确保整机退回精确基线
        m_eeSafepoint.raiseFlag(ps2x::ee::kSafepointForceFallback);
    }
}
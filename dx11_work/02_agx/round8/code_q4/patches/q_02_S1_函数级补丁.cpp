// === 插入位置 1：ps2xRuntime/src/lib/ps2_runtime.cpp 顶部 include 区 ===
#include "runtime/recomp_selfcheck.h"

// === 插入位置 2：PS2Runtime::initialize(...) 末尾 ===
    // 绑定全局自检熔断器：若离线或运行期已熔断，立刻抬升 kSafepointForceFallback
    ps2x::selfcheck::GlobalSelfCheckKillSwitch().bindEeSafepoint(&m_eeSafepoint);

// === 插入位置 3：PS2Runtime::~PS2Runtime() 开头 ===
    // 析构前解绑，防止进程退出期静态对象访问悬空指针
    ps2x::selfcheck::GlobalSelfCheckKillSwitch().bindEeSafepoint(nullptr);

// === 插入位置 4：ps2xRuntime/src/lib/ps2_runtime.cpp 中央调度函数之后（S1 骨架版） ===
bool PS2Runtime::handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles)
{
    (void)rdram;
    (void)ctx;
    (void)accumulatedCycles;
    // S1 仅提供地基：若全局熔断器已触发则返回 true 强制交还，否则返回 false 零介入
    return ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped();
}
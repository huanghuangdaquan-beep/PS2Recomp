#include "runtime/ee_scheduler.h"
#include "runtime/ps2_runtime.h"
#include "runtime/recomp_feedback.h"

uint32_t EeScheduler::RunSliceCheckpoint(PS2Runtime *runtime, uint32_t defaultSliceBudget) noexcept
{
    if (runtime == nullptr) return defaultSliceBudget;
    auto &fb = runtime->FeedbackEngine();
    if (!fb.IsEnabled()) return defaultSliceBudget; // 关闭时零额外调用

    // 模拟线程安全点：提交后台提升产物 + 推进衰减与热点派发
    (void)fb.OnEmulationSafepoint();

    const uint32_t hotBudget = fb.CurrentHotState().eeSliceBudget;
    return (hotBudget >= 256u && hotBudget <= 4096u) ? hotBudget : defaultSliceBudget;
}
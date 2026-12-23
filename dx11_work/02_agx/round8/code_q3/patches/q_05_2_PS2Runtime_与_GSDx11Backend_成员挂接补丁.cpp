// gs_dx11_backend.cpp
#include "runtime/recomp_feedback.h"

void GSDx11Backend::AttachFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept
{
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    feedbackEngine_ = engine;
    runtimeSameStateBatching_ = cfg_.sameStateBatching;
    runtimeBatchMaxPrims_ = cfg_.batchMaxPrims;
    runtimeRegionPresentPull_ = cfg_.regionPresentPull;
    runtimeAsyncPull_ = cfg_.enableCompare ? false : cfg_.asyncPull;
}

// 落点：GSDx11Backend::OnDeviceLostLocked() 粘性设备丢失永久回退 CPU 路径
void GSDx11Backend::OnDeviceLostLocked(const char *reason)
{
    deviceLost_ = true;
    runtimeSameStateBatching_ = false;
    runtimeAsyncPull_ = false;
    if (feedbackEngine_ != nullptr && feedbackEngine_->IsEnabled())
        feedbackEngine_->NotifyDeviceLost();
    (void)reason;
}
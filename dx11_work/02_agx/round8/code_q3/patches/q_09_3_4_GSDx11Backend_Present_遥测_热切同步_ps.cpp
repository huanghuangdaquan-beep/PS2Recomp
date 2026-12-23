#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/recomp_feedback.h"
#include <chrono>

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    PresentationFrame frame = PresentInternalLocked(request);

    if (feedbackEngine_ != nullptr && feedbackEngine_->IsEnabled())
    {
        const auto nowUs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
        const float frameTimeMs = (lastPresentTimeUs_ > 0ull && nowUs > lastPresentTimeUs_)
            ? static_cast<float>(nowUs - lastPresentTimeUs_) * 0.001f : 16.667f;
        lastPresentTimeUs_ = nowUs;

        ps2x::feedback::FrameTelemetrySample sample{};
        sample.frameIndex = ++frameIndex_;
        sample.timestampUs = nowUs;
        sample.frameTimeMs = frameTimeMs;
        sample.gsPrims = framePrimCount_;
        sample.gsDraws = frameDrawCount_;
        sample.gsUploadBytes = frameUploadBytes_;
        sample.gsReadbackBytes = frameReadbackBytes_;
        sample.fallbackCount = frameFallbackCount_;
        sample.backendChoice = deviceLost_ ? 0u : 1u;
        feedbackEngine_->RecordFrameAndTick(sample);

        framePrimCount_ = frameDrawCount_ = frameUploadBytes_ = frameReadbackBytes_ = frameFallbackCount_ = 0u;

        // 帧边界安全同步白名单开关；compare 模式与 deviceLost_ 下双重护栏不放宽 asyncPull
        if (!deviceLost_)
        {
            const auto hs = feedbackEngine_->CurrentHotState();
            runtimeSameStateBatching_ = cfg_.useBatcherV2 ? false : hs.sameStateBatching;
            runtimeBatchMaxPrims_ = hs.batchMaxPrims;
            runtimeRegionPresentPull_ = cfg_.enableCompare ? false : hs.regionPresentPull;
            runtimeAsyncPull_ = cfg_.enableCompare ? false : hs.asyncPull;
        }
    }
    return frame;
}
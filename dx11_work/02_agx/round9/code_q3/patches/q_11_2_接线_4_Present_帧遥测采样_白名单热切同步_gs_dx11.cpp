// 落点：ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
#include "runtime/recomp_feedback.h"
#include <algorithm>
#include <chrono>

void GSDx11Backend::SetFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine,
                                      EeSliceSyncFn eeSliceSync) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    feedback_ = engine;
    eeSliceSyncFn_ = std::move(eeSliceSync);
    feedbackFrameIndex_ = 0ull;
    prevSampleTimestampUs_ = 0ull;
    prevAcceptedCount_ = acceptedCount_;
    prevFallbackCount_ = fallbackCount_;
    frameDrawCalls_ = 0ull;
    frameUploadBytes_ = 0ull;
}

void GSDx11Backend::SampleTelemetryAndSyncHotSwitchLocked() noexcept
{
    if (feedback_ == nullptr || !feedback_->IsEnabled())
    {
        return;
    }

    // 仅在反馈总闸开启时调用时钟，关闭路径零 QPC
    const auto nowUs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
    const float frameMs = (prevSampleTimestampUs_ != 0ull && nowUs > prevSampleTimestampUs_)
                              ? static_cast<float>(nowUs - prevSampleTimestampUs_) * 0.001f
                              : 16.667f;
    prevSampleTimestampUs_ = nowUs;

    ps2x::feedback::FrameTelemetrySample sample{};
    sample.frameIndex = ++feedbackFrameIndex_;
    sample.timestampUs = nowUs;
    sample.frameTimeMs = frameMs;
    sample.gsPrims = static_cast<uint32_t>(
        std::min<uint64_t>(acceptedCount_ - prevAcceptedCount_, 0xFFFFFFFFull));
    sample.gsDraws = static_cast<uint32_t>(std::min<uint64_t>(frameDrawCalls_, 0xFFFFFFFFull));
    sample.gsUploadBytes = static_cast<uint32_t>(std::min<uint64_t>(frameUploadBytes_, 0xFFFFFFFFull));
    sample.fallbackCount = static_cast<uint32_t>(
        std::min<uint64_t>(fallbackCount_ - prevFallbackCount_, 0xFFFFFFFFull));
    sample.backendChoice = (dxReady_ && !deviceLost_) ? 1u : 0u;

    prevAcceptedCount_ = acceptedCount_;
    prevFallbackCount_ = fallbackCount_;
    frameDrawCalls_ = 0ull;
    frameUploadBytes_ = 0ull;

    // 写入帧环形缓冲；窗口边界异步触发后台热点评估与白名单决策
    feedback_->RecordFrameAndTick(sample);

    // 仅同步白名单可热切项；BackendSwitch/EnableHwRt/EnableCpuAsync/RingBytesResize/
    // ShaderSemanticsSwitch 由决策层 TryApplyHotSwitch 直接拒绝，此处绝不触碰
    const ps2x::feedback::HotSwitchableState &hs = feedback_->CurrentHotState();

    config_.sameStateBatching = hs.sameStateBatching;
    config_.batchMaxPrims = std::clamp(hs.batchMaxPrims, 16u, 4096u);
    config_.regionPresentPull = hs.regionPresentPull;

    // 互斥约束 1：compare 模式强制同步回读，禁止热切打开 asyncPull
    config_.asyncPull = config_.enableCompare ? false : hs.asyncPull;

    // 互斥约束 2：V2 batcher 子开关强依赖主开关 useBatcherV2 且实例就绪
    if (config_.useBatcherV2 && batcherV2Ready_ && batcherV2_)
    {
        config_.batcherV2MaxPrims = std::clamp(hs.batcherV2MaxPrims, 16u, 4096u);
    }

    // 异步下发 eeSliceBudget 至 EeScheduler，在下次安全点生效，零锁竞争
    if (eeSliceSyncFn_)
    {
        eeSliceSyncFn_(std::clamp(hs.eeSliceBudget, 256u, 4096u));
    }
}

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        if (vram_)
        {
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");
            if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
            {
                const bool ok = useAsyncPull
                                    ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                    : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                if (!ok) OnDeviceLost("Present hwrt resolve lost");
            }
            if (!useAsyncPull && !config_.regionPresentPull &&
                !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty() &&
                (!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight()))
            {
                gpuWroteSinceSync_ = false;
            }
        }
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
    }

    // 帧边界采样与白名单热切同步（关闭时 feedback_==nullptr，单次判空跳过）
    if (feedback_ != nullptr)
    {
        SampleTelemetryAndSyncHotSwitchLocked();
    }

    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}
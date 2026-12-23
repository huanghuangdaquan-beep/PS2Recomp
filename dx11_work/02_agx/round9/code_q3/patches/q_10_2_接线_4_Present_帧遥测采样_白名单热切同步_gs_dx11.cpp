namespace ps2x::feedback
{
    class RecompFeedbackEngine;
}

// 在 class GSDx11Backend public 区域新增：
public:
    using EeSliceSyncFn = std::function<void(uint32_t)>;
    void SetFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine,
                           EeSliceSyncFn eeSliceSync = nullptr) noexcept;

// 在 class GSDx11Backend private 区域新增：
private:
    void SampleTelemetryAndSyncHotSwitchLocked() noexcept;

    ps2x::feedback::RecompFeedbackEngine *feedback_ = nullptr; // 关闭时恒为 nullptr，零 QPC
    EeSliceSyncFn eeSliceSyncFn_;
    uint64_t feedbackFrameIndex_ = 0ull;
    uint64_t prevSampleTimestampUs_ = 0ull;
    uint64_t prevAcceptedCount_ = 0ull;
    uint64_t prevFallbackCount_ = 0ull;
    uint64_t frameDrawCalls_ = 0ull;
    uint64_t frameUploadBytes_ = 0ull;
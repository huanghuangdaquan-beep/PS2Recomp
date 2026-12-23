// gs_dx11_backend.h 前置声明 + class GSDx11Backend 成员：
namespace ps2x::feedback { class RecompFeedbackEngine; }

// public 非虚注入接口：
void AttachFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept;

// private 成员：
ps2x::feedback::RecompFeedbackEngine *feedbackEngine_ = nullptr;
bool runtimeSameStateBatching_ = false;
uint32_t runtimeBatchMaxPrims_ = 256u;
bool runtimeRegionPresentPull_ = true;
bool runtimeAsyncPull_ = false;
uint64_t frameIndex_ = 0ull;
uint64_t lastPresentTimeUs_ = 0ull;
uint32_t framePrimCount_ = 0u;
uint32_t frameDrawCount_ = 0u;
uint32_t frameUploadBytes_ = 0u;
uint32_t frameReadbackBytes_ = 0u;
uint32_t frameFallbackCount_ = 0u;
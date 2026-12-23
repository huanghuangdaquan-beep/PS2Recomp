#include "runtime/recomp_feedback.h"
#include "runtime/recomp_l3_specializer.h"

// class PS2Runtime public 区域：
ps2x::feedback::RecompFeedbackEngine &FeedbackEngine() noexcept { return feedbackEngine_; }
const ps2x::feedback::RecompFeedbackEngine &FeedbackEngine() const noexcept { return feedbackEngine_; }
void InitializeFeedbackSubsystem(uint64_t codeImageHash64, class GSDx11Backend *dx11Backend);
void ResetFeedbackSubsystem(uint64_t newCodeImageHash64);
void ShutdownFeedbackSubsystem(class GSDx11Backend *dx11Backend);

// class PS2Runtime private 区域（值成员，默认关内部零大块分配）：
ps2x::feedback::RecompFeedbackEngine feedbackEngine_{};
ps2x::feedback::L3Specializer l3Specializer_{};
uint64_t loadedCodeImageHash64_ = 0ull;
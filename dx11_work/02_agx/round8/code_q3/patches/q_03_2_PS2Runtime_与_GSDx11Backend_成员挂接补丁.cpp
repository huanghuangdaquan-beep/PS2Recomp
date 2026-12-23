#include "runtime/ps2_runtime.h"
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"

void PS2Runtime::InitializeFeedbackSubsystem(uint64_t codeImageHash64, GSDx11Backend *dx11Backend)
{
    loadedCodeImageHash64_ = codeImageHash64;
    // env 唯一读取落点
    const RecompFeedbackConfig &fbCfg = LoadRecompFeedbackConfigFromEnv();
    const GSDx11Config &gsCfg = LoadGSDx11ConfigFromEnv();

    ps2x::feedback::PromotionBuilderFn builder = nullptr;
    if (fbCfg.enable && fbCfg.enableHotPromotion && fbCfg.enableL3Specializer)
    {
        l3Specializer_.Configure(this, fbCfg);
        builder = [this](const ps2x::feedback::PromotionRequest &req) {
            return l3Specializer_.BuildArtifact(req);
        };
    }

    feedbackEngine_.Initialize(fbCfg, gsCfg, loadedCodeImageHash64_, std::move(builder));
    if (dx11Backend != nullptr) dx11Backend->AttachFeedbackEngine(&feedbackEngine_);
}

void PS2Runtime::ResetFeedbackSubsystem(uint64_t newCodeImageHash64)
{
    loadedCodeImageHash64_ = newCodeImageHash64;
    if (feedbackEngine_.IsEnabled()) feedbackEngine_.Reset(loadedCodeImageHash64_);
}

void PS2Runtime::ShutdownFeedbackSubsystem(GSDx11Backend *dx11Backend)
{
    // 严格顺序：先摘除 GS 观察指针，再停止后台线程与释放引擎存储
    if (dx11Backend != nullptr) dx11Backend->AttachFeedbackEngine(nullptr);
    feedbackEngine_.Shutdown();
}
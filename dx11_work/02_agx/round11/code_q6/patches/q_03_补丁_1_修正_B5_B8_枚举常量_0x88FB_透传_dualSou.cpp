// 替换 ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 中 EvaluateGlBatch 的签名与第 5 节：
GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch,
                               bool dualSourceActive) noexcept
{
    // ... 第 1-4 节与 HEAD 完全一致，此处衔接第 5 节 ...
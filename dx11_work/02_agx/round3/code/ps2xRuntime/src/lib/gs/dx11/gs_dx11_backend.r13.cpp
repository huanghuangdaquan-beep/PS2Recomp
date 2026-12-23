// === 完整替换块：PrepareEvalContext（替换原第 179 行 `ctx.enableHwBlend = false;`） ===
// 需在 GSDx11Config 中新增默认 OFF 的两项配置：
//   bool enableHwBlend = false; // 环境变量 PS2X_DX11_HW_BLEND=1 开启
//   bool enableHwDepth = false; // 环境变量 PS2X_DX11_HW_DEPTH=1 开启
// 并在 GSDx11Backend 中持有：
//   ps2x::gs::dx11::GSDx11BlendDepthDiagCounters blendDepthDiag_{};
//   ps2x::gs::dx11::GSDx11DepthConvention activeDepthConvention_ =
//       ps2x::gs::dx11::GSDx11DepthConvention::Unnormalized_NotReady;

void GSDx11Backend::PopulateBlendDepthEvalContextLocked(GSDx11EvalContext &ctx,
                                                        bool usingHwRtPath,
                                                        bool hasValidDsv,
                                                        bool zOverlapsColorTarget) noexcept
{
    ctx.usingHwRtPath = usingHwRtPath;
    ctx.hasValidDsv = hasValidDsv;
    ctx.zOverlapsColorTarget = zOverlapsColorTarget;

    // 混合放开走配置 + 能力探测（新路径默认 OFF；双源能力由 Device 实测，不硬假设）。
    ctx.enableHwBlend = cfg_.enableHwBlend && usingHwRtPath;
    ctx.supportsDualSourceBlend = shaders_ ? shaders_->SupportsDualSourceBlend() : false;

    // 深度门放宽走配置 + 真实归一化深度前提（未完成 0..1 归一化与反深度约定前保持 Unnormalized_NotReady）。
    ctx.enableHwDepth = cfg_.enableHwDepth && usingHwRtPath && hasValidDsv;
    ctx.depthConvention = activeDepthConvention_;

    ctx.diagEnabled = cfg_.diagEnabled;
    ctx.diagCounters = cfg_.diagEnabled ? &blendDepthDiag_ : nullptr;
}

// === 在批次 Draw 前调用（HW_RT 路径），将评估得到的 blendMapping / depthMapping 绑定到 OM ===
bool GSDx11Backend::BindBlendAndDepthForBatchLocked(
    const ps2x::gs::dx11::GSDx11BlendMapping &blendMap,
    const ps2x::gs::dx11::GSDx11DepthMapping &depthMap) noexcept
{
    if (!device_ || !device_->Device() || !device_->Context() || !shaders_)
        return false;
    return shaders_->BindBlendAndDepthState(
        device_->Device(), device_->Context(), blendMap, depthMap);
}
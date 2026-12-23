// 插入位置：Present() 末尾，完成本帧呈现后写入遥测并安全同步白名单热切状态
if (feedbackEngine_ != nullptr && feedbackEngine_->IsEnabled())
{
    ps2x::feedback::FrameTelemetrySample sample{};
    sample.frameIndex = frameIndex_;
    sample.timestampUs = frameEndTimestampUs;
    sample.frameTimeMs = frameTimeMs;
    sample.gsPrims = framePrimCount_;
    sample.gsDraws = frameDrawCount_;
    sample.gsUploadBytes = frameUploadBytes_;
    sample.gsReadbackBytes = frameReadbackBytes_;
    sample.fallbackCount = frameFallbackCount_;
    sample.backendChoice = static_cast<uint8_t>(cfg_.backend);
    feedbackEngine_->RecordFrameAndTick(sample);

    // 帧边界安全同步像素不变热切开关（compare 模式下已由控制器保证禁用 asyncPull）
    const auto &hs = feedbackEngine_->CurrentHotState();
    runtimeSameStateBatching_ = hs.sameStateBatching;
    runtimeBatchMaxPrims_ = hs.batchMaxPrims;
    runtimeRegionPresentPull_ = hs.regionPresentPull;
    runtimeAsyncPull_ = hs.asyncPull;
}
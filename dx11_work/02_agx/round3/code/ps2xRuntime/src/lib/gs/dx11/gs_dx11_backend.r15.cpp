// === 完整落盘函数块：统计初始化、累加、复位、查询与 Present 定期日志输出 ===
// 1. 在 GSDx11Backend::Initialize 开头调用：
//      stats_.Configure(ps2x::gs::dx11::LoadDx11DebugStatsConfigFromEnv());
//      stats_.Reset();
// 2. 在 GSDx11Backend::Reset 中调用：
//      stats_.Reset();
//      framePacing_.Reset();

ps2x::gs::dx11::GSDx11StatsSnapshot GSDx11Backend::GetStatsSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return stats_.Snapshot();
}

void GSDx11Backend::ResetStats()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    stats_.Reset();
    framePacing_.Reset();
}

bool GSDx11Backend::IsDebugStatsEnabled() const noexcept
{
    return stats_.IsEnabled();
}

// === Submit 计数接入点（严格只读记录，不改变任何放行或回退分支） ===
// (a) 设备未就绪 / 设备丢失分支（原 backend.cpp 206 行）：
//       stats_.RecordFallbackDeviceUnready();
// (b) hwEvaluate 拒绝分支（原 backend.cpp 221-223 行）：
//       stats_.RecordFallbackStateRejected(static_cast<uint8_t>(evalResult.reason));
// (c) hwEvaluate 放行分支（原 backend.cpp 240 行）：
//       stats_.RecordAccepted();
// (d) FlushMergedBatchLocked 实际发出 GPU Draw 时：
//       stats_.RecordSubmittedBatch(batchPrimCount);
// (e) 顶点/常量环缓冲溢出切 spill 或强制 flush 时：
//       stats_.RecordRingOverflow();
// (f) 整批因状态冲突/溢出失败/设备丢失退回 CPU 时：
//       stats_.RecordFallbackBatch();

// === Present 尾部统计输出钩子（紧跟在 framePacing_.RecordAfterHarvest(...) 之后） ===
void GSDx11Backend::EmitDebugStatsOnPresentLocked() noexcept
{
    // E.10: 关闭时仅 1 次 bool 读 + 预测分支，零排序、零格式化、零 I/O。
    if (!stats_.IsEnabled())
        return;

    const ps2x::gs::dx11::GSDx11FramePacingSummary pacing = framePacing_.ComputeSummary();
    stats_.OnPresentCompleted(
        pacing.hostPresentCount,
        pacing.guestFlipCount,
        pacing.guestP95Ms,
        pacing.guestP99Ms,
        pacing.guestWorstMs,
        pacing.hostP95Ms,
        pacing.hostP99Ms,
        pacing.hostWorstMs);
}
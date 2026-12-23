void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    depthDsvDirty_ = false;
    ++vramWriteEpoch_;
    if (batcherV2_) { batcherV2_->ClearPending(); batcherV2_->EndFrame(); }
    if (cpu_) cpu_->Reset();

    // 粘性 deviceLost_ 口径：设备已丢失时不在此处强行复活，维持 CPU 接管
    if (dxReady_ && !deviceLost_)
    {
        if (clutState_) clutState_->Reset();
        if (nonIndexedTex_) nonIndexedTex_->Reset();
        if (depthTarget_) depthTarget_->Reset();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
}
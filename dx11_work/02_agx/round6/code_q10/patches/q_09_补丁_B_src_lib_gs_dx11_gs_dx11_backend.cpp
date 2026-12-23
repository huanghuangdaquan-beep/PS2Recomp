void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
    if (cpu_) cpu_->TextureFlush();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        // PushGpu 前若存在未 resolve 的 HW_RT 脏目标，先同步落盘并显式推送，避免 gpuBuf_ 丢失 RTV 像素
        if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
        {
            (void)TransitionHwRtToUav("TextureFlushPush");
        }
        else
        {
            vram_->PushGpu();
            if (hwRtResolve_) hwRtResolve_->InvalidateActiveTarget();
        }
    }
}
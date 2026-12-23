// 落点 4d：TextureFlush()（完整函数替换）
void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    InvalidateAllVramCachesLocked();
    if (cpu_) cpu_->TextureFlush();
    // 同步 CPU 侧最新纹理上传至 GPU VRAM 副本
    if (vram_ && dxReady_ && !deviceLost_) vram_->PushGpu();
}
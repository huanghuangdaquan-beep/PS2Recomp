// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h (public 区域替换) ===
    // 双 PBO + GLsync 异步显示矩形读回（Present 专用，避免每帧 4 MiB 回拷）
    bool SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height);
    bool TryHarvestPresentReadback(bool allowBlockingWait,
                                   uint32_t sourceFbp,
                                   uint32_t &outWidth,
                                   uint32_t &outHeight,
                                   std::vector<uint8_t> &outRgbaPixels,
                                   bool *outCrossSourceDiscarded = nullptr);
    // 切换至 Path A / Path B 时销毁全部在途 PBO fence，防止跨路径 fence 泄漏与旧槽回灌
    void DiscardPendingPresentReadbacks() noexcept;
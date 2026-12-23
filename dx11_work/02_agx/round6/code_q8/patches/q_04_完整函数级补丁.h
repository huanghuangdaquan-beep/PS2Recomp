struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;

    // 独立于颜色 rtDirtyPages 的深度脏页集与脏矩形
    GSGlPageSet zDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
};

// 在 GSGlVram public 区新增：
    void MarkRtDepthDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;
    void DetachDepthAttachment(GSGlRenderTarget &rt) noexcept;

// 在 GSGlVram private 区新增：
    void ResolveDepthSlotToHost(GSGlRenderTarget &rt, GSGlDepthSlot &slot);
    void ResolveAllDirtyDepthSlotsForRt(GSGlRenderTarget &rt);
    void EncodeFloatDepthRectToHostVram(const GSGlRenderTarget &rt,
                                        const GSGlDepthSlot &slot,
                                        uint32_t x0,
                                        uint32_t y0,
                                        uint32_t w,
                                        uint32_t h,
                                        const float *depthPixels);

    // 与颜色 gpuNewer_ 分离的深度 GPU 脏页集
    GSGlPageSet gpuDepthNewer_{};
    mutable std::vector<float> scratchDepth_;
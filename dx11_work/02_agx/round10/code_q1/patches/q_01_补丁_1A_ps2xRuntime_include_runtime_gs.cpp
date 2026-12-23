// 插入位置：gs_dx11_backend.h，SampleTelemetryAndSyncHotSwitchLocked() 声明之后
    // Q5-①：DSV 脏槽回读与全缓存失效统一入口（遵循现有 fence/PullGpu 同步口径，不新增独立线程）
    bool ResolveDepthSlotsIfDirtyLocked() const noexcept;
    void InvalidateAllVramCachesLocked() noexcept;
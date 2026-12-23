// S3 VU1 native 嵌套 Pimpl：在 ps2_vu1_core.cpp 定义，避免与 ps2_vu1_native_blocks.h 循环包含；
    // PS2X_VU1_NATIVE=0 时恒为 nullptr，零 512KB 块缓存内存占用
    struct NativeState;
    std::unique_ptr<NativeState> m_native;
    uint64_t m_microCodeGeneration = 0ull; // 最近观测的微码代次，变更时全表失效 m_nativeBlockCache
    uint8_t *m_vuData = nullptr;           // 与 m_activeVuData 同步的 16KB VU 数据区指针

    bool hasPendingFmacOrDivOrEfuPipeline() const noexcept;
    bool hasPendingXgkick() const noexcept;
    NativeState &ensureNativeState();
    bool tryExecuteNativeBlock(uint8_t *vuCode,
                               uint32_t codeSize,
                               uint8_t *vuData,
                               uint32_t dataSize,
                               GS &gs,
                               PS2Memory *memory,
                               uint64_t budgetEnd);
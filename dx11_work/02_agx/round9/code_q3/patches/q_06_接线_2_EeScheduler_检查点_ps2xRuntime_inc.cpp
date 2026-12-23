// 在 class EeScheduler public 区域新增：
public:
    void setFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept;
    void setPendingFeedbackSliceBudget(uint32_t budget) noexcept;
    void markSmcDirty() noexcept;

// 在 class EeScheduler private 区域新增：
private:
    ps2x::feedback::RecompFeedbackEngine *m_feedback = nullptr; // 关闭时为 nullptr，热路径仅单次判空
    std::atomic<uint32_t> m_pendingSliceBudget{1024u};          // 由 Present 线程写入，仅在安全点/renewTimeSlice 锁存
    uint32_t m_activeSliceBudget = 1024u;
    uint32_t m_sliceBudgetRemaining = 1024u;
    uint32_t m_sliceEntryCop0Status = 0u;                       // 进入客机函数前的 COP0 Status 快照
    std::atomic<bool> m_smcDirty{false};                        // 代码自修改/DMA 覆写代码区脏标记
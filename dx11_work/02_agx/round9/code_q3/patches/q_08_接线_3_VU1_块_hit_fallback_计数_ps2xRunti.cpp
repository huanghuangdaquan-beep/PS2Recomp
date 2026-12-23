// 在 ps2_vu1.h 顶部前向声明：
namespace ps2x::feedback
{
    class RecompFeedbackEngine;
}

// 在 class VU1Interpreter public 区域新增：
public:
    struct Vu1FeedbackStats
    {
        uint64_t fastPathHits = 0ull;         // 命中已提升快路径并成功提交
        uint64_t guardRejects = 0ull;         // 管线未排空或 E.12 入口守卫拒绝
        uint64_t interpreterFallbacks = 0ull; // 回退精确解释器执行（未提升或快路径 bailout）
        uint64_t kicks = 0ull;                // VU1 微程序启动/恢复次数
        uint64_t stalls = 0ull;               // 精确解释器管线停顿次数
    };

    // 预留的 VU1 特化快路径函数签名（L3 启用时由 PromotedArtifact::fastEntryPtr 承载）
    using Vu1FastBlockFn = bool (*)(VU1State &state,
                                    uint8_t *vuData,
                                    uint32_t dataSize,
                                    GS &gs,
                                    PS2Memory *memory,
                                    uint32_t maxCycles,
                                    uint64_t &outCycles);

    void setFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept { m_feedback = engine; }
    const Vu1FeedbackStats &feedbackStats() const noexcept { return m_feedbackStats; }

// 在 class VU1Interpreter private 区域新增：
private:
    ps2x::feedback::RecompFeedbackEngine *m_feedback = nullptr;
    Vu1FeedbackStats m_feedbackStats{};
    uint64_t m_lastVu1FeedbackCodeGen = 0ull;
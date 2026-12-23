// 在 class PS2Runtime 顶部（namespace 外部）前向声明：
namespace ps2x::feedback
{
    class RecompFeedbackEngine;
}

// 在 class PS2Runtime public 区域新增：
public:
    // 获取运行期反馈引擎指针（总闸 PS2X_FEEDBACK_ENABLE=0 时恒为 nullptr，热路径仅单次判空）
    ps2x::feedback::RecompFeedbackEngine *feedbackEngine() noexcept { return m_feedbackEngine.get(); }
    const ps2x::feedback::RecompFeedbackEngine *feedbackEngine() const noexcept { return m_feedbackEngine.get(); }
    uint64_t codeImageHash64() const noexcept { return m_codeImageHash64; }
    void initializeFeedbackEngineIfEnabled(const struct GSDx11Config &gsStaticCfg);
    void shutdownFeedbackEngine() noexcept;
    void notifyEeCodeModified() noexcept;

// 在 class PS2Runtime private 区域新增：
private:
    std::unique_ptr<ps2x::feedback::RecompFeedbackEngine> m_feedbackEngine;
    uint64_t m_codeImageHash64 = 0ull;
    std::atomic<uint64_t> m_eeDispatchCounter{0ull}; // 仅反馈开启时按块累加，供 Present 帧采样消费
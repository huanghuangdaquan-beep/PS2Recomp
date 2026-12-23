// 落点 1：ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h（public 诊断只读接口，与 FallbackCount 并列）
    uint64_t RejectCount(GSDx11RejectReason reason) const noexcept
    {
        const size_t idx = static_cast<size_t>(reason);
        return idx < rejectCounts_.size() ? rejectCounts_[idx] : 0ull;
    }

// 落点 2：ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h（private 成员，确保容量覆盖 UnsupportedC16Layout）
    static constexpr size_t kRejectReasonCount =
        static_cast<size_t>(GSDx11RejectReason::UnsupportedC16Layout) + 1u;
    std::array<uint64_t, kRejectReasonCount> rejectCounts_{};

// 落点 3：ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
// 在 Submit() 构造 GSDx11EvalContext evalCtx 处（紧跟 evalCtx.enableZ32Depth = cfg_.enableZ32Depth; 之后）：
    evalCtx.enableZ32Depth = cfg_.enableZ32Depth;
    // 默认 false 时由 hwEvaluate 返回 UnsupportedC16Layout，触发既有 CPU 回退分支
    evalCtx.enableSwizzleC16 = cfg_.enableSwizzleC16;

// 在 Submit() 判定 !evalRes.accepted 的回退分支中（紧跟 ++fallbackCount_; 之后）：
    const size_t rIdx = static_cast<size_t>(evalRes.reason);
    if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
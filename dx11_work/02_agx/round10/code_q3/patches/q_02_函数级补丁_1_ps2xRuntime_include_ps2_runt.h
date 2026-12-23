RecompiledFunction resolveSchedulerFunction(const R5900Context &ctx, bool *outUsedPromoted = nullptr);
    bool isEeFastDispatchActive() const noexcept;
    ps2x::ee::EeFastDispatchTable &fastDispatchTable() noexcept { return m_fastDispatchTable; }
    const ps2x::ee::EeFastDispatchTable &fastDispatchTable() const noexcept { return m_fastDispatchTable; }
// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h（在 class GSGlVram private 区域新增）
void StampPageWriteEpochs(const GSGlPageSet &pages, uint64_t epoch) noexcept;
uint64_t MaxPageWriteEpoch(const GSGlPageSet &pages) const noexcept;

// 在 hostWriteEpoch_ 下方新增：
std::array<uint64_t, kGsTotalPages> pageWriteEpoch_{};
uint64_t texFlushEpoch_ = 0u;
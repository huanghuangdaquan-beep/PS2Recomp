namespace ps2x::gs::cpu
{
class GSCpuDirtyPresentCache;
using FillCt32Span32Fn = void (*)(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept;
using BlendLinearRgba8Span32Fn = void (*)(uint8_t *dstRgba,
                                          const uint8_t *srcRgba,
                                          uint32_t pixelCount,
                                          uint8_t factor,
                                          bool preserveDstAlpha) noexcept;
} // namespace ps2x::gs::cpu

// 类成员区：
    bool m_cpuAvx2 = false;
    ps2x::gs::cpu::FillCt32Span32Fn m_fillCt32Span32 = nullptr;
    ps2x::gs::cpu::BlendLinearRgba8Span32Fn m_blendLinearRgba8Span32 = nullptr;
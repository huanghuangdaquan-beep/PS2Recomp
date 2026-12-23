// gs_gl_state.h 完整替换 enum class GSGlAlphaKind 与 MapGsAlphaBlend 声明：
enum class GSGlAlphaKind : uint8_t
{
    Disabled = 0,
    SrcAlphaInvSrcAlpha = 1, // (Cs - Cd) * As + Cd
    AdditiveSrcAlpha = 2,    // Cs * As + Cd
    FixAlphaBlend = 3,       // (Cs - Cd) * FIX + Cd
    AdditiveFixAlpha = 4,    // Cs * FIX + Cd
    ReverseSubSrcAlpha = 5,  // Cd - Cs * As
    ReverseSubFixAlpha = 6,  // Cd - Cs * FIX
    InvSrcAlphaBlend = 7,    // (Cd - Cs) * As + Cs
    InvFixAlphaBlend = 8,    // (Cd - Cs) * FIX + Cs
    MulSrcAlpha = 9,         // Cs * As
    MulFixAlpha = 10,        // Cs * FIX
    CopySrc = 11,            // Cs (A == B, D == 0)
    KeepDst = 12,            // Cd (A == B, D == 1)
    ZeroOut = 13,            // 0  (A == B, D == 2)
    Unsupported = 255,
};

GSGlBlendMapping MapGsAlphaBlend(bool abe,
                                 const GSGlDecodedAlpha &alpha,
                                 bool enableExpandedGpuAbe = false,
                                 bool useDualSource = false) noexcept;
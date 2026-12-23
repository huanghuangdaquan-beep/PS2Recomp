// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h
// 修改 MapGsAlphaBlend 声明（保留默认参数兼容旧调用）：
GSGlBlendMapping MapGsAlphaBlend(bool abe,
                                 const GSGlDecodedAlpha &alpha,
                                 bool useDualSource = false) noexcept;
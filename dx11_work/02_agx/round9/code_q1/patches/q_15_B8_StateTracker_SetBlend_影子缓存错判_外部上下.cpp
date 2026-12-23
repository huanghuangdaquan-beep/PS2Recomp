// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h（替换 GSGlStateTracker 中 blendValid_ 成员）
    bool blendEnableValid_ = false;
    bool blendParamsValid_ = false;
    bool blendEnabled_ = false;
    GSGlEnum eqRgb_ = 0u;
    GSGlEnum eqAlpha_ = 0u;
    GSGlEnum srcRgb_ = 0u;
    GSGlEnum dstRgb_ = 0u;
    GSGlEnum srcAlpha_ = 0u;
    GSGlEnum dstAlpha_ = 0u;
    float constAlpha_ = -1.0f;
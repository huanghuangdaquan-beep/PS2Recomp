// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h（GSGlStateTracker private 成员，替换原 blendValid_）
    bool blendEnableValid_ = false; // 仅守卫 GL_BLEND 开关状态
    bool blendParamsValid_ = false; // 独立守卫 BlendEquation / BlendFunc / BlendColor 参数
    bool blendEnabled_ = false;
    GSGlEnum eqRgb_ = 0u;
    GSGlEnum eqAlpha_ = 0u;
    GSGlEnum srcRgb_ = 0u;
    GSGlEnum dstRgb_ = 0u;
    GSGlEnum srcAlpha_ = 0u;
    GSGlEnum dstAlpha_ = 0u;
    float constAlpha_ = -1.0f;      // 哨兵初值，杜绝与 FIX=0x80(1.0f) 误判命中
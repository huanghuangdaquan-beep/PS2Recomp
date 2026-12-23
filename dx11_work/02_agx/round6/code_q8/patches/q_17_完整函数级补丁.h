// gs_gl_device.h gs_gl_const 内追加：
inline constexpr GSGlEnum kSrc1Alpha = 0x8589u;
inline constexpr GSGlEnum kOneMinusSrc1Alpha = 0x88FBu;
inline constexpr GSGlEnum kMaxDualSourceDrawBuffers = 0x88FCu;

// gs_gl_device.h struct GSGlCaps 内追加：
    bool hasDualSourceBlend = false;
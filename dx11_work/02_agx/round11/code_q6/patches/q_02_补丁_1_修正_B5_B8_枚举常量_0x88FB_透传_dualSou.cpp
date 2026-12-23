// 替换 ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 第 15-16 行：
constexpr GSGlEnum kGlSrc1Alpha = 0x8589u;
// 修正 B5_B8：0x88FA 是 GL_ONE_MINUS_SRC1_COLOR，导致目的 RGB 按 (1-Cs.rgb) 错乘；
// GL_ONE_MINUS_SRC1_ALPHA 的规范值为 0x88FB。
constexpr GSGlEnum kGlOneMinusSrc1Alpha = 0x88FBu;
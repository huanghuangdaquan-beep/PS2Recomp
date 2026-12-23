// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp (第 17-18 行常量修正) ===
constexpr GSGlEnum kGlSrc1Alpha = 0x8589u;         // GL_SRC1_ALPHA
constexpr GSGlEnum kGlOneMinusSrc1Alpha = 0x88FBu; // GL_ONE_MINUS_SRC1_ALPHA（原 0x88FAu 误为 GL_ONE_MINUS_SRC1_COLOR）
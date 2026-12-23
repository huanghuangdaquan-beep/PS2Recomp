// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [插入 1] 文件顶部 #include 区块（紧接 #include <algorithm> 之后）

#include <bit>
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define PS2X_VU1_HAS_SSE2 1
#else
#define PS2X_VU1_HAS_SSE2 0
#endif
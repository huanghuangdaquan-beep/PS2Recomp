// 落点 1：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp（AcquireRenderTarget 第 2 行）
// 替换原 rtHeight 计算：
const uint32_t rtHeight = std::clamp(AlignUp(std::max(32u, minHeight), 32u), 32u, 1024u);
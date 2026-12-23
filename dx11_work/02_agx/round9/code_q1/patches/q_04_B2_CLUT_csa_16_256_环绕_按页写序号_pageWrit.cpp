// 落点 3：ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.h
// 在 GSGlBatchUniformParams 末尾新增字段：
uint32_t clutCsaOffset = 0u; // (tex0.csa & 0x1Fu) * 16u，供片元 CLUT 256 环绕寻址
// 在 GSGlUniformLocs 末尾新增：
GSGlInt uClutOffset = -1;
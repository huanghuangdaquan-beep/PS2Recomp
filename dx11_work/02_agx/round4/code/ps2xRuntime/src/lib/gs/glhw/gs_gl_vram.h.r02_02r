// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h 替换 GSGlDepthSlot 结构体
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;
    // 追踪 GPU 写入该深度槽的脏页与脏矩形，用于槽淘汰或 host 读回前按需回写
    GSGlPageSet zDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
};
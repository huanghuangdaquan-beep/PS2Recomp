生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 优化硬件渲染路径的深度同步、纹理上传与读回机制
[Agent 状态] 配置 FBO 深度附件同步与脏页追踪
[思考] 审查提供的源代码以修复C++代码问题
模型输出:
以下按 **公共配置项增补** + **a–e 五项** 逐项给出裁决要点、完整函数级补丁（严格对齐 `HEAD=dd71039` 现有签名与 `GSGlPageSet` / `GSMem` 口径）、验证方式与未验证风险。所有新能力默认保持现有保守口径，均带独立 env kill-switch 与 CPU 回退。

---

## 公共配置项增补（供 a–e 复用）

**落点**：`ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h`（替换 `struct GSGlConfig` 定义；对应 `LoadGSGlConfigFromEnv()` 解析下表 env）

```cpp
// 落点：ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h 替换 struct GSGlConfig
#pragma once

#include <cstdint>
#include <string>

enum class GSGlPathMode : uint8_t
{
    CpuFallback = 0,
    Auto = 1,
    Fbo33 = 2,
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store 与 GLSL 430
    Image43 = 3,
};

enum class GSGlFailTest : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
    RuntimeLoss = 3,
};

struct GSGlConfig
{
    GSGlPathMode requestedPath = GSGlPathMode::Fbo33;
    uint32_t ringBufferMiB = 4u;
    uint32_t maxBatchVertices = 12288u;

    // 双 PBO 异步显示矩形读回（默认 ON；PS2X_GL_PBO_READBACK=0 退回同步读回）
    bool enablePboReadback = true;

    // 非阻塞 PBO 双槽收割（默认 OFF；PS2X_GL_PBO_NONBLOCKING=1 开启，回放比对模式下强制关闭）
    bool pboNonBlocking = false;

    // 回放比对模式（默认 OFF；PS2X_GL_REPLAY_COMPARE=1 强制所有 Present 同步收割，禁止复帧）
    bool replayCompareMode = false;

    // 纹理脏行带增量上传（默认 OFF 保持保守全量口径；PS2X_GL_TEX_INCREMENTAL=1 开启）
    bool enableIncrementalTexUpload = false;

    // 独立隐藏窗口严格单线程约束（默认 OFF，由设备互斥锁串行化；PS2X_GL_STRICT_OWNER_THREAD=1 跨线程即粘性降级）
    bool strictOwnerThread = false;

    // 强制上下文上限为 GL 3.3 Core（默认 OFF；PS2X_GL_FORCE_GL33=1 跳过 4.6..4.2 探测）
    bool forceGl33Context = false;

    // ABE 透明混合走 GPU 开关（默认 ON 与现状一致；PS2X_GL_ABE_GPU=0 强制全部 abe=1 回退 CPU）
    bool enableGpuAlphaBlend = true;

    // 双源混合保留未放大 FBO Alpha（默认 OFF；PS2X_GL_DUAL_SRC_BLEND=1 开启，不支持时自动降级）
    bool enableDualSourceBlend = false;

    // [待实测 / 未验证路径，默认 OFF] 需 GL_ARB_buffer_storage
    bool enablePersistentRing = false;

    // [待实测 / 未验证路径，默认 OFF] 深度测试与深度附件写回总开关（PS2X_GL_ENABLE_DEPTH_TEST=1 开启）
    bool enableDepthTest = false;

    bool enableDiagnostics = false;
    uint32_t diagnosticsIntervalFrames = 120u;
    GSGlFailTest failTest = GSGlFailTest::None;
    std::string shaderOverrideDir;
};

GSGlConfig LoadGSGlConfigFromEnv();
```

---

## a) FBO 深度附件与 host Z 同步

### 裁决要点
- **失败点定位**：
  1. `GSGlDepthSlot` 缺少独立的 `zDirtyPages` 与脏矩形（`dirtyMinX/Y/MaxX/Y`），`AttachDepthForZbp` 复用旧槽、`ResolveRenderTargetToHost`、`PullGpuPagesToHost`、`PullAllGpuDirtyToHost`、`DestroyRenderTarget` 均未将 FBO 深度附件回写到 `hostVram_`。
  2. `GSGlStateTracker` 只有单向 `SetDepthDisabled()`：一旦某批调用过 `SetDepthDisabled`，后续开启深度的批次不会重新 `glEnable(GL_DEPTH_TEST)` / `glDepthFunc(GL_ALWAYS)` / `glDepthMask(1)`；且 `ClearFramebuffer` 改了 `glDepthMask(1)` 仅靠 `InvalidateAll()` 补救，缺少双向深度状态追踪。
  3. 前序 `r4code` 草案调用了不存在的 `zDirtyPages.Empty()`、`gpuNewer_.ClearBits()` 和 `WriteGsVramPixel()`，需对齐仓库 `GSGlPageSet`（`Any()`/`Subtract()`）与 `GSMem::WriteZ32/WriteZ24/WriteZ16/WriteZ16S`。
- **裁决口径**：
  - **Z 脏页独立追踪**：在 `GSGlDepthSlot` 维护 `zDirtyPages` + 脏矩形，在 `GSGlVram` 维护与颜色 `gpuNewer_` 分离的 `gpuDepthNewer_`；仅当 `cfg_.enableDepthTest && k.zte != 0u && k.zmask != 0u`（遵循仓库 `zmask=1` 放行口径，且仍拒 `GEQUAL/GREATER/NEVER`）或 `ClearFramebuffer` 启用深度清零时标脏 Z 页。
  - **槽复用/换帧前回写**：`AttachDepthForZbp` 淘汰槽前、RT 扩容/淘汰前、`PullGpuPagesToHost`、`PullAllGpuDirtyToHost` 均通过 `stagingReadbackPbo_` + `glFenceSync`/`glClientWaitSync` 将脏深度槽回写到 `hostVram_`（走 `GSMem::WriteZ*` swizzle）。
  - **解绑与状态顺序**：绘制关闭深度时 `SetDepthState(gl, false, kAlways, false)` + `BindRenderTargetForDraw(rt, nullptr)` 解绑 `GL_DEPTH_ATTACHMENT`；读回深度若临时挂接非当前槽，读完立即恢复 `rt.activeDepthSlot`；设备丢失时只清理主机状态、不再调 GL。
  - **保守门禁不变**：`EvaluateGlBatch` 维持 `if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u)) reject`，`enableDepthTest` 默认 `false`。

### 完整函数级补丁

#### 补丁 a-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（`gs_gl_const` 增补常量）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 命名空间 gs_gl_const 内追加
inline constexpr GSGlEnum kAlways = 0x0207u;
```

#### 补丁 a-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` 与 `gs_gl_state.cpp`（替换 `SetDepthDisabled` 为双向 `SetDepthState`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h 替换 GSGlStateTracker 的深度方法与成员
    void SetDepthState(const GSGlProcs &gl, bool enableTest, GSGlEnum depthFunc, bool writeMask) noexcept;
    void SetDepthDisabled(const GSGlProcs &gl) noexcept;

private:
    // 替换原 bool depthDisabledKnown_ = false;
    bool depthValid_ = false;
    bool depthTestEnabled_ = false;
    GSGlEnum depthFunc_ = 0x0207u; // GL_ALWAYS
    bool depthWriteMask_ = false;
```

```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 替换 InvalidateAll 与 SetDepthDisabled，新增 SetDepthState
void GSGlStateTracker::InvalidateAll() noexcept
{
    programValid_ = false;
    vaoValid_ = false;
    arrayBufValid_ = false;
    viewportValid_ = false;
    scissorValid_ = false;
    cullDisabledKnown_ = false;
    colorMaskValid_ = false;
    blendValid_ = false;
    depthValid_ = false;
}

void GSGlStateTracker::SetDepthState(const GSGlProcs &gl,
                                     bool enableTest,
                                     GSGlEnum depthFunc,
                                     bool writeMask) noexcept
{
    if (!depthValid_ || depthTestEnabled_ != enableTest)
    {
        if (enableTest)
        {
            gl.Enable(gs_gl_const::kDepthTest);
        }
        else
        {
            gl.Disable(gs_gl_const::kDepthTest);
        }
        depthTestEnabled_ = enableTest;
    }
    if (enableTest && (!depthValid_ || depthFunc_ != depthFunc))
    {
        gl.DepthFunc(depthFunc);
        depthFunc_ = depthFunc;
    }
    if (!depthValid_ || depthWriteMask_ != writeMask)
    {
        gl.DepthMask(writeMask ? 1u : 0u);
        depthWriteMask_ = writeMask;
    }
    depthValid_ = true;
}

void GSGlStateTracker::SetDepthDisabled(const GSGlProcs &gl) noexcept
{
    SetDepthState(gl, false, gs_gl_const::kAlways, false);
}
```

#### 补丁 a-3：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h`（扩展 `GSGlDepthSlot` 与 `GSGlVram` 深度同步接口）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h 替换 struct GSGlDepthSlot
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;

    // 独立于颜色 rtDirtyPages 的深度脏页集与脏矩形
    GSGlPageSet zDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
};

// 落点：GSGlVram public 区新增
    void MarkRtDepthDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;

// 落点：GSGlVram private 区新增方法与成员
    void ResolveDepthSlotToHost(GSGlRenderTarget &rt, GSGlDepthSlot &slot);
    void ResolveAllDirtyDepthSlotsForRt(GSGlRenderTarget &rt);
    void EncodeFloatDepthRectToHostVram(const GSGlRenderTarget &rt,
                                        const GSGlDepthSlot &slot,
                                        uint32_t x0,
                                        uint32_t y0,
                                        uint32_t w,
                                        uint32_t h,
                                        const float *depthPixels);

    // 与颜色 gpuNewer_ 分离的深度 GPU 脏页集
    GSGlPageSet gpuDepthNewer_{};
    mutable std::vector<float> scratchDepth_;
```

#### 补丁 a-4：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（深度脏页标脏、槽复用前 PBO 回写、全路径拉回）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 顶部新增 #include <cmath>
#include <cmath>

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 新增 MarkRtDepthDirtyRect
void GSGlVram::MarkRtDepthDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept
{
    if (rt.activeDepthSlot >= GSGlRenderTarget::kMaxDepthSlots || x1 <= x0 || y1 <= y0)
    {
        return;
    }
    GSGlDepthSlot &slot = rt.depthSlots[rt.activeDepthSlot];
    if (!slot.valid || slot.depthTex == 0u)
    {
        return;
    }

    const uint32_t cx0 = std::min(x0, rt.width);
    const uint32_t cy0 = std::min(y0, rt.height);
    const uint32_t cx1 = std::min(x1, rt.width);
    const uint32_t cy1 = std::min(y1, rt.height);
    if (cx1 <= cx0 || cy1 <= cy0)
    {
        return;
    }

    // ZBP 为页单位，ComputeGsPagesForRect 首参为 64-word block 单位（zbp * 32u）
    const GSGlPageSet zPages = ComputeGsPagesForRect(slot.zbp * 32u, rt.key.fbw, slot.zpsm, cx0, cy0, cx1, cy1);
    if (!slot.zDirtyPages.Any())
    {
        slot.dirtyMinX = cx0;
        slot.dirtyMinY = cy0;
        slot.dirtyMaxX = cx1;
        slot.dirtyMaxY = cy1;
    }
    else
    {
        slot.dirtyMinX = std::min(slot.dirtyMinX, cx0);
        slot.dirtyMinY = std::min(slot.dirtyMinY, cy0);
        slot.dirtyMaxX = std::max(slot.dirtyMaxX, cx1);
        slot.dirtyMaxY = std::max(slot.dirtyMaxY, cy1);
    }

    slot.zDirtyPages.UnionWith(zPages);
    gpuDepthNewer_.UnionWith(zPages);
    hostNewer_.Subtract(zPages);
}

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 替换 AttachDepthForZbp
bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();

    // 1) 已知 (zbp, zpsm)：直接重绑，零分配
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        GSGlDepthSlot &slot = rt.depthSlots[i];
        if (slot.valid && slot.zbp == zbp && slot.zpsm == zpsm && slot.depthTex != 0u)
        {
            slot.lastUsedTick = ++useTick_;
            if (rt.activeDepthSlot != i)
            {
                gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                                        gs_gl_const::kTexture2D, slot.depthTex, 0);
                rt.activeDepthSlot = i;
            }
            return true;
        }
    }

    // 2) 查找空闲槽
    uint32_t targetSlot = GSGlRenderTarget::kMaxDepthSlots;
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        if (!rt.depthSlots[i].valid)
        {
            targetSlot = i;
            break;
        }
    }

    // 3) 超过 4 份深度槽：复用最久未用槽前必须先将其 Z 脏页回写到 host VRAM
    if (targetSlot == GSGlRenderTarget::kMaxDepthSlots)
    {
        uint64_t oldestTick = ~0ull;
        targetSlot = 0u;
        for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
        {
            if (rt.depthSlots[i].lastUsedTick < oldestTick)
            {
                oldestTick = rt.depthSlots[i].lastUsedTick;
                targetSlot = i;
            }
        }
        GSGlDepthSlot &evictSlot = rt.depthSlots[targetSlot];
        if (evictSlot.zDirtyPages.Any())
        {
            ResolveDepthSlotToHost(rt, evictSlot);
            // ResolveDepthSlotToHost 结束后恢复绘制 FBO 绑定
            gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
        }
        ++rt.depthSlotReuseCount;
        ++stats_.depthSlotReuses;
    }

    GSGlDepthSlot &slot = rt.depthSlots[targetSlot];
    if (slot.depthTex == 0u)
    {
        gl.GenTextures(1, &slot.depthTex);
        if (slot.depthTex == 0u)
        {
            return false;
        }
        gl.BindTexture(gs_gl_const::kTexture2D, slot.depthTex);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlDepthComponent32F),
                      static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);
        gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    }

    slot.zbp = zbp;
    slot.zpsm = zpsm;
    slot.valid = true;
    slot.lastUsedTick = ++useTick_;
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;

    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    rt.activeDepthSlot = targetSlot;
    return true;
}

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 新增 ResolveDepthSlotToHost / ResolveAllDirtyDepthSlotsForRt / EncodeFloatDepthRectToHostVram
void GSGlVram::ResolveDepthSlotToHost(GSGlRenderTarget &rt, GSGlDepthSlot &slot)
{
    if (!slot.zDirtyPages.Any() || slot.depthTex == 0u || device_ == nullptr || !device_->IsReady() || hostVram_ == nullptr)
    {
        return;
    }
    const uint32_t x0 = slot.dirtyMinX;
    const uint32_t y0 = slot.dirtyMinY;
    const uint32_t w = (slot.dirtyMaxX > x0) ? (std::min(rt.width, slot.dirtyMaxX) - x0) : 0u;
    const uint32_t h = (slot.dirtyMaxY > y0) ? (std::min(rt.height, slot.dirtyMaxY) - y0) : 0u;
    if (w == 0u || h == 0u)
    {
        slot.zDirtyPages.Clear();
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t byteCount = w * h * static_cast<uint32_t>(sizeof(float));

    // 临时将目标深度槽挂到 kReadFramebuffer，读完后恢复原 activeDepthSlot 附着
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    gl.PixelStorei(kGlPackAlignment, 4);

    bool readOk = false;
    if (enablePboReadback_ && stagingReadbackPbo_ != 0u)
    {
        // 对齐颜色回读路径：staging PBO + FenceSync + ClientWaitSync + MapBufferRange
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
        if (stagingReadbackCapacity_ < byteCount)
        {
            gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                          nullptr, gs_gl_const::kStreamRead);
            stagingReadbackCapacity_ = byteCount;
        }
        gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                      static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);

        GSGlSync fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
        if (fence != nullptr)
        {
            gl.ClientWaitSync(fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            gl.DeleteSync(fence);
        }

        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped != nullptr)
        {
            EncodeFloatDepthRectToHostVram(rt, slot, x0, y0, w, h, static_cast<const float *>(mapped));
            gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
            stats_.gpuToHostBytes += byteCount;
            readOk = true;
        }
        else
        {
            device_->CheckAndHandleContextLoss();
        }
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    }

    if (!readOk && !device_->IsDeviceLost())
    {
        // PBO 关闭或映射失败时的同步直读回退
        scratchDepth_.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
        gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                      static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                      kGlDepthComponent, gs_gl_const::kFloat, scratchDepth_.data());
        EncodeFloatDepthRectToHostVram(rt, slot, x0, y0, w, h, scratchDepth_.data());
        stats_.gpuToHostBytes += byteCount;
    }

    // 恢复原深度附件绑定，避免破坏后续绘制状态
    const GSGlUint restoreTex = (rt.activeDepthSlot < GSGlRenderTarget::kMaxDepthSlots &&
                                 rt.depthSlots[rt.activeDepthSlot].valid)
                                    ? rt.depthSlots[rt.activeDepthSlot].depthTex
                                    : 0u;
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, restoreTex, 0);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    gpuDepthNewer_.Subtract(slot.zDirtyPages);
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;
    ++hostWriteEpoch_;
}

void GSGlVram::ResolveAllDirtyDepthSlotsForRt(GSGlRenderTarget &rt)
{
    for (GSGlDepthSlot &slot : rt.depthSlots)
    {
        if (slot.valid && slot.zDirtyPages.Any())
        {
            ResolveDepthSlotToHost(rt, slot);
        }
    }
}

void GSGlVram::EncodeFloatDepthRectToHostVram(const GSGlRenderTarget &rt,
                                              const GSGlDepthSlot &slot,
                                              uint32_t x0,
                                              uint32_t y0,
                                              uint32_t w,
                                              uint32_t h,
                                              const float *depthPixels)
{
    using namespace GSMem;
    const double zMax = (slot.zpsm == GS_PSM_Z16 || slot.zpsm == GS_PSM_Z16S)
                            ? 65535.0
                            : ((slot.zpsm == GS_PSM_Z24) ? 16777215.0 : 4294967295.0);
    const uint32_t zBw = std::max<uint32_t>(1u, rt.key.fbw);

    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const float zf = std::clamp(depthPixels[static_cast<size_t>(row) * w + col], 0.0f, 1.0f);
            const uint32_t zInt = static_cast<uint32_t>(std::llround(static_cast<double>(zf) * zMax));
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            // bp=slot.zbp 与颜色写回 WriteCT32(hostVram_, rt.key.fbp, ...) 同口径
            switch (slot.zpsm)
            {
            case GS_PSM_Z32:
                WriteZ32(hostVram_, slot.zbp, zBw, gx, gy, zInt);
                break;
            case GS_PSM_Z24:
                WriteZ24(hostVram_, slot.zbp, zBw, gx, gy, zInt & 0x00FFFFFFu);
                break;
            case GS_PSM_Z16:
                WriteZ16(hostVram_, slot.zbp, zBw, gx, gy, static_cast<uint16_t>(zInt & 0xFFFFu));
                break;
            case GS_PSM_Z16S:
                WriteZ16S(hostVram_, slot.zbp, zBw, gx, gy, static_cast<uint16_t>(zInt & 0xFFFFu));
                break;
            default:
                break;
            }
        }
    }
}

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 替换 PullGpuPagesToHost / PullAllGpuDirtyToHost / HasGpuDirtyOverlap
// （同时在 Initialize/Shutdown/Reset 中对 gpuDepthNewer_.Clear()，在 AcquireRenderTarget 扩容与 EvictOldestRenderTargetIfNeeded 淘汰前追加 ResolveAllDirtyDepthSlotsForRt）
void GSGlVram::PullGpuPagesToHost(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || !neededPages.Any())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(neededPages))
        {
            ResolveRenderTargetToHost(kv.second);
        }
        for (GSGlDepthSlot &slot : kv.second.depthSlots)
        {
            if (slot.valid && slot.zDirtyPages.Intersects(neededPages))
            {
                ResolveDepthSlotToHost(kv.second, slot);
            }
        }
    }
}

void GSGlVram::PullAllGpuDirtyToHost()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Any())
        {
            ResolveRenderTargetToHost(kv.second);
        }
        ResolveAllDirtyDepthSlotsForRt(kv.second);
    }
}

bool GSGlVram::HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return gpuNewer_.Intersects(pages) || gpuDepthNewer_.Intersects(pages);
}
```

#### 补丁 a-5：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`（`FlushPendingLocked` 与 `ClearFramebuffer` 接入深度状态与 Z 标脏）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp FlushPendingLocked 替换原深度状态设置与 DrawArrays 后标脏段
    const bool depthActive = (cfg_.enableDepthTest && k.zte != 0u);
    // 遵循仓库保守口径：仅放行 zmask==1 且 ztst==1(ALWAYS)；启用时显式打开 GL_DEPTH_TEST + GL_ALWAYS + DepthMask
    if (depthActive)
    {
        clut_->stateTracker.SetDepthState(gl, true, gs_gl_const::kAlways, k.zmask != 0u);
    }
    else
    {
        clut_->stateTracker.SetDepthDisabled(gl);
    }

    ring_->BindForVertexDraw(slice.vbo, slice.byteOffset);
    gl.DrawArrays(gs_gl_const::kTriangles, 0, static_cast<GSGlSizei>(vertCount));

    ring_->FenceCurrentSegment();
    vram_->MarkRtDirtyRect(*rt,
                           pending_->batchBbox.x0,
                           pending_->batchBbox.y0,
                           pending_->batchBbox.x1,
                           pending_->batchBbox.y1);
    if (depthActive && k.zmask != 0u)
    {
        vram_->MarkRtDepthDirtyRect(*rt,
                                    pending_->batchBbox.x0,
                                    pending_->batchBbox.y0,
                                    pending_->batchBbox.x1,
                                    pending_->batchBbox.y1);
    }

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp ClearFramebuffer 末尾追加（在 MarkRtDirtyRect 之后）
    if (zbufPtr != nullptr)
    {
        vram_->MarkRtDepthDirtyRect(*rt, x0, y0, x1, y1);
    }
```

### 验证方式
1. 开启 `PS2X_GL_ENABLE_DEPTH_TEST=1`：提交 5 个不同 `zbp` 的 `ALWAYS + zmask=1` 图元触发第 5 槽 LRU 淘汰，调用 `ReadVram(GS_PSM_Z24, zbp0 * 32u, fbw, x, y)`，验证读回值与顶点 Z 一致（误差 $\le 1$ LSB）。
2. 提交一个 `GEQUAL`/`GREATER`/`NEVER` 图元，检查 `diag_.rejectCounts[UnsupportedDepthConfig]` 递增且走 CPU 回退；验证回退前已将重叠 `zbp` 脏页拉回 `hostVram_`。
3. 交替提交有深度与无深度批次，确认 `glDisable(GL_DEPTH_TEST)` 与 `GL_DEPTH_ATTACHMENT=0` 解绑后不污染无深度批次。

### 未验证风险
- `GL_DEPTH_COMPONENT32F`（24-bit 尾数）对 `GS_PSM_Z32` 低 8 位存在精度截断，完全无损 Z32 仍需整数深度归一化完成后再放开。
- HD 4400 驱动 `20.19.15.4531` 下 `glReadPixels(GL_DEPTH_COMPONENT, GL_FLOAT)` 走 PBO 的实测吞吐与延迟尚未在目标机压测（已保留 `!enablePboReadback_` 直读回退）。

---

## b) 纹理增量上传

### 裁决要点
- **失败点定位**：
  1. `gs_gl_vram.cpp` 中 `ResolveAndBindTexture` 用 `entry.uploadedEpoch < hostWriteEpoch_ && hostNewer_.Intersects(texPages)` 判断是否上传；但 `hostNewer_` 初始化为 `SetAll()` 且纹理上传从不清位，导致**任意无关页的 `WriteVram`/`UploadImage`/`TextureFlush`** 递增 `hostWriteEpoch_` 后，所有缓存纹理都会重新全量解码并调 `glTexImage2D` 反复重分配显存。
  2. `SyncHostDirtyToRenderTarget` 对 RT 同样无条件全矩形 `DecodeHostVramRectToRgba8` + `glTexSubImage2D`。
- **裁决口径**：
  - **逐页写序号表 `pageWriteEpoch_[512]`**：精确记录每页最近一次 host 写或 GPU→Host 回写的 epoch；纹理缓存只比对 `entry.coveredPages` 中 `pageWriteEpoch_[p] > entry.uploadedEpoch` 的页，**不清除 `hostNewer_`**（以免影响 RT/TBO 消费同一批 host 脏页）。
  - **首次全量 + 增量脏行带**：首次创建纹理仍用 `glTexImage2D` 分配并全量上传；后续仅对脏页映射出的合并 Y 行带 `[bandY0, bandY1)` 解码并调 `glTexSubImage2D`（若脏行覆盖 $\ge 75\%$ 高度或 `enableIncrementalTexUpload == false` 则合并单次全量上传，避免碎片化调用）。
  - **R2T 屏障与 `TextureFlush` epoch**：`OnTextureFlush()` 推进独立 `texFlushEpoch_`（不污染 `pageWriteEpoch_`）；`ResolveAndBindTexture` 优先检查所有与 `texPages` 相交的 `rtCache_`（同格式采样时，当前写 RT 走 `TextureBarrier` 或 `selfSampleCopyTex` 隔离副本，非当前写 RT 在 GL 4.2+ 插 `glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT)`；跨格式重解释则 `ResolveRenderTargetToHost` 更新 `pageWriteEpoch_` 触发增量重传）。
  - **开关口径**：`cfg_.enableIncrementalTexUpload` 默认 `false`（env `PS2X_GL_TEX_INCREMENTAL=1` 启用）。

### 完整函数级补丁

#### 补丁 b-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（`gs_gl_const` 增补）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 命名空间 gs_gl_const 内追加
inline constexpr GSGlBitfield kFramebufferBarrierBit = 0x00000400u;
```

#### 补丁 b-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h`（增量页序号与行带辅助声明）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h 替换 DirectTexEntry / PaletteTexEntry 并在 private 区新增成员与方法
    struct DirectTexEntry
    {
        GSGlUint tex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
        uint64_t lastTexFlushEpoch = 0u;
    };

    struct PaletteTexEntry
    {
        GSGlUint indexTex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
        uint64_t lastTexFlushEpoch = 0u;
    };

    // 新增辅助：按行带 [y0, y1) 解码直接色 / 调色板纹理（避免全图解码）
    void DecodeDirectBandToRgba8(const GSTex0Reg &tex0,
                                 const GSTexaReg &texa,
                                 uint32_t width,
                                 uint32_t y0,
                                 uint32_t bandH,
                                 std::vector<uint8_t> &outRgba) const;
    void DecodePalettedBandToR8(const GSTex0Reg &tex0,
                                uint32_t width,
                                uint32_t y0,
                                uint32_t bandH,
                                std::vector<uint8_t> &outIndices) const;
    void CollectDirtyRowBands(uint32_t baseBlocks,
                              uint32_t bwUnits,
                              uint8_t psm,
                              uint32_t width,
                              uint32_t height,
                              uint64_t sinceEpoch,
                              std::vector<std::pair<uint32_t, uint32_t>> &outBands) const;

    bool enableIncrementalTexUpload_ = false;
    std::array<uint64_t, kGsTotalPages> pageWriteEpoch_{};
    uint64_t texFlushEpoch_ = 1u;
```

#### 补丁 b-3：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（逐页 epoch 维护、脏行带收集、增量上传与 R2T 屏障）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 匿名命名空间新增页高辅助函数
namespace
{
uint32_t PageHeightForPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
        return 32u;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
    case GS_PSM_T8:
    case GS_PSM_T8H:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return 64u;
    case GS_PSM_T4:
        return 128u;
    default:
        return 32u;
    }
}
} // namespace

// 落点：GSGlVram::Initialize 中紧接 enablePboReadback_ 初始化处追加：
    enableIncrementalTexUpload_ = config.enableIncrementalTexUpload;
    pageWriteEpoch_.fill(1u);
    texFlushEpoch_ = 1u;

// 落点：替换 MarkHostDirtyPages / MarkHostDirtyAll / OnTextureFlush
void GSGlVram::MarkHostDirtyPages(const GSGlPageSet &pages) noexcept
{
    if (!pages.Any())
    {
        return;
    }
    hostNewer_.UnionWith(pages);
    gpuNewer_.Subtract(pages);
    gpuDepthNewer_.Subtract(pages);
    ++hostWriteEpoch_;
    // 精确推进受影响页的写序号，避免无关纹理被误判过期
    for (uint32_t p = 0u; p < kGsTotalPages; ++p)
    {
        if (pages.Test(p))
        {
            pageWriteEpoch_[p] = hostWriteEpoch_;
        }
    }
}

void GSGlVram::MarkHostDirtyAll() noexcept
{
    hostNewer_.SetAll();
    gpuNewer_.Clear();
    gpuDepthNewer_.Clear();
    ++hostWriteEpoch_;
    pageWriteEpoch_.fill(hostWriteEpoch_);
}

void GSGlVram::OnTextureFlush() noexcept
{
    // TEXFLUSH 绝不当 no-op：推进 texFlushEpoch_，强制下次采样复核 R2T 屏障与脏页，
    // 但不伪造全 512 页 host 写入，避免无谓重传未改动纹理
    ++texFlushEpoch_;
}

// 落点：在 ResolveRenderTargetToHost 末尾 `++hostWriteEpoch_;` 之后追加：
    for (uint32_t p = 0u; p < kGsTotalPages; ++p)
    {
        if (rt.rtDirtyPages.Test(p))
        {
            pageWriteEpoch_[p] = hostWriteEpoch_;
        }
    }
// （注意：上述循环须放在 `rt.rtDirtyPages.Clear();` 之前执行！）

// 落点：新增 CollectDirtyRowBands / DecodeDirectBandToRgba8 / DecodePalettedBandToR8
void GSGlVram::CollectDirtyRowBands(uint32_t baseBlocks,
                                    uint32_t bwUnits,
                                    uint8_t psm,
                                    uint32_t width,
                                    uint32_t height,
                                    uint64_t sinceEpoch,
                                    std::vector<std::pair<uint32_t, uint32_t>> &outBands) const
{
    outBands.clear();
    if (width == 0u || height == 0u)
    {
        return;
    }
    const uint32_t stepY = std::min(height, PageHeightForPsm(psm));
    uint32_t dirtyRows = 0u;

    for (uint32_t y0 = 0u; y0 < height; y0 += stepY)
    {
        const uint32_t y1 = std::min(height, y0 + stepY);
        const GSGlPageSet bandPages = ComputeGsPagesForRect(baseBlocks, bwUnits, psm, 0u, y0, width, y1);
        bool bandDirty = false;
        for (uint32_t p = 0u; p < kGsTotalPages; ++p)
        {
            if (bandPages.Test(p) && pageWriteEpoch_[p] > sinceEpoch)
            {
                bandDirty = true;
                break;
            }
        }
        if (bandDirty)
        {
            dirtyRows += (y1 - y0);
            if (!outBands.empty() && outBands.back().second == y0)
            {
                outBands.back().second = y1; // 合并相邻脏行带
            }
            else
            {
                outBands.emplace_back(y0, y1);
            }
        }
    }

    // 脏行占比 >= 75% 或未开启增量开关时合并为单次全图上传，避免碎提交
    if (!outBands.empty() && (!enableIncrementalTexUpload_ || dirtyRows * 4u >= height * 3u))
    {
        outBands.clear();
        outBands.emplace_back(0u, height);
    }
}

void GSGlVram::DecodeDirectBandToRgba8(const GSTex0Reg &tex0,
                                       const GSTexaReg &texa,
                                       uint32_t width,
                                       uint32_t y0,
                                       uint32_t bandH,
                                       std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(width) * bandH * 4u);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t row = 0u; row < bandH; ++row)
    {
        const uint32_t y = y0 + row;
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(row) * width + x) * 4u];
            if (tex0.psm == GS_PSM_CT32)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                std::memcpy(dst, hostVram_ + off, 4u);
            }
            else if (tex0.psm == GS_PSM_CT24)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                dst[0] = hostVram_[off + 0u];
                dst[1] = hostVram_[off + 1u];
                dst[2] = hostVram_[off + 2u];
                dst[3] = (texa.aem && dst[0] == 0u && dst[1] == 0u && dst[2] == 0u) ? 0u : texa.ta0;
            }
            else
            {
                const uint32_t off = LinearWordAddr16(tex0.tbp0, bw, x, y);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram_ + off, 2u);
                ExpandCt16ToRgba8(raw, texa, dst);
            }
        }
    }
}

void GSGlVram::DecodePalettedBandToR8(const GSTex0Reg &tex0,
                                      uint32_t width,
                                      uint32_t y0,
                                      uint32_t bandH,
                                      std::vector<uint8_t> &outIndices) const
{
    outIndices.resize(static_cast<size_t>(width) * bandH);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t row = 0u; row < bandH; ++row)
    {
        const uint32_t y = y0 + row;
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t idx = 0u;
            if (tex0.psm == GS_PSM_T8)
            {
                idx = hostVram_[LinearByteAddr8(tex0.tbp0, bw, x, y)];
            }
            else if (tex0.psm == GS_PSM_T4)
            {
                const uint32_t byteOff = LinearByteAddr8(tex0.tbp0, bw, x >> 1u, y);
                const uint8_t b = hostVram_[byteOff];
                idx = (x & 1u) ? static_cast<uint8_t>((b >> 4u) & 0x0Fu) : static_cast<uint8_t>(b & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T8H)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = hostVram_[off + 3u];
            }
            else if (tex0.psm == GS_PSM_T4HL)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>(hostVram_[off + 3u] & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T4HH)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>((hostVram_[off + 3u] >> 4u) & 0x0Fu);
            }
            outIndices[static_cast<size_t>(row) * width + x] = idx;
        }
    }
}

// 落点：替换 GSGlVram::ResolveAndBindTexture 中的 R2T 非自采样屏障 + 路径 2/路径 1 上传段
    // （在 exactRtMatch 分支中，若 overlappingRt != currentlyBoundDrawRt，追加显式 R2T 内存屏障）
            if (overlappingRt == currentlyBoundDrawRt)
            {
                // ... 保留原有 TextureBarrier / selfSampleCopyTex 隔离逻辑 ...
            }
            else if (gl.MemoryBarrier != nullptr)
            {
                // R2T 屏障：确保前序 FBO 颜色写入对后续纹理采样可见
                gl.MemoryBarrier(gs_gl_const::kTextureFetchBarrierBit | gs_gl_const::kFramebufferBarrierBit);
            }

    // 路径 2（调色板纹理）：首次全量 TexImage2D，后续按脏行带 TexSubImage2D
    if (IsPalettedPsm(tex0.psm))
    {
        const GSGlPaletteTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th};
        PaletteTexEntry &entry = paletteTexCache_[key];
        const bool isFirstAlloc = (entry.indexTex == 0u);
        if (isFirstAlloc)
        {
            gl.GenTextures(1, &entry.indexTex);
            entry.width = texW;
            entry.height = texH;
            entry.coveredPages = texPages;
            entry.uploadedEpoch = 0u;
        }

        gl.ActiveTexture(gs_gl_const::kTexture0);
        gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);

        if (isFirstAlloc)
        {
            DecodePalettedBandToR8(tex0, texW, 0u, texH, scratchR8_);
            gl.PixelStorei(kGlUnpackAlignment, 1);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
            gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlR8),
                          static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                          kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
            entry.uploadedEpoch = hostWriteEpoch_;
            entry.lastTexFlushEpoch = texFlushEpoch_;
            ++stats_.paletteTexUploads;
            stats_.hostToGpuBytes += scratchR8_.size();
        }
        else if (entry.uploadedEpoch < hostWriteEpoch_)
        {
            std::vector<std::pair<uint32_t, uint32_t>> bands;
            CollectDirtyRowBands(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw), tex0.psm,
                                 texW, texH, entry.uploadedEpoch, bands);
            if (!bands.empty())
            {
                gl.PixelStorei(kGlUnpackAlignment, 1);
                for (const auto &[by0, by1] : bands)
                {
                    const uint32_t bh = by1 - by0;
                    DecodePalettedBandToR8(tex0, texW, by0, bh, scratchR8_);
                    gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, static_cast<GSGlInt>(by0),
                                     static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(bh),
                                     kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
                    stats_.hostToGpuBytes += scratchR8_.size();
                }
                ++stats_.paletteTexUploads;
            }
            entry.uploadedEpoch = hostWriteEpoch_;
            entry.lastTexFlushEpoch = texFlushEpoch_;
        }
        else
        {
            entry.lastTexFlushEpoch = texFlushEpoch_;
        }

        // 同步 CLUT 纹理槽到 t1（保持原逻辑不变）
        gl.ActiveTexture(kGlTexture1);
        gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
        if (clutDirty_)
        {
            gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0, 256, 1,
                             gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
            clutDirty_ = false;
            ++stats_.clutUploads;
            stats_.hostToGpuBytes += 256u * 4u;
        }

        if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
        {
            outResolved.pathKind = GSGlTexPathKind::Paletted;
        }
        outResolved.unit0Tex = entry.indexTex;
        outResolved.unit1ClutTex = clutTex_;
        return true;
    }

    // 路径 1（直接色纹理）：首次全量 TexImage2D，后续按脏行带 TexSubImage2D
    const GSGlDirectTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th,
                               texa.ta0, texa.ta1, static_cast<uint8_t>(texa.aem ? 1u : 0u)};
    DirectTexEntry &entry = directTexCache_[key];
    const bool isFirstAlloc = (entry.tex == 0u);
    if (isFirstAlloc)
    {
        gl.GenTextures(1, &entry.tex);
        entry.width = texW;
        entry.height = texH;
        entry.coveredPages = texPages;
        entry.uploadedEpoch = 0u;
    }

    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, entry.tex);
    const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);

    if (isFirstAlloc)
    {
        DecodeDirectBandToRgba8(tex0, texa, texW, 0u, texH, scratchRgba_);
        gl.PixelStorei(kGlUnpackAlignment, 4);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                      static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        entry.uploadedEpoch = hostWriteEpoch_;
        entry.lastTexFlushEpoch = texFlushEpoch_;
        ++stats_.directTexUploads;
        stats_.hostToGpuBytes += scratchRgba_.size();
    }
    else if (entry.uploadedEpoch < hostWriteEpoch_)
    {
        std::vector<std::pair<uint32_t, uint32_t>> bands;
        CollectDirtyRowBands(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw), tex0.psm,
                             texW, texH, entry.uploadedEpoch, bands);
        if (!bands.empty())
        {
            gl.PixelStorei(kGlUnpackAlignment, 4);
            for (const auto &[by0, by1] : bands)
            {
                const uint32_t bh = by1 - by0;
                DecodeDirectBandToRgba8(tex0, texa, texW, by0, bh, scratchRgba_);
                gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, static_cast<GSGlInt>(by0),
                                 static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(bh),
                                 gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
                stats_.hostToGpuBytes += scratchRgba_.size();
            }
            ++stats_.directTexUploads;
        }
        entry.uploadedEpoch = hostWriteEpoch_;
        entry.lastTexFlushEpoch = texFlushEpoch_;
    }
    else
    {
        entry.lastTexFlushEpoch = texFlushEpoch_;
    }

    if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
    {
        outResolved.pathKind = GSGlTexPathKind::DirectColor;
    }
    outResolved.unit0Tex = entry.tex;
    return true;
```

### 验证方式
1. 开启 `PS2X_GL_TEX_INCREMENTAL=1`：对 256×256 `CT32` 纹理首次采样后，仅通过 `WriteVram` 改写第 1 页（前 32 行），再次采样，检查 `stats_.hostToGpuBytes` 增量应为 `256 * 32 * 4 = 32768 B`（而非全图 `262144 B`）。
2. 向无关 VRAM 页执行 `UploadImage` 后调用 `TextureFlush()`，再次采样原纹理，验证 `stats_.directTexUploads` 不增加（0 字节重传）。
3. 将 FBO 渲染结果作为纹理采样（同格式与跨格式各 1 组），逐像素比对 CPU 后端结果。

### 未验证风险
- 当前 `DecodeDirectBandToRgba8` / `DecodePalettedBandToR8` 仍沿用原文件的线性偏移辅助函数，未改写为 `GSMem` swizzle LUT（避免在本补丁中引入与既有非索引镜像路径的交叉行为变化）；待纹理 swizzle 专项统一替换。

---

## c) 非阻塞 PBO 收割路径真正启用

### 裁决要点
- **失败点定位**：
  1. `GSGlProcs` 未加载 `glGetSynciv` 与 `glWaitSync`，非阻塞探测依赖 `glClientWaitSync(0, 0)`，在部分 Intel 驱动上可能隐式触发轻量同步。
  2. **首帧/未就绪黑屏缺陷**：在 `GSGlHwBackend::Present()` 尾部，当 `cfg_.pboNonBlocking == true` 且首帧/旧槽未就绪（`harvested == false`）时，代码跳过 `PullGpuPagesToHost(dispPages)` 直接 `return cpu_->Present(request)`——而此时 `hostVram_` 尚无 GPU 渲染内容，**直接产出黑屏**。
  3. **槽覆写竞态与回放隔离缺失**：`SubmitAsyncPresentReadback` 覆写仍在途的槽时只删 fence 未 orphan 缓冲区；`GSGlConfig` 缺少 `replayCompareMode` 强制同步隔离。
- **裁决口径**：
  - **非阻塞探测**：优先使用 `glGetSynciv(slot.fence, GL_SYNC_STATUS, 1, nullptr, &status)` 检查 `GL_SIGNALED`（零阻塞），`GetSynciv == nullptr` 时回退 `ClientWaitSync(..., 0, 0)`；空槽或未就绪槽绝不 `MapBufferRange`。
  - **不黑屏验收条件**：`GSGlClutCache` 缓存 `lastValidPresentFrame`；非阻塞模式下若旧槽未就绪：已有匹配尺寸的缓存有效帧则复用（零阻塞），否则（首帧或尺寸变化）回退 `PullGpuPagesToHost(dispPages)` + `cpu_->Present(request)`，绝不读空 PBO 或出黑帧。
  - **阻塞 / 回放比对强制同步**：`!cfg_.pboNonBlocking || cfg_.replayCompareMode` 时禁用非阻塞复用，强制同步收割本帧槽（`glClientWaitSync(GL_SYNC_FLUSH_COMMANDS_BIT)` + 阻塞 `glMapBufferRange`；注：`glWaitSync` 为 GPU 端等待，CPU 端读取仍须由 `glClientWaitSync` 保证可见性）。
  - **设备丢失粘性**：`MapBufferRange == nullptr` 或超时/上下文丢失时，依次解绑 PBO → 解绑 FBO → 删除全部 in-flight `GLsync` → `MarkDeviceLost` → 粘性回退 `cpu_->Present`。

### 完整函数级补丁

#### 补丁 c-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h` 与 `gs_gl_device.cpp`（加载 `glGetSynciv` / `glWaitSync`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 命名空间 gs_gl_const 内追加
inline constexpr GSGlEnum kSyncStatus = 0x9114u;
inline constexpr GSGlEnum kUnsignaled = 0x9118u;
inline constexpr GSGlEnum kSignaled = 0x9119u;
inline constexpr GSGlUint64 kTimeoutIgnored = 0xFFFFFFFFFFFFFFFFull;

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h struct GSGlProcs 内 DeleteSync 之后追加
    void(GS_GL_APIENTRY *GetSynciv)(GSGlSync sync, GSGlEnum pname, GSGlSizei bufSize,
                                    GSGlSizei *length, GSGlInt *values) = nullptr;
    void(GS_GL_APIENTRY *WaitSync)(GSGlSync sync, GSGlBitfield flags, GSGlUint64 timeout) = nullptr;
```

```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp LoadGlProcs 中 glDeleteSync 之后追加
    requiredOk &= AssignProc(*this, "glGetSynciv", procs_.GetSynciv);
    AssignProc(*this, "glWaitSync", procs_.WaitSync); // 可选 GPU 端同步入口
```

#### 补丁 c-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（替换 `SubmitAsyncPresentReadback` 与 `TryHarvestPresentReadback`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 替换 SubmitAsyncPresentReadback 与 TryHarvestPresentReadback
bool GSGlVram::SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height)
{
    if (device_ == nullptr || !device_->IsReady() || width == 0u || height == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t clampedW = std::min(width, rt.width);
    const uint32_t clampedH = std::min(height, rt.height);
    const uint32_t neededBytes = clampedW * clampedH * 4u;

    PresentPboSlot &slot = presentPbos_[presentWriteSlot_];
    const bool wasInFlight = slot.inFlight;
    if (slot.fence != nullptr)
    {
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
    }
    slot.inFlight = false;

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    // 容量不足或覆写仍在途槽时执行 buffer orphaning，避免与 GPU 异步写入冲突
    if (slot.capacityBytes < neededBytes || wasInFlight)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(neededBytes),
                      nullptr, gs_gl_const::kStreamRead);
        slot.capacityBytes = neededBytes;
    }

    gl.ReadPixels(0, 0, static_cast<GSGlSizei>(clampedW), static_cast<GSGlSizei>(clampedH),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    slot.width = clampedW;
    slot.height = clampedH;
    slot.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    slot.inFlight = (slot.fence != nullptr);
    gl.Flush();

    // 槽位翻转：presentWriteSlot_ 指向旧槽（下一帧优先收割），presentWriteSlot_^1u 为本帧刚提交槽
    presentWriteSlot_ ^= 1u;
    ++stats_.pboReadbacks;
    return slot.inFlight;
}

bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    auto cleanupAllPresentFencesOnLoss = [&]() noexcept
    {
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
        gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);
        for (PresentPboSlot &s : presentPbos_)
        {
            if (s.fence != nullptr && gl.DeleteSync != nullptr)
            {
                gl.DeleteSync(s.fence);
                s.fence = nullptr;
            }
            s.inFlight = false;
            s.width = 0u;
            s.height = 0u;
        }
    };

    auto isSignaledNonBlocking = [&](GSGlSync fence) noexcept -> bool
    {
        if (gl.GetSynciv != nullptr)
        {
            GSGlInt status = static_cast<GSGlInt>(gs_gl_const::kUnsignaled);
            GSGlSizei len = 0;
            gl.GetSynciv(fence, gs_gl_const::kSyncStatus, 1, &len, &status);
            return (len == 1 && static_cast<GSGlEnum>(status) == gs_gl_const::kSignaled);
        }
        const GSGlEnum res = gl.ClientWaitSync(fence, 0u, 0ull);
        return (res == gs_gl_const::kAlreadySignaled || res == gs_gl_const::kConditionSatisfied);
    };

    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        // 防读空 PBO：槽未在途、无 fence 或尺寸为 0 立即返回 false
        if (!slot.inFlight || slot.fence == nullptr || slot.width == 0u || slot.height == 0u)
        {
            return false;
        }

        if (!isSignaledNonBlocking(slot.fence))
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            const GSGlEnum waitRes =
                gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                if (waitRes == gs_gl_const::kWaitFailed)
                {
                    cleanupAllPresentFencesOnLoss();
                    device_->MarkDeviceLost("Present PBO ClientWaitSync returned GL_WAIT_FAILED");
                }
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            cleanupAllPresentFencesOnLoss();
            if (!device_->CheckAndHandleContextLoss())
            {
                device_->MarkDeviceLost("Present PBO MapBufferRange returned nullptr");
            }
            return false;
        }

        outRgbaPixels.resize(byteCount);
        std::memcpy(outRgbaPixels.data(), mapped, byteCount);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;

        outWidth = slot.width;
        outHeight = slot.height;
        stats_.gpuToHostBytes += byteCount;
        return true;
    };

    if (allowBlockingWait)
    {
        // 阻塞或回放比对路径：强同步收割本帧刚提交槽 (^1u)，并清理旧槽残留 fence
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞双槽流水：仅非阻塞收割上一帧旧槽；旧槽未就绪再探测本帧槽
    PresentPboSlot &oldSlot = presentPbos_[presentWriteSlot_];
    if (harvestSlot(oldSlot, false))
    {
        return true;
    }
    PresentPboSlot &newSlot = presentPbos_[presentWriteSlot_ ^ 1u];
    return harvestSlot(newSlot, false);
}
```

#### 补丁 c-3：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`（`GSGlClutCache` 增加有效帧缓存，替换 `Present` 路径 C 与尾部兜底）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp struct GSGlClutCache 内新增成员并在 Reset() 清空
    PresentationFrame lastValidPresentFrame{};
    // Reset() 中追加：
    lastValidPresentFrame = PresentationFrame{};

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp 替换 Present() 路径 C 至函数末尾
    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GLsync 读回显示矩形
    // 回放比对模式下强制关闭非阻塞复帧，确保逐帧精确对齐 CPU 基准
    const bool useNonBlocking = cfg_.pboNonBlocking && !cfg_.replayCompareMode;

    PresentationFrame frame{};
    bool harvested = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        if (rt == nullptr)
        {
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        uint32_t outW = 0u;
        uint32_t outH = 0u;
        // 1) 非阻塞路径先尝试收割上一帧旧槽；阻塞/回放比对路径直接提交本帧后同步收割
        if (useNonBlocking)
        {
            harvested = vram_->TryHarvestPresentReadback(false, outW, outH, frame.pixels);
        }
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        if (!harvested && submitted && !useNonBlocking)
        {
            harvested = vram_->TryHarvestPresentReadback(true, outW, outH, frame.pixels);
        }

        if (harvested)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
            if (clut_)
            {
                clut_->lastValidPresentFrame = frame;
            }
        }
    }

    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 非阻塞模式且槽未就绪：若已有同尺寸/同源有效帧则复用，避免黑屏与阻塞；
    // 首帧或分辨率变化（无缓存有效帧）则拉回显示页走 CPU，绝不产出黑帧或读空 PBO
    if (useNonBlocking && clut_ && static_cast<bool>(clut_->lastValidPresentFrame) &&
        clut_->lastValidPresentFrame.width == disp.width &&
        clut_->lastValidPresentFrame.height == disp.height &&
        clut_->lastValidPresentFrame.sourceFbp == disp.source.fbp)
    {
        return clut_->lastValidPresentFrame;
    }

    if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    return cpu_->Present(request);
```

### 验证方式
1. `PS2X_GL_PBO_NONBLOCKING=1` 连续提交 10 帧不同纯色 Clear + Present：验证第 0 帧非黑屏（回退 CPU 产出有效帧），第 1–9 帧 `pboSyncWaitCount == 0` 且无黑帧。
2. `PS2X_GL_PBO_NONBLOCKING=1 PS2X_GL_REPLAY_COMPARE=1`：验证每帧像素与 CPU 后端 0 延迟逐帧一致（强制同步生效）。
3. 注入 `PS2X_GL_FAIL_TEST=runtime_loss` 后调用 `Present`，验证设备粘性降级且无 `GLsync` 泄漏。

### 未验证风险
- HD 4400 驱动 `20.19.15.4531` 下 `glGetSynciv(GL_SYNC_STATUS)` 在极少数老驱动版本上可能直到 `glFlush()` 后才推进信号；当前 `SubmitAsyncPresentReadback` 尾部已显式调用 `gl.Flush()`，仍需在目标机确认首帧后第 2 帧即可命中 `GL_SIGNALED`。

---

## d) 独立隐藏窗口 HGLRC + 互斥

### 裁决要点
- **失败点定位**：
  1. `GSGlDevice` 自身无互斥锁：`GSGlScopedMakeCurrent` 若被渲染线程与主线程（raylib）并发调用，对同一 `HGLRC` 并发 `wglMakeCurrent` 在 WGL 下会失败（`ERROR_BUSY`）并误触设备丢失。
  2. **长期句柄泄漏风险**：Windows 要求 `DestroyWindow(hwnd_)` 必须在创建该窗口的线程执行；若 `Initialize()` 与 `Shutdown()` 不在同一线程，`DestroyWindow` 会静默失败导致 `HWND`/`HDC` 泄漏。
  3. **上下文属性未对齐 `forceGl33Context`**：当前版本探测写死 `4.6..3.3`，缺少强制 3.3 Core 的上下文级降级开关。
- **裁决口径**：
  - **设备级可重入互斥锁 `contextMtx_`** 由 `GSGlScopedMakeCurrent` 持有至作用域结束：锁内保存 `prevDc/prevRc` → 绑定隐藏窗口 `hdc_/hglrc_` → 离开作用域必恢复 `prevDc/prevRc`（与 raylib 主线程上下文零冲突）。
  - **跨线程检测与粘性降级**：复用外部上下文（`!ownsContext_`）或开启 `strictOwnerThread` 时，跨线程立即 `MarkDeviceLost`；默认独立隐藏窗口模式下由 `contextMtx_` 串行化，若 `wglMakeCurrent` 失败则粘性降级到 `GSCpuBackend`。
  - **重复创建去重与句柄防泄漏**：`Initialize()` 持锁先 `Shutdown()` 清理旧实例；记录 `windowThreadId_`，跨线程销毁时通过 `PostMessageW(hwnd, WM_CLOSE, 0, 0)` 避免静默泄漏，并用原子活跃计数做诊断校验。

### 完整函数级补丁

#### 补丁 d-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（为 `GSGlScopedMakeCurrent` 与 `GSGlDevice` 增加互斥锁与线程/去重状态）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 顶部新增 #include <mutex>
#include <mutex>

// 落点：替换 class GSGlScopedMakeCurrent
class GSGlScopedMakeCurrent
{
public:
    explicit GSGlScopedMakeCurrent(GSGlDevice &device) noexcept;
    ~GSGlScopedMakeCurrent() noexcept;

    GSGlScopedMakeCurrent(const GSGlScopedMakeCurrent &) = delete;
    GSGlScopedMakeCurrent &operator=(const GSGlScopedMakeCurrent &) = delete;

    bool IsBound() const noexcept { return bound_; }

private:
    GSGlDevice *device_ = nullptr;
    std::unique_lock<std::recursive_mutex> lock_;
    void *prevDc_ = nullptr;
    void *prevRc_ = nullptr;
    bool changed_ = false;
    bool bound_ = false;
};

// 落点：GSGlDevice private 区新增成员（紧接 ownerThreadId_ 之后）
    mutable std::recursive_mutex contextMtx_;
    uint32_t windowCreatorOsTid_ = 0u;
    bool strictOwnerThread_ = false;
    bool forceGl33Context_ = false;
```

#### 补丁 d-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp`（替换 `GSGlScopedMakeCurrent`、`Initialize`、`MakeCurrentInternal`、`CreateOffscreenCoreContext` 版本探测段、`CleanupPlatformHandles`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp 替换 GSGlScopedMakeCurrent 构造/析构
GSGlScopedMakeCurrent::GSGlScopedMakeCurrent(GSGlDevice &device) noexcept
    : device_(&device),
      lock_(device.contextMtx_)
{
    bound_ = device_->MakeCurrentInternal(prevDc_, prevRc_, changed_);
}

GSGlScopedMakeCurrent::~GSGlScopedMakeCurrent() noexcept
{
    if (device_ != nullptr && changed_)
    {
        device_->RestoreCurrentInternal(prevDc_, prevRc_, changed_);
    }
    // lock_ 在 RestoreCurrentInternal 之后析构，保证 HGLRC 解绑/恢复后再放锁
}

// 落点：GSGlDevice::Initialize 中在 debugEnabled_ 解析之后追加：
    strictOwnerThread_ = config.strictOwnerThread || ReadEnvBool("PS2X_GL_STRICT_OWNER_THREAD", false);
    forceGl33Context_ = config.forceGl33Context || ReadEnvBool("PS2X_GL_FORCE_GL33", false);

// 落点：替换 GSGlDevice::MakeCurrentInternal
bool GSGlDevice::MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept
{
    outPrevDc = nullptr;
    outPrevRc = nullptr;
    outChanged = false;

#ifndef _WIN32
    return false;
#else
    if (hdc_ == nullptr || hglrc_ == nullptr || deviceLost_.load(std::memory_order_acquire))
    {
        return false;
    }

    // 外部上下文（如 raylib 主上下文）或显式严格单线程模式下禁止跨线程切换
    if ((!ownsContext_ || strictOwnerThread_) && std::this_thread::get_id() != ownerThreadId_)
    {
        MarkDeviceLost(ownsContext_ ? "owned GL context accessed from non-owner thread (strict mode)"
                                    : "adopted external GL context accessed from non-owner thread");
        return false;
    }

    HDC curDc = wglGetCurrentDC();
    HGLRC curRc = wglGetCurrentContext();
    if (curDc == static_cast<HDC>(hdc_) && curRc == static_cast<HGLRC>(hglrc_))
    {
        return true;
    }

    outPrevDc = static_cast<void *>(curDc);
    outPrevRc = static_cast<void *>(curRc);
    if (wglMakeCurrent(static_cast<HDC>(hdc_), static_cast<HGLRC>(hglrc_)) == FALSE)
    {
        MarkDeviceLost("wglMakeCurrent failed");
        return false;
    }
    outChanged = true;
    return true;
#endif
}

// 落点：替换 GSGlDevice::CreateOffscreenCoreContext 第 3 步版本尝试循环与句柄赋值段
    struct VersionAttempt
    {
        int major;
        int minor;
    };
    constexpr std::array<VersionAttempt, 6> kAttempts{{
        {4, 6},
        {4, 5},
        {4, 4},
        {4, 3},
        {4, 2},
        {3, 3},
    }};

    HGLRC realRc = nullptr;
    for (const VersionAttempt &attempt : kAttempts)
    {
        // PS2X_GL_FORCE_GL33=1 时跳过 4.6..4.2，直接创建 GL 3.3 Core
        if (forceGl33Context_ && (attempt.major > 3 || attempt.minor > 3))
        {
            continue;
        }
        const int contextFlags =
            kWglContextForwardCompatibleBitArb | (debugEnabled_ ? kWglContextDebugBitArb : 0);
        const int ctxAttribs[] = {
            kWglContextMajorVersionArb,
            attempt.major,
            kWglContextMinorVersionArb,
            attempt.minor,
            kWglContextProfileMaskArb,
            kWglContextCoreProfileBitArb,
            kWglContextFlagsArb,
            contextFlags,
            0,
        };

        realRc = pWglCreateCtxAttribs(realDc, nullptr, ctxAttribs);
        if (realRc != nullptr)
        {
            if (debugEnabled_)
            {
                std::fprintf(stderr, "[GS-GL] Created offscreen WGL Core context %d.%d.\n",
                             attempt.major, attempt.minor);
            }
            break;
        }
    }

    if (realRc == nullptr)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] Failed to create any WGL Core context.\n");
        }
        ReleaseDC(realWnd, realDc);
        DestroyWindow(realWnd);
        restoreSaved();
        return false;
    }

    hwnd_ = static_cast<void *>(realWnd);
    hdc_ = static_cast<void *>(realDc);
    hglrc_ = static_cast<void *>(realRc);
    windowCreatorOsTid_ = static_cast<uint32_t>(GetCurrentThreadId());
    ownsContext_ = true;

    restoreSaved();
    return true;

// 落点：替换 GSGlDevice::CleanupPlatformHandles
void GSGlDevice::CleanupPlatformHandles() noexcept
{
    std::lock_guard<std::recursive_mutex> lock(contextMtx_);
#ifdef _WIN32
    if (ownsContext_)
    {
        if (hglrc_ != nullptr)
        {
            if (wglGetCurrentContext() == static_cast<HGLRC>(hglrc_))
            {
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(static_cast<HGLRC>(hglrc_));
        }
        if (hdc_ != nullptr && hwnd_ != nullptr)
        {
            ReleaseDC(static_cast<HWND>(hwnd_), static_cast<HDC>(hdc_));
        }
        if (hwnd_ != nullptr)
        {
            HWND wnd = static_cast<HWND>(hwnd_);
            if (windowCreatorOsTid_ == static_cast<uint32_t>(GetCurrentThreadId()))
            {
                DestroyWindow(wnd);
            }
            else
            {
                // Windows 不允许跨线程 DestroyWindow；发送 WM_CLOSE 避免静默吞错
                PostMessageW(wnd, WM_CLOSE, 0, 0);
            }
        }
    }

    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    windowCreatorOsTid_ = 0u;
    ownsContext_ = false;

    if (opengl32Module_ != nullptr)
    {
        FreeLibrary(static_cast<HMODULE>(opengl32Module_));
        opengl32Module_ = nullptr;
    }
#else
    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    windowCreatorOsTid_ = 0u;
    ownsContext_ = false;
    opengl32Module_ = nullptr;
#endif
}
```

### 验证方式
1. 在 raylib 5.5 已创建主窗口并绑定主 `HGLRC` 的线程上，连续调用 100 次 `Initialize()` / `Shutdown()`，每次前后断言 `wglGetCurrentContext()` 与 raylib 主上下文完全一致，且 Windows 任务管理器 GDI / USER 对象句柄数无单调增长。
2. 开 `PS2X_GL_STRICT_OWNER_THREAD=1` 在子线程调用 `Submit()`，验证立即触发 `MarkDeviceLost` 并安全回退 `GSCpuBackend` 不崩溃。
3. 开 `PS2X_GL_FORCE_GL33=1` 启动，检查诊断日志 `Caps: GL 3.3`。

### 未验证风险
- 跨线程 `PostMessageW(WM_CLOSE)` 仅在原创建线程存在消息泵时才会真正回收隐藏窗口；若调用方在无消息循环的后台线程创建后又在主线程销毁，仍应由上层保证 `Initialize`/`Shutdown` 同线程配对。

---

## e) ABE / 透明图元走 GPU

### 裁决要点
- **先回答现状**：现有 glhw shader 与状态层 **已部分支持 ABE**（已映射 5 种 `(A,B,C,D)` 到 `glBlendEquationSeparate`/`glBlendFuncSeparate`/`glBlendColor`，shader 已支持 `tcc=0` 顶点 Alpha 与 `tcc=1` 纹理 Alpha 及 `0x80 == 1.0` 的 `alphaScale2x`），但存在 **3 处必须修补的缺陷**：
  1. **`alpha.fix > 0x80` 被静默截断**：`MapGsAlphaBlend` 对 `fix / 128.0f` 做了 `clamp(..., 1.0f)`，但 PS2 `FIX` 可达 `0xFF`（$\approx 1.992\times$），GL `glBlendColor` 无法表达 $> 1.0$，必须判 `Unsupported` 回退 CPU。
  2. **单源混合污染 FBO Alpha**：现有 shader 把 `o_color.a` 乘 `255/128` 供 `GL_SRC_ALPHA` 使用，但同时用 `srcAlpha=GL_ONE, dstAlpha=GL_ZERO` 写进 FBO，导致 CT32 帧缓冲 Alpha 被错误放大 2 倍（`0x80` 变成 `0xFF`）。补丁通过可选双源混合（`o_color` 保持原始未放大 Alpha，`o_blendAlpha` 输出 2x Alpha 供 `GL_SRC1_ALPHA`）根治。
  3. **可精确硬件化的组合覆盖不足**：补齐 `(2,0,2,1)`、`(1,0,0,0)`、`(1,0,2,0)`、`(0,2,0,2)`、`(0,2,2,2)` 及 `A==B` / `A=2,B=2` 退化组合，减少不必要的 CPU 回退，同时绝不一刀切过滤透明混合。

#### PS2 ALPHA `(A, B, C, D)` 映射与不支持判定表
PS2 公式：$C_{\text{out}} = \lfloor (A - B) \times C / 128 \rfloor + D$（$A,B,D \in \{0:\text{Cs}, 1:\text{Cd}, 2:0\}$；$C \in \{0:\text{As}, 1:\text{Ad}, 2:\text{FIX}\}$）

| 组别 | `(A, B, C, D)` | 数学语义 | GL `eqRgb` | `srcRgb` | `dstRgb` | `srcAlpha / dstAlpha` | 附加条件 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **支持** | `(0, 1, 0, 1)` | $(C_s - C_d)A_s + C_d$ | `FUNC_ADD` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE_MINUS_SRC_ALPHA` / `ONE_MINUS_SRC1_ALPHA` | `ONE / ZERO` | 常规半透 |
| **支持** | `(0, 2, 0, 1)` | $C_s A_s + C_d$ | `FUNC_ADD` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE` | `ONE / ZERO` | 粒子/光晕叠加 |
| **支持** | `(2, 0, 0, 1)` | $C_d - C_s A_s$ | `FUNC_REVERSE_SUBTRACT` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE` | `ONE / ZERO` | 阴影减法 |
| **支持** | `(1, 0, 0, 0)` | $C_s(1-A_s) + C_d A_s$ | `FUNC_ADD` | `ONE_MINUS_SRC_ALPHA` / `ONE_MINUS_SRC1_ALPHA` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE / ZERO` | 反向插值 |
| **支持** | `(0, 2, 0, 2)` | $C_s A_s$ | `FUNC_ADD` | `SRC_ALPHA` / `SRC1_ALPHA` | `ZERO` | `ONE / ZERO` | 预乘输出 |
| **支持** | `(0, 1, 2, 1)` | $(C_s - C_d)\text{FIX} + C_d$ | `FUNC_ADD` | `CONSTANT_ALPHA` | `ONE_MINUS_CONSTANT_ALPHA` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `(0, 2, 2, 1)` | $C_s \text{FIX} + C_d$ | `FUNC_ADD` | `CONSTANT_ALPHA` | `ONE` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `(2, 0, 2, 1)` | $C_d - C_s \text{FIX}$ | `FUNC_REVERSE_SUBTRACT` | `CONSTANT_ALPHA` | `ONE` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `(1, 0, 2, 0)` | $C_s(1-\text{FIX}) + C_d \text{FIX}$ | `FUNC_ADD` | `ONE_MINUS_CONSTANT_ALPHA` | `CONSTANT_ALPHA` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `(0, 2, 2, 2)` | $C_s \text{FIX}$ | `FUNC_ADD` | `CONSTANT_ALPHA` | `ZERO` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `A == B`（含 `2,2`） | $D$（$C_s / C_d / 0$） | `FUNC_ADD` | `D==0?ONE:ZERO` | `D==1?ONE:ZERO` | `ONE / ZERO` | 任意 `C` |
| **回退 CPU** | 任意 `C == 1` (`Ad`) | 依赖目标 Alpha 2x 倍率 | — | — | — | — | GL `DST_ALPHA` 缺 2x |
| **回退 CPU** | 任意 `C == 2` 且 `fix > 0x80` | 因子 $> 1.0$ 增益 | — | — | — | — | `BlendColor` 截断到 1.0 |
| **回退 CPU** | `(0,1,*,0)` / `(1,2,*,1)` / `(0,2,*,0)` 等双倍项 | 含 $2C_s$ 或 $2C_d$ 系数 | — | — | — | — | GL 单次混合无法表达 |
| **回退 CPU** | `PABE == 1` 或 `FBA != 0` | 逐像素条件 ABE / 写 Alpha 置顶位 | — | — | — | — | 已在 `EvaluateGlBatch` 拒绝 |

- **纹理 Alpha (`tcc`/`TEXA`) vs 顶点固定 Alpha**：
  - `tme == 0` 或 `tcc == 0`：Alpha 来自顶点色 `v_color.a`（`GSVertex::a`，`0x80 == 1.0`）。
  - `tme == 1 && tcc == 1`：Alpha 经 `ApplyTextureFunction` 由纹理 Alpha（CT32 原始 Alpha / CT24 `TEXA.TA0` / CT16 `TEXA.TA0|TA1|AEM` / CLUT Alpha）与顶点 Alpha 按 `TFX`（`MODULATE` 2x、`DECAL` 直取、`HIGHLIGHT` 相加、`HIGHLIGHT2` 直取）合成后再进入 Alpha Test 与 Blend。

### 完整函数级补丁

#### 补丁 e-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（`gs_gl_const` 增补双源混合因子）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 命名空间 gs_gl_const 内追加
inline constexpr GSGlEnum kSrc1Alpha = 0x8589u;
inline constexpr GSGlEnum kOneMinusSrc1Alpha = 0x88FBu;
```

#### 补丁 e-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` 与 `gs_gl_state.cpp`（扩展 `GSGlAlphaKind` 与 `MapGsAlphaBlend`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h 替换 enum class GSGlAlphaKind 与 MapGsAlphaBlend 声明
enum class GSGlAlphaKind : uint8_t
{
    Disabled = 0,
    SrcAlphaInvSrcAlpha = 1, // (Cs - Cd) * As + Cd
    AdditiveSrcAlpha = 2,    // Cs * As + Cd
    FixAlphaBlend = 3,       // (Cs - Cd) * FIX + Cd
    AdditiveFixAlpha = 4,    // Cs * FIX + Cd
    ReverseSubSrcAlpha = 5,  // Cd - Cs * As
    ReverseSubFixAlpha = 6,  // Cd - Cs * FIX
    InvSrcAlphaBlend = 7,    // (Cd - Cs) * As + Cs
    InvFixAlphaBlend = 8,    // (Cd - Cs) * FIX + Cs
    MulSrcAlpha = 9,         // Cs * As
    MulFixAlpha = 10,        // Cs * FIX
    CopySrc = 11,            // Cs (A == B, D == 0)
    KeepDst = 12,            // Cd (A == B, D == 1)
    ZeroOut = 13,            // 0  (A == B, D == 2)
    Unsupported = 255,
};

GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha, bool useDualSource = false) noexcept;
```

```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 替换 MapGsAlphaBlend，并在 EvaluateGlBatch 第 5 节接入开关
GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha, bool useDualSource) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // 1) A == B 退化为纯 D（与 C 无关，不会引入 Ad 或 >1.0 增益误差）
    if (alpha.a == alpha.b)
    {
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        if (alpha.d == 0u)
        {
            m.kind = GSGlAlphaKind::CopySrc;
            m.srcRgb = kGlOne;
            m.dstRgb = kGlZero;
            return m;
        }
        if (alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::KeepDst;
            m.srcRgb = kGlZero;
            m.dstRgb = kGlOne;
            return m;
        }
        if (alpha.d == 2u)
        {
            m.kind = GSGlAlphaKind::ZeroOut;
            m.srcRgb = kGlZero;
            m.dstRgb = kGlZero;
            return m;
        }
    }

    // 2) C == 1 (Ad) 需目标 Alpha 2x，GL 固定混合无法精确表达 -> 回退 CPU
    if (alpha.c == 1u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 3) C == 2 (FIX) 且 fix > 0x80 表示 >1.0 增益，GL BlendColor 会截断到 1.0 -> 回退 CPU
    if (alpha.c == 2u && alpha.fix > 0x80u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    const GSGlEnum srcA = useDualSource ? gs_gl_const::kSrc1Alpha : kGlSrcAlpha;
    const GSGlEnum invSrcA = useDualSource ? gs_gl_const::kOneMinusSrc1Alpha : kGlOneMinusSrcAlpha;
    const float fixNorm = static_cast<float>(alpha.fix) * (1.0f / 128.0f);

    // As 系列 (C == 0)
    if (alpha.c == 0u)
    {
        if (alpha.a == 0u && alpha.b == 1u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA; m.dstRgb = invSrcA;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 2u && alpha.b == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
            m.eqRgb = kGlFuncReverseSubtract; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 1u && alpha.b == 0u && alpha.d == 0u)
        {
            m.kind = GSGlAlphaKind::InvSrcAlphaBlend;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = invSrcA; m.dstRgb = srcA;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 2u)
        {
            m.kind = GSGlAlphaKind::MulSrcAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA; m.dstRgb = kGlZero;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
    }

    // FIX 系列 (C == 2, fix <= 0x80)
    if (alpha.c == 2u)
    {
        if (alpha.a == 0u && alpha.b == 1u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::FixAlphaBlend;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlOneMinusConstantAlpha;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::AdditiveFixAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 2u && alpha.b == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::ReverseSubFixAlpha;
            m.eqRgb = kGlFuncReverseSubtract; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 1u && alpha.b == 0u && alpha.d == 0u)
        {
            m.kind = GSGlAlphaKind::InvFixAlphaBlend;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlOneMinusConstantAlpha; m.dstRgb = kGlConstantAlpha;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 2u)
        {
            m.kind = GSGlAlphaKind::MulFixAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlZero;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
    }

    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

// 落点：EvaluateGlBatch 第 5 节替换原 Alpha 混合检查块
    // 5) Alpha 混合检查（PS2X_GL_ABE_GPU=0 时将全部 abe=1 回退 CPU 便于 A/B 排障）
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    if (st.prim.abe && !config.enableGpuAlphaBlend)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, config.enableDualSourceBlend);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
```

#### 补丁 e-3：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp` 与 `gs_gl_hw_backend.cpp`（双源混合可选输出 + `alphaScale2x` 完整判定）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp 新增 kFragmentFboDualSrcMain 并在 Initialize 中按 config.enableDualSourceBlend && supportsDualSourceBlend_ 选用
const char *kFragmentFboDualSrcMain = R"GLSL(
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blendAlpha;

void main()
{
    bool dropFrag = false;
    // 双源混合路径：关闭单源内的 alphaScale2x 覆盖，o_color.a 保留 PS2 原始未放大 Alpha 写入 FBO，
    // o_blendAlpha.a 承载 2x 混合系数供 GL_SRC1_ALPHA 使用
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    float scaledA = clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0);
    o_color = outCol;
    o_blendAlpha = vec4(0.0, 0.0, 0.0, scaledA);
}
)GLSL";

// 落点：GSGlShaders::Initialize 构造 fsFboSrc 处替换
    const bool useDualSrcShader = config.enableDualSourceBlend && supportsDualSourceBlend_;
    fsFboSrc = versionHeader + kFragmentCommonHelpers +
               (useDualSrcShader ? kFragmentFboDualSrcMain : kFragmentFboMain);
```

```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp FlushPendingLocked 替换 u.alphaScale2x 计算
    // 仅单源混合且使用 As 因子时需在 ShadeGsFragment 中 2x 放大 Alpha；
    // 双源混合下 o_blendAlpha.a 独立承载 2x，避免污染 FBO Alpha 通道
    const bool usesSrcAlphaFactor =
        (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::InvSrcAlphaBlend ||
         pending_->blend.kind == GSGlAlphaKind::MulSrcAlpha);
    const bool dualSrcActive = cfg_.enableDualSourceBlend && shaders_->SupportsDualSourceBlend();
    u.alphaScale2x = (usesSrcAlphaFactor && !dualSrcActive) ? 1u : 0u;
```

### 验证方式（逐像素自检用例）
构建 4 组 64×64 `CT32` 离屏自检（每组同时跑 `GSCpuBackend` 与 `GSGlHwBackend`，逐像素比对 `ReadVram`）：
1. **纯色叠加（Additive `Cs*As+Cd`）**：底色 `(40, 60, 80, 0x80)`，叠加顶点色 `(100, 100, 100, 0x40)`（`As=0x40` 即 `0.5`），预期 RGB 为 `(90, 110, 130)`（允许 $\pm 1$ 舍入误差）；开启 `PS2X_GL_DUAL_SRC_BLEND=1` 时验证目标 Alpha 保持 `0x40` 而非 `0x80`。
2. **纹理 Alpha（`tme=1, tcc=1, tfx=DECAL`, `(Cs-Cd)*As+Cd`）**：底色 `(200, 0, 0, 0x80)`，纹理像素 `(0, 200, 0, 0x40)`，预期 RGB 为 `(100, 100, 0)`。
3. **边界 `alpha=0` 与 `alpha=0x80 / 0xFF`**：
   - `As=0x00` 混合 `(Cs-Cd)*As+Cd`：结果必须严格等于底色 `Cd`；
   - `As=0x80` 混合 `(Cs-Cd)*As+Cd`：结果必须严格等于源色 `Cs`；
   - `As=0xFF` 与 `FIX=0xFF`：`FIX=0xFF` 验证 `diag_.rejectCounts[UnsupportedAlphaBlend]` 递增并回退 CPU 产出精确 2x 饱和值。
4. **Kill-switch 对照**：设置 `PS2X_GL_ABE_GPU=0`，确认全部透明图元 `cpuFallbackPrims` 递增且与 CPU 后端 0 差异。

### 未验证风险
- **As > 0x80（`0x81..0xFF`）**：当 `tme=1 && tcc=1` 时，CPU 准入阶段无法预知纹理像素内是否存在 `As > 0x80`；GL 硬件混合会将 `As * 255/128` 截断到 `1.0`（无法表达超亮过曝混合）。若后续实测游戏依赖 `As > 0x80` 的超饱和叠加，需通过 `PS2X_GL_ABE_GPU=0` 定位并按需扩展检测。
- **HD 4400 双源混合**：驱动 `20.19.15.4531` 虽支持 GL 4.3 / `GL_ARB_blend_func_extended`，但 `layout(location = 0, index = 1)` 在 GLSL 330 下需确认是否需要 `#extension GL_ARB_explicit_attrib_location` 或驱动版本校验（当前默认 `enableDualSourceBlend = false`，不影响默认路径）。
WebChannel 会话已建立并关闭 (SID=D9sTc8...NLWQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_ff4ece6494ecc750 requestId=r_6205ecfc864e29e6 responseId=rc_5445905601befcde
生成遥测: 出 21.9K tok · 解码 140.2 t/s (峰值 632) · 端到端 81.1 t/s · 首字 103.4s · 总 269.6s

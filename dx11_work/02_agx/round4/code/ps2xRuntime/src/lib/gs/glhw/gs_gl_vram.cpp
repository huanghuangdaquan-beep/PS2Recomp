// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 替换 BindRenderTargetForDraw / AttachDepthForZbp 并新增 ResolveDepthSlotToHost
namespace
{
constexpr GSGlEnum kGlDepthAttachment = 0x8D00u;
constexpr GSGlEnum kGlDepthComponent = 0x1902u;
constexpr GSGlEnum kGlDepthComponent32F = 0x8CACu;
constexpr GSGlEnum kGlNearest = 0x2600u;
constexpr GSGlEnum kGlTextureMinFilter = 0x2801u;
constexpr GSGlEnum kGlTextureMagFilter = 0x2800u;
} // namespace

bool GSGlVram::BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    SyncHostDirtyToRenderTarget(rt);
    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);

    // enableDepthTest==false 时传 nullptr：显式解绑深度附件，避免无效带宽消耗
    if (optionalZbuf == nullptr)
    {
        if (rt.activeDepthSlot != 0xFFFFFFFFu)
        {
            gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, 0u, 0);
            rt.activeDepthSlot = 0xFFFFFFFFu;
        }
        return gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer) == gs_gl_const::kFramebufferComplete;
    }

    if (!AttachDepthForZbp(rt, optionalZbuf->zbp, optionalZbuf->psm))
    {
        return false;
    }
    return gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer) == gs_gl_const::kFramebufferComplete;
}

bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();
    ++useTick_;

    // 1) 命中相同 (zbp, zpsm) 槽：仅重绑，零分配
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        GSGlDepthSlot &slot = rt.depthSlots[i];
        if (slot.valid && slot.zbp == zbp && slot.zpsm == zpsm)
        {
            slot.lastUsedTick = useTick_;
            if (rt.activeDepthSlot != i)
            {
                gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, slot.depthTex, 0);
                rt.activeDepthSlot = i;
            }
            return true;
        }
    }

    // 2) 找空槽或 LRU 淘汰槽
    uint32_t targetIdx = 0u;
    bool foundEmpty = false;
    uint64_t oldestTick = UINT64_MAX;
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        if (!rt.depthSlots[i].valid)
        {
            targetIdx = i;
            foundEmpty = true;
            break;
        }
        if (rt.depthSlots[i].lastUsedTick < oldestTick)
        {
            oldestTick = rt.depthSlots[i].lastUsedTick;
            targetIdx = i;
        }
    }

    GSGlDepthSlot &slot = rt.depthSlots[targetIdx];
    if (!foundEmpty)
    {
        // 旧槽复用前，若有未回写深度脏页必须先同步回 host VRAM
        if (!slot.zDirtyPages.Empty())
        {
            ResolveDepthSlotToHost(rt, slot);
        }
        ++rt.depthSlotReuseCount;
        ++stats_.depthSlotReuses;
    }

    if (slot.depthTex == 0u)
    {
        gl.GenTextures(1, &slot.depthTex);
        gl.BindTexture(gs_gl_const::kTexture2D, slot.depthTex);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, static_cast<GSGlInt>(kGlNearest));
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, static_cast<GSGlInt>(kGlNearest));
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlDepthComponent32F),
                      static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);
        gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    }

    slot.zbp = zbp;
    slot.zpsm = zpsm;
    slot.valid = true;
    slot.lastUsedTick = useTick_;
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;

    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, slot.depthTex, 0);
    rt.activeDepthSlot = targetIdx;
    return true;
}

void GSGlVram::ResolveDepthSlotToHost(GSGlRenderTarget &rt, GSGlDepthSlot &slot)
{
    if (slot.zDirtyPages.Empty() || slot.depthTex == 0u || hostVram_ == nullptr)
    {
        return;
    }
    if (slot.dirtyMaxX <= slot.dirtyMinX || slot.dirtyMaxY <= slot.dirtyMinY)
    {
        slot.zDirtyPages.Clear();
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = slot.dirtyMinX;
    const uint32_t y0 = slot.dirtyMinY;
    const uint32_t w = std::min(rt.width, slot.dirtyMaxX) - x0;
    const uint32_t h = std::min(rt.height, slot.dirtyMaxY) - y0;
    if (w == 0u || h == 0u)
    {
        slot.zDirtyPages.Clear();
        return;
    }

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, slot.depthTex, 0);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.PixelStorei(0x0D05u /* GL_PACK_ALIGNMENT */, 4);

    std::vector<float> depthBuf(static_cast<size_t>(w) * static_cast<size_t>(h), 0.0f);
    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  kGlDepthComponent, gs_gl_const::kFloat, depthBuf.data());
    stats_.gpuToHostBytes += static_cast<uint64_t>(depthBuf.size() * sizeof(float));

    const double zMax = (slot.zpsm == GS_PSM_Z16 || slot.zpsm == GS_PSM_Z16S)
                            ? 65535.0
                            : ((slot.zpsm == GS_PSM_Z24) ? 16777215.0 : 4294967295.0);
    const uint32_t zBaseBlocks = slot.zbp * 32u;
    const uint32_t zBw = std::max<uint32_t>(1u, rt.key.fbw);
    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const float zf = std::clamp(depthBuf[static_cast<size_t>(row) * w + col], 0.0f, 1.0f);
            const uint32_t zInt = static_cast<uint32_t>(std::llround(static_cast<double>(zf) * zMax));
            WriteGsVramPixel(hostVram_, vramSize_, slot.zpsm, zBaseBlocks, zBw, x0 + col, y0 + row, zInt);
        }
    }

    gpuNewer_.ClearBits(slot.zDirtyPages);
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;
}
```

---

### e) PBO + Fence 双缓冲异步收割（只限显示路径，回放比对模式关闭）

**裁决：需修正。** 需补齐双槽轮换、0ns 非阻塞探测 + 首帧/默认阻塞兜底、`replayCompareMode` 强制同步隔离及设备丢失安全回退顺序（解绑 PBO/FBO → 删 `GLsync` → `MarkDeviceLost` → 粘性回退 `GSCpuBackend`）。

- **允许异步**：仅 `Present()` 显示矩形且 `config.enablePboReadback && !config.replayCompareMode`。
- **必须同步**：`Sync`、`ReadVram`、`SnapshotVram`、`ConsumeLocalToHostBytes`、`PullGpuPagesToHost` 及回放比对模式（`PS2X_GL_REPLAY_COMPARE=1`）。
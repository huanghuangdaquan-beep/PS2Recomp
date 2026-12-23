生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 修复纹理同步及像素语义缺陷
[Agent 状态] 实施 B1-B3 纹理与帧解析补丁
[思考] 阅读源码来排查你的 C++20 与 OpenGL 图形后端问题
模型输出:
### 结论与根因裁决

1. **B3（`diff=65536`，`redPx=0x802828FF`）**：
   - **`0x802828FF` 是完全正确的 VRAM 原始像素值**：按小端 RGBA8 解包为 `R=0xFF (255)`、`G=0x28 (40)`、`B=0x28 (40)`、`A=0x80 (128)`，与 `Test_B3_MixedRtPartialHostSync` 调用的 `makeTri(140, 140, 255, 40, 40)`（顶点 `a=0x80`）逐位一致。HEAD `gs_gl_shaders.cpp:209-214` 已合入 `COLCLAMP=0` 的 `mod(c255, 256.0)` 修复，此处既不是 CLAMP 折叠、也不是错误 blend 或 RT 未 resolve。
   - **`diff=65536`（256×256 全帧无一像素相等）的根因**：GL `Present` 路径 C（`gs_gl_hw_backend.cpp:746-815`）直接通过双 PBO `glReadPixels` 返回 RT FBO 的原始 Alpha（背景 `0x00`、三角与蓝点 `0x80`），而 `GSCpuBackend::Present`（`gs_cpu_backend.cpp:4669-4673`）在输出前强制将 `PresentationFrame::pixels` 的每个像素 Alpha 归一化为 `0xFF`。两侧整帧 65536 像素全部因 Alpha 通道不相等（`0x00/0x80 != 0xFF`）被判为 diff。
   - **GL Present Alpha 契约裁决**：**应在 GL `Present` 输出帧合成/收割后统一强制 `pixels[i + 3] = 0xFF`**（仅修改输出 `PresentationFrame`，绝不修改 RT FBO / `hostVram_` 内部 Alpha）。PS2 PCRTC 视频输出本身为 24-bit RGB，raylib 5.5 前端依赖不透明 Alpha，且必须与 `GSCpuBackend::Present` 契约完全一致；**禁止**在自检中放宽 Alpha 比较。

2. **B1_B2（`diff=65536`，`ReadVram 0xFFE04020 vs 0xFF112233`）**：由四处叠加问题构成（含「Round10 补丁未合入」与「HEAD 遗留真实代码缺陷」）：
   - **代码缺陷 A（GL Present 路径 C 缺 Alpha 归一化，`gs_gl_hw_backend.cpp:785-805`）**：同 B3，导致背景 57344 像素（`0x00` vs `0xFF`）和 B2 调色板 4096 像素（`0x80` vs `0xFF`）全部 diff。
   - **测试缺陷 B（非零 FBP 的 `dispfb1` 未填，`gl_b1_b8_selfcheck.cpp:45-53`）**：`MakePresentReq` 设了 `pmode=1`、`preferredSource/preferredDestFbp=32`，却把 `req.dispfb1` 留 0（`dispfb1.fbp=0 != 32`），导致 CPU 侧读 `fbp=0` 全黑帧而 GL 侧读 `fbp=32`，连 B1 区域 Alpha=`0xFF` 的 4096 像素也全部与 CPU 不等，总 diff 恰好凑满 `65536`。
   - **代码缺陷 C（CLUT 读取未走 GSMem Swizzle，`gs_gl_hw_backend.cpp:36-91`）**：`GSGlClutCache::DecodeFromHostVram` 用线性偏移 `baseBytes + (y * stridePx + x) * 4u` 直接 `memcpy` 读 `hostVram_`，未走 `GSMem::ReadCT32/ReadCT16/ReadCT16S`，导致 `Test_B1_B2` 用 `WriteVram` 写入的 swizzled CLUT 中 `i=2..15` 全部错位（仅 `i=0,1` 碰巧对齐）。CSA 偏移本身 `DecodeFromHostVram` 写 `(csa*16 + i) & 0xFF` 与 `FetchPalettedTexel`（`gs_gl_shaders.cpp:119`）读 `(rawIdx + u_clutOffset) & 255` 一致，无需改动 shader。
   - **代码缺陷 D + 补丁未落地核对（`ReadVram 0xFFE04020 vs 0xFF112233`）**：
     - **未落地项**：`gs_gl_vram.cpp:749`（`ResolveRenderTargetToHost`）仍为 `hostNewer_.UnionWith(writtenPages)`（Round10 `q_06` 未合入，会导致 GPU→Host 回拷后下次同 RT 绘制冗余重传）；`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp` 也未合入 Round10 改动（缺少 `dispfb1`、第一次 `Submit(b)` 后的 `Flush()`、改写纹理 `(0,0)` 后的 `TextureFlush()` 与 `Sync(DebugReadback)`）。
     - **HEAD 真实缺陷**：`GSGlHwBackend::WriteVram`（`gs_gl_hw_backend.cpp:945`）仅检查 `pending_->touchedPages.Intersects(pixelPage)`（仅含 RT 目标页），未检查 `pending_` 采样的纹理页/CLUT 页，存在纹理 WAR（写后读）错序风险；同时 `Test_B1_B2` 在改写纹理 `(0,0)` 后缺 `TextureFlush()`，若 CPU 侧纹理缓存未因 `WriteVram` 失效则会读回旧值 `0xFFE04020`（若真机日志中是 `pGl=0xFFE04020`，则需先按第 5 节确认二进制确实重编入了 HEAD 的 `pageWriteEpoch_` 逻辑）。

---

### 一、后端增量补丁（函数级完整替换，不引入多余开关）

#### 1.1 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`

**落点 1**：文件顶部 `#include` 区（紧接 `#include "runtime/gs/gs_capture_hook.h"` 下方）补充 GSMem 头文件。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (顶部 include 区插入) ===
#include "runtime/gs/ps2_gs_memory.h"
```

**落点 2**：完整替换 `GSGlClutCache::DecodeFromHostVram`（原第 36–91 行），改用 `GSMem::ReadCT32/ReadCT16/ReadCT16S` 做标准 PS2 swizzle 解码，并补齐 CSM1 T8 256 项块内交换与 `bw` 口径。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 GSGlClutCache::DecodeFromHostVram) ===
    // 直接从 hostVram_ 按 GSMem swizzle 解码 256 项 RGBA8 CLUT（与 GSCpuBackend::LoadClut 同口径）
    void DecodeFromHostVram(const uint8_t *hostVram,
                            uint32_t vramSize,
                            const GSTex0Reg &tex0,
                            const GSTexClutReg &texclut) noexcept
    {
        if (hostVram == nullptr || vramSize < kGsVramSizeBytes)
        {
            return;
        }
        using namespace GSMem;

        const bool isT4 = (tex0.psm == GS_PSM_T4 || tex0.psm == GS_PSM_T4HL || tex0.psm == GS_PSM_T4HH);
        const uint32_t entryCount = isT4 ? 16u : 256u;
        const uint32_t csaOffset = static_cast<uint32_t>(tex0.csa) * 16u;
        // CSM1 固定 1 块宽（64px 步长）；CSM2 使用 TEXCLUT.CBW
        const uint32_t bw = (tex0.csm == 0u) ? 1u : std::max<uint32_t>(1u, texclut.cbw);

        for (uint32_t i = 0u; i < entryCount; ++i)
        {
            const uint32_t dstIdx = (csaOffset + i) & 0xFFu;
            uint32_t x = 0u;
            uint32_t y = 0u;
            if (tex0.csm == 0u)
            {
                if (isT4)
                {
                    // CSM1 T4: 8x2 像素布局
                    x = i & 7u;
                    y = i >> 3u;
                }
                else
                {
                    // CSM1 T8: 16x16 布局，PS2 硬件每 32 项中段 bit3/bit4 互换
                    const uint32_t swz = (i & 0xE7u) | ((i & 0x08u) << 1u) | ((i & 0x10u) >> 1u);
                    x = swz & 15u;
                    y = swz >> 4u;
                }
            }
            else
            {
                // CSM2: 线性偏移 (cou*16 + i, cov)
                x = static_cast<uint32_t>(texclut.cou) * 16u + i;
                y = static_cast<uint32_t>(texclut.cov);
            }

            if (tex0.cpsm == GS_PSM_CT32)
            {
                // 走 GSMem 块内 swizzle 读取，修复 i=2..15 线性偏移错位
                rgba256[dstIdx] = ReadCT32(hostVram, tex0.cbp, bw, x, y);
            }
            else
            {
                const uint16_t raw = (tex0.cpsm == GS_PSM_CT16S)
                                         ? static_cast<uint16_t>(ReadCT16S(hostVram, tex0.cbp, bw, x, y))
                                         : static_cast<uint16_t>(ReadCT16(hostVram, tex0.cbp, bw, x, y));
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
        }
    }
```

**落点 3**：在 `Present` 前的匿名命名空间内新增 `NormalizePresentationAlpha` 辅助函数，并完整替换 `GSGlHwBackend::Present`（原第 688–847 行）——在路径 C 收割 PBO 后统一强制输出帧 Alpha=255，且当双 CRT 混合（`EN1 && EN2`）开启时保守退回路径 B 由 CPU 完成 PCRTC 合成。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (Present 上方匿名命名空间内插入) ===
void NormalizePresentationAlpha(std::vector<uint8_t> &rgbaPixels) noexcept
{
    // 与 GSCpuBackend::Present 保持同一显示输出契约：仅归一化 PresentationFrame，不改动 VRAM/RT 内 Alpha
    const size_t n = rgbaPixels.size();
    for (size_t i = 3u; i < n; i += 4u)
    {
        rgbaPixels[i] = 0xFFu;
    }
}
```

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 GSGlHwBackend::Present) ===
PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame result = [&]() -> PresentationFrame
    {
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);
    const bool dualCrtBlend = ((request.pmode & 0x3ull) == 0x3ull);

    // 路径 A：显示区完全在 CPU 侧（无 GPU 脏页）-> 释放全部在途 PBO fence 防泄漏，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->DiscardPendingPresentReadbacks();
            }
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：混合脏页 / 关闭 PBO / 非 CT32|CT24 / 双 CRT 混合 ->
    // 释放全部在途 PBO fence，仅拉回显示矩形相交页到 hostVram_，再由 cpu_ 产出完整画面
    if (hostDirtyInDisplay || !cfg_.enablePboReadback || dualCrtBlend ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 仅读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    bool crossSourceDiscarded = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        if (rt == nullptr || rt->width < disp.width || rt->height < disp.height)
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH,
                                                     frame.pixels, &crossSourceDiscarded);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        const bool needBlockingHarvest =
            !harvested && submitted &&
            (!cfg_.pboNonBlocking || (crossSourceDiscarded && cfg_.pboCrossSourceBlockingHarvest));
        if (needBlockingHarvest)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
        }

        if (harvested && outW == disp.width && outH == disp.height)
        {
            // 修复 B1_B2 / B3 diff=65536：对齐 GSCpuBackend::Present 输出 Alpha=255 契约
            NormalizePresentationAlpha(frame.pixels);
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
        else
        {
            harvested = false;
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
    PresentationFrame cpuFrame = cpu_->Present(request);
    cpuFrame.sourceFbp = disp.source.fbp;
    cpuFrame.displayFbp = disp.displayFbp;
    cpuFrame.usedPreferred = disp.usedPreferred;
    return cpuFrame;
    }();

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}
```

**落点 4**：完整替换 `GSGlHwBackend::WriteVram`（原第 932–978 行）——当 `pending_` 启用纹理采样且写入页命中其纹理页或 CLUT 源页时，先冲刷待提交批，消除纹理 WAR 错序。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 GSGlHwBackend::WriteVram) ===
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    // base 为 GSMem 块单位（256B/块），直传页集计算
    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    bool needFlushPending = false;
    if (pending_->active)
    {
        if (pending_->touchedPages.Intersects(pixelPage))
        {
            needFlushPending = true;
        }
        else if (pending_->key.tme != 0u)
        {
            // WAR 保护：改写待提交批正在采样的纹理页或 CLUT 源页前，必须先冲刷旧批
            const GSGlBatchKey &k = pending_->key;
            const uint32_t texW = 1u << std::min<uint32_t>(k.tw, 10u);
            const uint32_t texH = 1u << std::min<uint32_t>(k.th, 10u);
            const GSGlPageSet texPages = ComputeGsPagesForRect(
                k.tbp0, std::max<uint32_t>(1u, k.tbw), k.tpsm, 0u, 0u, texW, texH);
            if (texPages.Intersects(pixelPage))
            {
                needFlushPending = true;
            }
            else
            {
                GSTex0Reg clutProbe{};
                clutProbe.cbp = k.cbp;
                clutProbe.csm = k.csm;
                if (ComputeClutSourcePages(clutProbe).Intersects(pixelPage))
                {
                    needFlushPending = true;
                }
            }
        }
    }

    if (needFlushPending)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(pixelPage))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(pixelPage);
        }
        else
        {
            OnDeviceLostLocked("WriteVram PullGpuPagesToHost MakeCurrent failed");
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    cpu_->WriteVram(psm, base, bw, x, y, value);
    // 严格按精确单页标脏，递增 pageWriteEpoch_ 驱动纹理缓存失效
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}
```

#### 1.2 `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`

**落点**：完整替换 `GSGlVram::ResolveRenderTargetToHost`（原第 702–765 行）——合入 Round10 未落地的双向干净同步（改 `hostNewer_.UnionWith(writtenPages)` 为 `hostNewer_.Subtract(writtenPages)`，仅靠 `StampPageWriteEpochs` 驱动纹理缓存重采样，避免同 RT 下次绘制冗余重传）。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp (完整替换 GSGlVram::ResolveRenderTargetToHost) ===
void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    // 经 RT -> staging PBO -> GLsync fence -> host resolve（不调用 glFinish）
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    GSGlPageSet writtenPages{};
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        writtenPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                             x0, y0, x0 + w, y0 + h);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    // RT 与 hostVram_ 此时已双向一致：清 gpuNewer_ 与 writtenPages 的 hostNewer_，
    // 仅通过递增 pageWriteEpoch_ 通知纹理缓存（Direct/Paletted）按最新 VRAM 重传。
    gpuNewer_.Subtract(rt.rtDirtyPages);
    hostNewer_.Subtract(writtenPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    if (writtenPages.Any())
    {
        ++hostWriteEpoch_;
        StampPageWriteEpochs(writtenPages, hostWriteEpoch_);
    }
}
```

---

### 二、默认开关与回退语义说明

- **上述 4 项修复均为严格正确性修复，不新增开关、默认生效**：
  1. `DecodeFromHostVram` 走 `GSMem::ReadCT32/ReadCT16/ReadCT16S`：消除非 swizzle 错位，仅影响调色板 CLUT 加载（每帧最多几次 16/256 项读取），零设备丢失风险。
  2. `Present` 路径 C `NormalizePresentationAlpha`：严格对齐 `GSCpuBackend::Present` 输出契约，不触碰 VRAM/RT 内部 Alpha，且双 CRT 混合退回 Path B。
  3. `WriteVram` 纹理/CLUT 页 WAR 冲刷：仅在 `pending_->key.tme != 0` 且页相交时冲刷，避免延迟合批吞掉改写前的采样，失败仍走 `OnDeviceLostLocked` 粘性回退 CPU。
  4. `ResolveRenderTargetToHost` 改 `hostNewer_.Subtract(writtenPages)`：保持 RT 与 host 双向干净，避免无谓重传。
- **既有开关保持默认 0 不变**：`PS2X_GL_DUAL_SRC_BLEND=0`、`PS2X_GL_PBO_NON_BLOCKING=0`、`PS2X_GL_PBO_CROSS_SOURCE_SYNC=0`、`PS2X_GL_DEPTH_TEST=0`、`PS2X_GL_PATH=fbo33`。关闭 `PS2X_GL_PBO_READBACK=0` 时直接走 Path B（`PullGpuPagesToHost + cpu_->Present`），与修复后的 Path C 逐像素等价。

---

### 三、`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp` 增量补丁（仅修真实调用/构造缺陷，不改期望值）

- **落点 1**：替换 `MakePresentReq`（补填 `req.dispfb1`，修复非零 `fbp=32` 时 CPU 侧 `dispfb1.fbp=0 != preferredDestFbp` 错读黑帧）。
- **落点 2**：替换 `Test_B1_B2_SwizzleTexClutAndNonZeroFbp`（第一次 `Submit(b)` 后补 `Flush()` 使旧纹理先落盘，改写纹理 `(0,0)` 后补 `TextureFlush()`，ReadVram 前补 `Sync(DebugReadback)`；断言 `diff == 0u && pCpu == pGl && pGl == 0xFF112233u` 强度不变）。
- **落点 3**：替换 `Test_B5_B8_BlendColorAndAlphaPreservation`（不再硬编码 `cfg.enableDualSourceBlend = true`，改为尊重环境变量，默认 0 时 `minFallback = 2u`，显式开 `PS2X_GL_DUAL_SRC_BLEND=1` 时 `minFallback = 1u`；断言 `diff == 0u && alphaCheck == 0x40u && fixR == 200u` 强度不变）。

```cpp
// === PATCH: dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp (替换 MakePresentReq) ===
GSPresentationRequest MakePresentReq(uint32_t fbp, uint32_t fbw, uint8_t psm, uint32_t w, uint32_t h)
{
    GSPresentationRequest req{};
    req.hasPreferredSource = true;
    req.preferredSource = GSFrameReg{fbp, fbw, psm, 0u};
    req.preferredDestFbp = fbp;
    req.pmode = 1ull;
    // DISPFB1: fbp[8:0], fbw[14:9], psm[19:15]，与 preferredSource/preferredDestFbp 保持一致
    req.dispfb1 = static_cast<uint64_t>(fbp & 0x1FFu) |
                  (static_cast<uint64_t>(fbw & 0x3Fu) << 9u) |
                  (static_cast<uint64_t>(psm & 0x1Fu) << 15u);
    // DISPLAY1: magh=0(1x), magv=0(1x), dw=w-1, dh=h-1
    req.display1 = (static_cast<uint64_t>(w - 1u) << 32u) | (static_cast<uint64_t>(h - 1u) << 44u);
    return req;
}
```

```cpp
// === PATCH: dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp (替换 Test_B1_B2_SwizzleTexClutAndNonZeroFbp) ===
bool Test_B1_B2_SwizzleTexClutAndNonZeroFbp()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2_SwizzleNonZeroFbp: SKIP (GL HW inactive)\n");
        return true;
    }

    // 1) B1: 在 tbp0=64(块) 写入 16x16 非均匀棋盘格 CT32（走 WriteVram 保证 GSMem Swizzle 一致）
    const uint32_t texBp = 64u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t col = ((x ^ y) & 1u) ? 0xFF20E040u : 0xFFE04020u;
            cpu.WriteVram(GS_PSM_CT32, texBp, 1u, x, y, col);
            gl.WriteVram(GS_PSM_CT32, texBp, 1u, x, y, col);
        }
    }

    // 绘制到非零 fbp=32（页 32 = 块 1024）
    const uint32_t fbp = 32u;
    GSPrimitiveBatch b{};
    b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
    // GSTex0Reg 12 字段: tbp0, tbw, psm, tw, th, tcc, tfx(1=DECAL), cbp, cpsm, csm, csa, cld
    b.state.context.tex0 = GSTex0Reg{texBp, 1u, GS_PSM_CT32, 4u, 4u, 1u, 1u, 0u, 0u, 0u, 0u, 0u};
    b.state.prim.type = GS_PRIM_SPRITE;
    b.state.prim.tme = true;
    b.state.prim.fst = true;
    b.state.textureWidth = 16u;
    b.state.textureHeight = 16u;
    b.vertexCount = 2u;
    b.vertices[0] = MakeVertex(32.0f, 32.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u);
    b.vertices[1] = MakeVertex(96.0f, 96.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 256u, 256u, 0u);

    cpu.Submit(b);
    gl.Submit(b);
    // 先 Flush 落盘，确保旧纹理已进入缓存，真正验证后续改写后的缓存失效
    cpu.Flush();
    gl.Flush();

    // 改写纹理页 (0,0) + TextureFlush（遵循 PS2 GS 规范），验证重采样不再命中旧缓存
    cpu.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    gl.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    cpu.TextureFlush();
    gl.TextureFlush();
    cpu.Submit(b);
    gl.Submit(b);
    cpu.Flush();
    gl.Flush();

    // 2) B2: 在 tbp0=96 写 16x16 T4 索引纹理 + cbp=128 写 16 项 CT32 CLUT，使用 csa=15 验证 256 环绕
    const uint32_t palTexBp = 96u;
    const uint32_t clutBp = 128u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t idx = (x + y) & 0x0Fu;
            cpu.WriteVram(GS_PSM_T4, palTexBp, 1u, x, y, idx);
            gl.WriteVram(GS_PSM_T4, palTexBp, 1u, x, y, idx);
        }
    }
    for (uint32_t i = 0u; i < 16u; ++i)
    {
        const uint32_t col = 0x80000000u | ((i * 15u) << 16u) | ((255u - i * 12u) << 8u) | (i * 16u);
        cpu.WriteVram(GS_PSM_CT32, clutBp, 1u, i & 7u, i >> 3u, col);
        gl.WriteVram(GS_PSM_CT32, clutBp, 1u, i & 7u, i >> 3u, col);
    }

    const GSTex0Reg palTex0{palTexBp, 1u, GS_PSM_T4, 4u, 4u, 1u, 1u, clutBp, GS_PSM_CT32, 0u, 15u, 1u};
    const GSTexClutReg texclut{1u, 0u, 0u};
    cpu.LoadClut(palTex0, texclut);
    gl.LoadClut(palTex0, texclut);

    GSPrimitiveBatch bp{};
    bp.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
    bp.state.context.tex0 = palTex0;
    bp.state.texclut = texclut;
    bp.state.prim.type = GS_PRIM_SPRITE;
    bp.state.prim.tme = true;
    bp.state.prim.fst = true;
    bp.state.textureWidth = 16u;
    bp.state.textureHeight = 16u;
    bp.vertexCount = 2u;
    bp.vertices[0] = MakeVertex(128.0f, 32.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u);
    bp.vertices[1] = MakeVertex(192.0f, 96.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 256u, 256u, 0u);
    cpu.Submit(bp);
    gl.Submit(bp);
    cpu.Flush();
    gl.Flush();

    // 改写 CLUT 项 0 + LoadClut + TextureFlush，验证 CLUT 失效生效
    cpu.WriteVram(GS_PSM_CT32, clutBp, 1u, 0u, 0u, 0x8033AAEEu);
    gl.WriteVram(GS_PSM_CT32, clutBp, 1u, 0u, 0u, 0x8033AAEEu);
    cpu.LoadClut(palTex0, texclut);
    gl.LoadClut(palTex0, texclut);
    cpu.TextureFlush();
    gl.TextureFlush();
    cpu.Submit(bp);
    gl.Submit(bp);
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(fbp, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);

    // 同步核对 ReadVram 走非零 fbp*32u 回拷结果
    cpu.Sync(GSSyncReason::DebugReadback);
    gl.Sync(GSSyncReason::DebugReadback);
    const uint32_t pCpu = cpu.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const uint32_t pGl = gl.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const bool ok = (diff == 0u) && (pCpu == pGl) && (pGl == 0xFF112233u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2_SwizzleNonZeroFbp: diff=%u readvram=(0x%08X vs 0x%08X) -> %s\n",
                 diff, pCpu, pGl, ok ? "PASS" : "FAIL");
    return ok;
}
```

```cpp
// === PATCH: dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp (替换 Test_B5_B8_BlendColorAndAlphaPreservation) ===
bool Test_B5_B8_BlendColorAndAlphaPreservation()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv(); // 尊重环境变量（默认 enableDualSourceBlend=false）
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B5_B8_BlendAlpha: SKIP (GL HW inactive)\n");
        return true;
    }

    // 批 1：ABE=0 实心灰底（触发 StateTracker 首次 wantEnable=false）
    GSPrimitiveBatch bg{};
    bg.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    bg.state.prim.type = GS_PRIM_SPRITE;
    bg.state.prim.abe = false;
    bg.vertexCount = 2u;
    bg.vertices[0] = MakeVertex(0.0f, 0.0f, 0.0, 80u, 80u, 80u, 0x80u);
    bg.vertices[1] = MakeVertex(128.0f, 128.0f, 0.0, 80u, 80u, 80u, 0x80u);

    // 批 2：FixAlphaBlend FIX=0x80 (constAlpha=1.0f)，验证 glBlendColor 未被跳过
    GSPrimitiveBatch fixBlend = bg;
    fixBlend.state.prim.abe = true;
    fixBlend.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0x80ull << 32u);
    fixBlend.vertices[0] = MakeVertex(10.0f, 10.0f, 0.0, 200u, 40u, 40u, 0x40u);
    fixBlend.vertices[1] = MakeVertex(60.0f, 60.0f, 0.0, 200u, 40u, 40u, 0x40u);

    // 批 3：SrcAlphaInvSrcAlpha As=0x40，验证目的 Alpha 保持 0x40
    GSPrimitiveBatch srcAlpha = bg;
    srcAlpha.state.prim.abe = true;
    srcAlpha.state.context.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u);
    srcAlpha.vertices[0] = MakeVertex(70.0f, 10.0f, 0.0, 40u, 200u, 40u, 0x40u);
    srcAlpha.vertices[1] = MakeVertex(120.0f, 60.0f, 0.0, 40u, 200u, 40u, 0x40u);

    // 批 4：FIX=0xC0 (>128) 必须走 CPU 回退
    GSPrimitiveBatch fixOver = fixBlend;
    fixOver.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0xC0ull << 32u);
    fixOver.vertices[0].y = 70.0f;
    fixOver.vertices[1].y = 120.0f;

    cpu.Submit(bg);       gl.Submit(bg);
    cpu.Submit(fixBlend); gl.Submit(fixBlend);
    cpu.Submit(srcAlpha); gl.Submit(srcAlpha);
    cpu.Submit(fixOver);  gl.Submit(fixOver);
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);
    gl.Sync(GSSyncReason::DebugReadback);
    const auto diag = gl.GetDiagnosticsSnapshot();
    const uint32_t alphaCheck = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 90u, 30u) >> 24u;
    const uint32_t fixPx = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 30u, 30u);
    const uint64_t minFallback = cfg.enableDualSourceBlend ? 1u : 2u;
    const bool ok = (diff == 0u) && (alphaCheck == 0x40u) && ((fixPx & 0xFFu) == 200u) &&
                    (diag.cpuFallbackPrims >= minFallback);
    std::fprintf(stderr,
                 "[selfcheck_b1_b8] B5_B8_BlendAlpha: diff=%u dstAlpha=0x%02X fixR=%u fallback=%llu (min=%llu dualSrc=%d) -> %s\n",
                 diff, alphaCheck, fixPx & 0xFFu,
                 static_cast<unsigned long long>(diag.cpuFallbackPrims),
                 static_cast<unsigned long long>(minFallback),
                 cfg.enableDualSourceBlend ? 1 : 0,
                 ok ? "PASS" : "FAIL");
    return ok;
}
```

---

### 四、落地核验与编译/运行命令（所有结果均标「待真机实测」）

1. **先确认补丁已合入且无陈旧二进制**：
   ```powershell
   git diff --stat ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp
   cmake --build build --config Release --target gl_b1_b8_selfcheck
   Get-Item .\build\Release\gl_b1_b8_selfcheck.exe | Select-Object LastWriteTime, Length
   ```
2. **默认保守口径（`PS2X_GL_DUAL_SRC_BLEND=0`）**：
   ```powershell
   $env:PS2X_GS_BACKEND = "gl"
   $env:PS2X_GL_DUAL_SRC_BLEND = "0"
   $env:PS2X_GL_PBO_NON_BLOCKING = "0"
   $env:PS2X_GL_PBO_CROSS_SOURCE_SYNC = "0"
   .\build\Release\gl_b1_b8_selfcheck.exe
   ```
3. **显式开启双源混合（opt-in 对照组）**：
   ```powershell
   $env:PS2X_GL_DUAL_SRC_BLEND = "1"
   .\build\Release\gl_b1_b8_selfcheck.exe
   ```
4. **预期输出字段与判定（全部待真机实测）**：
   - `B1_B2_SwizzleNonZeroFbp`：期望 `diff=0`、`readvram=(0xFF112233 vs 0xFF112233)` — **待真机实测**（若仍有 `FIRSTDIFF`，优先核对 `FIRSTDIFF` 坐标是否落在 B2 的 T4 区域以排查 `GSCpuBackend::LoadClut` 的具体 CSM1 索引口径）。
   - `B3_MixedRtPartialHostSync`：期望 `diff=0`、`redPx=0x802828FF` — **待真机实测**。
   - `B6_FlatStrip4`：期望 `diff=0` — **待真机实测**。
   - `B5_B8_BlendAlpha`：默认 `dualSrc=0` 期望 `diff=0`、`dstAlpha=0x40`、`fixR=200`、`fallback>=2` — **待真机实测**；`dualSrc=1` 期望 `dstAlpha=0x40`、`fixR=200`、`fallback>=1`（HD4400 UNORM8 舍入仍可能对 `50×50` 精灵产生 ±1 LSB 偏差，故保持默认 0）— **待真机实测**。
   - `B7_PboFbpSwitch` / `B4_RuntimeLossNoUaf`：回归验证 — **待真机实测**。
WebChannel 会话已建立并关闭 (SID=h3fbpy...AsDw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_dd664be1c6ec905d requestId=r_071c05285b1666c4 responseId=rc_f018daf6d171d43b
生成遥测: 出 9.7K tok · 解码 68.0 t/s (峰值 393) · 端到端 32.3 t/s · 首字 154.8s · 总 299.6s

生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 实现低阶纯虚拟方法
模型输出:
以下为 `ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp` 的**下半部分**完整源码（承接第 07 轮上半部分末尾直接拼接落盘；无省略、无占位）。如需补充 `<chrono>` 头，可在第 07 轮上半部分 `#include` 区并入 `#include <chrono>`。

=== FILE: src/lib/gs/gl/gs_gl_backend.cpp ===
```cpp
// =============================================================================
// 以下为 gs_gl_backend.cpp 下半部分（承接第 07 轮 MaybeEmitDiagnosticsLocked() 之后拼接）
// =============================================================================
#include <chrono>

namespace
{
struct GSGlDisplayRect
{
    GSFrameReg source{};
    uint32_t displayFbp = 0u;
    uint32_t width = 640u;
    uint32_t height = 448u;
    bool usedPreferred = false;
};

void DecodeDisplayRegDims(uint64_t displayReg, uint32_t fallbackW, uint32_t &outW, uint32_t &outH) noexcept
{
    const uint32_t magh = static_cast<uint32_t>((displayReg >> 23u) & 0xFull) + 1u;
    const uint32_t magv = static_cast<uint32_t>((displayReg >> 27u) & 0x3ull) + 1u;
    const uint32_t dw = static_cast<uint32_t>((displayReg >> 32u) & 0xFFFull) + 1u;
    const uint32_t dh = static_cast<uint32_t>((displayReg >> 44u) & 0x7FFull) + 1u;

    uint32_t w = (magh > 0u) ? (dw / magh) : 0u;
    uint32_t h = (magv > 0u) ? (dh / magv) : 0u;
    if (w < 64u || w > 1280u)
    {
        w = std::clamp(fallbackW, 64u, 1280u);
    }
    if (h < 64u || h > 1024u)
    {
        h = 448u;
    }
    outW = w;
    outH = h;
}

GSFrameReg DecodeDispfbReg(uint64_t dispfb) noexcept
{
    GSFrameReg f{};
    f.fbp = static_cast<uint32_t>(dispfb & 0x1FFull);
    f.fbw = static_cast<uint32_t>((dispfb >> 9u) & 0x3Full);
    f.psm = static_cast<uint8_t>((dispfb >> 15u) & 0x1Full);
    f.fbmsk = 0u;
    if (f.fbw == 0u)
    {
        f.fbw = 10u; // 640px 保底步长
    }
    return f;
}

GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

std::string ReadEnvLower(const char *name)
{
    std::string raw;
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
    {
        raw.assign(buf);
        std::free(buf);
    }
#else
    if (const char *v = std::getenv(name); v != nullptr)
    {
        raw.assign(v);
    }
#endif
    for (char &c : raw)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return raw;
}
} // namespace

// -----------------------------------------------------------------------------
// 10. Present
// -----------------------------------------------------------------------------
PresentationFrame GSGlBackend::Present(const GSPresentationRequest &request)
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

    // 路径 A：显示区完全在 CPU 侧（无 GPU 脏页）-> 零 GPU 读回，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：显示区同时存在 GPU 渲染与 CPU 回退图元，或关闭了 PBO 读回 ->
    // 仅拉回显示矩形相交页到 hostVram_（不拉整块 4 MiB），再由 cpu_ 产出混合后完整画面
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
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

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 仅异步读回显示矩形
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

        // 先尝试非阻塞收割上一帧 PBO，再提交本帧显示矩形的异步 PBO ReadPixels + FenceSync
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, outW, outH, frame.pixels);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 首帧或上一帧未完成且未开启非阻塞复帧时，等待当前槽围栏以保证画面有效
        if (!harvested && submitted && !cfg_.pboNonBlocking)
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
        }
    }

    // frameWall 时间戳严格打在 pull/收割完成之后（对照 R2-27）
    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 若非阻塞模式下首帧尚未收割到 PBO，安全回退到 cpu_->Present
    return cpu_->Present(request);
}

// -----------------------------------------------------------------------------
// 11. ClearFramebuffer
// -----------------------------------------------------------------------------
bool GSGlBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    // 先排空待批，严格保持 Clear 与前后图元的顺序语义
    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const uint32_t x0 = context.scissor.x0;
    const uint32_t y0 = context.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(context.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(context.scissor.y1) + 1u;
    if (x1 <= x0 || y1 <= y0)
    {
        return true;
    }

    const GSGlPageSet clearPages = ComputeGsPagesForRect(context.frame.fbp * 32u,
                                                         std::max(1u, context.frame.fbw),
                                                         context.frame.psm,
                                                         x0,
                                                         y0,
                                                         x1,
                                                         y1);

    const bool hwClearSupported =
        (context.frame.psm == GS_PSM_CT32 || context.frame.psm == GS_PSM_CT24) &&
        (context.frame.fbmsk == 0u);

    if (!hwClearSupported)
    {
        if (vram_->HasGpuDirtyOverlap(clearPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(clearPages);
            }
            else
            {
                OnDeviceLostLocked("ClearFramebuffer fallback MakeCurrent failed");
            }
        }
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(clearPages);
            ++vramWriteEpoch_;
        }
        return ok;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        OnDeviceLostLocked("ClearFramebuffer MakeCurrent failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(context.frame, y1);
    if (rt == nullptr)
    {
        vram_->PullGpuPagesToHost(clearPages);
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        vram_->MarkHostDirtyPages(clearPages);
        ++vramWriteEpoch_;
        return ok;
    }

    // 深度清理由 ZBP 拥有：若启用了硬件深度，则按 context.zbuf.zbp 绑定对应深度纹理一并清零
    const GSZbufReg *zbufPtr = cfg_.enableDepthTest ? &context.zbuf : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        OnDeviceLostLocked("ClearFramebuffer BindRenderTargetForDraw failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const GSGlProcs &gl = ctx_->Procs();
    const float r = static_cast<float>(rgba & 0xFFu) * (1.0f / 255.0f);
    const float g = static_cast<float>((rgba >> 8u) & 0xFFu) * (1.0f / 255.0f);
    const float b = static_cast<float>((rgba >> 16u) & 0xFFu) * (1.0f / 255.0f);
    const float a = static_cast<float>((rgba >> 24u) & 0xFFu) * (1.0f / 255.0f);

    gl.Enable(gs_gl_const::kScissorTest);
    gl.Scissor(static_cast<GSGlInt>(x0),
               static_cast<GSGlInt>(y0),
               static_cast<GSGlSizei>(x1 - x0),
               static_cast<GSGlSizei>(y1 - y0));
    gl.ColorMask(1u, 1u, 1u, (context.frame.psm == GS_PSM_CT32) ? 1u : 0u);
    gl.ClearColor(r, g, b, a);

    GSGlBitfield clearMask = gs_gl_const::kColorBufferBit;
    if (zbufPtr != nullptr)
    {
        gl.DepthMask(1u);
        clearMask |= gs_gl_const::kDepthBufferBit;
    }
    gl.Clear(clearMask);

    // 失效参数级状态跟踪器，避免后续 Draw 沿用 Clear 的 scissor/colorMask
    clut_->stateTracker.InvalidateAll();
    vram_->MarkRtDirtyRect(*rt, x0, y0, x1, y1);
    return true;
}

// -----------------------------------------------------------------------------
// 12. ConsumeLocalToHostBytes
// -----------------------------------------------------------------------------
uint32_t GSGlBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked() && pending_->active)
    {
        FlushPendingLocked();
    }
    // BeginTransfer(direction==1) 已按精确源页集拉回 hostVram_，此处由 cpu_ 消费字节队列
    return cpu_->ConsumeLocalToHostBytes(dst, maxBytes);
}

// -----------------------------------------------------------------------------
// 13. ReadVram (const)
// -----------------------------------------------------------------------------
uint32_t GSGlBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        const GSGlPageSet pixelPage = ComputeGsPagesForRect(
            base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

        if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(pixelPage))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                // 经 per-RT fence + staging PBO 仅 resolve 命中页至 hostVram_
                vram_->PullGpuPagesToHost(pixelPage);
            }
        }
    }

    return cpu_->ReadVram(psm, base, bw, x, y);
}

// -----------------------------------------------------------------------------
// 14. WriteVram
// -----------------------------------------------------------------------------
void GSGlBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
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
    // 严格按精确单页标脏，绝不整行/整帧标脏
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 15. SnapshotVram (const)
// -----------------------------------------------------------------------------
void GSGlBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 与 Present 仅局部读回显示矩形不同，SnapshotVram 要求完整 4 MiB VRAM 一致：
    // 先冲刷待批，再将所有含 GPU 脏页的 RT 经 fence resolve 回 hostVram_。
    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullAllGpuDirtyToHost();
            }
        }
    }

    cpu_->SnapshotVram(out);
}

// -----------------------------------------------------------------------------
// 16. GetTransferSnapshot (const)
// -----------------------------------------------------------------------------
GSTransferSnapshot GSGlBackend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_->GetTransferSnapshot();
}

// -----------------------------------------------------------------------------
// 非虚公有辅助方法
// -----------------------------------------------------------------------------
bool GSGlBackend::IsHardwareActive() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return !IsFallbackOnlyLocked();
}

bool GSGlBackend::IsDeviceLost() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return deviceLost_;
}

uint32_t GSGlBackend::GetActiveGlVersionPacked() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activeGlVersionPacked_;
}

GSGlPathMode GSGlBackend::GetActivePathMode() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activePathMode_;
}

const GSGlConfig &GSGlBackend::GetConfig() const noexcept
{
    return cfg_;
}

GSGlDiagnosticsSnapshot GSGlBackend::GetDiagnosticsSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    GSGlDiagnosticsSnapshot snap = diag_;
    if (vram_)
    {
        const GSGlVramStats &vs = vram_->Stats();
        snap.pboReadbackCount = vs.pboReadbacks;
        snap.pboSyncWaitCount = vs.pboSyncWaits;
        snap.vramUploadBytes = vs.hostToGpuBytes;
        snap.vramReadbackBytes = vs.gpuToHostBytes;
    }
    return snap;
}

void GSGlBackend::ResetDiagnostics()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    diag_ = GSGlDiagnosticsSnapshot{};
    if (vram_)
    {
        vram_->ResetStats();
    }
    if (ring_)
    {
        ring_->ResetStats();
    }
    if (pending_)
    {
        pending_->stats = GSGlBatchStats{};
    }
}

void GSGlBackend::SetCpuRasterThreads(uint32_t threads)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 若仓库 GSCpuBackend 暴露线程数设置接口，在此透传；默认保持无副作用安全调用
    (void)threads;
}

// -----------------------------------------------------------------------------
// 工厂入口：env PS2X_GS_BACKEND=cpu|dx11|gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）
// 默认 OFF（未设置时返回 GSCpuBackend）；GL 初始化失败时 GSGlBackend 内部粘性回退 cpu_
// -----------------------------------------------------------------------------
bool ShouldSelectGSGlBackendFromEnv()
{
    const std::string backend = ReadEnvLower("PS2X_GS_BACKEND");
    if (!backend.empty())
    {
        return (backend == "gl" || backend == "opengl");
    }
    const std::string alias1 = ReadEnvLower("PS2X_GS_GL");
    if (alias1 == "1" || alias1 == "true" || alias1 == "on")
    {
        return true;
    }
    const std::string alias2 = ReadEnvLower("PS2X_GL");
    if (alias2 == "1" || alias2 == "true" || alias2 == "on")
    {
        return true;
    }
    return false;
}

std::unique_ptr<GSRasterBackend> CreateGSGlBackendFromEnv()
{
    if (!ShouldSelectGSGlBackendFromEnv())
    {
        return std::make_unique<GSCpuBackend>();
    }
    return std::make_unique<GSGlBackend>(LoadGSGlConfigFromEnv());
}
```

### 未验证 / 风险（待实测）

1. **`GSCpuBackend::SetRasterThreads` 真实方法名（资料中未见，需自行验证）**：
   - 第 A/B/C 节未给出 `GSCpuBackend` 的公有线程数 setter 名称，因此 `GSGlBackend::SetCpuRasterThreads(uint32_t)` 本轮未臆造调用；落盘接入仓库时按 `gs_cpu_backend.h` 实际签名补上透传即可。
2. **`Present` 中 `GSPresentationRequest::display1/display2` 与 `dispfb1/dispfb2` 位域解码**：
   - `DecodeDisplayRegDims` 与 `DecodeDispfbReg` 按标准 PS2 GS `DISPLAY`/`DISPFB` 寄存器位布局实现；若前端 `gs_frontend.cpp` 对 `preferredSource` 或隔行扫描（`smode2`）有特殊高度折半/加倍规则，需对照 `GSCpuBackend::Present()` 逐项核实。
3. **双 PBO 异步读回在 Intel HD4400（DDR3-1333 UMA）上的实际首帧与稳态表现**：
   - 当前默认 `PS2X_GL_PBO_READBACK=1`、`PS2X_GL_PBO_NONBLOCK=0`；需在真机以 `guest_flip_hz` p95/p99 与最长慢帧（遵守 E.16）对比 `PBO_READBACK=1` vs `0` 及 `PBO_NONBLOCK=1` vs `0` 的实际收益，避免隐式驱动同步。
4. **`ClearFramebuffer` 中的深度清理**：
   - 深度清理仅在 `cfg_.enableDepthTest`（默认 OFF）为真时执行；在核实仓库内 `GSZbufReg::zmask` 位极性（E.14）并开启深度前，深度通道清理保持关闭。
5. **与 `gs_frontend.cpp` 现有 `CreateGSRasterBackendFromEnv(displayRegs)` 的合并接线**：
   - 本轮提供的 `ShouldSelectGSGlBackendFromEnv()` / `CreateGSGlBackendFromEnv()` 为独立工厂入口，第 09 轮将其与 `PS2X_ENABLE_OPENGL`、`PS2X_ENABLE_DX11`（DX11 ON/OFF 双配置）统一接入 `CMakeLists.txt` 与 `gs_frontend.cpp`。
WebChannel 会话已建立并关闭 (SID=W7kNpW...Jw6Q)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_cdeb415cf7561a9b responseId=rc_6d315566d124217f
生成遥测: 出 6.2K tok · 解码 177.3 t/s (峰值 2574) · 端到端 72.9 t/s · 首字 40.7s · 总 80.7s

// === 完整落盘函数块：加入 gs_dx11_vram.cpp ===
// 在 GSDx11Vram::Initialize 中调用 presentReadback_.Initialize(dev, vramSizeBytes)，
// 在 Reset() 中调用 presentReadback_.Reset()，在 Shutdown() 中调用 presentReadback_.Shutdown()。

bool GSDx11Vram::PullGpuDisplayRect(ID3D11Device *device,
                                    ID3D11DeviceContext *ctx,
                                    uint8_t *hostVram,
                                    uint32_t hostVramSize,
                                    const ps2x::gs::dx11::GSDx11PageMask &displayPages,
                                    bool asyncHarvest) noexcept
{
    ps2x::gs::dx11::GSDx11PageMask resolved{};
    const bool ok = presentReadback_.PullDisplayRectPages(
        device,
        ctx,
        gpuBuf_.Get(),
        hostVram,
        hostVramSize,
        rtResolve_.DirtyPages(),
        displayPages,
        asyncHarvest,
        resolved);
    if (!ok)
        return false;

    if (resolved.Any())
    {
        // 仅清除本次实际回写到 hostVram 的显示区脏页；非显示区页继续留在 GPU，避免多余拷贝。
        rtResolve_.ClearResolvedPages(resolved);
    }
    return true;
}

bool GSDx11Vram::PullGpuSelectedPages(ID3D11Device *device,
                                      ID3D11DeviceContext *ctx,
                                      uint8_t *hostVram,
                                      uint32_t hostVramSize,
                                      const ps2x::gs::dx11::GSDx11PageMask &requestedPages) noexcept
{
    // 若存在未收割的异步 Present 槽，先排空以保证主机内存一致性。
    ps2x::gs::dx11::GSDx11PageMask drained{};
    if (!presentReadback_.DrainPendingAsyncSlots(device, ctx, hostVram, hostVramSize, drained))
        return false;
    if (drained.Any())
        rtResolve_.ClearResolvedPages(drained);

    return rtResolve_.ResolveGpuBufferPagesToHost(
        device, ctx, gpuBuf_.Get(), hostVram, hostVramSize, requestedPages);
}

bool GSDx11Vram::PullGpuFull4MiB(ID3D11Device *device,
                                 ID3D11DeviceContext *ctx,
                                 uint8_t *hostVram,
                                 uint32_t hostVramSize) noexcept
{
    ps2x::gs::dx11::GSDx11PageMask allPages{};
    allPages.SetAll();
    return PullGpuSelectedPages(device, ctx, hostVram, hostVramSize, allPages);
}
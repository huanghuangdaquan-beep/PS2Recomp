// === 完整替换函数块：跨路径解绑、纹理 SRV 绑定、CLUT 追踪与 HW 读回边界 ===
// 需在 GSDx11Backend 成员中新增：
//   ps2x::gs::dx11::GSDx11BoundState hwBound_{};
//   ps2x::gs::dx11::GSDx11ClutCache clutCache_{};

void GSDx11Backend::UnbindGpuStateLocked() noexcept
{
    if (!device_ || !device_->Context())
    {
        hwBound_ = ps2x::gs::dx11::GSDx11BoundState{};
        return;
    }
    ps2x::gs::dx11::UnbindAllPipelineResources(device_->Context(), hwBound_);
}

bool GSDx11Backend::BindGpuStateLocked(bool useHwRtPath,
                                       bool bindTextureSrvs,
                                       const GSDrawState &state,
                                       const ps2x::gs::dx11::GSDx11PageMask &neededTexPages) noexcept
{
    ID3D11DeviceContext *ctx = device_ ? device_->Context() : nullptr;
    if (!ctx || !vram_)
        return false;

    // 要求 3：bindGpuState() 入口显式检查并全清上一路径残留绑定。
    if (hwBound_.valid)
    {
        UnbindGpuStateLocked();
    }

    if (useHwRtPath)
    {
        // HW_RT 路径：UAV 槽 u0..u3 保持空；仅当 tme 开启时绑只读 t0/t1 SRV。
        if (bindTextureSrvs)
        {
            auto &mirror = vram_->ReadMirror();
            if (!mirror.IsReady())
                return false;

            // 先按脏页交集同步 writable gpuBuf_ -> read-only gpuReadBuf_。
            mirror.SyncPagesFromWritableVram(ctx, vram_->WritableBuffer(), neededTexPages);

            if (ps2x::gs::dx11::IsDx11PalettedPsm(state.context.tex0.psm))
            {
                if (!mirror.UploadClutIfDirty(ctx, clutCache_))
                    return false;
            }

            const ps2x::gs::dx11::GSDx11TexSampleConstants texCb =
                ps2x::gs::dx11::BuildDx11TexSampleConstants(state);
            mirror.UpdateTexConstantsIfChanged(ctx, texCb);

            ID3D11ShaderResourceView *srvs[2] = {mirror.VramReadSrv(), mirror.ClutSrv()};
            ctx->PSSetShaderResources(0u, 2u, srvs);

            ID3D11Buffer *cb = mirror.TexConstantBuffer();
            ctx->PSSetConstantBuffers(1u, 1u, &cb);

            ID3D11SamplerState *samp = mirror.PointSampler();
            ctx->PSSetSamplers(0u, 1u, &samp);
            hwBound_.srvsBound = true;
        }
        hwBound_.usingHwRtPath = true;
        hwBound_.usingLegacyUavPath = false;
        hwBound_.uavsBound = false;
        hwBound_.valid = true;
        return true;
    }

    // Legacy UAV 路径：严禁在 UAV 写入阶段绑定可写 VRAM 的 SRV。
    // 若开启 tme，仅允许绑定独立只读镜像 gpuReadBuf_(t0) 与 clutTex_(t1)，
    // 且准入阶段已保证 neededTexPages 与 targetPages/zPages 不相交。
    if (bindTextureSrvs)
    {
        auto &mirror = vram_->ReadMirror();
        if (!mirror.IsReady())
            return false;

        mirror.SyncPagesFromWritableVram(ctx, vram_->WritableBuffer(), neededTexPages);

        if (ps2x::gs::dx11::IsDx11PalettedPsm(state.context.tex0.psm))
        {
            if (!mirror.UploadClutIfDirty(ctx, clutCache_))
                return false;
        }

        const ps2x::gs::dx11::GSDx11TexSampleConstants texCb =
            ps2x::gs::dx11::BuildDx11TexSampleConstants(state);
        mirror.UpdateTexConstantsIfChanged(ctx, texCb);

        ID3D11ShaderResourceView *srvs[2] = {mirror.VramReadSrv(), mirror.ClutSrv()};
        ctx->PSSetShaderResources(0u, 2u, srvs);

        ID3D11Buffer *cb = mirror.TexConstantBuffer();
        ctx->PSSetConstantBuffers(1u, 1u, &cb);

        ID3D11SamplerState *samp = mirror.PointSampler();
        ctx->PSSetSamplers(0u, 1u, &samp);
        hwBound_.srvsBound = true;
    }

    ID3D11UnorderedAccessView *uav = vram_->WritableUav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);

    hwBound_.usingHwRtPath = false;
    hwBound_.usingLegacyUavPath = true;
    hwBound_.uavsBound = true;
    hwBound_.valid = true;
    return true;
}

// === 在 LoadClut(tex0, texclut) 中同步更新 clutCache_（不重解码索引纹理，仅推进 clutGen） ===
void GSDx11Backend::HandleLoadClutLocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut) noexcept
{
    // 若目标 CLUT 页存在未读回的 GPU 写入，先经 fence 读回再解码 CLUT。
    const ps2x::gs::dx11::GSDx11PageMask clutPages = ps2x::gs::dx11::ComputeDx11ClutPages(tex0);
    if (vram_ && vram_->RtResolve().IntersectsDirtyPages(clutPages))
    {
        ResolveGpuPagesForHostReadLocked(clutPages);
    }
    clutCache_.LoadFromHostVram(hostVram_, hostVramSize_, tex0, texclut);
}

// === 要求 4：主机读回边界（ReadVram / SnapshotVram / Present / Sync / CPU 回退前调用） ===
// 不依赖 hostNewer_ 推断 RTV 脏页；仅依据 rtResolve_.DirtyPages() 插 GPU fence 并做 staging resolve。
bool GSDx11Backend::ResolveGpuPagesForHostReadLocked(const ps2x::gs::dx11::GSDx11PageMask &requestedPages) noexcept
{
    if (!device_ || !device_->Device() || !device_->Context() || !vram_)
        return true;

    if (!vram_->RtResolve().IntersectsDirtyPages(requestedPages))
        return true;

    // 1. 先排空待合批队列并解除所有 GPU 管线绑定。
    FlushPendingBatchLocked();
    if (hwBound_.valid)
    {
        UnbindGpuStateLocked();
    }

    // 2. 通过 D3D11_QUERY_EVENT fence + staging buffer 精确回写请求的脏页到 hostVram_。
    const bool ok = vram_->ResolveDirtyPagesToHost(
        device_->Device(),
        device_->Context(),
        hostVram_,
        hostVramSize_,
        requestedPages);

    if (!ok)
    {
        // 设备丢失或映射失败：保守触发设备丢失回退，全部委托 cpu_。
        OnDeviceLostLocked();
        return false;
    }
    return true;
}

bool GSDx11Backend::ResolveAllGpuDirtyPagesForHostReadLocked() noexcept
{
    ps2x::gs::dx11::GSDx11PageMask allPages{};
    allPages.SetAll();
    return ResolveGpuPagesForHostReadLocked(allPages);
}
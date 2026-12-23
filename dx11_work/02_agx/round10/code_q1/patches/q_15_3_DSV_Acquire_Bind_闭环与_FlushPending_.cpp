bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
{
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    if (!config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        const auto &drainSt = item.batch.state;
        if (config_.enableTextureSampling && drainSt.prim.tme &&
            !IsIndexedTexPsmBackend(drainSt.context.tex0.psm))
        {
            vram_->CopyTextureMirror();
        }
    }
    vram_->UnbindUav();

    // Q5-③：开启 enableZ32Depth 时联动全 bbox 四边形 + CPU 对齐边覆盖，消除 F_ZWrite 506 边缘差；
    // enableZ32Depth=0 && enableEdgeCoverage=0 时保持旧 Draw(3) 零改动。
    const bool useFullBboxQuad = config_.enableEdgeCoverage || config_.enableZ32Depth;
    const uint32_t drawVertCount = useFullBboxQuad ? 4u : 3u;

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    ID3D11ShaderResourceView *directTexSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }
    else if (config_.enableTexMirrorLayout && config_.enableTextureSampling && st.prim.tme)
    {
        if (!nonIndexedTex_ || !nonIndexedTex_->Ready()) return false;
        directTexSrv = nonIndexedTex_->EnsureTexSrv(gs.tex0, st.textureWidth, st.textureHeight,
                                                    static_cast<uint32_t>(vramWriteEpoch_));
        if (directTexSrv == nullptr) return false;
    }
    else if (config_.enableTextureSampling && !isIndexed)
    {
        directTexSrv = vram_->TexSrv();
    }

    // Q5-①：在 OMSetDepthStencilState 之前按 (zbp, zbw, zpsm, w, h, vramWriteEpoch) 获取 DSV 槽；
    // DSV 路径默认仅承接 Z24（1:1 D24_UNORM 映射），失败或粘性回退返回 false 由上层切回 CPU。
    ID3D11DepthStencilView *boundDsv = nullptr;
    if (config_.enableHwRt && config_.enableZ32Depth && gs.zbuf.psm == GS_PSM_Z24 && !gs.zbuf.zmask)
    {
        if (!depthTarget_ || !depthTarget_->Ready() || !depthTarget_->Caps().supportsD24S8)
        {
            return false;
        }
        const uint8_t zbw = static_cast<uint8_t>(gs.frame.fbw == 0u ? 1u : gs.frame.fbw);
        const uint16_t dsvW = static_cast<uint16_t>(std::min<uint32_t>(
            GSDx11DepthTarget::kMaxDim,
            std::max<uint32_t>(static_cast<uint32_t>(zbw) * 64u, static_cast<uint32_t>(gs.scissor.x1) + 1u)));
        const uint16_t dsvH = static_cast<uint16_t>(std::min<uint32_t>(
            GSDx11DepthTarget::kMaxDim,
            std::max<uint32_t>(static_cast<uint32_t>(gs.scissor.y1) + 1u,
                               static_cast<uint32_t>(std::max<int32_t>(item.bbox.maxY, 0)) + 1u)));
        GSDx11DepthViews dViews{};
        if (!depthTarget_->AcquireDsvSlot(gs.zbuf.zbp, zbw, gs.zbuf.psm, dsvW, dsvH,
                                          static_cast<uint32_t>(vramWriteEpoch_), dViews) ||
            dViews.dsv == nullptr)
        {
            return false;
        }
        boundDsv = dViews.dsv;
    }

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(drawVertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const bool useDirectDecodedTex = config_.enableTexMirrorLayout && config_.enableTextureSampling &&
                                     st.prim.tme && !isIndexed;

    GsDrawCbCpu cb{};
    FillCbFromBatch(cb, b, item.bbox, item.clutSlot, isIndexed, useFullBboxQuad,
                    useDirectDecodedTex, config_.enableSwizzleC16,
                    config_.enableSwizzleZ32, config_.enableZ32Depth);
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);
    if (useFullBboxQuad)
    {
        verts[3] = verts[2];
    }

    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(useFullBboxQuad
                                    ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                                    : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(VsInputCpu);
    const UINT offset = vSlice.offset;
    ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);

    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);
    ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
    ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    ID3D11ShaderResourceView *srvs[4] = {clutSrv, directTexSrv, idxSrv, nullptr};
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    // D3D11 经 OMSetRenderTargetsAndUnorderedAccessViews 联合绑定 DSV（HW_RT Z24）与 u0 UAV
    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, boundDsv, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);
    if (boundDsv != nullptr) depthDsvDirty_ = true;

    ctx->Draw(drawVertCount, 0u);

    // 绘制结束显式解绑 UAV / DSV 与 t0..t3 SRV，防止驱动状态粘连
    vram_->UnbindUav();
    if (boundDsv != nullptr)
    {
        ctx->OMSetRenderTargets(0u, nullptr, nullptr);
    }
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}

bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept
{
    if (count == 0u) return true;
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    const PendingBatch &first = items[start];
    const auto &gSt = first.batch.state;
    const auto &gGs = gSt.context;
    const bool gIsIndexed = gSt.prim.tme && IsIndexedTexPsmBackend(gGs.tex0.psm);
    const bool gUseDirectDecodedTex = config_.enableTexMirrorLayout && config_.enableTextureSampling &&
                                      gSt.prim.tme && !gIsIndexed;
    ID3D11ShaderResourceView *gClutSrv = nullptr;
    ID3D11ShaderResourceView *gIdxSrv = nullptr;
    ID3D11ShaderResourceView *gDirectTexSrv = nullptr;
    if (gIsIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        gClutSrv = clutState_->ClutSrv();
        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
    }
    else if (gUseDirectDecodedTex)
    {
        if (!nonIndexedTex_ || !nonIndexedTex_->Ready()) return false;
        gDirectTexSrv = nonIndexedTex_->EnsureTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight,
                                                     static_cast<uint32_t>(vramWriteEpoch_));
        if (gDirectTexSrv == nullptr) return false;
    }
    else if (config_.enableTextureSampling && !gIsIndexed)
    {
        gDirectTexSrv = vram_->TexSrv();
    }

    // Q5-①：同状态组共享 ZBUF/Scissor，在 OMSetDepthStencilState 之前获取并绑定 DSV 槽
    ID3D11DepthStencilView *boundDsv = nullptr;
    if (config_.enableHwRt && config_.enableZ32Depth && gGs.zbuf.psm == GS_PSM_Z24 && !gGs.zbuf.zmask)
    {
        if (!depthTarget_ || !depthTarget_->Ready() || !depthTarget_->Caps().supportsD24S8)
        {
            return false;
        }
        const uint8_t zbw = static_cast<uint8_t>(gGs.frame.fbw == 0u ? 1u : gGs.frame.fbw);
        int32_t groupMaxY = 0;
        for (size_t i = 0u; i < count; ++i)
        {
            groupMaxY = std::max(groupMaxY, items[start + i].bbox.maxY);
        }
        const uint16_t dsvW = static_cast<uint16_t>(std::min<uint32_t>(
            GSDx11DepthTarget::kMaxDim,
            std::max<uint32_t>(static_cast<uint32_t>(zbw) * 64u, static_cast<uint32_t>(gGs.scissor.x1) + 1u)));
        const uint16_t dsvH = static_cast<uint16_t>(std::min<uint32_t>(
            GSDx11DepthTarget::kMaxDim,
            std::max<uint32_t>(static_cast<uint32_t>(gGs.scissor.y1) + 1u, static_cast<uint32_t>(groupMaxY) + 1u)));
        GSDx11DepthViews dViews{};
        if (!depthTarget_->AcquireDsvSlot(gGs.zbuf.zbp, zbw, gGs.zbuf.psm, dsvW, dsvH,
                                          static_cast<uint32_t>(vramWriteEpoch_), dViews) ||
            dViews.dsv == nullptr)
        {
            return false;
        }
        boundDsv = dViews.dsv;
    }

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    ID3D11ShaderResourceView *srvs[4] = {gClutSrv, gDirectTexSrv, gIdxSrv, nullptr};
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
    {
        const float bf[4] = {first.blend.blendFactor, first.blend.blendFactor,
                             first.blend.blendFactor, first.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(first.batch.state.context.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !first.batch.state.context.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, boundDsv, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);
    if (boundDsv != nullptr) depthDsvDirty_ = true;

    bool ok = true;
    const UINT stride = sizeof(VsInputCpu);
    // Q5-③：开启 enableZ32Depth 同步启用全 bbox + CPU 对齐边覆盖；双关时零改动
    const bool useFullBboxQuad = config_.enableEdgeCoverage || config_.enableZ32Depth;
    if (useFullBboxQuad)
    {
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        for (size_t i = 0u; i < count; ++i)
        {
            const PendingBatch &cur = items[start + i];
            GSDx11RingSlice vSlice{}, cSlice{};
            if (!vertexRing_->Alloc(4u, vSlice)) { ok = false; break; }
            if (!constRing_->Alloc(1u, cSlice))
            {
                vertexRing_->UnmapSlice(vSlice);
                ok = false;
                break;
            }

            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, cur.batch, cur.bbox, cur.clutSlot, gIsIndexed, true,
                            gUseDirectDecodedTex, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32, config_.enableZ32Depth);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            FillVertsFromBatch(verts, cur.batch);
            verts[3] = verts[2];

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(4u, 0u);
        }
    }
    else
    {
        const uint32_t vertCount = 3u * static_cast<uint32_t>(count);
        GSDx11RingSlice vSlice{}, cSlice{};
        if (!vertexRing_->Alloc(vertCount, vSlice))
        {
            ok = false;
        }
        else if (!constRing_->Alloc(1u, cSlice))
        {
            vertexRing_->UnmapSlice(vSlice);
            ok = false;
        }
        else
        {
            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, first.batch, first.bbox, first.clutSlot, gIsIndexed, false,
                            gUseDirectDecodedTex, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32, config_.enableZ32Depth);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            for (size_t i = 0u; i < count; ++i)
                FillVertsFromBatch(verts + 3u * i, items[start + i].batch);

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(vertCount, 0u);
        }
    }

    vram_->UnbindUav();
    if (boundDsv != nullptr)
    {
        ctx->OMSetRenderTargets(0u, nullptr, nullptr);
    }
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return ok;
}
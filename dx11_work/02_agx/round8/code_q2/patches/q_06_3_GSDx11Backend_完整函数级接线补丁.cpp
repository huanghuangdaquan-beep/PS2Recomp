// 替换 FillCbFromBatch：修复 zbp 页->块单位（<<5）并联动 enableZ32Depth -> FLAG_SWIZZLE_Z32
void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlot, bool useIdxTex, bool enableEdgeCoverage,
                     bool enableTexMirrorLayout, bool enableSwizzleC16,
                     bool enableSwizzleZ32, bool enableZ32Depth) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    const bool swizzleZ32 = enableSwizzleZ32 || enableZ32Depth;

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    // zbuf.zbp 为页单位；AddrZ32Swizzle 按 256B 块单位解析（baseBlocks >> 5），关开关保持旧值零改动
    cb.zInfo[0] = swizzleZ32 ? (gs.zbuf.zbp << 5u) : gs.zbuf.zbp;
    cb.zInfo[1] = gs.zbuf.psm;
    cb.zInfo[2] = test.ztst;
    cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (enableEdgeCoverage ? 128u : 0u) |
                  (enableTexMirrorLayout ? (1u << 8u) : 0u) |
                  (enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (swizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = clutSlot;
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (useIdxTex ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(box.minX);
    cb.bbox[1] = static_cast<uint32_t>(box.minY);
    cb.bbox[2] = static_cast<uint32_t>(box.maxX);
    cb.bbox[3] = static_cast<uint32_t>(box.maxY);

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
}

// 新增辅助方法 1：解析非索引纹理 SRV（关开关走基线 vram_->TexSrv()；开开关走 R8G8B8A8_UNORM 槽位）
ID3D11ShaderResourceView *GSDx11Backend::ResolveNonIndexedTexSrvLocked(const GSPrimitiveBatch &batch,
                                                                       bool &outUsedDecodedSlot) noexcept
{
    outUsedDecodedSlot = false;
    const auto &st = batch.state;
    const auto &gs = st.context;
    if (!config_.enableTextureSampling || !st.prim.tme || IsIndexedTexPsmBackend(gs.tex0.psm))
    {
        return nullptr;
    }
    if (!config_.enableTexMirrorLayout)
    {
        return vram_ ? vram_->TexSrv() : nullptr;
    }
    if (!nonIdxTex_ || !nonIdxTex_->Ready())
    {
        return nullptr;
    }
    ID3D11ShaderResourceView *srv = nonIdxTex_->EnsureTexSrv(
        gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
    if (srv != nullptr) outUsedDecodedSlot = true;
    return srv;
}

// 新增辅助方法 2：DSV 深度槽回拷至 hostVram 边界（防止在途异步槽倒灌）
void GSDx11Backend::FlushDepthTargetToHostLocked() noexcept
{
    if (!depthTarget_ || !depthTarget_->HasDirtySlots()) return;
    GSDx11PageSet writtenZ{};
    if (depthTarget_->ReadbackAllDirtyToHostVram(writtenZ) && vram_ && !writtenZ.isEmpty())
    {
        vram_->DiscardInFlightPages(writtenZ);
        vram_->HostNewer().orWith(writtenZ);
    }
}

// 替换 ~GSDx11Backend / TryInitializeDevice / Reset / OnDeviceLost / PrepareEvalContext
GSDx11Backend::~GSDx11Backend()
{
    FlushPending();
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (depthTarget_) depthTarget_->Shutdown();
    if (nonIdxTex_) nonIdxTex_->Shutdown();
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->Shutdown();
}

bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept
{
    device_ = std::make_unique<GSDx11Device>();
    if (!device_->Initialize(config_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Device: %s", device_->LastError());
        return false;
    }
    vram_ = std::make_unique<GSDx11Vram>();
    if (!vram_->Initialize(vram, vramSize, *device_)) return false;
    vram_->SetSwizzleFlags(config_.enableSwizzleC16, config_.enableSwizzleZ32 || config_.enableZ32Depth);
    vram_->SetIncrementalMirror(config_.incrementalTextureMirror);
    if (config_.enableHwRt)
    {
        hwRtResolve_ = std::make_unique<GSDx11HwRtResolver>();
        if (!hwRtResolve_->Initialize(vram, vramSize, *device_, config_.resolveTrace))
            hwRtResolve_.reset();
    }
    shaders_ = std::make_unique<GSDx11Shaders>(*device_, config_);
    if (!shaders_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Shaders: %s", shaders_->LastError());
        return false;
    }
    if (config_.useBatcherV2 && shaders_->InitializeV2())
    {
        batcherV2_ = std::make_unique<GSDx11BatcherV2>();
        batcherV2Ready_ = batcherV2_->Initialize(*device_, config_);
        if (!batcherV2Ready_) batcherV2_.reset();
    }
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, static_cast<uint32_t>(sizeof(VsInputCpu)), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, static_cast<uint32_t>(sizeof(GsDrawCbCpu)), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }
    clutState_ = std::make_unique<GSDx11ClutState>();
    if (config_.enableClutSample) (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);

    // 仅 enableTexMirrorLayout=1 时创建非索引槽位；关时零创建
    nonIdxTex_.reset();
    if (config_.enableTexMirrorLayout)
    {
        nonIdxTex_ = std::make_unique<GSDx11NonIndexedTex>();
        (void)nonIdxTex_->Initialize(*device_, vram, vramSize);
    }

    // 仅 enableZ32Depth=1 且 HW_RT 开启时创建 DSV 深度槽；M1 UAV 路径直用 g_vram 精确整数 Z
    depthTarget_.reset();
    if (config_.enableZ32Depth && config_.enableHwRt)
    {
        depthTarget_ = std::make_unique<GSDx11DepthTarget>();
        (void)depthTarget_->Initialize(*device_, vram, vramSize);
    }
    return true;
}

void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    ++vramWriteEpoch_;
    if (batcherV2_) { batcherV2_->ClearPending(); batcherV2_->EndFrame(); }
    if (cpu_) cpu_->Reset();
    if (dxReady_ && !deviceLost_)
    {
        if (depthTarget_) depthTarget_->Reset();
        if (nonIdxTex_) nonIdxTex_->Reset();
        if (clutState_) clutState_->Reset();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
}

void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
{
    deviceLost_ = true;
    dxReady_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (depthTarget_) depthTarget_->Shutdown();
    if (nonIdxTex_) nonIdxTex_->Shutdown();
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->MarkLost(true, reason, 0);
}

void GSDx11Backend::PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept
{
    const auto &gs = batch.state.context;
    ctx.mode = config_.enableHwRt ? GSDx11PathMode::HwRtExperimental : GSDx11PathMode::UavM1;
    ctx.dxReady = dxReady_;
    ctx.deviceLost = deviceLost_;
    ctx.supportsDualSourceBlend = device_ ? device_->Caps().supportsDualSourceBlend : false;
    ctx.enableHwBlend = config_.hwBlendOpen;
    ctx.enableTextureSample = config_.enableTextureSampling;
    ctx.enableClutSample = config_.enableClutSample && (clutState_ && clutState_->Ready());
    ctx.enableCsm2Clut = config_.enableCsm2Clut;
    ctx.enableNonIndexedTexSlot = config_.enableTexMirrorLayout && (nonIdxTex_ && nonIdxTex_->Ready());
    ctx.enableZ32Depth = config_.enableZ32Depth;
    ctx.depthDsvReady = (depthTarget_ && depthTarget_->Ready() &&
                         depthTarget_->CanBindDsvForPsm(gs.zbuf.psm, /*allowLossyD32F=*/false));
    ctx.zReverseNormReady = false;

    const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
    ctx.hasZ = config_.enableZ32Depth
                   ? (ctxTest.zte != 0u && (gs.zbuf.psm == GS_PSM_Z32 || gs.zbuf.psm == GS_PSM_Z24))
                   : (gs.zbuf.zmask && ctxTest.ztst == 1u);
    ctx.fbp = gs.frame.fbp; ctx.fbw = gs.frame.fbw; ctx.psm = gs.frame.psm;
    ctx.zbp = gs.zbuf.zbp;  ctx.zpsm = gs.zbuf.psm;
    ctx.scX0 = gs.scissor.x0; ctx.scX1 = gs.scissor.x1;
    ctx.scY0 = gs.scissor.y0; ctx.scY1 = gs.scissor.y1;
    ctx.batchColorPages = batchColorPages_;
    ctx.batchZPages = batchZPages_;
    if (vram_) { ctx.gpuColorPages = vram_->GpuColorPages(); ctx.gpuZPages = vram_->GpuZPages(); }
}

// 替换 BindAndDrawBatch（完整函数体）
bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
{
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);

    if (!config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        // 仅基线模式（enableTexMirrorLayout=0）需要拷贝 texBuf_ 镜像给 t1
        if (!config_.enableTexMirrorLayout && config_.enableTextureSampling && st.prim.tme && !isIndexed)
        {
            vram_->CopyTextureMirror();
        }
    }
    vram_->UnbindUav();

    const bool useFullBboxQuad = config_.enableEdgeCoverage;
    const uint32_t drawVertCount = useFullBboxQuad ? 4u : 3u;

    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    ID3D11ShaderResourceView *nonIdxSrv = nullptr;
    bool usedDecodedNonIdx = false;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }
    else if (config_.enableTextureSampling && st.prim.tme)
    {
        nonIdxSrv = ResolveNonIndexedTexSrvLocked(b, usedDecodedNonIdx);
        if (config_.enableTexMirrorLayout && nonIdxSrv == nullptr) return false;
    }

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(drawVertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    GsDrawCbCpu cb{};
    FillCbFromBatch(cb, b, item.bbox, item.clutSlot, isIndexed, useFullBboxQuad,
                    usedDecodedNonIdx, config_.enableSwizzleC16,
                    config_.enableSwizzleZ32, config_.enableZ32Depth);
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);
    if (useFullBboxQuad) verts[3] = verts[2];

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

    // 互斥绑定：索引路径 t0(CLUT)+t2(R8)，非索引路径 t1(RGBA8 SRV)
    ID3D11ShaderResourceView *srvs[4] = {
        isIndexed ? clutSrv : nullptr,
        isIndexed ? nullptr : nonIdxSrv,
        isIndexed ? idxSrv : nullptr,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11DepthStencilView *dsv = nullptr;
    if (config_.enableHwRt && config_.enableZ32Depth && depthTarget_ &&
        depthTarget_->CanBindDsvForPsm(gs.zbuf.psm, /*allowLossyD32F=*/false))
    {
        GSDx11DepthSlotView dsvView{};
        const uint32_t rtW = std::max<uint32_t>(gs.frame.fbw * 64u, static_cast<uint32_t>(gs.scissor.x1) + 1u);
        const uint32_t rtH = static_cast<uint32_t>(gs.scissor.y1) + 1u;
        if (depthTarget_->AcquireSlot(gs.zbuf.zbp, gs.frame.fbw, gs.zbuf.psm, rtW, rtH, dsvView))
        {
            dsv = dsvView.dsv;
            if (!gs.zbuf.zmask)
            {
                const GSDx11PageSet zPages = EstimateTargetPagesFast(gs.zbuf.zbp << 5u, gs.frame.fbw, gs.zbuf.psm, item.bbox);
                depthTarget_->MarkSlotDirty(gs.zbuf.zbp, gs.frame.fbw, gs.zbuf.psm, zPages);
            }
        }
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(drawVertCount, 0u);

    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}

// 替换 BindAndDrawGroup（完整函数体）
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

    ID3D11ShaderResourceView *gClutSrv = nullptr;
    ID3D11ShaderResourceView *gIdxSrv = nullptr;
    ID3D11ShaderResourceView *gNonIdxSrv = nullptr;
    bool gUsedDecodedNonIdx = false;
    if (gIsIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        gClutSrv = clutState_->ClutSrv();
        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
    }
    else if (config_.enableTextureSampling && gSt.prim.tme)
    {
        gNonIdxSrv = ResolveNonIndexedTexSrvLocked(first.batch, gUsedDecodedNonIdx);
        if (config_.enableTexMirrorLayout && gNonIdxSrv == nullptr) return false;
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

    // 互斥绑定：索引路径 t0+t2，非索引路径 t1
    ID3D11ShaderResourceView *srvs[4] = {
        gIsIndexed ? gClutSrv : nullptr,
        gIsIndexed ? nullptr : gNonIdxSrv,
        gIsIndexed ? gIdxSrv : nullptr,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
    {
        const float bf[4] = {first.blend.blendFactor, first.blend.blendFactor,
                             first.blend.blendFactor, first.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(gGs.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gGs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11DepthStencilView *dsv = nullptr;
    if (config_.enableHwRt && config_.enableZ32Depth && depthTarget_ &&
        depthTarget_->CanBindDsvForPsm(gGs.zbuf.psm, /*allowLossyD32F=*/false))
    {
        GSDx11DepthSlotView dsvView{};
        const uint32_t rtW = std::max<uint32_t>(gGs.frame.fbw * 64u, static_cast<uint32_t>(gGs.scissor.x1) + 1u);
        const uint32_t rtH = static_cast<uint32_t>(gGs.scissor.y1) + 1u;
        if (depthTarget_->AcquireSlot(gGs.zbuf.zbp, gGs.frame.fbw, gGs.zbuf.psm, rtW, rtH, dsvView))
        {
            dsv = dsvView.dsv;
            if (!gGs.zbuf.zmask)
            {
                GSDx11PageSet groupZPages{};
                for (size_t i = 0u; i < count; ++i)
                    groupZPages.orWith(EstimateTargetPagesFast(gGs.zbuf.zbp << 5u, gGs.frame.fbw, gGs.zbuf.psm, items[start + i].bbox));
                depthTarget_->MarkSlotDirty(gGs.zbuf.zbp, gGs.frame.fbw, gGs.zbuf.psm, groupZPages);
            }
        }
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    bool ok = true;
    const UINT stride = sizeof(VsInputCpu);
    if (config_.enableEdgeCoverage)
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
                            gUsedDecodedNonIdx, config_.enableSwizzleC16,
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
                            gUsedDecodedNonIdx, config_.enableSwizzleC16,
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
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return ok;
}

// 替换 FlushPending（完整函数体：enableTexMirrorLayout=1 跳过冗余 4MiB 镜像拷贝 + GPU 写后精准失效页）
void GSDx11Backend::FlushPending() noexcept
{
    if (IsBatcherV2Active())
    {
        if (!batcherV2_->Empty()) (void)FlushBatcherV2Locked();
        return;
    }
    if (pending_.empty()) return;
    if (!dxReady_ || deviceLost_)
    {
        for (const auto &item : pending_)
            if (cpu_) cpu_->Submit(item.batch);
        pending_.clear();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        return;
    }

    // 仅基线模式（enableTexMirrorLayout=0）下非索引纹理才采样 vram_->TexSrv()
    bool anyBaselineDirectTextured = false;
    if (!config_.enableTexMirrorLayout && config_.enableTextureSampling)
    {
        for (const auto &item : pending_)
        {
            const auto &st = item.batch.state;
            if (st.prim.tme && !IsIndexedTexPsmBackend(st.context.tex0.psm))
            {
                anyBaselineDirectTextured = true;
                break;
            }
        }
    }

    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        if (vram_)
        {
            vram_->PushGpu();
            if (!config_.enableTexMirrorLayout &&
                (!config_.incrementalTextureMirror || anyBaselineDirectTextured))
            {
                vram_->CopyTextureMirror();
            }
        }
    }

    bool drewOk = true;
    if (config_.sameStateBatching)
    {
        size_t i = 0u;
        while (i < pending_.size())
        {
            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch, pending_[i].clutSlot, pending_[i].clutEpoch);
            size_t e = i + 1u;
            while (e < pending_.size())
            {
                if (MakeDrawStateSig(pending_[e].batch, pending_[e].clutSlot, pending_[e].clutEpoch) != key) break;
                if (!config_.enableHwRt)
                {
                    bool conflict = false;
                    for (size_t j = i; j < e; ++j)
                    {
                        if (bboxIntersects(pending_[j].bbox, pending_[e].bbox)) { conflict = true; break; }
                    }
                    if (conflict) break;
                }
                ++e;
            }
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                OnDeviceLost("BindAndDrawGroup failed");
                for (size_t j = i; j < pending_.size(); ++j)
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                drewOk = false;
                break;
            }
            i = e;
        }
    }
    else
    {
        for (size_t i = 0u; i < pending_.size(); ++i)
        {
            if (!BindAndDrawBatch(pending_[i]))
            {
                OnDeviceLost("BindAndDrawBatch failed");
                for (size_t j = i; j < pending_.size(); ++j)
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                drewOk = false;
                break;
            }
        }
    }

    if (drewOk && !deviceLost_ && vram_)
    {
        vram_->NoteGpuWrites(batchColorPages_, batchZPages_);
        if (nonIdxTex_)
        {
            // 按 GPU 实际写入页集精准失效存在地址别名的非索引纹理槽
            GSDx11PageSet written = batchColorPages_;
            written.orWith(batchZPages_);
            nonIdxTex_->InvalidatePages(written);
        }
        gpuWroteSinceSync_ = true;
    }
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}

// 替换 FlushBatcherV2Locked（完整函数体：t1 非索引互斥 + 跳过冗余镜像拷贝 + DSV 绑定）
bool GSDx11Backend::FlushBatcherV2Locked() noexcept
{
    if (!batcherV2_ || batcherV2_->Empty()) return true;

    auto replayAllToCpu = [&]() {
        for (const auto &src : batcherV2_->PendingSources())
            if (cpu_) cpu_->Submit(src);
        batcherV2_->ClearPending();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
        if (nonIdxTex_) nonIdxTex_->InvalidateAll();
        if (depthTarget_) depthTarget_->InvalidateAll();
    };

    if (!dxReady_ || deviceLost_ || !device_ || !device_->Ready() || !shaders_ ||
        !shaders_->ReadyV2() || !vram_ || !vram_->Ready())
    {
        replayAllToCpu();
        return false;
    }

    const GSPrimitiveBatch &rep = batcherV2_->PendingSources().front();
    const auto &st = rep.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);

    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        if (!config_.enableTexMirrorLayout) vram_->CopyTextureMirror();
    }
    vram_->UnbindUav();

    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    ID3D11ShaderResourceView *nonIdxSrv = nullptr;
    bool usedDecodedNonIdx = false;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) { replayAllToCpu(); return false; }
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight,
                                                 static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) { replayAllToCpu(); return false; }
    }
    else if (config_.enableTextureSampling && st.prim.tme)
    {
        nonIdxSrv = ResolveNonIndexedTexSrvLocked(rep, usedDecodedNonIdx);
        if (config_.enableTexMirrorLayout && nonIdxSrv == nullptr) { replayAllToCpu(); return false; }
    }

    GSDx11BatchV2Submission sub{};
    if (!batcherV2_->BuildAndUpload(*device_, config_, isIndexed, sub))
    {
        OnDeviceLost("FlushBatcherV2Locked upload failed");
        replayAllToCpu();
        return false;
    }

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) { replayAllToCpu(); return false; }
    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ID3D11Buffer *cbs[2] = {sub.batchCb, sub.texCb};
    ctx->VSSetConstantBuffers(0u, 2u, cbs);
    ctx->PSSetConstantBuffers(0u, 2u, cbs);

    // 互斥绑定：索引路径 t0+t2，非索引路径 t1，实例缓冲 t3
    ID3D11ShaderResourceView *srvs[4] = {
        isIndexed ? clutSrv : nullptr,
        isIndexed ? nullptr : nonIdxSrv,
        isIndexed ? idxSrv : nullptr,
        sub.instSrv,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);
    if (sub.uavInstanced) ctx->VSSetShaderResources(3u, 1u, &sub.instSrv);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(sub.blend); bs != nullptr)
    {
        const float bf[4] = {sub.blend.blendFactor, sub.blend.blendFactor,
                             sub.blend.blendFactor, sub.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
        ctx->OMSetDepthStencilState(ds, 0u);

    ID3D11DepthStencilView *dsv = nullptr;
    if (config_.enableHwRt && config_.enableZ32Depth && depthTarget_ &&
        depthTarget_->CanBindDsvForPsm(gs.zbuf.psm, /*allowLossyD32F=*/false))
    {
        GSDx11DepthSlotView dsvView{};
        const uint32_t rtW = std::max<uint32_t>(gs.frame.fbw * 64u, static_cast<uint32_t>(gs.scissor.x1) + 1u);
        const uint32_t rtH = static_cast<uint32_t>(gs.scissor.y1) + 1u;
        if (depthTarget_->AcquireSlot(gs.zbuf.zbp, gs.frame.fbw, gs.zbuf.psm, rtW, rtH, dsvView))
        {
            dsv = dsvView.dsv;
            if (!gs.zbuf.zmask) depthTarget_->MarkSlotDirty(gs.zbuf.zbp, gs.frame.fbw, gs.zbuf.psm, batchZPages_);
        }
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    if (sub.uavInstanced && shaders_->VsV2Inst() != nullptr && shaders_->PsV2Inst() != nullptr)
    {
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetIndexBuffer(sub.ib, DXGI_FORMAT_R16_UINT, 0u);
        ctx->VSSetShader(shaders_->VsV2Inst(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2Inst(), nullptr, 0u);
        ctx->DrawIndexedInstanced(6u, sub.primCount, 0u, 0, 0u);
    }
    else if (sub.indexedSprite && sub.ib != nullptr)
    {
        const UINT stride = static_cast<UINT>(sizeof(GSDx11BatchVertexV2)), offset = 0u;
        ctx->IASetInputLayout(shaders_->LayoutV2());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0u, 1u, &sub.vb, &stride, &offset);
        ctx->IASetIndexBuffer(sub.ib, DXGI_FORMAT_R16_UINT, 0u);
        ctx->VSSetShader(shaders_->VsV2(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2(), nullptr, 0u);
        ctx->DrawIndexed(sub.primCount * 6u, 0u, static_cast<INT>(sub.startVertex));
    }
    else
    {
        const UINT stride = static_cast<UINT>(sizeof(GSDx11BatchVertexV2)), offset = 0u;
        ctx->IASetInputLayout(shaders_->LayoutV2());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0u, 1u, &sub.vb, &stride, &offset);
        ctx->VSSetShader(shaders_->VsV2(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2(), nullptr, 0u);
        ctx->Draw(sub.vertexCount, sub.startVertex);
    }

    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    ctx->VSSetShaderResources(3u, 1u, nullSrvs);

    vram_->NoteGpuWrites(batchColorPages_, batchZPages_);
    if (nonIdxTex_)
    {
        GSDx11PageSet written = batchColorPages_;
        written.orWith(batchZPages_);
        nonIdxTex_->InvalidatePages(written);
    }
    gpuWroteSinceSync_ = true;
    batcherV2_->ClearPending();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
    return true;
}
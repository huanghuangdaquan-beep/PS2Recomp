生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完善 GS 后端 DX11 深度槽回读与修正
[Agent 状态] 补齐 Present 及 CPU 读回边界逻辑
[Agent 状态] 实现 DSV 槽分配与绑定闭环
[Agent 状态] 修复 HLSL 深度运算精度及边界裁决
[Agent 状态] 编写 DX11 深度兼容性比对夹具
[思考] 继续整理截断位置的源码逻辑
模型输出:
接续上一条 `4f` 截断点（不重述前置结论与 1A/1B 落点 1–4e）：

---

## 1. 落点 4f：`GSDx11Backend::Present()` 内 `if (vram_)` 完整替换块

- **文件**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`
- **落点**：`GSDx11Backend::Present()` 内 `if (vram_) { ... }` 整块替换。

```cpp
        if (vram_)
        {
            // Q1：asyncPull 且非回放比对时走非阻塞异步回读；enableCompare/回放比对强制同步。
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");

            // R6-D14：HW_RT (RTV/DSV) resolve 仅在装配且有脏/在途槽时触发；默认未装配，路径不变。
            if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
            {
                const bool ok = useAsyncPull
                                    ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                    : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                if (!ok) OnDeviceLost("Present hwrt resolve lost");
            }

            // Q5-①：Present 产出帧前将脏 DSV 槽同步回读并按 PS2 Z24 swizzle 写回 hostVram（保留高 8 位）；
            // 失败仅由 depthTarget_ 内部粘性回退至 CPU，绝不触发整卡 OnDeviceLost。
            (void)ResolveDepthSlotsIfDirtyLocked();

            // R7-1：异步回读、区域回读或仍存在脏 DSV 槽时不得清 gpuWroteSinceSync_；
            // 仅同步路径且排干后无在途槽、无残留脏页、无 DSV 脏槽才清标记。
            if (!useAsyncPull && !config_.regionPresentPull && !depthDsvDirty_ &&
                !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty() &&
                (!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight()))
            {
                gpuWroteSinceSync_ = false;
            }
        }
```

---

## 2. 落点 4g：其余 CPU 读回/接管边界（完整函数体替换）

- **文件**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`
- **落点**：完整替换 `ClearFramebuffer`、`ConsumeLocalToHostBytes`、`ReadVram`、`WriteVram`、`SnapshotVram`。

```cpp
bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // GPU 清屏路径未验默认关，一期直接走 CPU 权威实现
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        // CPU 写 VRAM 前先将脏 DSV 槽回读 hostVram，避免丢失先前的 Z24 写入
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("ClearFramebuffer device lost");
    }
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        // 对齐 CLUT / 非索引纹理 / 深度槽失效口径
        InvalidateAllVramCachesLocked();
    }
    return ok;
}

uint32_t GSDx11Backend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("ConsumeLocalToHost device lost");
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
}

uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend *>(this)->FlushPending();
    // v2/A4 + Q5-①：先 PullGpu 与回读脏 DSV 槽，再走 cpu_ 的 PS2 swizzle 地址解析
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend *>(this)->OnDeviceLost("ReadVram device lost");
        if (!depthDsvDirty_) gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSDx11Backend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("WriteVram device lost");
        if (!depthDsvDirty_) gpuWroteSinceSync_ = false;
    }
    // v2/A4：写路径经 cpu_ swizzle 落到 host VRAM，再整页标脏并统一失效所有纹理/深度缓存
    if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
    if (vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        InvalidateAllVramCachesLocked();
    }
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    const_cast<GSDx11Backend *>(this)->FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend *>(this)->OnDeviceLost("SnapshotVram device lost");
        if (!depthDsvDirty_) gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->SnapshotVram(out);
}
```

---

## 3. DSV Acquire/Bind 闭环与 `FlushPending` 粘性回退隔离（完整函数体替换）

- **文件**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`
- **落点**：完整替换 `BindAndDrawBatch`、`BindAndDrawGroup`，并替换 `FlushPending` 内的绘制失败分支（D3D11 无独立 `OMSetDepthStencilView` 接口，DSV 与 UAV 必须经 `OMSetRenderTargetsAndUnorderedAccessViews(0, nullptr, boundDsv, 0, 1, &uav, nullptr)` 联合绑定）。
- **格式与门控口径**：
  - `GSDx11DepthTarget::Initialize` 已探测 `R24G8_TYPELESS` / `D24_UNORM_S8_UINT` / `R24_UNORM_X8_TYPELESS`（D24S8）与 `R32_TYPELESS` / `D32_FLOAT` / `R32_FLOAT`（D32F）。
  - DSV 槽仅在 `config_.enableHwRt && config_.enableZ32Depth && zpsm == GS_PSM_Z24 && !zmask` 时获取并绑定；Z32 保持 M1 UAV 精确整数 Z 写；`AcquireDsvSlot` 失败或 `depthTarget_->StickyFallback()` 仅回退本批次至 CPU，不触发整卡 `OnDeviceLost`。

```cpp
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
```

```cpp
// 落点：FlushPending() 内两处绘制失败块替换（区分单模块粘性回退与整卡 OnDeviceLost）
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                const bool deviceBroken = !device_ || !device_->Ready() || device_->CheckDeviceRemoved();
                if (deviceBroken) OnDeviceLost("BindAndDrawGroup failed");
                else if (vram_) { vram_->PullGpu(); (void)ResolveDepthSlotsIfDirtyLocked(); }
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                    ++fallbackCount_;
                }
                if (vram_) vram_->HostNewer().setAll();
                ++vramWriteEpoch_;
                InvalidateAllVramCachesLocked();
                drewOk = false;
                break;
            }
```

```cpp
// FlushPending() else 分支逐图元失败块（与上同口径）
            if (!BindAndDrawBatch(pending_[i]))
            {
                const bool deviceBroken = !device_ || !device_->Ready() || device_->CheckDeviceRemoved();
                if (deviceBroken) OnDeviceLost("BindAndDrawBatch failed");
                else if (vram_) { vram_->PullGpu(); (void)ResolveDepthSlotsIfDirtyLocked(); }
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                    ++fallbackCount_;
                }
                if (vram_) vram_->HostNewer().setAll();
                ++vramWriteEpoch_;
                InvalidateAllVramCachesLocked();
                drewOk = false;
                break;
            }
```

---

## 4 & 5. `zDiff=286` 与 `F_ZWrite edgeDiff=506` HLSL 完整补丁

### 补丁 4A：`ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl`
- **落点**：完整替换 Double-Single 辅助函数块（`dsTwoSum` 至 `dsFromDoubles`，原约 L103–L151）。

```hlsl
// Q5-②：所有误差无损变换（EFT）中间量强制加 precise，禁止 FXC（ps_5_0）代数化简将
// (s - v) 与 (ca - (ca - a)) 消元，避免 48-bit Double-Single 退化为 24-bit float32。
float2 dsTwoSum(float a, float b)
{
    precise float s = a + b;
    precise float v = s - a;
    precise float e = (a - (s - v)) + (b - v);
    return float2(s, e);
}

float2 dsAdd(float2 a, float2 b)
{
    float2 s = dsTwoSum(a.x, b.x);
    float2 t = dsTwoSum(a.y, b.y);
    precise float sy = s.y + t.x;
    s = dsTwoSum(s.x, sy);
    precise float sy2 = s.y + t.y;
    return dsTwoSum(s.x, sy2);
}

float2 dsSub(float2 a, float2 b)
{
    return dsAdd(a, float2(-b.x, -b.y));
}

float2 dsTwoProd(float a, float b)
{
    precise float p = a * b;
    float split = 4097.0f;
    precise float ca = split * a;
    precise float ah = ca - (ca - a);
    precise float al = a - ah;
    precise float cb = split * b;
    precise float bh = cb - (cb - b);
    precise float bl = b - bh;
    precise float err = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
    return float2(p, err);
}

float2 dsMul(float2 a, float2 b)
{
    float2 p = dsTwoProd(a.x, b.x);
    precise float py = p.y + a.x * b.y + a.y * b.x;
    return dsTwoSum(p.x, py);
}

// IEEE-754 fp64 (loBits, hiBits) -> double-single float2(hi, lo)
float2 dsFromDoubles(uint loBits, uint hiBits)
{
    int exp64 = int((hiBits >> 20u) & 0x7FFu) - 1023;
    if (exp64 < -120 || exp64 > 120) return float2(0.0f, 0.0f);
    float sgn = ((hiBits & 0x80000000u) != 0u) ? -1.0f : 1.0f;
    uint mantHi = (hiBits & 0x000FFFFFu) | 0x00100000u;
    uint top24 = (mantHi << 3u) | (loBits >> 29u);
    uint bot24 = (loBits >> 5u) & 0x00FFFFFFu;
    precise float hiVal = sgn * float(top24) * ldexp(1.0f, exp64 - 23);
    precise float loVal = sgn * float(bot24) * ldexp(1.0f, exp64 - 47);
    return dsAdd(float2(hiVal, 0.0f), float2(loVal, 0.0f));
}
```

### 补丁 4B：`ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl`
- **落点 1**：完整替换 `DsToUint32`（原 L25–L38）。
- **落点 2**：完整替换 `psMain` 中的边覆盖重心计算 + Z 插值/测试段（原 L173–L231），核实并固定 `zOld` 读取、掩码极性（`g_zInfo.w == 0u` 写深度、`1u` 禁写）与 CPU `v2` 基准 `denom`/`winding`/`kEdgeEpsilon=1e-4f` 口径。

```hlsl
// 落点 1：gs_uav_ps.hlsl，替换 DsToUint32
// Q5-②：4294967295.0f 在 float32 舍入为 4294967296.0f (2^32)，不能直接用 >= 4294967295.0f 提前饱和；
// 改用 4294967296.0f 配合 ds.y 精确拆解，确保 [0xFFFFFF00, 0xFFFFFFFF] 区间逐比特无损。
uint DsToUint32(float2 ds)
{
    if (ds.x < 0.0f || (ds.x == 0.0f && ds.y <= 0.0f)) return 0u;

    if (ds.x >= 4294967296.0f)
    {
        if (ds.x > 4294967296.0f || ds.y >= -0.5f) return 0xFFFFFFFFu;
        precise float negOff = floor(-ds.y + 0.5f);
        uint subU = uint(max(negOff, 1.0f));
        return (subU >= 0xFFFFFFFFu) ? 0u : (0xFFFFFFFFu - (subU - 1u));
    }

    uint hiU = uint(ds.x);
    precise float fracPart = (ds.x - float(hiU)) + ds.y;
    int loI = int(floor(fracPart + 0.5f));
    if (loI < 0)
    {
        uint mag = uint(-loI);
        return (hiU > mag) ? (hiU - mag) : 0u;
    }
    uint addU = uint(loI);
    return (hiU > (0xFFFFFFFFu - addU)) ? 0xFFFFFFFFu : (hiU + addU);
}
```

```hlsl
// 落点 2：gs_uav_ps.hlsl，替换 psMain 内 L173-L231（边覆盖 + Double-Single Z 插值与测试）
    // 像素中心重心坐标
    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = g_vPos[0].xy;
    float2 v1 = g_vPos[1].xy;
    float2 v2 = g_vPos[2].xy;

    float w0 = 0.0f;
    float w1 = 0.0f;
    float w2 = 0.0f;
    if ((g_flags.x & FLAG_EDGE_COVERAGE) != 0u)
    {
        // R6-D1 + Q5-③：逐行对齐 gs_cpu_backend.cpp DrawTriangle ——
        // 1) 以 v2 为基准顶点求 denom，退化阈值 abs(denom) < 0.001f；
        // 2) winding * invAbsDenom 乘法顺序求 w0/w1，w2 = 1 - w0 - w1；
        // 3) kEdgeEpsilon = 1.0e-4f 内扩容差，消除 F_ZWrite 506 边缘漏像素。
        float denom = (v1.y - v2.y) * (v0.x - v2.x) + (v2.x - v1.x) * (v0.y - v2.y);
        if (abs(denom) < 0.001f) discard;

        float winding = (denom < 0.0f) ? -1.0f : 1.0f;
        float invAbsDenom = 1.0f / abs(denom);
        w0 = (((v1.y - v2.y) * (p.x - v2.x) + (v2.x - v1.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w1 = (((v2.y - v0.y) * (p.x - v2.x) + (v0.x - v2.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w2 = 1.0f - w0 - w1;
        if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f) discard;
    }
    else
    {
        // 默认关现状路径（PS2X_DX11_EDGE_COVERAGE=0 && PS2X_DX11_Z32_DEPTH=0 零改动）
        float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
        if (area == 0.0f) discard;

        w1 = ((v2.x - v0.x) * (p.y - v0.y) - (v2.y - v0.y) * (p.x - v0.x)) / (-area);
        w2 = ((v1.x - v0.x) * (p.y - v0.y) - (v1.y - v0.y) * (p.x - v0.x)) / area;
        w0 = 1.0f - w1 - w2;
        if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) discard;
    }

    // 双单精度 Z 重心插值 + 整数 Z 测试：边容差负权重钳回 [0,1]，防止边界外推偏差
    float wz1 = saturate(w1);
    float wz2 = saturate(w2);
    float2 z0 = dsFromDoubles(g_vZBits[0].x, g_vZBits[0].y);
    float2 z1 = dsFromDoubles(g_vZBits[1].x, g_vZBits[1].y);
    float2 z2 = dsFromDoubles(g_vZBits[2].x, g_vZBits[2].y);
    float2 zd = dsAdd(z0, dsAdd(dsMul(dsSub(z1, z0), float2(wz1, 0.0f)),
                                dsMul(dsSub(z2, z0), float2(wz2, 0.0f))));
    uint zv = DsToUint32(zd);

    uint zPsm = g_zInfo.y;
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    // R6-D3：按 FLAG_SWIZZLE_Z32 分派 Z32/Z24 swizzle（g_zInfo.x 已由 C++ zbp<<5 转块号）
    uint zAddr = AddrZBufferBytes(g_zInfo.x, g_fbInfo.y, px, py, zPsm, g_flags.x);
    uint zWord = g_vram[zAddr >> 2u];
    uint zOld = (zBpp == 2u) ? ReadVram16(zAddr)
                             : ((zPsm == PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    zv &= zMaskVal;

    // 仓库极性确认：g_zInfo.z = ztst（反深度未完成前 C++ 仅放行 1=ALWAYS）；
    // 尾部写回 g_zInfo.w == 0u（zmask==false 允许写深度，Z24 保留高 8 位 zWord & 0xFF000000u）
    uint ztst = g_zInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;
```

---

## 6. 比较夹具完整落位版

=== FILE: ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp ===
```cpp
// File: ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp
// Q5-④：无窗口离屏 compare 夹具（不依赖 raylib 窗口；支持真机 HD4400 或 PS2X_GS_DX11_WARP=1）。
// 覆盖：DepthTarget::RunSelfCheck、I_Z32_WriteTest、F_ZWrite（开/默认关）、Z24 1:1 映射、
// Z32 float 有损事实、ZMSK 极性、GEQUAL/GREATER 禁用、非索引 CT32/CT16 与 T8 多 CLUT 回归。
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/ps2_gs_memory.h"

// 按 HEAD PRIVATE include 目录适配（include/ + src/lib/gs/dx11）
#if __has_include("runtime/gs/dx11/gs_dx11_depth_target.h")
#include "runtime/gs/dx11/gs_dx11_depth_target.h"
#else
#include "gs_dx11_depth_target.h"
#endif

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kWidth = 256u;
constexpr uint32_t kHeight = 256u;
constexpr uint32_t kTotalPixels = kWidth * kHeight; // 65536

constexpr uint32_t kFbp0Pages = 0u;     // FBP0：页 0（256x256 CT32 占 4x8=32 页）
constexpr uint32_t kFbp1Pages = 32u;    // FBP1：页 32（验证多 FBP 切换）
constexpr uint32_t kZbpPages = 64u;     // ZBP：页 64（非零页基址，验证 zbp<<5 换算）
constexpr uint32_t kTexCt32Blk = 3072u; // 非索引纹理块基址（页 96）
constexpr uint32_t kTexIdxBlk = 3584u;  // 索引纹理块基址（页 112）
constexpr uint32_t kClut0Blk = 4096u;   // CLUT0（页 128）
constexpr uint32_t kClut1Blk = 4128u;   // CLUT1（页 129）

uint64_t Fnv1a64(uint64_t h, uint32_t v) noexcept
{
    h ^= static_cast<uint64_t>(v);
    return h * 1099511628211ull;
}

// 打包 TEST 寄存器：zte(bit16) | ztst(bits17..18) | date(bit14) | datm(bit15)
uint64_t PackTestReg(bool zte, uint8_t ztst, bool date = false, bool datm = false) noexcept
{
    return (date ? (1ull << 14u) : 0ull) |
           (datm ? (1ull << 15u) : 0ull) |
           (zte ? (1ull << 16u) : 0ull) |
           (static_cast<uint64_t>(ztst & 3u) << 17u);
}

// 打包 ALPHA 寄存器：a(0..1) | b(2..3) | c(4..5) | d(6..7) | fix(32..39)
uint64_t PackAlphaReg(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint8_t fix) noexcept
{
    return static_cast<uint64_t>(a & 3u) |
           (static_cast<uint64_t>(b & 3u) << 2u) |
           (static_cast<uint64_t>(c & 3u) << 4u) |
           (static_cast<uint64_t>(d & 3u) << 6u) |
           (static_cast<uint64_t>(fix) << 32u);
}

GSPrimitiveBatch MakeBaseTri(uint32_t fbpPages, uint32_t zbpPages, uint8_t zpsm, bool zmask,
                             float x0, float y0, double z0,
                             float x1, float y1, double z1,
                             float x2, float y2, double z2,
                             uint8_t ztst = 1u) noexcept
{
    GSPrimitiveBatch b{};
    b.vertexCount = 3u;
    b.state.prim.type = GS_PRIM_TRIANGLE;
    b.state.prim.iip = true;
    b.state.prim.tme = false;
    b.state.prim.abe = false;
    b.state.prim.fst = true;
    b.state.colclamp = 1u; // CLAMP 模式

    auto &gs = b.state.context;
    gs.frame.fbp = fbpPages;
    gs.frame.fbw = 4u; // 4 * 64 = 256px
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;

    gs.zbuf.zbp = zbpPages;
    gs.zbuf.psm = zpsm;
    gs.zbuf.zmask = zmask;

    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kWidth - 1u;
    gs.scissor.y1 = kHeight - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.test = PackTestReg(/*zte=*/true, ztst);
    gs.alpha = PackAlphaReg(0u, 2u, 2u, 1u, 0x40u); // (Cs - 0)*FIX/128 + Cd

    b.vertices[0] = GSVertex{x0, y0, z0, 220u, 60u, 40u, 0x80u, 0.0f, 0.0f, 1.0f, 0u, 0u, 0u};
    b.vertices[1] = GSVertex{x1, y1, z1, 40u, 200u, 80u, 0x80u, 1.0f, 0.0f, 1.0f, 1024u, 0u, 0u};
    b.vertices[2] = GSVertex{x2, y2, z2, 50u, 90u, 230u, 0x80u, 0.0f, 1.0f, 1.0f, 0u, 1024u, 0u};
    return b;
}

// 预填合成纹理与两套 CLUT 至后端 VRAM（统一通过 WriteVram 走 swizzle）
void SeedSyntheticTextures(GSRasterBackend &be)
{
    for (uint32_t y = 0u; y < 64u; ++y)
    {
        for (uint32_t x = 0u; x < 64u; ++x)
        {
            const uint32_t r = (x * 4u) & 0xFFu;
            const uint32_t g = (y * 4u) & 0xFFu;
            const uint32_t b = (((x ^ y) & 8u) != 0u) ? 210u : 45u;
            const uint32_t a = 0x80u;
            be.WriteVram(GS_PSM_CT32, kTexCt32Blk, 1u, x, y, r | (g << 8u) | (b << 16u) | (a << 24u));
        }
    }

    for (uint32_t y = 0u; y < 32u; ++y)
    {
        for (uint32_t x = 0u; x < 32u; ++x)
        {
            const uint32_t r5 = (x & 31u);
            const uint32_t g5 = (y & 31u);
            const uint32_t b5 = ((x + y) & 31u);
            const uint32_t a1 = ((x + y) & 1u);
            const uint32_t p16 = r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
            be.WriteVram(GS_PSM_CT16, kTexCt32Blk + 64u, 1u, x, y, p16);
        }
    }

    for (uint32_t y = 0u; y < 32u; ++y)
    {
        for (uint32_t x = 0u; x < 32u; ++x)
        {
            be.WriteVram(GS_PSM_T8, kTexIdxBlk, 1u, x, y, (x + y * 3u) & 0xFFu);
        }
    }
    for (uint32_t cy = 0u; cy < 16u; ++cy)
    {
        for (uint32_t cx = 0u; cx < 16u; ++cx)
        {
            const uint32_t i = cy * 16u + cx;
            be.WriteVram(GS_PSM_CT32, kClut0Blk, 1u, cx, cy, (i & 0xFFu) | ((255u - i) << 8u) | (0x60u << 16u) | (0x80u << 24u));
            be.WriteVram(GS_PSM_CT32, kClut1Blk, 1u, cx, cy, ((255u - i) & 0xFFu) | (0x30u << 8u) | (i << 16u) | (0x80u << 24u));
        }
    }
    be.TextureFlush();
}

struct CaseResult
{
    const char *name = "";
    uint32_t colorDiff = 0u;
    uint32_t depthDiff = 0u;
    uint64_t refColorHash = 0ull;
    uint64_t tstColorHash = 0ull;
    uint64_t refDepthHash = 0ull;
    uint64_t tstDepthHash = 0ull;
    uint64_t accepted = 0ull;
    uint64_t fallback = 0ull;
    bool pass = false;
};

template <typename Fn>
CaseResult RunCompareCase(const char *name, const GSDx11Config &dxCfg, uint32_t checkFbpPages,
                          uint32_t checkZbpPages, uint8_t checkZPsm, bool checkDepth, Fn &&emitPrims)
{
    std::vector<uint8_t> cpuVram(kVramBytes, 0u);
    std::vector<uint8_t> dxVram(kVramBytes, 0u);

    GSCpuBackend cpu;
    cpu.Initialize(cpuVram.data(), kVramBytes);

    GSDx11Backend dx(dxCfg);
    dx.Initialize(dxVram.data(), kVramBytes);

    GSContext clearCtx{};
    clearCtx.frame.fbp = checkFbpPages;
    clearCtx.frame.fbw = 4u;
    clearCtx.frame.psm = GS_PSM_CT32;
    clearCtx.scissor.x1 = kWidth - 1u;
    clearCtx.scissor.y1 = kHeight - 1u;
    cpu.ClearFramebuffer(clearCtx, 0x80102030u);
    dx.ClearFramebuffer(clearCtx, 0x80102030u);

    // 预填非零深度底值：验证 Z24 高 8 位 0xA5 保留与未覆盖像素不被污染
    if (checkDepth)
    {
        const uint32_t zbBlocks = checkZbpPages << 5u;
        const uint32_t initZ = (checkZPsm == GS_PSM_Z24) ? 0xA5112233u : 0x00001234u;
        for (uint32_t y = 0u; y < kHeight; ++y)
        {
            for (uint32_t x = 0u; x < kWidth; ++x)
            {
                cpu.WriteVram(GS_PSM_Z32, zbBlocks, 4u, x, y, initZ);
                dx.WriteVram(GS_PSM_Z32, zbBlocks, 4u, x, y, initZ);
            }
        }
    }

    SeedSyntheticTextures(cpu);
    SeedSyntheticTextures(dx);

    emitPrims(cpu);
    emitPrims(dx);

    cpu.Flush();
    cpu.Sync(GSSyncReason::Finish);
    dx.Flush();
    dx.Sync(GSSyncReason::Finish);

    CaseResult r{};
    r.name = name;
    r.refColorHash = 14695981039346656037ull;
    r.tstColorHash = 14695981039346656037ull;
    r.refDepthHash = 14695981039346656037ull;
    r.tstDepthHash = 14695981039346656037ull;

    const uint32_t fbBlocks = checkFbpPages << 5u;
    const uint32_t zbBlocks = checkZbpPages << 5u;
    for (uint32_t y = 0u; y < kHeight; ++y)
    {
        for (uint32_t x = 0u; x < kWidth; ++x)
        {
            const uint32_t rc = cpu.ReadVram(GS_PSM_CT32, fbBlocks, 4u, x, y);
            const uint32_t tc = dx.ReadVram(GS_PSM_CT32, fbBlocks, 4u, x, y);
            r.refColorHash = Fnv1a64(r.refColorHash, rc);
            r.tstColorHash = Fnv1a64(r.tstColorHash, tc);
            if (rc != tc) ++r.colorDiff;

            if (checkDepth)
            {
                // Z24 同样按 Z32 整字读出以核验高 8 位未被破坏
                const uint32_t readPsm = (checkZPsm == GS_PSM_Z24) ? GS_PSM_Z32 : checkZPsm;
                const uint32_t rz = cpu.ReadVram(readPsm, zbBlocks, 4u, x, y);
                const uint32_t tz = dx.ReadVram(readPsm, zbBlocks, 4u, x, y);
                r.refDepthHash = Fnv1a64(r.refDepthHash, rz);
                r.tstDepthHash = Fnv1a64(r.tstDepthHash, tz);
                if (rz != tz) ++r.depthDiff;
            }
        }
    }

    r.accepted = dx.AcceptedCount();
    r.fallback = dx.FallbackCount();
    r.pass = (r.colorDiff == 0u) && (!checkDepth || r.depthDiff == 0u);
    return r;
}

void PrintResult(const CaseResult &r)
{
    std::printf("[%s] %-32s colorDiff=%u/%u depthDiff=%u/%u accepted=%llu fallback=%llu "
                "cHash=%016llx/%016llx zHash=%016llx/%016llx\n",
                r.pass ? "PASS" : "FAIL",
                r.name,
                r.colorDiff, kTotalPixels,
                r.depthDiff, kTotalPixels,
                static_cast<unsigned long long>(r.accepted),
                static_cast<unsigned long long>(r.fallback),
                static_cast<unsigned long long>(r.refColorHash),
                static_cast<unsigned long long>(r.tstColorHash),
                static_cast<unsigned long long>(r.refDepthHash),
                static_cast<unsigned long long>(r.tstDepthHash));
}
} // namespace

int main()
{
    // 0. 静态自检断言：Z24 1:1 映射、Z32 float 有损事实、ZMSK 极性、GEQUAL/GREATER 禁用、默认关行为
    char errBuf[160]{};
    if (!GSDx11DepthTarget::RunSelfCheck(errBuf, sizeof(errBuf)))
    {
        std::printf("[FAIL] DepthTarget::RunSelfCheck: %s\n", errBuf);
        return 1;
    }
    std::printf("[PASS] DepthTarget::RunSelfCheck (Z24 1:1 / Z32 lossy / ZMSK / GEQUAL&GREATER / default-off)\n");

    const GSDx11Config envCfg = LoadGSDx11ConfigFromEnv();

    // 默认关基线配置（模拟不设 PS2X_DX11_Z32_DEPTH 与 PS2X_DX11_EDGE_COVERAGE）
    GSDx11Config defaultOffCfg = envCfg;
    defaultOffCfg.backend = GSDx11BackendChoice::Dx11;
    defaultOffCfg.enableCompare = true;
    defaultOffCfg.enableEdgeCoverage = false;
    defaultOffCfg.enableTexMirrorLayout = false;
    defaultOffCfg.enableZ32Depth = false;

    // 仅开 Z32_DEPTH（刻意保持 enableEdgeCoverage=false，验证联动修复 F_ZWrite edgeDiff=506）
    GSDx11Config z32OnlyCfg = defaultOffCfg;
    z32OnlyCfg.enableZ32Depth = true;
    z32OnlyCfg.enableSwizzleZ32 = true;

    // 全新路径配置（TEX_MIRROR_LAYOUT + Z32_DEPTH + CLUT + HW_BLEND）
    GSDx11Config newCfg = defaultOffCfg;
    newCfg.enableEdgeCoverage = true;
    newCfg.enableTexMirrorLayout = true;
    newCfg.enableSwizzleC16 = true;
    newCfg.enableSwizzleZ32 = true;
    newCfg.enableZ32Depth = true;
    newCfg.enableClutSample = true;
    newCfg.hwBlendOpen = true;
    newCfg.sameStateBatching = true;

    bool allPass = true;

    // 1. 纯色 + ABE 混合（多 FBP）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t0 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                  16.0f, 16.0f, 1000.0, 220.0f, 32.0f, 1000.0, 48.0f, 224.0f, 1000.0);
            be.Submit(t0);
            auto t1 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                  40.0f, 40.0f, 2000.0, 240.0f, 120.0f, 2000.0, 60.0f, 240.0f, 2000.0);
            t1.state.prim.abe = true;
            be.Submit(t1);
            auto tOtherFb = MakeBaseTri(kFbp1Pages, kZbpPages, GS_PSM_Z32, true,
                                        10.0f, 10.0f, 500.0, 120.0f, 20.0f, 500.0, 20.0f, 120.0f, 500.0);
            be.Submit(tOtherFb);
        };
        const auto res = RunCompareCase("A_Solid_ABE_MultiFBP", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass;
    }

    // 2. B_Textured_CT32（R6-D2 回归）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                 20.0f, 20.0f, 1000.0, 236.0f, 24.0f, 1000.0, 28.0f, 232.0f, 1000.0);
            t.state.prim.tme = true;
            t.state.textureWidth = 64u;
            t.state.textureHeight = 64u;
            t.state.context.tex0.tbp0 = kTexCt32Blk;
            t.state.context.tex0.tbw = 1u;
            t.state.context.tex0.psm = GS_PSM_CT32;
            t.state.context.tex0.tw = 6u;
            t.state.context.tex0.th = 6u;
            t.state.context.tex0.tfx = 1u;
            t.state.context.tex0.tcc = 1u;
            be.Submit(t);
        };
        const auto res = RunCompareCase("B_Textured_CT32", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass && (res.accepted > 0ull);
    }

    // 3. CT16 + TEXA 切换
    {
        auto emit = [](GSRasterBackend &be) {
            auto t0 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                  16.0f, 16.0f, 1000.0, 120.0f, 16.0f, 1000.0, 16.0f, 120.0f, 1000.0);
            t0.state.prim.tme = true;
            t0.state.textureWidth = 32u;
            t0.state.textureHeight = 32u;
            t0.state.context.tex0.tbp0 = kTexCt32Blk + 64u;
            t0.state.context.tex0.tbw = 1u;
            t0.state.context.tex0.psm = GS_PSM_CT16;
            t0.state.context.tex0.tfx = 1u;
            t0.state.context.tex0.tcc = 1u;
            t0.state.texa.ta0 = 0x20u;
            t0.state.texa.ta1 = 0x80u;
            t0.state.texa.aem = true;
            be.Submit(t0);

            auto t1 = t0;
            t1.vertices[0].x = 128.0f; t1.vertices[0].y = 128.0f;
            t1.vertices[1].x = 240.0f; t1.vertices[1].y = 128.0f;
            t1.vertices[2].x = 128.0f; t1.vertices[2].y = 240.0f;
            t1.state.texa.ta0 = 0x55u;
            t1.state.texa.ta1 = 0xAAu;
            t1.state.texa.aem = false;
            be.Submit(t1);
        };
        const auto res = RunCompareCase("C_Textured_CT16_TexaSwitch", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass;
    }

    // 4. T8 索引纹理多 CLUT 回归
    {
        auto emit = [](GSRasterBackend &be) {
            GSTexClutReg tc{};
            tc.cbw = 1u;
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                 16.0f, 16.0f, 1000.0, 124.0f, 20.0f, 1000.0, 20.0f, 124.0f, 1000.0);
            t.state.prim.tme = true;
            t.state.textureWidth = 32u;
            t.state.textureHeight = 32u;
            t.state.context.tex0.tbp0 = kTexIdxBlk;
            t.state.context.tex0.tbw = 1u;
            t.state.context.tex0.psm = GS_PSM_T8;
            t.state.context.tex0.cbp = kClut0Blk;
            t.state.context.tex0.cpsm = GS_PSM_CT32;
            t.state.context.tex0.cld = 1u;
            t.state.context.tex0.tfx = 1u;
            t.state.context.tex0.tcc = 1u;
            be.LoadClut(t.state.context.tex0, tc);
            be.Submit(t);

            auto t2 = t;
            t2.vertices[0].x = 132.0f; t2.vertices[0].y = 132.0f;
            t2.vertices[1].x = 240.0f; t2.vertices[1].y = 136.0f;
            t2.vertices[2].x = 136.0f; t2.vertices[2].y = 240.0f;
            t2.state.context.tex0.cbp = kClut1Blk;
            be.LoadClut(t2.state.context.tex0, tc);
            be.Submit(t2);
        };
        const auto res = RunCompareCase("D_Indexed_T8_MultiClut", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass;
    }

    // 5. E_DepthWrite_Z24（验证 Z24 写回 + 高 8 位 0xA5 保留；预期：colorDiff==0, depthDiff==0, accepted==1, fallback==0）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z24, /*zmask=*/false,
                                 24.0f, 24.0f, 0x00123456, 224.0f, 24.0f, 0x00654321, 24.0f, 224.0f, 0x00ABCDEF);
            be.Submit(t);
        };
        const auto res = RunCompareCase("E_DepthWrite_Z24_Enabled", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z24, true, emit);
        PrintResult(res);
        allPass = allPass && res.pass && (res.accepted == 1ull) && (res.fallback == 0ull);
    }

    // 6. F_ZWrite（开启态仅开 Z32_DEPTH 验证 edgeDiff==0；默认关必须 fallback==1 && diff==0）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                 18.0f, 22.0f, 0x00400000, 238.0f, 54.0f, 0x00400000, 42.0f, 234.0f, 0x00400000);
            be.Submit(t);
        };
        const auto resOn = RunCompareCase("F_ZWrite_Enabled_NoEdgeFlag", z32OnlyCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOn);
        const auto resOff = RunCompareCase("F_ZWrite_DefaultOff", defaultOffCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOff);
        // 达标口径：开态 colorDiff(edgeDiff)==0 && depthDiff==0 && accepted==1 && fallback==0；
        // 默认关：accepted==0 && fallback==1 && colorDiff==0 && depthDiff==0
        allPass = allPass && resOn.pass && (resOn.accepted == 1ull) && (resOn.fallback == 0ull) &&
                  resOff.pass && (resOff.accepted == 0ull) && (resOff.fallback == 1ull);
    }

    // 7. I_Z32_WriteTest（>2^24 精确整数 Z32 + 接近 0xFFFFFFFF 边界；验证 precise Double-Single 与 DsToUint32）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t1 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                  20.0f, 20.0f, 0x01234567, 160.0f, 28.0f, 0x01234567, 28.0f, 160.0f, 0x01234567);
            be.Submit(t1);
            auto t2 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                  120.0f, 120.0f, 4294967280.0, 240.0f, 124.0f, 4294967280.0, 124.0f, 240.0f, 4294967280.0);
            be.Submit(t2);
        };
        const auto resOn = RunCompareCase("I_Z32_WriteTest_Enabled", z32OnlyCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOn);
        const auto resOff = RunCompareCase("I_Z32_WriteTest_DefaultOff", defaultOffCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOff);
        // 达标口径：开态 zDiff==0, colorDiff==0, accepted==2, fallback==0；默认关 accepted==0, fallback==2, diff==0
        allPass = allPass && resOn.pass && (resOn.accepted == 2ull) && (resOn.fallback == 0ull) &&
                  resOff.pass && (resOff.accepted == 0ull) && (resOff.fallback == 2ull);
    }

    // 8. GEQUAL(2) 与 GREATER(3) 禁用运行时回退验证（反深度归一化未完成前必须拒收走 CPU）
    {
        auto emit = [](GSRasterBackend &be) {
            auto tGe = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                   24.0f, 24.0f, 0x00800000, 140.0f, 24.0f, 0x00800000, 24.0f, 140.0f, 0x00800000,
                                   /*ztst=*/2u);
            be.Submit(tGe);
            auto tGt = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                   100.0f, 100.0f, 0x00900000, 220.0f, 100.0f, 0x00900000, 100.0f, 220.0f, 0x00900000,
                                   /*ztst=*/3u);
            be.Submit(tGt);
        };
        const auto res = RunCompareCase("J_ZTest_GEQUAL_GREATER_Reject", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(res);
        // 达标口径：accepted==0 && fallback==2 && colorDiff==0 && depthDiff==0
        allPass = allPass && res.pass && (res.accepted == 0ull) && (res.fallback == 2ull);
    }

    std::printf("Q5_COMPARE_OVERALL: %s\n", allPass ? "PASS" : "FAIL");
    return allPass ? 0 : 1;
}
```
=== END FILE ===

> **实测状态**：以上为源码级落位补丁与达标断言；在目标机（i3-4170 / HD 4400 驱动 `20.19.15.4531`）与 WARP 上实际执行前，所有用例均标为**待真机复测**，不臆造 PASS。

---

## 7. 自检断言、编译命令与默认关回归口径

### CMake 目标（`ps2xRuntime/CMakeLists.txt`）
```cmake
if(WIN32)
    add_executable(gs_dx11_q5_compare_test
        tests/gs_dx11_q5_compare_test.cpp
    )
    target_include_directories(gs_dx11_q5_compare_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11
    )
    target_link_libraries(gs_dx11_q5_compare_test PRIVATE ps2xRuntime)
    add_test(NAME gs_dx11_q5_compare_test COMMAND gs_dx11_q5_compare_test)
endif()
```

### 编译与运行命令（Windows PowerShell）
```powershell
# 编译 compare 夹具
cmake --build build --config Release --target gs_dx11_q5_compare_test

# 真机 HD 4400 离屏运行
.\build\ps2xRuntime\Release\gs_dx11_q5_compare_test.exe

# WARP 离线无核显批验证
$env:PS2X_GS_DX11_WARP="1"
.\build\ps2xRuntime\Release\gs_dx11_q5_compare_test.exe
Remove-Item Env:PS2X_GS_DX11_WARP

# 默认关全量回归（不设 PS2X_DX11_Z32_DEPTH，核对与现状 100% 一致）
Remove-Item Env:PS2X_DX11_Z32_DEPTH -ErrorAction SilentlyContinue
ctest --test-dir build -C Release --output-on-failure
```

### 自检与默认关回归断言口径
- **静态自检**：`GSDx11DepthTarget::RunSelfCheck` 覆盖 Z24↔D24_UNORM 7 组边界值 1:1 往返、`0x01000001u` float32 精度丢失事实、ZMSK 极性（`zmask=false` 写/`true` 禁写）、GEQUAL(2)/GREATER(3) 拒收、DATE=1/ZTE=0 拒收与默认关行为。
- **默认关回归**：未设置 `PS2X_DX11_Z32_DEPTH`（默认 `0`）时，`F_ZWrite` 与 `I_Z32` 必走 `EvaluateDepthGate` 拒收（`accepted=0, fallback>0, colorDiff=0, depthDiff=0`），`useFullBboxQuad` 仍仅受 `enableEdgeCoverage` 控制，不引入任何额外 DSV 分配或回读开销。
- **开启态预期（待真机复测）**：`I_Z32_WriteTest_Enabled` 目标 `zDiff=0, colorDiff=0, accepted=2, fallback=0`；`F_ZWrite_Enabled_NoEdgeFlag` 目标 `colorDiff(edgeDiff)=0, depthDiff=0, accepted=1, fallback=0`；`J_ZTest_GEQUAL_GREATER_Reject` 目标 `accepted=0, fallback=2, diff=0`。
WebChannel 会话已建立并关闭 (SID=_V_k61...tNxQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_63f376d45faed875 requestId=r_6e1644b7f334ee38 responseId=rc_e5d0dfdc035fab3e
生成遥测: 出 15.6K tok · 解码 153.1 t/s (峰值 469) · 端到端 126.7 t/s · 首字 13.7s · 总 123.2s

生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补充 CLUT 纹理资源管理与配套 HLSL 实现
[Agent 状态] 补全 CLUT 缓存管理与资源绑定逻辑
[思考] 继续阅读文件内容以定位截断点
模型输出:
续接自 `src/lib/gs/dx11/gs_dx11_clut_state.cpp` 中 `GSDx11ClutState::EnsureIndexedTexSrv` 截断处（`Initialize` 的 `512 × clutSlots R32_UINT` 创建及 `LoadClut`/`EnsureCsm2ForDraw` 的 `cbw/cou/cov/cld/csa` 解码已在上半段给出，以下给出完整 `EnsureIndexedTexSrv` 以便直接拼接，并补齐后端绑定、状态签名、HLSL、自检用例与验证风险）。

---

### 1. 续接 `gs_dx11_clut_state.cpp`（完整 `EnsureIndexedTexSrv`）

落点：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp` 末尾，替换被截断的 `GSDx11ClutState::EnsureIndexedTexSrv`：
```cpp
ID3D11ShaderResourceView *GSDx11ClutState::EnsureIndexedTexSrv(const GSTex0Reg &tex0,
                                                               uint16_t width, uint16_t height,
                                                               uint32_t vramWriteEpoch) noexcept
{
    if (!Ready() || device_ == nullptr || device_->Device() == nullptr || device_->Context() == nullptr)
        return nullptr;
    if (width == 0u || height == 0u || width > 1024u || height > 1024u)
        return nullptr;

    const IdxTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, width, height, vramWriteEpoch};
    ++useSeq_;

    // 1. 缓存命中检查：同 (tbp0, tbw, psm, w, h, vramWriteEpoch) 直接复用 SRV
    for (auto &e : idxCache_)
    {
        if (e.valid && e.key == key && e.srv != nullptr)
        {
            e.lastUseSeq = useSeq_;
            return e.srv.Get();
        }
    }

    // 2. 优先复用同尺寸的失效槽（省去 CreateTexture2D），否则按 LRU 淘汰最旧槽
    IdxTexEntry *victim = nullptr;
    for (auto &e : idxCache_)
    {
        if (!e.valid && e.tex != nullptr && e.allocW == width && e.allocH == height)
        {
            victim = &e;
            break;
        }
    }
    if (victim == nullptr)
    {
        victim = &idxCache_[0];
        for (auto &e : idxCache_)
        {
            if (!e.valid && e.tex == nullptr)
            {
                victim = &e;
                break;
            }
            if (e.lastUseSeq < victim->lastUseSeq)
            {
                victim = &e;
            }
        }
    }

    // 3. 首次分配或尺寸变化时创建 R8_UINT 2D 纹理与 SRV（失败仅粘性关闭 CLUT）
    if (victim->tex == nullptr || victim->allocW != width || victim->allocH != height)
    {
        victim->srv.Reset();
        victim->tex.Reset();

        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1u;
        td.ArraySize = 1u;
        td.Format = DXGI_FORMAT_R8_UINT;
        td.SampleDesc.Count = 1u;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(device_->Device()->CreateTexture2D(&td, nullptr, victim->tex.GetAddressOf())))
        {
            MarkStickyFallback("CreateTexture2D(idxTex R8_UINT) failed");
            return nullptr;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format = DXGI_FORMAT_R8_UINT;
        srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvd.Texture2D.MipLevels = 1u;
        if (FAILED(device_->Device()->CreateShaderResourceView(victim->tex.Get(), &srvd, victim->srv.GetAddressOf())))
        {
            victim->tex.Reset();
            MarkStickyFallback("CreateShaderResourceView(idxSrv) failed");
            return nullptr;
        }
        victim->allocW = width;
        victim->allocH = height;
    }

    // 4. 经 GSMem 逐像素解 swizzle 写入线性 R8 缓冲并上传至 t2
    const size_t totalBytes = static_cast<size_t>(width) * height;
    if (scratchIdx_.size() < totalBytes) scratchIdx_.resize(totalBytes);

    for (uint32_t y = 0u; y < height; ++y)
    {
        uint8_t *dstRow = scratchIdx_.data() + static_cast<size_t>(y) * width;
        for (uint32_t x = 0u; x < width; ++x)
        {
            dstRow[x] = ReadIndexedTexel(tex0.psm, tex0.tbp0, tex0.tbw, x, y);
        }
    }

    device_->Context()->UpdateSubresource(
        victim->tex.Get(), 0u, nullptr, scratchIdx_.data(), width, 0u);

    victim->valid = true;
    victim->key = key;
    victim->lastUseSeq = useSeq_;
    return victim->srv.Get();
}
```

---

### 2. 配置与准入评估补丁

#### 2.1 `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`（插入位置：`enableClutSample` 下一行）
```cpp
    bool enableClutSample = false;      // PS2X_DX11_CLUT_SAMPLE: 0..1（默认 0，保守回退 CPU）
    bool enableCsm2Clut = false;        // PS2X_DX11_CLUT_CSM2: 0..1（默认 0，CSM2 保守回退 CPU）
```
并在 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp` 紧邻 `PS2X_DX11_CLUT_SAMPLE` 解析处追加：
```cpp
    cfg.enableCsm2Clut = ParseEnvBool("PS2X_DX11_CLUT_CSM2", cfg.enableCsm2Clut);
```

#### 2.2 `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h`（插入位置：`GSDx11EvalContext::enableClutSample` 下一行）
```cpp
    bool enableClutSample = false;
    bool enableCsm2Clut = false;
```

#### 2.3 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp`
落点 1：匿名命名空间 `IsIndexedTexPsm` 后插入：
```cpp
bool IsSupportedClutPsm(uint8_t cpsm) noexcept
{
    return cpsm == GS_PSM_CT32 || cpsm == GS_PSM_CT24 ||
           cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
}
```

落点 2：替换 `hwEvaluate` 内 `if (st.prim.tme)` 块（原 `250-264` 行）：
```cpp
    if (st.prim.tme)
    {
        if (!IsSupportedTexPsm(gs.tex0.psm)) return Reject(GSDx11RejectReason::TexPsm);
        const GSDecodedTex1Reg tex1 = DecodeTex1Reg(gs.tex1);
        if (gs.tex0.tbw == 0u || st.textureWidth == 0u || st.textureHeight == 0u ||
            (st.linearFilter && tex1.mmin >= 2u) || gs.tex0.tfx >= 2u)
            return Reject(GSDx11RejectReason::TexCfgBad);

        // Q2 CLUT 准入：校验 CPSM 合法性与 CSM2 开关；CSM2 且 cbw==0 拒绝回退 CPU
        if (IsIndexedTexPsm(gs.tex0.psm))
        {
            if (!IsSupportedClutPsm(gs.tex0.cpsm))
                return Reject(GSDx11RejectReason::TexPsm);
            if (gs.tex0.csm != 0u)
            {
                if (!ctx.enableCsm2Clut || st.texclut.cbw == 0u)
                    return Reject(GSDx11RejectReason::TexCfgBad);
            }
            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
                return Reject(GSDx11RejectReason::TexCfgBad);
        }

        const GSDx11PageSet texPages = EstimateTexPages(gs.tex0, st.textureWidth, st.textureHeight);
        if (texPages.intersects(ctx.gpuColorPages.unionWith(ctx.gpuZPages)))
            return Reject(GSDx11RejectReason::TexHwOwnedOverlap);
        if (texPages.intersects(ctx.batchColorPages.unionWith(ctx.batchZPages)))
            return Reject(GSDx11RejectReason::TexBatchOverlap);
    }
```

---

### 3. Backend 接入补丁（状态签名、失效与 SRV 绑定）

#### 3.1 `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`
1. 前置声明区追加：`class GSDx11ClutState;`
2. `PendingBatch` 结构体替换：
```cpp
    struct PendingBatch
    {
        GSPrimitiveBatch batch;
        GSDx11BlendMapping blend;
        GSDx11Bbox bbox;
        uint32_t clutSlot = 0u;  // 锁定提交时刻的 CLUT 槽号，禁止跨 CLUT 合批
        uint32_t clutEpoch = 0u; // 锁定提交时刻的 CLUT 失效序号
    };
```
3. `GSDx11Backend` 私有成员区追加：
```cpp
    std::unique_ptr<GSDx11ClutState> clutState_;
    uint32_t clutEpoch_ = 1u;
```

#### 3.2 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`

落点 1：顶部 `#include` 追加 `#include "gs_dx11_clut_state.h"`。

落点 2：替换 `DrawStateSig`、`MakeDrawStateSig`、`FillCbFromBatch`（原 `146-279` 行）：
```cpp
bool IsIndexedTexPsmBackend(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4 ||
           psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

struct DrawStateSig
{
    uint32_t fbp = 0, fbw = 0, psm = 0, fbmsk = 0, zbp = 0, zpsm = 0;
    uint32_t tex0Tbp0 = 0, tex0Tbw = 0, tex0Psm = 0, tex0Tw = 0, tex0Th = 0, tex0Csa = 0;
    uint32_t tex0Tfx = 0, tex0Tcc = 0, tex0Cbp = 0, tex0Cpsm = 0, tex0Cou = 0, tex0Cld = 0, tex0Csm = 0;
    // Q2：补齐 CSM2 的 cbw/cov 与 CLUT 槽号/失效序号，彻底阻断跨 CLUT 合批
    uint32_t texClutCbw = 0, texClutCov = 0, clutSlot = 0, clutEpoch = 0;
    uint64_t clampPack = 0;
    uint32_t texaPack = 0;
    uint32_t tex1Mmin = 0;
    uint32_t alphaWord = 0, primWord = 0, flagsWord = 0;
    uint16_t scX0 = 0, scY0 = 0, scX1 = 0, scY1 = 0;
    uint8_t ztst = 0, zmask = 0, ate = 0, atst = 0, afail = 0;
    uint8_t date = 0, pabe = 0, fba = 0, dthe = 0, fge = 0, aa1 = 0, scanmsk = 0;
    uint8_t aref = 0, datm = 0, aem = 0, colclamp = 0;
    uint16_t xyOffX = 0, xyOffY = 0;
    uint32_t tex1Pack = 0;
    uint32_t fogPack = 0;
    uint64_t dimx = 0;
    uint32_t ctxt = 0;

    bool operator==(const DrawStateSig &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm && fbmsk == o.fbmsk && zbp == o.zbp && zpsm == o.zpsm &&
               tex0Tbp0 == o.tex0Tbp0 && tex0Tbw == o.tex0Tbw && tex0Psm == o.tex0Psm &&
               tex0Tw == o.tex0Tw && tex0Th == o.tex0Th && tex0Csa == o.tex0Csa &&
               tex0Tfx == o.tex0Tfx && tex0Tcc == o.tex0Tcc && tex0Cbp == o.tex0Cbp && tex0Cpsm == o.tex0Cpsm &&
               tex0Cou == o.tex0Cou && tex0Cld == o.tex0Cld && tex0Csm == o.tex0Csm &&
               texClutCbw == o.texClutCbw && texClutCov == o.texClutCov &&
               clutSlot == o.clutSlot && clutEpoch == o.clutEpoch &&
               clampPack == o.clampPack && texaPack == o.texaPack && tex1Mmin == o.tex1Mmin &&
               alphaWord == o.alphaWord && primWord == o.primWord && flagsWord == o.flagsWord &&
               scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
               ztst == o.ztst && zmask == o.zmask && ate == o.ate && atst == o.atst && afail == o.afail &&
               date == o.date && pabe == o.pabe && fba == o.fba && dthe == o.dthe && fge == o.fge &&
               aa1 == o.aa1 && scanmsk == o.scanmsk &&
               aref == o.aref && datm == o.datm && aem == o.aem && colclamp == o.colclamp &&
               xyOffX == o.xyOffX && xyOffY == o.xyOffY && tex1Pack == o.tex1Pack &&
               fogPack == o.fogPack && dimx == o.dimx && ctxt == o.ctxt;
    }
};

DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch, uint32_t clutSlot, uint32_t clutEpoch) noexcept
{
    const auto &gs = batch.state.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);
    DrawStateSig s{};
    s.fbp = gs.frame.fbp; s.fbw = gs.frame.fbw; s.psm = gs.frame.psm; s.fbmsk = gs.frame.fbmsk;
    s.zbp = gs.zbuf.zbp; s.zpsm = gs.zbuf.psm;
    s.tex0Tbp0 = gs.tex0.tbp0; s.tex0Tbw = gs.tex0.tbw; s.tex0Psm = gs.tex0.psm;
    s.tex0Tw = gs.tex0.tw; s.tex0Th = gs.tex0.th; s.tex0Csa = gs.tex0.csa;
    s.tex0Tfx = gs.tex0.tfx; s.tex0Tcc = gs.tex0.tcc;
    s.tex0Cbp = gs.tex0.cbp; s.tex0Cpsm = gs.tex0.cpsm; s.tex0Cou = batch.state.texclut.cou;
    s.tex0Cld = gs.tex0.cld; s.tex0Csm = gs.tex0.csm;
    s.texClutCbw = batch.state.texclut.cbw;
    s.texClutCov = batch.state.texclut.cov;
    s.clutSlot = clutSlot;
    s.clutEpoch = clutEpoch;
    s.clampPack = static_cast<uint64_t>(cl.wms) | (static_cast<uint64_t>(cl.wmt) << 2u) |
                  (static_cast<uint64_t>(cl.minu) << 8u) | (static_cast<uint64_t>(cl.maxu) << 24u) |
                  (static_cast<uint64_t>(cl.minv) << 40u) | (static_cast<uint64_t>(cl.maxv) << 56u);
    s.texaPack = static_cast<uint32_t>(batch.state.texa.ta0 | (batch.state.texa.ta1 << 8u));
    s.tex1Mmin = t1.mmin;
    s.alphaWord = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u) | (alpha.fix << 8u));
    const auto &pr = batch.state.prim;
    s.primWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) | ((pr.fst ? 1u : 0u) << 5));
    s.flagsWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                        ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) |
                                        ((batch.state.linearFilter ? 1u : 0u) << 5) | ((pr.fst ? 1u : 0u) << 6));
    s.scX0 = gs.scissor.x0; s.scY0 = gs.scissor.y0; s.scX1 = gs.scissor.x1; s.scY1 = gs.scissor.y1;
    s.ztst = test.ztst; s.zmask = gs.zbuf.zmask ? 1u : 0u;
    s.ate = test.ate ? 1u : 0u; s.atst = test.atst; s.afail = test.afail;
    s.date = test.date ? 1u : 0u;
    s.pabe = batch.state.pabe ? 1u : 0u;
    s.fba = DecodeFbaReg(gs.fba) ? 1u : 0u;
    s.dthe = DecodeDtheReg(batch.state.dthe) ? 1u : 0u;
    s.fge = pr.fge ? 1u : 0u;
    s.aa1 = pr.aa1 ? 1u : 0u;
    s.scanmsk = DecodeScanmskReg(batch.state.scanmsk);
    s.aref = test.aref;
    s.datm = test.datm ? 1u : 0u;
    s.aem = batch.state.texa.aem ? 1u : 0u;
    s.colclamp = DecodeColclampReg(batch.state.colclamp) ? 1u : 0u;
    s.xyOffX = gs.xyoffset.ofx;
    s.xyOffY = gs.xyoffset.ofy;
    s.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                 (static_cast<uint32_t>(t1.mxl & 0x7u) << 1u) |
                 (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                 (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                 (static_cast<uint32_t>(t1.l & 0x3u) << 6u) |
                 (static_cast<uint32_t>(static_cast<uint16_t>(t1.k & 0xFFFu)) << 8u);
    s.fogPack = static_cast<uint32_t>(batch.state.fogR) |
                (static_cast<uint32_t>(batch.state.fogG) << 8u) |
                (static_cast<uint32_t>(batch.state.fogB) << 16u);
    s.dimx = batch.state.dimx;
    s.ctxt = pr.ctxt ? 1u : 0u;
    return s;
}

void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlot, bool useIdxTex) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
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
                  (st.prim.fst ? 64u : 0u);
    cb.flags[1] = clutSlot;
    // g_flags.z：bit0=CSM2 标志，bit1=索引纹理走 t2(g_idxTex) 标志；不改变 sizeof(GsDrawCbCpu)==416u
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
```

落点 3：替换 `~GSDx11Backend`、`TryInitializeDevice`、`Reset`、`PrepareEvalContext`、`OnDeviceLost`：
```cpp
GSDx11Backend::~GSDx11Backend()
{
    FlushPending();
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
    if (!vram_->Initialize(vram, vramSize, *device_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Vram: Initialize failed");
        return false;
    }
    shaders_ = std::make_unique<GSDx11Shaders>(*device_, config_);
    if (!shaders_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Shaders: %s", shaders_->LastError());
        return false;
    }
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, static_cast<uint32_t>(sizeof(VsInputCpu)), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, static_cast<uint32_t>(sizeof(GsDrawCbCpu)), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }

    // Q2：仅开启 CLUT 开关时初始化；失败时仅粘性关闭 CLUT，不影响非索引 DX11 路径
    clutState_ = std::make_unique<GSDx11ClutState>();
    if (config_.enableClutSample)
    {
        (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);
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
    if (cpu_) cpu_->Reset();

    if (dxReady_ && !deviceLost_)
    {
        if (clutState_) clutState_->Reset();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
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
    // Q2：配置开启且 clutState_ 就绪（未粘性回退）才放行索引纹理
    ctx.enableClutSample = config_.enableClutSample && (clutState_ && clutState_->Ready());
    ctx.enableCsm2Clut = config_.enableCsm2Clut;
    const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
    ctx.hasZ = gs.zbuf.zmask && ctxTest.ztst == 1u;
    ctx.fbp = gs.frame.fbp;
    ctx.fbw = gs.frame.fbw;
    ctx.psm = gs.frame.psm;
    ctx.zbp = gs.zbuf.zbp;
    ctx.zpsm = gs.zbuf.psm;
    ctx.scX0 = gs.scissor.x0;
    ctx.scX1 = gs.scissor.x1;
    ctx.scY0 = gs.scissor.y0;
    ctx.scY1 = gs.scissor.y1;
    ctx.batchColorPages = batchColorPages_;
    ctx.batchZPages = batchZPages_;
    if (vram_)
    {
        ctx.gpuColorPages = vram_->GpuColorPages();
        ctx.gpuZPages = vram_->GpuZPages();
    }
}

void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
{
    deviceLost_ = true;
    dxReady_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->MarkLost(true, reason, 0);
}
```

落点 4：替换 `Submit`、`LoadClut`、`BeginTransfer`、`UploadImage`、`TextureFlush`、`ClearFramebuffer`、`WriteVram`：
```cpp
void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    if (!config_.enableBatching && !config_.sameStateBatching && !pending_.empty()) FlushPending();

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
        return;
    }

    uint32_t drawClutSlot = clutSlotCursor_;
    uint32_t drawClutEpoch = clutEpoch_;

    // Q2：索引纹理入队前完成 CSM2 槽更新与 R8_UINT 索引纹理就绪校验；
    // 若资源创建失败则仅粘性关闭 CLUT 并回退本图元至 CPU，不触发整卡 OnDeviceLost。
    const auto &st = batch.state;
    const auto &gs = st.context;
    if (st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm))
    {
        bool clutOk = (clutState_ && clutState_->Ready());
        if (clutOk && gs.tex0.csm != 0u)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            clutOk = clutState_->EnsureCsm2ForDraw(
                gs.tex0, st.texclut, vramWriteEpoch_, drawClutSlot, drawClutEpoch);
            if (clutOk)
            {
                clutSlotCursor_ = drawClutSlot;
                clutEpoch_ = drawClutEpoch;
            }
        }
        if (clutOk)
        {
            clutOk = (clutState_->EnsureIndexedTexSrv(
                          gs.tex0, st.textureWidth, st.textureHeight, vramWriteEpoch_) != nullptr);
        }
        if (!clutOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            clutMemoValid_ = false;
            if (clutState_) clutState_->InvalidateVramCache();
            return;
        }
    }

    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    pending_.push_back(PendingBatch{batch, bm, box, drawClutSlot, drawClutEpoch});

    auto estimateColorPages = [&](const GSDx11Bbox &b) {
        const uint32_t fbpBlocks = batch.state.context.frame.fbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(fbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.frame.psm, b);
        return EstimateTargetPagesFast(fbpBlocks, batch.state.context.frame.fbw,
                                       batch.state.context.frame.psm, b);
    };
    auto estimateZPages = [&](const GSDx11Bbox &b) {
        const uint32_t zbpBlocks = batch.state.context.zbuf.zbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(zbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.zbuf.psm, b);
        return EstimateTargetPagesFast(zbpBlocks, batch.state.context.frame.fbw,
                                       batch.state.context.zbuf.psm, b);
    };
    batchColorPages_.orWith(estimateColorPages(box));
    if (batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
}

void GSDx11Backend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    const bool sameClut = clutMemoValid_ && clutMemoEpoch_ == vramWriteEpoch_ &&
                          lastClutTex0_.tbp0 == tex0.tbp0 && lastClutTex0_.tbw == tex0.tbw &&
                          lastClutTex0_.psm == tex0.psm &&
                          lastClutTex0_.cbp == tex0.cbp && lastClutTex0_.cpsm == tex0.cpsm &&
                          lastClutTex0_.csm == tex0.csm && lastClutTex0_.csa == tex0.csa &&
                          lastClutTex0_.cld == tex0.cld && lastClutReg_.cbw == texclut.cbw &&
                          lastClutReg_.cou == texclut.cou && lastClutReg_.cov == texclut.cov;
    if (sameClut)
    {
        ++clutSkipCount_;
        return;
    }

    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_) vram_->PullGpu();
    if (cpu_) cpu_->LoadClut(tex0, texclut);

    if (dxReady_ && !deviceLost_ && config_.enableClutSample && clutState_ && clutState_->Ready())
    {
        uint32_t newSlot = clutSlotCursor_;
        uint32_t newEpoch = clutEpoch_;
        if (clutState_->LoadClut(tex0, texclut, vramWriteEpoch_, newSlot, newEpoch))
        {
            clutSlotCursor_ = newSlot;
            clutEpoch_ = newEpoch;
        }
    }
    else
    {
        clutSlotCursor_ = (clutSlotCursor_ + 1u) % config_.clutSlots;
        ++clutEpoch_;
    }

    lastClutTex0_ = tex0;
    lastClutReg_ = texclut;
    clutMemoEpoch_ = vramWriteEpoch_;
    clutMemoValid_ = true;
}

void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        vram_->PullGpu();
    }
    if (cpu_) cpu_->BeginTransfer(command);
    if (command.direction == 0u || command.direction == 2u)
    {
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
}

void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
}

void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
    if (cpu_) cpu_->TextureFlush();
    if (vram_ && dxReady_ && !deviceLost_) vram_->PushGpu();
}

bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_) vram_->PullGpu();
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    return ok;
}

void GSDx11Backend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_) { vram_->PullGpu(); gpuWroteSinceSync_ = false; }
    if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
    if (vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
}
```

落点 5：替换 `BindAndDrawBatch`、`BindAndDrawGroup`（同步修复原代码 `&nullSrv` 越界读栈 UB）并更新 `FlushPending` 内两处 `MakeDrawStateSig` 调用：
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
    }
    vram_->UnbindUav();

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, vramWriteEpoch_);
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(3u, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    GsDrawCbCpu cb{};
    FillCbFromBatch(cb, b, item.bbox, item.clutSlot, isIndexed);
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);

    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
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

    // 绑定 t0(512xclutSlots R32_UINT)、t1(非索引纹理)、t2(索引纹理 R8_UINT)
    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
        idxSrv,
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

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(3u, 0u);

    vram_->UnbindUav();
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
    const auto &st = first.batch.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, vramWriteEpoch_);
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }

    const uint32_t vertCount = 3u * static_cast<uint32_t>(count);

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(vertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    GsDrawCbCpu cb{};
    FillCbFromBatch(cb, first.batch, first.bbox, first.clutSlot, isIndexed);
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    for (size_t i = 0u; i < count; ++i)
        FillVertsFromBatch(verts + 3u * i, items[start + i].batch);

    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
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

    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
        idxSrv,
        nullptr,
    };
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
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(vertCount, 0u);

    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}
```
在 `FlushPending()` 的 `sameStateBatching` 循环中（原 `882/886` 行），将两处调用替换为：
```cpp
const DrawStateSig key = MakeDrawStateSig(pending_[i].batch, pending_[i].clutSlot, pending_[i].clutEpoch);
...
if (MakeDrawStateSig(pending_[e].batch, pending_[e].clutSlot, pending_[e].clutEpoch) != key) break;
```

---

### 4. HLSL 配套修改（完整文件）

=== FILE: src/lib/gs/dx11/shaders/gs_uav_common.hlsl ===
```hlsl
// SM5.0 M1 UAV 公共头：禁用 fp64、禁用 fragment interlock、cbuffer 严格 16B 对齐

static const uint PSM_CT32  = 0u;
static const uint PSM_CT24  = 1u;
static const uint PSM_CT16  = 2u;
static const uint PSM_CT16S = 10u;
static const uint PSM_T8    = 19u;
static const uint PSM_T4    = 20u;
static const uint PSM_T8H   = 27u;
static const uint PSM_T4HL  = 36u;
static const uint PSM_T4HH  = 44u;
static const uint PSM_Z32   = 48u;
static const uint PSM_Z24   = 49u;
static const uint PSM_Z16   = 50u;
static const uint PSM_Z16S  = 58u;

static const uint FLAG_ABE       = 1u << 0u;
static const uint FLAG_IIP       = 1u << 1u;
static const uint FLAG_TME       = 1u << 2u;
static const uint FLAG_FGE       = 1u << 3u;
static const uint FLAG_AEM       = 1u << 4u;
static const uint FLAG_LINEAR    = 1u << 5u;
static const uint FLAG_FST       = 1u << 6u;

// g_flags.z 子标志
static const uint CLUT_FLAG_CSM2       = 1u << 0u;
static const uint CLUT_FLAG_USE_IDXTEX = 1u << 1u;

cbuffer GsDrawCB : register(b0)
{
    uint4  g_fbInfo;      // x=fbp(块号), y=fbw(64px单位), z=fbPsm, w=fbmsk
    uint4  g_zInfo;       // x=zbp(块号), y=zPsm, z=ztst(0..3), w=zmask(0写/1禁写)
    uint4  g_scissor;     // x=x0, y=y0, z=x1, w=y1
    uint4  g_texInfo;     // x=tbp0(字节), y=tex0.tbw, z=tex0.psm, w=tex0.tfx
    uint4  g_texSize;     // x=textureWidth, y=textureHeight, z=tex0.tw, w=tex0.th
    uint4  g_texClut;     // x=cbp, y=cpsm, z=cou, w=csa
    uint4  g_texClamp;    // x=wms|(wmt<<2), y=minu|(maxu<<16), z=minv|(maxv<<16), w=tex1.mmin
    uint4  g_alphaState;  // x=a|(b<<2)|(c<<4)|(d<<6), y=fix, z=ta0|(ta1<<8), w=tcc
    uint4  g_flags;       // x=FLAG_* 打包位, y=clutRow, z=CLUT_FLAG_*, w=0
    uint4  g_bbox;        // x=minX, y=minY, z=maxX, w=maxY
    uint4  g_mask[4];     // 16B 步长对齐掩码数组（禁止 uint[16]）
    float4 g_vPos[3];     // xy=屏幕坐标, z=q, w=fog
    float4 g_vCol[3];     // rgba (0..255)
    float4 g_vTex[3];     // xy=st, zw=uv
    uint4  g_vZBits[3];   // x=double lo32, y=double hi32, zw=0
};

RWStructuredBuffer<uint> g_vram    : register(u0);
Texture2D<uint>          g_clutTex : register(t0); // 512 x clutSlots R32_UINT 环形 CLUT
Texture2D                g_texTex  : register(t1); // 非索引纹理 SRV
Texture2D<uint>          g_idxTex  : register(t2); // 索引纹理 R8_UINT（C++ 经 GSMem 解 swizzle）
SamplerState             g_sampPoint  : register(s0);
SamplerState             g_sampLinear : register(s1);

struct VsInput
{
    float2 pos   : POSITION;
    float4 color : COLOR;
    float2 tex   : TEXCOORD0;
    float  q     : TEXCOORD1;
    uint2  uv    : TEXCOORD2;
    float  fog   : TEXCOORD3;
    float2 zDs   : TEXCOORD4;
};

struct GsvIn
{
    float4 position : SV_Position;
    float4 color    : COLOR;
    float2 tex      : TEXCOORD0;
    float  q        : TEXCOORD1;
    float2 uv       : TEXCOORD2;
    float  fog      : TEXCOORD3;
    float2 zDs      : TEXCOORD4;
};

float2 dsTwoSum(float a, float b)
{
    float s = a + b;
    float v = s - a;
    float e = (a - (s - v)) + (b - v);
    return float2(s, e);
}

float2 dsAdd(float2 a, float2 b)
{
    float2 s = dsTwoSum(a.x, b.x);
    float2 t = dsTwoSum(a.y, b.y);
    s.y += t.x;
    s = dsTwoSum(s.x, s.y);
    s.y += t.y;
    return dsTwoSum(s.x, s.y);
}

float2 dsSub(float2 a, float2 b)
{
    return dsAdd(a, float2(-b.x, -b.y));
}

float2 dsTwoProd(float a, float b)
{
    float p = a * b;
    float split = 4097.0f;
    float ca = split * a;
    float ah = ca - (ca - a);
    float al = a - ah;
    float cb = split * b;
    float bh = cb - (cb - b);
    float bl = b - bh;
    float err = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
    return float2(p, err);
}

float2 dsMul(float2 a, float2 b)
{
    float2 p = dsTwoProd(a.x, b.x);
    p.y += a.x * b.y + a.y * b.x;
    return dsTwoSum(p.x, p.y);
}

float2 dsFromDoubles(uint loBits, uint hiBits)
{
    int exp64 = int((hiBits >> 20u) & 0x7FFu) - 1023;
    if (exp64 < -120 || exp64 > 120) return float2(0.0f, 0.0f);
    float sgn = ((hiBits & 0x80000000u) != 0u) ? -1.0f : 1.0f;
    uint mantHi = (hiBits & 0x000FFFFFu) | 0x00100000u;
    uint top24 = (mantHi << 3u) | (loBits >> 29u);
    uint bot24 = (loBits >> 5u) & 0x00FFFFFFu;
    float hiVal = sgn * float(top24) * ldexp(1.0f, exp64 - 23);
    float loVal = sgn * float(bot24) * ldexp(1.0f, exp64 - 47);
    return dsAdd(float2(hiVal, 0.0f), float2(loVal, 0.0f));
}

uint ClampWrapAxis(int coord, uint dim, uint mode, uint minVal, uint maxVal)
{
    if (dim == 0u) return 0u;
    if (mode == 1u) return uint(clamp(coord, 0, int(dim) - 1));
    if (mode == 2u) return uint(clamp(coord, int(minVal), int(maxVal))) % dim;
    if (mode == 3u) return ((uint(coord) & minVal) | maxVal) % dim;
    return uint(coord) % dim;
}

uint2 ClampWrap(int2 coord, uint2 dim)
{
    uint wms = g_texClamp.x & 3u;
    uint wmt = (g_texClamp.x >> 2u) & 3u;
    uint minu = g_texClamp.y & 0xFFFFu;
    uint maxu = (g_texClamp.y >> 16u) & 0xFFFFu;
    uint minv = g_texClamp.z & 0xFFFFu;
    uint maxv = (g_texClamp.z >> 16u) & 0xFFFFu;
    return uint2(ClampWrapAxis(coord.x, dim.x, wms, minu, maxu),
                 ClampWrapAxis(coord.y, dim.y, wmt, minv, maxv));
}

bool IsPsm16(uint psm)
{
    return psm == PSM_CT16 || psm == PSM_CT16S || psm == PSM_Z16 || psm == PSM_Z16S;
}

uint4 PsmChannelMask(uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S) return uint4(0x1Fu, 0x1Fu, 0x1Fu, 0x1u);
    if (psm == PSM_CT24) return uint4(0xFFu, 0xFFu, 0xFFu, 0x0u);
    return uint4(0xFFu, 0xFFu, 0xFFu, 0xFFu);
}

uint PackPsmColor(uint4 rgba, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint r5 = (rgba.r >> 3u) & 0x1Fu;
        uint g5 = (rgba.g >> 3u) & 0x1Fu;
        uint b5 = (rgba.b >> 3u) & 0x1Fu;
        uint a1 = (rgba.a >= 0x80u) ? 1u : 0u;
        return r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
    }
    return (rgba.r & 0xFFu) | ((rgba.g & 0xFFu) << 8u) |
           ((rgba.b & 0xFFu) << 16u) | ((rgba.a & 0xFFu) << 24u);
}

uint4 UnpackPsmColor(uint raw, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint a = ((raw >> 15u) & 1u) != 0u ? ((g_alphaState.z >> 8u) & 0xFFu) : (g_alphaState.z & 0xFFu);
        return uint4((raw & 0x1Fu) << 3u, ((raw >> 5u) & 0x1Fu) << 3u, ((raw >> 10u) & 0x1Fu) << 3u, a);
    }
    uint a = (psm == PSM_CT24) ? (g_alphaState.z & 0xFFu) : ((raw >> 24u) & 0xFFu);
    return uint4(raw & 0xFFu, (raw >> 8u) & 0xFFu, (raw >> 16u) & 0xFFu, a);
}

uint AddrLinearBytes(uint baseBlocks, uint bw64, uint x, uint y, uint bpp)
{
    uint stride = max(bw64, 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

void WriteVram16Atomic(uint byteAddr, uint val16)
{
    uint wordIdx = byteAddr >> 2u;
    uint shift = (byteAddr & 2u) * 8u;
    uint clearMask = ~(0xFFFFu << shift);
    uint prevVal = 0u;
    InterlockedAnd(g_vram[wordIdx], clearMask, prevVal);
    InterlockedOr(g_vram[wordIdx], (val16 & 0xFFFFu) << shift, prevVal);
}
```

=== FILE: src/lib/gs/dx11/shaders/gs_uav_ps.hlsl ===
```hlsl
// Target: ps_5_0, Entry: psMain（纯 UAV 写回 Pass 无 RTV 绑定，SM5.0 入口返回 void）

#include "gs_uav_common.hlsl"

bool IsIndexedTexPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T8 || psm == PSM_T8H || psm == PSM_T4HL || psm == PSM_T4HH;
}

bool IsT4FamilyPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T4HL || psm == PSM_T4HH;
}

uint4 FetchIndexedTexel(uint2 tc)
{
    uint psm = g_texInfo.z;
    uint cpsm = g_texClut.y;
    uint csa = g_texClut.w;
    bool isCsm2 = (g_flags.z & CLUT_FLAG_CSM2) != 0u;
    bool useIdxTex = (g_flags.z & CLUT_FLAG_USE_IDXTEX) != 0u;

    // 从 t2(R8_UINT) 精确读取 C++ GSMem 解码后的索引，无浮点舍入误差
    uint rawIdx = useIdxTex
                      ? g_idxTex.Load(int3(int(tc.x), int(tc.y), 0))
                      : uint(clamp(g_texTex.Load(int3(int(tc.x), int(tc.y), 0)).r * 255.0f + 0.5f, 0.0f, 255.0f));

    bool isT4 = IsT4FamilyPsm(psm);
    bool isClut16 = (cpsm == PSM_CT16 || cpsm == PSM_CT16S);
    uint idx = isT4 ? (rawIdx & 0xFu) : (rawIdx & 0xFFu);

    if (!isCsm2)
    {
        // CSM1：16-bit CLUT 为 512 项（csa 为 5-bit 0..31），32-bit CLUT 为 256 项
        if (isClut16)
        {
            idx = (idx + ((csa & 0x1Fu) * 16u)) & 0x1FFu;
        }
        else if (isT4)
        {
            idx = (idx + ((csa & 0xFu) * 16u)) & 0xFFu;
        }
        else
        {
            idx = idx & 0xFFu;
        }
    }
    // CSM2：C++ 侧已按 cbw/cou/cov 提取到当前槽 [0..count-1]，直接用 idx 查表

    uint packed = g_clutTex.Load(int3(int(idx), int(g_flags.y), 0));
    uint4 col = uint4(packed & 0xFFu,
                      (packed >> 8u) & 0xFFu,
                      (packed >> 16u) & 0xFFu,
                      (packed >> 24u) & 0xFFu);

    // 按当前 TEXA(ta0/ta1/aem) 实时展开 16-bit / 24-bit CLUT Alpha
    if (isClut16)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (col.a != 0u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    else if (cpsm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (aem && rgbZero) ? 0u : ta0;
    }
    return col;
}

uint4 SampleTex(float uCoord, float vCoord)
{
    uint2 dim = max(g_texSize.xy, uint2(1u, 1u));
    uint psm = g_texInfo.z;
    bool useLinear = ((g_flags.x & FLAG_LINEAR) != 0u) && (g_texClamp.w < 2u);

    if (IsIndexedTexPsm(psm))
    {
        if (!useLinear)
        {
            uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
            return FetchIndexedTexel(tc);
        }
        // PS2 索引纹理双线性过滤必须在查表后的 RGBA 空间执行
        float fx = uCoord - 0.5f;
        float fy = vCoord - 0.5f;
        int x0 = int(floor(fx));
        int y0 = int(floor(fy));
        float ax = frac(fx);
        float ay = frac(fy);
        float4 c00 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0), dim)));
        float4 c10 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0), dim)));
        float4 c01 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0 + 1), dim)));
        float4 c11 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0 + 1), dim)));
        float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
        return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
    }

    uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
    float2 uvNorm = (float2(tc) + 0.5f) / float2(dim);
    float4 sampled = useLinear
                         ? g_texTex.SampleLevel(g_sampLinear, uvNorm, 0.0f)
                         : g_texTex.SampleLevel(g_sampPoint, uvNorm, 0.0f);
    uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
    if (psm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (aem && rgbZero) ? 0u : ta0;
    }
    else if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (outCol.a >= 0x80u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    return outCol;
}

void psMain(GsvIn pin)
{
    uint px = uint(pin.position.x);
    uint py = uint(pin.position.y);
    if (px < g_scissor.x || px > g_scissor.z || py < g_scissor.y || py > g_scissor.w) discard;

    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = g_vPos[0].xy;
    float2 v1 = g_vPos[1].xy;
    float2 v2 = g_vPos[2].xy;
    float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (area == 0.0f) discard;

    float w1 = ((v2.x - v0.x) * (p.y - v0.y) - (v2.y - v0.y) * (p.x - v0.x)) / (-area);
    float w2 = ((v1.x - v0.x) * (p.y - v0.y) - (v1.y - v0.y) * (p.x - v0.x)) / area;
    float w0 = 1.0f - w1 - w2;
    if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) discard;

    float2 z0 = dsFromDoubles(g_vZBits[0].x, g_vZBits[0].y);
    float2 z1 = dsFromDoubles(g_vZBits[1].x, g_vZBits[1].y);
    float2 z2 = dsFromDoubles(g_vZBits[2].x, g_vZBits[2].y);
    float2 zd = dsAdd(z0, dsAdd(dsMul(dsSub(z1, z0), float2(w1, 0.0f)),
                                dsMul(dsSub(z2, z0), float2(w2, 0.0f))));
    uint zv = uint(max(0.0f, (zd.x + zd.y) + 0.5f));

    uint zPsm = g_zInfo.y;
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    uint zAddr = AddrLinearBytes(g_zInfo.x, g_fbInfo.y, px, py, zBpp);
    uint zWord = g_vram[zAddr >> 2u];
    uint zOld = (zBpp == 2u) ? ((zWord >> ((zAddr & 2u) * 8u)) & 0xFFFFu)
                             : ((zPsm == PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    zv &= zMaskVal;

    uint ztst = g_zInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;

    float4 cVert = ((g_flags.x & FLAG_IIP) != 0u)
                       ? (g_vCol[0] * w0 + g_vCol[1] * w1 + g_vCol[2] * w2)
                       : g_vCol[2];
    uint4 src = uint4(clamp(cVert + 0.5f, 0.0f, 255.0f));

    if ((g_flags.x & FLAG_TME) != 0u)
    {
        float uC = 0.0f;
        float vC = 0.0f;
        if ((g_flags.x & FLAG_FST) != 0u)
        {
            float2 uv = g_vTex[0].zw * w0 + g_vTex[1].zw * w1 + g_vTex[2].zw * w2;
            uC = uv.x / 16.0f;
            vC = uv.y / 16.0f;
        }
        else
        {
            float2 st = g_vTex[0].xy * w0 + g_vTex[1].xy * w1 + g_vTex[2].xy * w2;
            float qVal = max(g_vPos[0].z * w0 + g_vPos[1].z * w1 + g_vPos[2].z * w2, 1e-6f);
            uC = (st.x / qVal) * float(g_texSize.x);
            vC = (st.y / qVal) * float(g_texSize.y);
        }
        uint4 texel = SampleTex(uC, vC);
        bool tcc = (g_alphaState.w != 0u);
        if (g_texInfo.w == 0u)
        {
            src.rgb = min((src.rgb * texel.rgb) >> 7u, uint3(255u, 255u, 255u));
            if (tcc) src.a = min((src.a * texel.a) >> 7u, 255u);
        }
        else
        {
            src.rgb = texel.rgb;
            if (tcc) src.a = texel.a;
        }
    }

    uint fbPsm = g_fbInfo.z;
    uint fbBpp = IsPsm16(fbPsm) ? 2u : 4u;
    uint fbAddr = AddrLinearBytes(g_fbInfo.x, g_fbInfo.y, px, py, fbBpp);
    uint fbWord = g_vram[fbAddr >> 2u];
    uint rawDst = (fbBpp == 2u) ? ((fbWord >> ((fbAddr & 2u) * 8u)) & 0xFFFFu) : fbWord;
    uint4 dst = UnpackPsmColor(rawDst, fbPsm);

    uint4 outCol = src;
    if ((g_flags.x & FLAG_ABE) != 0u)
    {
        uint aSel = g_alphaState.x & 3u;
        uint bSel = (g_alphaState.x >> 2u) & 3u;
        uint cSel = (g_alphaState.x >> 4u) & 3u;
        uint dSel = (g_alphaState.x >> 6u) & 3u;
        int3 ca = (aSel == 0u) ? int3(src.rgb) : ((aSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cb = (bSel == 0u) ? int3(src.rgb) : ((bSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cd = (dSel == 0u) ? int3(src.rgb) : ((dSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int cf = (cSel == 0u) ? int(src.a) : int(g_alphaState.y);
        outCol.rgb = uint3(clamp(((ca - cb) * cf) / 128 + cd, 0, 255));
    }

    uint packed = PackPsmColor(outCol, fbPsm);
    if (fbBpp == 2u)
    {
        WriteVram16Atomic(fbAddr, packed);
    }
    else
    {
        g_vram[fbAddr >> 2u] = (fbPsm == PSM_CT24)
                                   ? ((fbWord & 0xFF000000u) | (packed & 0x00FFFFFFu))
                                   : packed;
    }

    if (g_zInfo.w == 0u)
    {
        if (zBpp == 2u) WriteVram16Atomic(zAddr, zv);
        else g_vram[zAddr >> 2u] = (zPsm == PSM_Z24) ? ((zWord & 0xFF000000u) | (zv & 0x00FFFFFFu)) : zv;
    }
}
```

---

### 5. 最小自检 Harness（完整文件）

=== FILE: tests/smoke/gs_dx11_clut_smoke.cpp ===
```cpp
// 独立自检：同一 4MiB VRAM 初态 + 同一组 batch（CT32 纯色、CT16、T8+CLUT、T4+CLUT），
// 分别喂给 GSCpuBackend 与 GSDx11Backend，逐像素比对并打印差异统计。
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/gs_types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{
constexpr uint32_t kVramSize = 4u * 1024u * 1024u;
constexpr uint32_t kFbFbp = 0u;
constexpr uint32_t kFbFbw = 1u; // 64px 宽
constexpr uint32_t kTestW = 64u;
constexpr uint32_t kTestH = 64u;

struct DiffStats
{
    uint32_t totalPx = 0;
    uint32_t diffPx = 0;
    uint32_t maxChannelDiff = 0;
    uint32_t firstX = 0;
    uint32_t firstY = 0;
    uint32_t firstCpu = 0;
    uint32_t firstDx11 = 0;
};

GSPrimitiveBatch MakeBaseTri(uint8_t fbPsm, float x0, float y0, float x1, float y1, float x2, float y2)
{
    GSPrimitiveBatch b{};
    b.vertexCount = 3u;
    b.state.prim.type = GS_PRIM_TRIANGLE;
    b.state.prim.iip = false;
    b.state.prim.tme = false;
    b.state.prim.abe = false;
    b.state.prim.fst = true;

    auto &gs = b.state.context;
    gs.frame.fbp = kFbFbp;
    gs.frame.fbw = kFbFbw;
    gs.frame.psm = fbPsm;
    gs.frame.fbmsk = 0u;
    gs.zbuf.zbp = 32u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;    // 仓库口径：ZMSK=1 且 ZTST==1(Always) 才放行
    gs.test = (1ull << 17u); // ZTST=1 (Always), ATE=0, DATE=0
    gs.scissor = {0u, static_cast<uint16_t>(kTestW - 1u), 0u, static_cast<uint16_t>(kTestH - 1u)};
    gs.xyoffset = {0u, 0u};
    b.state.colclamp = 1ull;

    b.vertices[0] = {x0, y0, 0.0, 0x80, 0x80, 0x80, 0x80, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    b.vertices[1] = {x1, y1, 0.0, 0x80, 0x80, 0x80, 0x80, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    b.vertices[2] = {x2, y2, 0.0, 0x80, 0x80, 0x80, 0x80, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    return b;
}

DiffStats CompareFb(GSRasterBackend &cpu, GSRasterBackend &dx11, uint8_t fbPsm)
{
    cpu.Flush();
    cpu.Sync(GSSyncReason::Finish);
    dx11.Flush();
    dx11.Sync(GSSyncReason::Finish);

    DiffStats s{};
    for (uint32_t y = 0u; y < kTestH; ++y)
    {
        for (uint32_t x = 0u; x < kTestW; ++x)
        {
            ++s.totalPx;
            const uint32_t c = cpu.ReadVram(fbPsm, kFbFbp, kFbFbw, x, y);
            const uint32_t d = dx11.ReadVram(fbPsm, kFbFbp, kFbFbw, x, y);
            if (c != d)
            {
                if (s.diffPx == 0u)
                {
                    s.firstX = x;
                    s.firstY = y;
                    s.firstCpu = c;
                    s.firstDx11 = d;
                }
                ++s.diffPx;
                for (uint32_t ch = 0u; ch < 4u; ++ch)
                {
                    const int vc = static_cast<int>((c >> (ch * 8u)) & 0xFFu);
                    const int vd = static_cast<int>((d >> (ch * 8u)) & 0xFFu);
                    s.maxChannelDiff = std::max<uint32_t>(s.maxChannelDiff, static_cast<uint32_t>(std::abs(vc - vd)));
                }
            }
        }
    }
    return s;
}

bool RunCase(const char *name, uint8_t fbPsm,
             GSRasterBackend &cpu, GSRasterBackend &dx11,
             const GSPrimitiveBatch &batch,
             const GSTex0Reg *clutTex0 = nullptr,
             const GSTexClutReg *clutReg = nullptr)
{
    GSContext clearCtx{};
    clearCtx.frame = {kFbFbp, kFbFbw, fbPsm, 0u};
    clearCtx.scissor = {0u, static_cast<uint16_t>(kTestW - 1u), 0u, static_cast<uint16_t>(kTestH - 1u)};
    cpu.ClearFramebuffer(clearCtx, 0x00102030u);
    dx11.ClearFramebuffer(clearCtx, 0x00102030u);

    if (clutTex0 != nullptr && clutReg != nullptr)
    {
        cpu.LoadClut(*clutTex0, *clutReg);
        dx11.LoadClut(*clutTex0, *clutReg);
    }
    cpu.Submit(batch);
    dx11.Submit(batch);

    const DiffStats st = CompareFb(cpu, dx11, fbPsm);
    std::printf("[smoke:%s] total=%u diff=%u maxChDiff=%u", name, st.totalPx, st.diffPx, st.maxChannelDiff);
    if (st.diffPx != 0u)
    {
        std::printf(" first=(%u,%u) cpu=0x%08X dx11=0x%08X", st.firstX, st.firstY, st.firstCpu, st.firstDx11);
    }
    std::printf("\n");
    return st.diffPx == 0u;
}
} // namespace

int main()
{
    std::vector<uint8_t> vramCpu(kVramSize, 0u);
    std::vector<uint8_t> vramDx11(kVramSize, 0u);

    GSCpuBackend cpu;
    GSDx11Config cfg{};
    cfg.backend = GSDx11BackendChoice::Dx11;
    cfg.enableTextureSampling = true;
    cfg.enableClutSample = true;
    cfg.enableCsm2Clut = false;
    cfg.sameStateBatching = true;
    GSDx11Backend dx11(cfg);

    cpu.Initialize(vramCpu.data(), kVramSize);
    dx11.Initialize(vramDx11.data(), kVramSize);

    // 预填充 T8 纹理（tbp0=256 块，16x16）与 CT32 CLUT（cbp=512 块，256 项 CSM1）
    const uint32_t t8Base = 256u;
    const uint32_t t8ClutBase = 512u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t idx = (y * 16u + x) & 0xFFu;
            cpu.WriteVram(GS_PSM_T8, t8Base, 1u, x, y, idx);
            dx11.WriteVram(GS_PSM_T8, t8Base, 1u, x, y, idx);

            const uint32_t swiz = (idx & 0xE7u) | ((idx & 0x08u) << 1u) | ((idx & 0x10u) >> 1u);
            const uint32_t rgba = 0x80000000u | (idx << 16u) | (((255u - idx) & 0xFFu) << 8u) | ((idx * 3u) & 0xFFu);
            cpu.WriteVram(GS_PSM_CT32, t8ClutBase, 1u, swiz & 0xFu, swiz >> 4u, rgba);
            dx11.WriteVram(GS_PSM_CT32, t8ClutBase, 1u, swiz & 0xFu, swiz >> 4u, rgba);
        }
    }

    // 预填充 T4 纹理（tbp0=640 块，16x16）与 CT16 CLUT（cbp=768 块，csa=17 验证 >256 项槽位）
    const uint32_t t4Base = 640u;
    const uint32_t t4ClutBase = 768u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t idx = (x + y) & 0xFu;
            cpu.WriteVram(GS_PSM_T4, t4Base, 1u, x, y, idx);
            dx11.WriteVram(GS_PSM_T4, t4Base, 1u, x, y, idx);
        }
    }
    for (uint32_t i = 0u; i < 16u; ++i)
    {
        // i==0 置全黑且 A=0，配合 aem=1 验证透明展开；其余置可辨识 RGB5551
        const uint32_t c16 = (i == 0u) ? 0x0000u
                                       : (0x8000u | ((i * 2u) & 0x1Fu) | (((31u - i) & 0x1Fu) << 5u) | ((i & 0x1Fu) << 10u));
        cpu.WriteVram(GS_PSM_CT16, t4ClutBase, 1u, i & 7u, i >> 3u, c16);
        dx11.WriteVram(GS_PSM_CT16, t4ClutBase, 1u, i & 7u, i >> 3u, c16);
    }

    bool allPass = true;

    // 用例 1：CT32 纯色基准
    {
        GSPrimitiveBatch b = MakeBaseTri(GS_PSM_CT32, 4.0f, 4.0f, 60.0f, 4.0f, 4.0f, 60.0f);
        b.vertices[2].r = 0x44; b.vertices[2].g = 0x88; b.vertices[2].b = 0xCC; b.vertices[2].a = 0x80;
        allPass &= RunCase("CT32_SOLID", GS_PSM_CT32, cpu, dx11, b);
    }

    // 用例 2：CT16 目标
    {
        GSPrimitiveBatch b = MakeBaseTri(GS_PSM_CT16, 4.0f, 4.0f, 60.0f, 4.0f, 4.0f, 60.0f);
        b.vertices[2].r = 0xF8; b.vertices[2].g = 0x40; b.vertices[2].b = 0x20; b.vertices[2].a = 0x80;
        allPass &= RunCase("CT16_SOLID", GS_PSM_CT16, cpu, dx11, b);
    }

    // 用例 3：T8 + CT32 CLUT（CSM1）
    {
        GSPrimitiveBatch b = MakeBaseTri(GS_PSM_CT32, 4.0f, 4.0f, 52.0f, 4.0f, 4.0f, 52.0f);
        b.state.prim.tme = true;
        b.state.textureWidth = 16u;
        b.state.textureHeight = 16u;
        b.vertices[0].u = 0u;   b.vertices[0].v = 0u;
        b.vertices[1].u = 256u; b.vertices[1].v = 0u;
        b.vertices[2].u = 0u;   b.vertices[2].v = 256u;
        GSTex0Reg &t0 = b.state.context.tex0;
        t0.tbp0 = t8Base; t0.tbw = 1u; t0.psm = GS_PSM_T8; t0.tw = 4u; t0.th = 4u;
        t0.tcc = 1u; t0.tfx = 1u;
        t0.cbp = t8ClutBase; t0.cpsm = GS_PSM_CT32; t0.csm = 0u; t0.csa = 0u; t0.cld = 1u;
        GSTexClutReg tc{1u, 0u, 0u};
        b.state.texclut = tc;
        allPass &= RunCase("T8_CLUT_CT32", GS_PSM_CT32, cpu, dx11, b, &t0, &tc);
    }

    // 用例 4：T4 + CT16 CLUT（CSM1 + csa=17 + TEXA aem=1）
    {
        GSPrimitiveBatch b = MakeBaseTri(GS_PSM_CT32, 4.0f, 4.0f, 52.0f, 4.0f, 4.0f, 52.0f);
        b.state.prim.tme = true;
        b.state.textureWidth = 16u;
        b.state.textureHeight = 16u;
        b.state.texa = {0x40u, true, 0x80u};
        b.vertices[0].u = 0u;   b.vertices[0].v = 0u;
        b.vertices[1].u = 256u; b.vertices[1].v = 0u;
        b.vertices[2].u = 0u;   b.vertices[2].v = 256u;
        GSTex0Reg &t0 = b.state.context.tex0;
        t0.tbp0 = t4Base; t0.tbw = 1u; t0.psm = GS_PSM_T4; t0.tw = 4u; t0.th = 4u;
        t0.tcc = 1u; t0.tfx = 1u;
        t0.cbp = t4ClutBase; t0.cpsm = GS_PSM_CT16; t0.csm = 0u; t0.csa = 17u; t0.cld = 1u;
        GSTexClutReg tc{1u, 0u, 0u};
        b.state.texclut = tc;
        allPass &= RunCase("T4_CLUT_CT16_CSA17", GS_PSM_CT32, cpu, dx11, b, &t0, &tc);
    }

    return allPass ? EXIT_SUCCESS : EXIT_FAILURE;
}
```

---

### 6. 验证方式、前置条件与未验证风险

- **验证步骤与通过门槛**
  1. 在 `ps2xRuntime/CMakeLists.txt` 的 `PS2X_ENABLE_DX11` 源文件列表中加入 `src/lib/gs/dx11/gs_dx11_clut_state.cpp`，编译 `PS2X_ENABLE_DX11=ON` 与 `OFF` 两个配置确认零告警。
  2. 不设 `PS2X_DX11_CLUT_SAMPLE` 跑一次基线回归，确认 `enableClutSample=0` 时所有索引纹理仍回退 CPU，行为与原仓库一致。
  3. 设 `PS2X_GS_BACKEND=dx11 PS2X_DX11_CLUT_SAMPLE=1 PS2X_DX11_STATS=1` 运行 `gs_dx11_clut_smoke`。
  4. **前置条件**：纹理采样开关已开（`enableTextureSampling=true`）、`vram_->PushGpu()/PullGpu()` 同步正常，且 **`gs_uav_common.hlsl` 中 `AddrLinearBytes` 须已完成与 `GSMem` 对齐的 swizzle 写回**（若仍为线性占位，用例 1 `CT32_SOLID` 会最先报差异，可直接把 VRAM 写回问题与 CLUT 采样问题隔离）。
  5. **通过门槛**：4 个用例均满足 `diffPx == 0 && maxChannelDiff == 0`，且统计日志中 `T8/T4` 进入 `accepted` 而非 `reject[TEXTURE_ENABLED]`。

- **未验证风险**
  1. **16-bit CLUT（`CT16/CT16S`）与 `TEXA`**：HLSL 实时按 `ta0/ta1/aem` 展开，需在实机核对 `GSCpuBackend` 对 `CT16S` 的 1-bit Alpha 展开与 `aem=1` 判定条件是否完全一致。
  2. **CSM2（`tex0.csm == 1`）**：默认由 `PS2X_DX11_CLUT_CSM2=0` 拦截回退 CPU；开启后需实测当 `cou*16 + i >= cbw*64` 跨行时，仓库 `GSMem` 与 `GSCpuBackend` 的换行/截断口径是否一致。
  3. **T4 半字节对齐**：`ReadIndexedTexel` 中假设 `GSMem::TargetPixelOffset(GS_PSM_T4)` 返回字节偏移、由 `x & 1` 区分低/高 4 位；落地时需对照 `ps2_gs_memory.cpp` 确认返回单位，若头文件已提供 `GSMem::ReadT4`，直接替换为 `GSMem::ReadT4`。
  4. **FMV / 过场高频调色板切换**：若单帧内 `LoadClut` 超过 `clutSlots`（默认 64）次，环形槽回绕依赖 D3D11 驱动对 `UpdateSubresource` 做隐式栅栏/重命名；在 Haswell HD 4400 驱动 `20.19.15.4531` 上若偶发闪烁，可通过 `PS2X_GS_DX11_CLUT_SLOTS=256` 扩槽或在槽环回绕点插一次 `FlushPending()` 规避。
WebChannel 会话已建立并关闭 (SID=9lA2gT...JBuA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_399d0cc15672fa19 requestId=r_39023101cf3d2d05 responseId=rc_c1ea6713e11d16a2
生成遥测: 出 20.0K tok · 解码 157.0 t/s (峰值 264) · 端到端 136.0 t/s · 首字 12.4s · 总 147.2s

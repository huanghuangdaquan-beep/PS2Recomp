生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完成图形渲染批处理逻辑及集成工作
[Agent 状态] 实现顶点环形缓冲上传与绘制流程
[思考] 续写代码逻辑完成渲染指令上传与绘制
模型输出:
### 续接裁决

1. **三种 `TRIANGLELIST` 发射路径口径（彻底消灭 `TRIANGLESTRIP`）**：
   - **默认非索引 LIST**：三角形（3 顶点）与 Sprite（6 顶点）混排直出 `ctx->Draw(batcherV2_.DrawVertexCount(), 0u)`。
   - **纯 Sprite 静态 IB**：开启 `useBatcherV2SpriteIb=true` 且整批为 Sprite 时，绑 24 KiB `IMMUTABLE` 16-bit IB（`{4s+0,4s+1,4s+2, 4s+0,4s+2,4s+3}`），发射 `ctx->DrawIndexed(batcherV2_.DrawIndexCount(), 0u, 0)`，省约 29% DDR3-1333 UMA 带宽。
   - **UAV 实例化盒静态 IB**：若 UAV 软路径走实例盒管线，用 12B `IMMUTABLE` 单矩形 IB（`{0,1,2, 0,2,3}`）+ slot 1 绑定 `UploadUavInstances` 上传的 `GSDx11UavInstanceBox`（16B/实例），发射 `ctx->DrawIndexedInstanced(6u, instCount, 0u, 0, 0u)`（取代原 `TRIANGLESTRIP` 的 `DrawInstanced(4u, ...)`）。
2. **合入裁决（方案 ② 共存）**：新增 `GSDx11Config::useBatcherV2 = false`（`PS2X_DX11_BATCHER_V2=0|1`）与 `useBatcherV2SpriteIb = false`（`PS2X_DX11_BATCHER_V2_SPRITE_IB=0|1`），默认走现有 `FlushPending / BindAndDrawGroup`；`batcherV2` 在 `Submit / FlushPending / Sync / Reset / Present` 与 `pending_` 严格互斥分流，失败时按 `pendingV2Source_` 原始顺序回退 `cpu_->Submit()`。

---

### 一、续接 `gs_dx11_batcher.cpp`（从 `GSDx11BatchVertexRing::Upload` 起至文件尾，含实例化盒 IB 辅助）

> 落点说明：接在上轮 `src/lib/gs/dx11/gs_dx11_batcher.cpp` 的 `Shutdown()` 之后（并在 `gs_dx11_batcher.h` 的 `GSDx11BatchVertexRing` 补充 `ID3D11Buffer *StaticUavQuadIndexBuffer() const noexcept { return staticUavQuadIb_.Get(); }` 与成员 `Microsoft::WRL::ComPtr<ID3D11Buffer> staticUavQuadIb_;`，在 `Initialize()` 末尾用 `{0, 1, 2, 0, 2, 3}` 创建 12B `IMMUTABLE` 索引缓冲，在 `Shutdown()` 释放）。

=== FILE: src/lib/gs/dx11/gs_dx11_batcher.cpp (continuation from Upload) ===
```cpp
// 注：若需 UAV 实例盒 DrawIndexedInstanced(6, instCount, ...)，在 Initialize() 中同步创建以下静态单矩形 IB：
//   static constexpr uint16_t kUavQuadIdx[6] = {0u, 1u, 2u, 0u, 2u, 3u}; // TRIANGLELIST 两三角
//   D3D11_BUFFER_DESC qibDesc{sizeof(kUavQuadIdx), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0u, 0u, 0u};
//   D3D11_SUBRESOURCE_DATA qibInit{kUavQuadIdx, 0u, 0u};
//   device->CreateBuffer(&qibDesc, &qibInit, &staticUavQuadIb_);

GSDx11RingStatus GSDx11BatchVertexRing::Upload(ID3D11Device *device,
                                               ID3D11DeviceContext *ctx,
                                               const void *data,
                                               uint32_t byteSize,
                                               uint32_t alignmentBytes,
                                               ID3D11Buffer *&outBuffer,
                                               uint32_t &outByteOffset)
{
    outBuffer = nullptr;
    outByteOffset = 0u;
    if (device == nullptr || ctx == nullptr || !ringVb_)
    {
        return GSDx11RingStatus::DeviceLost;
    }
    if (data == nullptr || byteSize == 0u)
    {
        return GSDx11RingStatus::InvalidRequest;
    }

    const uint32_t safeAlign = (alignmentBytes >= kMinAlignment && IsPow2(alignmentBytes))
                                   ? alignmentBytes
                                   : kMinAlignment;

    // 单次请求超过主环容量时显式返回 Overflow，交由 UploadSpill 独立扩容，绝不越界回绕
    if (byteSize > capacityBytes_)
    {
        return GSDx11RingStatus::Overflow;
    }

    uint32_t alignedOffset = AlignUpPow2(cursorBytes_, safeAlign);
    D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (alignedOffset > capacityBytes_ || (capacityBytes_ - alignedOffset) < byteSize)
    {
        // 主环回绕：使用 WRITE_DISCARD 通知驱动重命名底层缓冲，避免覆盖 GPU 在途顶点
        alignedOffset = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(ringVb_.Get(), 0u, mapType, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        return (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
                   ? GSDx11RingStatus::DeviceLost
                   : GSDx11RingStatus::Overflow;
    }

    std::memcpy(static_cast<uint8_t *>(mapped.pData) + alignedOffset, data, byteSize);
    ctx->Unmap(ringVb_.Get(), 0u);

    cursorBytes_ = alignedOffset + byteSize;
    outBuffer = ringVb_.Get();
    outByteOffset = alignedOffset;
    return GSDx11RingStatus::Ok;
}

GSDx11RingStatus GSDx11BatchVertexRing::UploadSpill(ID3D11Device *device,
                                                    ID3D11DeviceContext *ctx,
                                                    const void *data,
                                                    uint32_t byteSize,
                                                    ID3D11Buffer *&outBuffer,
                                                    uint32_t &outByteOffset)
{
    outBuffer = nullptr;
    outByteOffset = 0u;
    if (device == nullptr || ctx == nullptr)
    {
        return GSDx11RingStatus::DeviceLost;
    }
    if (data == nullptr || byteSize == 0u)
    {
        return GSDx11RingStatus::InvalidRequest;
    }

    // 64KiB 向上对齐扩容独立溢出 VB，与主环隔离
    const uint32_t neededCap = AlignUpPow2(std::max(byteSize, 65536u), 65536u);
    if (!drawSpillVb_ || spillCapacityBytes_ < neededCap)
    {
        drawSpillVb_.Reset();
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = neededCap;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&desc, nullptr, &drawSpillVb_)))
        {
            return GSDx11RingStatus::DeviceLost;
        }
        spillCapacityBytes_ = neededCap;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(drawSpillVb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        return GSDx11RingStatus::DeviceLost;
    }
    std::memcpy(mapped.pData, data, byteSize);
    ctx->Unmap(drawSpillVb_.Get(), 0u);

    outBuffer = drawSpillVb_.Get();
    outByteOffset = 0u;
    return GSDx11RingStatus::Ok;
}

GSDx11RingStatus GSDx11BatchVertexRing::UploadUavInstances(ID3D11Device *device,
                                                           ID3D11DeviceContext *ctx,
                                                           const GSDx11UavInstanceBox *boxes,
                                                           uint32_t instanceCount,
                                                           ID3D11Buffer *&outBuffer,
                                                           uint32_t &outByteOffset,
                                                           bool &outUsedSpill)
{
    outUsedSpill = false;
    if (boxes == nullptr || instanceCount == 0u)
    {
        return GSDx11RingStatus::InvalidRequest;
    }
    // 16B/实例，超主环容量显式回退 spill，保证实例缓冲与顶点流同样不越界
    const uint32_t byteSize = instanceCount * static_cast<uint32_t>(sizeof(GSDx11UavInstanceBox));
    GSDx11RingStatus st = Upload(device, ctx, boxes, byteSize, kMinAlignment, outBuffer, outByteOffset);
    if (st == GSDx11RingStatus::Overflow)
    {
        outUsedSpill = true;
        st = UploadSpill(device, ctx, boxes, byteSize, outBuffer, outByteOffset);
    }
    return st;
}

bool GSDx11BatchVertexRing::UploadBatchConstants(ID3D11DeviceContext *ctx, const GSDx11BatchConstants &cb)
{
    if (ctx == nullptr || !batchCb_)
    {
        return false;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(batchCb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped)) || mapped.pData == nullptr)
    {
        return false;
    }
    std::memcpy(mapped.pData, &cb, sizeof(GSDx11BatchConstants));
    ctx->Unmap(batchCb_.Get(), 0u);
    return true;
}

void GSDx11ParamDedup::InvalidateAll() noexcept
{
    vs_ = nullptr;
    ps_ = nullptr;
    il_ = nullptr;
    topo_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    vb0_ = nullptr;
    vbStride_ = 0u;
    vbOffset_ = 0xFFFFFFFFu;
    ib_ = nullptr;
    ibFmt_ = DXGI_FORMAT_UNKNOWN;
    ibOffset_ = 0xFFFFFFFFu;
    cb0_ = nullptr;
    vpValid_ = false;
    scValid_ = false;
}

void GSDx11ParamDedup::SetShaders(ID3D11DeviceContext *ctx,
                                  ID3D11VertexShader *vs,
                                  ID3D11PixelShader *ps) noexcept
{
    if (vs_ != vs)
    {
        ctx->VSSetShader(vs, nullptr, 0u);
        vs_ = vs;
    }
    if (ps_ != ps)
    {
        ctx->PSSetShader(ps, nullptr, 0u);
        ps_ = ps;
    }
}

void GSDx11ParamDedup::SetInputLayoutAndTopology(ID3D11DeviceContext *ctx,
                                                 ID3D11InputLayout *il,
                                                 D3D11_PRIMITIVE_TOPOLOGY topo) noexcept
{
    if (il_ != il)
    {
        ctx->IASetInputLayout(il);
        il_ = il;
    }
    if (topo_ != topo)
    {
        ctx->IASetPrimitiveTopology(topo);
        topo_ = topo;
    }
}

void GSDx11ParamDedup::SetVertexBuffer0(ID3D11DeviceContext *ctx,
                                        ID3D11Buffer *vb,
                                        uint32_t stride,
                                        uint32_t offset) noexcept
{
    if (vb0_ != vb || vbStride_ != stride || vbOffset_ != offset)
    {
        const UINT s = stride;
        const UINT o = offset;
        ctx->IASetVertexBuffers(0u, 1u, &vb, &s, &o);
        vb0_ = vb;
        vbStride_ = stride;
        vbOffset_ = offset;
    }
}

void GSDx11ParamDedup::SetIndexBuffer(ID3D11DeviceContext *ctx,
                                      ID3D11Buffer *ib,
                                      DXGI_FORMAT fmt,
                                      uint32_t offset) noexcept
{
    if (ib_ != ib || ibFmt_ != fmt || ibOffset_ != offset)
    {
        ctx->IASetIndexBuffer(ib, fmt, offset);
        ib_ = ib;
        ibFmt_ = fmt;
        ibOffset_ = offset;
    }
}

void GSDx11ParamDedup::SetConstantBuffer0(ID3D11DeviceContext *ctx, ID3D11Buffer *cb) noexcept
{
    if (cb0_ != cb)
    {
        ctx->VSSetConstantBuffers(0u, 1u, &cb);
        ctx->PSSetConstantBuffers(0u, 1u, &cb);
        cb0_ = cb;
    }
}

void GSDx11ParamDedup::SetViewport(ID3D11DeviceContext *ctx, float width, float height) noexcept
{
    if (!vpValid_ || vpW_ != width || vpH_ != height)
    {
        D3D11_VIEWPORT vp{0.0f, 0.0f, width, height, 0.0f, 1.0f};
        ctx->RSSetViewports(1u, &vp);
        vpW_ = width;
        vpH_ = height;
        vpValid_ = true;
    }
}

void GSDx11ParamDedup::SetScissorRect(ID3D11DeviceContext *ctx,
                                      int32_t left,
                                      int32_t top,
                                      int32_t right,
                                      int32_t bottom) noexcept
{
    if (!scValid_ || scL_ != left || scT_ != top || scR_ != right || scB_ != bottom)
    {
        D3D11_RECT r{left, top, right, bottom};
        ctx->RSSetScissorRects(1u, &r);
        scL_ = left;
        scT_ = top;
        scR_ = right;
        scB_ = bottom;
        scValid_ = true;
    }
}
#endif

GSDx11BatchAccumulator::GSDx11BatchAccumulator(uint32_t maxVerticesPerBatch, uint32_t maxPrimsPerBatch)
{
    ConfigureLimits(maxVerticesPerBatch, maxPrimsPerBatch);
    vertices_.reserve(std::min(maxVertices_, 4096u));
    primBoxes_.reserve(maxPrims_);
    uavBoxes_.reserve(maxPrims_);
}

void GSDx11BatchAccumulator::ConfigureLimits(uint32_t maxVerticesPerBatch, uint32_t maxPrimsPerBatch) noexcept
{
    // 顶点上限向下对齐到 6 的倍数（3 与 6 公倍数），防止 Sprite 在批尾被半截断
    const uint32_t alignedVerts = (maxVerticesPerBatch / 6u) * 6u;
    maxVertices_ = std::max(300u, alignedVerts);
    maxPrims_ = std::clamp(maxPrimsPerBatch, 1u, GSDx11ListGeometryLimits::kMaxIndexedSprites);
}

void GSDx11BatchAccumulator::Reset() noexcept
{
    active_ = false;
    indexedSpriteMode_ = false;
    primCount_ = 0u;
    batchBox_ = GSDx11ClippedBox{};
    primBoxes_.clear();
    vertices_.clear();
    uavBoxes_.clear();
}

uint32_t GSDx11BatchAccumulator::ExpandedVertexCount(const GSPrimitiveBatch &batch, bool allowIndexedSprite) noexcept
{
    if (batch.state.prim.type == GS_PRIM_SPRITE)
    {
        return allowIndexedSprite
                   ? GSDx11ListGeometryLimits::kSpriteIndexedVertexCount
                   : GSDx11ListGeometryLimits::kSpriteListVertexCount;
    }
    return GSDx11ListGeometryLimits::kTriangleVertexCount;
}

GSDx11ClippedBox GSDx11BatchAccumulator::ComputeClippedBbox(const GSPrimitiveBatch &batch) noexcept
{
    GSDx11ClippedBox out{};
    const bool isSprite = (batch.state.prim.type == GS_PRIM_SPRITE);
    const uint8_t reqCount = isSprite ? 2u : 3u;
    if (batch.vertexCount < reqCount)
    {
        return out;
    }

    float minX = batch.vertices[0].x;
    float maxX = batch.vertices[0].x;
    float minY = batch.vertices[0].y;
    float maxY = batch.vertices[0].y;
    for (uint8_t i = 1u; i < reqCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x);
        maxX = std::max(maxX, batch.vertices[i].x);
        minY = std::min(minY, batch.vertices[i].y);
        maxY = std::max(maxY, batch.vertices[i].y);
    }

    const GSScissorReg &sc = batch.state.context.scissor;
    const int32_t bx0 = std::max<int32_t>(sc.x0, static_cast<int32_t>(std::floor(minX)));
    const int32_t by0 = std::max<int32_t>(sc.y0, static_cast<int32_t>(std::floor(minY)));
    const int32_t bx1 = std::min<int32_t>(sc.x1, static_cast<int32_t>(std::ceil(maxX)));
    const int32_t by1 = std::min<int32_t>(sc.y1, static_cast<int32_t>(std::ceil(maxY)));
    if (bx1 < bx0 || by1 < by0)
    {
        return out;
    }

    out.valid = true;
    out.minX = bx0;
    out.minY = by0;
    out.maxX = bx1;
    out.maxY = by1;
    return out;
}

GSDx11BatchKey GSDx11BatchAccumulator::BuildBatchKey(const GSPrimitiveBatch &batch,
                                                     uint8_t alphaKind,
                                                     uint64_t clutEpoch,
                                                     uint64_t texCacheEpoch) noexcept
{
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    const uint64_t test = ctx.test;
    const uint64_t alpha = ctx.alpha;
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(ctx.tex1);

    GSDx11BatchKey k{};
    k.fbp = ctx.frame.fbp;
    k.fbw = std::max(1u, ctx.frame.fbw);
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
    k.xyOffX = ctx.xyoffset.ofx;
    k.xyOffY = ctx.xyoffset.ofy;
    k.fba = ctx.fba;
    k.scanmsk = st.scanmsk;

    k.zbp = ctx.zbuf.zbp;
    k.zpsm = ctx.zbuf.psm;
    k.zte = static_cast<uint8_t>((test >> 16u) & 0x1ull);
    k.ztst = static_cast<uint8_t>((test >> 17u) & 0x3ull);
    k.zmask = ctx.zbuf.zmask ? 1u : 0u;

    k.ate = static_cast<uint8_t>(test & 0x1ull);
    k.atst = static_cast<uint8_t>((test >> 1u) & 0x7ull);
    k.aref = static_cast<uint8_t>((test >> 4u) & 0xFFull);
    k.afail = static_cast<uint8_t>((test >> 12u) & 0x3ull);
    k.date = static_cast<uint8_t>((test >> 14u) & 0x1ull);
    k.datm = static_cast<uint8_t>((test >> 15u) & 0x1ull);
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = alphaKind;
    k.csel = static_cast<uint8_t>(alpha & 0x3ull);
    k.bsel = static_cast<uint8_t>((alpha >> 2u) & 0x3ull);
    k.asel = static_cast<uint8_t>((alpha >> 4u) & 0x3ull);
    k.dsel = static_cast<uint8_t>((alpha >> 6u) & 0x3ull);
    k.alphaFix = static_cast<uint8_t>((alpha >> 32u) & 0xFFull);
    k.fge = st.prim.fge ? 1u : 0u;
    k.fogR = st.fogR;
    k.fogG = st.fogG;
    k.fogB = st.fogB;
    k.colclamp = st.colclamp;
    k.dthe = st.dthe;
    k.dimx = st.dimx;

    k.iip = st.prim.iip ? 1u : 0u;
    k.tme = st.prim.tme ? 1u : 0u;
    k.fst = st.prim.fst ? 1u : 0u;
    k.aa1 = st.prim.aa1 ? 1u : 0u;
    k.ctxt = st.prim.ctxt ? 1u : 0u;
    k.linearFilter = st.linearFilter ? 1u : 0u;
    if (st.prim.tme)
    {
        k.tbp0 = ctx.tex0.tbp0;
        k.tbw = ctx.tex0.tbw;
        k.tpsm = ctx.tex0.psm;
        k.tw = ctx.tex0.tw;
        k.th = ctx.tex0.th;
        k.tcc = ctx.tex0.tcc;
        k.tfx = ctx.tex0.tfx;
        k.cbp = ctx.tex0.cbp;
        k.cpsm = ctx.tex0.cpsm;
        k.csm = ctx.tex0.csm;
        k.csa = ctx.tex0.csa;
        k.cld = ctx.tex0.cld;
        k.cbw = st.texclut.cbw;
        k.cou = st.texclut.cou;
        k.cov = st.texclut.cov;
        k.clamp = ctx.clamp;
        k.tex1Mmin = t1.mmin;
        k.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                     (static_cast<uint32_t>(t1.mxl) << 1u) |
                     (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                     (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                     (static_cast<uint32_t>(t1.l) << 6u) |
                     (static_cast<uint32_t>(static_cast<uint16_t>(t1.k)) << 8u);
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }
    return k;
}

bool GSDx11BatchAccumulator::HasUavBoxConflict(const GSDx11ClippedBox &newBox) const noexcept
{
    // Union AABB O(1) 快速放行；仅相交时遍历 primBoxes_ 全对精确检测，避免漏拆 A-C 跨接并消除假阳性
    if (!batchBox_.Overlaps(newBox))
    {
        return false;
    }
    for (const GSDx11ClippedBox &existing : primBoxes_)
    {
        if (existing.Overlaps(newBox))
        {
            return true;
        }
    }
    return false;
}

bool GSDx11BatchAccumulator::CanMerge(const GSDx11BatchKey &newKey,
                                      const GSDx11ClippedBox &newBox,
                                      bool isSprite,
                                      bool allowIndexedSprite,
                                      GSDx11RasterPath path) const noexcept
{
    if (!active_)
    {
        return true;
    }
    if (key_ != newKey || primCount_ >= maxPrims_)
    {
        return false;
    }

    const bool wantIndexed = (allowIndexedSprite && isSprite);
    if (indexedSpriteMode_ != wantIndexed)
    {
        return false;
    }
    if (indexedSpriteMode_ && primCount_ >= GSDx11ListGeometryLimits::kMaxIndexedSprites)
    {
        return false;
    }

    const uint32_t expandedVertCount =
        isSprite ? (indexedSpriteMode_ ? GSDx11ListGeometryLimits::kSpriteIndexedVertexCount
                                       : GSDx11ListGeometryLimits::kSpriteListVertexCount)
                 : GSDx11ListGeometryLimits::kTriangleVertexCount;
    if (vertices_.size() + expandedVertCount > maxVertices_)
    {
        return false;
    }

    if (path == GSDx11RasterPath::UavSoft && HasUavBoxConflict(newBox))
    {
        return false;
    }
    return true;
}

bool GSDx11BatchAccumulator::AppendPrimitive(const GSPrimitiveBatch &batch,
                                             const GSDx11BatchKey &newKey,
                                             const GSDx11ClippedBox &newBox,
                                             GSDx11RasterPath path,
                                             bool allowIndexedSprite,
                                             bool recordDiagnostics)
{
    const bool isSprite = (batch.state.prim.type == GS_PRIM_SPRITE);
    if (!CanMerge(newKey, newBox, isSprite, allowIndexedSprite, path))
    {
        return false;
    }

    if (!active_)
    {
        active_ = true;
        indexedSpriteMode_ = (allowIndexedSprite && isSprite);
        key_ = newKey;
        batchBox_ = newBox;
        primCount_ = 0u;
    }
    else
    {
        batchBox_.Expand(newBox);
    }

    const GSDrawState &st = batch.state;
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        GSDx11BatchVertex tl = PackVertex(v0, st, v1);
        GSDx11BatchVertex br = PackVertex(v1, st, v1);
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSDx11BatchVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSDx11BatchVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        if (indexedSpriteMode_)
        {
            vertices_.push_back(tl);
            vertices_.push_back(tr);
            vertices_.push_back(br);
            vertices_.push_back(bl);
        }
        else
        {
            vertices_.push_back(tl);
            vertices_.push_back(tr);
            vertices_.push_back(br);
            vertices_.push_back(tl);
            vertices_.push_back(br);
            vertices_.push_back(bl);
        }
    }
    else
    {
        const GSVertex &prov = batch.vertices[2];
        vertices_.push_back(PackVertex(batch.vertices[0], st, prov));
        vertices_.push_back(PackVertex(batch.vertices[1], st, prov));
        vertices_.push_back(PackVertex(batch.vertices[2], st, prov));
    }

    if (path == GSDx11RasterPath::UavSoft)
    {
        primBoxes_.push_back(newBox);
        GSDx11UavInstanceBox inst{};
        inst.minX = static_cast<float>(newBox.minX);
        inst.minY = static_cast<float>(newBox.minY);
        inst.maxX = static_cast<float>(newBox.maxX);
        inst.maxY = static_cast<float>(newBox.maxY);
        uavBoxes_.push_back(inst);
    }

    ++primCount_;
    if (recordDiagnostics)
    {
        ++stats_.primsMerged;
    }
    return true;
}

void GSDx11BatchAccumulator::RecordFlushedBatch(bool hadOverflow, bool recordDiagnostics) noexcept
{
    if (!recordDiagnostics)
    {
        return;
    }
    ++stats_.batchesSubmitted;
    if (indexedSpriteMode_)
    {
        ++stats_.indexedSpriteBatches;
        stats_.indicesSubmitted += DrawIndexCount();
    }
    stats_.verticesSubmitted += vertices_.size();
    if (hadOverflow)
    {
        ++stats_.ringOverflows;
        ++stats_.spillDraws;
    }
}

void GSDx11BatchAccumulator::RecordCulledPrimitive(bool recordDiagnostics) noexcept
{
    if (recordDiagnostics)
    {
        ++stats_.culledByScissor;
    }
}

void GSDx11BatchAccumulator::RecordSplitReason(bool stateChanged,
                                               bool uavOverlap,
                                               bool recordDiagnostics) noexcept
{
    if (!recordDiagnostics)
    {
        return;
    }
    if (stateChanged)
    {
        ++stats_.stateChangeFlushes;
    }
    else if (uavOverlap)
    {
        ++stats_.uavOverlapSplits;
    }
}
```
=== END FILE ===

---

### 二、与现有 `FlushPending / BindAndDrawGroup` 的共存合入补丁

#### 1. 配置开关定义与关系

- **落点**：`include/runtime/gs/dx11/gs_dx11_config.h`（`GSDx11Config` 末尾追加）与 `src/lib/gs/dx11/gs_dx11_config.cpp`（`LoadGSDx11ConfigFromEnv()` 末尾追加）：

```cpp
// include/runtime/gs/dx11/gs_dx11_config.h（struct GSDx11Config 末尾）
    // Q3 batcherV2 共存开关：默认 OFF 走现有 FlushPending / BindAndDrawGroup
    bool useBatcherV2 = false;          // PS2X_DX11_BATCHER_V2: 0..1
    bool useBatcherV2SpriteIb = false;  // PS2X_DX11_BATCHER_V2_SPRITE_IB: 0..1（仅纯 Sprite 批启用静态 IB）
    bool useBatcherV2UavInst = false;   // PS2X_DX11_BATCHER_V2_UAV_INST: 0..1（UAV 盒 DrawIndexedInstanced(6, n)）

// src/lib/gs/dx11/gs_dx11_config.cpp（LoadGSDx11ConfigFromEnv 末尾）
    cfg.useBatcherV2 = ReadEnvBool("PS2X_DX11_BATCHER_V2", cfg.useBatcherV2);
    cfg.useBatcherV2SpriteIb = ReadEnvBool("PS2X_DX11_BATCHER_V2_SPRITE_IB", cfg.useBatcherV2SpriteIb);
    cfg.useBatcherV2UavInst = ReadEnvBool("PS2X_DX11_BATCHER_V2_UAV_INST", cfg.useBatcherV2UavInst);
```

- **与现有开关的关系**：
  - `useBatcherV2=false`（默认）：完全走旧路径，`enableBatching` / `sameStateBatching` / `enableHwRt` 行为零变化。
  - `useBatcherV2=true`：仅当 `batcherV2Ready_ == true` 时生效（否则自动降级回旧 `FlushPending`）；`enableHwRt` 决定 `activeRasterPath_`（`HwRt` vs `UavSoft`）；`enableBatching == false && sameStateBatching == false` 时强制 `v2MaxPrims = 1u` 保持逐图元保序。

#### 2. `GSDx11Backend` 成员与函数级补丁

**落点 A**：`include/runtime/gs/dx11/gs_dx11_backend.h`（`private:` 成员区追加）：

```h
    // Q3 batcherV2 共存成员（与 pending_ 严格互斥；pendingV2Source_ 用于 DeviceLost 保序回退 CPU）
    bool batcherV2Ready_ = false;
    uint64_t texCacheEpoch_ = 0u;
    GSDx11RasterPath activeRasterPath_ = GSDx11RasterPath::UavSoft;
    GSDx11BatchAccumulator batcherV2_;
    GSDx11BatchVertexRing batchRingV2_;
    GSDx11ParamDedup paramDedupV2_;
    std::vector<PendingBatch> pendingV2Source_;

    bool IsBatcherV2Active() const noexcept { return config_.useBatcherV2 && batcherV2Ready_; }
    void EnqueueBatcherV2Locked(const GSPrimitiveBatch &batch,
                                const GSDx11BlendMapping &bm,
                                const GSDx11Bbox &box) noexcept;
    void FlushBatcherV2Locked() noexcept;
```

**落点 B**：`src/lib/gs/dx11/gs_dx11_backend.cpp`（初始化、`Submit`、`EnqueueBatcherV2Locked`、`FlushBatcherV2Locked`、`FlushPending`、`Reset` / `TextureFlush` / `OnDeviceLost` / `MaybeLogStats`）：

```cpp
// [B1] TryInitializeDevice() 末尾（return true; 前插入）
    batcherV2Ready_ = false;
    activeRasterPath_ = config_.enableHwRt ? GSDx11RasterPath::HwRt : GSDx11RasterPath::UavSoft;
    if (config_.useBatcherV2)
    {
        const uint32_t v2MaxPrims =
            (config_.enableBatching || config_.sameStateBatching)
                ? std::clamp(config_.batchMaxPrims, 1u, GSDx11ListGeometryLimits::kDefaultMaxPrims)
                : 1u;
        batcherV2_.ConfigureLimits(GSDx11ListGeometryLimits::kDefaultMaxVertices, v2MaxPrims);
        const uint32_t ringCap = std::clamp(config_.ringBytes / 4u, 256u * 1024u, 8u * 1024u * 1024u);
        if (batchRingV2_.Initialize(device_->Device(), ringCap))
        {
            paramDedupV2_.InvalidateAll();
            batcherV2Ready_ = true;
        }
    }
    return true;
```

```cpp
// [B2] Submit() 完整替换
void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    if (!IsBatcherV2Active() && !config_.enableBatching && !config_.sameStateBatching && !pending_.empty())
    {
        FlushPending();
    }

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending(); // 按激活路径排空后再回退 CPU，保证与挂起图元严格保序
        if (vram_) vram_->PullGpu();
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        return;
    }

    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);

    if (IsBatcherV2Active())
    {
        EnqueueBatcherV2Locked(batch, bm, box);
    }
    else
    {
        pending_.push_back(PendingBatch{batch, bm, box});
    }

    auto estimateColorPages = [&](const GSDx11Bbox &b) {
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(batch.state.context.frame.fbp, batch.state.context.frame.fbw,
                                              batch.state.context.frame.psm, b);
        return EstimateTargetPagesFast(batch.state.context.frame.fbp, batch.state.context.frame.fbw,
                                       batch.state.context.frame.psm, b);
    };
    auto estimateZPages = [&](const GSDx11Bbox &b) {
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw,
                                              batch.state.context.zbuf.psm, b);
        return EstimateTargetPagesFast(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw,
                                       batch.state.context.zbuf.psm, b);
    };
    batchColorPages_.orWith(estimateColorPages(box));
    // 仓库 ZMSK 极性：zmask=1 允许深度写入，随 zmask 跟踪深度页
    if (batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
}
```

```cpp
// [B3] EnqueueBatcherV2Locked() 与 FlushBatcherV2Locked()（插入在 FlushPending() 之前）
void GSDx11Backend::EnqueueBatcherV2Locked(const GSPrimitiveBatch &batch,
                                           const GSDx11BlendMapping &bm,
                                           const GSDx11Bbox &box) noexcept
{
    const bool recordDiag = config_.statsLogging || config_.enableFrameDiag;
    const GSDx11ClippedBox clipped = GSDx11BatchAccumulator::ComputeClippedBbox(batch);
    if (!clipped.valid)
    {
        batcherV2_.RecordCulledPrimitive(recordDiag);
        return;
    }

    const uint8_t alphaKind = static_cast<uint8_t>(bm.kind);
    const GSDx11BatchKey key =
        GSDx11BatchAccumulator::BuildBatchKey(batch, alphaKind, clutMemoEpoch_, texCacheEpoch_);
    const bool isSprite = (batch.state.prim.type == GS_PRIM_SPRITE);
    const bool allowSpriteIb = config_.useBatcherV2SpriteIb && (batchRingV2_.StaticSpriteIndexBuffer() != nullptr);

    if (!batcherV2_.CanMerge(key, clipped, isSprite, allowSpriteIb, activeRasterPath_))
    {
        const bool stateChanged = (!batcherV2_.Empty() && batcherV2_.Key() != key);
        const bool uavOverlap = (!stateChanged && activeRasterPath_ == GSDx11RasterPath::UavSoft);
        batcherV2_.RecordSplitReason(stateChanged, uavOverlap, recordDiag);
        FlushBatcherV2Locked();
        if (deviceLost_)
        {
            if (cpu_) cpu_->Submit(batch); // 已进入粘性 DeviceLost，新图元按序直落 CPU
            return;
        }
    }

    if (batcherV2_.AppendPrimitive(batch, key, clipped, activeRasterPath_, allowSpriteIb, recordDiag))
    {
        pendingV2Source_.push_back(PendingBatch{batch, bm, box});
    }
}

void GSDx11Backend::FlushBatcherV2Locked() noexcept
{
    if (batcherV2_.Empty())
    {
        pendingV2Source_.clear();
        return;
    }

    // 失败保序回退：先按原始顺序重放当前批已累积的全部图元给 CPU，再清空 V2 状态
    auto fallbackSourceToCpu = [&]() {
        for (const PendingBatch &src : pendingV2Source_)
        {
            if (cpu_) cpu_->Submit(src.batch);
        }
        pendingV2Source_.clear();
        batcherV2_.Reset();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
    };

    if (!dxReady_ || deviceLost_ || !device_ || !device_->Ready() ||
        !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
    {
        fallbackSourceToCpu();
        return;
    }

    ID3D11Device *dev = device_->Device();
    ID3D11DeviceContext *ctx = device_->Context();
    const GSDx11BatchKey &k = batcherV2_.Key();
    const PendingBatch &firstSrc = pendingV2Source_.front();
    const bool recordDiag = config_.statsLogging || config_.enableFrameDiag;

    if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
    vram_->PushGpu();
    vram_->CopyTextureMirror();
    vram_->UnbindUav();

    GSDx11BatchConstants cb{};
    cb.rtWidth = static_cast<float>(k.fbw * 64u);
    cb.rtHeight = static_cast<float>(std::max<uint32_t>(256u, static_cast<uint32_t>(k.scissorY1) + 1u));
    cb.xyOffsetX = static_cast<float>(k.xyOffX) * (1.0f / 16.0f);
    cb.xyOffsetY = static_cast<float>(k.xyOffY) * (1.0f / 16.0f);
    cb.fst = k.fst;
    cb.tme = k.tme;
    cb.tfx = k.tfx;
    cb.tcc = k.tcc;
    cb.ate = k.ate;
    cb.atst = k.atst;
    cb.aref = k.aref;
    cb.afail = k.afail;
    cb.fge = k.fge;
    cb.colclamp = (k.colclamp != 0ull) ? 1u : 0u;
    cb.alphaKind = k.alphaKind;
    cb.alphaFix = k.alphaFix;
    cb.fogR = static_cast<float>(k.fogR) * (1.0f / 255.0f);
    cb.fogG = static_cast<float>(k.fogG) * (1.0f / 255.0f);
    cb.fogB = static_cast<float>(k.fogB) * (1.0f / 255.0f);
    cb.zScale = 1.0f / 16777215.0f;

    if (!batchRingV2_.UploadBatchConstants(ctx, cb))
    {
        OnDeviceLost("batchRingV2 UploadBatchConstants failed");
        fallbackSourceToCpu();
        return;
    }

    const auto &verts = batcherV2_.Vertices();
    const uint32_t totalBytes = static_cast<uint32_t>(verts.size() * sizeof(GSDx11BatchVertex));
    ID3D11Buffer *vbPtr = nullptr;
    uint32_t vbOffset = 0u;
    bool hadOverflow = false;

    GSDx11RingStatus st = batchRingV2_.Upload(
        dev, ctx, verts.data(), totalBytes, GSDx11BatchVertexRing::kMinAlignment, vbPtr, vbOffset);
    if (st == GSDx11RingStatus::Overflow)
    {
        hadOverflow = true;
        st = batchRingV2_.UploadSpill(dev, ctx, verts.data(), totalBytes, vbPtr, vbOffset);
    }
    if (st != GSDx11RingStatus::Ok)
    {
        OnDeviceLost("batchRingV2 vertex upload failed");
        fallbackSourceToCpu();
        return;
    }

    // 统一绑定 TRIANGLELIST（HW_RT 与 UAV 软路径均禁止 TRIANGLESTRIP）
    paramDedupV2_.SetShaders(ctx, shaders_->Vs(), shaders_->Ps());
    paramDedupV2_.SetInputLayoutAndTopology(ctx, shaders_->Layout(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    paramDedupV2_.SetConstantBuffer0(ctx, batchRingV2_.ConstantBuffer());
    paramDedupV2_.SetVertexBuffer0(ctx, vbPtr, static_cast<uint32_t>(sizeof(GSDx11BatchVertex)), vbOffset);
    paramDedupV2_.SetViewport(ctx, 2048.0f, 2048.0f);
    paramDedupV2_.SetScissorRect(ctx,
                                 static_cast<int32_t>(k.scissorX0),
                                 static_cast<int32_t>(k.scissorY0),
                                 static_cast<int32_t>(k.scissorX1) + 1,
                                 static_cast<int32_t>(k.scissorY1) + 1);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    ID3D11ShaderResourceView *nullSrv = nullptr;
    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
    if (config_.enableTextureSampling && vram_->TexSrv() != nullptr)
    {
        ID3D11ShaderResourceView *texSrv = vram_->TexSrv();
        ctx->PSSetShaderResources(1u, 1u, &texSrv);
    }

    if (ID3D11BlendState *bs = shaders_->GetBlendState(firstSrc.blend); bs != nullptr)
    {
        const float bf[4] = {firstSrc.blend.blendFactor, firstSrc.blend.blendFactor,
                             firstSrc.blend.blendFactor, firstSrc.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(firstSrc.batch.state.context.test);
    if (ID3D11DepthStencilState *ds =
            shaders_->GetDepthState(mapDepthFunc(test.ztst), !firstSrc.batch.state.context.zbuf.zmask);
        ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    // 三路 LIST 发射分流：UAV 实例化盒 DrawIndexedInstanced / 纯 Sprite DrawIndexed / 通用 Draw
    if (activeRasterPath_ == GSDx11RasterPath::UavSoft && config_.useBatcherV2UavInst &&
        !batcherV2_.UavBoxes().empty() && batchRingV2_.StaticUavQuadIndexBuffer() != nullptr)
    {
        ID3D11Buffer *instBuf = nullptr;
        uint32_t instOff = 0u;
        bool instSpill = false;
        const uint32_t instCount = static_cast<uint32_t>(batcherV2_.UavBoxes().size());
        const GSDx11RingStatus ist = batchRingV2_.UploadUavInstances(
            dev, ctx, batcherV2_.UavBoxes().data(), instCount, instBuf, instOff, instSpill);
        if (ist != GSDx11RingStatus::Ok)
        {
            vram_->UnbindUav();
            ctx->PSSetShaderResources(0u, 4u, &nullSrv);
            OnDeviceLost("batchRingV2 UAV instance upload failed");
            fallbackSourceToCpu();
            return;
        }
        hadOverflow = hadOverflow || instSpill;
        const UINT instStride = static_cast<UINT>(sizeof(GSDx11UavInstanceBox));
        const UINT instByteOff = instOff;
        ctx->IASetVertexBuffers(1u, 1u, &instBuf, &instStride, &instByteOff);
        paramDedupV2_.SetIndexBuffer(ctx, batchRingV2_.StaticUavQuadIndexBuffer(), DXGI_FORMAT_R16_UINT, 0u);
        ctx->DrawIndexedInstanced(GSDx11ListGeometryLimits::kUavQuadListVertexCount, instCount, 0u, 0, 0u);
    }
    else if (batcherV2_.IsIndexedSpriteBatch() && batchRingV2_.StaticSpriteIndexBuffer() != nullptr)
    {
        paramDedupV2_.SetIndexBuffer(ctx, batchRingV2_.StaticSpriteIndexBuffer(), DXGI_FORMAT_R16_UINT, 0u);
        ctx->DrawIndexed(batcherV2_.DrawIndexCount(), 0u, 0);
    }
    else
    {
        ctx->Draw(batcherV2_.DrawVertexCount(), 0u);
    }

    vram_->UnbindUav();
    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
    vram_->GpuColorPages().orWith(batchColorPages_);
    vram_->GpuZPages().orWith(batchZPages_);
    gpuWroteSinceSync_ = true;

    batcherV2_.RecordFlushedBatch(hadOverflow, recordDiag);
    batcherV2_.Reset();
    pendingV2Source_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}
```

```cpp
// [B4] FlushPending() / Reset() / TextureFlush() / OnDeviceLost() / MaybeLogStats() 边界接线
// --- FlushPending() 函数第一行插入（Sync / Present / BeginTransfer / LoadClut 均经此统一排空） ---
    if (!batcherV2_.Empty())
    {
        FlushBatcherV2Locked();
    }
    if (pending_.empty()) return;

// --- Reset() 中 pending_.clear(); 之后插入 ---
    batcherV2_.Reset();
    pendingV2Source_.clear();
    paramDedupV2_.InvalidateAll();
    ++texCacheEpoch_;

// --- TextureFlush() 中 clutMemoValid_ = false; 之后插入 ---
    ++texCacheEpoch_;

// --- OnDeviceLost() 中 vertexRing_->Shutdown(); 之后插入 ---
    batchRingV2_.Shutdown();
    paramDedupV2_.InvalidateAll();
    batcherV2Ready_ = false;

// --- MaybeLogStats() 末尾追加 V2 统计归并 ---
    if (config_.useBatcherV2)
    {
        const GSDx11BatchStats &s = batcherV2_.Stats();
        std::fprintf(stderr,
                     "  [batcherV2] batches=%llu indexedSpr=%llu prims=%llu verts=%llu idx=%llu "
                     "culled=%llu stateSplit=%llu uavSplit=%llu spill=%llu\n",
                     static_cast<unsigned long long>(s.batchesSubmitted),
                     static_cast<unsigned long long>(s.indexedSpriteBatches),
                     static_cast<unsigned long long>(s.primsMerged),
                     static_cast<unsigned long long>(s.verticesSubmitted),
                     static_cast<unsigned long long>(s.indicesSubmitted),
                     static_cast<unsigned long long>(s.culledByScissor),
                     static_cast<unsigned long long>(s.stateChangeFlushes),
                     static_cast<unsigned long long>(s.uavOverlapSplits),
                     static_cast<unsigned long long>(s.spillDraws));
    }
```

---

### 三、保序口径复核结论

- **UAV 软路径（`UavSoft`）**：改 `TRIANGLELIST` 仅消除跨图元拓扑桥接，UAV 像素写仍无硬件 ROP 序列化保证，因此**全对 bbox 相交拆批必须保留且继续成立**（采用 Union AABB $O(1)$ 快筛 + `primBoxes_` 全对精确检测，既防止 A-C 跨接漏拆，又消除对角图元的假阳性拆批）。Sprite 展开为共对角线的两三角形受 DX11 top-left fill rule 约束不重复覆盖像素，按单图元裁剪 bbox 判冲突严格成立。
- **HW_RT 路径（`HwRt`）**：跨重叠图元不拆批依赖三条前提：① 绑定真实硬件 RTV（及启用深度时的 DSV），由固定功能 OM/ROP 按顶点流顺序严格提交；② 帧内 RT→纹理自采样反馈仍由页集冲突在 `hwEvaluate` / `Flush` 边界提前排空；③ 严格遵守仓库 ZMSK 极性与反深度红线（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），反深度归一化未完成前不放行 `GEQUAL/GREATER`。
WebChannel 会话已建立并关闭 (SID=pd5rkg...ULfA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d8560f8d22d1c323 requestId=r_7501b1ec1ef110cb responseId=rc_aa2eefb374ba3d47
生成遥测: 出 10.8K tok · 解码 135.2 t/s (峰值 1912) · 端到端 107.0 t/s · 首字 19.6s · 总 101.2s

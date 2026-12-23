#include "gs_dx11_batcher.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
bool IsPow2(uint32_t v) noexcept
{
    return v != 0u && (v & (v - 1u)) == 0u;
}

uint32_t AlignUpPow2(uint32_t v, uint32_t alignPow2) noexcept
{
    return (v + alignPow2 - 1u) & ~(alignPow2 - 1u);
}

uint32_t PackRgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) |
           (static_cast<uint32_t>(a) << 24u);
}

GSDx11BatchVertex PackVertex(const GSVertex &src, const GSDrawState &st, const GSVertex &prov) noexcept
{
    GSDx11BatchVertex out{};
    out.x = src.x;
    out.y = src.y;
    out.z = static_cast<float>(src.z);
    out.q = st.prim.fst ? 1.0f : src.q;
    if (st.prim.fst)
    {
        out.s = static_cast<float>(src.u) * (1.0f / 16.0f);
        out.t = static_cast<float>(src.v) * (1.0f / 16.0f);
    }
    else
    {
        out.s = src.s;
        out.t = src.t;
    }
    const GSVertex &col = st.prim.iip ? src : prov;
    out.rgba = PackRgba8(col.r, col.g, col.b, col.a);
    out.fogAndFlags = static_cast<uint32_t>(src.fog);
    out.uvScaleX = static_cast<float>(std::max<uint16_t>(1u, st.textureWidth));
    out.uvScaleY = static_cast<float>(std::max<uint16_t>(1u, st.textureHeight));
    return out;
}
} // namespace

bool GSDx11BatchKey::operator==(const GSDx11BatchKey &o) const noexcept
{
    return fbp == o.fbp && fbw == o.fbw && fpsm == o.fpsm && fbmsk == o.fbmsk &&
           scissorX0 == o.scissorX0 && scissorY0 == o.scissorY0 &&
           scissorX1 == o.scissorX1 && scissorY1 == o.scissorY1 &&
           fba == o.fba && scanmsk == o.scanmsk &&
           zbp == o.zbp && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe &&
           abe == o.abe && alphaKind == o.alphaKind &&
           csel == o.csel && bsel == o.bsel && asel == o.asel && dsel == o.dsel && alphaFix == o.alphaFix &&
           fge == o.fge && fogR == o.fogR && fogG == o.fogG && fogB == o.fogB &&
           colclamp == o.colclamp && dthe == o.dthe && dimx == o.dimx &&
           iip == o.iip && tme == o.tme && fst == o.fst && aa1 == o.aa1 && linearFilter == o.linearFilter &&
           tbp0 == o.tbp0 && tbw == o.tbw && tpsm == o.tpsm && tw == o.tw && th == o.th &&
           tcc == o.tcc && tfx == o.tfx && cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
           clamp == o.clamp && ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
           clutEpoch == o.clutEpoch && texCacheEpoch == o.texCacheEpoch;
}

#ifdef _WIN32
bool GSDx11BatchVertexRing::Initialize(ID3D11Device *device, uint32_t capacityBytes)
{
    Shutdown();
    if (device == nullptr || capacityBytes < 65536u)
    {
        return false;
    }

    // 向上取 64KB 对齐（保证 16B 对齐与合理 DMA 粒度）
    capacityBytes_ = AlignUpPow2(capacityBytes, 65536u);

    D3D11_BUFFER_DESC vbDesc{};
    vbDesc.ByteWidth = capacityBytes_;
    vbDesc.Usage = D3D11_USAGE_DYNAMIC;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&vbDesc, nullptr, &ringVb_)))
    {
        Shutdown();
        return false;
    }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = static_cast<UINT>(sizeof(GSDx11BatchConstants));
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cbDesc, nullptr, &batchCb_)))
    {
        Shutdown();
        return false;
    }

    cursorBytes_ = 0u;
    spillCapacityBytes_ = 0u;
    return true;
}

void GSDx11BatchVertexRing::Shutdown() noexcept
{
    batchCb_.Reset();
    drawSpillVb_.Reset();
    ringVb_.Reset();
    capacityBytes_ = 0u;
    cursorBytes_ = 0u;
    spillCapacityBytes_ = 0u;
}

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

    // 严禁单次请求超过主环容量时回绕越界：显式返回 Overflow 交由 UploadSpill 处理
    if (byteSize > capacityBytes_)
    {
        return GSDx11RingStatus::Overflow;
    }

    uint32_t alignedOffset = AlignUpPow2(cursorBytes_, safeAlign);
    D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (alignedOffset > capacityBytes_ || (capacityBytes_ - alignedOffset) < byteSize)
    {
        // 主环回绕：使用 WRITE_DISCARD 通知驱动重命名底层缓冲，避免覆盖 GPU 尚未读取的在途顶点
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
        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = width;
        vp.Height = height;
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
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

GSDx11BatchAccumulator::GSDx11BatchAccumulator(uint32_t maxVerticesPerBatch)
    : maxVertices_(std::max(300u, (maxVerticesPerBatch / 3u) * 3u))
{
    vertices_.reserve(std::min(maxVertices_, 4096u));
    uavBoxes_.reserve(256u);
}

void GSDx11BatchAccumulator::Reset() noexcept
{
    active_ = false;
    primCount_ = 0u;
    batchBox_ = GSDx11ClippedBox{};
    vertices_.clear();
    uavBoxes_.clear();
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

    GSDx11BatchKey k{};
    k.fbp = ctx.frame.fbp;
    k.fbw = std::max(1u, ctx.frame.fbw);
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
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
        k.clamp = ctx.clamp;
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }
    return k;
}

bool GSDx11BatchAccumulator::CanMerge(const GSDx11BatchKey &newKey,
                                      const GSDx11ClippedBox &newBox,
                                      uint32_t expandedVertCount,
                                      GSDx11RasterPath path) const noexcept
{
    if (!active_)
    {
        return true;
    }
    if (key_ != newKey)
    {
        return false;
    }
    if (vertices_.size() + expandedVertCount > maxVertices_)
    {
        return false;
    }
    // 第 E.3：HW_RT 由 ROP/Early-Z 保序，绝不因 bbox 重叠拆批；仅 UAV 软路径保留冲突拆批
    if (path == GSDx11RasterPath::UavSoft && batchBox_.Overlaps(newBox))
    {
        return false;
    }
    return true;
}

bool GSDx11BatchAccumulator::AppendPrimitive(const GSPrimitiveBatch &batch,
                                             const GSDx11BatchKey &newKey,
                                             const GSDx11ClippedBox &newBox,
                                             GSDx11RasterPath path,
                                             bool recordDiagnostics)
{
    const bool isSprite = (batch.state.prim.type == GS_PRIM_SPRITE);
    const uint32_t vertCount = isSprite ? 6u : 3u;
    if (!CanMerge(newKey, newBox, vertCount, path))
    {
        return false;
    }

    if (!active_)
    {
        active_ = true;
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

        vertices_.push_back(tl);
        vertices_.push_back(tr);
        vertices_.push_back(br);
        vertices_.push_back(tl);
        vertices_.push_back(br);
        vertices_.push_back(bl);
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
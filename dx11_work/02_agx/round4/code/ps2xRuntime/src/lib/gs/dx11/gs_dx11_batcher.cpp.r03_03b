#include "gs_dx11_batcher.h"

#include "runtime/gs/dx11/gs_dx11_regs.h"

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
           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
           fba == o.fba && scanmsk == o.scanmsk &&
           zbp == o.zbp && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe &&
           abe == o.abe && alphaKind == o.alphaKind &&
           csel == o.csel && bsel == o.bsel && asel == o.asel && dsel == o.dsel && alphaFix == o.alphaFix &&
           fge == o.fge && fogR == o.fogR && fogG == o.fogG && fogB == o.fogB &&
           colclamp == o.colclamp && dthe == o.dthe && dimx == o.dimx &&
           iip == o.iip && tme == o.tme && fst == o.fst && aa1 == o.aa1 && ctxt == o.ctxt &&
           linearFilter == o.linearFilter &&
           tbp0 == o.tbp0 && tbw == o.tbw && tpsm == o.tpsm && tw == o.tw && th == o.th &&
           tcc == o.tcc && tfx == o.tfx && cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
           cld == o.cld && cbw == o.cbw && cou == o.cou && cov == o.cov &&
           clamp == o.clamp && tex1Mmin == o.tex1Mmin && tex1Pack == o.tex1Pack &&
           ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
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

    // 预烘焙静态 Sprite 索引缓冲（TRIANGLELIST：每 Sprite 4 顶点映射 6 索引 {0,1,2, 0,2,3}）
    // 2048 * 6 * 2B = 24 KiB IMMUTABLE，每帧零 Map/拷贝，适合 HD4400 / DDR3-1333 UMA
    std::vector<uint16_t> spriteIndices;
    spriteIndices.resize(static_cast<size_t>(GSDx11ListGeometryLimits::kMaxIndexedSprites) *
                         GSDx11ListGeometryLimits::kSpriteIndexedIndexCount);
    for (uint32_t s = 0u; s < GSDx11ListGeometryLimits::kMaxIndexedSprites; ++s)
    {
        const uint16_t base = static_cast<uint16_t>(s * GSDx11ListGeometryLimits::kSpriteIndexedVertexCount);
        const size_t dst = static_cast<size_t>(s) * GSDx11ListGeometryLimits::kSpriteIndexedIndexCount;
        spriteIndices[dst + 0u] = static_cast<uint16_t>(base + 0u); // tl
        spriteIndices[dst + 1u] = static_cast<uint16_t>(base + 1u); // tr
        spriteIndices[dst + 2u] = static_cast<uint16_t>(base + 2u); // br
        spriteIndices[dst + 3u] = static_cast<uint16_t>(base + 0u); // tl
        spriteIndices[dst + 4u] = static_cast<uint16_t>(base + 2u); // br
        spriteIndices[dst + 5u] = static_cast<uint16_t>(base + 3u); // bl
    }

    D3D11_BUFFER_DESC ibDesc{};
    ibDesc.ByteWidth = static_cast<UINT>(spriteIndices.size() * sizeof(uint16_t));
    ibDesc.Usage = D3D11_USAGE_IMMUTABLE;
    ibDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA ibInit{};
    ibInit.pSysMem = spriteIndices.data();
    if (FAILED(device->CreateBuffer(&ibDesc, &ibInit, &staticSpriteIb_)))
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
    staticSpriteIb_.Reset();
    batchCb_.Reset();
    drawSpillVb_.Reset();
    ringVb_.Reset();
    capacityBytes_ = 0u;
    cursorBytes_ = 0u;
    spillCapacityBytes_ = 0u;
}

GSDx11RingStatus GSDx11BatchVertexRing::Upload(ID3D11Device *device,
WebChannel 会话已建立并关闭 (SID=kXz1bj...KLfQ)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_d8560f8d22d1c323 requestId=r_500cc37efaeafd1f responseId=rc_2c250e1ff2e89a8e
生成遥测: 出 10.2K tok · 解码 16.0 t/s (峰值 583) · 端到端 13.5 t/s · 首字 69.0s · 总 752.1s
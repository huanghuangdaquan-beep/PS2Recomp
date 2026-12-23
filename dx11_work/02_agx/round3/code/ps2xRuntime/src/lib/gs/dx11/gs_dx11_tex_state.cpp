#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "gs_dx11_tex_state.h"

#include <Windows.h>
#include <algorithm>
#include <cstring>

namespace ps2x::gs::dx11
{
namespace
{

inline uint32_t ClampU32(uint32_t v, uint32_t lo, uint32_t hi) noexcept
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline uint32_t PageDimsW(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
        return 64u;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return 64u;
    case GS_PSM_T8:
    case GS_PSM_T8H:
        return 128u;
    case GS_PSM_T4:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return 128u;
    default:
        return 64u;
    }
}

inline uint32_t PageDimsH(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
        return 32u;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return 64u;
    case GS_PSM_T8:
    case GS_PSM_T8H:
        return 64u;
    case GS_PSM_T4:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return 128u;
    default:
        return 32u;
    }
}

inline uint32_t UnpackRgba16ToRgba8(uint16_t raw, uint8_t ta0, uint8_t ta1, bool aem) noexcept
{
    const uint32_t r = ((raw & 0x001Fu) << 3u) | ((raw & 0x001Cu) >> 2u);
    const uint32_t g = (((raw >> 5u) & 0x001Fu) << 3u) | (((raw >> 5u) & 0x001Cu) >> 2u);
    const uint32_t b = (((raw >> 10u) & 0x001Fu) << 3u) | (((raw >> 10u) & 0x001Cu) >> 2u);
    const bool aBit = (raw & 0x8000u) != 0u;
    uint32_t a = aBit ? static_cast<uint32_t>(ta1) : static_cast<uint32_t>(ta0);
    if (!aBit && aem && (raw & 0x7FFFu) == 0u)
        a = 0u;
    return (r & 0xFFu) | ((g & 0xFFu) << 8u) | ((b & 0xFFu) << 16u) | ((a & 0xFFu) << 24u);
}

inline uint32_t ReadHostVramU32(const uint8_t *hostVram, uint32_t vramSize, uint32_t byteAddr) noexcept
{
    if (!hostVram || vramSize < 4u)
        return 0u;
    const uint32_t masked = byteAddr & (vramSize - 1u);
    if (masked + 4u > vramSize)
        return 0u;
    uint32_t val = 0u;
    std::memcpy(&val, hostVram + masked, sizeof(uint32_t));
    return val;
}

inline uint16_t ReadHostVramU16(const uint8_t *hostVram, uint32_t vramSize, uint32_t byteAddr) noexcept
{
    if (!hostVram || vramSize < 2u)
        return 0u;
    const uint32_t masked = byteAddr & (vramSize - 1u);
    if (masked + 2u > vramSize)
        return 0u;
    uint16_t val = 0u;
    std::memcpy(&val, hostVram + masked, sizeof(uint16_t));
    return val;
}

// PS2 CSM1 CLUT block offset for 256-entry (T8) / 16-entry (T4) tables inside 8x2 / 16x16 tiles.
inline uint32_t Csm1ClutEntryByteOffset32(uint32_t index) noexcept
{
    // CSM1 rearranges 8-entry groups: bits [4:3] swap 8..15 and 16..23 inside each 32-entry block.
    const uint32_t swizzled = (index & 0xE7u) | ((index & 0x08u) << 1u) | ((index & 0x10u) >> 1u);
    return swizzled * 4u;
}

inline uint32_t Csm1ClutEntryByteOffset16(uint32_t index) noexcept
{
    const uint32_t swizzled = (index & 0xE7u) | ((index & 0x08u) << 1u) | ((index & 0x10u) >> 1u);
    return swizzled * 2u;
}

} // namespace

bool IsDx11PalettedPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4;
}

bool IsDx11SupportedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_T8:
    case GS_PSM_T4:
        return true;
    default:
        // T8H, T4HL, T4HH, and Z* reinterpret paths conservatively fall back to CPU.
        return false;
    }
}

bool IsDx11SupportedClutPsm(uint8_t cpsm) noexcept
{
    return cpsm == GS_PSM_CT32 || cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
}

GSDx11PageMask ComputeDx11TexPages(const GSTex0Reg &tex0, uint16_t width, uint16_t height) noexcept
{
    GSDx11PageMask mask{};
    const uint32_t w = (width > 0u) ? static_cast<uint32_t>(width) : (1u << ClampU32(tex0.tw, 0u, 10u));
    const uint32_t h = (height > 0u) ? static_cast<uint32_t>(height) : (1u << ClampU32(tex0.th, 0u, 10u));

    const uint32_t pageW = PageDimsW(tex0.psm);
    const uint32_t pageH = PageDimsH(tex0.psm);

    const uint32_t stridePixels = std::max<uint32_t>(1u, static_cast<uint32_t>(tex0.tbw)) * 64u;
    const uint32_t stridePages = std::max<uint32_t>(1u, (stridePixels + pageW - 1u) / pageW);
    const uint32_t pagesX = std::max<uint32_t>(1u, (w + pageW - 1u) / pageW);
    const uint32_t pagesY = std::max<uint32_t>(1u, (h + pageH - 1u) / pageH);

    // tbp0 is in 256-byte blocks; 32 blocks = 1 page (8192 bytes).
    const uint32_t basePage = (tex0.tbp0 >> 5u) & (kDx11PageCount - 1u);
    const uint32_t extraPage = ((tex0.tbp0 & 31u) != 0u) ? 1u : 0u;

    for (uint32_t py = 0u; py < pagesY; ++py)
    {
        const uint32_t rowBase = basePage + py * stridePages;
        for (uint32_t px = 0u; px < pagesX + extraPage; ++px)
        {
            mask.Set((rowBase + px) & (kDx11PageCount - 1u));
        }
    }
    return mask;
}

GSDx11PageMask ComputeDx11ClutPages(const GSTex0Reg &tex0) noexcept
{
    GSDx11PageMask mask{};
    if (!IsDx11PalettedPsm(tex0.psm))
        return mask;

    const uint32_t baseByte = (tex0.cbp * 256u) & (kDx11VramSizeBytes - 1u);
    const uint32_t entryCount = (tex0.psm == GS_PSM_T8) ? 256u : 16u;
    const uint32_t entryBytes = (tex0.cpsm == GS_PSM_CT32) ? 4u : 2u;
    const uint32_t totalBytes = entryCount * entryBytes;

    const uint32_t firstPage = (baseByte / kDx11PageSizeBytes) & (kDx11PageCount - 1u);
    const uint32_t lastPage = ((baseByte + totalBytes - 1u) / kDx11PageSizeBytes) & (kDx11PageCount - 1u);
    mask.Set(firstPage);
    mask.Set(lastPage);
    return mask;
}

GSDx11TexEvalResult EvaluateDx11TextureSupport(const GSDx11TexEvalInput &in) noexcept
{
    GSDx11TexEvalResult res{};
    if (!in.enableTextures)
    {
        res.rejectCode = GSDx11TexRejectCode::FeatureDisabled;
        return res;
    }

    const GSTex0Reg &tex0 = in.state.context.tex0;
    if (!IsDx11SupportedTexPsm(tex0.psm))
    {
        res.rejectCode = GSDx11TexRejectCode::UnsupportedTexPsm;
        return res;
    }

    const uint32_t w = (in.state.textureWidth > 0u) ? in.state.textureWidth : (1u << ClampU32(tex0.tw, 0u, 10u));
    const uint32_t h = (in.state.textureHeight > 0u) ? in.state.textureHeight : (1u << ClampU32(tex0.th, 0u, 10u));
    if (w == 0u || h == 0u || w > 1024u || h > 1024u)
    {
        res.rejectCode = GSDx11TexRejectCode::InvalidTexDimensions;
        return res;
    }

    // Check TEX1 MXL (bits [4:2]): mipmaps > 0 fall back to CPU.
    const uint32_t mxl = static_cast<uint32_t>((in.state.context.tex1 >> 2u) & 0x7ull);
    if (mxl != 0u)
    {
        res.rejectCode = GSDx11TexRejectCode::MipmapUnsupported;
        return res;
    }

    // Check CLAMP WMS (bits [1:0]) and WMT (bits [3:2]): allow REPEAT(0) and CLAMP(1).
    const uint32_t wms = static_cast<uint32_t>(in.state.context.clamp & 0x3ull);
    const uint32_t wmt = static_cast<uint32_t>((in.state.context.clamp >> 2u) & 0x3ull);
    if (wms > 1u || wmt > 1u)
    {
        res.rejectCode = GSDx11TexRejectCode::UnsupportedClampMode;
        return res;
    }

    res.isPaletted = IsDx11PalettedPsm(tex0.psm);
    if (res.isPaletted)
    {
        if (tex0.csm != 0u)
        {
            res.rejectCode = GSDx11TexRejectCode::UnsupportedClutStorageMode;
            return res;
        }
        if (!IsDx11SupportedClutPsm(tex0.cpsm))
        {
            res.rejectCode = GSDx11TexRejectCode::UnsupportedClutPsm;
            return res;
        }
    }

    res.texPages = ComputeDx11TexPages(tex0, static_cast<uint16_t>(w), static_cast<uint16_t>(h));
    if (res.texPages.Intersects(in.targetPages))
    {
        res.rejectCode = GSDx11TexRejectCode::OverlapsFramebuffer;
        return res;
    }
    if (res.texPages.Intersects(in.zPages))
    {
        res.rejectCode = GSDx11TexRejectCode::OverlapsDepthBuffer;
        return res;
    }
    if (res.texPages.Intersects(in.hwOwnedPages) ||
        res.texPages.Intersects(in.batchColorPages) ||
        res.texPages.Intersects(in.batchZPages))
    {
        res.rejectCode = GSDx11TexRejectCode::OverlapsHwOwnedOrActiveBatch;
        return res;
    }

    if (res.isPaletted)
    {
        res.clutPages = ComputeDx11ClutPages(tex0);
        if (res.clutPages.Intersects(in.targetPages) ||
            res.clutPages.Intersects(in.zPages) ||
            res.clutPages.Intersects(in.hwOwnedPages) ||
            res.clutPages.Intersects(in.batchColorPages) ||
            res.clutPages.Intersects(in.batchZPages))
        {
            res.rejectCode = GSDx11TexRejectCode::ClutOverlapsWriteTarget;
            return res;
        }
    }

    res.key.tbp0 = tex0.tbp0;
    res.key.tbw = tex0.tbw;
    res.key.psm = tex0.psm;
    res.key.tw = tex0.tw;
    res.key.th = tex0.th;
    res.key.tcc = tex0.tcc;
    res.key.tfx = tex0.tfx;
    res.key.fst = in.state.prim.fst ? 1u : 0u;
    res.key.linearFilter = in.state.linearFilter ? 1u : 0u;
    res.key.cbp = res.isPaletted ? tex0.cbp : 0u;
    res.key.cpsm = res.isPaletted ? tex0.cpsm : 0u;
    res.key.csm = res.isPaletted ? tex0.csm : 0u;
    res.key.csa = res.isPaletted ? tex0.csa : 0u;
    res.key.ta0 = in.state.texa.ta0;
    res.key.ta1 = in.state.texa.ta1;
    res.key.aem = in.state.texa.aem ? 1u : 0u;
    res.key.clamp = in.state.context.clamp & 0xFull;
    res.key.clutGen = res.isPaletted ? in.clutGen : 0ull;

    res.accepted = true;
    res.rejectCode = GSDx11TexRejectCode::Accepted;
    return res;
}

GSDx11TexSampleConstants BuildDx11TexSampleConstants(const GSDrawState &state) noexcept
{
    const GSTex0Reg &tex0 = state.context.tex0;
    GSDx11TexSampleConstants cb{};
    cb.tbp0Blocks = tex0.tbp0;
    cb.tbwBlocks = std::max<uint32_t>(1u, static_cast<uint32_t>(tex0.tbw));
    cb.texPsm = tex0.psm;
    cb.texFlags = (state.prim.tme ? 1u : 0u) |
                  ((tex0.tcc & 1u) << 1u) |
                  (state.prim.fst ? (1u << 2u) : 0u) |
                  (state.linearFilter ? (1u << 3u) : 0u) |
                  (state.texa.aem ? (1u << 4u) : 0u) |
                  (IsDx11PalettedPsm(tex0.psm) ? (1u << 5u) : 0u);
    cb.texWidth = (state.textureWidth > 0u) ? state.textureWidth : (1u << ClampU32(tex0.tw, 0u, 10u));
    cb.texHeight = (state.textureHeight > 0u) ? state.textureHeight : (1u << ClampU32(tex0.th, 0u, 10u));
    cb.tfx = tex0.tfx & 3u;
    cb.clampMode = static_cast<uint32_t>(state.context.clamp & 0xFull);
    cb.csaOffset = (tex0.psm == GS_PSM_T4) ? ((static_cast<uint32_t>(tex0.csa) & 0x1Fu) * 16u) : 0u;
    cb.ta0 = state.texa.ta0;
    cb.ta1 = state.texa.ta1;
    cb.pad0 = 0u;
    return cb;
}

void GSDx11ClutCache::Reset() noexcept
{
    entriesRgba8_.fill(0u);
    lastClutPages_.Clear();
    ++clutGen_;
    if (clutGen_ == 0ull)
        clutGen_ = 1ull;
    hasLoaded_ = false;
    gpuDirty_ = true;
}

void GSDx11ClutCache::LoadFromHostVram(const uint8_t *hostVram,
                                       uint32_t vramSize,
                                       const GSTex0Reg &tex0,
                                       const GSTexClutReg &texclut) noexcept
{
    (void)texclut;
    if (!hostVram || vramSize == 0u || !IsDx11PalettedPsm(tex0.psm) || tex0.csm != 0u)
        return;

    const uint32_t baseByte = (tex0.cbp * 256u) & (vramSize - 1u);
    const uint32_t count = (tex0.psm == GS_PSM_T8) ? 256u : 16u;
    const uint32_t dstOffset = (tex0.psm == GS_PSM_T4) ? ((static_cast<uint32_t>(tex0.csa) & 0x1Fu) * 16u) : 0u;

    for (uint32_t i = 0u; i < count; ++i)
    {
        const uint32_t dstIdx = (dstOffset + i) & 0xFFu;
        if (tex0.cpsm == GS_PSM_CT32)
        {
            const uint32_t addr = baseByte + Csm1ClutEntryByteOffset32(i);
            entriesRgba8_[dstIdx] = ReadHostVramU32(hostVram, vramSize, addr);
        }
        else if (tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S)
        {
            const uint32_t addr = baseByte + Csm1ClutEntryByteOffset16(i);
            const uint16_t raw = ReadHostVramU16(hostVram, vramSize, addr);
            entriesRgba8_[dstIdx] = UnpackRgba16ToRgba8(raw, 0u, 128u, false);
        }
    }

    lastClutPages_ = ComputeDx11ClutPages(tex0);
    hasLoaded_ = true;
    gpuDirty_ = true;
    ++clutGen_;
    if (clutGen_ == 0ull)
        clutGen_ = 1ull;
}

void GSDx11ClutCache::InvalidateIfPagesOverlap(const GSDx11PageMask &writtenPages) noexcept
{
    if (!hasLoaded_)
        return;
    if (lastClutPages_.Intersects(writtenPages))
    {
        ++clutGen_;
        if (clutGen_ == 0ull)
            clutGen_ = 1ull;
        gpuDirty_ = true;
    }
}

bool GSDx11TexReadMirror::Initialize(ID3D11Device *device, uint32_t vramSizeBytes)
{
    Shutdown();
    if (!device || vramSizeBytes == 0u || (vramSizeBytes & 3u) != 0u)
        return false;

    vramSizeBytes_ = vramSizeBytes;

    // 1. Read-only VRAM mirror buffer (SRV ONLY, never UAV).
    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = vramSizeBytes_;
    vbd.Usage = D3D11_USAGE_DEFAULT;
    vbd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    vbd.CPUAccessFlags = 0u;
    vbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    vbd.StructureByteStride = sizeof(uint32_t);
    if (FAILED(device->CreateBuffer(&vbd, nullptr, vramReadBuf_.ReleaseAndGetAddressOf())))
    {
        Shutdown();
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC vsrv{};
    vsrv.Format = DXGI_FORMAT_UNKNOWN;
    vsrv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    vsrv.Buffer.FirstElement = 0u;
    vsrv.Buffer.NumElements = vramSizeBytes_ / sizeof(uint32_t);
    if (FAILED(device->CreateShaderResourceView(vramReadBuf_.Get(), &vsrv, vramReadSrv_.ReleaseAndGetAddressOf())))
    {
        Shutdown();
        return false;
    }

    // 2. Read-only 256-entry RGBA8 CLUT Texture1D (t1).
    D3D11_TEXTURE1D_DESC ctd{};
    ctd.Width = kDx11ClutMaxEntries;
    ctd.MipLevels = 1u;
    ctd.ArraySize = 1u;
    ctd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    ctd.Usage = D3D11_USAGE_DYNAMIC;
    ctd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    ctd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ctd.MiscFlags = 0u;
    if (FAILED(device->CreateTexture1D(&ctd, nullptr, clutTex_.ReleaseAndGetAddressOf())))
    {
        Shutdown();
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC csrv{};
    csrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    csrv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE1D;
    csrv.Texture1D.MostDetailedMip = 0u;
    csrv.Texture1D.MipLevels = 1u;
    if (FAILED(device->CreateShaderResourceView(clutTex_.Get(), &csrv, clutSrv_.ReleaseAndGetAddressOf())))
    {
        Shutdown();
        return false;
    }

    // 3. Texture sampling constant buffer.
    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(GSDx11TexSampleConstants);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cbd, nullptr, texCb_.ReleaseAndGetAddressOf())))
    {
        Shutdown();
        return false;
    }

    // 4. Point sampler for CLUT / direct lookup.
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&sd, pointSampler_.ReleaseAndGetAddressOf())))
    {
        Shutdown();
        return false;
    }

    sampleMirrorDirty_.SetAll();
    hasLastTexConstants_ = false;
    return true;
}

void GSDx11TexReadMirror::Reset() noexcept
{
    sampleMirrorDirty_.SetAll();
    hasLastTexConstants_ = false;
}

void GSDx11TexReadMirror::Shutdown() noexcept
{
    pointSampler_.Reset();
    texCb_.Reset();
    clutSrv_.Reset();
    clutTex_.Reset();
    vramReadSrv_.Reset();
    vramReadBuf_.Reset();
    sampleMirrorDirty_.Clear();
    hasLastTexConstants_ = false;
    vramSizeBytes_ = 0u;
}

uint32_t GSDx11TexReadMirror::SyncPagesFromWritableVram(ID3D11DeviceContext *ctx,
                                                        ID3D11Buffer *writableVramBuf,
                                                        const GSDx11PageMask &neededPages) noexcept
{
    if (!ctx || !writableVramBuf || !vramReadBuf_)
        return 0u;

    const GSDx11PageMask toCopy = sampleMirrorDirty_.Intersect(neededPages);
    if (!toCopy.Any())
        return 0u;

    uint32_t copyCalls = 0u;
    uint32_t p = 0u;
    while (p < kDx11PageCount)
    {
        if (!toCopy.Test(p))
        {
            ++p;
            continue;
        }
        const uint32_t runStart = p;
        while (p < kDx11PageCount && toCopy.Test(p))
            ++p;
        const uint32_t runEnd = p;

        const uint32_t byteStart = runStart * kDx11PageSizeBytes;
        const uint32_t byteEnd = std::min<uint32_t>(runEnd * kDx11PageSizeBytes, vramSizeBytes_);
        if (byteStart < byteEnd)
        {
            D3D11_BOX srcBox{};
            srcBox.left = byteStart;
            srcBox.right = byteEnd;
            srcBox.top = 0u;
            srcBox.bottom = 1u;
            srcBox.front = 0u;
            srcBox.back = 1u;
            ctx->CopySubresourceRegion(vramReadBuf_.Get(), 0u, byteStart, 0u, 0u, writableVramBuf, 0u, &srcBox);
            ++copyCalls;
        }
    }

    sampleMirrorDirty_.Subtract(toCopy);
    return copyCalls;
}

void GSDx11TexReadMirror::SyncAllFromWritableVram(ID3D11DeviceContext *ctx,
                                                  ID3D11Buffer *writableVramBuf) noexcept
{
    if (!ctx || !writableVramBuf || !vramReadBuf_ || !sampleMirrorDirty_.Any())
        return;
    ctx->CopyResource(vramReadBuf_.Get(), writableVramBuf);
    sampleMirrorDirty_.Clear();
}

bool GSDx11TexReadMirror::UploadClutIfDirty(ID3D11DeviceContext *ctx, GSDx11ClutCache &clutCache) noexcept
{
    if (!ctx || !clutTex_)
        return false;
    if (!clutCache.IsGpuUploadDirty())
        return true;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(clutTex_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped)))
        return false;

    std::memcpy(mapped.pData, clutCache.EntriesRgba8().data(), kDx11ClutMaxEntries * sizeof(uint32_t));
    ctx->Unmap(clutTex_.Get(), 0u);
    clutCache.ClearGpuUploadDirty();
    return true;
}

void GSDx11TexReadMirror::UpdateTexConstantsIfChanged(ID3D11DeviceContext *ctx,
                                                      const GSDx11TexSampleConstants &constants) noexcept
{
    if (!ctx || !texCb_)
        return;
    if (hasLastTexConstants_ &&
        std::memcmp(&lastTexConstants_, &constants, sizeof(GSDx11TexSampleConstants)) == 0)
    {
        return;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(ctx->Map(texCb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped)))
    {
        std::memcpy(mapped.pData, &constants, sizeof(GSDx11TexSampleConstants));
        ctx->Unmap(texCb_.Get(), 0u);
        lastTexConstants_ = constants;
        hasLastTexConstants_ = true;
    }
}

void UnbindAllPipelineResources(ID3D11DeviceContext *ctx, GSDx11BoundState &hwBound) noexcept
{
    if (!ctx)
    {
        hwBound = GSDx11BoundState{};
        return;
    }

    ID3D11ShaderResourceView *nullSrvs[kDx11MaxBoundSrvs] = {nullptr, nullptr, nullptr, nullptr};
    ID3D11UnorderedAccessView *nullUavs[kDx11MaxBoundUavs] = {nullptr, nullptr, nullptr, nullptr};
    ID3D11SamplerState *nullSamplers[kDx11MaxBoundSamplers] = {nullptr, nullptr};

    ctx->PSSetShaderResources(0u, kDx11MaxBoundSrvs, nullSrvs);
    ctx->VSSetShaderResources(0u, kDx11MaxBoundSrvs, nullSrvs);
    ctx->CSSetShaderResources(0u, kDx11MaxBoundSrvs, nullSrvs);
    ctx->PSSetSamplers(0u, kDx11MaxBoundSamplers, nullSamplers);

    ctx->CSSetUnorderedAccessViews(0u, kDx11MaxBoundUavs, nullUavs, nullptr);
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(
        0u, nullptr, nullptr, 0u, kDx11MaxBoundUavs, nullUavs, nullptr);
    ctx->OMSetRenderTargets(0u, nullptr, nullptr);

    hwBound.valid = false;
    hwBound.usingHwRtPath = false;
    hwBound.usingLegacyUavPath = false;
    hwBound.srvsBound = false;
    hwBound.uavsBound = false;
}

bool GSDx11RtResolveBoundary::Initialize(ID3D11Device *device, uint32_t vramSizeBytes)
{
    Shutdown();
    if (!device || vramSizeBytes == 0u)
        return false;

    vramSizeBytes_ = vramSizeBytes;

    D3D11_BUFFER_DESC sbd{};
    sbd.ByteWidth = vramSizeBytes_;
    sbd.Usage = D3D11_USAGE_STAGING;
    sbd.BindFlags = 0u;
    sbd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sbd.MiscFlags = 0u;
    if (FAILED(device->CreateBuffer(&sbd, nullptr, stagingVramBuf_.ReleaseAndGetAddressOf())))
    {
        Shutdown();
        return false;
    }

    D3D11_QUERY_DESC qd{};
    qd.Query = D3D11_QUERY_EVENT;
    qd.MiscFlags = 0u;
    if (FAILED(device->CreateQuery(&qd, resolveFence_.ReleaseAndGetAddressOf())))
    {
        Shutdown();
        return false;
    }

    rtDirtyPages_.Clear();
    return true;
}

void GSDx11RtResolveBoundary::Reset() noexcept
{
    rtDirtyPages_.Clear();
}

void GSDx11RtResolveBoundary::Shutdown() noexcept
{
    resolveFence_.Reset();
    stagingRtvTex_.Reset();
    stagingVramBuf_.Reset();
    stagingTexWidth_ = 0u;
    stagingTexHeight_ = 0u;
    vramSizeBytes_ = 0u;
    rtDirtyPages_.Clear();
}

bool GSDx11RtResolveBoundary::WaitForFence(ID3D11Device *device, ID3D11DeviceContext *ctx) noexcept
{
    if (!device || !ctx || !resolveFence_)
        return false;

    ctx->End(resolveFence_.Get());
    ctx->Flush();

    uint32_t spinCount = 0u;
    while (true)
    {
        BOOL completed = FALSE;
        const HRESULT hr = ctx->GetData(resolveFence_.Get(), &completed, sizeof(completed), 0u);
        if (hr == S_OK && completed)
            return true;
        if (hr != S_FALSE && hr != S_OK)
            return false;
        if (FAILED(device->GetDeviceRemovedReason()))
            return false;

        ++spinCount;
        if (spinCount < 64u)
            YieldProcessor();
        else
            ::Sleep(0u);
    }
}

bool GSDx11RtResolveBoundary::EnsureStaging2D(ID3D11Device *device, uint32_t width, uint32_t height) noexcept
{
    if (!device || width == 0u || height == 0u)
        return false;
    if (stagingRtvTex_ && stagingTexWidth_ == width && stagingTexHeight_ == height)
        return true;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0u;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    if (FAILED(device->CreateTexture2D(&td, nullptr, stagingRtvTex_.ReleaseAndGetAddressOf())))
    {
        stagingTexWidth_ = 0u;
        stagingTexHeight_ = 0u;
        return false;
    }

    stagingTexWidth_ = width;
    stagingTexHeight_ = height;
    return true;
}

bool GSDx11RtResolveBoundary::ResolveGpuBufferPagesToHost(ID3D11Device *device,
                                                           ID3D11DeviceContext *ctx,
                                                           ID3D11Buffer *writableVramBuf,
                                                           uint8_t *hostVram,
                                                           uint32_t hostVramSize,
                                                           const GSDx11PageMask &requestedPages) noexcept
{
    if (!device || !ctx || !writableVramBuf || !stagingVramBuf_ || !hostVram)
        return false;

    const GSDx11PageMask toResolve = rtDirtyPages_.Intersect(requestedPages);
    if (!toResolve.Any())
        return true;

    const uint32_t maxBytes = std::min<uint32_t>(vramSizeBytes_, hostVramSize);

    // 1. Issue GPU-side copies for contiguous dirty page runs only.
    uint32_t p = 0u;
    while (p < kDx11PageCount)
    {
        if (!toResolve.Test(p))
        {
            ++p;
            continue;
        }
        const uint32_t runStart = p;
        while (p < kDx11PageCount && toResolve.Test(p))
            ++p;
        const uint32_t runEnd = p;

        const uint32_t byteStart = runStart * kDx11PageSizeBytes;
        const uint32_t byteEnd = std::min<uint32_t>(runEnd * kDx11PageSizeBytes, maxBytes);
        if (byteStart < byteEnd)
        {
            D3D11_BOX srcBox{};
            srcBox.left = byteStart;
            srcBox.right = byteEnd;
            srcBox.top = 0u;
            srcBox.bottom = 1u;
            srcBox.front = 0u;
            srcBox.back = 1u;
            ctx->CopySubresourceRegion(stagingVramBuf_.Get(), 0u, byteStart, 0u, 0u, writableVramBuf, 0u, &srcBox);
        }
    }

    // 2. Explicit GPU fence before CPU staging map.
    if (!WaitForFence(device, ctx))
        return false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(stagingVramBuf_.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)))
        return false;

    const auto *srcBase = static_cast<const uint8_t *>(mapped.pData);
    p = 0u;
    while (p < kDx11PageCount)
    {
        if (!toResolve.Test(p))
        {
            ++p;
            continue;
        }
        const uint32_t runStart = p;
        while (p < kDx11PageCount && toResolve.Test(p))
            ++p;
        const uint32_t runEnd = p;

        const uint32_t byteStart = runStart * kDx11PageSizeBytes;
        const uint32_t byteEnd = std::min<uint32_t>(runEnd * kDx11PageSizeBytes, maxBytes);
        if (byteStart < byteEnd)
            std::memcpy(hostVram + byteStart, srcBase + byteStart, byteEnd - byteStart);
    }

    ctx->Unmap(stagingVramBuf_.Get(), 0u);
    rtDirtyPages_.Subtract(toResolve);
    return true;
}

bool GSDx11RtResolveBoundary::ResolveRtvTextureToLinearRgba8(ID3D11Device *device,
                                                             ID3D11DeviceContext *ctx,
                                                             ID3D11Texture2D *rtvTexture,
                                                             uint32_t width,
                                                             uint32_t height,
                                                             uint8_t *outPixels,
                                                             uint32_t outStrideBytes) noexcept
{
    if (!device || !ctx || !rtvTexture || !outPixels || width == 0u || height == 0u)
        return false;
    if (!EnsureStaging2D(device, width, height))
        return false;

    D3D11_BOX srcBox{};
    srcBox.left = 0u;
    srcBox.right = width;
    srcBox.top = 0u;
    srcBox.bottom = height;
    srcBox.front = 0u;
    srcBox.back = 1u;
    ctx->CopySubresourceRegion(stagingRtvTex_.Get(), 0u, 0u, 0u, 0u, rtvTexture, 0u, &srcBox);

    if (!WaitForFence(device, ctx))
        return false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(stagingRtvTex_.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)))
        return false;

    const uint32_t copyBytes = std::min<uint32_t>(width * 4u, outStrideBytes);
    const auto *src = static_cast<const uint8_t *>(mapped.pData);
    for (uint32_t y = 0u; y < height; ++y)
    {
        std::memcpy(outPixels + static_cast<size_t>(y) * outStrideBytes,
                    src + static_cast<size_t>(y) * mapped.RowPitch,
                    copyBytes);
    }

    ctx->Unmap(stagingRtvTex_.Get(), 0u);
    return true;
}

} // namespace ps2x::gs::dx11

#endif // defined(_WIN32)
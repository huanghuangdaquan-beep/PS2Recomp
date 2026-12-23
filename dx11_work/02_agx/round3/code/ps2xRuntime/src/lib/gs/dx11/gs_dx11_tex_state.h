#pragma once

#if defined(_WIN32)

#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <wrl/client.h>

namespace ps2x::gs::dx11
{

static constexpr uint32_t kDx11VramSizeBytes = 4u * 1024u * 1024u;
static constexpr uint32_t kDx11PageSizeBytes = 8192u;
static constexpr uint32_t kDx11PageCount = kDx11VramSizeBytes / kDx11PageSizeBytes; // 512
static constexpr uint32_t kDx11PageWordCount = kDx11PageCount / 64u;                // 8
static constexpr uint32_t kDx11ClutMaxEntries = 256u;
static constexpr uint32_t kDx11MaxBoundSrvs = 4u;
static constexpr uint32_t kDx11MaxBoundUavs = 4u;
static constexpr uint32_t kDx11MaxBoundSamplers = 2u;

// 512-page (4 MiB / 8 KB) bitset, decoupled from internal GSDx11PageSet layout.
struct GSDx11PageMask
{
    std::array<uint64_t, kDx11PageWordCount> words{};

    void Clear() noexcept
    {
        words.fill(0ull);
    }

    void SetAll() noexcept
    {
        words.fill(~0ull);
    }

    void Set(uint32_t page) noexcept
    {
        const uint32_t p = page & (kDx11PageCount - 1u);
        words[p >> 6u] |= (1ull << (p & 63u));
    }

    void Reset(uint32_t page) noexcept
    {
        const uint32_t p = page & (kDx11PageCount - 1u);
        words[p >> 6u] &= ~(1ull << (p & 63u));
    }

    bool Test(uint32_t page) const noexcept
    {
        const uint32_t p = page & (kDx11PageCount - 1u);
        return (words[p >> 6u] & (1ull << (p & 63u))) != 0ull;
    }

    bool Any() const noexcept
    {
        for (uint64_t w : words)
        {
            if (w != 0ull)
                return true;
        }
        return false;
    }

    bool Intersects(const GSDx11PageMask &other) const noexcept
    {
        for (uint32_t i = 0u; i < kDx11PageWordCount; ++i)
        {
            if ((words[i] & other.words[i]) != 0ull)
                return true;
        }
        return false;
    }

    GSDx11PageMask Intersect(const GSDx11PageMask &other) const noexcept
    {
        GSDx11PageMask out{};
        for (uint32_t i = 0u; i < kDx11PageWordCount; ++i)
            out.words[i] = words[i] & other.words[i];
        return out;
    }

    void UnionWith(const GSDx11PageMask &other) noexcept
    {
        for (uint32_t i = 0u; i < kDx11PageWordCount; ++i)
            words[i] |= other.words[i];
    }

    void Subtract(const GSDx11PageMask &other) noexcept
    {
        for (uint32_t i = 0u; i < kDx11PageWordCount; ++i)
            words[i] &= ~other.words[i];
    }

    uint32_t PopCount() const noexcept
    {
        uint32_t total = 0u;
        for (uint64_t w : words)
        {
            while (w != 0ull)
            {
                w &= (w - 1ull);
                ++total;
            }
        }
        return total;
    }
};

enum class GSDx11TexRejectCode : uint8_t
{
    Accepted = 0,
    FeatureDisabled,
    UnsupportedTexPsm,
    UnsupportedClutPsm,
    UnsupportedClutStorageMode,
    UnsupportedClampMode,
    MipmapUnsupported,
    OverlapsFramebuffer,
    OverlapsDepthBuffer,
    OverlapsHwOwnedOrActiveBatch,
    ClutOverlapsWriteTarget,
    InvalidTexDimensions,
};

struct GSDx11TexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t tcc = 0u;
    uint8_t tfx = 0u;
    uint8_t fst = 0u;
    uint8_t linearFilter = 0u;
    uint32_t cbp = 0u;
    uint8_t cpsm = 0u;
    uint8_t csm = 0u;
    uint8_t csa = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;
    uint8_t pad0 = 0u;
    uint64_t clamp = 0ull;
    uint64_t clutGen = 0ull;

    bool operator==(const GSDx11TexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th &&
               tcc == o.tcc && tfx == o.tfx && fst == o.fst && linearFilter == o.linearFilter &&
               cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
               ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
               clamp == o.clamp && clutGen == o.clutGen;
    }

    bool operator!=(const GSDx11TexKey &o) const noexcept
    {
        return !(*this == o);
    }
};

struct GSDx11TexEvalInput
{
    bool enableTextures = false;
    GSDrawState state{};
    GSDx11PageMask targetPages{};
    GSDx11PageMask zPages{};
    GSDx11PageMask hwOwnedPages{};
    GSDx11PageMask batchColorPages{};
    GSDx11PageMask batchZPages{};
    uint64_t clutGen = 0ull;
};

struct GSDx11TexEvalResult
{
    bool accepted = false;
    GSDx11TexRejectCode rejectCode = GSDx11TexRejectCode::FeatureDisabled;
    bool isPaletted = false;
    GSDx11PageMask texPages{};
    GSDx11PageMask clutPages{};
    GSDx11TexKey key{};
};

// Shader constant buffer matching gs_dx11_tex_sample.hlsl cbuffer TexSampleCB (16-byte aligned).
struct alignas(16) GSDx11TexSampleConstants
{
    uint32_t tbp0Blocks = 0u;
    uint32_t tbwBlocks = 1u;
    uint32_t texPsm = 0u;
    uint32_t texFlags = 0u; // bit0: tme, bit1: tcc, bit2: fst, bit3: linear, bit4: aem, bit5: isPaletted

    uint32_t texWidth = 1u;
    uint32_t texHeight = 1u;
    uint32_t tfx = 0u;
    uint32_t clampMode = 0u; // bits [1:0]=WMS, bits [3:2]=WMT

    uint32_t csaOffset = 0u; // entry offset in 256-entry CLUT
    uint32_t ta0 = 0u;
    uint32_t ta1 = 128u;
    uint32_t pad0 = 0u;
};

bool IsDx11PalettedPsm(uint8_t psm) noexcept;
bool IsDx11SupportedTexPsm(uint8_t psm) noexcept;
bool IsDx11SupportedClutPsm(uint8_t cpsm) noexcept;

GSDx11PageMask ComputeDx11TexPages(const GSTex0Reg &tex0, uint16_t width, uint16_t height) noexcept;
GSDx11PageMask ComputeDx11ClutPages(const GSTex0Reg &tex0) noexcept;

GSDx11TexEvalResult EvaluateDx11TextureSupport(const GSDx11TexEvalInput &in) noexcept;
GSDx11TexSampleConstants BuildDx11TexSampleConstants(const GSDrawState &state) noexcept;

// Host-side CLUT decoder and invalidation tracker.
// CLUT updates increment clutGen_ without re-decoding index textures in VRAM.
class GSDx11ClutCache
{
public:
    void Reset() noexcept;
    void LoadFromHostVram(const uint8_t *hostVram,
                          uint32_t vramSize,
                          const GSTex0Reg &tex0,
                          const GSTexClutReg &texclut) noexcept;
    void InvalidateIfPagesOverlap(const GSDx11PageMask &writtenPages) noexcept;

    uint64_t Generation() const noexcept { return clutGen_; }
    const std::array<uint32_t, kDx11ClutMaxEntries> &EntriesRgba8() const noexcept { return entriesRgba8_; }
    bool IsGpuUploadDirty() const noexcept { return gpuDirty_; }
    void ClearGpuUploadDirty() noexcept { gpuDirty_ = false; }

private:
    std::array<uint32_t, kDx11ClutMaxEntries> entriesRgba8_{};
    GSDx11PageMask lastClutPages_{};
    uint64_t clutGen_ = 1ull;
    bool hasLoaded_ = false;
    bool gpuDirty_ = true;
};

// Strictly read-only SRV resources for VRAM sampling (t0) and CLUT lookup (t1).
// Never has D3D11_BIND_UNORDERED_ACCESS; synced via CopySubresourceRegion from writable gpuBuf_.
class GSDx11TexReadMirror
{
public:
    bool Initialize(ID3D11Device *device, uint32_t vramSizeBytes);
    void Reset() noexcept;
    void Shutdown() noexcept;

    void MarkAllDirty() noexcept { sampleMirrorDirty_.SetAll(); }
    void MarkPagesDirty(const GSDx11PageMask &pages) noexcept { sampleMirrorDirty_.UnionWith(pages); }

    // Copies only contiguous runs of (sampleMirrorDirty_ & neededPages) from writableVramBuf.
    // Returns number of CopySubresourceRegion calls issued (for optional diagnostics).
    uint32_t SyncPagesFromWritableVram(ID3D11DeviceContext *ctx,
                                       ID3D11Buffer *writableVramBuf,
                                       const GSDx11PageMask &neededPages) noexcept;

    void SyncAllFromWritableVram(ID3D11DeviceContext *ctx,
                                 ID3D11Buffer *writableVramBuf) noexcept;

    // Uploads 256-entry RGBA8 CLUT to t1 Texture1D only when clutCache.IsGpuUploadDirty().
    bool UploadClutIfDirty(ID3D11DeviceContext *ctx, GSDx11ClutCache &clutCache) noexcept;

    // Updates constant buffer for pixel shader texture sampling (parameter-level dedup).
    void UpdateTexConstantsIfChanged(ID3D11DeviceContext *ctx,
                                     const GSDx11TexSampleConstants &constants) noexcept;

    ID3D11ShaderResourceView *VramReadSrv() const noexcept { return vramReadSrv_.Get(); }
    ID3D11ShaderResourceView *ClutSrv() const noexcept { return clutSrv_.Get(); }
    ID3D11Buffer *TexConstantBuffer() const noexcept { return texCb_.Get(); }
    ID3D11SamplerState *PointSampler() const noexcept { return pointSampler_.Get(); }

    bool IsReady() const noexcept
    {
        return vramReadBuf_ && vramReadSrv_ && clutTex_ && clutSrv_ && texCb_ && pointSampler_;
    }

private:
    Microsoft::WRL::ComPtr<ID3D11Buffer> vramReadBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> vramReadSrv_;

    Microsoft::WRL::ComPtr<ID3D11Texture1D> clutTex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> clutSrv_;

    Microsoft::WRL::ComPtr<ID3D11Buffer> texCb_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> pointSampler_;

    GSDx11PageMask sampleMirrorDirty_{};
    GSDx11TexSampleConstants lastTexConstants_{};
    bool hasLastTexConstants_ = false;
    uint32_t vramSizeBytes_ = 0u;
};

// Tracks whether GPU pipeline slots are currently bound across HW_RT / Legacy UAV paths.
struct GSDx11BoundState
{
    bool valid = false;
    bool usingHwRtPath = false;
    bool usingLegacyUavPath = false;
    bool srvsBound = false;
    bool uavsBound = false;
};

// Unbinds t0..t3, u0..u3 (OM and CS), s0..s1, and RTV/DSV, resetting hwBound.valid = false.
void UnbindAllPipelineResources(ID3D11DeviceContext *ctx, GSDx11BoundState &hwBound) noexcept;

// Explicit HW RT / GPU-writable VRAM readback boundary using D3D11_QUERY_EVENT fence + staging.
// Never infers RTV dirty pages from hostNewer_.
class GSDx11RtResolveBoundary
{
public:
    bool Initialize(ID3D11Device *device, uint32_t vramSizeBytes);
    void Reset() noexcept;
    void Shutdown() noexcept;

    void MarkGpuWrittenPages(const GSDx11PageMask &pages) noexcept { rtDirtyPages_.UnionWith(pages); }
    void ClearResolvedPages(const GSDx11PageMask &pages) noexcept { rtDirtyPages_.Subtract(pages); }

    bool HasDirtyPages() const noexcept { return rtDirtyPages_.Any(); }
    bool IntersectsDirtyPages(const GSDx11PageMask &pages) const noexcept
    {
        return rtDirtyPages_.Intersects(pages);
    }
    const GSDx11PageMask &DirtyPages() const noexcept { return rtDirtyPages_; }

    // Copies contiguous runs of (rtDirtyPages_ & requestedPages) from writableVramBuf -> stagingBuf_,
    // inserts D3D11_QUERY_EVENT fence, waits safely (device-removed aware), and copies to hostVram.
    // Returns true on success (or nothing dirty); false if device lost / map failed.
    bool ResolveGpuBufferPagesToHost(ID3D11Device *device,
                                     ID3D11DeviceContext *ctx,
                                     ID3D11Buffer *writableVramBuf,
                                     uint8_t *hostVram,
                                     uint32_t hostVramSize,
                                     const GSDx11PageMask &requestedPages) noexcept;

    // Resolves a 2D RTV texture (R8G8B8A8_UNORM) -> staging 2D texture with GPU fence,
    // writing linear RGBA8 pixels into outPixels (rowPitch = width * 4).
    bool ResolveRtvTextureToLinearRgba8(ID3D11Device *device,
                                        ID3D11DeviceContext *ctx,
                                        ID3D11Texture2D *rtvTexture,
                                        uint32_t width,
                                        uint32_t height,
                                        uint8_t *outPixels,
                                        uint32_t outStrideBytes) noexcept;

private:
    bool WaitForFence(ID3D11Device *device, ID3D11DeviceContext *ctx) noexcept;
    bool EnsureStaging2D(ID3D11Device *device, uint32_t width, uint32_t height) noexcept;

    Microsoft::WRL::ComPtr<ID3D11Buffer> stagingVramBuf_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> stagingRtvTex_;
    Microsoft::WRL::ComPtr<ID3D11Query> resolveFence_;

    uint32_t stagingTexWidth_ = 0u;
    uint32_t stagingTexHeight_ = 0u;
    uint32_t vramSizeBytes_ = 0u;
    GSDx11PageMask rtDirtyPages_{};
};

} // namespace ps2x::gs::dx11

#endif // defined(_WIN32)
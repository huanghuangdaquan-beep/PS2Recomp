# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q4：DX11 tex_state + HLSL swizzle 与仓库 GSMem 逐 bit 对齐

## 待贴源码
### round3 取码的纹理状态/采样（拟合入对象）

----- FILE: r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.h -----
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
----- END FILE -----



----- FILE: r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.cpp -----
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
----- END FILE -----



----- FILE: r3code/ps2xRuntime/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl -----
// Read-only VRAM (t0) + CLUT (t1) sampling helper for DX11 GS backend.
// Strict SRV/UAV separation: t0 binds gpuReadBuf_ (SRV-only mirror), never writable u0.

StructuredBuffer<uint> g_vramRead : register(t0);
Texture1D<float4> g_clutTex : register(t1);
SamplerState g_pointSampler : register(s0);

cbuffer TexSampleCB : register(b1)
{
    uint g_tbp0Blocks;
    uint g_tbwBlocks;
    uint g_texPsm;
    uint g_texFlags;    // bit0:tme, bit1:tcc, bit2:fst, bit3:linear, bit4:aem, bit5:isPaletted

    uint g_texWidth;
    uint g_texHeight;
    uint g_tfx;
    uint g_clampMode;   // bits[1:0]=WMS, bits[3:2]=WMT

    uint g_csaOffset;
    uint g_ta0;
    uint g_ta1;
    uint g_texPad0;
};

static const uint GS_PSM_CT32  = 0u;
static const uint GS_PSM_CT24  = 1u;
static const uint GS_PSM_CT16  = 2u;
static const uint GS_PSM_CT16S = 10u;
static const uint GS_PSM_T8    = 19u;
static const uint GS_PSM_T4    = 20u;

static const uint kVramWordMask = 0xFFFFFu; // 1,048,576 uint32 words (4 MiB)

int WrapOrClampCoord(int c, uint size, uint mode)
{
    if (mode == 0u)
    {
        // REPEAT (power-of-two texture dimensions on PS2)
        return c & int(size - 1u);
    }
    // CLAMP
    return clamp(c, 0, int(size - 1u));
}

float4 UnpackRgba8(uint packed)
{
    return float4(
        float(packed & 0xFFu) * (1.0f / 255.0f),
        float((packed >> 8u) & 0xFFu) * (1.0f / 255.0f),
        float((packed >> 16u) & 0xFFu) * (1.0f / 255.0f),
        float((packed >> 24u) & 0xFFu) * (1.0f / 255.0f));
}

float4 UnpackRgba16(uint raw16, uint ta0, uint ta1, bool aem)
{
    uint r5 = raw16 & 0x1Fu;
    uint g5 = (raw16 >> 5u) & 0x1Fu;
    uint b5 = (raw16 >> 10u) & 0x1Fu;
    bool aBit = (raw16 & 0x8000u) != 0u;

    uint r8 = (r5 << 3u) | (r5 >> 2u);
    uint g8 = (g5 << 3u) | (g5 >> 2u);
    uint b8 = (b5 << 3u) | (b5 >> 2u);
    uint a8 = aBit ? ta1 : ta0;
    if (!aBit && aem && (raw16 & 0x7FFFu) == 0u)
    {
        a8 = 0u;
    }

    return float4(
        float(r8) * (1.0f / 255.0f),
        float(g8) * (1.0f / 255.0f),
        float(b8) * (1.0f / 255.0f),
        float(a8) * (1.0f / 255.0f));
}

// Note: linear-pitch byte addressing matches hostVram linear view;
// if gpuBuf_ stores PS2 swizzled pages, replace linear offset with the repo's exact swizzle LUT.
float4 FetchTexelRaw(int tx, int ty)
{
    uint wms = g_clampMode & 3u;
    uint wmt = (g_clampMode >> 2u) & 3u;
    uint x = uint(WrapOrClampCoord(tx, g_texWidth, wms));
    uint y = uint(WrapOrClampCoord(ty, g_texHeight, wmt));

    uint baseBytes = g_tbp0Blocks * 256u;
    uint stridePixels = max(1u, g_tbwBlocks) * 64u;
    bool aem = ((g_texFlags >> 4u) & 1u) != 0u;

    if (g_texPsm == GS_PSM_CT32 || g_texPsm == GS_PSM_CT24)
    {
        uint byteAddr = baseBytes + (y * stridePixels + x) * 4u;
        uint packed = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        float4 c = UnpackRgba8(packed);
        if (g_texPsm == GS_PSM_CT24)
        {
            bool zeroRgb = (packed & 0x00FFFFFFu) == 0u;
            uint a8 = (aem && zeroRgb) ? 0u : g_ta0;
            c.a = float(a8) * (1.0f / 255.0f);
        }
        return c;
    }

    if (g_texPsm == GS_PSM_CT16 || g_texPsm == GS_PSM_CT16S)
    {
        uint byteAddr = baseBytes + (y * stridePixels + x) * 2u;
        uint word = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint shift = (byteAddr & 2u) * 8u;
        uint raw16 = (word >> shift) & 0xFFFFu;
        return UnpackRgba16(raw16, g_ta0, g_ta1, aem);
    }

    if (g_texPsm == GS_PSM_T8)
    {
        uint byteAddr = baseBytes + (y * stridePixels + x);
        uint word = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint shift = (byteAddr & 3u) * 8u;
        uint idx = (word >> shift) & 0xFFu;
        return g_clutTex.Load(int2(int(idx), 0));
    }

    if (g_texPsm == GS_PSM_T4)
    {
        uint nibbleAddr = baseBytes * 2u + (y * stridePixels + x);
        uint byteAddr = nibbleAddr >> 1u;
        uint word = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint byteShift = (byteAddr & 3u) * 8u;
        uint byteVal = (word >> byteShift) & 0xFFu;
        uint idx4 = ((nibbleAddr & 1u) != 0u) ? ((byteVal >> 4u) & 0xFu) : (byteVal & 0xFu);
        uint clutIdx = (g_csaOffset + idx4) & 0xFFu;
        return g_clutTex.Load(int2(int(clutIdx), 0));
    }

    return float4(1.0f, 1.0f, 1.0f, 1.0f);
}

float4 SampleGsTexture(float2 uvTexels, float2 stOverQ, float qVal)
{
    bool isFst = ((g_texFlags >> 2u) & 1u) != 0u;
    bool isLinear = ((g_texFlags >> 3u) & 1u) != 0u;

    float2 tc;
    if (isFst)
    {
        tc = uvTexels;
    }
    else
    {
        float safeQ = (abs(qVal) > 1e-6f) ? qVal : 1.0f;
        float2 st = stOverQ / safeQ;
        tc = st * float2(float(g_texWidth), float(g_texHeight));
    }

    if (!isLinear)
    {
        int2 p = int2(floor(tc));
        return FetchTexelRaw(p.x, p.y);
    }

    float2 f = tc - 0.5f;
    int2 p0 = int2(floor(f));
    float2 fracPart = f - float2(p0);
    float4 c00 = FetchTexelRaw(p0.x,      p0.y);
    float4 c10 = FetchTexelRaw(p0.x + 1,  p0.y);
    float4 c01 = FetchTexelRaw(p0.x,      p0.y + 1);
    float4 c11 = FetchTexelRaw(p0.x + 1,  p0.y + 1);
    return lerp(lerp(c00, c10, fracPart.x), lerp(c01, c11, fracPart.x), fracPart.y);
}

float4 ApplyGsTexFunction(float4 vertColor, float4 texColor)
{
    bool tcc = ((g_texFlags >> 1u) & 1u) != 0u;
    float4 outColor;

    // PS2 2x modulation scale: (Cv * Ct) >> 7 => saturate(vert * tex * (255/128))
    const float kPs2ModScale = 255.0f / 128.0f;

    if (g_tfx == 0u)
    {
        // MODULATE
        outColor.rgb = saturate(vertColor.rgb * texColor.rgb * kPs2ModScale);
        outColor.a = tcc ? saturate(vertColor.a * texColor.a * kPs2ModScale) : vertColor.a;
    }
    else if (g_tfx == 1u)
    {
        // DECAL
        outColor.rgb = texColor.rgb;
        outColor.a = tcc ? texColor.a : vertColor.a;
    }
    else if (g_tfx == 2u)
    {
        // HIGHLIGHT
        outColor.rgb = saturate(vertColor.rgb * texColor.rgb * kPs2ModScale + vertColor.aaa);
        outColor.a = tcc ? saturate(vertColor.a + texColor.a) : vertColor.a;
    }
    else
    {
        // HIGHLIGHT2
        outColor.rgb = saturate(vertColor.rgb * texColor.rgb * kPs2ModScale + vertColor.aaa);
        outColor.a = tcc ? texColor.a : vertColor.a;
    }
    return outColor;
}
----- END FILE -----


### 仓库 GSMem swizzle 口径（对齐基准）

----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_memory.h -----
#pragma once

#include <cstdint>
#include <cstring>
#include <type_traits>
#include <array>
#include <span>

#include "types.h"
#include "runtime/gs/gs_texture_page_cache.h"

namespace GSMem
{
	constexpr usz MEMORY_SIZE = 4_mb;
	constexpr usz GS_PAGE_SIZE = TexturePageCache::kPageSize;

	// these are all the same regardless of storage mode
	constexpr usz BLOCKS_PER_PAGE = 32;
	constexpr usz COLUMNS_PER_BLOCK = 4;

	// note:
	// there are others (FFX uses 0x11 as an alias for CT24)
	// these are just the official ones
	enum class PixelStorageMode
	{
		C32 = 0x00, // 32 bit color
		C24 = 0x01, // 24 bit color
		C16 = 0x02, // 16 bit color
		C16S = 0x0A, // 16 bit color (32 bit compatible memory layout)
		P8 = 0x13, // 8 bit index
		P4 = 0x14, // 4 bit index
		P8H = 0x1B, // 8 bit index (stored in upper 8 bits of 32 bit)
		P4HL = 0x24, // 4 bit index (stored in low nibble of upper 8 bits of 32 bit)
		P4HH = 0x2C, // 4 bit index (stored in high nibble of upper 8 bits of 32 bit)
		Z32 = 0x30, // 32 bit depth
		Z24 = 0x31, // 24 bit depth
		Z16 = 0x32, // 16 bit depth
		Z16S = 0x3A, // 16 bit depth (32 bit compatible memory layout)
		Max = 0x3F // 6 bits of values
	};


	inline constexpr PixelStorageMode C32 = PixelStorageMode::C32;
	inline constexpr PixelStorageMode C24 = PixelStorageMode::C24;
	inline constexpr PixelStorageMode C16 = PixelStorageMode::C16;
	inline constexpr PixelStorageMode C16S = PixelStorageMode::C16S;
	inline constexpr PixelStorageMode P8 = PixelStorageMode::P8;
	inline constexpr PixelStorageMode P4 = PixelStorageMode::P4;
	inline constexpr PixelStorageMode P8H = PixelStorageMode::P8H;
	inline constexpr PixelStorageMode P4HL = PixelStorageMode::P4HL;
	inline constexpr PixelStorageMode P4HH = PixelStorageMode::P4HH;
	inline constexpr PixelStorageMode Z32 = PixelStorageMode::Z32;
	inline constexpr PixelStorageMode Z24 = PixelStorageMode::Z24;
	inline constexpr PixelStorageMode Z16 = PixelStorageMode::Z16;
	inline constexpr PixelStorageMode Z16S = PixelStorageMode::Z16S;

	struct Extent2D
	{
		u32 x{ 0 };
		u32 y{ 0 };
	};

	template<typename T, usz Width, usz Height>
	using LookupTable = std::array<std::array<T, Width>, Height>;

	constexpr bool IsValidPsm(PixelStorageMode psm)
	{
		switch (psm)
		{
		case C32:
		case Z32:
		case C24:
		case Z24:
		case C16:
		case C16S:
		case Z16:
		case Z16S:
		case P8:
		case P8H:
		case P4:
		case P4HH:
		case P4HL:
			return true;
		}

		return false;
	}

	// Bits per pixel in unpacked format (GS memory)
	constexpr usz UnpackedBitWidth(PixelStorageMode psm)
	{
		switch (psm)
		{
		case C32:
		case Z32:
		case C24:
		case Z24:
		case P8H:  // unpacked to alpha of 32
		case P4HH: // unpacked to alpha of 32
		case P4HL: // unpacked to alpha of 32
			return 32;
		case C16:
		case C16S:
		case Z16:
		case Z16S:
			return 16;
		case P8:
			return 8;
		case P4:
			return 4;
		}

		return 32;
	}

	// bits per pixel (packed width)
	constexpr usz BitsPerPixel(PixelStorageMode psm)
	{
		switch (psm)
		{
		case C32:
		case Z32:
			return 32;
		case C24:
		case Z24:
			return 24;
		case C16:
		case C16S:
		case Z16:
		case Z16S:
			return 16;
		case P8:
		case P8H:
			return 8;
		case P4:
		case P4HH:
		case P4HL:
			return 4;
		default:
			break;
		}

		return 32;
	}

	constexpr bool IsDepth(PixelStorageMode psm)
	{
		switch (psm)
		{
		case Z16:
		case Z16S:
		case Z24:
		case Z32:
			return true;
		default:
			break;
		}

		return false;
	}

	constexpr bool IsColor(PixelStorageMode psm)
	{
		return !IsDepth(psm);
	}

	constexpr bool IsPaletted(PixelStorageMode psm)
	{
		switch (psm)
		{
		case P8:
		case P8H:
		case P4:
		case P4HL:
		case P4HH:
			return true;
		}

		return false;
	}

	template<usz BitCount>
	struct BitStorageHelper;

	template<>
	struct BitStorageHelper<4>
	{
		using Type = u8;
	};

	template<>
	struct BitStorageHelper<8>
	{
		using Type = u8;
	};

	template<>
	struct BitStorageHelper<16>
	{
		using Type = u16;
	};

	template<>
	struct BitStorageHelper<24>
	{
		using Type = u32;
	};

	template<>
	struct BitStorageHelper<32>
	{
		using Type = u32;
	};

	template<PixelStorageMode psm>
	struct PixelStorageTraits
	{
		// page extent, in units of pixels
		static constexpr Extent2D PageExtent();

		// block size in a page, in units of blocks
		static constexpr Extent2D BlockExtent();

		// column extent in a block, in units of pixels
		static constexpr Extent2D ColumnExtent();

		// block count in a page (always 32 for valid psm)
		static constexpr usz BlocksPerPage();

		// pixel count in a block
		static constexpr usz PixelsPerBlock();

		// pixel count in a page
		static constexpr usz PixelsPerPage();

		using BlockLookupTableT = LookupTable<u8, BlockExtent().x, BlockExtent().y>;
		using ColumnLookupTableT = LookupTable<u16, ColumnExtent().x, ColumnExtent().y>;
		using PageLookupTableT = std::array<LookupTable<u16, PageExtent().x, PageExtent().y>, BlocksPerPage()>;

		// calculates the column offset
		static constexpr usz ColumnId(const ColumnLookupTableT& table, u32 x, u32 y);

		// calculates the block offset
		static constexpr usz BlockId(const BlockLookupTableT& table, u32 x, u32 y);

		// calculates the page offset
		static constexpr usz PageId(u32 base, u32 bw, u32 x, u32 y);

		// sets up the lookup table which precomputes a bunch of math for us
		static constexpr void InitPageLookupTable(PageLookupTableT& table, const BlockLookupTableT& block_table, const ColumnLookupTableT& column_table);

		// gets a pixel address
		static constexpr u32 Address(const PageLookupTableT& table, u32 block, u32 bw, u32 x, u32 y);

		using PackedT = BitStorageHelper<BitsPerPixel(psm)>::Type;
		using UnapckedT = BitStorageHelper<UnpackedBitWidth(psm)>::Type;

		// returns a offset into a 32 bit word (P8H, P4HH, P4HL)
		static constexpr usz BitOffset();

		// writes the pixel
		static constexpr void Write(const PageLookupTableT& table, u8* data, u32 block, u32 bw, u32 x, u32 y, PackedT value);

		// reads the pixel
		static constexpr auto Read(const PageLookupTableT& table, const u8* data, u32 block, u32 bw, u32 x, u32 y, TexturePageCache* cache = nullptr) -> PackedT;

		static_assert(BlocksPerPage() == BLOCKS_PER_PAGE);
		static_assert(IsValidPsm(psm));
	};

	template<PixelStorageMode psm>
	constexpr Extent2D PixelStorageTraits<psm>::PageExtent()
	{
		switch (psm)
		{
		case C32:
		case Z32:
		case C24:
		case Z24:
		case P8H:
		case P4HL:
		case P4HH:
			return { 64, 32 };
		case C16:
		case C16S:
		case Z16:
		case Z16S:
			return { 64, 64 };
		case P8:
			return { 128, 64 };
		case P4:
			return { 128, 128 };
		}
	}

	template<PixelStorageMode psm>
	constexpr Extent2D PixelStorageTraits<psm>::BlockExtent()
	{
		switch (psm)
		{
		case C32:
		case C24:
		case P8H:
		case P4HL:
		case P4HH:
		case Z32:
		case Z24:
		case P8:
			return { 8, 4 };
		case C16:
		case C16S:
		case Z16:
		case Z16S:
		case P4:
			return { 4, 8 };
		default:
			break;
		}

		return { 0, 0 };
	}

	template<PixelStorageMode psm>
	constexpr Extent2D PixelStorageTraits<psm>::ColumnExtent()
	{
		switch (psm)
		{
		case C32:
		case Z32:
		case C24:
		case P8H:
		case P4HL:
		case P4HH:
			return { 8, 8 };
		case C16:
		case C16S:
		case Z16:
		case Z16S:
			return { 16, 8 };
		case P8:
			return { 16, 16 };
		case P4:
			return { 32, 16 };
		}

		return { 0, 0 };
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::BlocksPerPage()
	{
		const auto extent = BlockExtent();

		return static_cast<usz>(extent.x) * static_cast<usz>(extent.y);
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::PixelsPerBlock()
	{
		constexpr auto extent = ColumnExtent();

		return static_cast<usz>(extent.x) * extent.y;
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::PixelsPerPage()
	{
		constexpr auto extent = PageExtent();

		return static_cast<usz>(extent.x) * extent.y;
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::ColumnId(const ColumnLookupTableT& table, u32 x, u32 y)
	{
		constexpr auto extent = ColumnExtent();

		// wrap along the column extent
		y = y % extent.y;
		x = x % extent.x;

		return table[y][x];
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::BlockId(const BlockLookupTableT& table, u32 x, u32 y)
	{
		constexpr auto block_extent = BlockExtent();
		constexpr auto column_extent = ColumnExtent();

		y = (y / column_extent.y) % block_extent.y;
		x = (x / column_extent.x) % block_extent.x;

		return table[y][x];
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::PageId(u32 base, u32 bw, u32 x, u32 y)
	{
		constexpr auto page_extent = PageExtent();

		const u32 base_page = base / BlocksPerPage();
		const u32 row = (y / page_extent.y) * ((bw * 64) / page_extent.x); // T8 and T4 need a / 2 of bw
		const u32 col = x / page_extent.x;

		return static_cast<usz>(base_page) + row + col;
	}

	template<PixelStorageMode psm>
	constexpr void PixelStorageTraits<psm>::InitPageLookupTable(PageLookupTableT& table, const BlockLookupTableT& block_table, const ColumnLookupTableT& column_table)
	{
		constexpr auto page_extent = PageExtent();
		constexpr auto pixels_per_block = PixelsPerBlock();
		constexpr auto blocks_per_page = BlocksPerPage();

		for (usz block = 0; block < blocks_per_page; ++block)
		{
			for (usz y = 0; y < page_extent.y; ++y)
			{
				for (usz x = 0; x < page_extent.x; ++x)
				{
					table[block][y][x] = ((block + BlockId(block_table, x, y)) * PixelsPerBlock()) + ColumnId(column_table, x, y);
				}
			}
		}
	}

	template<PixelStorageMode psm>
	constexpr u32 PixelStorageTraits<psm>::Address(const PageLookupTableT& table, u32 block, u32 bw, u32 x, u32 y)
	{
		constexpr auto block_count = BlocksPerPage();
		constexpr auto page_extent = PageExtent();
		constexpr auto pixels_per_page = PixelsPerPage();

		const u32 page = PageId(block, bw, x, y);

		block = block % block_count;
		y = y % page_extent.y;
		x = x % page_extent.x;

		return (page * PixelsPerPage()) + table[block][y][x];
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::BitOffset()
	{
		switch (psm)
		{
		case P8H:
		case P4HL:
			return 24;
		case P4HH:
			return 28;
		default:
			break;
		}

		return 0;
	}

	template<PixelStorageMode psm>
	constexpr void PixelStorageTraits<psm>::Write(const PageLookupTableT& table, u8* data, u32 block, u32 bw, u32 x, u32 y, PackedT value)
	{
		const u32 pixel_addr = Address(table, block, bw, x, y);
		const u32 bits = pixel_addr * UnpackedBitWidth(psm) + BitOffset();
		const u32 byte_addr = (bits / 8) & (MEMORY_SIZE - sizeof(PackedT));
		const u32 shift = bits % 8;

		u8* ptr = &data[byte_addr];

		PackedT old;
		std::memcpy(&old, ptr, sizeof(PackedT));

		switch (psm)
		{
		case C32:
		case Z32:
		case C16:
		case C16S:
		case Z16:
		case Z16S:
		case P8:
		case P8H:
			std::memcpy(ptr, &value, sizeof(PackedT));
			break;
		case C24:
		case Z24:
			// RMW
			value = (old & 0xFF000000) | (value & 0x00FFFFFF);
			std::memcpy(ptr, &value, sizeof(PackedT));
			break;
		case P4:
		case P4HL:
		case P4HH:
			// RMW
			value = (old &~(0x0F << shift)) | ((value & 0x0F) << shift);
			std::memcpy(ptr, &value, sizeof(PackedT));
			break;
		default:
			break;
		}
	}

	template<PixelStorageMode psm>
	constexpr auto PixelStorageTraits<psm>::Read(const PageLookupTableT& table, const u8* data, u32 block, u32 bw, u32 x, u32 y, TexturePageCache* cache) -> PackedT
	{
		const u32 pixel_addr = Address(table, block, bw, x, y);
		const u32 bits = pixel_addr * UnpackedBitWidth(psm) + BitOffset();
		const u32 byte_addr = (bits / 8) & (MEMORY_SIZE - sizeof(PackedT));
		const u32 shift = bits % 8;

		const u8* source = cache ? cache->Resolve(data, byte_addr) : data + byte_addr;
		PackedT v;
		std::memcpy(&v, source, sizeof(PackedT));

		switch (psm)
		{
		case C32:
		case Z32:
		case C16:
		case C16S:
		case Z16:
		case Z16S:
		case P8:
		case P8H:
			return v;
		case C24:
		case Z24:
			return v & 0x00FFFFFF;
		case P4:
		case P4HL:
		case P4HH:
			return (v >> shift) & 0x0F;
		default:
			break;
		}

		return static_cast<PackedT>(0xFFFF00FFu);
	}

	void InitLookupTables();

    // Shares swizzle, VRAM wrapping, and lane extraction with the direct reads.
    u32 ReadTexture(TexturePageCache& cache, const u8* data, u32 psm, u32 bp, u32 bw, u32 x, u32 y);

    // ReadTexture with the format resolved once, for samplers that fetch many texels of one texture.
    TextureFetchFn TextureFetcher(u32 psm);

    // TextureFetcher for the 2x2 texels of a bilinear sample.
    TextureQuadFetchFn TextureQuadFetcher(u32 psm);

    // Byte offset of a colour or depth pixel, so a read-modify-write addresses it once.
    // Null for formats that are not drawable targets.
    using PixelOffsetFn = u32 (*)(u32 bp, u32 bw, u32 x, u32 y);
    PixelOffsetFn TargetPixelOffset(u32 psm);

    // Page tables of the drawable targets (filled by InitLookupTables).
    extern PixelStorageTraits<C32>::PageLookupTableT PageTableC32;
    extern PixelStorageTraits<Z32>::PageLookupTableT PageTableZ32;
    extern PixelStorageTraits<C16>::PageLookupTableT PageTableC16;
    extern PixelStorageTraits<C16S>::PageLookupTableT PageTableC16S;
    extern PixelStorageTraits<Z16>::PageLookupTableT PageTableZ16;
    extern PixelStorageTraits<Z16S>::PageLookupTableT PageTableZ16S;

    // What TargetPixelOffset(psm) returns, for a format known at compile time, so the rasterizer's
    // per-pixel addressing inlines instead of going through a function pointer.
    template <PixelStorageMode psm>
    inline u32 TargetOffset(u32 bp, u32 bw, u32 x, u32 y)
    {
        using Traits = PixelStorageTraits<psm>;
        const auto &table = []() -> const typename Traits::PageLookupTableT &
        {
            if constexpr (psm == C32 || psm == C24)
                return PageTableC32;
            else if constexpr (psm == Z32 || psm == Z24)
                return PageTableZ32;
            else if constexpr (psm == C16)
                return PageTableC16;
            else if constexpr (psm == C16S)
                return PageTableC16S;
            else if constexpr (psm == Z16)
                return PageTableZ16;
            else
                return PageTableZ16S;
        }();
        const u32 pixel_addr = Traits::Address(table, bp, bw, x, y);
        const u32 bits = pixel_addr * UnpackedBitWidth(psm) + Traits::BitOffset();
        return (bits / 8) & (MEMORY_SIZE - sizeof(typename Traits::PackedT));
    }

	void WriteCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteP8(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteP4(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteNull(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	u32 ReadCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadP8(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadP4(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadNull(u8* data, u32 bp, u32 bw, u32 x, u32 y);
}
----- END FILE -----



----- FILE: ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp -----
#include <array>

#include "runtime/gs/ps2_gs_memory.h"

namespace GSMem
{
    using C32Traits  = PixelStorageTraits<C32>;
    using Z32Traits  = PixelStorageTraits<Z32>;
    using C16Traits  = PixelStorageTraits<C16>;
    using C16STraits = PixelStorageTraits<C16S>;
    using Z16Traits  = PixelStorageTraits<Z16>;
    using Z16STraits = PixelStorageTraits<Z16S>;
    using P8Traits   = PixelStorageTraits<P8>;
    using P4Traits   = PixelStorageTraits<P4>;

    using C32PageLookupTable    = C32Traits::PageLookupTableT;
    using C32BlockLookupTableT  = C32Traits::BlockLookupTableT;
    using Z32PageLookupTableT = Z32Traits::PageLookupTableT;
    using Z32BlockLookupTableT = Z32Traits::BlockLookupTableT;

    // column table is shared
    using C32ColumnLookupTableT = C32Traits::ColumnLookupTableT;

    using C16PageLookupTable   = C16Traits::PageLookupTableT;
    using C16BlockLookupTable  = C16Traits::BlockLookupTableT;
    using Z16PageLookupTable   = Z16Traits::PageLookupTableT;
    using Z16BlockLookupTable  = Z16Traits::BlockLookupTableT;

    using C16SPageLookupTable  = C16STraits::PageLookupTableT;
    using C16SBlockLookupTable = C16STraits::BlockLookupTableT;
    using Z16SPageLookupTable  = Z16STraits::PageLookupTableT;
    using Z16SBlockLookupTable = Z16STraits::BlockLookupTableT;

    // column table is shared
    using C16ColumnLookupTable = C16Traits::ColumnLookupTableT;

    using P8PageLookupTable   = P8Traits::PageLookupTableT;
    using P8BlockLookupTable  = P8Traits::BlockLookupTableT;
    using P8ColumnLookupTable = P8Traits::ColumnLookupTableT;

    using P4PageLookupTable   = P4Traits::PageLookupTableT;
    using P4BlockLookupTable  = P4Traits::BlockLookupTableT;
    using P4ColumnLookupTable = P4Traits::ColumnLookupTableT;

    static constexpr C32BlockLookupTableT BlockTableC32
    {{
        {  0,  1,  4,  5, 16, 17, 20, 21 },
        {  2,  3,  6,  7, 18, 19, 22, 23 },
        {  8,  9, 12, 13, 24, 25, 28, 29 },
        { 10, 11, 14, 15, 26, 27, 30, 31 }
    }};

    static constexpr Z32BlockLookupTableT BlockTableZ32
    {{
        { 24, 25, 28, 29,  8,  9, 12, 13 },
        { 26, 27, 30, 31, 10, 11, 14, 15 },
        { 16, 17, 20, 21,  0,  1,  4,  5 },
        { 18, 19, 22, 23,  2,  3,  6,  7 }
    }};

    static constexpr C16BlockLookupTable BlockTableC16
    {{
        {  0,  2,  8, 10 },
        {  1,  3,  9, 11 },
        {  4,  6, 12, 14 },
        {  5,  7, 13, 15 },
        { 16, 18, 24, 26 },
        { 17, 19, 25, 27 },
        { 20, 22, 28, 30 },
        { 21, 23, 29, 31 }
    }};

    static constexpr C16SBlockLookupTable BlockTableC16S
    {{
        {  0,  2, 16, 18 },
        {  1,  3, 17, 19 },
        {  8, 10, 24, 26 },
        {  9, 11, 25, 27 },
        {  4,  6, 20, 22 },
        {  5,  7, 21, 23 },
        { 12, 14, 28, 30 },
        { 13, 15, 29, 31 }
    }};

    static constexpr Z16BlockLookupTable BlockTableZ16
    {{
        { 24, 26, 16, 18 },
        { 25, 27, 17, 19 },
        { 28, 30, 20, 22 },
        { 29, 31, 21, 23 },
        {  8, 10,  0,  2 },
        {  9, 11,  1,  3 },
        { 12, 14,  4,  6 },
        { 13, 15,  5,  7 }
    }};

    static constexpr Z16SBlockLookupTable BlockTableZ16S
    {{
        { 24, 26,  8, 10 },
        { 25, 27,  9, 11 },
        { 16, 18,  0,  2 },
        { 17, 19,  1,  3 },
        { 28, 30, 12, 14 },
        { 29, 31, 13, 15 },
        { 20, 22,  4,  6 },
        { 21, 23,  5,  7 }
    }};

    static constexpr P8BlockLookupTable BlockTableP8
    {{
        {  0,  1,  4,  5, 16, 17, 20, 21},
        {  2,  3,  6,  7, 18, 19, 22, 23},
        {  8,  9, 12, 13, 24, 25, 28, 29},
        { 10, 11, 14, 15, 26, 27, 30, 31}
    }};

    static constexpr P4BlockLookupTable BlockTableP4
    {{
        {  0,  2,  8, 10 },
        {  1,  3,  9, 11 },
        {  4,  6, 12, 14 },
        {  5,  7, 13, 15 },
        { 16, 18, 24, 26 },
        { 17, 19, 25, 27 },
        { 20, 22, 28, 30 },
        { 21, 23, 29, 31 }
    }};

    // column layout is shared between c32 and z32
    static constexpr C32ColumnLookupTableT ColumnTable32
    {{
        {  0,  1,  4,  5,  8,  9, 12, 13 },
        {  2,  3,  6,  7, 10, 11, 14, 15 },
        { 16, 17, 20, 21, 24, 25, 28, 29 },
        { 18, 19, 22, 23, 26, 27, 30, 31 },
        { 32, 33, 36, 37, 40, 41, 44, 45 },
        { 34, 35, 38, 39, 42, 43, 46, 47 },
        { 48, 49, 52, 53, 56, 57, 60, 61 },
        { 50, 51, 54, 55, 58, 59, 62, 63 },
    }};

    static constexpr C16ColumnLookupTable ColumnTable16
    {{
        {   0,   2,   8,  10,  16,  18,  24,  26,   1,   3,   9,  11,  17,  19,  25,  27 },
        {   4,   6,  12,  14,  20,  22,  28,  30,   5,   7,  13,  15,  21,  23,  29,  31 },
        {  32,  34,  40,  42,  48,  50,  56,  58,  33,  35,  41,  43,  49,  51,  57,  59 },
        {  36,  38,  44,  46,  52,  54,  60,  62,  37,  39,  45,  47,  53,  55,  61,  63 },
        {  64,  66,  72,  74,  80,  82,  88,  90,  65,  67,  73,  75,  81,  83,  89,  91 },
        {  68,  70,  76,  78,  84,  86,  92,  94,  69,  71,  77,  79,  85,  87,  93,  95 },
        {  96,  98, 104, 106, 112, 114, 120, 122,  97,  99, 105, 107, 113, 115, 121, 123 },
        { 100, 102, 108, 110, 116, 118, 124, 126, 101, 103, 109, 111, 117, 119, 125, 127 }
    }};

    static constexpr P8ColumnLookupTable ColumnTable8
    {{
        {   0,   4,  16,  20,  32,  36,  48,  52,   2,   6,  18,  22,  34,  38,  50,  54 },
        {   8,  12,  24,  28,  40,  44,  56,  60,  10,  14,  26,  30,  42,  46,  58,  62 },
        {  33,  37,  49,  53,   1,   5,  17,  21,  35,  39,  51,  55,   3,   7,  19,  23 },
        {  41,  45,  57,  61,   9,  13,  25,  29,  43,  47,  59,  63,  11,  15,  27,  31 },
        {  96, 100, 112, 116,  64,  68,  80,  84,  98, 102, 114, 118,  66,  70,  82,  86 },
        { 104, 108, 120, 124,  72,  76,  88,  92, 106, 110, 122, 126,  74,  78,  90,  94 },
        {  65,  69,  81,  85,  97, 101, 113, 117,  67,  71,  83,  87,  99, 103, 115, 119 },
        {  73,  77,  89,  93, 105, 109, 121, 125,  75,  79,  91,  95, 107, 111, 123, 127 },
        { 128, 132, 144, 148, 160, 164, 176, 180, 130, 134, 146, 150, 162, 166, 178, 182 },
        { 136, 140, 152, 156, 168, 172, 184, 188, 138, 142, 154, 158, 170, 174, 186, 190 },
        { 161, 165, 177, 181, 129, 133, 145, 149, 163, 167, 179, 183, 131, 135, 147, 151 },
        { 169, 173, 185, 189, 137, 141, 153, 157, 171, 175, 187, 191, 139, 143, 155, 159 },
        { 224, 228, 240, 244, 192, 196, 208, 212, 226, 230, 242, 246, 194, 198, 210, 214 },
        { 232, 236, 248, 252, 200, 204, 216, 220, 234, 238, 250, 254, 202, 206, 218, 222 },
        { 193, 197, 209, 213, 225, 229, 241, 245, 195, 199, 211, 215, 227, 231, 243, 247 },
        { 201, 205, 217, 221, 233, 237, 249, 253, 203, 207, 219, 223, 235, 239, 251, 255 }
    }};

    static constexpr P4ColumnLookupTable ColumnTable4
    {{
        {   0,   8,  32,  40,  64,  72,  96, 104,   2,  10,  34,  42,  66,  74,  98, 106,   4,  12,  36,  44,  68,  76, 100, 108,   6,  14,  38,  46,  70,  78, 102, 110 },
        {  16,  24,  48,  56,  80,  88, 112, 120,  18,  26,  50,  58,  82,  90, 114, 122,  20,  28,  52,  60,  84,  92, 116, 124,  22,  30,  54,  62,  86,  94, 118, 126 },
        {  65,  73,  97, 105,   1,   9,  33,  41,  67,  75,  99, 107,   3,  11,  35,  43,  69,  77, 101, 109,   5,  13,  37,  45,  71,  79, 103, 111,   7,  15,  39,  47 },
        {  81,  89, 113, 121,  17,  25,  49,  57,  83,  91, 115, 123,  19,  27,  51,  59,  85,  93, 117, 125,  21,  29,  53,  61,  87,  95, 119, 127,  23,  31,  55,  63 },
        { 192, 200, 224, 232, 128, 136, 160, 168, 194, 202, 226, 234, 130, 138, 162, 170, 196, 204, 228, 236, 132, 140, 164, 172, 198, 206, 230, 238, 134, 142, 166, 174 },
        { 208, 216, 240, 248, 144, 152, 176, 184, 210, 218, 242, 250, 146, 154, 178, 186, 212, 220, 244, 252, 148, 156, 180, 188, 214, 222, 246, 254, 150, 158, 182, 190 },
        { 129, 137, 161, 169, 193, 201, 225, 233, 131, 139, 163, 171, 195, 203, 227, 235, 133, 141, 165, 173, 197, 205, 229, 237, 135, 143, 167, 175, 199, 207, 231, 239 },
        { 145, 153, 177, 185, 209, 217, 241, 249, 147, 155, 179, 187, 211, 219, 243, 251, 149, 157, 181, 189, 213, 221, 245, 253, 151, 159, 183, 191, 215, 223, 247, 255 },
        { 256, 264, 288, 296, 320, 328, 352, 360, 258, 266, 290, 298, 322, 330, 354, 362, 260, 268, 292, 300, 324, 332, 356, 364, 262, 270, 294, 302, 326, 334, 358, 366 },
        { 272, 280, 304, 312, 336, 344, 368, 376, 274, 282, 306, 314, 338, 346, 370, 378, 276, 284, 308, 316, 340, 348, 372, 380, 278, 286, 310, 318, 342, 350, 374, 382 },
        { 321, 329, 353, 361, 257, 265, 289, 297, 323, 331, 355, 363, 259, 267, 291, 299, 325, 333, 357, 365, 261, 269, 293, 301, 327, 335, 359, 367, 263, 271, 295, 303 },
        { 337, 345, 369, 377, 273, 281, 305, 313, 339, 347, 371, 379, 275, 283, 307, 315, 341, 349, 373, 381, 277, 285, 309, 317, 343, 351, 375, 383, 279, 287, 311, 319 },
        { 448, 456, 480, 488, 384, 392, 416, 424, 450, 458, 482, 490, 386, 394, 418, 426, 452, 460, 484, 492, 388, 396, 420, 428, 454, 462, 486, 494, 390, 398, 422, 430 },
        { 464, 472, 496, 504, 400, 408, 432, 440, 466, 474, 498, 506, 402, 410, 434, 442, 468, 476, 500, 508, 404, 412, 436, 444, 470, 478, 502, 510, 406, 414, 438, 446 },
        { 385, 393, 417, 425, 449, 457, 481, 489, 387, 395, 419, 427, 451, 459, 483, 491, 389, 397, 421, 429, 453, 461, 485, 493, 391, 399, 423, 431, 455, 463, 487, 495 },
        { 401, 409, 433, 441, 465, 473, 497, 505, 403, 411, 435, 443, 467, 475, 499, 507, 405, 413, 437, 445, 469, 477, 501, 509, 407, 415, 439, 447, 471, 479, 503, 511 },
    }};

    // this is going to be massive (an entire page of addess lookups)
    C32PageLookupTable  PageTableC32{ };
    Z32PageLookupTableT PageTableZ32{ };
    C16PageLookupTable  PageTableC16{ };
    C16SPageLookupTable PageTableC16S{ };
    Z16PageLookupTable  PageTableZ16{ };
    Z16SPageLookupTable PageTableZ16S{ };
    static P8PageLookupTable   PageTableP8{ };
    static P4PageLookupTable   PageTableP4{ };

    void InitLookupTables()
    {
        // 32 bit
        PixelStorageTraits<C32>::InitPageLookupTable(PageTableC32, BlockTableC32, ColumnTable32);
        PixelStorageTraits<Z32>::InitPageLookupTable(PageTableZ32, BlockTableZ32, ColumnTable32);

        // 16 bit
        PixelStorageTraits<C16>::InitPageLookupTable(PageTableC16, BlockTableC16, ColumnTable16);
        PixelStorageTraits<C16S>::InitPageLookupTable(PageTableC16S, BlockTableC16S, ColumnTable16);
        PixelStorageTraits<Z16>::InitPageLookupTable(PageTableZ16, BlockTableZ16, ColumnTable16);
        PixelStorageTraits<Z16S>::InitPageLookupTable(PageTableZ16S, BlockTableZ16S, ColumnTable16);

        // 8 bit
        PixelStorageTraits<P8>::InitPageLookupTable(PageTableP8, BlockTableP8, ColumnTable8);

        // 4 bit
        PixelStorageTraits<P4>::InitPageLookupTable(PageTableP4, BlockTableP4, ColumnTable4);
    }

    u32 ReadTexture(TexturePageCache& cache, const u8* data, u32 psm, u32 bp, u32 bw, u32 x, u32 y)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return PixelStorageTraits<C32>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case C24:
            return PixelStorageTraits<C24>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case C16:
            return PixelStorageTraits<C16>::Read(PageTableC16, data, bp, bw, x, y, &cache);
        case C16S:
            return PixelStorageTraits<C16S>::Read(PageTableC16S, data, bp, bw, x, y, &cache);
        case P8:
            return PixelStorageTraits<P8>::Read(PageTableP8, data, bp, bw, x, y, &cache);
        case P4:
            return PixelStorageTraits<P4>::Read(PageTableP4, data, bp, bw, x, y, &cache);
        case P8H:
            return PixelStorageTraits<P8H>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case P4HL:
            return PixelStorageTraits<P4HL>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case P4HH:
            return PixelStorageTraits<P4HH>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case Z32:
            return PixelStorageTraits<Z32>::Read(PageTableZ32, data, bp, bw, x, y, &cache);
        case Z24:
            return PixelStorageTraits<Z24>::Read(PageTableZ32, data, bp, bw, x, y, &cache);
        case Z16:
            return PixelStorageTraits<Z16>::Read(PageTableZ16, data, bp, bw, x, y, &cache);
        case Z16S:
            return PixelStorageTraits<Z16S>::Read(PageTableZ16S, data, bp, bw, x, y, &cache);
        default:
            return 0u;
        }
    }

    namespace
    {
        template <PixelStorageMode psm, const auto& table>
        PS2_FLATTEN u32 FetchTexel(TexturePageCache& cache, const u8* data, u32 bp, u32 bw, u32 x, u32 y)
        {
            return PixelStorageTraits<psm>::Read(table, data, bp, bw, x, y, &cache);
        }

        // The address arithmetic of PixelStorageTraits::Read/Write, without the access.
        template <PixelStorageMode psm, const auto& table>
        u32 PixelOffset(u32 bp, u32 bw, u32 x, u32 y)
        {
            using Traits = PixelStorageTraits<psm>;
            const u32 pixel_addr = Traits::Address(table, bp, bw, x, y);
            const u32 bits = pixel_addr * UnpackedBitWidth(psm) + Traits::BitOffset();
            return (bits / 8) & (MEMORY_SIZE - sizeof(typename Traits::PackedT));
        }

        u32 FetchNothing(TexturePageCache&, const u8*, u32, u32, u32, u32)
        {
            return 0u;
        }

        template <PixelStorageMode psm, const auto& table>
        PS2_FLATTEN void FetchQuad(TexturePageCache& cache, const u8* data, u32 bp, u32 bw, u32 u0, u32 u1, u32 v0, u32 v1, u32* out)
        {
            using Traits = PixelStorageTraits<psm>;
            constexpr Extent2D extent = Traits::PageExtent();
            const u32 x = u0 % extent.x;
            const u32 y = v0 % extent.y;
            if (u1 == u0 + 1u && v1 == v0 + 1u && x + 1u < extent.x && y + 1u < extent.y)
            {
                // Neighbours within one page tile share the page lookup; a base pointer that is not page
                // aligned can still spread them over two 8 KB pages, so check before resolving once.
                const auto& block = table[bp % Traits::BlocksPerPage()];
                const u32 page = static_cast<u32>(Traits::PageId(bp, bw, u0, v0)) * static_cast<u32>(Traits::PixelsPerPage());
                const u32 addresses[4] = {page + block[y][x], page + block[y][x + 1u], page + block[y + 1u][x], page + block[y + 1u][x + 1u]};
                u32 bits[4];
                u32 bytes[4];
                for (int i = 0; i < 4; ++i)
                {
                    bits[i] = static_cast<u32>(addresses[i] * UnpackedBitWidth(psm) + Traits::BitOffset());
                    bytes[i] = (bits[i] / 8) & (MEMORY_SIZE - sizeof(typename Traits::PackedT));
                }
                const u32 page0 = bytes[0] / TexturePageCache::kPageSize;
                if (bytes[1] / TexturePageCache::kPageSize == page0 && bytes[2] / TexturePageCache::kPageSize == page0 &&
                    bytes[3] / TexturePageCache::kPageSize == page0)
                {
                    // The other three reads would hit the page without changing anything but the recorded reads.
                    const u8* pageBytes = cache.Resolve(data, bytes[0]) - (bytes[0] % TexturePageCache::kPageSize);
                    cache.ResolveAgain(3u);
                    for (int i = 0; i < 4; ++i)
                    {
                        typename Traits::PackedT v;
                        std::memcpy(&v, pageBytes + (bytes[i] % TexturePageCache::kPageSize), sizeof(v));
                        switch (psm)
                        {
                        case C24:
                        case Z24:
                            out[i] = v & 0x00FFFFFFu;
                            break;
                        case P4:
                        case P4HL:
                        case P4HH:
                            out[i] = (v >> (bits[i] % 8)) & 0x0Fu;
                            break;
                        default:
                            out[i] = v;
                            break;
                        }
                    }
                    return;
                }
            }
            out[0] = Traits::Read(table, data, bp, bw, u0, v0, &cache);
            out[1] = Traits::Read(table, data, bp, bw, u1, v0, &cache);
            out[2] = Traits::Read(table, data, bp, bw, u0, v1, &cache);
            out[3] = Traits::Read(table, data, bp, bw, u1, v1, &cache);
        }

        void FetchNoQuad(TexturePageCache&, const u8*, u32, u32, u32, u32, u32, u32, u32* out)
        {
            out[0] = out[1] = out[2] = out[3] = 0u;
        }
    }

    TextureFetchFn TextureFetcher(u32 psm)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return FetchTexel<C32, PageTableC32>;
        case C24:
            return FetchTexel<C24, PageTableC32>;
        case C16:
            return FetchTexel<C16, PageTableC16>;
        case C16S:
            return FetchTexel<C16S, PageTableC16S>;
        case P8:
            return FetchTexel<P8, PageTableP8>;
        case P4:
            return FetchTexel<P4, PageTableP4>;
        case P8H:
            return FetchTexel<P8H, PageTableC32>;
        case P4HL:
            return FetchTexel<P4HL, PageTableC32>;
        case P4HH:
            return FetchTexel<P4HH, PageTableC32>;
        case Z32:
            return FetchTexel<Z32, PageTableZ32>;
        case Z24:
            return FetchTexel<Z24, PageTableZ32>;
        case Z16:
            return FetchTexel<Z16, PageTableZ16>;
        case Z16S:
            return FetchTexel<Z16S, PageTableZ16S>;
        default:
            return FetchNothing;
        }
    }

    TextureQuadFetchFn TextureQuadFetcher(u32 psm)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return FetchQuad<C32, PageTableC32>;
        case C24:
            return FetchQuad<C24, PageTableC32>;
        case C16:
            return FetchQuad<C16, PageTableC16>;
        case C16S:
            return FetchQuad<C16S, PageTableC16S>;
        case P8:
            return FetchQuad<P8, PageTableP8>;
        case P4:
            return FetchQuad<P4, PageTableP4>;
        case P8H:
            return FetchQuad<P8H, PageTableC32>;
        case P4HL:
            return FetchQuad<P4HL, PageTableC32>;
        case P4HH:
            return FetchQuad<P4HH, PageTableC32>;
        case Z32:
            return FetchQuad<Z32, PageTableZ32>;
        case Z24:
            return FetchQuad<Z24, PageTableZ32>;
        case Z16:
            return FetchQuad<Z16, PageTableZ16>;
        case Z16S:
            return FetchQuad<Z16S, PageTableZ16S>;
        default:
            return FetchNoQuad;
        }
    }

    PixelOffsetFn TargetPixelOffset(u32 psm)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return PixelOffset<C32, PageTableC32>;
        case C24:
            return PixelOffset<C24, PageTableC32>;
        case C16:
            return PixelOffset<C16, PageTableC16>;
        case C16S:
            return PixelOffset<C16S, PageTableC16S>;
        case Z32:
            return PixelOffset<Z32, PageTableZ32>;
        case Z24:
            return PixelOffset<Z24, PageTableZ32>;
        case Z16:
            return PixelOffset<Z16, PageTableZ16>;
        case Z16S:
            return PixelOffset<Z16S, PageTableZ16S>;
        default:
            return nullptr;
        }
    }

    void WriteCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C32>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C24>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z32>::Write(PageTableZ32, data, bp, bw, x, y, value);
    }

    void WriteZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z24>::Write(PageTableZ32, data, bp, bw, x, y, value);
    }

    void WriteCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C16>::Write(PageTableC16, data, bp, bw, x, y, value);
    }

    void WriteCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C16S>::Write(PageTableC16S, data, bp, bw, x, y, value);
    }

    void WriteZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z16>::Write(PageTableZ16, data, bp, bw, x, y, value);
    }

    void WriteZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z16S>::Write(PageTableZ16S, data, bp, bw, x, y, value);
    }

    void WriteP8(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P8>::Write(PageTableP8, data, bp, bw, x, y, value);
    }

    void WriteP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P8H>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteP4(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P4>::Write(PageTableP4, data, bp, bw, x, y, value);
    }

    void WriteP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P4HL>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P4HH>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteNull(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
    }

    u32 ReadCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C32>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z32>::Read(PageTableZ32, data, bp, bw, x, y);
    }

    u32 ReadCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C24>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z24>::Read(PageTableZ32, data, bp, bw, x, y);
    }

    u32 ReadCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C16>::Read(PageTableC16, data, bp, bw, x, y);
    }

    u32 ReadCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C16S>::Read(PageTableC16S, data, bp, bw, x, y);
    }

    u32 ReadZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z16>::Read(PageTableZ16, data, bp, bw, x, y);
    }

    u32 ReadZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z16S>::Read(PageTableZ16S, data, bp, bw, x, y);
    }

    u32 ReadP8(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P8>::Read(PageTableP8, data, bp, bw, x, y);
    }

    u32 ReadP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P8H>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadP4(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P4>::Read(PageTableP4, data, bp, bw, x, y);
    }

    u32 ReadP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P4HL>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P4HH>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadNull(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return 0;
    }
}



----- END FILE -----



----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h -----
#ifndef PS2_GS_PSMCT32_H
#define PS2_GS_PSMCT32_H

#include <cstdint>

namespace GSPSMCT32
{

    static constexpr uint8_t blockTable32[4][8] = {
        {0, 1, 4, 5, 16, 17, 20, 21},
        {2, 3, 6, 7, 18, 19, 22, 23},
        {8, 9, 12, 13, 24, 25, 28, 29},
        {10, 11, 14, 15, 26, 27, 30, 31},
    };

    static constexpr uint8_t columnTable32[8][8] = {
        {0, 1, 4, 5, 8, 9, 12, 13},
        {2, 3, 6, 7, 10, 11, 14, 15},
        {16, 17, 20, 21, 24, 25, 28, 29},
        {18, 19, 22, 23, 26, 27, 30, 31},
        {32, 33, 36, 37, 40, 41, 44, 45},
        {34, 35, 38, 39, 42, 43, 46, 47},
        {48, 49, 52, 53, 56, 57, 60, 61},
        {50, 51, 54, 55, 58, 59, 62, 63},
    };

    inline uint32_t addrPSMCT32(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        const uint32_t pagesPerRow = (width != 0u) ? width : 1u;
        const uint32_t page = (block >> 5u) + (y >> 5u) * pagesPerRow + (x >> 6u);
        const uint32_t blockId = (block & 0x1Fu) + blockTable32[(y >> 3u) & 3u][(x >> 3u) & 7u];
        const uint32_t pageOffset = (blockId >> 5u) << 13u;
        const uint32_t localBlock = blockId & 0x1Fu;
        return (page << 13u) + pageOffset + localBlock * 256u +
               static_cast<uint32_t>(columnTable32[y & 0x7u][x & 0x7u]) * 4u;
    }

}

#endif

----- END FILE -----



----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h -----
#ifndef PS2_GS_PSMCT16_H
#define PS2_GS_PSMCT16_H

#include <cstdint>

namespace GSPSMCT16
{

    static constexpr uint8_t blockTable16[8][4] = {
        {0, 2, 8, 10},
        {1, 3, 9, 11},
        {4, 6, 12, 14},
        {5, 7, 13, 15},
        {16, 18, 24, 26},
        {17, 19, 25, 27},
        {20, 22, 28, 30},
        {21, 23, 29, 31},
    };

    static constexpr uint8_t blockTable16S[8][4] = {
        {0, 2, 16, 18},
        {1, 3, 17, 19},
        {8, 10, 24, 26},
        {9, 11, 25, 27},
        {4, 6, 20, 22},
        {5, 7, 21, 23},
        {12, 14, 28, 30},
        {13, 15, 29, 31},
    };

    static constexpr uint8_t blockTableZ16[8][4] = {
        {24, 26, 16, 18},
        {25, 27, 17, 19},
        {28, 30, 20, 22},
        {29, 31, 21, 23},
        {8, 10, 0, 2},
        {9, 11, 1, 3},
        {12, 14, 4, 6},
        {13, 15, 5, 7},
    };

    static constexpr uint8_t blockTableZ16S[8][4] = {
        {24, 26, 8, 10},
        {25, 27, 9, 11},
        {16, 18, 0, 2},
        {17, 19, 1, 3},
        {28, 30, 12, 14},
        {29, 31, 13, 15},
        {20, 22, 4, 6},
        {21, 23, 5, 7},
    };

    static constexpr uint8_t columnTable16[2][16] = {
        {0, 2, 8, 10, 16, 18, 24, 26, 1, 3, 9, 11, 17, 19, 25, 27},
        {4, 6, 12, 14, 20, 22, 28, 30, 5, 7, 13, 15, 21, 23, 29, 31},
    };

    inline uint32_t addrPSMCT16Like(uint32_t block,
                                    uint32_t width,
                                    uint32_t x,
                                    uint32_t y,
                                    const uint8_t (&blockTable)[8][4])
    {
        const uint32_t pagesPerRow = (width != 0u) ? width : 1u;
        const uint32_t page = (block >> 5u) + (y >> 6u) * pagesPerRow + (x >> 6u);
        const uint32_t blockId = (block & 0x1Fu) + blockTable[(y >> 3u) & 0x7u][(x >> 4u) & 0x3u];
        const uint32_t pageOffset = (blockId >> 5u) << 13u;
        const uint32_t localBlock = blockId & 0x1Fu;
        const uint32_t columnOffset = ((y >> 1u) & 0x3u) * 64u;
        return (page << 13u) + pageOffset + localBlock * 256u + columnOffset +
               static_cast<uint32_t>(columnTable16[y & 0x1u][x & 0x0Fu]) * 2u;
    }

    inline uint32_t addrPSMCT16(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTable16);
    }

    inline uint32_t addrPSMCT16S(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTable16S);
    }

    inline uint32_t addrPSMZ16(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTableZ16);
    }

    inline uint32_t addrPSMZ16S(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTableZ16S);
    }

}

#endif

----- END FILE -----



----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_psmt8.h -----
#ifndef PS2_GS_PSMT8_H
#define PS2_GS_PSMT8_H

#include <cstdint>

namespace GSPSMT8
{

    static constexpr uint8_t blockTable8[4][8] = {
        {0, 1, 4, 5, 16, 17, 20, 21},
        {2, 3, 6, 7, 18, 19, 22, 23},
        {8, 9, 12, 13, 24, 25, 28, 29},
        {10, 11, 14, 15, 26, 27, 30, 31},
    };

    static constexpr uint8_t columnTable8[16][16] = {
        {0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54},
        {8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62},
        {33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23},
        {41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31},
        {96, 100, 112, 116, 64, 68, 80, 84, 98, 102, 114, 118, 66, 70, 82, 86},
        {104, 108, 120, 124, 72, 76, 88, 92, 106, 110, 122, 126, 74, 78, 90, 94},
        {65, 69, 81, 85, 97, 101, 113, 117, 67, 71, 83, 87, 99, 103, 115, 119},
        {73, 77, 89, 93, 105, 109, 121, 125, 75, 79, 91, 95, 107, 111, 123, 127},
        {128, 132, 144, 148, 160, 164, 176, 180, 130, 134, 146, 150, 162, 166, 178, 182},
        {136, 140, 152, 156, 168, 172, 184, 188, 138, 142, 154, 158, 170, 174, 186, 190},
        {161, 165, 177, 181, 129, 133, 145, 149, 163, 167, 179, 183, 131, 135, 147, 151},
        {169, 173, 185, 189, 137, 141, 153, 157, 171, 175, 187, 191, 139, 143, 155, 159},
        {224, 228, 240, 244, 192, 196, 208, 212, 226, 230, 242, 246, 194, 198, 210, 214},
        {232, 236, 248, 252, 200, 204, 216, 220, 234, 238, 250, 254, 202, 206, 218, 222},
        {193, 197, 209, 213, 225, 229, 241, 245, 195, 199, 211, 215, 227, 231, 243, 247},
        {201, 205, 217, 221, 233, 237, 249, 253, 203, 207, 219, 223, 235, 239, 251, 255},
    };

    inline uint32_t addrPSMT8(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        const uint32_t pagesPerRow = ((width >> 1u) != 0u) ? (width >> 1u) : 1u;
        const uint32_t page = (block >> 5u) + (y >> 6u) * pagesPerRow + (x >> 7u);
        const uint32_t blockId = (block & 0x1Fu) + blockTable8[(y >> 4) & 3u][(x >> 4) & 7u];
        const uint32_t pageOffset = (blockId >> 5u) << 13u;
        const uint32_t localBlock = blockId & 0x1Fu;
        return (page << 13u) + pageOffset + localBlock * 256u + columnTable8[y & 0x0Fu][x & 0x0Fu];
    }

}

#endif

----- END FILE -----



----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_psmt4.h -----
#ifndef PS2_GS_PSMT4_H
#define PS2_GS_PSMT4_H

#include <cstdint>

namespace GSPSMT4
{

    static constexpr uint8_t blockTable4[8][4] = {
        {0, 2, 8, 10},
        {1, 3, 9, 11},
        {4, 6, 12, 14},
        {5, 7, 13, 15},
        {16, 18, 24, 26},
        {17, 19, 25, 27},
        {20, 22, 28, 30},
        {21, 23, 29, 31},
    };

    static const uint16_t columnTable4[16][32] = {
        {0, 8, 32, 40, 64, 72, 96, 104, 2, 10, 34, 42, 66, 74, 98, 106, 4, 12, 36, 44, 68, 76, 100, 108, 6, 14, 38, 46, 70, 78, 102, 110},
        {16, 24, 48, 56, 80, 88, 112, 120, 18, 26, 50, 58, 82, 90, 114, 122, 20, 28, 52, 60, 84, 92, 116, 124, 22, 30, 54, 62, 86, 94, 118, 126},
        {65, 73, 97, 105, 1, 9, 33, 41, 67, 75, 99, 107, 3, 11, 35, 43, 69, 77, 101, 109, 5, 13, 37, 45, 71, 79, 103, 111, 7, 15, 39, 47},
        {81, 89, 113, 121, 17, 25, 49, 57, 83, 91, 115, 123, 19, 27, 51, 59, 85, 93, 117, 125, 21, 29, 53, 61, 87, 95, 119, 127, 23, 31, 55, 63},
        {192, 200, 224, 232, 128, 136, 160, 168, 194, 202, 226, 234, 130, 138, 162, 170, 196, 204, 228, 236, 132, 140, 164, 172, 198, 206, 230, 238, 134, 142, 166, 174},
        {208, 216, 240, 248, 144, 152, 176, 184, 210, 218, 242, 250, 146, 154, 178, 186, 212, 220, 244, 252, 148, 156, 180, 188, 214, 222, 246, 254, 150, 158, 182, 190},
        {129, 137, 161, 169, 193, 201, 225, 233, 131, 139, 163, 171, 195, 203, 227, 235, 133, 141, 165, 173, 197, 205, 229, 237, 135, 143, 167, 175, 199, 207, 231, 239},
        {145, 153, 177, 185, 209, 217, 241, 249, 147, 155, 179, 187, 211, 219, 243, 251, 149, 157, 181, 189, 213, 221, 245, 253, 151, 159, 183, 191, 215, 223, 247, 255},
        {256, 264, 288, 296, 320, 328, 352, 360, 258, 266, 290, 298, 322, 330, 354, 362, 260, 268, 292, 300, 324, 332, 356, 364, 262, 270, 294, 302, 326, 334, 358, 366},
        {272, 280, 304, 312, 336, 344, 368, 376, 274, 282, 306, 314, 338, 346, 370, 378, 276, 284, 308, 316, 340, 348, 372, 380, 278, 286, 310, 318, 342, 350, 374, 382},
        {321, 329, 353, 361, 257, 265, 289, 297, 323, 331, 355, 363, 259, 267, 291, 299, 325, 333, 357, 365, 261, 269, 293, 301, 327, 335, 359, 367, 263, 271, 295, 303},
        {337, 345, 369, 377, 273, 281, 305, 313, 339, 347, 371, 379, 275, 283, 307, 315, 341, 349, 373, 381, 277, 285, 309, 317, 343, 351, 375, 383, 279, 287, 311, 319},
        {448, 456, 480, 488, 384, 392, 416, 424, 450, 458, 482, 490, 386, 394, 418, 426, 452, 460, 484, 492, 388, 396, 420, 428, 454, 462, 486, 494, 390, 398, 422, 430},
        {464, 472, 496, 504, 400, 408, 432, 440, 466, 474, 498, 506, 402, 410, 434, 442, 468, 476, 500, 508, 404, 412, 436, 444, 470, 478, 502, 510, 406, 414, 438, 446},
        {385, 393, 417, 425, 449, 457, 481, 489, 387, 395, 419, 427, 451, 459, 483, 491, 389, 397, 421, 429, 453, 461, 485, 493, 391, 399, 423, 431, 455, 463, 487, 495},
        {401, 409, 433, 441, 465, 473, 497, 505, 403, 411, 435, 443, 467, 475, 499, 507, 405, 413, 437, 445, 469, 477, 501, 509, 407, 415, 439, 447, 471, 479, 503, 511},
    };

    inline uint32_t addrPSMT4(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        const uint32_t pagesPerRow = ((width >> 1u) != 0u) ? (width >> 1u) : 1u;
        const uint32_t page = (block >> 5u) + (y >> 7u) * pagesPerRow + (x >> 7u);
        const uint32_t blockId = (block & 0x1Fu) + blockTable4[(y >> 4u) & 7u][(x >> 5u) & 3u];
        const uint32_t pageOffset = (blockId >> 5u) << 14u;
        const uint32_t localBlock = blockId & 0x1Fu;
        return (page << 14u) + pageOffset + localBlock * 512u + columnTable4[y & 0x0Fu][x & 0x1Fu];
    }

}

#endif

----- END FILE -----


## 现状问题
HLSL `FetchTexelRaw` 当前用线性 pitch 寻址（`baseBytes + (y*stridePixels+x)*bpp`），文件头注释明确"若 gpuBuf_ 存 PS2 swizzled pages，需替换为仓库精确 swizzle LUT"。仓库 host VRAM 经 `GSMem::TargetPixelOffset(psm)` / `PixelStorageTraits<psm>::Address(...)` 做列/块/页三级 swizzle；HLSL 侧无法直接调 C++ LUT，需要等价的闭式寻址或把 LUT 作为常量/纹理上传。

## 请给裁决与完整补丁

1. **逐 PSM 寻址对齐**：对照仓库 `TargetPixelOffset` / `BlockOffset` / `PageId` / `Address`，列出 CT32 / CT24 / CT16 / CT16S / Z32 / Z24 / T8 / T4 每种格式的：像素→块→页→字节地址闭式公式（位分解：x/y 各位如何映射列号、块号、页号、块内偏移）；CT24 字节打包、CT16/CT16S 5551/1555 位序、T8/T4 索引字节/半字节偏移与仓库 `ReadCT32/ReadCT16/ReadTexture` 完全一致。
2. **StructuredBuffer<uint> 镜像寻址**：只读镜像 SRV 为 `StructuredBuffer<uint>`（stride 4 字节）；给出"像素 (x,y) → word 索引 / 字内字节偏移 / 位偏移"的换算，与 host 端 `GSMem` 同一口径；说明镜像缓冲是否需要按 swizzle 布局上传，还是保持 host 线性布局由 HLSL 复刻 swizzle 公式（两方案带宽/精度取舍，HD4400 + DDR3-1333 口径）。
3. **CLUT 上传与寄存器语义**：256×1 CLUT 纹理的上传布局；`csa`（CLUT 入口偏移）、`cou`（CLUT 宽度/列数）、`cov`（CLUT 行号）、`cld`（CLUT 加载格式 16/32 位）、`csm`（1=CSM1 16×16 / 0=CSM2 线性）在 C++ 解码与 HLSL 索引查找中的语义；CSM1 块交换口径；CLUT 与目标页重叠拒绝规则。
4. **增量镜像刷新**：`SyncPagesFromWritableVram` 只 `CopySubresourceRegion` 脏页（8KiB 页）的落点：页→缓冲子区域偏移换算、连续脏页合并、neededPages 与 dirtyPages 求交；避免每批整块 4MiB CopyResource；TextureFlush / RT 复用为纹理 / CLUT 变更时的镜像失效口径。
5. **自检思路**：给出 host `GSMem::ReadCT32/ReadCT16/ReadTexture` 与 HLSL 取色逐像素等价性的核对用例（固定 swizzle 图案、各 PSM 边界坐标）。

输出：HLSL 补丁用 `=== FILE: ...hlsl ===` 围栏；C++ 用 `.h/.cpp` 围栏；公式与现有 `ps2_gs_memory.*` 字段名逐字对应；不引入游戏特化；索引纹理/CLUT 未验证路径保留默认关闭开关。

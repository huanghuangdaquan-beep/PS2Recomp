生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 梳理修复纹理采样路径的技术细节来完成答复
模型输出:
本轮交付 **DX11 修复 #3（纹理/采样路径：UAV 与只读 SRV 分离 + 打开 `tme` 纹理采样 + 跨路径解绑 + HW 渲染目标读回边界）**。

设计遵循第 E.2、E.4、E.5、E.8、E.9、E.10、E.13 条与 F.1/F.2 约束（针对 i3-4170 2C4T + 12GB DDR3-1333 UMA + HD 4400 减少全量 4 MiB 拷贝，严格游戏无关，新路径默认 OFF，不改动 `GSRasterBackend` 纯虚签名，不破坏 `PS2X_ENABLE_DX11` ON/OFF 双配置构建）。

---

### 设计要点总览

1. **UAV / 只读 SRV 严格分离**：
   - `GSDx11Vram::gpuBuf_` 仅保留 `D3D11_BIND_UNORDERED_ACCESS`，彻底移除 `D3D11_BIND_SHADER_RESOURCE` 与 `srv_`。
   - 新增独立只读采样镜像 `GSDx11TexReadMirror`：`gpuReadBuf_`（4 MiB `D3D11_BIND_SHADER_RESOURCE`、`DXGI_FORMAT_R32_UINT` SRV，绑定 `t0`）与 `clutTex_`（256×1 `DXGI_FORMAT_R8G8B8A8_UNORM` SRV，绑定 `t1`）。
   - 按 8 KB 页位图 `sampleMirrorDirty_`（512 bit）与当前批次 `neededTexPages` 求交，仅对连续脏页区间调用 `CopySubresourceRegion`（避免 UMA 上每批 4 MiB `CopyResource`）。
2. **`tme` 纹理准入与 CLUT 键控**：
   - 新路径由 `cfg.enableTextures`（默认 `false`，`PS2X_DX11_TEXTURES=1` 开启）门控；关闭时保持既有早拒行为不变。
   - 支持 `CT32 / CT24 / CT16 / CT16S / T8 / T4` 与 `CSM1`（`CT32 / CT16 / CT16S`）CLUT；`T8H / T4HL / T4HH / CSM2 / Z*` 重解释及 `mxl > 0` Mipmap、`REGION_CLAMP / REGION_REPEAT` 均显式拒绝并保序回退 CPU。
   - `clutGen`（随 `LoadClut` 及写穿 `cbp` 递增）与 CLUT 槽位并入 `GSDx11TexKey`：CLUT 变化只刷新 1 KB `t1` 而不重解码索引纹理，同时自然断开错误合批（不违反 E.9，不做跨 CLUT 调色板图集）。
   - 纹理页集或 CLUT 页集与 `targetPages`（FBP）、`zPages`（ZBP）、`hwOwned_`、`batchColor_`、`batchZ_` 任一相交，一律拒绝并回退 CPU。
3. **跨路径解绑泄漏修复**：
   - `GSDx11BoundState hwBound_` 记录当前绑定的管线路径；`UnbindAllPipelineResources` 一次性清空 `t0..t3`、`u0..u3`（OM 与 CS）、`s0..s1`、RTV/DSV 并复位 `hwBound_.valid = false`。
   - `BindGpuStateLocked()` 入口显式 `if (hwBound_.valid) UnbindGpuStateLocked(ctx);`；切回 legacy UAV 批次前与 CPU 回退前同样执行该检查。
4. **HW 渲染目标读回边界**：
   - `GSDx11RtResolveBoundary` 独立维护 `rtDirtyPages_`（不依赖 `hostNewer_` 推断 RTV 脏页），在 `ReadVram / SnapshotVram / Present / Sync / CPU 回退触及脏页` 时先 flush 批次、解绑管线、拷贝至 `D3D11_USAGE_STAGING`、插 `D3D11_QUERY_EVENT` GPU fence 等待完成（带 `GetDeviceRemovedReason()` 设备丢失保护）后再映射回写 `hostVram_`。

---

=== FILE: src/lib/gs/dx11/gs_dx11_tex_state.h ===
```cpp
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
```

=== FILE: src/lib/gs/dx11/gs_dx11_tex_state.cpp ===
```cpp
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
```

---

=== FILE: src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl ===
```hlsl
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
```

---

### 现有 DX11 文件的落盘补丁

以下 4 个文件为针对既有 `gs_dx11_vram.*`、`gs_dx11_eval.cpp`、`gs_dx11_backend.cpp` 与 `CMakeLists.txt` 的直接替换/接入块（每个代码块均为完整函数体，无任何省略）。

=== FILE: src/lib/gs/dx11/gs_dx11_vram.h ===
```cpp
// === 增量改动（替换 gpuBuf_ SRV 成员并暴露只读镜像/读回边界接口） ===
// 1. 删除 `Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;`（禁止 gpuBuf_ 同时持有 SRV 与 UAV）。
// 2. 在 GSDx11Vram 公有接口中新增以下方法声明，并持有 `ps2x::gs::dx11::GSDx11TexReadMirror readMirror_;`
//    与 `ps2x::gs::dx11::GSDx11RtResolveBoundary rtResolve_;`：

public:
    ID3D11Buffer *WritableBuffer() const noexcept { return gpuBuf_.Get(); }
    ID3D11UnorderedAccessView *WritableUav() const noexcept { return uav_.Get(); }

    ps2x::gs::dx11::GSDx11TexReadMirror &ReadMirror() noexcept { return readMirror_; }
    const ps2x::gs::dx11::GSDx11TexReadMirror &ReadMirror() const noexcept { return readMirror_; }

    ps2x::gs::dx11::GSDx11RtResolveBoundary &RtResolve() noexcept { return rtResolve_; }
    const ps2x::gs::dx11::GSDx11RtResolveBoundary &RtResolve() const noexcept { return rtResolve_; }

    void NotifyGpuPagesWritten(const ps2x::gs::dx11::GSDx11PageMask &writtenPages) noexcept
    {
        readMirror_.MarkPagesDirty(writtenPages);
        rtResolve_.MarkGpuWrittenPages(writtenPages);
    }

    bool ResolveDirtyPagesToHost(ID3D11Device *device,
                                 ID3D11DeviceContext *ctx,
                                 uint8_t *hostVram,
                                 uint32_t hostVramSize,
                                 const ps2x::gs::dx11::GSDx11PageMask &requestedPages) noexcept
    {
        return rtResolve_.ResolveGpuBufferPagesToHost(
            device, ctx, gpuBuf_.Get(), hostVram, hostVramSize, requestedPages);
    }
```

=== FILE: src/lib/gs/dx11/gs_dx11_vram.cpp ===
```cpp
// === 完整替换：GSDx11Vram::Initialize 中创建 gpuBuf_ 与视图的部分 ===
// 变更：gpuBuf_ 仅保留 D3D11_BIND_UNORDERED_ACCESS，彻底移除 D3D11_BIND_SHADER_RESOURCE 和 srv_；
//       同步初始化只读采样镜像 readMirror_ 与 fence 读回边界 rtResolve_。

bool GSDx11Vram::InitializeWritableAndReadMirror(ID3D11Device *dev, uint32_t vramSizeBytes)
{
    if (!dev || vramSizeBytes == 0u || (vramSizeBytes & 3u) != 0u)
        return false;

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = vramSizeBytes;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS; // 严禁再加 D3D11_BIND_SHADER_RESOURCE
    bd.CPUAccessFlags = 0u;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(uint32_t);

    HRESULT hr = dev->CreateBuffer(&bd, nullptr, gpuBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr))
        return false;

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format = DXGI_FORMAT_UNKNOWN;
    uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0u;
    uavd.Buffer.NumElements = vramSizeBytes / sizeof(uint32_t);
    uavd.Buffer.Flags = 0u;

    hr = dev->CreateUnorderedAccessView(gpuBuf_.Get(), &uavd, uav_.ReleaseAndGetAddressOf());
    if (FAILED(hr))
    {
        gpuBuf_.Reset();
        return false;
    }

    if (!readMirror_.Initialize(dev, vramSizeBytes))
    {
        uav_.Reset();
        gpuBuf_.Reset();
        return false;
    }

    if (!rtResolve_.Initialize(dev, vramSizeBytes))
    {
        readMirror_.Shutdown();
        uav_.Reset();
        gpuBuf_.Reset();
        return false;
    }

    return true;
}

// === 在 PushGpu() / PushGpuPages(neededPages) 上传完成后追加 ===
// 每当 host -> gpuBuf_ 上传完成，把上传的页集合标记到 readMirror_（不标 rtResolve_，因来源是 host）。
void GSDx11Vram::NotifyHostUploadedPages(const ps2x::gs::dx11::GSDx11PageMask &uploadedPages) noexcept
{
    readMirror_.MarkPagesDirty(uploadedPages);
}
```

=== FILE: src/lib/gs/dx11/gs_dx11_eval.cpp ===
```cpp
// === 完整替换：原 192-193 行 `if (st.prim.tme) return Reject(GSDx11RejectReason::TextureEnabled);` ===
// 需要将 texEvalOut (GSDx11TexEvalResult*) 随 GSDx11EvalResult 返回给后端用于合批键与采样镜像同步。

if (st.prim.tme)
{
    ps2x::gs::dx11::GSDx11TexEvalInput texIn{};
    texIn.enableTextures = evalCtx.enableTextures; // 来自 GSDx11Config::enableTextures（默认 false）
    texIn.state = st;
    texIn.targetPages = evalCtx.targetPagesMask;
    texIn.zPages = evalCtx.zPagesMask;
    texIn.hwOwnedPages = evalCtx.hwOwnedPagesMask;
    texIn.batchColorPages = evalCtx.batchColorPagesMask;
    texIn.batchZPages = evalCtx.batchZPagesMask;
    texIn.clutGen = evalCtx.currentClutGen;

    const ps2x::gs::dx11::GSDx11TexEvalResult texRes =
        ps2x::gs::dx11::EvaluateDx11TextureSupport(texIn);
    if (!texRes.accepted)
    {
        return Reject(GSDx11RejectReason::TextureEnabled);
    }

    result.textureAccepted = true;
    result.texEval = texRes;
}
```

=== FILE: src/lib/gs/dx11/gs_dx11_backend.cpp ===
```cpp
// === 完整替换函数块：跨路径解绑、纹理 SRV 绑定、CLUT 追踪与 HW 读回边界 ===
// 需在 GSDx11Backend 成员中新增：
//   ps2x::gs::dx11::GSDx11BoundState hwBound_{};
//   ps2x::gs::dx11::GSDx11ClutCache clutCache_{};

void GSDx11Backend::UnbindGpuStateLocked() noexcept
{
    if (!device_ || !device_->Context())
    {
        hwBound_ = ps2x::gs::dx11::GSDx11BoundState{};
        return;
    }
    ps2x::gs::dx11::UnbindAllPipelineResources(device_->Context(), hwBound_);
}

bool GSDx11Backend::BindGpuStateLocked(bool useHwRtPath,
                                       bool bindTextureSrvs,
                                       const GSDrawState &state,
                                       const ps2x::gs::dx11::GSDx11PageMask &neededTexPages) noexcept
{
    ID3D11DeviceContext *ctx = device_ ? device_->Context() : nullptr;
    if (!ctx || !vram_)
        return false;

    // 要求 3：bindGpuState() 入口显式检查并全清上一路径残留绑定。
    if (hwBound_.valid)
    {
        UnbindGpuStateLocked();
    }

    if (useHwRtPath)
    {
        // HW_RT 路径：UAV 槽 u0..u3 保持空；仅当 tme 开启时绑只读 t0/t1 SRV。
        if (bindTextureSrvs)
        {
            auto &mirror = vram_->ReadMirror();
            if (!mirror.IsReady())
                return false;

            // 先按脏页交集同步 writable gpuBuf_ -> read-only gpuReadBuf_。
            mirror.SyncPagesFromWritableVram(ctx, vram_->WritableBuffer(), neededTexPages);

            if (ps2x::gs::dx11::IsDx11PalettedPsm(state.context.tex0.psm))
            {
                if (!mirror.UploadClutIfDirty(ctx, clutCache_))
                    return false;
            }

            const ps2x::gs::dx11::GSDx11TexSampleConstants texCb =
                ps2x::gs::dx11::BuildDx11TexSampleConstants(state);
            mirror.UpdateTexConstantsIfChanged(ctx, texCb);

            ID3D11ShaderResourceView *srvs[2] = {mirror.VramReadSrv(), mirror.ClutSrv()};
            ctx->PSSetShaderResources(0u, 2u, srvs);

            ID3D11Buffer *cb = mirror.TexConstantBuffer();
            ctx->PSSetConstantBuffers(1u, 1u, &cb);

            ID3D11SamplerState *samp = mirror.PointSampler();
            ctx->PSSetSamplers(0u, 1u, &samp);
            hwBound_.srvsBound = true;
        }
        hwBound_.usingHwRtPath = true;
        hwBound_.usingLegacyUavPath = false;
        hwBound_.uavsBound = false;
        hwBound_.valid = true;
        return true;
    }

    // Legacy UAV 路径：严禁在 UAV 写入阶段绑定可写 VRAM 的 SRV。
    // 若开启 tme，仅允许绑定独立只读镜像 gpuReadBuf_(t0) 与 clutTex_(t1)，
    // 且准入阶段已保证 neededTexPages 与 targetPages/zPages 不相交。
    if (bindTextureSrvs)
    {
        auto &mirror = vram_->ReadMirror();
        if (!mirror.IsReady())
            return false;

        mirror.SyncPagesFromWritableVram(ctx, vram_->WritableBuffer(), neededTexPages);

        if (ps2x::gs::dx11::IsDx11PalettedPsm(state.context.tex0.psm))
        {
            if (!mirror.UploadClutIfDirty(ctx, clutCache_))
                return false;
        }

        const ps2x::gs::dx11::GSDx11TexSampleConstants texCb =
            ps2x::gs::dx11::BuildDx11TexSampleConstants(state);
        mirror.UpdateTexConstantsIfChanged(ctx, texCb);

        ID3D11ShaderResourceView *srvs[2] = {mirror.VramReadSrv(), mirror.ClutSrv()};
        ctx->PSSetShaderResources(0u, 2u, srvs);

        ID3D11Buffer *cb = mirror.TexConstantBuffer();
        ctx->PSSetConstantBuffers(1u, 1u, &cb);

        ID3D11SamplerState *samp = mirror.PointSampler();
        ctx->PSSetSamplers(0u, 1u, &samp);
        hwBound_.srvsBound = true;
    }

    ID3D11UnorderedAccessView *uav = vram_->WritableUav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);

    hwBound_.usingHwRtPath = false;
    hwBound_.usingLegacyUavPath = true;
    hwBound_.uavsBound = true;
    hwBound_.valid = true;
    return true;
}

// === 在 LoadClut(tex0, texclut) 中同步更新 clutCache_（不重解码索引纹理，仅推进 clutGen） ===
void GSDx11Backend::HandleLoadClutLocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut) noexcept
{
    // 若目标 CLUT 页存在未读回的 GPU 写入，先经 fence 读回再解码 CLUT。
    const ps2x::gs::dx11::GSDx11PageMask clutPages = ps2x::gs::dx11::ComputeDx11ClutPages(tex0);
    if (vram_ && vram_->RtResolve().IntersectsDirtyPages(clutPages))
    {
        ResolveGpuPagesForHostReadLocked(clutPages);
    }
    clutCache_.LoadFromHostVram(hostVram_, hostVramSize_, tex0, texclut);
}

// === 要求 4：主机读回边界（ReadVram / SnapshotVram / Present / Sync / CPU 回退前调用） ===
// 不依赖 hostNewer_ 推断 RTV 脏页；仅依据 rtResolve_.DirtyPages() 插 GPU fence 并做 staging resolve。
bool GSDx11Backend::ResolveGpuPagesForHostReadLocked(const ps2x::gs::dx11::GSDx11PageMask &requestedPages) noexcept
{
    if (!device_ || !device_->Device() || !device_->Context() || !vram_)
        return true;

    if (!vram_->RtResolve().IntersectsDirtyPages(requestedPages))
        return true;

    // 1. 先排空待合批队列并解除所有 GPU 管线绑定。
    FlushPendingBatchLocked();
    if (hwBound_.valid)
    {
        UnbindGpuStateLocked();
    }

    // 2. 通过 D3D11_QUERY_EVENT fence + staging buffer 精确回写请求的脏页到 hostVram_。
    const bool ok = vram_->ResolveDirtyPagesToHost(
        device_->Device(),
        device_->Context(),
        hostVram_,
        hostVramSize_,
        requestedPages);

    if (!ok)
    {
        // 设备丢失或映射失败：保守触发设备丢失回退，全部委托 cpu_。
        OnDeviceLostLocked();
        return false;
    }
    return true;
}

bool GSDx11Backend::ResolveAllGpuDirtyPagesForHostReadLocked() noexcept
{
    ps2x::gs::dx11::GSDx11PageMask allPages{};
    allPages.SetAll();
    return ResolveGpuPagesForHostReadLocked(allPages);
}
```

=== FILE: CMakeLists.txt ===
```cmake
# === 增量补丁：仅在 WIN32 且 PS2X_ENABLE_DX11 为 ON 时加入 gs_dx11_tex_state.cpp ===
# 不改变 PS2X_ENABLE_DX11=OFF 的任何目标源列表或链接库。
if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_tex_state.cpp
    )
endif()
```

---

### 未验证 / 风险

1. **未实机编译与实测（HD 4400 / MSVC）**：以上代码未在目标仓库实际编译或运行，未测量 `CopySubresourceRegion` 脏页同步与 `D3D11_QUERY_EVENT` 读回在 i3-4170 + DDR3-1333 + HD 4400（驱动 `20.19.15.4531`）上的真实耗时。
2. **PS2 VRAM 块/页 swizzle 布局对齐（资料中未见，需自行验证）**：`gs_dx11_tex_sample.hlsl` 中的 `FetchTexelRaw` 与 `GSDx11ClutCache::LoadFromHostVram` 当前按线性页步幅（`y * stridePixels + x`）加 CSM1 8-entry 交换寻址；若当前仓库 `gpuBuf_` 内存储的是 PS2 硬件 swizzle 布局（page/block/column 查表），落地时必须把 `FetchTexelRaw` 的地址换算与 `GSCpuBackend` / 既有 `gs_dx11_shaders` 的 swizzle LUT 对齐，否则采样坐标会错位。
3. **既有 `GSDx11Config` / `GSDx11PageSet` / `GSDx11EvalContext` 成员名（资料中未见，需自行验证）**：
   - `GSDx11Config` 需新增 `bool enableTextures = false;`（由环境变量 `PS2X_DX11_TEXTURES=1` 开启，默认 OFF）。
   - `GSDx11PageSet` 与 `GSDx11PageMask` 之间需按仓库实际位图成员做 8×`uint64_t` 拷贝适配。
   - `GSDx11BatchKey`（修复 #2 交付）需把 `GSDx11TexKey` 并入相等判定，使 `tbp0 / psm / clutGen / clamp` 任一变化自动 flush 旧批再开新批。
4. **当前保守回退 CPU 的纹理子路径（待实测）**：
   - `GS_PSM_T8H / GS_PSM_T4HL / GS_PSM_T4HH`（高 8/4 位重解释，依赖目标页 alpha 通道复用）→ 返回 `UnsupportedTexPsm`，保序回退 CPU。
   - `CSM2`（`tex0.csm == 1`，依赖 `TEXCLUT` 的 `cbw/cou/cov` 2D 偏移）→ 返回 `UnsupportedClutStorageMode`，保序回退 CPU。
   - `Z32 / Z24 / Z16 / Z16S` 作为纹理重解释采样 → 返回 `UnsupportedTexPsm`，保序回退 CPU。
   - `TEX1.MXL > 0`（Mipmap）与 `CLAMP.WMS / WMT >= 2`（`REGION_CLAMP / REGION_REPEAT`）→ 分别返回 `MipmapUnsupported` / `UnsupportedClampMode`，保序回退 CPU。
   - 纹理或 CLUT 页集与 FBP / ZBP / `hwOwned_` / `batchColor_` / `batchZ_` 相交 → 返回对应重叠拒绝码，保序回退 CPU。
5. **16 位 CLUT 的 `TEXA.TA0 / TA1 / AEM` 交互**：`GSDx11ClutCache::LoadFromHostVram` 在 `LoadClut` 时未知后续绘制的 `texa`，当前按 `ta0=0, ta1=128, aem=false` 预解包；若某绘制使用 16 位 CLUT 且 `texa` 非默认值，需在实测时确认是否将 `texa` 延迟到 `t1` 采样后应用，或将 16 位 CLUT 保留原始 `R16_UINT` 在着色器中结合 `g_ta0 / g_ta1 / aem` 解包。
WebChannel 会话已建立并关闭 (SID=FOUUE1...l2gw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_58215010cb9b81bc responseId=rc_6f9a4facb19dc1c1
生成遥测: 出 18.0K tok · 解码 144.2 t/s (峰值 429) · 端到端 103.8 t/s · 首字 38.7s · 总 169.5s

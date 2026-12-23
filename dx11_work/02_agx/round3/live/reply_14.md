生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写呈现源显示区域以优化DX11修复逻辑
模型输出:
本轮交付 **DX11 修复 #4（Present 仅读回显示矩形 + 双槽 staging 异步收割 + 完整 `PullGpu` 触发边界 + `frameWall` / `guest_flip_hz` 独立口径）**。

设计遵循第 E.4、E.5、E.6、E.10、E.16 条与 F.1/F.2 约束（面向 i3-4170 2C4T + 12GB DDR3-1333 UMA + HD 4400 消除每帧 4 MiB×2 双向拷贝；新路径默认 OFF；不改动 `GSRasterBackend` 16 个纯虚签名；不破坏 `PS2X_ENABLE_DX11` ON/OFF 双配置构建）。

---

### 完整 `PullGpu` 触发边界清单（逐条明确）

| 触发点 | 拉回范围 | 说明 |
| --- | --- | --- |
| **Present（新路径 ON，`enableDisplayRectPresent=true`）** | 仅 `displayPages` 与 GPU 脏页的交集 | 由 `GSPresentationRequest`（`preferredSource` / `dispfb1`+`display1` / `dispfb2`+`display2` / `contextFrames[2]`）算出精确 8 KB 页集，只 `CopySubresourceRegion` 连续脏页段，不拷整块 4 MiB |
| **Present（默认 OFF 或显示矩形解码无效）** | 整块 `PullGpuAll` | 保持一期既有回退行为不变 |
| **CPU 回退图元触及 GPU 脏页** | 仅 `targetPages \| zPages \| texPages` 与 GPU 脏页交集 | 精确按回退图元所需页拉回；无法估算页集时才退化为 `PullGpuAll` |
| **`ReadVram(psm, base, bw, x, y)`** | 仅目标像素所在单页（与脏页交集） | 避免单点读回触发 4 MiB 整块拷贝 |
| **`BeginTransfer(LocalToHost)` / `ConsumeLocalToHostBytes` / `Sync(LocalToHost)`** | 传输源矩形页集（或未记录矩形时 `PullGpuAll`） | 仅保证即将读回主机的数据最新 |
| **`SnapshotVram(out)`** | **整块 `PullGpuAll`** | 需要完整 4 MiB 主机 VRAM 快照 |
| **`Sync(DebugReadback)` / `Sync(Finish)`** | **整块 `PullGpuAll`** | 调试读回或显式全量同步 |

### 一期仍由被包裹 `cpu_->Present(request)` 产出 RGBA 的边界说明

- **缓冲镜像模式（`enableDisplayRectPresent=true`，一期默认）**：GPU 仅把显示矩形的脏页通过 `CopySubresourceRegion` 拷贝到 staging 缓冲并一次性 `Map(READ)` 写回 `hostVram_`；随后调用 `cpu_->Present(request)`，复用 `GSCpuBackend` 既有的 `PMODE / SMODE2 / DISPFB1/2 / DISPLAY1/2 / BGCOLOR` 双电路合成、逐行反交错与 PSM（CT32/CT24/CT16/CT16S）解包逻辑产出 `PresentationFrame::pixels`（RGBA8）交 raylib 显示。这样既消除了每帧 4 MiB 整块 `CopyResource` + 全量回拷，又避免在 DX11 侧重复实现完整的 GS CRTC 合成器。
- **HW_RT 2D RTV 直出模式（`GSDx11PresentReadback::SubmitAndHarvestRtv2D`）**：已预留双槽 2D `D3D11_USAGE_STAGING`（`DXGI_FORMAT_R8G8B8A8_UNORM`）+ `D3D11_QUERY_EVENT` 异步收割路径，可在单电路直出且无需 CRTC 双电路混叠时直接产出 `PresentationFrame::pixels` 绕开 `cpu_->Present`；但该直出路径默认关闭，标为「待实测 / 未验证」。

---

=== FILE: src/lib/gs/dx11/gs_dx11_present.h ===
```cpp
#pragma once

#if defined(_WIN32)

#include "gs_dx11_tex_state.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <vector>
#include <wrl/client.h>

namespace ps2x::gs::dx11
{

enum class GSDx11PullScope : uint8_t
{
    DisplayRectOnly = 0,
    SelectedPagesOnly = 1,
    FullVram4MiB = 2,
};

struct GSDx11DisplaySourceRect
{
    bool valid = false;
    uint32_t fbp = 0u;   // in 256-byte blocks (matching GSFrameReg::fbp)
    uint32_t fbw = 1u;   // in 64-pixel units
    uint8_t psm = GS_PSM_CT32;
    uint32_t dbx = 0u;
    uint32_t dby = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSDx11PageMask pages{};
};

struct GSDx11DisplayDecodeResult
{
    bool valid = false;
    bool usedPreferred = false;
    uint32_t displayFbp = 0u;
    uint32_t sourceFbp = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSDx11PageMask combinedPages{};
};

// Decodes display rectangle(s) and exact 8KB page union from GSPresentationRequest.
// Uses preferredSource -> dispfb1/display1 & dispfb2/display2 -> contextFrames[2].
GSDx11DisplayDecodeResult DecodePresentationDisplayInfo(const GSPresentationRequest &request) noexcept;

// Computes exact 8KB page mask for a single framebuffer rectangle [x0, x0+w) x [y0, y0+h).
GSDx11PageMask ComputeFramebufferRectPages(uint32_t fbpBlocks,
                                           uint32_t fbwUnits,
                                           uint8_t psm,
                                           uint32_t x0,
                                           uint32_t y0,
                                           uint32_t width,
                                           uint32_t height) noexcept;

// Computes single-pixel 8KB page mask for ReadVram(psm, base, bw, x, y).
GSDx11PageMask ComputeSinglePixelVramPage(uint32_t psm,
                                          uint32_t baseBlocks,
                                          uint32_t bwUnits,
                                          uint32_t x,
                                          uint32_t y) noexcept;

// Double-buffered staging readback for Present display rect (VRAM buffer runs OR 2D RTV texture).
// Supports both synchronous fenced readback and 1-frame pipelined async harvest (R2-15 / E.6).
class GSDx11PresentReadback
{
public:
    static constexpr uint32_t kSlotCount = 2u;

    bool Initialize(ID3D11Device *device, uint32_t vramSizeBytes) noexcept;
    void Reset() noexcept;
    void Shutdown() noexcept;

    // Copies ONLY contiguous runs of (dirtyPages & displayPages) into staging slot,
    // inserts D3D11_QUERY_EVENT fence, and harvests either current slot (sync) or previous slot (async).
    // Writes harvested page ranges into hostVram and returns resolved pages in outResolvedPages.
    // Returns false only on D3D11 device-removed or staging map failure.
    bool PullDisplayRectPages(ID3D11Device *device,
                              ID3D11DeviceContext *ctx,
                              ID3D11Buffer *writableVramBuf,
                              uint8_t *hostVram,
                              uint32_t hostVramSize,
                              const GSDx11PageMask &dirtyPages,
                              const GSDx11PageMask &displayPages,
                              bool asyncHarvest,
                              GSDx11PageMask &outResolvedPages) noexcept;

    // Optional 2D RTV staging path (for future single-circuit direct RGBA8 Present without cpu_->Present).
    // Copies rtvTex [0..width, 0..height) to double-buffered 2D staging texture + fence.
    bool SubmitAndHarvestRtv2D(ID3D11Device *device,
                               ID3D11DeviceContext *ctx,
                               ID3D11Texture2D *rtvTex,
                               uint32_t width,
                               uint32_t height,
                               bool asyncHarvest,
                               std::vector<uint8_t> &outPixels) noexcept;

    // Drains any pending async buffer slot into hostVram (call on Reset/Sync/Finish).
    bool DrainPendingAsyncSlots(ID3D11Device *device,
                                ID3D11DeviceContext *ctx,
                                uint8_t *hostVram,
                                uint32_t hostVramSize,
                                GSDx11PageMask &outResolvedPages) noexcept;

private:
    struct ByteRange
    {
        uint32_t start = 0u;
        uint32_t end = 0u;
    };

    struct BufferSlot
    {
        Microsoft::WRL::ComPtr<ID3D11Buffer> stagingBuf;
        Microsoft::WRL::ComPtr<ID3D11Query> fence;
        uint32_t capacityBytes = 0u;
        bool pending = false;
        GSDx11PageMask pendingPages{};
        std::vector<ByteRange> ranges;
        std::vector<uint32_t> stagingOffsets;
    };

    struct Tex2DSlot
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> stagingTex;
        Microsoft::WRL::ComPtr<ID3D11Query> fence;
        uint32_t width = 0u;
        uint32_t height = 0u;
        bool pending = false;
    };

    bool EnsureBufferSlotCapacity(ID3D11Device *device, BufferSlot &slot, uint32_t neededBytes) noexcept;
    bool EnsureTex2DSlot(ID3D11Device *device, Tex2DSlot &slot, uint32_t width, uint32_t height) noexcept;
    bool WaitSlotFence(ID3D11Device *device, ID3D11DeviceContext *ctx, ID3D11Query *fence) noexcept;
    bool HarvestBufferSlot(ID3D11Device *device,
                           ID3D11DeviceContext *ctx,
                           BufferSlot &slot,
                           uint8_t *hostVram,
                           uint32_t hostVramSize,
                           GSDx11PageMask &outResolvedPages) noexcept;
    bool HarvestTex2DSlot(ID3D11Device *device,
                          ID3D11DeviceContext *ctx,
                          Tex2DSlot &slot,
                          std::vector<uint8_t> &outPixels) noexcept;

    std::array<BufferSlot, kSlotCount> bufSlots_{};
    std::array<Tex2DSlot, kSlotCount> texSlots_{};
    uint32_t bufWriteIdx_ = 0u;
    uint32_t texWriteIdx_ = 0u;
    uint32_t vramSizeBytes_ = 0u;
};

// Frame pacing & guest/host separation (R2-27 + E.16).
// Timestamp MUST be recorded AFTER pull/harvest completes so GPU backpressure is not
// charged to the next frame's Present interval.
struct GSDx11FramePacingSummary
{
    uint64_t hostPresentCount = 0ull;
    uint64_t guestFlipCount = 0ull;
    double hostP95Ms = 0.0;
    double hostP99Ms = 0.0;
    double hostWorstMs = 0.0;
    double guestP95Ms = 0.0;
    double guestP99Ms = 0.0;
    double guestWorstMs = 0.0;
};

class GSDx11FramePacingStats
{
public:
    static constexpr uint32_t kWindowSize = 256u;

    void Reset() noexcept;

    // Call strictly AFTER GPU pull/harvest completes.
    // isGuestFlip: true when vsyncTick advanced or sourceFbp flipped (guest vid::Flip).
    void RecordAfterHarvest(bool diagEnabled, uint64_t vsyncTick, uint32_t sourceFbp) noexcept;

    GSDx11FramePacingSummary ComputeSummary() const noexcept;

    uint64_t HostPresentCount() const noexcept { return hostPresentCount_; }
    uint64_t GuestFlipCount() const noexcept { return guestFlipCount_; }

private:
    static double QueryNowMs() noexcept;
    static void ComputePercentiles(const std::array<double, kWindowSize> &samples,
                                   uint32_t count,
                                   double &outP95,
                                   double &outP99,
                                   double &outWorst) noexcept;

    uint64_t hostPresentCount_ = 0ull;
    uint64_t guestFlipCount_ = 0ull;
    uint64_t lastVsyncTick_ = 0ull;
    uint32_t lastSourceFbp_ = 0xFFFFFFFFu;
    bool hasPrevSample_ = false;

    double lastHostWallMs_ = 0.0;
    double lastGuestWallMs_ = 0.0;

    std::array<double, kWindowSize> hostWindowMs_{};
    uint32_t hostWindowWrite_ = 0u;
    uint32_t hostWindowCount_ = 0u;

    std::array<double, kWindowSize> guestWindowMs_{};
    uint32_t guestWindowWrite_ = 0u;
    uint32_t guestWindowCount_ = 0u;
};

} // namespace ps2x::gs::dx11

#endif // defined(_WIN32)
```

=== FILE: src/lib/gs/dx11/gs_dx11_present.cpp ===
```cpp
#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "gs_dx11_present.h"

#include <Windows.h>
#include <algorithm>
#include <cstring>

namespace ps2x::gs::dx11
{
namespace
{

inline uint32_t PageDimsWForFrame(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return 64u;
    case GS_PSM_T8:
    case GS_PSM_T8H:
    case GS_PSM_T4:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return 128u;
    default:
        return 64u;
    }
}

inline uint32_t PageDimsHForFrame(uint8_t psm) noexcept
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

GSDx11DisplaySourceRect DecodeCircuit(uint64_t dispfb, uint64_t display, uint64_t smode2) noexcept
{
    GSDx11DisplaySourceRect r{};
    const uint32_t fbpPages = static_cast<uint32_t>(dispfb & 0x1FFull);
    const uint32_t fbwUnits = static_cast<uint32_t>((dispfb >> 9u) & 0x3Full);
    const uint8_t psm = static_cast<uint8_t>((dispfb >> 15u) & 0x1Full);
    const uint32_t dbx = static_cast<uint32_t>((dispfb >> 32u) & 0x7FFull);
    const uint32_t dby = static_cast<uint32_t>((dispfb >> 43u) & 0x7FFull);

    const uint32_t magh = static_cast<uint32_t>((display >> 23u) & 0xFull) + 1u;
    const uint32_t magv = static_cast<uint32_t>((display >> 27u) & 0x3ull) + 1u;
    const uint32_t dwRaw = static_cast<uint32_t>((display >> 32u) & 0xFFFull) + 1u;
    const uint32_t dhRaw = static_cast<uint32_t>((display >> 44u) & 0x7FFull) + 1u;

    uint32_t width = (magh > 0u) ? (dwRaw / magh) : 0u;
    uint32_t height = (magv > 0u) ? (dhRaw / magv) : 0u;

    // Interlaced frame mode (SMODE2.INT=1, FFMD=1) doubles effective displayed scanlines.
    const bool interlace = (smode2 & 0x1ull) != 0ull;
    const bool ffmd = (smode2 & 0x2ull) != 0ull;
    if (interlace && ffmd && height > 0u && height <= 320u)
    {
        height *= 2u;
    }

    if (fbwUnits == 0u || width == 0u || height == 0u)
        return r;

    // Clamp conservatively to valid GS coordinate limits.
    width = std::min<uint32_t>(width, fbwUnits * 64u);
    width = std::clamp<uint32_t>(width, 1u, 2048u);
    height = std::clamp<uint32_t>(height, 1u, 2048u);

    r.valid = true;
    r.fbp = fbpPages * 32u; // 1 page = 32 blocks (256B each)
    r.fbw = fbwUnits;
    r.psm = psm;
    r.dbx = dbx;
    r.dby = dby;
    r.width = width;
    r.height = height;
    r.pages = ComputeFramebufferRectPages(r.fbp, r.fbw, r.psm, r.dbx, r.dby, r.width, r.height);
    return r;
}

} // namespace

GSDx11PageMask ComputeFramebufferRectPages(uint32_t fbpBlocks,
                                           uint32_t fbwUnits,
                                           uint8_t psm,
                                           uint32_t x0,
                                           uint32_t y0,
                                           uint32_t width,
                                           uint32_t height) noexcept
{
    GSDx11PageMask mask{};
    if (width == 0u || height == 0u)
        return mask;

    const uint32_t pageW = PageDimsWForFrame(psm);
    const uint32_t pageH = PageDimsHForFrame(psm);
    const uint32_t stridePixels = std::max<uint32_t>(1u, fbwUnits) * 64u;
    const uint32_t stridePages = std::max<uint32_t>(1u, (stridePixels + pageW - 1u) / pageW);

    const uint32_t pxStart = x0 / pageW;
    const uint32_t pxEnd = (x0 + width - 1u) / pageW;
    const uint32_t pyStart = y0 / pageH;
    const uint32_t pyEnd = (y0 + height - 1u) / pageH;

    const uint32_t basePage = (fbpBlocks >> 5u) & (kDx11PageCount - 1u);
    const uint32_t extraPage = ((fbpBlocks & 31u) != 0u) ? 1u : 0u;

    for (uint32_t py = pyStart; py <= pyEnd; ++py)
    {
        const uint32_t rowBase = basePage + py * stridePages;
        for (uint32_t px = pxStart; px <= pxEnd + extraPage; ++px)
        {
            mask.Set((rowBase + px) & (kDx11PageCount - 1u));
        }
    }
    return mask;
}

GSDx11PageMask ComputeSinglePixelVramPage(uint32_t psm,
                                          uint32_t baseBlocks,
                                          uint32_t bwUnits,
                                          uint32_t x,
                                          uint32_t y) noexcept
{
    return ComputeFramebufferRectPages(baseBlocks, bwUnits, static_cast<uint8_t>(psm), x, y, 1u, 1u);
}

GSDx11DisplayDecodeResult DecodePresentationDisplayInfo(const GSPresentationRequest &request) noexcept
{
    GSDx11DisplayDecodeResult out{};

    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;

    const GSDx11DisplaySourceRect c1 = en1 ? DecodeCircuit(request.dispfb1, request.display1, request.smode2)
                                           : GSDx11DisplaySourceRect{};
    const GSDx11DisplaySourceRect c2 = en2 ? DecodeCircuit(request.dispfb2, request.display2, request.smode2)
                                           : GSDx11DisplaySourceRect{};

    uint32_t refWidth = 0u;
    uint32_t refHeight = 0u;
    if (c1.valid)
    {
        out.combinedPages.UnionWith(c1.pages);
        refWidth = std::max(refWidth, c1.width);
        refHeight = std::max(refHeight, c1.height);
        out.displayFbp = c1.fbp;
        out.sourceFbp = c1.fbp;
    }
    if (c2.valid)
    {
        out.combinedPages.UnionWith(c2.pages);
        refWidth = std::max(refWidth, c2.width);
        refHeight = std::max(refHeight, c2.height);
        if (!c1.valid)
        {
            out.displayFbp = c2.fbp;
            out.sourceFbp = c2.fbp;
        }
    }

    if (request.hasPreferredSource && request.preferredSource.fbw > 0u)
    {
        const uint32_t prefW = (refWidth > 0u) ? refWidth : (request.preferredSource.fbw * 64u);
        const uint32_t prefH = (refHeight > 0u) ? refHeight : 448u;
        const GSDx11PageMask prefPages = ComputeFramebufferRectPages(
            request.preferredSource.fbp,
            request.preferredSource.fbw,
            request.preferredSource.psm,
            0u,
            0u,
            prefW,
            prefH);
        out.combinedPages.UnionWith(prefPages);
        out.usedPreferred = true;
        out.sourceFbp = request.preferredSource.fbp;
        if (request.preferredDestFbp != 0u)
            out.displayFbp = request.preferredDestFbp;
        refWidth = prefW;
        refHeight = prefH;
    }

    if (!out.combinedPages.Any())
    {
        // Fallback to contextFrames[0] / contextFrames[1] if PMODE/DISPFB were not configured.
        for (int i = 0; i < 2; ++i)
        {
            const GSFrameReg &cf = request.contextFrames[i];
            if (cf.fbw > 0u)
            {
                const uint32_t w = cf.fbw * 64u;
                const uint32_t h = 448u;
                out.combinedPages.UnionWith(
                    ComputeFramebufferRectPages(cf.fbp, cf.fbw, cf.psm, 0u, 0u, w, h));
                out.displayFbp = cf.fbp;
                out.sourceFbp = cf.fbp;
                refWidth = w;
                refHeight = h;
                break;
            }
        }
    }

    out.width = refWidth;
    out.height = refHeight;
    out.valid = out.combinedPages.Any() && out.width > 0u && out.height > 0u;
    return out;
}

bool GSDx11PresentReadback::Initialize(ID3D11Device *device, uint32_t vramSizeBytes) noexcept
{
    Shutdown();
    if (!device || vramSizeBytes == 0u)
        return false;

    vramSizeBytes_ = vramSizeBytes;

    D3D11_QUERY_DESC qd{};
    qd.Query = D3D11_QUERY_EVENT;
    qd.MiscFlags = 0u;

    for (uint32_t i = 0u; i < kSlotCount; ++i)
    {
        if (FAILED(device->CreateQuery(&qd, bufSlots_[i].fence.ReleaseAndGetAddressOf())))
        {
            Shutdown();
            return false;
        }
        if (FAILED(device->CreateQuery(&qd, texSlots_[i].fence.ReleaseAndGetAddressOf())))
        {
            Shutdown();
            return false;
        }
    }

    bufWriteIdx_ = 0u;
    texWriteIdx_ = 0u;
    return true;
}

void GSDx11PresentReadback::Reset() noexcept
{
    for (uint32_t i = 0u; i < kSlotCount; ++i)
    {
        bufSlots_[i].pending = false;
        bufSlots_[i].pendingPages.Clear();
        bufSlots_[i].ranges.clear();
        bufSlots_[i].stagingOffsets.clear();
        texSlots_[i].pending = false;
    }
    bufWriteIdx_ = 0u;
    texWriteIdx_ = 0u;
}

void GSDx11PresentReadback::Shutdown() noexcept
{
    Reset();
    for (uint32_t i = 0u; i < kSlotCount; ++i)
    {
        bufSlots_[i].stagingBuf.Reset();
        bufSlots_[i].fence.Reset();
        bufSlots_[i].capacityBytes = 0u;

        texSlots_[i].stagingTex.Reset();
        texSlots_[i].fence.Reset();
        texSlots_[i].width = 0u;
        texSlots_[i].height = 0u;
    }
    vramSizeBytes_ = 0u;
}

bool GSDx11PresentReadback::EnsureBufferSlotCapacity(ID3D11Device *device,
                                                     BufferSlot &slot,
                                                     uint32_t neededBytes) noexcept
{
    if (!device || neededBytes == 0u)
        return false;
    if (slot.stagingBuf && slot.capacityBytes >= neededBytes)
        return true;

    // Round up to 64 KB granularity (capped at vramSizeBytes_) to avoid frequent reallocations.
    const uint32_t rounded = std::min<uint32_t>(
        vramSizeBytes_,
        ((neededBytes + 65535u) / 65536u) * 65536u);

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = rounded;
    bd.Usage = D3D11_USAGE_STAGING;
    bd.BindFlags = 0u;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    bd.MiscFlags = 0u;

    if (FAILED(device->CreateBuffer(&bd, nullptr, slot.stagingBuf.ReleaseAndGetAddressOf())))
    {
        slot.capacityBytes = 0u;
        return false;
    }
    slot.capacityBytes = rounded;
    return true;
}

bool GSDx11PresentReadback::EnsureTex2DSlot(ID3D11Device *device,
                                            Tex2DSlot &slot,
                                            uint32_t width,
                                            uint32_t height) noexcept
{
    if (!device || width == 0u || height == 0u)
        return false;
    if (slot.stagingTex && slot.width == width && slot.height == height)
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

    if (FAILED(device->CreateTexture2D(&td, nullptr, slot.stagingTex.ReleaseAndGetAddressOf())))
    {
        slot.width = 0u;
        slot.height = 0u;
        return false;
    }
    slot.width = width;
    slot.height = height;
    return true;
}

bool GSDx11PresentReadback::WaitSlotFence(ID3D11Device *device,
                                          ID3D11DeviceContext *ctx,
                                          ID3D11Query *fence) noexcept
{
    if (!device || !ctx || !fence)
        return false;

    // Fast non-blocking check first (avoids Flush if already completed in async harvest).
    BOOL completed = FALSE;
    HRESULT hr = ctx->GetData(fence, &completed, sizeof(completed), D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (hr == S_OK && completed)
        return true;

    ctx->Flush();
    uint32_t spins = 0u;
    while (true)
    {
        hr = ctx->GetData(fence, &completed, sizeof(completed), 0u);
        if (hr == S_OK && completed)
            return true;
        if (hr != S_FALSE && hr != S_OK)
            return false;
        if (FAILED(device->GetDeviceRemovedReason()))
            return false;

        ++spins;
        if (spins < 64u)
            YieldProcessor();
        else
            ::Sleep(0u);
    }
}

bool GSDx11PresentReadback::HarvestBufferSlot(ID3D11Device *device,
                                              ID3D11DeviceContext *ctx,
                                              BufferSlot &slot,
                                              uint8_t *hostVram,
                                              uint32_t hostVramSize,
                                              GSDx11PageMask &outResolvedPages) noexcept
{
    if (!slot.pending)
        return true;

    if (!WaitSlotFence(device, ctx, slot.fence.Get()))
        return false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(slot.stagingBuf.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)))
        return false;

    const auto *srcBase = static_cast<const uint8_t *>(mapped.pData);
    for (size_t i = 0u; i < slot.ranges.size(); ++i)
    {
        const ByteRange &r = slot.ranges[i];
        const uint32_t stgOff = slot.stagingOffsets[i];
        const uint32_t len = (r.end > r.start) ? (r.end - r.start) : 0u;
        if (len > 0u && r.end <= hostVramSize && stgOff + len <= slot.capacityBytes)
        {
            std::memcpy(hostVram + r.start, srcBase + stgOff, len);
        }
    }

    ctx->Unmap(slot.stagingBuf.Get(), 0u);
    outResolvedPages.UnionWith(slot.pendingPages);
    slot.pending = false;
    slot.pendingPages.Clear();
    slot.ranges.clear();
    slot.stagingOffsets.clear();
    return true;
}

bool GSDx11PresentReadback::PullDisplayRectPages(ID3D11Device *device,
                                                 ID3D11DeviceContext *ctx,
                                                 ID3D11Buffer *writableVramBuf,
                                                 uint8_t *hostVram,
                                                 uint32_t hostVramSize,
                                                 const GSDx11PageMask &dirtyPages,
                                                 const GSDx11PageMask &displayPages,
                                                 bool asyncHarvest,
                                                 GSDx11PageMask &outResolvedPages) noexcept
{
    outResolvedPages.Clear();
    if (!device || !ctx || !writableVramBuf || !hostVram)
        return false;

    const GSDx11PageMask toCopy = dirtyPages.Intersect(displayPages);
    const uint32_t maxBytes = std::min<uint32_t>(vramSizeBytes_, hostVramSize);

    // 1. If async mode is enabled and the OTHER slot has a pending copy from frame N-1,
    //    harvest it first while frame N's commands are being queued.
    const uint32_t prevIdx = (bufWriteIdx_ + 1u) % kSlotCount;
    if (asyncHarvest && bufSlots_[prevIdx].pending)
    {
        if (!HarvestBufferSlot(device, ctx, bufSlots_[prevIdx], hostVram, hostVramSize, outResolvedPages))
            return false;
    }

    if (!toCopy.Any())
        return true;

    BufferSlot &writeSlot = bufSlots_[bufWriteIdx_];
    if (writeSlot.pending)
    {
        if (!HarvestBufferSlot(device, ctx, writeSlot, hostVram, hostVramSize, outResolvedPages))
            return false;
    }

    // 2. Pack contiguous dirty page runs tightly into writeSlot's compact display staging buffer.
    writeSlot.ranges.clear();
    writeSlot.stagingOffsets.clear();
    uint32_t totalBytes = 0u;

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
        const uint32_t byteEnd = std::min<uint32_t>(runEnd * kDx11PageSizeBytes, maxBytes);
        if (byteStart < byteEnd)
        {
            writeSlot.ranges.push_back(ByteRange{byteStart, byteEnd});
            writeSlot.stagingOffsets.push_back(totalBytes);
            totalBytes += (byteEnd - byteStart);
        }
    }

    if (totalBytes == 0u)
        return true;

    if (!EnsureBufferSlotCapacity(device, writeSlot, totalBytes))
        return false;

    for (size_t i = 0u; i < writeSlot.ranges.size(); ++i)
    {
        const ByteRange &r = writeSlot.ranges[i];
        D3D11_BOX srcBox{};
        srcBox.left = r.start;
        srcBox.right = r.end;
        srcBox.top = 0u;
        srcBox.bottom = 1u;
        srcBox.front = 0u;
        srcBox.back = 1u;
        ctx->CopySubresourceRegion(
            writeSlot.stagingBuf.Get(), 0u, writeSlot.stagingOffsets[i], 0u, 0u,
            writableVramBuf, 0u, &srcBox);
    }

    ctx->End(writeSlot.fence.Get());
    writeSlot.pending = true;
    writeSlot.pendingPages = toCopy;

    if (asyncHarvest)
    {
        // Kick GPU copy asynchronously; frame N will be harvested on frame N+1.
        ctx->Flush();
        bufWriteIdx_ = prevIdx;
        return true;
    }

    // Synchronous fenced harvest of ONLY the display rect staging buffer.
    const bool ok = HarvestBufferSlot(device, ctx, writeSlot, hostVram, hostVramSize, outResolvedPages);
    bufWriteIdx_ = prevIdx;
    return ok;
}

bool GSDx11PresentReadback::HarvestTex2DSlot(ID3D11Device *device,
                                             ID3D11DeviceContext *ctx,
                                             Tex2DSlot &slot,
                                             std::vector<uint8_t> &outPixels) noexcept
{
    if (!slot.pending)
        return true;

    if (!WaitSlotFence(device, ctx, slot.fence.Get()))
        return false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(slot.stagingTex.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)))
        return false;

    const uint32_t rowBytes = slot.width * 4u;
    outPixels.resize(static_cast<size_t>(rowBytes) * slot.height);
    const auto *src = static_cast<const uint8_t *>(mapped.pData);
    for (uint32_t y = 0u; y < slot.height; ++y)
    {
        std::memcpy(outPixels.data() + static_cast<size_t>(y) * rowBytes,
                    src + static_cast<size_t>(y) * mapped.RowPitch,
                    rowBytes);
    }

    ctx->Unmap(slot.stagingTex.Get(), 0u);
    slot.pending = false;
    return true;
}

bool GSDx11PresentReadback::SubmitAndHarvestRtv2D(ID3D11Device *device,
                                                  ID3D11DeviceContext *ctx,
                                                  ID3D11Texture2D *rtvTex,
                                                  uint32_t width,
                                                  uint32_t height,
                                                  bool asyncHarvest,
                                                  std::vector<uint8_t> &outPixels) noexcept
{
    if (!device || !ctx || !rtvTex || width == 0u || height == 0u)
        return false;

    const uint32_t prevIdx = (texWriteIdx_ + 1u) % kSlotCount;
    bool harvestedPrev = false;
    if (asyncHarvest && texSlots_[prevIdx].pending)
    {
        if (!HarvestTex2DSlot(device, ctx, texSlots_[prevIdx], outPixels))
            return false;
        harvestedPrev = true;
    }

    Tex2DSlot &writeSlot = texSlots_[texWriteIdx_];
    if (writeSlot.pending)
    {
        if (!HarvestTex2DSlot(device, ctx, writeSlot, outPixels))
            return false;
    }

    if (!EnsureTex2DSlot(device, writeSlot, width, height))
        return false;

    D3D11_BOX srcBox{};
    srcBox.left = 0u;
    srcBox.right = width;
    srcBox.top = 0u;
    srcBox.bottom = height;
    srcBox.front = 0u;
    srcBox.back = 1u;
    ctx->CopySubresourceRegion(writeSlot.stagingTex.Get(), 0u, 0u, 0u, 0u, rtvTex, 0u, &srcBox);
    ctx->End(writeSlot.fence.Get());
    writeSlot.pending = true;

    if (asyncHarvest && harvestedPrev)
    {
        ctx->Flush();
        texWriteIdx_ = prevIdx;
        return true;
    }

    // First frame or synchronous mode: harvest immediately so caller gets valid pixels.
    const bool ok = HarvestTex2DSlot(device, ctx, writeSlot, outPixels);
    texWriteIdx_ = prevIdx;
    return ok;
}

bool GSDx11PresentReadback::DrainPendingAsyncSlots(ID3D11Device *device,
                                                   ID3D11DeviceContext *ctx,
                                                   uint8_t *hostVram,
                                                   uint32_t hostVramSize,
                                                   GSDx11PageMask &outResolvedPages) noexcept
{
    outResolvedPages.Clear();
    for (uint32_t i = 0u; i < kSlotCount; ++i)
    {
        if (bufSlots_[i].pending)
        {
            if (!HarvestBufferSlot(device, ctx, bufSlots_[i], hostVram, hostVramSize, outResolvedPages))
                return false;
        }
    }
    return true;
}

double GSDx11FramePacingStats::QueryNowMs() noexcept
{
    static const double kInvFreqMs = []() noexcept -> double
    {
        LARGE_INTEGER freq{};
        ::QueryPerformanceFrequency(&freq);
        return (freq.QuadPart > 0) ? (1000.0 / static_cast<double>(freq.QuadPart)) : 0.0;
    }();
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * kInvFreqMs;
}

void GSDx11FramePacingStats::Reset() noexcept
{
    hostPresentCount_ = 0ull;
    guestFlipCount_ = 0ull;
    lastVsyncTick_ = 0ull;
    lastSourceFbp_ = 0xFFFFFFFFu;
    hasPrevSample_ = false;
    lastHostWallMs_ = 0.0;
    lastGuestWallMs_ = 0.0;
    hostWindowMs_.fill(0.0);
    hostWindowWrite_ = 0u;
    hostWindowCount_ = 0u;
    guestWindowMs_.fill(0.0);
    guestWindowWrite_ = 0u;
    guestWindowCount_ = 0u;
}

void GSDx11FramePacingStats::RecordAfterHarvest(bool diagEnabled,
                                                uint64_t vsyncTick,
                                                uint32_t sourceFbp) noexcept
{
    ++hostPresentCount_;
    const bool isGuestFlip =
        (!hasPrevSample_) || (vsyncTick != lastVsyncTick_) || (sourceFbp != lastSourceFbp_);
    if (isGuestFlip)
        ++guestFlipCount_;

    lastVsyncTick_ = vsyncTick;
    lastSourceFbp_ = sourceFbp;

    // E.10: When diagnostics are OFF, skip QPC and window writes on the hot path.
    if (!diagEnabled)
    {
        hasPrevSample_ = true;
        return;
    }

    const double nowMs = QueryNowMs();
    if (hasPrevSample_)
    {
        const double hostDt = nowMs - lastHostWallMs_;
        hostWindowMs_[hostWindowWrite_] = (hostDt >= 0.0) ? hostDt : 0.0;
        hostWindowWrite_ = (hostWindowWrite_ + 1u) % kWindowSize;
        if (hostWindowCount_ < kWindowSize)
            ++hostWindowCount_;

        if (isGuestFlip && lastGuestWallMs_ > 0.0)
        {
            const double guestDt = nowMs - lastGuestWallMs_;
            guestWindowMs_[guestWindowWrite_] = (guestDt >= 0.0) ? guestDt : 0.0;
            guestWindowWrite_ = (guestWindowWrite_ + 1u) % kWindowSize;
            if (guestWindowCount_ < kWindowSize)
                ++guestWindowCount_;
        }
    }

    lastHostWallMs_ = nowMs;
    if (isGuestFlip)
        lastGuestWallMs_ = nowMs;
    hasPrevSample_ = true;
}

void GSDx11FramePacingStats::ComputePercentiles(const std::array<double, kWindowSize> &samples,
                                                uint32_t count,
                                                double &outP95,
                                                double &outP99,
                                                double &outWorst) noexcept
{
    outP95 = 0.0;
    outP99 = 0.0;
    outWorst = 0.0;
    if (count == 0u)
        return;

    std::array<double, kWindowSize> sorted{};
    std::copy_n(samples.begin(), count, sorted.begin());
    std::sort(sorted.begin(), sorted.begin() + count);

    const uint32_t idx95 = std::min<uint32_t>(count - 1u, (count * 95u) / 100u);
    const uint32_t idx99 = std::min<uint32_t>(count - 1u, (count * 99u) / 100u);
    outP95 = sorted[idx95];
    outP99 = sorted[idx99];
    outWorst = sorted[count - 1u];
}

GSDx11FramePacingSummary GSDx11FramePacingStats::ComputeSummary() const noexcept
{
    GSDx11FramePacingSummary s{};
    s.hostPresentCount = hostPresentCount_;
    s.guestFlipCount = guestFlipCount_;
    ComputePercentiles(hostWindowMs_, hostWindowCount_, s.hostP95Ms, s.hostP99Ms, s.hostWorstMs);
    ComputePercentiles(guestWindowMs_, guestWindowCount_, s.guestP95Ms, s.guestP99Ms, s.guestWorstMs);
    return s;
}

} // namespace ps2x::gs::dx11

#endif // defined(_WIN32)
```

---

### 现有 DX11 文件的落盘补丁

=== FILE: src/lib/gs/dx11/gs_dx11_vram.h ===
```cpp
// === 增量补丁：在 GSDx11Vram 中新增按页拉回与 Present 显示矩形读回入口 ===
// 需包含：#include "gs_dx11_present.h"
// 并在成员中持有：ps2x::gs::dx11::GSDx11PresentReadback presentReadback_;

public:
    bool PullGpuDisplayRect(ID3D11Device *device,
                            ID3D11DeviceContext *ctx,
                            uint8_t *hostVram,
                            uint32_t hostVramSize,
                            const ps2x::gs::dx11::GSDx11PageMask &displayPages,
                            bool asyncHarvest) noexcept;

    bool PullGpuSelectedPages(ID3D11Device *device,
                              ID3D11DeviceContext *ctx,
                              uint8_t *hostVram,
                              uint32_t hostVramSize,
                              const ps2x::gs::dx11::GSDx11PageMask &requestedPages) noexcept;

    bool PullGpuFull4MiB(ID3D11Device *device,
                         ID3D11DeviceContext *ctx,
                         uint8_t *hostVram,
                         uint32_t hostVramSize) noexcept;
```

=== FILE: src/lib/gs/dx11/gs_dx11_vram.cpp ===
```cpp
// === 完整落盘函数块：加入 gs_dx11_vram.cpp ===
// 在 GSDx11Vram::Initialize 中调用 presentReadback_.Initialize(dev, vramSizeBytes)，
// 在 Reset() 中调用 presentReadback_.Reset()，在 Shutdown() 中调用 presentReadback_.Shutdown()。

bool GSDx11Vram::PullGpuDisplayRect(ID3D11Device *device,
                                    ID3D11DeviceContext *ctx,
                                    uint8_t *hostVram,
                                    uint32_t hostVramSize,
                                    const ps2x::gs::dx11::GSDx11PageMask &displayPages,
                                    bool asyncHarvest) noexcept
{
    ps2x::gs::dx11::GSDx11PageMask resolved{};
    const bool ok = presentReadback_.PullDisplayRectPages(
        device,
        ctx,
        gpuBuf_.Get(),
        hostVram,
        hostVramSize,
        rtResolve_.DirtyPages(),
        displayPages,
        asyncHarvest,
        resolved);
    if (!ok)
        return false;

    if (resolved.Any())
    {
        // 仅清除本次实际回写到 hostVram 的显示区脏页；非显示区页继续留在 GPU，避免多余拷贝。
        rtResolve_.ClearResolvedPages(resolved);
    }
    return true;
}

bool GSDx11Vram::PullGpuSelectedPages(ID3D11Device *device,
                                      ID3D11DeviceContext *ctx,
                                      uint8_t *hostVram,
                                      uint32_t hostVramSize,
                                      const ps2x::gs::dx11::GSDx11PageMask &requestedPages) noexcept
{
    // 若存在未收割的异步 Present 槽，先排空以保证主机内存一致性。
    ps2x::gs::dx11::GSDx11PageMask drained{};
    if (!presentReadback_.DrainPendingAsyncSlots(device, ctx, hostVram, hostVramSize, drained))
        return false;
    if (drained.Any())
        rtResolve_.ClearResolvedPages(drained);

    return rtResolve_.ResolveGpuBufferPagesToHost(
        device, ctx, gpuBuf_.Get(), hostVram, hostVramSize, requestedPages);
}

bool GSDx11Vram::PullGpuFull4MiB(ID3D11Device *device,
                                 ID3D11DeviceContext *ctx,
                                 uint8_t *hostVram,
                                 uint32_t hostVramSize) noexcept
{
    ps2x::gs::dx11::GSDx11PageMask allPages{};
    allPages.SetAll();
    return PullGpuSelectedPages(device, ctx, hostVram, hostVramSize, allPages);
}
```

=== FILE: src/lib/gs/dx11/gs_dx11_backend.cpp ===
```cpp
// === 完整替换：GSDx11Backend::Present（原 backend.cpp 338-351 行） ===
// 需在 GSDx11Config 中新增默认 OFF 的两项配置：
//   bool enableDisplayRectPresent = false; // 环境变量 PS2X_DX11_PRESENT_RECT=1 开启
//   bool enableAsyncPresentHarvest = false; // 环境变量 PS2X_DX11_PRESENT_ASYNC=1 开启（依赖前者）
// 并在 GSDx11Backend 成员中持有：
//   ps2x::gs::dx11::GSDx11FramePacingStats framePacing_{};

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    const ps2x::gs::dx11::GSDx11DisplayDecodeResult disp =
        ps2x::gs::dx11::DecodePresentationDisplayInfo(request);

    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        if (hwBound_.valid)
        {
            UnbindGpuStateLocked();
        }

        if (vram_ && device_ && device_->Device() && device_->Context())
        {
            bool pullOk = true;
            if (cfg_.enableDisplayRectPresent && disp.valid)
            {
                // 只回拷显示矩形脏页，避免每帧整块 4 MiB CopyResource + 阻塞全量 Map。
                pullOk = vram_->PullGpuDisplayRect(
                    device_->Device(),
                    device_->Context(),
                    hostVram_,
                    hostVramSize_,
                    disp.combinedPages,
                    cfg_.enableAsyncPresentHarvest);
            }
            else
            {
                // 默认关闭新路径或显示矩形无效时，保持既有整块 PullGpu 语义。
                pullOk = vram_->PullGpuFull4MiB(
                    device_->Device(),
                    device_->Context(),
                    hostVram_,
                    hostVramSize_);
            }

            if (!pullOk)
            {
                OnDeviceLostLocked();
            }
        }

        if (vertexRing_)
            vertexRing_->EndFrame();
        if (constRing_)
            constRing_->EndFrame();
    }

    // R2-27 / E.16：frameWall 时间戳严格打在 pull/收割完成之后，
    // 并将 guest_flip_hz (vsyncTick/sourceFbp) 与 host_hz 分开统计。
    framePacing_.RecordAfterHarvest(cfg_.diagEnabled, request.vsyncTick, disp.sourceFbp);

    // 一期仍由被包裹的 GSCpuBackend 产出最终 PresentationFrame RGBA8 交 raylib 呈现。
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}

// === 明确整块 / 按页 PullGpu 触发点（供 ReadVram / SnapshotVram / Sync 调用） ===
uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_ && vram_ && device_ && device_->Device() && device_->Context())
    {
        const ps2x::gs::dx11::GSDx11PageMask pixelPage =
            ps2x::gs::dx11::ComputeSinglePixelVramPage(psm, base, bw, x, y);
        if (vram_->RtResolve().IntersectsDirtyPages(pixelPage))
        {
            auto *self = const_cast<GSDx11Backend *>(this);
            self->FlushPending();
            if (self->hwBound_.valid)
                self->UnbindGpuStateLocked();
            if (!self->vram_->PullGpuSelectedPages(
                    self->device_->Device(),
                    self->device_->Context(),
                    self->hostVram_,
                    self->hostVramSize_,
                    pixelPage))
            {
                self->OnDeviceLostLocked();
            }
        }
    }
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_ && vram_ && device_ && device_->Device() && device_->Context())
    {
        auto *self = const_cast<GSDx11Backend *>(this);
        self->FlushPending();
        if (self->hwBound_.valid)
            self->UnbindGpuStateLocked();
        if (!self->vram_->PullGpuFull4MiB(
                self->device_->Device(),
                self->device_->Context(),
                self->hostVram_,
                self->hostVramSize_))
        {
            self->OnDeviceLostLocked();
        }
    }
    if (cpu_)
        cpu_->SnapshotVram(out);
    else
        out.clear();
}

void GSDx11Backend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_ && vram_ && device_ && device_->Device() && device_->Context())
    {
        FlushPending();
        if (hwBound_.valid)
            UnbindGpuStateLocked();

        // Presentation 的读回交给 Present() 按显示矩形处理；
        // Finish / LocalToHost / DebugReadback 显式整块拉回，Reset 不拉回。
        if (reason == GSSyncReason::Finish ||
            reason == GSSyncReason::LocalToHost ||
            reason == GSSyncReason::DebugReadback)
        {
            if (!vram_->PullGpuFull4MiB(
                    device_->Device(),
                    device_->Context(),
                    hostVram_,
                    hostVramSize_))
            {
                OnDeviceLostLocked();
            }
        }
    }
    if (cpu_)
        cpu_->Sync(reason);
}
```

=== FILE: CMakeLists.txt ===
```cmake
# === 增量补丁：仅在 WIN32 且 PS2X_ENABLE_DX11 为 ON 时加入 gs_dx11_present.cpp ===
if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_present.cpp
    )
endif()
```

---

### 未验证 / 风险

1. **未实机编译与实测（HD 4400 / MSVC）**：以上代码未在目标仓库实际编译或运行，未测量显示矩形 `CopySubresourceRegion` 与双槽异步收割在 i3-4170 + DDR3-1333 + HD 4400（驱动 `20.19.15.4531`）上的真实拷贝带宽下降幅度与 `guest_flip_hz` p95/p99 变化。
2. **`GSFrameReg::fbp` 单位口径核对（资料中未见 `GSCpuBackend::Present` 原文，需自行验证）**：`DecodeCircuit` 将 `DISPFB.FBP`（页索引，9 bit）乘以 `32` 转换为 256 字节块索引，以便与 `ComputeFramebufferRectPages` 的 `fbpBlocks >> 5` 一致；若仓库中 `GSFrameReg::fbp` 实际存的是**页索引**而非块索引，则 `preferredSource.fbp` 与 `contextFrames[i].fbp` 传入 `ComputeFramebufferRectPages` 前需乘 `32`（否则页集算错导致画面缺失）。落地前请核对 `gs_cpu_backend.cpp` 中 `fbp` 的乘数。
3. **异步收割（`enableAsyncPresentHarvest=true`）的 1 帧延迟与 `hostVram_` 并发**：
   - 开启 `PS2X_DX11_PRESENT_ASYNC=1` 时，第 `N` 帧的 GPU 拷贝会在第 `N+1` 帧 `Present` 收割，意味着呈现画面比当前提交滞后 1 帧；若游戏在同一帧内对同一 `fbp` 立即执行 CPU 回退绘制或 `ReadVram`，`PullGpuSelectedPages` 会先调用 `DrainPendingAsyncSlots` 保守排空以保正确性，但这会抵消该帧的异步收益。
   - **待实测项**：默认关闭 `enableAsyncPresentHarvest`，需在实机上对比同步按矩形回拷（`PRESENT_RECT=1`）与异步双槽收割（`PRESENT_RECT=1` + `PRESENT_ASYNC=1`）的 `guest_flip_hz` p95/p99、最长慢帧及输入延迟。
4. **2D RTV 直出绕过 `cpu_->Present`（待实测 / 未验证）**：`SubmitAndHarvestRtv2D` 已提供双槽 2D staging 纹理接口，但一期仍默认经 `cpu_->Present(request)` 输出 RGBA8，以保证 `PMODE` 双电路混合、`SMODE2` 隔行扫描与 `BGCOLOR` 语义完全一致；直接用 2D RTV 绕过 `cpu_->Present` 的条件判定尚未接通，需在 HW_RT 主路径稳定后单独验证。
5. **`GSDx11Vram` 与既有 `gpuColor_ | gpuZ_` 页集的衔接**：补丁中 `PullGpuDisplayRect` 使用 `rtResolve_.DirtyPages()`（修复 #3 引入的独立 GPU 脏页位图）；落地时需确认所有 GPU 写入批次（含原有 UAV 路径）都在提交后调用 `vram_->NotifyGpuPagesWritten(writtenPages)`，避免遗漏脏页导致显示矩形未更新。
WebChannel 会话已建立并关闭 (SID=HBloqI...0GZg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_658c337598544dbe responseId=rc_3b2dfcd155e197d1
生成遥测: 出 12.0K tok · 解码 147.3 t/s (峰值 522) · 端到端 103.5 t/s · 首字 29.4s · 总 115.9s

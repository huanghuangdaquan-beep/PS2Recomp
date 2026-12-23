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
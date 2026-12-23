// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp
#include "gs_dx11_non_indexed_tex.h"

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>

bool GSDx11NonIndexedTex::IsSupportedPsm(uint8_t psm) noexcept
{
    const uint8_t masked = static_cast<uint8_t>(psm & 0x3Fu);
    return masked == GS_PSM_CT32 || masked == GS_PSM_CT24 ||
           masked == GS_PSM_CT16 || masked == GS_PSM_CT16S;
}

GSDx11PageSet GSDx11NonIndexedTex::ComputeCoveredPages(const GSTex0Reg &tex0,
                                                       uint16_t width,
                                                       uint16_t height) noexcept
{
    GSDx11PageSet pages{};
    if (width == 0u || height == 0u) return pages;
    const uint32_t bw = (tex0.tbw != 0u) ? tex0.tbw : 1u;
    const uint8_t psm = static_cast<uint8_t>(tex0.psm & 0x3Fu);
    const GSDx11Bbox box{0, 0, static_cast<int32_t>(width - 1u), static_cast<int32_t>(height - 1u)};
    // tex0.tbp0 已是 256B 块单位，直接传入页估计函数（切勿 <<5）
    return EstimateTargetPagesFast(tex0.tbp0, bw, psm, box);
}

void GSDx11NonIndexedTex::MarkStickyFallback(const char *reason) noexcept
{
    stickyFallback_ = true;
    ready_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "unknown");
}

bool GSDx11NonIndexedTex::Initialize(GSDx11Device &device,
                                     const uint8_t *hostVram,
                                     uint32_t vramSize) noexcept
{
    Shutdown();
    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = vramSize;
    stickyFallback_ = false;
    lastError_[0] = '\0';

    if (!device.Ready() || device.Device() == nullptr || device.Context() == nullptr ||
        hostVram_ == nullptr || vramSize_ < 4u)
    {
        MarkStickyFallback("non-indexed tex init: device or hostVram not ready");
        return false;
    }

    // 能力探测：确认 HD4400 驱动支持 R8G8B8A8_UNORM 2D 纹理 + Load/Sample
    UINT support = 0u;
    const HRESULT hr = device.Device()->CheckFormatSupport(DXGI_FORMAT_R8G8B8A8_UNORM, &support);
    const UINT required = D3D11_FORMAT_SUPPORT_TEXTURE2D |
                          D3D11_FORMAT_SUPPORT_SHADER_LOAD |
                          D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
    if (FAILED(hr) || (support & required) != required)
    {
        MarkStickyFallback("non-indexed tex init: R8G8B8A8_UNORM format support missing");
        return false;
    }

    // 预留常用 256x256 解码 scratch（256 KiB），减少首帧抖动
    scratchRgba8_.reserve(256u * 256u);
    ready_ = true;
    return true;
}

void GSDx11NonIndexedTex::ReleaseEntryResources(TexEntry &entry) noexcept
{
    if (entry.tex)
    {
        const uint64_t bytes = static_cast<uint64_t>(entry.allocW) *
                               static_cast<uint64_t>(entry.allocH) * 4ull;
        totalAllocBytes_ = (totalAllocBytes_ >= bytes) ? (totalAllocBytes_ - bytes) : 0ull;
        stats_.allocBytes = totalAllocBytes_;
    }
    entry.srv.Reset();
    entry.tex.Reset();
    entry.allocW = 0u;
    entry.allocH = 0u;
    entry.valid = false;
    entry.coveredPages.clearAll();
}

void GSDx11NonIndexedTex::Shutdown() noexcept
{
    for (auto &e : cache_)
    {
        ReleaseEntryResources(e);
        e.lastUseSeq = 0ull;
        e.key = TexKey{};
    }
    scratchRgba8_.clear();
    scratchRgba8_.shrink_to_fit();
    totalAllocBytes_ = 0ull;
    stats_.allocBytes = 0ull;
    useSeq_ = 0ull;
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    ready_ = false;
}

void GSDx11NonIndexedTex::Reset() noexcept
{
    for (auto &e : cache_)
    {
        e.valid = false;
        e.coveredPages.clearAll();
        e.lastUseSeq = 0ull;
    }
    useSeq_ = 0ull;
    ++stats_.fullInvalidations;
}

void GSDx11NonIndexedTex::InvalidateAll() noexcept
{
    for (auto &e : cache_)
    {
        e.valid = false;
        e.coveredPages.clearAll();
    }
    ++stats_.fullInvalidations;
}

void GSDx11NonIndexedTex::InvalidatePages(const GSDx11PageSet &writtenPages) noexcept
{
    if (writtenPages.isEmpty()) return;
    for (auto &e : cache_)
    {
        if (e.valid && e.coveredPages.intersects(writtenPages))
        {
            // 仅标失效，保留 tex/srv 物理分配，下次重上传时直接 UpdateSubresource 复用
            e.valid = false;
            e.coveredPages.clearAll();
            ++stats_.pageInvalidations;
        }
    }
}

void GSDx11NonIndexedTex::EnforceMemoryBudget(uint64_t incomingBytes, size_t protectedIdx) noexcept
{
    while (totalAllocBytes_ + incomingBytes > kMaxCacheBytes)
    {
        size_t victim = kCacheCapacity;
        uint64_t oldestSeq = UINT64_MAX;
        for (size_t i = 0u; i < kCacheCapacity; ++i)
        {
            if (i == protectedIdx || !cache_[i].tex) continue;
            // 优先释放已失效槽，其次释放最久未用有效槽
            const uint64_t rank = cache_[i].valid ? cache_[i].lastUseSeq : 0ull;
            if (victim == kCacheCapacity || rank < oldestSeq)
            {
                oldestSeq = rank;
                victim = i;
            }
        }
        if (victim == kCacheCapacity) break;
        ReleaseEntryResources(cache_[victim]);
        ++stats_.evictions;
    }
}

void GSDx11NonIndexedTex::DecodeToScratchRgba8(const GSTex0Reg &tex0,
                                               uint32_t texW,
                                               uint32_t texH) noexcept
{
    scratchRgba8_.resize(static_cast<size_t>(texW) * static_cast<size_t>(texH));
    const uint32_t bp = tex0.tbp0;
    const uint32_t bw = (tex0.tbw != 0u) ? tex0.tbw : 1u;
    const uint8_t psm = static_cast<uint8_t>(tex0.psm & 0x3Fu);
    uint8_t *vramMut = const_cast<uint8_t *>(hostVram_);

    for (uint32_t y = 0u; y < texH; ++y)
    {
        uint32_t *dstRow = scratchRgba8_.data() + static_cast<size_t>(y) * texW;
        for (uint32_t x = 0u; x < texW; ++x)
        {
            uint32_t packed = 0u;
            switch (psm)
            {
            case GS_PSM_CT32:
                // 小端 R,G,B,A 字节序直接匹配 DXGI_FORMAT_R8G8B8A8_UNORM
                packed = GSMem::ReadCT32(vramMut, bp, bw, x, y);
                break;
            case GS_PSM_CT24:
                // 高 8 位 Alpha 由 PS ApplyNonIndexedTexAlpha 按当前 TEXA(ta0/aem) 实时展开
                packed = GSMem::ReadCT24(vramMut, bp, bw, x, y) & 0x00FFFFFFu;
                break;
            case GS_PSM_CT16:
            case GS_PSM_CT16S:
            {
                const uint32_t raw16 = (psm == GS_PSM_CT16)
                                           ? GSMem::ReadCT16(vramMut, bp, bw, x, y)
                                           : GSMem::ReadCT16S(vramMut, bp, bw, x, y);
                const uint32_t r = (raw16 & 0x1Fu) << 3u;
                const uint32_t g = ((raw16 >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw16 >> 10u) & 0x1Fu) << 3u;
                // bit15 展开为 0xFF/0x00，交由 PS 按 >=0x80 实时套用 ta1/ta0/aem
                const uint32_t a = ((raw16 >> 15u) & 1u) != 0u ? 0xFFu : 0x00u;
                packed = r | (g << 8u) | (b << 16u) | (a << 24u);
                break;
            }
            default:
                packed = 0u;
                break;
            }
            dstRow[x] = packed;
        }
    }
}

ID3D11ShaderResourceView *GSDx11NonIndexedTex::EnsureTexSrv(const GSTex0Reg &tex0,
                                                            uint16_t width,
                                                            uint16_t height,
                                                            uint32_t vramWriteEpoch) noexcept
{
    if (!Ready() || device_ == nullptr || !device_->Ready() || hostVram_ == nullptr)
        return nullptr;

    const uint8_t psm = static_cast<uint8_t>(tex0.psm & 0x3Fu);
    if (!IsSupportedPsm(psm) || width == 0u || height == 0u ||
        width > kMaxTexDim || height > kMaxTexDim)
    {
        return nullptr;
    }

    const TexKey key{
        tex0.tbp0,
        static_cast<uint8_t>((tex0.tbw != 0u) ? tex0.tbw : 1u),
        psm,
        width,
        height,
        vramWriteEpoch,
    };

    // 1. 命中查找
    for (auto &e : cache_)
    {
        if (e.valid && e.key == key && e.srv)
        {
            e.lastUseSeq = ++useSeq_;
            ++stats_.hits;
            return e.srv.Get();
        }
    }
    ++stats_.misses;

    // 2. 选择槽位：优先选失效且可直接复用的最小适配槽 -> 任意失效槽 -> LRU 最旧槽
    size_t slotIdx = kCacheCapacity;
    uint32_t bestArea = UINT32_MAX;
    const uint32_t reqArea = static_cast<uint32_t>(width) * static_cast<uint32_t>(height);
    for (size_t i = 0u; i < kCacheCapacity; ++i)
    {
        const auto &e = cache_[i];
        if (!e.valid && e.tex && e.allocW >= width && e.allocH >= height)
        {
            const uint32_t area = static_cast<uint32_t>(e.allocW) * static_cast<uint32_t>(e.allocH);
            if (area <= reqArea * 4u && area < bestArea)
            {
                bestArea = area;
                slotIdx = i;
            }
        }
    }
    if (slotIdx == kCacheCapacity)
    {
        for (size_t i = 0u; i < kCacheCapacity; ++i)
        {
            if (!cache_[i].valid)
            {
                slotIdx = i;
                break;
            }
        }
    }
    if (slotIdx == kCacheCapacity)
    {
        uint64_t oldest = UINT64_MAX;
        for (size_t i = 0u; i < kCacheCapacity; ++i)
        {
            if (cache_[i].lastUseSeq < oldest)
            {
                oldest = cache_[i].lastUseSeq;
                slotIdx = i;
            }
        }
        ++stats_.evictions;
    }

    TexEntry &slot = cache_[slotIdx];
    const uint32_t curArea = static_cast<uint32_t>(slot.allocW) * static_cast<uint32_t>(slot.allocH);
    // 尺寸不足或原有分配过大（>4 倍面积）时重建，防止小纹理长期占用大槽位
    const bool canReuseAlloc = slot.tex && slot.srv &&
                               slot.allocW >= width && slot.allocH >= height &&
                               curArea <= reqArea * 4u;
    if (!canReuseAlloc)
    {
        ReleaseEntryResources(slot);
        const uint64_t needBytes = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4ull;
        EnforceMemoryBudget(needBytes, slotIdx);

        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1u;
        td.ArraySize = 1u;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1u;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        HRESULT hr = device_->Device()->CreateTexture2D(&td, nullptr, slot.tex.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slot.tex)
        {
            MarkStickyFallback("non-indexed tex: CreateTexture2D failed");
            return nullptr;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MostDetailedMip = 0u;
        sd.Texture2D.MipLevels = 1u;

        hr = device_->Device()->CreateShaderResourceView(slot.tex.Get(), &sd, slot.srv.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slot.srv)
        {
            slot.tex.Reset();
            MarkStickyFallback("non-indexed tex: CreateShaderResourceView failed");
            return nullptr;
        }

        slot.allocW = width;
        slot.allocH = height;
        totalAllocBytes_ += needBytes;
        stats_.allocBytes = totalAllocBytes_;
    }

    // 3. CPU 经 GSMem 解 swizzle 并子矩形上传至 [0..width, 0..height]
    //    PS 端使用 Texture2D.Load 整数坐标，复用更大物理槽位不会产生 UV 缩放误差
    DecodeToScratchRgba8(tex0, width, height);

    D3D11_BOX dstBox{};
    dstBox.left = 0u;
    dstBox.top = 0u;
    dstBox.front = 0u;
    dstBox.right = width;
    dstBox.bottom = height;
    dstBox.back = 1u;
    device_->Context()->UpdateSubresource(slot.tex.Get(), 0u, &dstBox,
                                          scratchRgba8_.data(), width * 4u, 0u);

    slot.key = key;
    slot.coveredPages = ComputeCoveredPages(tex0, width, height);
    slot.lastUseSeq = ++useSeq_;
    slot.valid = true;
    ++stats_.uploads;
    return slot.srv.Get();
}
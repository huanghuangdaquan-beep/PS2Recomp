// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.cpp
#include "gs_dx11_present_helper.h"

#include "ps2_gs_psmct16.h"
#include "ps2_gs_psmct16s.h"
#include "ps2_gs_psmct24.h"
#include "ps2_gs_psmct32.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr uint32_t kGsTotalPages = 512u;
constexpr uint32_t kPsmCt32 = 0x00u;
constexpr uint32_t kPsmCt24 = 0x01u;
constexpr uint32_t kPsmCt16 = 0x02u;
constexpr uint32_t kPsmCt16S = 0x0Au;

inline uint32_t Expand5To8(uint32_t v5) noexcept { return (v5 << 3u) | (v5 >> 2u); }

inline uint32_t Rgba5551ToRgba8888(uint16_t p16) noexcept
{
    return Expand5To8(p16 & 0x1Fu) |
           (Expand5To8((p16 >> 5u) & 0x1Fu) << 8u) |
           (Expand5To8((p16 >> 10u) & 0x1Fu) << 16u) |
           ((p16 & 0x8000u) ? 0xFF000000u : 0u);
}
} // namespace

void GSDx11PresentHelper::Shutdown() noexcept
{
    dynamicUploadSrv_.Reset();
    dynamicUploadTex_.Reset();
    stagingReadbackTex_.Reset();
    dynamicW_ = dynamicH_ = stagingW_ = stagingH_ = 0u;
    InvalidateCache();
}

void GSDx11PresentHelper::InvalidateCache() noexcept
{
    cacheValid_ = false;
    cachedW_ = cachedH_ = 0u;
    lastKey_ = GSDx11PresentStateKey{};
}

bool GSDx11PresentHelper::IsDeviceLostHr(HRESULT hr) noexcept
{
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG;
}

void GSDx11PresentHelper::ComputeDisplayPageMask(uint32_t fbpPages, uint32_t fbwBlocks, uint32_t psm,
                                                 uint32_t width, uint32_t height, uint64_t outMask[8]) noexcept
{
    std::memset(outMask, 0, sizeof(uint64_t) * 8u);
    if (width == 0u || height == 0u) return;

    const uint32_t bw = std::max(fbwBlocks, 1u);
    // CT32/CT24 每页 64x32；CT16/CT16S 每页 64x64（保守超集）
    const uint32_t pageH = (psm == kPsmCt16 || psm == kPsmCt16S) ? 64u : 32u;
    const uint32_t pagesX = std::max(1u, (width + 63u) / 64u);
    const uint32_t pagesY = std::max(1u, (height + pageH - 1u) / pageH);

    for (uint32_t py = 0u; py < pagesY; ++py)
    {
        for (uint32_t px = 0u; px < pagesX; ++px)
        {
            const uint32_t page = (fbpPages + py * bw + px) % kGsTotalPages;
            outMask[page >> 6u] |= (1ull << (page & 63u));
        }
    }
}

GSDx11PresentMode GSDx11PresentHelper::ResolvePresentMode(const GSDx11PresentStateKey &key,
                                                          const uint64_t dispMask[8],
                                                          const uint64_t gpuDirtyMask[8],
                                                          bool enablePresentReuse,
                                                          bool hasGpuPresentTexture,
                                                          uint64_t outPullMask[8]) const noexcept
{
    std::memset(outPullMask, 0, sizeof(uint64_t) * 8u);
    if (enablePresentReuse && cacheValid_ && (key == lastKey_) &&
        cachedW_ == key.width && cachedH_ == key.height && !cachedRgba_.empty())
    {
        return GSDx11PresentMode::ReuseLastFrame;
    }

    bool hasDirtyOverlap = false;
    for (uint32_t i = 0u; i < 8u; ++i)
    {
        outPullMask[i] = dispMask[i] & gpuDirtyMask[i];
        if (outPullMask[i] != 0ull) hasDirtyOverlap = true;
    }
    if (!hasDirtyOverlap) return GSDx11PresentMode::DirectCpuVram;

    if (hasGpuPresentTexture)
    {
        std::memset(outPullMask, 0, sizeof(uint64_t) * 8u); // 互斥防双拷
        return GSDx11PresentMode::GpuPresentReadback;
    }
    return GSDx11PresentMode::StagingMaskedPull;
}

bool GSDx11PresentHelper::DecodeVramDisplayToRgba8(const uint8_t *vram, uint32_t vramSize,
                                                   uint32_t fbpPages, uint32_t fbwBlocks, uint32_t psm,
                                                   uint32_t width, uint32_t height,
                                                   const GSDx11PresentStateKey &key) noexcept
{
    if (vram == nullptr || vramSize < (4u * 1024u * 1024u) || width == 0u || height == 0u) return false;

    const uint32_t baseBlocks = fbpPages << 5u; // R6-1：页单位转块单位
    const uint32_t bw = std::max(fbwBlocks, 1u);
    const size_t needBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    if (cachedRgba_.size() != needBytes) cachedRgba_.resize(needBytes);

    uint32_t *dst = reinterpret_cast<uint32_t *>(cachedRgba_.data());
    for (uint32_t y = 0u; y < height; ++y)
    {
        uint32_t *row = dst + static_cast<size_t>(y) * width;
        switch (psm)
        {
        case kPsmCt32:
            for (uint32_t x = 0u; x < width; ++x) row[x] = GSMem::ReadCT32(vram, baseBlocks, bw, x, y) | 0xFF000000u;
            break;
        case kPsmCt24:
            for (uint32_t x = 0u; x < width; ++x) row[x] = (GSMem::ReadCT24(vram, baseBlocks, bw, x, y) & 0x00FFFFFFu) | 0xFF000000u;
            break;
        case kPsmCt16:
            for (uint32_t x = 0u; x < width; ++x) row[x] = Rgba5551ToRgba8888(GSMem::ReadCT16(vram, baseBlocks, bw, x, y)) | 0xFF000000u;
            break;
        case kPsmCt16S:
            for (uint32_t x = 0u; x < width; ++x) row[x] = Rgba5551ToRgba8888(GSMem::ReadCT16S(vram, baseBlocks, bw, x, y)) | 0xFF000000u;
            break;
        default:
            return false;
        }
    }
    cachedW_ = width;
    cachedH_ = height;
    lastKey_ = key;
    cacheValid_ = true;
    return true;
}

bool GSDx11PresentHelper::EnsureDynamicTexture(ID3D11Device *dev, uint32_t width, uint32_t height, bool &outDeviceLost) noexcept
{
    outDeviceLost = false;
    if (dev == nullptr || width == 0u || height == 0u) return false;
    if (dynamicUploadTex_ && dynamicW_ == width && dynamicH_ == height) return true;

    dynamicUploadSrv_.Reset();
    dynamicUploadTex_.Reset();

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    HRESULT hr = dev->CreateTexture2D(&desc, nullptr, dynamicUploadTex_.GetAddressOf());
    if (FAILED(hr)) { outDeviceLost = IsDeviceLostHr(hr); return false; }

    hr = dev->CreateShaderResourceView(dynamicUploadTex_.Get(), nullptr, dynamicUploadSrv_.GetAddressOf());
    if (FAILED(hr)) { dynamicUploadTex_.Reset(); outDeviceLost = IsDeviceLostHr(hr); return false; }

    dynamicW_ = width;
    dynamicH_ = height;
    return true;
}

bool GSDx11PresentHelper::EnsureStagingTexture(ID3D11Device *dev, uint32_t width, uint32_t height, bool &outDeviceLost) noexcept
{
    outDeviceLost = false;
    if (dev == nullptr || width == 0u || height == 0u) return false;
    if (stagingReadbackTex_ && stagingW_ == width && stagingH_ == height) return true;

    stagingReadbackTex_.Reset();
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    const HRESULT hr = dev->CreateTexture2D(&desc, nullptr, stagingReadbackTex_.GetAddressOf());
    if (FAILED(hr)) { outDeviceLost = IsDeviceLostHr(hr); return false; }

    stagingW_ = width;
    stagingH_ = height;
    return true;
}

bool GSDx11PresentHelper::UploadFrameToTexture(GSDx11Device &device, const uint8_t *rgbaSrc, uint32_t srcPitchBytes,
                                               uint32_t width, uint32_t height, bool &outDeviceLost) noexcept
{
    outDeviceLost = false;
    ID3D11Device *dev = device.Device();
    ID3D11DeviceContext *ctx = device.Context();
    if (dev == nullptr || ctx == nullptr || rgbaSrc == nullptr || width == 0u || height == 0u) return false;
    if (!EnsureDynamicTexture(dev, width, height, outDeviceLost)) return false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(dynamicUploadTex_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped);
    if (FAILED(hr)) { outDeviceLost = IsDeviceLostHr(hr); return false; }

    const uint32_t rowBytes = width * 4u;
    const uint32_t copyPitch = (srcPitchBytes >= rowBytes) ? srcPitchBytes : rowBytes;
    uint8_t *dst = static_cast<uint8_t *>(mapped.pData);
    if (mapped.RowPitch == copyPitch && copyPitch == rowBytes)
    {
        std::memcpy(dst, rgbaSrc, static_cast<size_t>(rowBytes) * height);
    }
    else
    {
        for (uint32_t y = 0u; y < height; ++y)
            std::memcpy(dst + static_cast<size_t>(y) * mapped.RowPitch, rgbaSrc + static_cast<size_t>(y) * copyPitch, rowBytes);
    }
    ctx->Unmap(dynamicUploadTex_.Get(), 0u);
    return true;
}

bool GSDx11PresentHelper::ReadbackPresentTextureToCache(GSDx11Device &device, ID3D11Texture2D *gpuPresentTex,
                                                        uint32_t width, uint32_t height,
                                                        const GSDx11PresentStateKey &key, bool &outDeviceLost) noexcept
{
    outDeviceLost = false;
    ID3D11Device *dev = device.Device();
    ID3D11DeviceContext *ctx = device.Context();
    if (dev == nullptr || ctx == nullptr || gpuPresentTex == nullptr || width == 0u || height == 0u) return false;
    if (!EnsureStagingTexture(dev, width, height, outDeviceLost)) return false;

    ctx->CopyResource(stagingReadbackTex_.Get(), gpuPresentTex);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(stagingReadbackTex_.Get(), 0u, D3D11_MAP_READ, 0u, &mapped);
    if (FAILED(hr)) { outDeviceLost = IsDeviceLostHr(hr); return false; }

    const uint32_t rowBytes = width * 4u;
    const size_t needBytes = static_cast<size_t>(rowBytes) * height;
    if (cachedRgba_.size() != needBytes) cachedRgba_.resize(needBytes);

    const uint8_t *src = static_cast<const uint8_t *>(mapped.pData);
    for (uint32_t y = 0u; y < height; ++y)
        std::memcpy(cachedRgba_.data() + static_cast<size_t>(y) * rowBytes, src + static_cast<size_t>(y) * mapped.RowPitch, rowBytes);
    ctx->Unmap(stagingReadbackTex_.Get(), 0u);

    cachedW_ = width;
    cachedH_ = height;
    lastKey_ = key;
    cacheValid_ = true;
    return true;
}
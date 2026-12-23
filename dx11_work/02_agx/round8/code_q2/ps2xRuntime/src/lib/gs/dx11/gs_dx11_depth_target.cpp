// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.cpp
#include "gs_dx11_depth_target.h"

#include "gs_dx11_device.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
bool CheckFormatFlags(ID3D11Device *dev, DXGI_FORMAT fmt, UINT required) noexcept
{
    UINT support = 0u;
    return SUCCEEDED(dev->CheckFormatSupport(fmt, &support)) && ((support & required) == required);
}
} // namespace

void GSDx11DepthTarget::MarkStickyFallback(const char *reason) noexcept
{
    stickyFallback_ = true;
    ready_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "unknown");
}

bool GSDx11DepthTarget::Initialize(GSDx11Device &device, uint8_t *hostVram, uint32_t vramSize) noexcept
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
        MarkStickyFallback("depth target init: device or hostVram not ready");
        return false;
    }

    ID3D11Device *dev = device.Device();
    // 能力探测：D24_UNORM_S8_UINT（精确承接 PSM_Z24）与 D32_FLOAT（可选承接 PSM_Z32）
    caps_.supportsD24S8 =
        CheckFormatFlags(dev, DXGI_FORMAT_R24G8_TYPELESS, D3D11_FORMAT_SUPPORT_TEXTURE2D) &&
        CheckFormatFlags(dev, DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_FORMAT_SUPPORT_DEPTH_STENCIL) &&
        CheckFormatFlags(dev, DXGI_FORMAT_R24_UNORM_X8_TYPELESS,
                         D3D11_FORMAT_SUPPORT_SHADER_LOAD | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE);

    caps_.supportsD32F =
        CheckFormatFlags(dev, DXGI_FORMAT_R32_TYPELESS, D3D11_FORMAT_SUPPORT_TEXTURE2D) &&
        CheckFormatFlags(dev, DXGI_FORMAT_D32_FLOAT, D3D11_FORMAT_SUPPORT_DEPTH_STENCIL) &&
        CheckFormatFlags(dev, DXGI_FORMAT_R32_FLOAT,
                         D3D11_FORMAT_SUPPORT_SHADER_LOAD | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE);

    if (!caps_.supportsD24S8 && !caps_.supportsD32F)
    {
        MarkStickyFallback("depth target init: neither D24S8 nor D32F supported");
        return false;
    }

    ready_ = true;
    return true;
}

void GSDx11DepthTarget::ReleaseSlot(DepthSlot &slot) noexcept
{
    slot.staging.Reset();
    slot.srv.Reset();
    slot.dsv.Reset();
    slot.depthTex.Reset();
    slot.valid = false;
    slot.dirtyOnGpu = false;
    slot.dirtyPages.clearAll();
    slot.width = 0u;
    slot.height = 0u;
}

void GSDx11DepthTarget::Shutdown() noexcept
{
    for (auto &s : slots_) ReleaseSlot(s);
    useSeq_ = 0ull;
    caps_ = GSDx11DepthCaps{};
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    ready_ = false;
}

void GSDx11DepthTarget::Reset() noexcept
{
    for (auto &s : slots_)
    {
        s.valid = false;
        s.dirtyOnGpu = false;
        s.dirtyPages.clearAll();
        s.lastUseSeq = 0ull;
    }
    useSeq_ = 0ull;
}

bool GSDx11DepthTarget::HasDirtySlots() const noexcept
{
    for (const auto &s : slots_)
    {
        if (s.valid && s.dirtyOnGpu) return true;
    }
    return false;
}

bool GSDx11DepthTarget::CanBindDsvForPsm(uint8_t zpsm, bool allowLossyD32F) const noexcept
{
    if (!Ready()) return false;
    const uint8_t masked = static_cast<uint8_t>(zpsm & 0x3Fu);
    if (masked == GS_PSM_Z24) return caps_.supportsD24S8;
    if (masked == GS_PSM_Z32) return allowLossyD32F && caps_.supportsD32F;
    return false;
}

bool GSDx11DepthTarget::AcquireSlot(uint32_t zbp, uint32_t fbw, uint8_t zpsm,
                                    uint32_t width, uint32_t height,
                                    GSDx11DepthSlotView &outView) noexcept
{
    outView = GSDx11DepthSlotView{};
    if (!Ready() || device_ == nullptr || !device_->Ready()) return false;

    const uint8_t masked = static_cast<uint8_t>(zpsm & 0x3Fu);
    if (masked != GS_PSM_Z24 && masked != GS_PSM_Z32) return false;
    if ((masked == GS_PSM_Z24 && !caps_.supportsD24S8) ||
        (masked == GS_PSM_Z32 && !caps_.supportsD32F))
    {
        return false;
    }

    const uint32_t reqW = std::clamp(width, 64u, kMaxDim);
    const uint32_t reqH = std::clamp(height, 64u, kMaxDim);

    // 1. 命中查找（同 zbp/fbw/zpsm 且物理尺寸足够）
    for (auto &s : slots_)
    {
        if (s.valid && s.zbp == zbp && s.fbw == fbw && s.zpsm == masked &&
            s.width >= reqW && s.height >= reqH && s.dsv && s.srv)
        {
            s.lastUseSeq = ++useSeq_;
            outView = GSDx11DepthSlotView{s.dsv.Get(), s.srv.Get(), s.width, s.height, masked};
            return true;
        }
    }

    // 2. 选取槽位（空槽优先；槽满按 LRU 淘汰，淘汰前若脏先回拷 hostVram）
    size_t idx = kSlotCapacity;
    for (size_t i = 0u; i < kSlotCapacity; ++i)
    {
        if (!slots_[i].valid)
        {
            idx = i;
            break;
        }
    }
    if (idx == kSlotCapacity)
    {
        uint64_t oldest = UINT64_MAX;
        for (size_t i = 0u; i < kSlotCapacity; ++i)
        {
            if (slots_[i].lastUseSeq < oldest)
            {
                oldest = slots_[i].lastUseSeq;
                idx = i;
            }
        }
        if (slots_[idx].dirtyOnGpu)
        {
            GSDx11PageSet flushed{};
            if (!ReadbackSlot(slots_[idx], flushed)) return false;
        }
    }

    DepthSlot &slot = slots_[idx];
    ReleaseSlot(slot);

    const bool isZ24 = (masked == GS_PSM_Z24);
    const DXGI_FORMAT texFmt = isZ24 ? DXGI_FORMAT_R24G8_TYPELESS : DXGI_FORMAT_R32_TYPELESS;
    const DXGI_FORMAT dsvFmt = isZ24 ? DXGI_FORMAT_D24_UNORM_S8_UINT : DXGI_FORMAT_D32_FLOAT;
    const DXGI_FORMAT srvFmt = isZ24 ? DXGI_FORMAT_R24_UNORM_X8_TYPELESS : DXGI_FORMAT_R32_FLOAT;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = reqW;
    td.Height = reqH;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = texFmt;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = device_->Device()->CreateTexture2D(&td, nullptr, slot.depthTex.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !slot.depthTex)
    {
        MarkStickyFallback("depth target: CreateTexture2D failed");
        return false;
    }

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
    dsvd.Format = dsvFmt;
    dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    dsvd.Texture2D.MipSlice = 0u;
    hr = device_->Device()->CreateDepthStencilView(slot.depthTex.Get(), &dsvd, slot.dsv.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !slot.dsv)
    {
        ReleaseSlot(slot);
        MarkStickyFallback("depth target: CreateDepthStencilView failed");
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = srvFmt;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MostDetailedMip = 0u;
    srvd.Texture2D.MipLevels = 1u;
    hr = device_->Device()->CreateShaderResourceView(slot.depthTex.Get(), &srvd, slot.srv.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !slot.srv)
    {
        ReleaseSlot(slot);
        MarkStickyFallback("depth target: CreateShaderResourceView failed");
        return false;
    }

    // D3D11 FL11.0 不支持对 DEPTH_STENCIL 纹理调用 UpdateSubresource，新槽用 ClearDepthStencilView 初始化为 0
    device_->Context()->ClearDepthStencilView(slot.dsv.Get(), D3D11_CLEAR_DEPTH, 0.0f, 0u);

    slot.valid = true;
    slot.dirtyOnGpu = false;
    slot.zbp = zbp;
    slot.fbw = fbw;
    slot.zpsm = masked;
    slot.width = reqW;
    slot.height = reqH;
    slot.lastUseSeq = ++useSeq_;

    outView = GSDx11DepthSlotView{slot.dsv.Get(), slot.srv.Get(), slot.width, slot.height, masked};
    return true;
}

void GSDx11DepthTarget::MarkSlotDirty(uint32_t zbp, uint32_t fbw, uint8_t zpsm,
                                      const GSDx11PageSet &pages) noexcept
{
    const uint8_t masked = static_cast<uint8_t>(zpsm & 0x3Fu);
    for (auto &s : slots_)
    {
        if (s.valid && s.zbp == zbp && s.fbw == fbw && s.zpsm == masked)
        {
            s.dirtyOnGpu = true;
            s.dirtyPages.orWith(pages);
            return;
        }
    }
}

bool GSDx11DepthTarget::ClearSlot(uint32_t zbp, uint32_t fbw, uint8_t zpsm, uint32_t zVal) noexcept
{
    if (!Ready() || device_ == nullptr || !device_->Ready()) return false;
    const uint8_t masked = static_cast<uint8_t>(zpsm & 0x3Fu);
    for (auto &s : slots_)
    {
        if (s.valid && s.zbp == zbp && s.fbw == fbw && s.zpsm == masked && s.dsv)
        {
            const float normDepth = (masked == GS_PSM_Z24)
                                        ? (static_cast<float>(zVal & 0x00FFFFFFu) / 16777215.0f)
                                        : (static_cast<float>(zVal) / 4294967295.0f);
            device_->Context()->ClearDepthStencilView(s.dsv.Get(), D3D11_CLEAR_DEPTH,
                                                      std::clamp(normDepth, 0.0f, 1.0f), 0u);
            s.dirtyOnGpu = true;
            return true;
        }
    }
    return false;
}

bool GSDx11DepthTarget::ReadbackSlot(DepthSlot &slot, GSDx11PageSet &outWrittenPages) noexcept
{
    if (!slot.valid || !slot.dirtyOnGpu || !slot.depthTex || !device_ || !device_->Ready() || !hostVram_)
        return true;

    // 延迟创建对应格式 CPU_ACCESS_READ staging 纹理（Depth -> Staging CopyResource 合法）
    if (!slot.staging)
    {
        D3D11_TEXTURE2D_DESC sd{};
        slot.depthTex->GetDesc(&sd);
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0u;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        const HRESULT hr = device_->Device()->CreateTexture2D(&sd, nullptr, slot.staging.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slot.staging)
        {
            MarkStickyFallback("depth target: CreateTexture2D(staging) failed");
            return false;
        }
    }

    ID3D11DeviceContext *ctx = device_->Context();
    ctx->CopyResource(slot.staging.Get(), slot.depthTex.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(slot.staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        MarkStickyFallback("depth target: Map(staging) failed");
        return false;
    }

    // zbp 为页单位，GSMem::WriteZ24/WriteZ32 接受 256B 块单位（zbp << 5）
    const uint32_t zbpBlocks = slot.zbp << 5u;
    const uint32_t bw = (slot.fbw != 0u) ? slot.fbw : 1u;
    const uint8_t *srcBase = static_cast<const uint8_t *>(mapped.pData);

    for (uint32_t y = 0u; y < slot.height; ++y)
    {
        const uint32_t *row32 = reinterpret_cast<const uint32_t *>(srcBase + static_cast<size_t>(y) * mapped.RowPitch);
        for (uint32_t x = 0u; x < slot.width; ++x)
        {
            if (slot.zpsm == GS_PSM_Z24)
            {
                // D24_UNORM_S8_UINT 小端低 24 位即无损 24-bit 整数深度，WriteZ24 保留高 8 位
                const uint32_t z24 = row32[x] & 0x00FFFFFFu;
                GSMem::WriteZ24(hostVram_, zbpBlocks, bw, x, y, z24);
            }
            else
            {
                float fDepth = 0.0f;
                std::memcpy(&fDepth, &row32[x], sizeof(float));
                const double scaled = std::clamp(static_cast<double>(fDepth), 0.0, 1.0) * 4294967295.0;
                const uint32_t z32 = static_cast<uint32_t>(std::llround(scaled));
                GSMem::WriteZ32(hostVram_, zbpBlocks, bw, x, y, z32);
            }
        }
    }

    ctx->Unmap(slot.staging.Get(), 0u);
    outWrittenPages.orWith(slot.dirtyPages);
    slot.dirtyOnGpu = false;
    slot.dirtyPages.clearAll();
    return true;
}

bool GSDx11DepthTarget::ReadbackAllDirtyToHostVram(GSDx11PageSet &outWrittenPages) noexcept
{
    bool ok = true;
    for (auto &s : slots_)
    {
        if (s.valid && s.dirtyOnGpu)
        {
            if (!ReadbackSlot(s, outWrittenPages)) ok = false;
        }
    }
    return ok;
}

void GSDx11DepthTarget::InvalidateAll() noexcept
{
    for (auto &s : slots_)
    {
        s.valid = false;
        s.dirtyOnGpu = false;
        s.dirtyPages.clearAll();
    }
}
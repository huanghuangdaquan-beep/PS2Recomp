生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 编写 VRAM 同步层的 C++20 源码
[Agent 状态] 编写 gs_dx11_vram.h 头文件定义
[思考] 编写第五批文件gs_dx11_vram.h与gs_dx11_vram.cpp
模型输出:
### 1. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <d3d11_1.h>
#include <vector>
#include <wrl/client.h>

struct GSDx11VramStats
{
    uint64_t pushCalls = 0ull;
    uint64_t pullCalls = 0ull;
    uint64_t pushPages = 0ull;
    uint64_t pullPages = 0ull;
};

class GSDx11Vram
{
public:
    GSDx11Vram() = default;
    ~GSDx11Vram();

    GSDx11Vram(const GSDx11Vram &) = delete;
    GSDx11Vram &operator=(const GSDx11Vram &) = delete;

    bool Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device) noexcept;
    void Reset() noexcept;
    void Shutdown() noexcept;

    GSDx11PageSet &HostNewer() noexcept { return hostNewer_; }
    const GSDx11PageSet &HostNewer() const noexcept { return hostNewer_; }
    GSDx11PageSet &GpuColorPages() noexcept { return gpuColor_; }
    const GSDx11PageSet &GpuColorPages() const noexcept { return gpuColor_; }
    GSDx11PageSet &GpuZPages() noexcept { return gpuZ_; }
    const GSDx11PageSet &GpuZPages() const noexcept { return gpuZ_; }

    void PushGpu() noexcept;
    void PullGpu() noexcept { pullGpuInternal(); }

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const noexcept;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) noexcept;
    void SnapshotVram(std::vector<uint8_t> &out) const;

    ID3D11Buffer *GpuBuffer() const noexcept { return gpuBuf_.Get(); }
    ID3D11ShaderResourceView *Srv() const noexcept { return srv_.Get(); }
    ID3D11UnorderedAccessView *Uav() const noexcept { return uav_.Get(); }
    void UnbindUav() const noexcept;
    void MarkUavBound(bool bound) noexcept { uavBound_ = bound; }

    bool Ready() const noexcept
    {
        return hostVram_ != nullptr && vramSize_ > 0u && device_ != nullptr &&
               device_->Ready() && gpuBuf_ && readStaging_ && srv_ && uav_;
    }
    const GSDx11VramStats &Stats() const noexcept { return stats_; }

private:
    void pullGpuInternal() const noexcept;
    static bool ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                   uint32_t x, uint32_t y, uint32_t vramSize,
                                   uint32_t &outOffset, uint32_t &outBpp) noexcept;

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSDx11Device *device_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11Buffer> gpuBuf_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> readStaging_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav_;

    mutable GSDx11PageSet hostNewer_{};
    mutable GSDx11PageSet gpuColor_{};
    mutable GSDx11PageSet gpuZ_{};
    mutable bool uavBound_ = false;
    mutable GSDx11VramStats stats_{};
};
```

### 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
#include "gs_dx11_vram.h"

#include <algorithm>
#include <cstring>

GSDx11Vram::~GSDx11Vram()
{
    Shutdown();
}

bool GSDx11Vram::Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device) noexcept
{
    Shutdown();
    if (hostVram == nullptr || vramSize == 0u || !device.Ready()) return false;

    ID3D11Device *dev = device.Device();
    if (dev == nullptr) return false;

    hostVram_ = hostVram;
    vramSize_ = std::min(vramSize, kGSDx11VramBytes);
    device_ = &device;

    const uint32_t alignedSize = (vramSize_ + 15u) & ~15u;
    const uint32_t numElements = alignedSize / 16u;

    // 4 MiB 结构化 VRAM 缓冲（16B 结构，供 UAV 光栅读写与 SRV 纹理采样）
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = alignedSize;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 16u;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = hostVram_;
    HRESULT hr = dev->CreateBuffer(&bd, &initData, gpuBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !gpuBuf_) { Shutdown(); return false; }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_UNKNOWN;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    srvd.Buffer.FirstElement = 0u;
    srvd.Buffer.NumElements = numElements;
    hr = dev->CreateShaderResourceView(gpuBuf_.Get(), &srvd, srv_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !srv_) { Shutdown(); return false; }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format = DXGI_FORMAT_UNKNOWN;
    uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0u;
    uavd.Buffer.NumElements = numElements;
    hr = dev->CreateUnorderedAccessView(gpuBuf_.Get(), &uavd, uav_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !uav_) { Shutdown(); return false; }

    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth = alignedSize;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = dev->CreateBuffer(&sd, nullptr, readStaging_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !readStaging_) { Shutdown(); return false; }

    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    uavBound_ = false;
    stats_ = GSDx11VramStats{};
    return true;
}

void GSDx11Vram::Reset() noexcept
{
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    hostNewer_.setAll();
    PushGpu();
}

void GSDx11Vram::Shutdown() noexcept
{
    if (device_ != nullptr && device_->Ready()) UnbindUav();
    uav_.Reset();
    srv_.Reset();
    readStaging_.Reset();
    gpuBuf_.Reset();
    hostVram_ = nullptr;
    vramSize_ = 0u;
    device_ = nullptr;
    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    uavBound_ = false;
}

void GSDx11Vram::UnbindUav() const noexcept
{
    if (!uavBound_ || device_ == nullptr || !device_->Ready()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    // 解绑 OM UAV 槽位避免在绑定态下执行 UpdateSubresource/Copy；懒重绑由后端在下次 Draw 前做
    ID3D11RenderTargetView *rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ID3D11DepthStencilView *dsv = nullptr;
    ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
    ID3D11UnorderedAccessView *nullUav = nullptr;
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &nullUav, nullptr);
    for (auto *rtv : rtvs) { if (rtv != nullptr) rtv->Release(); }
    if (dsv != nullptr) dsv->Release();

    ID3D11ShaderResourceView *nullSrv = nullptr;
    ctx->PSSetShaderResources(0u, 1u, &nullSrv);
    uavBound_ = false;
}

void GSDx11Vram::PushGpu() noexcept
{
    if (!Ready() || hostNewer_.isEmpty()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    UnbindUav();

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    uint32_t uploaded = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!hostNewer_.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && hostNewer_.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte >= endByte) continue;

        D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
        ctx->UpdateSubresource(gpuBuf_.Get(), 0u, &box, hostVram_ + startByte, 0u, 0u);
        uploaded += (p - startPage);
    }

    gpuColor_.clearBits(hostNewer_);
    gpuZ_.clearBits(hostNewer_);
    hostNewer_.clearAll();
    ++stats_.pushCalls;
    stats_.pushPages += uploaded;
}

void GSDx11Vram::pullGpuInternal() const noexcept
{
    const GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (!Ready() || dirty.isEmpty()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    UnbindUav();

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    const uint32_t dirtyCount = dirty.count();
    if (dirtyCount >= maxPages)
    {
        ctx->CopyResource(readStaging_.Get(), gpuBuf_.Get());
    }
    else
    {
        uint32_t p = 0u;
        while (p < maxPages)
        {
            if (!dirty.test(p)) { ++p; continue; }
            const uint32_t startPage = p;
            while (p < maxPages && dirty.test(p)) ++p;
            const uint32_t startByte = startPage * kGSDx11PageBytes;
            const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
            if (startByte >= endByte) continue;
            D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
            ctx->CopySubresourceRegion(readStaging_.Get(), 0u, startByte, 0u, 0u, gpuBuf_.Get(), 0u, &box);
        }
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(readStaging_.Get(), 0u, D3D11_MAP_READ, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        device_->MarkLost();
        return;
    }

    const auto *src = static_cast<const uint8_t *>(mapped.pData);
    uint32_t pulled = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!dirty.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && dirty.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte < endByte)
        {
            std::memcpy(hostVram_ + startByte, src + startByte, endByte - startByte);
            pulled += (p - startPage);
        }
    }
    ctx->Unmap(readStaging_.Get(), 0u);

    hostNewer_.clearBits(dirty);
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    ++stats_.pullCalls;
    stats_.pullPages += pulled;
}

bool GSDx11Vram::ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                    uint32_t x, uint32_t y, uint32_t vramSize,
                                    uint32_t &outOffset, uint32_t &outBpp) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_Z32: case GS_PSM_Z24:
        outBpp = 4u;
        break;
    case GS_PSM_CT16: case GS_PSM_CT16S: case GS_PSM_Z16: case GS_PSM_Z16S:
        outBpp = 2u;
        break;
    default:
        return false; // 未支持 PSM 回退 0
    }
    // 【实现待定】此处为线性地址计算；与 GSCpuBackend 逐字对齐时由后端在 PullGpu 后转调 cpu_.ReadVram/WriteVram
    const uint32_t stridePx = (bw == 0u ? 1u : bw) * 64u;
    const uint64_t byteOff = static_cast<uint64_t>(base) * 256ull +
                             (static_cast<uint64_t>(y) * stridePx + x) * outBpp;
    if (byteOff + outBpp > vramSize) return false;
    outOffset = static_cast<uint32_t>(byteOff);
    return true;
}

uint32_t GSDx11Vram::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return 0u;
    pullGpuInternal();

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return 0u;

    if (bpp == 2u)
    {
        uint16_t v16 = 0u;
        std::memcpy(&v16, hostVram_ + off, 2u);
        return v16;
    }
    uint32_t v32 = 0u;
    std::memcpy(&v32, hostVram_ + off, 4u);
    return (psm == GS_PSM_CT24 || psm == GS_PSM_Z24) ? (v32 & 0x00FFFFFFu) : v32;
}

void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return;

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return;

    if (bpp == 2u)
    {
        const uint16_t v16 = static_cast<uint16_t>(value & 0xFFFFu);
WebChannel 会话已建立并关闭 (SID=18NQgM...u40Q)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_b4f595dbb8de7f0e responseId=rc_8b3b44d29b7e8ff6
生成遥测: 出 3.5K tok · 解码 152.1 t/s (峰值 188) · 端到端 72.6 t/s · 首字 24.1s · 总 47.6s

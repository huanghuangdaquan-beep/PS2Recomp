生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 编写动态缓冲区的C++20源码实现
[Agent 状态] 编写 GSDx11RingBuffer 头文件定义
[思考] 编写用于编译的头文件与源文件
模型输出:
### 1. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <cstdint>
#include <d3d11_1.h>
#include <wrl/client.h>

// 切片生命周期仅到 UnmapSlice() / 下一次 Alloc() / EndFrame() 前有效
struct GSDx11RingSlice
{
    ID3D11Buffer *buffer = nullptr;
    uint32_t offset = 0u;
    uint32_t size = 0u;
    void *mapped = nullptr;
};

struct GSDx11RingStats
{
    uint64_t wrapCount = 0ull;
    uint64_t discardCount = 0ull;
    uint64_t mapFailCount = 0ull;
};

class GSDx11RingBuffer
{
public:
    GSDx11RingBuffer(GSDx11Device &device,
                     const GSDx11Config &config,
                     D3D11_BIND_FLAG bind,
                     uint32_t elementStride,
                     uint32_t capacityElements,
                     const char *debugName = nullptr) noexcept;
    ~GSDx11RingBuffer();

    GSDx11RingBuffer(const GSDx11RingBuffer &) = delete;
    GSDx11RingBuffer &operator=(const GSDx11RingBuffer &) = delete;
    GSDx11RingBuffer(GSDx11RingBuffer &&) = delete;
    GSDx11RingBuffer &operator=(GSDx11RingBuffer &&) = delete;

    bool EnsureCreated() noexcept;
    void EndFrame() noexcept;
    void Shutdown() noexcept;

    bool Alloc(uint32_t elements, GSDx11RingSlice &out) noexcept;
    void UnmapSlice(const GSDx11RingSlice &slice) noexcept;

    uint32_t UsedBytes() const noexcept { return usedBytes_; }
    uint32_t CapacityBytes() const noexcept { return capacityBytes_; }
    bool RingReuseEnabled() const noexcept;
    ID3D11Buffer *Buffer() const noexcept { return buffer_.Get(); }
    ID3D11ShaderResourceView *Srv() const noexcept { return srv_.Get(); }
    const GSDx11RingStats &Stats() const noexcept { return stats_; }
    const char *LastError() const noexcept { return lastError_; }

private:
    static uint32_t AlignUpSafe(uint32_t value, uint32_t alignment) noexcept;
    void recordError(const char *stage, HRESULT hr) noexcept;

    GSDx11Device &device_;
    GSDx11Config config_{};
    D3D11_BIND_FLAG bind_ = D3D11_BIND_VERTEX_BUFFER;
    uint32_t elementStride_ = 16u;
    uint32_t capacityElements_ = 0u;
    uint32_t alignment_ = 16u;
    uint32_t capacityBytes_ = 0u;
    uint32_t usedBytes_ = 0u;
    bool mapped_ = false;
    const char *debugName_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    GSDx11RingStats stats_{};
    char lastError_[128]{};
};
```

### 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.cpp`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.cpp
#include "gs_dx11_ring.h"

#include <cstdio>
#include <cstring>

GSDx11RingBuffer::GSDx11RingBuffer(GSDx11Device &device,
                                   const GSDx11Config &config,
                                   D3D11_BIND_FLAG bind,
                                   uint32_t elementStride,
                                   uint32_t capacityElements,
                                   const char *debugName) noexcept
    : device_(device),
      config_(config),
      bind_(bind),
      elementStride_(elementStride == 0u ? 16u : elementStride),
      capacityElements_(capacityElements),
      alignment_(bind == D3D11_BIND_CONSTANT_BUFFER ? 256u : 16u),
      debugName_(debugName)
{
    lastError_[0] = '\0';
}

GSDx11RingBuffer::~GSDx11RingBuffer()
{
    Shutdown();
}

uint32_t GSDx11RingBuffer::AlignUpSafe(uint32_t value, uint32_t alignment) noexcept
{
    // 非 2 的幂对齐回退 16B
    if (alignment == 0u || (alignment & (alignment - 1u)) != 0u)
    {
        alignment = 16u;
    }
    const uint64_t aligned = (static_cast<uint64_t>(value) + alignment - 1ull) &
                             ~static_cast<uint64_t>(alignment - 1u);
    return aligned > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(aligned);
}

void GSDx11RingBuffer::recordError(const char *stage, HRESULT hr) noexcept
{
    std::snprintf(lastError_, sizeof(lastError_), "%s[%s]: 0x%08lX",
                  debugName_ != nullptr ? debugName_ : "ring",
                  stage != nullptr ? stage : "err",
                  static_cast<unsigned long>(hr));
}

bool GSDx11RingBuffer::RingReuseEnabled() const noexcept
{
    if (!config_.enableRingReuse || bind_ == D3D11_BIND_CONSTANT_BUFFER)
    {
        return false;
    }
    const GSDx11DeviceCaps &caps = device_.Caps();
    return caps.ready && !caps.deviceLost &&
           caps.supportsNoOverwriteStructuredSrv &&
           caps.supportsStructuredDynamicBuffer;
}

bool GSDx11RingBuffer::EnsureCreated() noexcept
{
    if (buffer_) return device_.Ready();
    if (!device_.Ready() || capacityElements_ == 0u) return false;

    ID3D11Device *dev = device_.Device();
    if (dev == nullptr) return false;

    const uint64_t rawBytes = static_cast<uint64_t>(elementStride_) * capacityElements_;
    if (rawBytes == 0ull || rawBytes > 0x40000000ull)
    {
        recordError("CapacityOverflow", E_INVALIDARG);
        return false;
    }
    capacityBytes_ = AlignUpSafe(static_cast<uint32_t>(rawBytes), alignment_);

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = capacityBytes_;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = static_cast<UINT>(bind_);
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    const bool useStructured =
        (bind_ == D3D11_BIND_SHADER_RESOURCE) && device_.Caps().supportsStructuredDynamicBuffer;
    if (useStructured)
    {
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = elementStride_;
    }

    HRESULT hr = dev->CreateBuffer(&bd, nullptr, buffer_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !buffer_)
    {
        recordError("CreateBuffer", FAILED(hr) ? hr : E_FAIL);
        Shutdown();
        return false;
    }

    if (useStructured)
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format = DXGI_FORMAT_UNKNOWN;
        srvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        srvd.Buffer.FirstElement = 0u;
        srvd.Buffer.NumElements = capacityBytes_ / elementStride_;
        hr = dev->CreateShaderResourceView(buffer_.Get(), &srvd, srv_.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !srv_)
        {
            recordError("CreateSRV", FAILED(hr) ? hr : E_FAIL);
            Shutdown();
            return false;
        }
    }

    if (debugName_ != nullptr)
    {
        buffer_->SetPrivateData(WKPDID_D3DDebugObjectName,
                                static_cast<UINT>(std::strlen(debugName_)), debugName_);
    }
    usedBytes_ = 0u;
    mapped_ = false;
    return true;
}

bool GSDx11RingBuffer::Alloc(uint32_t elements, GSDx11RingSlice &out) noexcept
{
    out = GSDx11RingSlice{};
    if (!device_.Ready() || elements == 0u || !EnsureCreated()) return false;
    if (mapped_)
    {
        recordError("AlreadyMapped", E_FAIL);
        return false;
    }

    ID3D11DeviceContext *ctx = device_.Context();
    if (ctx == nullptr) return false;

    const uint64_t rawReq = static_cast<uint64_t>(elements) * elementStride_;
    if (rawReq == 0ull || rawReq > capacityBytes_)
    {
        recordError("AllocTooLarge", E_INVALIDARG);
        return false;
    }
    const uint32_t reqBytes = AlignUpSafe(static_cast<uint32_t>(rawReq), alignment_);
    if (reqBytes > capacityBytes_)
    {
        recordError("AllocAlignedTooLarge", E_INVALIDARG);
        return false;
    }

    const bool reuse = RingReuseEnabled();
    uint32_t allocOffset = AlignUpSafe(usedBytes_, alignment_);
    D3D11_MAP mapType = D3D11_MAP_WRITE_DISCARD;

    if (!reuse)
    {
        // 保守默认：未实现 ID3D11Fence 前每次 DISCARD 重置，不跨帧复用
        if (usedBytes_ > 0u) ++stats_.wrapCount;
        allocOffset = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
        ++stats_.discardCount;
    }
    else if (usedBytes_ == 0u || allocOffset + reqBytes > capacityBytes_)
    {
        if (usedBytes_ > 0u) ++stats_.wrapCount;
        allocOffset = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
        ++stats_.discardCount;
    }
    else
    {
        mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(buffer_.Get(), 0u, mapType, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        ++stats_.mapFailCount;
        recordError("Map", FAILED(hr) ? hr : E_FAIL);
        return false;
    }

    mapped_ = true;
    usedBytes_ = allocOffset + reqBytes;
    out.buffer = buffer_.Get();
    out.offset = allocOffset;
    out.size = reqBytes;
    out.mapped = static_cast<uint8_t *>(mapped.pData) + allocOffset;
    return true;
}

void GSDx11RingBuffer::UnmapSlice(const GSDx11RingSlice &slice) noexcept
{
    if (!mapped_ || !buffer_ || slice.buffer != buffer_.Get()) return;
    if (ID3D11DeviceContext *ctx = device_.Context(); ctx != nullptr)
    {
        ctx->Unmap(buffer_.Get(), 0u);
    }
    mapped_ = false;
}

void GSDx11RingBuffer::EndFrame() noexcept
{
    // 未实现 ID3D11Fence 前绝不跨帧持有切片
    if (mapped_ && buffer_)
    {
        if (ID3D11DeviceContext *ctx = device_.Context(); ctx != nullptr)
        {
            ctx->Unmap(buffer_.Get(), 0u);
        }
        mapped_ = false;
    }
    usedBytes_ = 0u;
}

void GSDx11RingBuffer::Shutdown() noexcept
{
    EndFrame();
    srv_.Reset();
    buffer_.Reset();
    capacityBytes_ = 0u;
    usedBytes_ = 0u;
}
```
WebChannel 会话已建立并关闭 (SID=BoVuGw...r1rg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_5e5800b734a8246c responseId=rc_e951ee9bdeef0505
生成遥测: 出 2.6K tok · 解码 160.8 t/s (峰值 203) · 端到端 56.1 t/s · 首字 22.3s · 总 45.8s

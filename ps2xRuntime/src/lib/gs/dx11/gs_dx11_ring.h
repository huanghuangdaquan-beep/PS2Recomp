// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h
// 来源：reply_10（r_5e5800b734a8246c/rc_e951ee9bdeef0505，4 Neon，COMPLETED）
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

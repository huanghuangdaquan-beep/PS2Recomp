// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
// 来源：reply_11（r_b4f595dbb8de7f0e/rc_8b3b44d29b7e8ff6，4 Neon）+ Q6 异步双槽读回补丁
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
    // Q6：双槽异步读回统计（用于观察 HD 4400 收割/跳过/满槽阻塞与降级频率）
    uint64_t asyncSubmits = 0ull;
    uint64_t asyncHarvests = 0ull;
    uint64_t asyncSkippedNotReady = 0ull;
    uint64_t asyncStallWaits = 0ull;
    uint64_t asyncFallbackSync = 0ull;
};

class GSDx11Vram
{
public:
    static constexpr uint32_t kReadbackSlotCount = 2u;

    GSDx11Vram() = default;
    ~GSDx11Vram();

    GSDx11Vram(const GSDx11Vram &) = delete;
    GSDx11Vram &operator=(const GSDx11Vram &) = delete;

    // enableAsyncReadback 默认 false，保持旧调用方与保守同步口径兼容。
    bool Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device,
                    bool enableAsyncReadback = false) noexcept;
    void Reset() noexcept;
    void Shutdown() noexcept;

    GSDx11PageSet &HostNewer() noexcept { return hostNewer_; }
    const GSDx11PageSet &HostNewer() const noexcept { return hostNewer_; }
    GSDx11PageSet &GpuColorPages() noexcept { return gpuColor_; }
    const GSDx11PageSet &GpuColorPages() const noexcept { return gpuColor_; }
    GSDx11PageSet &GpuZPages() noexcept { return gpuZ_; }
    const GSDx11PageSet &GpuZPages() const noexcept { return gpuZ_; }

    void PushGpu() noexcept;
    void PullGpu() noexcept { pullGpuInternal(nullptr); }
    // P1-5：只回拷 dirty ∩ mask 的页集；mask 为空指针表示整块脏页。
    void PullGpuMasked(const GSDx11PageSet &mask) noexcept { pullGpuInternal(&mask); }
    // Q6：显示路径专用双槽异步读回（先非阻塞收割旧槽，再提交本次脏页拷贝 + EVENT 查询）。
    void PullGpuAsync() noexcept { pullGpuAsyncInternal(nullptr); }
    void PullGpuAsyncMasked(const GSDx11PageSet &mask) noexcept { pullGpuAsyncInternal(&mask); }
    // Q6：强制按 FIFO 顺序等待并收割全部在途异步槽（同步读回/比对点前调用）。
    void DrainAsyncReadbacks() const noexcept { drainAsyncSlotsInternal(); }
    bool IsAsyncReadbackActive() const noexcept { return asyncReadbackActive_; }

    // P1-1：flush 前把 gpuBuf 复制一份只读镜像供 PS 采样（t1）。
    void CopyTextureMirror() noexcept;
    ID3D11ShaderResourceView *TexSrv() const noexcept { return texSrv_.Get(); }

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
    struct ReadbackSlot
    {
        Microsoft::WRL::ComPtr<ID3D11Buffer> staging;
        Microsoft::WRL::ComPtr<ID3D11Query> eventQuery;
        GSDx11PageSet dirty{};
        uint64_t submitSeq = 0ull;
        bool inFlight = false;
    };

    void pullGpuInternal(const GSDx11PageSet *mask) const noexcept;
    void pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept;
    void copyDirtySpansToStaging(ID3D11DeviceContext *ctx, ID3D11Buffer *staging,
                                 const GSDx11PageSet &dirty) const noexcept;
    uint32_t copyDirtySpansFromMapped(const uint8_t *src, const GSDx11PageSet &pages) const noexcept;
    bool harvestSlotMapped(ReadbackSlot &slot, bool blockingWait) const noexcept;
    void harvestReadySlots() const noexcept;
    void drainAsyncSlotsInternal() const noexcept;
    void downgradeAsyncToSync() const noexcept;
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
    // P1-1：只读纹理镜像（SRV 绑定，不做 UAV），CopyResource 自 gpuBuf_。
    Microsoft::WRL::ComPtr<ID3D11Buffer> texBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texSrv_;

    // Q6：双槽异步读回资源（staging + EVENT 查询）；驱动不支持或异常时降级至 readStaging_。
    mutable ReadbackSlot asyncSlots_[kReadbackSlotCount]{};
    mutable uint64_t nextSubmitSeq_ = 0ull;
    bool asyncReadbackRequested_ = false;
    mutable bool asyncReadbackActive_ = false;

    mutable GSDx11PageSet hostNewer_{};
    mutable GSDx11PageSet gpuColor_{};
    mutable GSDx11PageSet gpuZ_{};
    mutable bool uavBound_ = false;
    mutable GSDx11VramStats stats_{};
};
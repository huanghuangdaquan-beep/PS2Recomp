// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.h
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <d3d11_1.h>
#include <vector>
#include <wrl/client.h>

enum class GSDx11PresentMode : uint8_t
{
    ReuseLastFrame = 0u,
    DirectCpuVram = 1u,
    StagingMaskedPull = 2u,
    GpuPresentReadback = 3u
};

struct GSDx11PresentStateKey
{
    uint32_t fbp = 0u, fbw = 0u, psm = 0u;
    uint32_t width = 0u, height = 0u;
    uint64_t vramEpoch = 0ull, gpuDrawEpoch = 0ull;

    bool operator==(const GSDx11PresentStateKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm &&
               width == o.width && height == o.height &&
               vramEpoch == o.vramEpoch && gpuDrawEpoch == o.gpuDrawEpoch;
    }
};

class GSDx11PresentHelper
{
public:
    GSDx11PresentHelper() noexcept = default;
    ~GSDx11PresentHelper() { Shutdown(); }

    GSDx11PresentHelper(const GSDx11PresentHelper &) = delete;
    GSDx11PresentHelper &operator=(const GSDx11PresentHelper &) = delete;

    void Shutdown() noexcept;
    void InvalidateCache() noexcept;

    // 计算显示区覆盖的 512 页保守位图（8 x uint64_t = 512 bit）
    static void ComputeDisplayPageMask(uint32_t fbpPages, uint32_t fbwBlocks, uint32_t psm,
                                       uint32_t width, uint32_t height, uint64_t outMask[8]) noexcept;

    // 互斥裁决 Present 路径，杜绝 VRAM 回拷与纹理回拷同时触发
    GSDx11PresentMode ResolvePresentMode(const GSDx11PresentStateKey &key,
                                         const uint64_t dispMask[8],
                                         const uint64_t gpuDirtyMask[8],
                                         bool enablePresentReuse,
                                         bool hasGpuPresentTexture,
                                         uint64_t outPullMask[8]) const noexcept;

    // 主机 4MB VRAM 按 PSM 解码至持久化 RGBA8 缓存（fbp 内部 <<5 转块单位）
    bool DecodeVramDisplayToRgba8(const uint8_t *vram, uint32_t vramSize,
                                  uint32_t fbpPages, uint32_t fbwBlocks, uint32_t psm,
                                  uint32_t width, uint32_t height,
                                  const GSDx11PresentStateKey &key) noexcept;

    // UploadFrame：持久化 DYNAMIC 纹理 + MAP_WRITE_DISCARD，避免 UpdateSubresource 隐式双拷
    bool UploadFrameToTexture(GSDx11Device &device, const uint8_t *rgbaSrc, uint32_t srcPitchBytes,
                              uint32_t width, uint32_t height, bool &outDeviceLost) noexcept;

    // GPU 端线性呈现纹理经持久化 STAGING 纹理回拷到主机缓存
    bool ReadbackPresentTextureToCache(GSDx11Device &device, ID3D11Texture2D *gpuPresentTex,
                                       uint32_t width, uint32_t height,
                                       const GSDx11PresentStateKey &key, bool &outDeviceLost) noexcept;

    ID3D11Texture2D *DynamicUploadTexture() const noexcept { return dynamicUploadTex_.Get(); }
    ID3D11ShaderResourceView *DynamicUploadSrv() const noexcept { return dynamicUploadSrv_.Get(); }
    const std::vector<uint8_t> &CachedRgba8() const noexcept { return cachedRgba_; }
    uint32_t CachedWidth() const noexcept { return cachedW_; }
    uint32_t CachedHeight() const noexcept { return cachedH_; }
    bool HasValidCache() const noexcept { return cacheValid_ && !cachedRgba_.empty(); }

private:
    bool EnsureDynamicTexture(ID3D11Device *dev, uint32_t width, uint32_t height, bool &outDeviceLost) noexcept;
    bool EnsureStagingTexture(ID3D11Device *dev, uint32_t width, uint32_t height, bool &outDeviceLost) noexcept;
    static bool IsDeviceLostHr(HRESULT hr) noexcept;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> dynamicUploadTex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> dynamicUploadSrv_;
    uint32_t dynamicW_ = 0u, dynamicH_ = 0u;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> stagingReadbackTex_;
    uint32_t stagingW_ = 0u, stagingH_ = 0u;

    std::vector<uint8_t> cachedRgba_;
    uint32_t cachedW_ = 0u, cachedH_ = 0u;
    GSDx11PresentStateKey lastKey_{};
    bool cacheValid_ = false;
};
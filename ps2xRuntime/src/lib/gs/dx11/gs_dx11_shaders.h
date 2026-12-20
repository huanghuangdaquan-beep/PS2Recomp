// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_shaders.h
// 来源：reply_16（r_433d51c846193e42/rc_17035554fbe9ddd6，4 Neon；回执 STREAMING，正文自检完整，待编译验证）
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"

#include <cstdint>
#include <d3d11_1.h>
#include <unordered_map>
#include <wrl/client.h>

struct GSDx11ShaderStats
{
    uint32_t compileCount = 0u;
    uint64_t blendCacheHits = 0ull;
    uint64_t depthCacheHits = 0ull;
};

class GSDx11Shaders
{
public:
    GSDx11Shaders(GSDx11Device &device, const GSDx11Config &config) noexcept;
    ~GSDx11Shaders();

    GSDx11Shaders(const GSDx11Shaders &) = delete;
    GSDx11Shaders &operator=(const GSDx11Shaders &) = delete;
    GSDx11Shaders(GSDx11Shaders &&) = delete;
    GSDx11Shaders &operator=(GSDx11Shaders &&) = delete;

    bool Initialize() noexcept;
    void Shutdown() noexcept;

    ID3D11VertexShader *Vs() const noexcept { return Ready() ? vs_.Get() : nullptr; }
    ID3D11PixelShader *Ps() const noexcept { return Ready() ? ps_.Get() : nullptr; }
    ID3D11InputLayout *Layout() const noexcept { return Ready() ? layout_.Get() : nullptr; }
    ID3D11SamplerState *PointSampler() const noexcept { return Ready() ? pointSampler_.Get() : nullptr; }
    ID3D11SamplerState *LinearSampler() const noexcept { return Ready() ? linearSampler_.Get() : nullptr; }

    ID3D11BlendState *GetBlendState(const GSDx11BlendMapping &map) noexcept;
    // UAV 路径深度由 PS 直写 VRAM，不绑 DSV；此状态供 HW_RT 路径按需绑定
    ID3D11DepthStencilState *GetDepthState(GSDx11ComparisonFunc func, bool zWriteEnable = false) noexcept;

    bool Ready() const noexcept { return ready_ && !failed_ && device_.Ready(); }
    bool Failed() const noexcept { return failed_; }
    const char *LastError() const noexcept { return lastError_; }
    const GSDx11ShaderStats &Stats() const noexcept { return stats_; }

private:
    void recordError(const char *stage, HRESULT hr, ID3DBlob *errBlob = nullptr) noexcept;

    GSDx11Device &device_;
    GSDx11Config config_{};
    bool ready_ = false;
    bool failed_ = false;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> layout_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> pointSampler_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> linearSampler_;
    std::unordered_map<uint32_t, Microsoft::WRL::ComPtr<ID3D11BlendState>> blendCache_;
    std::unordered_map<uint32_t, Microsoft::WRL::ComPtr<ID3D11DepthStencilState>> depthCache_;

    GSDx11ShaderStats stats_{};
    char lastError_[256]{};
};

生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 编写着色器编译、状态缓存及管线包装源码
[Agent 状态] 实现 GSDx11Shaders 类的编译与状态缓存逻辑
[思考] 编写DX11着色器代码文件
模型输出:
### 1. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_shaders.h`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_shaders.h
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
```

### 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_shaders.cpp`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_shaders.cpp
#include "gs_dx11_shaders.h"

#include <cstdio>
#include <cstdlib>
#include <d3dcompiler.h>
#include <filesystem>
#include <string>

namespace
{
D3D11_BLEND_OP ToD3DBlendOp(GSDx11BlendOp op) noexcept
{
    switch (op)
    {
    case GSDx11BlendOp::Subtract: return D3D11_BLEND_OP_SUBTRACT;
    case GSDx11BlendOp::RevSubtract: return D3D11_BLEND_OP_REV_SUBTRACT;
    case GSDx11BlendOp::Add:
    default: return D3D11_BLEND_OP_ADD;
    }
}

D3D11_BLEND ToD3DBlendFactor(GSDx11BlendFactor f) noexcept
{
    switch (f)
    {
    case GSDx11BlendFactor::Zero: return D3D11_BLEND_ZERO;
    case GSDx11BlendFactor::One: return D3D11_BLEND_ONE;
    case GSDx11BlendFactor::SrcAlpha: return D3D11_BLEND_SRC_ALPHA;
    case GSDx11BlendFactor::InvSrcAlpha: return D3D11_BLEND_INV_SRC_ALPHA;
    case GSDx11BlendFactor::BlendFactor: return D3D11_BLEND_BLEND_FACTOR;
    case GSDx11BlendFactor::InvBlendFactor: return D3D11_BLEND_INV_BLEND_FACTOR;
    case GSDx11BlendFactor::Src1Alpha: return D3D11_BLEND_SRC1_ALPHA;
    case GSDx11BlendFactor::InvSrc1Alpha: return D3D11_BLEND_INV_SRC1_ALPHA;
    default: return D3D11_BLEND_ONE;
    }
}

D3D11_COMPARISON_FUNC ToD3DCompFunc(GSDx11ComparisonFunc f) noexcept
{
    switch (f)
    {
    case GSDx11ComparisonFunc::Never: return D3D11_COMPARISON_NEVER;
    case GSDx11ComparisonFunc::Greater: return D3D11_COMPARISON_GREATER;
    case GSDx11ComparisonFunc::GreaterEqual: return D3D11_COMPARISON_GREATER_EQUAL;
    case GSDx11ComparisonFunc::Always:
    default: return D3D11_COMPARISON_ALWAYS;
    }
}

std::filesystem::path LocateShaderDir()
{
    namespace fs = std::filesystem;
    std::error_code ec;
#if defined(_MSC_VER)
    char *envDir = nullptr;
    size_t len = 0;
    if (_dupenv_s(&envDir, &len, "PS2X_GS_DX11_SHADER_DIR") == 0 && envDir != nullptr)
    {
        fs::path p(envDir);
        std::free(envDir);
        if (fs::exists(p / "gs_uav_vs.hlsl", ec)) return p;
    }
#endif
    wchar_t exeBuf[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    if (n > 0u && n < MAX_PATH)
    {
        const fs::path exeShaders = fs::path(exeBuf).parent_path() / L"shaders";
        if (fs::exists(exeShaders / L"gs_uav_vs.hlsl", ec)) return exeShaders;
    }
    const fs::path rel("shaders");
    if (fs::exists(rel / "gs_uav_vs.hlsl", ec)) return rel;
    return {};
}
} // namespace

GSDx11Shaders::GSDx11Shaders(GSDx11Device &device, const GSDx11Config &config) noexcept
    : device_(device), config_(config)
{
    lastError_[0] = '\0';
}

GSDx11Shaders::~GSDx11Shaders()
{
    Shutdown();
}

void GSDx11Shaders::recordError(const char *stage, HRESULT hr, ID3DBlob *errBlob) noexcept
{
    const char *msg = (errBlob != nullptr && errBlob->GetBufferPointer() != nullptr)
                          ? static_cast<const char *>(errBlob->GetBufferPointer())
                          : "";
    std::snprintf(lastError_, sizeof(lastError_), "%s (0x%08lX) %.180s",
                  stage != nullptr ? stage : "shader",
                  static_cast<unsigned long>(hr), msg);
}

bool GSDx11Shaders::Initialize() noexcept
{
    Shutdown();
    lastError_[0] = '\0';
    failed_ = false;

    if (config_.failTest == GSDx11FailTestMode::Shaders)
    {
        recordError("PS2X_GS_FAIL_TEST(shaders)", E_FAIL);
        failed_ = true;
        return false;
    }
    if (!device_.Ready())
    {
        recordError("DeviceNotReady", E_FAIL);
        failed_ = true;
        return false;
    }

    ID3D11Device *dev = device_.Device();
    const std::filesystem::path shaderDir = LocateShaderDir();
    if (dev == nullptr || shaderDir.empty())
    {
        recordError("LocateShaderDir", HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
        failed_ = true;
        return false;
    }

    const UINT flags = D3DCOMPILE_PACK_MATRIX_ROW_MAJOR | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    const std::wstring vsPath = (shaderDir / L"gs_uav_vs.hlsl").wstring();
    const std::wstring psPath = (shaderDir / L"gs_uav_ps.hlsl").wstring();

    Microsoft::WRL::ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
    HRESULT hr = D3DCompileFromFile(vsPath.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                    "vsMain", "vs_5_0", flags, 0u,
                                    vsBlob.GetAddressOf(), errBlob.GetAddressOf());
    ++stats_.compileCount;
    if (FAILED(hr) || !vsBlob)
    {
        recordError("CompileVS", FAILED(hr) ? hr : E_FAIL, errBlob.Get());
        failed_ = true;
        return false;
    }

    errBlob.Reset();
    hr = D3DCompileFromFile(psPath.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                            "psMain", "ps_5_0", flags, 0u,
                            psBlob.GetAddressOf(), errBlob.GetAddressOf());
    ++stats_.compileCount;
    if (FAILED(hr) || !psBlob)
    {
        recordError("CompilePS", FAILED(hr) ? hr : E_FAIL, errBlob.Get());
        failed_ = true;
        return false;
    }

    hr = dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                 nullptr, vs_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !vs_) { recordError("CreateVS", hr); failed_ = true; Shutdown(); return false; }

    hr = dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(),
                                nullptr, ps_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !ps_) { recordError("CreatePS", hr); failed_ = true; Shutdown(); return false; }

    // 与 gs_uav_common.hlsl 中 VsInput 逐字段对齐（总步长 56B）
    const D3D11_INPUT_ELEMENT_DESC layoutDesc[] = {
        {"POSITION", 0u, DXGI_FORMAT_R32G32_FLOAT,       0u,  0u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"COLOR",    0u, DXGI_FORMAT_R32G32B32A32_FLOAT, 0u,  8u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT,       0u, 24u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 1u, DXGI_FORMAT_R32_FLOAT,          0u, 32u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 2u, DXGI_FORMAT_R32G32_UINT,        0u, 36u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 3u, DXGI_FORMAT_R32_FLOAT,          0u, 44u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 4u, DXGI_FORMAT_R32G32_FLOAT,       0u, 48u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
    };
    hr = dev->CreateInputLayout(layoutDesc, static_cast<UINT>(sizeof(layoutDesc) / sizeof(layoutDesc[0])),
                                vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                layout_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !layout_) { recordError("CreateInputLayout", hr); failed_ = true; Shutdown(); return false; }

    D3D11_SAMPLER_DESC sd{};
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MinLOD = 0.0f;
    sd.MaxLOD = 0.0f;
    sd.MaxAnisotropy = 1u;

    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    hr = dev->CreateSamplerState(&sd, pointSampler_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !pointSampler_) { recordError("CreatePointSampler", hr); failed_ = true; Shutdown(); return false; }

    sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    hr = dev->CreateSamplerState(&sd, linearSampler_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !linearSampler_) { recordError("CreateLinearSampler", hr); failed_ = true; Shutdown(); return false; }

    ready_ = true;
    return true;
}

ID3D11BlendState *GSDx11Shaders::GetBlendState(const GSDx11BlendMapping &map) noexcept
{
    if (!Ready()) return nullptr;
    ID3D11Device *dev = device_.Device();
    if (dev == nullptr) return nullptr;

    const bool enable = map.supported && !(map.srcBlend == GSDx11BlendFactor::One && map.destBlend == GSDx11BlendFactor::Zero);
    const uint32_t key = (enable ? 1u : 0u) | (static_cast<uint32_t>(map.blendOp) << 1u) |
                         (static_cast<uint32_t>(map.srcBlend) << 5u) |
                         (static_cast<uint32_t>(map.destBlend) << 11u) |
                         (map.dualSource ? (1u << 17u) : 0u);

    if (const auto it = blendCache_.find(key); it != blendCache_.end())
    {
        ++stats_.blendCacheHits;
        return it->second.Get();
    }

    D3D11_BLEND_DESC bd{};
    auto &rt = bd.RenderTarget[0];
    rt.BlendEnable = enable ? TRUE : FALSE;
    rt.BlendOp = ToD3DBlendOp(map.blendOp);
    rt.SrcBlend = ToD3DBlendFactor(map.srcBlend);
    rt.DestBlend = ToD3DBlendFactor(map.destBlend);
    rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ONE;
    rt.DestBlendAlpha = D3D11_BLEND_ZERO;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    Microsoft::WRL::ComPtr<ID3D11BlendState> state;
    if (FAILED(dev->CreateBlendState(&bd, state.GetAddressOf())) || !state) return nullptr;
    auto *raw = state.Get();
    blendCache_.emplace(key, std::move(state));
    return raw;
}

ID3D11DepthStencilState *GSDx11Shaders::GetDepthState(GSDx11ComparisonFunc func, bool zWriteEnable) noexcept
{
    if (!Ready()) return nullptr;
    ID3D11Device *dev = device_.Device();
    if (dev == nullptr) return nullptr;

    const uint32_t key = (static_cast<uint32_t>(func) << 1u) | (zWriteEnable ? 1u : 0u);
    if (const auto it = depthCache_.find(key); it != depthCache_.end())
    {
        ++stats_.depthCacheHits;
        return it->second.Get();
    }

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = TRUE;
    dsd.DepthWriteMask = zWriteEnable ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
    dsd.DepthFunc = ToD3DCompFunc(func);
    dsd.StencilEnable = FALSE;

    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> state;
    if (FAILED(dev->CreateDepthStencilState(&dsd, state.GetAddressOf())) || !state) return nullptr;
    auto *raw = state.Get();
    depthCache_.emplace(key, std::move(state));
    return raw;
}

void GSDx11Shaders::Shutdown() noexcept
{
    depthCache_.clear();
    blendCache_.clear();
    linearSampler_.Reset();
    pointSampler_.Reset();
    layout_.Reset();
    ps_.Reset();
    vs_.Reset();
    ready_ = false;
}
```
WebChannel 会话已建立并关闭 (SID=9oLHHh...T_jA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_433d51c846193e42 responseId=rc_17035554fbe9ddd6
生成遥测: 出 3.8K tok · 解码 165.0 t/s (峰值 216) · 端到端 76.9 t/s · 首字 18.6s · 总 48.9s

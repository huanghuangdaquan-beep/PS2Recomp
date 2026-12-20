生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 编写 D3D11 设备及上下文管理类的 C++ 源码
[Agent 状态] 编写 GSDx11Device 类的定义与实现
[思考] 规划您的代码第三批次处理细节
模型输出:
### 1. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.h`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.h
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "runtime/gs/dx11/gs_dx11_config.h"

#include <cstdint>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

struct GSDx11DeviceCaps
{
    uint32_t featureLevel = 0u;
    bool supportsNoOverwriteStructuredSrv = false;
    bool supportsDualSourceBlend = false;
    bool supportsStructuredDynamicBuffer = false;
    bool isWarp = false;
    bool ready = false;
    bool deviceLost = false;
};

class GSDx11Device
{
public:
    explicit GSDx11Device(const GSDx11Config &config) noexcept;
    ~GSDx11Device();

    GSDx11Device(const GSDx11Device &) = delete;
    GSDx11Device &operator=(const GSDx11Device &) = delete;
    GSDx11Device(GSDx11Device &&) = delete;
    GSDx11Device &operator=(GSDx11Device &&) = delete;

    bool Initialize() noexcept;
    bool ProbeCapabilities() noexcept;

    // 未就绪或已丢失时返回 nullptr 防护
    ID3D11Device *Device() const noexcept { return Ready() ? device_.Get() : nullptr; }
    ID3D11DeviceContext *Context() const noexcept { return Ready() ? context_.Get() : nullptr; }
    const GSDx11DeviceCaps &Caps() const noexcept { return caps_; }
    bool Ready() const noexcept { return caps_.ready && !caps_.deviceLost && device_ && context_; }
    bool Lost() const noexcept { return caps_.deviceLost; }

    void NoteFlush() noexcept { ++flushesSinceCheck_; }
    bool CheckDeviceRemoved() noexcept;
    void MarkLost() noexcept;
    void Shutdown() noexcept;
    const char *LastError() const noexcept { return lastError_; }

private:
    void recordError(const char *stage, HRESULT hr) noexcept;

    GSDx11Config config_{};
    GSDx11DeviceCaps caps_{};
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    uint32_t flushesSinceCheck_ = 0u;
    char lastError_[128]{};
};
```

### 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp
#include "gs_dx11_device.h"

#include <cstdio>

namespace
{
const char *HResultName(HRESULT hr) noexcept
{
    switch (hr)
    {
    case S_OK: return "S_OK";
    case E_INVALIDARG: return "E_INVALIDARG";
    case E_OUTOFMEMORY: return "E_OUTOFMEMORY";
    case E_FAIL: return "E_FAIL";
    case DXGI_ERROR_DEVICE_REMOVED: return "DXGI_ERROR_DEVICE_REMOVED";
    case DXGI_ERROR_DEVICE_HUNG: return "DXGI_ERROR_DEVICE_HUNG";
    case DXGI_ERROR_DEVICE_RESET: return "DXGI_ERROR_DEVICE_RESET";
    case DXGI_ERROR_DRIVER_INTERNAL_ERROR: return "DXGI_ERROR_DRIVER_INTERNAL_ERROR";
    case DXGI_ERROR_UNSUPPORTED: return "DXGI_ERROR_UNSUPPORTED";
    default: return "HRESULT";
    }
}
} // namespace

GSDx11Device::GSDx11Device(const GSDx11Config &config) noexcept
    : config_(config)
{
    lastError_[0] = '\0';
}

GSDx11Device::~GSDx11Device()
{
    Shutdown();
}

void GSDx11Device::recordError(const char *stage, HRESULT hr) noexcept
{
    std::snprintf(lastError_, sizeof(lastError_), "%s: %s (0x%08lX)",
                  stage != nullptr ? stage : "dx11",
                  HResultName(hr),
                  static_cast<unsigned long>(hr));
}

bool GSDx11Device::Initialize() noexcept
{
    Shutdown();
    lastError_[0] = '\0';

    if (config_.failTest == GSDx11FailTestMode::Context)
    {
        recordError("PS2X_GS_FAIL_TEST(context)", E_FAIL);
        return false;
    }

    const D3D_DRIVER_TYPE driverType =
        config_.useWarpAdapter ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
    const UINT flags = D3D11_CREATE_DEVICE_SINGLETHREADED;
    const D3D_FEATURE_LEVEL levelsAll[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL actualLevel = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDevice(
        nullptr, driverType, nullptr, flags,
        levelsAll, static_cast<UINT>(sizeof(levelsAll) / sizeof(levelsAll[0])),
        D3D11_SDK_VERSION, device_.ReleaseAndGetAddressOf(), &actualLevel,
        context_.ReleaseAndGetAddressOf());

    if (hr == E_INVALIDARG)
    {
        const D3D_FEATURE_LEVEL level110[] = {D3D_FEATURE_LEVEL_11_0};
        hr = D3D11CreateDevice(
            nullptr, driverType, nullptr, flags,
            level110, 1u, D3D11_SDK_VERSION,
            device_.ReleaseAndGetAddressOf(), &actualLevel,
            context_.ReleaseAndGetAddressOf());
    }

    if (FAILED(hr) || !device_ || !context_)
    {
        recordError("D3D11CreateDevice", FAILED(hr) ? hr : E_FAIL);
        Shutdown();
        return false;
    }

    caps_.featureLevel = static_cast<uint32_t>(actualLevel);
    caps_.isWarp = config_.useWarpAdapter;
    caps_.deviceLost = false;
    flushesSinceCheck_ = 0u;

    if (!ProbeCapabilities())
    {
        recordError("ProbeCapabilities", E_FAIL);
        Shutdown();
        return false;
    }

    caps_.ready = true;
    return true;
}

bool GSDx11Device::ProbeCapabilities() noexcept
{
    if (!device_) return false;

    D3D11_FEATURE_DATA_D3D11_OPTIONS opts{};
    if (SUCCEEDED(device_->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &opts, sizeof(opts))))
    {
        caps_.supportsNoOverwriteStructuredSrv = (opts.MapNoOverwriteOnDynamicBufferSRV != FALSE);
    }

    // 实测创建 256B MISC_BUFFER_STRUCTURED + DYNAMIC 缓冲及 SRV
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = 256u;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 16u;

    Microsoft::WRL::ComPtr<ID3D11Buffer> testBuf;
    if (SUCCEEDED(device_->CreateBuffer(&bd, nullptr, testBuf.GetAddressOf())) && testBuf)
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format = DXGI_FORMAT_UNKNOWN;
        srvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        srvd.Buffer.FirstElement = 0u;
        srvd.Buffer.NumElements = 16u;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> testSrv;
        caps_.supportsStructuredDynamicBuffer =
            SUCCEEDED(device_->CreateShaderResourceView(testBuf.Get(), &srvd, testSrv.GetAddressOf())) && testSrv;
    }

    // 实测双源混合（SRC1_ALPHA / INV_SRC1_ALPHA）
    D3D11_BLEND_DESC blendDesc{};
    blendDesc.RenderTarget[0].BlendEnable = TRUE;
    blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC1_ALPHA;
    blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC1_ALPHA;
    blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    Microsoft::WRL::ComPtr<ID3D11BlendState> testBlend;
    caps_.supportsDualSourceBlend =
        SUCCEEDED(device_->CreateBlendState(&blendDesc, testBlend.GetAddressOf())) && testBlend;

    return true;
}

bool GSDx11Device::CheckDeviceRemoved() noexcept
{
    if (caps_.deviceLost) return true;
    if (!device_) return false;

    // 预算制：禁止每批轮询设备状态，避免老 ICD 上下文锁开销
    const uint32_t budget = config_.errCheckBudget > 0u ? config_.errCheckBudget : 64u;
    if (flushesSinceCheck_ < budget) return false;
    flushesSinceCheck_ = 0u;

    const HRESULT reason = device_->GetDeviceRemovedReason();
    if (SUCCEEDED(reason)) return false;

    recordError("GetDeviceRemovedReason", reason);
    MarkLost();
    return true;
}

void GSDx11Device::MarkLost() noexcept
{
    caps_.deviceLost = true;
    caps_.ready = false;
    context_.Reset();
    device_.Reset();
}

void GSDx11Device::Shutdown() noexcept
{
    context_.Reset();
    device_.Reset();
    caps_ = GSDx11DeviceCaps{};
    flushesSinceCheck_ = 0u;
}
```
WebChannel 会话已建立并关闭 (SID=xl7sJw...ZXNw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_b035b1a438e1be16 responseId=rc_a92bac5374b65e20
生成遥测: 出 2.3K tok · 解码 168.4 t/s (峰值 208) · 端到端 59.0 t/s · 首字 18.8s · 总 38.4s

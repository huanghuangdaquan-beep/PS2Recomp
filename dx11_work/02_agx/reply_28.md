生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 编写 gs_dx11_device.cpp 完整实现逻辑
[Agent 状态] 编写 gs_dx11_device.cpp 初始化与状态机代码
[思考] Checking gs_dx11_device.cpp size for response limits
模型输出:
### `ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp`（v2，上半部：含头文件/辅助/生命周期/Initialize/TryRecoverIfNeeded）

```cpp
// ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp
// 版本：v2（来源：第 28 轮 / 匹配第 27 轮 gs_dx11_device.h）
// 相对 v1 变更：
//   1. FL 门槛收紧至 11_1 / 11_0（移除 FL10.x，actualLevel < 11_0 直接 PermanentFail）；
//   2. 落地 4 态生命周期状态机（Never/Ok/TransientFail/PermanentFail）与有界退避重试
//      （kMaxInitRetries=10、kRetryBackoffCalls=120）；
//   3. IsDxReady() 仅检查真实设备与状态机，不读环境变量；
//   4. ProbeCaps 补全 MapNoOverwriteOnDynamicBufferSRV、256B 结构化 DYNAMIC 缓冲、
//      SRC1_ALPHA/INV_SRC1_ALPHA 双源混合与 SM5/UAV 探测；
//   5. 失败路径仅写 lastError 缓冲，诊断日志默认全关、不每帧输出。
// 回执坐标：【待填】

#include "gs_dx11_device.h"

#ifdef _WIN32

#include <cstdio>
#include <cstring>

namespace {

thread_local char g_lastDeviceError[256]{};

const char *HrName(HRESULT hr) noexcept {
    switch (hr) {
    case S_OK: return "S_OK";
    case E_INVALIDARG: return "E_INVALIDARG";
    case E_OUTOFMEMORY: return "E_OUTOFMEMORY";
    case E_FAIL: return "E_FAIL";
    case DXGI_ERROR_DEVICE_REMOVED: return "DXGI_ERROR_DEVICE_REMOVED";
    case DXGI_ERROR_DEVICE_HUNG: return "DXGI_ERROR_DEVICE_HUNG";
    case DXGI_ERROR_DEVICE_RESET: return "DXGI_ERROR_DEVICE_RESET";
    case DXGI_ERROR_DRIVER_INTERNAL_ERROR: return "DXGI_ERROR_DRIVER_INTERNAL_ERROR";
    case DXGI_ERROR_UNSUPPORTED: return "DXGI_ERROR_UNSUPPORTED";
    case DXGI_ERROR_SDK_COMPONENT_MISSING: return "DXGI_ERROR_SDK_COMPONENT_MISSING";
    default: return "HRESULT_UNKNOWN";
    }
}

void RecordLastError(const char *stage, const char *reason, HRESULT hr) noexcept {
    std::snprintf(g_lastDeviceError, sizeof(g_lastDeviceError),
                  "[gs_dx11_device] %s failed: %s (0x%08lX %s)",
                  stage ? stage : "?",
                  reason ? reason : "?",
                  static_cast<unsigned long>(hr),
                  HrName(hr));
}

void CopyWideToUtf8(const wchar_t *src, char *dst, size_t dstBytes) noexcept {
    if (!dst || dstBytes == 0u) {
        return;
    }
    dst[0] = '\0';
    if (!src || src[0] == L'\0') {
        return;
    }
    const int written = WideCharToMultiByte(
        CP_UTF8, 0u, src, -1, dst, static_cast<int>(dstBytes), nullptr, nullptr);
    if (written <= 0) {
        dst[0] = '\0';
    } else {
        dst[dstBytes - 1u] = '\0';
    }
}

} // namespace

GSDx11Device::~GSDx11Device() {
    Shutdown();
}

void GSDx11Device::ReleaseComObjects() noexcept {
    context1_.Reset();
    context_.Reset();
    device1_.Reset();
    device_.Reset();
}

void GSDx11Device::Shutdown() noexcept {
    ReleaseComObjects();
    caps_ = GSDx11DeviceCaps{};
    state_ = GSDx11LifecycleState::Never;
    retryCount_ = 0u;
    callsSinceFail_ = 0u;
    flushesSinceCheck_ = 0u;
    lastErrorHr_ = 0;
}

bool GSDx11Device::IsTransientHr(HRESULT hr) noexcept {
    switch (hr) {
    case DXGI_ERROR_DEVICE_RESET:
    case DXGI_ERROR_DEVICE_HUNG:
    case DXGI_ERROR_DEVICE_REMOVED:
    case DXGI_ERROR_WAS_STILL_DRAWING:
    case E_OUTOFMEMORY:
        return true;
    default:
        return false;
    }
}

bool GSDx11Device::IsDxReady() const noexcept {
    return state_ == GSDx11LifecycleState::Ok && device_ != nullptr && context_ != nullptr;
}

void GSDx11Device::NoteFlush() noexcept {
    ++flushesSinceCheck_;
    if (state_ == GSDx11LifecycleState::TransientFail) {
        ++callsSinceFail_;
    }
}

void GSDx11Device::MarkLost(bool permanent, const char *reason, long hr) noexcept {
    lastErrorHr_ = hr;
    ReleaseComObjects();
    flushesSinceCheck_ = 0u;
    callsSinceFail_ = 0u;

    const HRESULT hres = static_cast<HRESULT>(hr);
    RecordLastError("MarkLost", reason ? reason : HrName(hres), hres);

    if (permanent || retryCount_ >= kMaxInitRetries) {
        state_ = GSDx11LifecycleState::PermanentFail;
    } else {
        ++retryCount_;
        state_ = GSDx11LifecycleState::TransientFail;
    }
}

bool GSDx11Device::Initialize(const GSDx11Config &cfg) {
    if (state_ == GSDx11LifecycleState::PermanentFail) {
        return false;
    }
    if (IsDxReady()) {
        return true;
    }

    errCheckBudget_ = (cfg.errCheckBudget > 0u) ? cfg.errCheckBudget : 64u;
    flushesSinceCheck_ = 0u;
    ReleaseComObjects();

    const D3D_DRIVER_TYPE driverType =
        cfg.useWarpAdapter ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
    const UINT createFlags = D3D11_CREATE_DEVICE_SINGLETHREADED;
    const D3D_FEATURE_LEVEL levels11[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0
    };

    D3D_FEATURE_LEVEL actualLevel = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(
        nullptr, driverType, nullptr, createFlags,
        levels11, 2u, D3D11_SDK_VERSION,
        device_.ReleaseAndGetAddressOf(), &actualLevel, context_.ReleaseAndGetAddressOf());

    if (hr == E_INVALIDARG) {
        const D3D_FEATURE_LEVEL level11_0 = D3D_FEATURE_LEVEL_11_0;
        hr = D3D11CreateDevice(
            nullptr, driverType, nullptr, createFlags,
            &level11_0, 1u, D3D11_SDK_VERSION,
            device_.ReleaseAndGetAddressOf(), &actualLevel, context_.ReleaseAndGetAddressOf());
    }

    if (FAILED(hr) || !device_ || !context_) {
        lastErrorHr_ = static_cast<long>(hr);
        ReleaseComObjects();
        RecordLastError("D3D11CreateDevice", HrName(hr), hr);
        if (IsTransientHr(hr) && retryCount_ < kMaxInitRetries) {
            ++retryCount_;
            callsSinceFail_ = 0u;
            state_ = GSDx11LifecycleState::TransientFail;
        } else {
            state_ = GSDx11LifecycleState::PermanentFail;
        }
        return false;
    }

    // FL10.x 能建设备但无法编译/运行 SM5(vs_5_0/ps_5_0) 与 PS UAV 写 VRAM，直接判 PermanentFail
    if (actualLevel < D3D_FEATURE_LEVEL_11_0) {
        lastErrorHr_ = static_cast<long>(DXGI_ERROR_UNSUPPORTED);
        ReleaseComObjects();
        RecordLastError("FeatureLevelCheck", "FL < 11_0 (SM5/UAV unsupported)", DXGI_ERROR_UNSUPPORTED);
        state_ = GSDx11LifecycleState::PermanentFail;
        return false;
    }

    (void)device_.As(&device1_);
    (void)context_.As(&context1_);

    caps_ = GSDx11DeviceCaps{};
    caps_.featureLevel = actualLevel;
    caps_.isWarp = cfg.useWarpAdapter;
    ProbeCaps(cfg);

    state_ = GSDx11LifecycleState::Ok;
    retryCount_ = 0u;
    callsSinceFail_ = 0u;
    lastErrorHr_ = static_cast<long>(S_OK);
    return true;
}

bool GSDx11Device::TryRecoverIfNeeded(const GSDx11Config &cfg) {
    if (IsDxReady()) {
        return true;
    }
    if (state_ == GSDx11LifecycleState::PermanentFail) {
        return false;
    }
    if (state_ == GSDx11LifecycleState::Never) {
        return Initialize(cfg);
    }
    if (retryCount_ >= kMaxInitRetries) {
        state_ = GSDx11LifecycleState::PermanentFail;
        return false;
    }
    if (callsSinceFail_ < kRetryBackoffCalls) {
        return false;
    }
    callsSinceFail_ = 0u;
    return Initialize(cfg);
}
```

未完成: `ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp` 剩余 2 个方法（`CheckDeviceRemoved()`、`ProbeCaps(const GSDx11Config &cfg)` 及末尾 `#endif // _WIN32`）。下一批续问直接接在 `TryRecoverIfNeeded` 后补齐。
WebChannel 会话已建立并关闭 (SID=8RkCBF...HXiw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_4f776ab275cdcc75 responseId=rc_413583af57dbb531
生成遥测: 出 2.0K tok · 解码 153.3 t/s (峰值 192) · 端到端 44.2 t/s · 首字 25.8s · 总 45.6s

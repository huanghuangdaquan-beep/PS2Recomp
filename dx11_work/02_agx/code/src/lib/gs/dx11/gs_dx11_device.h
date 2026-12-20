// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.h
// 来源：reply_09（r_b035b1a438e1be16/rc_a92bac5374b65e20，4 Neon，COMPLETED）
//       + reply_21（D 补读同步：生命周期状态机枚举与字段，r_fb9772423daa866e/rc_7ad6b01671118d6a，4 Neon）
// 【台账 A8】state_/transientRetries_/nextRetryMs_ 已声明，但 .cpp 的 Initialize/MarkLost 尚未同步更新；
//            一期不建 DXGI 交换链，瞬态失败窗口内 Present 持续回退 raylib CPU 帧。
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

// 补读同步（reply_21 §D）：设备生命周期状态机，替代旧版一次性 tried 锁存。
// Never=未初始化；Ok=正常；TransientFail=设备移除/挂起/未就绪，允许有界退避重试；
// PermanentFail=shader/驱动拒绝/坏描述符/重试耗尽，不再重试。
enum class GSDx11LifecycleState : uint8_t
{
    Never = 0,
    Ok = 1,
    TransientFail = 2,
    PermanentFail = 3,
};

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

    // 生命周期状态机（reply_21 §D）；【台账 A8】.cpp 同步待补。
    GSDx11LifecycleState state_ = GSDx11LifecycleState::Never;
    uint32_t transientRetries_ = 0u;
    static constexpr uint32_t kMaxTransientRetries = 3u;
    uint64_t nextRetryMs_ = 0ull;
};

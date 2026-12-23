// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.h
// I_Z32 / Z24 D3D11 深度纹理槽位最小路径：
// - 启动时通过 CheckFormatSupport 探测 R24G8_TYPELESS (D24_UNORM_S8_UINT DSV + R24_UNORM_X8_TYPELESS SRV)
//   与 R32_TYPELESS (D32_FLOAT DSV + R32_FLOAT SRV)，能力不足时粘性回退 CPU（不触发整卡 OnDeviceLost）；
// - 按 (zbp, fbw, zpsm) 维护最多 8 个 LRU 深度槽，供 HW_RT / DSV 附着绑定与深度采样读回；
// - 精度边界：Z24 与 D24_UNORM 为 1:1 精确映射；Z32 在 D32_FLOAT 下超过 24 位尾数有损，
//   因此 M1 UAV 路径使用精确 32 位整数 UAV Z，DSV 路径默认仅承接 Z24（反深度归一化未完成前仅 ALWAYS）。
#pragma once

#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <wrl/client.h>

class GSDx11Device;

struct GSDx11DepthCaps
{
    bool supportsD24S8 = false; // R24G8_TYPELESS + D24_UNORM_S8_UINT + R24_UNORM_X8_TYPELESS
    bool supportsD32F = false;  // R32_TYPELESS + D32_FLOAT + R32_FLOAT
};

struct GSDx11DepthSlotView
{
    ID3D11DepthStencilView *dsv = nullptr;
    ID3D11ShaderResourceView *srv = nullptr;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint8_t zpsm = 0u;
};

class GSDx11DepthTarget
{
public:
    static constexpr uint32_t kSlotCapacity = 8u;
    static constexpr uint32_t kMaxDim = 2048u;

    GSDx11DepthTarget() noexcept = default;
    ~GSDx11DepthTarget() { Shutdown(); }

    GSDx11DepthTarget(const GSDx11DepthTarget &) = delete;
    GSDx11DepthTarget &operator=(const GSDx11DepthTarget &) = delete;

    bool Initialize(GSDx11Device &device, uint8_t *hostVram, uint32_t vramSize) noexcept;
    void Shutdown() noexcept;
    void Reset() noexcept;

    bool Ready() const noexcept { return ready_ && !stickyFallback_; }
    const GSDx11DepthCaps &Caps() const noexcept { return caps_; }
    const char *LastError() const noexcept { return lastError_; }
    bool HasDirtySlots() const noexcept;

    // 校验给定 zpsm 是否具备 DSV 承接能力（Z24 需 D24S8；Z32 仅显式允许有损 D32F 时返回 true）
    bool CanBindDsvForPsm(uint8_t zpsm, bool allowLossyD32F = false) const noexcept;

    // 按 (zbp, fbw, zpsm, width, height) 获取或创建深度槽，返回 DSV 与深度 SRV
    bool AcquireSlot(uint32_t zbp, uint32_t fbw, uint8_t zpsm,
                     uint32_t width, uint32_t height,
                     GSDx11DepthSlotView &outView) noexcept;

    // 标记指定槽已被 GPU 写入深度，在 Sync/Present/ReadVram/CPU 回退前需回拷至 hostVram
    void MarkSlotDirty(uint32_t zbp, uint32_t fbw, uint8_t zpsm, const GSDx11PageSet &pages) noexcept;

    // 使用 ClearDepthStencilView 清空指定深度槽（zVal 为 PS2 整数深度）
    bool ClearSlot(uint32_t zbp, uint32_t fbw, uint8_t zpsm, uint32_t zVal) noexcept;

    // 将全部 GPU 脏深度槽经 staging 回读，并经 GSMem::WriteZ24/WriteZ32 写回 hostVram
    bool ReadbackAllDirtyToHostVram(GSDx11PageSet &outWrittenPages) noexcept;

    // Host 改写 VRAM 时失效全部深度槽（脏槽调用前应先 ReadbackAllDirtyToHostVram）
    void InvalidateAll() noexcept;

private:
    struct DepthSlot
    {
        bool valid = false;
        bool dirtyOnGpu = false;
        uint32_t zbp = 0u;
        uint32_t fbw = 0u;
        uint8_t zpsm = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        uint64_t lastUseSeq = 0ull;
        GSDx11PageSet dirtyPages{};
        Microsoft::WRL::ComPtr<ID3D11Texture2D> depthTex;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    };

    void MarkStickyFallback(const char *reason) noexcept;
    void ReleaseSlot(DepthSlot &slot) noexcept;
    bool ReadbackSlot(DepthSlot &slot, GSDx11PageSet &outWrittenPages) noexcept;

    GSDx11Device *device_ = nullptr;
    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSDx11DepthCaps caps_{};
    bool ready_ = false;
    bool stickyFallback_ = false;
    char lastError_[160]{};

    std::array<DepthSlot, kSlotCapacity> slots_{};
    uint64_t useSeq_ = 0ull;
};
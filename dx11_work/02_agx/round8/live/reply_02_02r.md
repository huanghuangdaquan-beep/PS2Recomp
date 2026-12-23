生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完善非索引纹理映射及深度缓冲处理路径
[Agent 状态] 补全 GSDx11NonIndexedTex 完整实现类
[Agent 状态] 完成后端 BindAndDraw 绑定逻辑接线
[Agent 状态] 落实 HLSL 着色器纹理采样段
[Agent 状态] 构建 I_Z32 与 Z24 深度读写路径
[Agent 状态] 配置开关及回退验收逻辑
[思考] 查阅截断处的深度槽类头文件以恢复上下文内容
模型输出:
### 续传对齐与状态说明

- **项 1（`src/lib/gs/dx11/gs_dx11_non_indexed_tex.h` / `.cpp`）**：上一轮已完整交付，**已实现，无需改动**。
- **项 3（`src/lib/gs/dx11/shaders/gs_uav_common.hlsl` / `gs_uav_ps.hlsl`）**：经对照源码核对，**现状已实现，无需改动**：
  1. `gs_uav_common.hlsl` 已声明 `t0 = g_clutTex (R32_UINT)`、`t1 = g_texTex (Texture2D)`、`t2 = g_idxTex (R8_UINT)`，`FLAG_TEX_MIRROR_LAYOUT = 1u << 8u`、`FLAG_SWIZZLE_Z32 = 1u << 10u` 已就位。
  2. `gs_uav_ps.hlsl` 的 `FetchNonIndexedTexel` 已按 `g_texTex.Load(int3(int(tc.x), int(tc.y), 0))` 整数直读 `R8G8B8A8_UNORM`（复用大槽位子矩形上传无 UV 缩放漂移），并由 `ApplyNonIndexedTexAlpha` 按 `g_alphaState.z`（`ta0/ta1`）与 `FLAG_AEM` 实时展开 CT24/CT16/CT16S Alpha。
  3. `gs_uav_ps.hlsl` `psMain` 已具备双单精度 Z 插值、`AddrZ32Swizzle`（受 `FLAG_SWIZZLE_Z32` 门控）、整数 `ztst (0/1/2/3)` 测试与 `g_zInfo.w == 0u`（`!zmask`）写回；只需 C++ 侧补齐 `zbp << 5u`、准入放行与 `batchZPages_` 极性修正即可生效。
- 以下从上一轮截断处（`gs_dx11_depth_target.h`）起补全全部剩余文件与函数级补丁。

---

### 1. I_Z32 / Z24 D3D11 深度纹理槽位（完整文件）

=== FILE: src/lib/gs/dx11/gs_dx11_depth_target.h ===
```h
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
```

=== FILE: src/lib/gs/dx11/gs_dx11_depth_target.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.cpp
#include "gs_dx11_depth_target.h"

#include "gs_dx11_device.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
bool CheckFormatFlags(ID3D11Device *dev, DXGI_FORMAT fmt, UINT required) noexcept
{
    UINT support = 0u;
    return SUCCEEDED(dev->CheckFormatSupport(fmt, &support)) && ((support & required) == required);
}
} // namespace

void GSDx11DepthTarget::MarkStickyFallback(const char *reason) noexcept
{
    stickyFallback_ = true;
    ready_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "unknown");
}

bool GSDx11DepthTarget::Initialize(GSDx11Device &device, uint8_t *hostVram, uint32_t vramSize) noexcept
{
    Shutdown();
    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = vramSize;
    stickyFallback_ = false;
    lastError_[0] = '\0';

    if (!device.Ready() || device.Device() == nullptr || device.Context() == nullptr ||
        hostVram_ == nullptr || vramSize_ < 4u)
    {
        MarkStickyFallback("depth target init: device or hostVram not ready");
        return false;
    }

    ID3D11Device *dev = device.Device();
    // 能力探测：D24_UNORM_S8_UINT（精确承接 PSM_Z24）与 D32_FLOAT（可选承接 PSM_Z32）
    caps_.supportsD24S8 =
        CheckFormatFlags(dev, DXGI_FORMAT_R24G8_TYPELESS, D3D11_FORMAT_SUPPORT_TEXTURE2D) &&
        CheckFormatFlags(dev, DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_FORMAT_SUPPORT_DEPTH_STENCIL) &&
        CheckFormatFlags(dev, DXGI_FORMAT_R24_UNORM_X8_TYPELESS,
                         D3D11_FORMAT_SUPPORT_SHADER_LOAD | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE);

    caps_.supportsD32F =
        CheckFormatFlags(dev, DXGI_FORMAT_R32_TYPELESS, D3D11_FORMAT_SUPPORT_TEXTURE2D) &&
        CheckFormatFlags(dev, DXGI_FORMAT_D32_FLOAT, D3D11_FORMAT_SUPPORT_DEPTH_STENCIL) &&
        CheckFormatFlags(dev, DXGI_FORMAT_R32_FLOAT,
                         D3D11_FORMAT_SUPPORT_SHADER_LOAD | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE);

    if (!caps_.supportsD24S8 && !caps_.supportsD32F)
    {
        MarkStickyFallback("depth target init: neither D24S8 nor D32F supported");
        return false;
    }

    ready_ = true;
    return true;
}

void GSDx11DepthTarget::ReleaseSlot(DepthSlot &slot) noexcept
{
    slot.staging.Reset();
    slot.srv.Reset();
    slot.dsv.Reset();
    slot.depthTex.Reset();
    slot.valid = false;
    slot.dirtyOnGpu = false;
    slot.dirtyPages.clearAll();
    slot.width = 0u;
    slot.height = 0u;
}

void GSDx11DepthTarget::Shutdown() noexcept
{
    for (auto &s : slots_) ReleaseSlot(s);
    useSeq_ = 0ull;
    caps_ = GSDx11DepthCaps{};
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    ready_ = false;
}

void GSDx11DepthTarget::Reset() noexcept
{
    for (auto &s : slots_)
    {
        s.valid = false;
        s.dirtyOnGpu = false;
        s.dirtyPages.clearAll();
        s.lastUseSeq = 0ull;
    }
    useSeq_ = 0ull;
}

bool GSDx11DepthTarget::HasDirtySlots() const noexcept
{
    for (const auto &s : slots_)
    {
        if (s.valid && s.dirtyOnGpu) return true;
    }
    return false;
}

bool GSDx11DepthTarget::CanBindDsvForPsm(uint8_t zpsm, bool allowLossyD32F) const noexcept
{
    if (!Ready()) return false;
    const uint8_t masked = static_cast<uint8_t>(zpsm & 0x3Fu);
    if (masked == GS_PSM_Z24) return caps_.supportsD24S8;
    if (masked == GS_PSM_Z32) return allowLossyD32F && caps_.supportsD32F;
    return false;
}

bool GSDx11DepthTarget::AcquireSlot(uint32_t zbp, uint32_t fbw, uint8_t zpsm,
                                    uint32_t width, uint32_t height,
                                    GSDx11DepthSlotView &outView) noexcept
{
    outView = GSDx11DepthSlotView{};
    if (!Ready() || device_ == nullptr || !device_->Ready()) return false;

    const uint8_t masked = static_cast<uint8_t>(zpsm & 0x3Fu);
    if (masked != GS_PSM_Z24 && masked != GS_PSM_Z32) return false;
    if ((masked == GS_PSM_Z24 && !caps_.supportsD24S8) ||
        (masked == GS_PSM_Z32 && !caps_.supportsD32F))
    {
        return false;
    }

    const uint32_t reqW = std::clamp(width, 64u, kMaxDim);
    const uint32_t reqH = std::clamp(height, 64u, kMaxDim);

    // 1. 命中查找（同 zbp/fbw/zpsm 且物理尺寸足够）
    for (auto &s : slots_)
    {
        if (s.valid && s.zbp == zbp && s.fbw == fbw && s.zpsm == masked &&
            s.width >= reqW && s.height >= reqH && s.dsv && s.srv)
        {
            s.lastUseSeq = ++useSeq_;
            outView = GSDx11DepthSlotView{s.dsv.Get(), s.srv.Get(), s.width, s.height, masked};
            return true;
        }
    }

    // 2. 选取槽位（空槽优先；槽满按 LRU 淘汰，淘汰前若脏先回拷 hostVram）
    size_t idx = kSlotCapacity;
    for (size_t i = 0u; i < kSlotCapacity; ++i)
    {
        if (!slots_[i].valid)
        {
            idx = i;
            break;
        }
    }
    if (idx == kSlotCapacity)
    {
        uint64_t oldest = UINT64_MAX;
        for (size_t i = 0u; i < kSlotCapacity; ++i)
        {
            if (slots_[i].lastUseSeq < oldest)
            {
                oldest = slots_[i].lastUseSeq;
                idx = i;
            }
        }
        if (slots_[idx].dirtyOnGpu)
        {
            GSDx11PageSet flushed{};
            if (!ReadbackSlot(slots_[idx], flushed)) return false;
        }
    }

    DepthSlot &slot = slots_[idx];
    ReleaseSlot(slot);

    const bool isZ24 = (masked == GS_PSM_Z24);
    const DXGI_FORMAT texFmt = isZ24 ? DXGI_FORMAT_R24G8_TYPELESS : DXGI_FORMAT_R32_TYPELESS;
    const DXGI_FORMAT dsvFmt = isZ24 ? DXGI_FORMAT_D24_UNORM_S8_UINT : DXGI_FORMAT_D32_FLOAT;
    const DXGI_FORMAT srvFmt = isZ24 ? DXGI_FORMAT_R24_UNORM_X8_TYPELESS : DXGI_FORMAT_R32_FLOAT;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = reqW;
    td.Height = reqH;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = texFmt;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = device_->Device()->CreateTexture2D(&td, nullptr, slot.depthTex.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !slot.depthTex)
    {
        MarkStickyFallback("depth target: CreateTexture2D failed");
        return false;
    }

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
    dsvd.Format = dsvFmt;
    dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    dsvd.Texture2D.MipSlice = 0u;
    hr = device_->Device()->CreateDepthStencilView(slot.depthTex.Get(), &dsvd, slot.dsv.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !slot.dsv)
    {
        ReleaseSlot(slot);
        MarkStickyFallback("depth target: CreateDepthStencilView failed");
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = srvFmt;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MostDetailedMip = 0u;
    srvd.Texture2D.MipLevels = 1u;
    hr = device_->Device()->CreateShaderResourceView(slot.depthTex.Get(), &srvd, slot.srv.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !slot.srv)
    {
        ReleaseSlot(slot);
        MarkStickyFallback("depth target: CreateShaderResourceView failed");
        return false;
    }

    // D3D11 FL11.0 不支持对 DEPTH_STENCIL 纹理调用 UpdateSubresource，新槽用 ClearDepthStencilView 初始化为 0
    device_->Context()->ClearDepthStencilView(slot.dsv.Get(), D3D11_CLEAR_DEPTH, 0.0f, 0u);

    slot.valid = true;
    slot.dirtyOnGpu = false;
    slot.zbp = zbp;
    slot.fbw = fbw;
    slot.zpsm = masked;
    slot.width = reqW;
    slot.height = reqH;
    slot.lastUseSeq = ++useSeq_;

    outView = GSDx11DepthSlotView{slot.dsv.Get(), slot.srv.Get(), slot.width, slot.height, masked};
    return true;
}

void GSDx11DepthTarget::MarkSlotDirty(uint32_t zbp, uint32_t fbw, uint8_t zpsm,
                                      const GSDx11PageSet &pages) noexcept
{
    const uint8_t masked = static_cast<uint8_t>(zpsm & 0x3Fu);
    for (auto &s : slots_)
    {
        if (s.valid && s.zbp == zbp && s.fbw == fbw && s.zpsm == masked)
        {
            s.dirtyOnGpu = true;
            s.dirtyPages.orWith(pages);
            return;
        }
    }
}

bool GSDx11DepthTarget::ClearSlot(uint32_t zbp, uint32_t fbw, uint8_t zpsm, uint32_t zVal) noexcept
{
    if (!Ready() || device_ == nullptr || !device_->Ready()) return false;
    const uint8_t masked = static_cast<uint8_t>(zpsm & 0x3Fu);
    for (auto &s : slots_)
    {
        if (s.valid && s.zbp == zbp && s.fbw == fbw && s.zpsm == masked && s.dsv)
        {
            const float normDepth = (masked == GS_PSM_Z24)
                                        ? (static_cast<float>(zVal & 0x00FFFFFFu) / 16777215.0f)
                                        : (static_cast<float>(zVal) / 4294967295.0f);
            device_->Context()->ClearDepthStencilView(s.dsv.Get(), D3D11_CLEAR_DEPTH,
                                                      std::clamp(normDepth, 0.0f, 1.0f), 0u);
            s.dirtyOnGpu = true;
            return true;
        }
    }
    return false;
}

bool GSDx11DepthTarget::ReadbackSlot(DepthSlot &slot, GSDx11PageSet &outWrittenPages) noexcept
{
    if (!slot.valid || !slot.dirtyOnGpu || !slot.depthTex || !device_ || !device_->Ready() || !hostVram_)
        return true;

    // 延迟创建对应格式 CPU_ACCESS_READ staging 纹理（Depth -> Staging CopyResource 合法）
    if (!slot.staging)
    {
        D3D11_TEXTURE2D_DESC sd{};
        slot.depthTex->GetDesc(&sd);
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0u;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        const HRESULT hr = device_->Device()->CreateTexture2D(&sd, nullptr, slot.staging.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slot.staging)
        {
            MarkStickyFallback("depth target: CreateTexture2D(staging) failed");
            return false;
        }
    }

    ID3D11DeviceContext *ctx = device_->Context();
    ctx->CopyResource(slot.staging.Get(), slot.depthTex.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(slot.staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        MarkStickyFallback("depth target: Map(staging) failed");
        return false;
    }

    // zbp 为页单位，GSMem::WriteZ24/WriteZ32 接受 256B 块单位（zbp << 5）
    const uint32_t zbpBlocks = slot.zbp << 5u;
    const uint32_t bw = (slot.fbw != 0u) ? slot.fbw : 1u;
    const uint8_t *srcBase = static_cast<const uint8_t *>(mapped.pData);

    for (uint32_t y = 0u; y < slot.height; ++y)
    {
        const uint32_t *row32 = reinterpret_cast<const uint32_t *>(srcBase + static_cast<size_t>(y) * mapped.RowPitch);
        for (uint32_t x = 0u; x < slot.width; ++x)
        {
            if (slot.zpsm == GS_PSM_Z24)
            {
                // D24_UNORM_S8_UINT 小端低 24 位即无损 24-bit 整数深度，WriteZ24 保留高 8 位
                const uint32_t z24 = row32[x] & 0x00FFFFFFu;
                GSMem::WriteZ24(hostVram_, zbpBlocks, bw, x, y, z24);
            }
            else
            {
                float fDepth = 0.0f;
                std::memcpy(&fDepth, &row32[x], sizeof(float));
                const double scaled = std::clamp(static_cast<double>(fDepth), 0.0, 1.0) * 4294967295.0;
                const uint32_t z32 = static_cast<uint32_t>(std::llround(scaled));
                GSMem::WriteZ32(hostVram_, zbpBlocks, bw, x, y, z32);
            }
        }
    }

    ctx->Unmap(slot.staging.Get(), 0u);
    outWrittenPages.orWith(slot.dirtyPages);
    slot.dirtyOnGpu = false;
    slot.dirtyPages.clearAll();
    return true;
}

bool GSDx11DepthTarget::ReadbackAllDirtyToHostVram(GSDx11PageSet &outWrittenPages) noexcept
{
    bool ok = true;
    for (auto &s : slots_)
    {
        if (s.valid && s.dirtyOnGpu)
        {
            if (!ReadbackSlot(s, outWrittenPages)) ok = false;
        }
    }
    return ok;
}

void GSDx11DepthTarget::InvalidateAll() noexcept
{
    for (auto &s : slots_)
    {
        s.valid = false;
        s.dirtyOnGpu = false;
        s.dirtyPages.clearAll();
    }
}
```

---

### 2. 配置项与准入层（eval）函数级补丁

- **落点 1**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`（`struct GSDx11Config` 字段追加）
```cpp
    // R6-D2：非索引纹理经 C++ GSMem 解 swizzle 上传 R8G8B8A8_UNORM 槽位 + HLSL Load 采样
    // env: PS2X_DX11_TEX_MIRROR_LAYOUT，默认 false (0)
    bool enableTexMirrorLayout = false;
    // R6-D3：CT16 / CT16S swizzle 地址（env: PS2X_DX11_SWIZZLE_C16，默认 false）
    bool enableSwizzleC16 = false;
    // R6-D3：Z32 / Z24 swizzle 地址（env: PS2X_DX11_SWIZZLE_Z32，默认 false）
    bool enableSwizzleZ32 = false;
    // Q2-②：I_Z32 / Z24 DX 深度写与深度测试最小路径（env: PS2X_DX11_Z32_DEPTH，默认 false）
    bool enableZ32Depth = false;
```

- **落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`（`LoadGSDx11ConfigFromEnv()` 内追加）
```cpp
    cfg.enableTexMirrorLayout = ReadBoolEnv("PS2X_DX11_TEX_MIRROR_LAYOUT", cfg.enableTexMirrorLayout);
    cfg.enableSwizzleC16      = ReadBoolEnv("PS2X_DX11_SWIZZLE_C16",      cfg.enableSwizzleC16);
    cfg.enableSwizzleZ32      = ReadBoolEnv("PS2X_DX11_SWIZZLE_Z32",      cfg.enableSwizzleZ32);
    cfg.enableZ32Depth        = ReadBoolEnv("PS2X_DX11_Z32_DEPTH",        cfg.enableZ32Depth);
```

- **落点 3**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h`（`struct GSDx11EvalContext` 字段追加）
```cpp
    bool enableNonIndexedTexSlot = false; // enableTexMirrorLayout && nonIdxTex_->Ready()
    bool enableZ32Depth = false;          // PS2X_DX11_Z32_DEPTH（默认 false）
    bool depthDsvReady = false;           // HW_RT/DSV 路径是否支持当前 zpsm
    bool zReverseNormReady = false;       // 反深度归一化完成前强制 false，禁套用 DSV GEQUAL/GREATER
```

- **落点 4**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp`（`hwEvaluate()` 内原 `if (!gs.zbuf.zmask || test.ztst != 1u) return Reject(...);` 完整替换）
```cpp
    // 深度门控（严格沿用仓库 ZMSK 极性：zmask==true 禁写，zmask==false 允许写）
    const bool zWriteEnabled = !gs.zbuf.zmask;
    if (!ctx.enableZ32Depth)
    {
        // 默认基线（PS2X_DX11_Z32_DEPTH=0）：仅放行禁写 + ZTST=ALWAYS(1)，旧行为零改动
        if (zWriteEnabled || test.ztst != 1u)
        {
            return Reject(GSDx11RejectReason::DepthTestOrWrite);
        }
    }
    else
    {
        // ZTE=0 与 DATE=1（含 DATM）一律回退 CPU；仅承接 Z32/Z24
        const uint8_t zpsm = static_cast<uint8_t>(gs.zbuf.psm & 0x3Fu);
        const bool isZ32OrZ24 = (zpsm == GS_PSM_Z32 || zpsm == GS_PSM_Z24);
        if (!test.zte || test.date || !isZ32OrZ24)
        {
            return Reject(GSDx11RejectReason::DepthTestOrWrite);
        }
        if (ctx.mode == GSDx11PathMode::HwRtExperimental)
        {
            // HW_RT/DSV 路径：Z32 在 D32_FLOAT 下有损 -> 回退 CPU；反深度归一化未完成前仅放行 ALWAYS(1)
            if (zpsm != GS_PSM_Z24 || !ctx.depthDsvReady)
            {
                return Reject(GSDx11RejectReason::DepthTestOrWrite);
            }
            if (!ctx.zReverseNormReady && test.ztst != 1u)
            {
                return Reject(GSDx11RejectReason::DepthTestOrWrite);
            }
        }
        else if (test.ztst > 3u)
        {
            // M1 UAV 路径：PS 在 g_vram 中以 32/24 位精确整数完成 Z 测（0/1/2/3）与写回
            return Reject(GSDx11RejectReason::DepthTestOrWrite);
        }
    }
```

---

### 3. `GSDx11Backend` 完整函数级接线补丁

- **落点 5**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`（前置声明与私有成员/辅助方法追加）
```h
// 文件顶部前置声明区追加：
class GSDx11NonIndexedTex;
class GSDx11DepthTarget;

// class GSDx11Backend private: 追加：
    ID3D11ShaderResourceView *ResolveNonIndexedTexSrvLocked(const GSPrimitiveBatch &batch,
                                                            bool &outUsedDecodedSlot) noexcept;
    void FlushDepthTargetToHostLocked() noexcept;

    std::unique_ptr<GSDx11NonIndexedTex> nonIdxTex_;
    std::unique_ptr<GSDx11DepthTarget> depthTarget_;
```

- **落点 6**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`（顶部 `#include` 追加 `#include "gs_dx11_non_indexed_tex.h"` 与 `#include "gs_dx11_depth_target.h"`；替换 `FillCbFromBatch`、生命周期方法、`Submit`、`BindAndDrawBatch`、`BindAndDrawGroup`、`FlushPending`、`FlushBatcherV2Locked`）

```cpp
// 替换 FillCbFromBatch：修复 zbp 页->块单位（<<5）并联动 enableZ32Depth -> FLAG_SWIZZLE_Z32
void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlot, bool useIdxTex, bool enableEdgeCoverage,
                     bool enableTexMirrorLayout, bool enableSwizzleC16,
                     bool enableSwizzleZ32, bool enableZ32Depth) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    const bool swizzleZ32 = enableSwizzleZ32 || enableZ32Depth;

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    // zbuf.zbp 为页单位；AddrZ32Swizzle 按 256B 块单位解析（baseBlocks >> 5），关开关保持旧值零改动
    cb.zInfo[0] = swizzleZ32 ? (gs.zbuf.zbp << 5u) : gs.zbuf.zbp;
    cb.zInfo[1] = gs.zbuf.psm;
    cb.zInfo[2] = test.ztst;
    cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (enableEdgeCoverage ? 128u : 0u) |
                  (enableTexMirrorLayout ? (1u << 8u) : 0u) |
                  (enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (swizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = clutSlot;
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (useIdxTex ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(box.minX);
    cb.bbox[1] = static_cast<uint32_t>(box.minY);
    cb.bbox[2] = static_cast<uint32_t>(box.maxX);
    cb.bbox[3] = static_cast<uint32_t>(box.maxY);

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
}

// 新增辅助方法 1：解析非索引纹理 SRV（关开关走基线 vram_->TexSrv()；开开关走 R8G8B8A8_UNORM 槽位）
ID3D11ShaderResourceView *GSDx11Backend::ResolveNonIndexedTexSrvLocked(const GSPrimitiveBatch &batch,
                                                                       bool &outUsedDecodedSlot) noexcept
{
    outUsedDecodedSlot = false;
    const auto &st = batch.state;
    const auto &gs = st.context;
    if (!config_.enableTextureSampling || !st.prim.tme || IsIndexedTexPsmBackend(gs.tex0.psm))
    {
        return nullptr;
    }
    if (!config_.enableTexMirrorLayout)
    {
        return vram_ ? vram_->TexSrv() : nullptr;
    }
    if (!nonIdxTex_ || !nonIdxTex_->Ready())
    {
        return nullptr;
    }
    ID3D11ShaderResourceView *srv = nonIdxTex_->EnsureTexSrv(
        gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
    if (srv != nullptr) outUsedDecodedSlot = true;
    return srv;
}

// 新增辅助方法 2：DSV 深度槽回拷至 hostVram 边界（防止在途异步槽倒灌）
void GSDx11Backend::FlushDepthTargetToHostLocked() noexcept
{
    if (!depthTarget_ || !depthTarget_->HasDirtySlots()) return;
    GSDx11PageSet writtenZ{};
    if (depthTarget_->ReadbackAllDirtyToHostVram(writtenZ) && vram_ && !writtenZ.isEmpty())
    {
        vram_->DiscardInFlightPages(writtenZ);
        vram_->HostNewer().orWith(writtenZ);
    }
}

// 替换 ~GSDx11Backend / TryInitializeDevice / Reset / OnDeviceLost / PrepareEvalContext
GSDx11Backend::~GSDx11Backend()
{
    FlushPending();
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (depthTarget_) depthTarget_->Shutdown();
    if (nonIdxTex_) nonIdxTex_->Shutdown();
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->Shutdown();
}

bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept
{
    device_ = std::make_unique<GSDx11Device>();
    if (!device_->Initialize(config_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Device: %s", device_->LastError());
        return false;
    }
    vram_ = std::make_unique<GSDx11Vram>();
    if (!vram_->Initialize(vram, vramSize, *device_)) return false;
    vram_->SetSwizzleFlags(config_.enableSwizzleC16, config_.enableSwizzleZ32 || config_.enableZ32Depth);
    vram_->SetIncrementalMirror(config_.incrementalTextureMirror);
    if (config_.enableHwRt)
    {
        hwRtResolve_ = std::make_unique<GSDx11HwRtResolver>();
        if (!hwRtResolve_->Initialize(vram, vramSize, *device_, config_.resolveTrace))
            hwRtResolve_.reset();
    }
    shaders_ = std::make_unique<GSDx11Shaders>(*device_, config_);
    if (!shaders_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Shaders: %s", shaders_->LastError());
        return false;
    }
    if (config_.useBatcherV2 && shaders_->InitializeV2())
    {
        batcherV2_ = std::make_unique<GSDx11BatcherV2>();
        batcherV2Ready_ = batcherV2_->Initialize(*device_, config_);
        if (!batcherV2Ready_) batcherV2_.reset();
    }
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, static_cast<uint32_t>(sizeof(VsInputCpu)), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, static_cast<uint32_t>(sizeof(GsDrawCbCpu)), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }
    clutState_ = std::make_unique<GSDx11ClutState>();
    if (config_.enableClutSample) (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);

    // 仅 enableTexMirrorLayout=1 时创建非索引槽位；关时零创建
    nonIdxTex_.reset();
    if (config_.enableTexMirrorLayout)
    {
        nonIdxTex_ = std::make_unique<GSDx11NonIndexedTex>();
        (void)nonIdxTex_->Initialize(*device_, vram, vramSize);
    }

    // 仅 enableZ32Depth=1 且 HW_RT 开启时创建 DSV 深度槽；M1 UAV 路径直用 g_vram 精确整数 Z
    depthTarget_.reset();
    if (config_.enableZ32Depth && config_.enableHwRt)
    {
        depthTarget_ = std::make_unique<GSDx11DepthTarget>();
        (void)depthTarget_->Initialize(*device_, vram, vramSize);
    }
    return true;
}

void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    ++vramWriteEpoch_;
    if (batcherV2_) { batcherV2_->ClearPending(); batcherV2_->EndFrame(); }
    if (cpu_) cpu_->Reset();
    if (dxReady_ && !deviceLost_)
    {
        if (depthTarget_) depthTarget_->Reset();
        if (nonIdxTex_) nonIdxTex_->Reset();
        if (clutState_) clutState_->Reset();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
}

void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
{
    deviceLost_ = true;
    dxReady_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (depthTarget_) depthTarget_->Shutdown();
    if (nonIdxTex_) nonIdxTex_->Shutdown();
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->MarkLost(true, reason, 0);
}

void GSDx11Backend::PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept
{
    const auto &gs = batch.state.context;
    ctx.mode = config_.enableHwRt ? GSDx11PathMode::HwRtExperimental : GSDx11PathMode::UavM1;
    ctx.dxReady = dxReady_;
    ctx.deviceLost = deviceLost_;
    ctx.supportsDualSourceBlend = device_ ? device_->Caps().supportsDualSourceBlend : false;
    ctx.enableHwBlend = config_.hwBlendOpen;
    ctx.enableTextureSample = config_.enableTextureSampling;
    ctx.enableClutSample = config_.enableClutSample && (clutState_ && clutState_->Ready());
    ctx.enableCsm2Clut = config_.enableCsm2Clut;
    ctx.enableNonIndexedTexSlot = config_.enableTexMirrorLayout && (nonIdxTex_ && nonIdxTex_->Ready());
    ctx.enableZ32Depth = config_.enableZ32Depth;
    ctx.depthDsvReady = (depthTarget_ && depthTarget_->Ready() &&
                         depthTarget_->CanBindDsvForPsm(gs.zbuf.psm, /*allowLossyD32F=*/false));
    ctx.zReverseNormReady = false;

    const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
    ctx.hasZ = config_.enableZ32Depth
                   ? (ctxTest.zte != 0u && (gs.zbuf.psm == GS_PSM_Z32 || gs.zbuf.psm == GS_PSM_Z24))
                   : (gs.zbuf.zmask && ctxTest.ztst == 1u);
    ctx.fbp = gs.frame.fbp; ctx.fbw = gs.frame.fbw; ctx.psm = gs.frame.psm;
    ctx.zbp = gs.zbuf.zbp;  ctx.zpsm = gs.zbuf.psm;
    ctx.scX0 = gs.scissor.x0; ctx.scX1 = gs.scissor.x1;
    ctx.scY0 = gs.scissor.y0; ctx.scY1 = gs.scissor.y1;
    ctx.batchColorPages = batchColorPages_;
    ctx.batchZPages = batchZPages_;
    if (vram_) { ctx.gpuColorPages = vram_->GpuColorPages(); ctx.gpuZPages = vram_->GpuZPages(); }
}

// 替换 BindAndDrawBatch（完整函数体）
bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
{
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);

    if (!config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        // 仅基线模式（enableTexMirrorLayout=0）需要拷贝 texBuf_ 镜像给 t1
        if (!config_.enableTexMirrorLayout && config_.enableTextureSampling && st.prim.tme && !isIndexed)
        {
            vram_->CopyTextureMirror();
        }
    }
    vram_->UnbindUav();

    const bool useFullBboxQuad = config_.enableEdgeCoverage;
    const uint32_t drawVertCount = useFullBboxQuad ? 4u : 3u;

    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    ID3D11ShaderResourceView *nonIdxSrv = nullptr;
    bool usedDecodedNonIdx = false;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }
    else if (config_.enableTextureSampling && st.prim.tme)
    {
        nonIdxSrv = ResolveNonIndexedTexSrvLocked(b, usedDecodedNonIdx);
        if (config_.enableTexMirrorLayout && nonIdxSrv == nullptr) return false;
    }

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(drawVertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    GsDrawCbCpu cb{};
    FillCbFromBatch(cb, b, item.bbox, item.clutSlot, isIndexed, useFullBboxQuad,
                    usedDecodedNonIdx, config_.enableSwizzleC16,
                    config_.enableSwizzleZ32, config_.enableZ32Depth);
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);
    if (useFullBboxQuad) verts[3] = verts[2];

    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(useFullBboxQuad
                                    ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                                    : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(VsInputCpu);
    const UINT offset = vSlice.offset;
    ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);

    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);
    ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
    ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    // 互斥绑定：索引路径 t0(CLUT)+t2(R8)，非索引路径 t1(RGBA8 SRV)
    ID3D11ShaderResourceView *srvs[4] = {
        isIndexed ? clutSrv : nullptr,
        isIndexed ? nullptr : nonIdxSrv,
        isIndexed ? idxSrv : nullptr,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11DepthStencilView *dsv = nullptr;
    if (config_.enableHwRt && config_.enableZ32Depth && depthTarget_ &&
        depthTarget_->CanBindDsvForPsm(gs.zbuf.psm, /*allowLossyD32F=*/false))
    {
        GSDx11DepthSlotView dsvView{};
        const uint32_t rtW = std::max<uint32_t>(gs.frame.fbw * 64u, static_cast<uint32_t>(gs.scissor.x1) + 1u);
        const uint32_t rtH = static_cast<uint32_t>(gs.scissor.y1) + 1u;
        if (depthTarget_->AcquireSlot(gs.zbuf.zbp, gs.frame.fbw, gs.zbuf.psm, rtW, rtH, dsvView))
        {
            dsv = dsvView.dsv;
            if (!gs.zbuf.zmask)
            {
                const GSDx11PageSet zPages = EstimateTargetPagesFast(gs.zbuf.zbp << 5u, gs.frame.fbw, gs.zbuf.psm, item.bbox);
                depthTarget_->MarkSlotDirty(gs.zbuf.zbp, gs.frame.fbw, gs.zbuf.psm, zPages);
            }
        }
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(drawVertCount, 0u);

    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}

// 替换 BindAndDrawGroup（完整函数体）
bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept
{
    if (count == 0u) return true;
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    const PendingBatch &first = items[start];
    const auto &gSt = first.batch.state;
    const auto &gGs = gSt.context;
    const bool gIsIndexed = gSt.prim.tme && IsIndexedTexPsmBackend(gGs.tex0.psm);

    ID3D11ShaderResourceView *gClutSrv = nullptr;
    ID3D11ShaderResourceView *gIdxSrv = nullptr;
    ID3D11ShaderResourceView *gNonIdxSrv = nullptr;
    bool gUsedDecodedNonIdx = false;
    if (gIsIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        gClutSrv = clutState_->ClutSrv();
        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
    }
    else if (config_.enableTextureSampling && gSt.prim.tme)
    {
        gNonIdxSrv = ResolveNonIndexedTexSrvLocked(first.batch, gUsedDecodedNonIdx);
        if (config_.enableTexMirrorLayout && gNonIdxSrv == nullptr) return false;
    }

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    // 互斥绑定：索引路径 t0+t2，非索引路径 t1
    ID3D11ShaderResourceView *srvs[4] = {
        gIsIndexed ? gClutSrv : nullptr,
        gIsIndexed ? nullptr : gNonIdxSrv,
        gIsIndexed ? gIdxSrv : nullptr,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
    {
        const float bf[4] = {first.blend.blendFactor, first.blend.blendFactor,
                             first.blend.blendFactor, first.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(gGs.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gGs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11DepthStencilView *dsv = nullptr;
    if (config_.enableHwRt && config_.enableZ32Depth && depthTarget_ &&
        depthTarget_->CanBindDsvForPsm(gGs.zbuf.psm, /*allowLossyD32F=*/false))
    {
        GSDx11DepthSlotView dsvView{};
        const uint32_t rtW = std::max<uint32_t>(gGs.frame.fbw * 64u, static_cast<uint32_t>(gGs.scissor.x1) + 1u);
        const uint32_t rtH = static_cast<uint32_t>(gGs.scissor.y1) + 1u;
        if (depthTarget_->AcquireSlot(gGs.zbuf.zbp, gGs.frame.fbw, gGs.zbuf.psm, rtW, rtH, dsvView))
        {
            dsv = dsvView.dsv;
            if (!gGs.zbuf.zmask)
            {
                GSDx11PageSet groupZPages{};
                for (size_t i = 0u; i < count; ++i)
                    groupZPages.orWith(EstimateTargetPagesFast(gGs.zbuf.zbp << 5u, gGs.frame.fbw, gGs.zbuf.psm, items[start + i].bbox));
                depthTarget_->MarkSlotDirty(gGs.zbuf.zbp, gGs.frame.fbw, gGs.zbuf.psm, groupZPages);
            }
        }
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    bool ok = true;
    const UINT stride = sizeof(VsInputCpu);
    if (config_.enableEdgeCoverage)
    {
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        for (size_t i = 0u; i < count; ++i)
        {
            const PendingBatch &cur = items[start + i];
            GSDx11RingSlice vSlice{}, cSlice{};
            if (!vertexRing_->Alloc(4u, vSlice)) { ok = false; break; }
            if (!constRing_->Alloc(1u, cSlice))
            {
                vertexRing_->UnmapSlice(vSlice);
                ok = false;
                break;
            }
            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, cur.batch, cur.bbox, cur.clutSlot, gIsIndexed, true,
                            gUsedDecodedNonIdx, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32, config_.enableZ32Depth);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            FillVertsFromBatch(verts, cur.batch);
            verts[3] = verts[2];

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(4u, 0u);
        }
    }
    else
    {
        const uint32_t vertCount = 3u * static_cast<uint32_t>(count);
        GSDx11RingSlice vSlice{}, cSlice{};
        if (!vertexRing_->Alloc(vertCount, vSlice))
        {
            ok = false;
        }
        else if (!constRing_->Alloc(1u, cSlice))
        {
            vertexRing_->UnmapSlice(vSlice);
            ok = false;
        }
        else
        {
            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, first.batch, first.bbox, first.clutSlot, gIsIndexed, false,
                            gUsedDecodedNonIdx, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32, config_.enableZ32Depth);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            for (size_t i = 0u; i < count; ++i)
                FillVertsFromBatch(verts + 3u * i, items[start + i].batch);

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(vertCount, 0u);
        }
    }

    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return ok;
}

// 替换 FlushPending（完整函数体：enableTexMirrorLayout=1 跳过冗余 4MiB 镜像拷贝 + GPU 写后精准失效页）
void GSDx11Backend::FlushPending() noexcept
{
    if (IsBatcherV2Active())
    {
        if (!batcherV2_->Empty()) (void)FlushBatcherV2Locked();
        return;
    }
    if (pending_.empty()) return;
    if (!dxReady_ || deviceLost_)
    {
        for (const auto &item : pending_)
            if (cpu_) cpu_->Submit(item.batch);
        pending_.clear();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        return;
    }

    // 仅基线模式（enableTexMirrorLayout=0）下非索引纹理才采样 vram_->TexSrv()
    bool anyBaselineDirectTextured = false;
    if (!config_.enableTexMirrorLayout && config_.enableTextureSampling)
    {
        for (const auto &item : pending_)
        {
            const auto &st = item.batch.state;
            if (st.prim.tme && !IsIndexedTexPsmBackend(st.context.tex0.psm))
            {
                anyBaselineDirectTextured = true;
                break;
            }
        }
    }

    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        if (vram_)
        {
            vram_->PushGpu();
            if (!config_.enableTexMirrorLayout &&
                (!config_.incrementalTextureMirror || anyBaselineDirectTextured))
            {
                vram_->CopyTextureMirror();
            }
        }
    }

    bool drewOk = true;
    if (config_.sameStateBatching)
    {
        size_t i = 0u;
        while (i < pending_.size())
        {
            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch, pending_[i].clutSlot, pending_[i].clutEpoch);
            size_t e = i + 1u;
            while (e < pending_.size())
            {
                if (MakeDrawStateSig(pending_[e].batch, pending_[e].clutSlot, pending_[e].clutEpoch) != key) break;
                if (!config_.enableHwRt)
                {
                    bool conflict = false;
                    for (size_t j = i; j < e; ++j)
                    {
                        if (bboxIntersects(pending_[j].bbox, pending_[e].bbox)) { conflict = true; break; }
                    }
                    if (conflict) break;
                }
                ++e;
            }
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                OnDeviceLost("BindAndDrawGroup failed");
                for (size_t j = i; j < pending_.size(); ++j)
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                drewOk = false;
                break;
            }
            i = e;
        }
    }
    else
    {
        for (size_t i = 0u; i < pending_.size(); ++i)
        {
            if (!BindAndDrawBatch(pending_[i]))
            {
                OnDeviceLost("BindAndDrawBatch failed");
                for (size_t j = i; j < pending_.size(); ++j)
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                drewOk = false;
                break;
            }
        }
    }

    if (drewOk && !deviceLost_ && vram_)
    {
        vram_->NoteGpuWrites(batchColorPages_, batchZPages_);
        if (nonIdxTex_)
        {
            // 按 GPU 实际写入页集精准失效存在地址别名的非索引纹理槽
            GSDx11PageSet written = batchColorPages_;
            written.orWith(batchZPages_);
            nonIdxTex_->InvalidatePages(written);
        }
        gpuWroteSinceSync_ = true;
    }
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}

// 替换 FlushBatcherV2Locked（完整函数体：t1 非索引互斥 + 跳过冗余镜像拷贝 + DSV 绑定）
bool GSDx11Backend::FlushBatcherV2Locked() noexcept
{
    if (!batcherV2_ || batcherV2_->Empty()) return true;

    auto replayAllToCpu = [&]() {
        for (const auto &src : batcherV2_->PendingSources())
            if (cpu_) cpu_->Submit(src);
        batcherV2_->ClearPending();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
        if (nonIdxTex_) nonIdxTex_->InvalidateAll();
        if (depthTarget_) depthTarget_->InvalidateAll();
    };

    if (!dxReady_ || deviceLost_ || !device_ || !device_->Ready() || !shaders_ ||
        !shaders_->ReadyV2() || !vram_ || !vram_->Ready())
    {
        replayAllToCpu();
        return false;
    }

    const GSPrimitiveBatch &rep = batcherV2_->PendingSources().front();
    const auto &st = rep.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);

    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        if (!config_.enableTexMirrorLayout) vram_->CopyTextureMirror();
    }
    vram_->UnbindUav();

    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    ID3D11ShaderResourceView *nonIdxSrv = nullptr;
    bool usedDecodedNonIdx = false;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) { replayAllToCpu(); return false; }
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight,
                                                 static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) { replayAllToCpu(); return false; }
    }
    else if (config_.enableTextureSampling && st.prim.tme)
    {
        nonIdxSrv = ResolveNonIndexedTexSrvLocked(rep, usedDecodedNonIdx);
        if (config_.enableTexMirrorLayout && nonIdxSrv == nullptr) { replayAllToCpu(); return false; }
    }

    GSDx11BatchV2Submission sub{};
    if (!batcherV2_->BuildAndUpload(*device_, config_, isIndexed, sub))
    {
        OnDeviceLost("FlushBatcherV2Locked upload failed");
        replayAllToCpu();
        return false;
    }

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) { replayAllToCpu(); return false; }
    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ID3D11Buffer *cbs[2] = {sub.batchCb, sub.texCb};
    ctx->VSSetConstantBuffers(0u, 2u, cbs);
    ctx->PSSetConstantBuffers(0u, 2u, cbs);

    // 互斥绑定：索引路径 t0+t2，非索引路径 t1，实例缓冲 t3
    ID3D11ShaderResourceView *srvs[4] = {
        isIndexed ? clutSrv : nullptr,
        isIndexed ? nullptr : nonIdxSrv,
        isIndexed ? idxSrv : nullptr,
        sub.instSrv,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);
    if (sub.uavInstanced) ctx->VSSetShaderResources(3u, 1u, &sub.instSrv);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(sub.blend); bs != nullptr)
    {
        const float bf[4] = {sub.blend.blendFactor, sub.blend.blendFactor,
                             sub.blend.blendFactor, sub.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
        ctx->OMSetDepthStencilState(ds, 0u);

    ID3D11DepthStencilView *dsv = nullptr;
    if (config_.enableHwRt && config_.enableZ32Depth && depthTarget_ &&
        depthTarget_->CanBindDsvForPsm(gs.zbuf.psm, /*allowLossyD32F=*/false))
    {
        GSDx11DepthSlotView dsvView{};
        const uint32_t rtW = std::max<uint32_t>(gs.frame.fbw * 64u, static_cast<uint32_t>(gs.scissor.x1) + 1u);
        const uint32_t rtH = static_cast<uint32_t>(gs.scissor.y1) + 1u;
        if (depthTarget_->AcquireSlot(gs.zbuf.zbp, gs.frame.fbw, gs.zbuf.psm, rtW, rtH, dsvView))
        {
            dsv = dsvView.dsv;
            if (!gs.zbuf.zmask) depthTarget_->MarkSlotDirty(gs.zbuf.zbp, gs.frame.fbw, gs.zbuf.psm, batchZPages_);
        }
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    if (sub.uavInstanced && shaders_->VsV2Inst() != nullptr && shaders_->PsV2Inst() != nullptr)
    {
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetIndexBuffer(sub.ib, DXGI_FORMAT_R16_UINT, 0u);
        ctx->VSSetShader(shaders_->VsV2Inst(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2Inst(), nullptr, 0u);
        ctx->DrawIndexedInstanced(6u, sub.primCount, 0u, 0, 0u);
    }
    else if (sub.indexedSprite && sub.ib != nullptr)
    {
        const UINT stride = static_cast<UINT>(sizeof(GSDx11BatchVertexV2)), offset = 0u;
        ctx->IASetInputLayout(shaders_->LayoutV2());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0u, 1u, &sub.vb, &stride, &offset);
        ctx->IASetIndexBuffer(sub.ib, DXGI_FORMAT_R16_UINT, 0u);
        ctx->VSSetShader(shaders_->VsV2(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2(), nullptr, 0u);
        ctx->DrawIndexed(sub.primCount * 6u, 0u, static_cast<INT>(sub.startVertex));
    }
    else
    {
        const UINT stride = static_cast<UINT>(sizeof(GSDx11BatchVertexV2)), offset = 0u;
        ctx->IASetInputLayout(shaders_->LayoutV2());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0u, 1u, &sub.vb, &stride, &offset);
        ctx->VSSetShader(shaders_->VsV2(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2(), nullptr, 0u);
        ctx->Draw(sub.vertexCount, sub.startVertex);
    }

    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    ctx->VSSetShaderResources(3u, 1u, nullSrvs);

    vram_->NoteGpuWrites(batchColorPages_, batchZPages_);
    if (nonIdxTex_)
    {
        GSDx11PageSet written = batchColorPages_;
        written.orWith(batchZPages_);
        nonIdxTex_->InvalidatePages(written);
    }
    gpuWroteSinceSync_ = true;
    batcherV2_->ClearPending();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
    return true;
}
```

- **落点 7**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` — `Submit()` 两处插入与失效/回拷同步点：
  1. `Submit()` 内 `if (st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm))` 块后插入非索引纹理预检与 RTT 别名页排干（`ComputeCoveredPages` 与 `batchColorPages_/batchZPages_/vram_->GpuColorPages()/GpuZPages()/InFlightPages()` 相交时先 `FlushPending()` + `FlushDepthTargetToHostLocked()` + `vram_->PullGpuMasked(texPages)` + `nonIdxTex_->InvalidatePages(texPages)`，失败回退 CPU 且不触发 `OnDeviceLost`）。
  2. `Submit()` 尾部替换 `batchZPages_` 标记：`if (config_.enableZ32Depth) { if (!batch.state.context.zbuf.zmask) batchZPages_.orWith(estimateZPages(box)); } else { if (batch.state.context.zbuf.zmask) batchZPages_.orWith(estimateZPages(box)); }`。
  3. 全部 Host 写/失效点（`Submit` 回退、`BeginTransfer(0/2)`、`UploadImage`、`TextureFlush`、`ClearFramebuffer`、`WriteVram`）在 `clutState_->InvalidateVramCache();` 后追加：`if (nonIdxTex_) nonIdxTex_->InvalidateAll(); if (depthTarget_) depthTarget_->InvalidateAll();`。
  4. 全部 GPU→Host 回拷点（`Sync`、`Present`、`ReadVram`、`SnapshotVram`、`ConsumeLocalToHostBytes`、`BeginTransfer(1/2)`、`ClearFramebuffer`、`WriteVram`）在 `vram_->PullGpu*()` 前调用 `FlushDepthTargetToHostLocked();`。

---

### 4. 离屏 Compare 验收用例补丁

- **落点**：`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp`（新增非索引四格式与 Z32/Z24 深度用例，并在 `main()` 中调用）
```cpp
// 非索引纹理对照：PS2X_DX11_TEX_MIRROR_LAYOUT=1 验收 CT32/CT24/CT16/CT16S 均 colorDiff=0/65536；
// =0 时与基线 diff 口径一致（槽位不创建/不上传/不绑定）。
static bool RunNonIndexedTexCompareCases(const GSDx11Config &baseCfg)
{
    struct TexCase { const char *name; uint8_t psm; uint8_t ta0; uint8_t ta1; bool aem; };
    const TexCase cases[] = {
        {"B_Textured_CT32",   GS_PSM_CT32,  0x80u, 0x80u, false},
        {"B2_Textured_CT24",  GS_PSM_CT24,  0x64u, 0x80u, true},
        {"B3_Textured_CT16",  GS_PSM_CT16,  0x20u, 0x7Fu, true},
        {"B4_Textured_CT16S", GS_PSM_CT16S, 0x30u, 0x80u, false},
    };
    bool allPass = true;
    for (const auto &tc : cases)
    {
        std::vector<uint8_t> vramCpu(4u * 1024u * 1024u, 0u), vramDx(4u * 1024u * 1024u, 0u);
        constexpr uint32_t kTbp0 = 256u, kTbw = 1u;
        for (uint32_t y = 0u; y < 16u; ++y)
        {
            for (uint32_t x = 0u; x < 16u; ++x)
            {
                const uint32_t r = (x * 16u) & 0xF8u, g = (y * 16u) & 0xF8u;
                const uint32_t b = ((x ^ y) * 16u) & 0xF8u, a = ((x + y) & 1u) ? 0x80u : 0x00u;
                const uint32_t rgba32 = r | (g << 8u) | (b << 16u) | (a << 24u);
                const uint16_t rgba16 = static_cast<uint16_t>(
                    ((r >> 3u) & 0x1Fu) | (((g >> 3u) & 0x1Fu) << 5u) |
                    (((b >> 3u) & 0x1Fu) << 10u) | ((a >= 0x80u ? 1u : 0u) << 15u));
                if (tc.psm == GS_PSM_CT32)
                { GSMem::WriteCT32(vramCpu.data(), kTbp0, kTbw, x, y, rgba32); GSMem::WriteCT32(vramDx.data(), kTbp0, kTbw, x, y, rgba32); }
                else if (tc.psm == GS_PSM_CT24)
                { GSMem::WriteCT24(vramCpu.data(), kTbp0, kTbw, x, y, rgba32 & 0x00FFFFFFu); GSMem::WriteCT24(vramDx.data(), kTbp0, kTbw, x, y, rgba32 & 0x00FFFFFFu); }
                else if (tc.psm == GS_PSM_CT16)
                { GSMem::WriteCT16(vramCpu.data(), kTbp0, kTbw, x, y, rgba16); GSMem::WriteCT16(vramDx.data(), kTbp0, kTbw, x, y, rgba16); }
                else
                { GSMem::WriteCT16S(vramCpu.data(), kTbp0, kTbw, x, y, rgba16); GSMem::WriteCT16S(vramDx.data(), kTbp0, kTbw, x, y, rgba16); }
            }
        }

        GSCpuBackend cpu; GSDx11Backend dx(baseCfg);
        cpu.Initialize(vramCpu.data(), static_cast<uint32_t>(vramCpu.size()));
        dx.Initialize(vramDx.data(), static_cast<uint32_t>(vramDx.size()));

        GSPrimitiveBatch batch{};
        batch.state.prim.type = 3u; batch.state.prim.tme = true; batch.state.prim.fst = true;
        batch.state.textureWidth = 16u; batch.state.textureHeight = 16u;
        batch.state.texa = {tc.ta0, tc.ta1, tc.aem};
        batch.state.context.frame = {0u, 4u, GS_PSM_CT32, 0u};
        batch.state.context.zbuf = {128u, GS_PSM_Z32, true};
        batch.state.context.scissor = {0u, 255u, 0u, 255u};
        batch.state.context.test = (1ull << 16u) | (1ull << 17u); // ZTE=1, ZTST=ALWAYS(1)
        batch.state.context.tex0.tbp0 = kTbp0; batch.state.context.tex0.tbw = kTbw;
        batch.state.context.tex0.psm = tc.psm; batch.state.context.tex0.tw = 4u; batch.state.context.tex0.th = 4u;
        batch.state.context.tex0.tcc = 1u; batch.state.context.tex0.tfx = 1u; // DECAL
        batch.vertices[0] = {40.0f,  40.0f,  1.0, 255, 255, 255, 128, 0.0f, 0.0f, 1.0f,   0u,   0u, 0};
        batch.vertices[1] = {120.0f, 40.0f,  1.0, 255, 255, 255, 128, 1.0f, 0.0f, 1.0f, 240u,   0u, 0};
        batch.vertices[2] = {80.0f,  120.0f, 1.0, 255, 255, 255, 128, 0.5f, 1.0f, 1.0f, 120u, 240u, 0};

        cpu.Submit(batch); cpu.Sync(GSSyncReason::Finish);
        dx.Submit(batch);  dx.Sync(GSSyncReason::Finish);

        uint32_t colorDiff = 0u;
        for (uint32_t y = 0u; y < 256u; ++y)
            for (uint32_t x = 0u; x < 256u; ++x)
                if (cpu.ReadVram(GS_PSM_CT32, 0u, 4u, x, y) != dx.ReadVram(GS_PSM_CT32, 0u, 4u, x, y))
                    ++colorDiff;

        const bool pass = (colorDiff == 0u);
        std::fprintf(stderr, "[compare] %s: texMirror=%d colorDiff=%u/65536 -> %s\n",
                     tc.name, baseCfg.enableTexMirrorLayout ? 1 : 0, colorDiff, pass ? "PASS" : "FAIL");
        if (!pass) allPass = false;
    }
    return allPass;
}

// I_Z32 / Z24 深度对照：覆盖 Z 写、Z 测通过、Z 测拒绝、zmask 关写、Z24 回拷一致性
static bool RunZ32DepthCompareCases(const GSDx11Config &baseCfg)
{
    struct ZCase { const char *name; uint8_t zpsm; uint32_t zInit; uint32_t zDraw; uint8_t ztst; bool zmask; };
    const ZCase cases[] = {
        {"I_Z32_WriteAlways",  GS_PSM_Z32, 0x00001000u, 0x12345678u, 1u, false},
        {"I_Z32_TestPassGE",   GS_PSM_Z32, 0x00100000u, 0x00200000u, 2u, false},
        {"I_Z32_TestRejectGT", GS_PSM_Z32, 0x00300000u, 0x00200000u, 3u, false},
        {"I_Z32_ZmaskNoWrite", GS_PSM_Z32, 0x00050000u, 0x00990000u, 2u, true},
        {"I_Z24_WriteAndPass", GS_PSM_Z24, 0x00010000u, 0x00ABCDEFu, 2u, false},
    };
    bool allPass = true;
    for (const auto &zc : cases)
    {
        std::vector<uint8_t> vramCpu(4u * 1024u * 1024u, 0u), vramDx(4u * 1024u * 1024u, 0u);
        constexpr uint32_t kZbpPage = 64u, kZbpBlock = kZbpPage << 5u;
        for (uint32_t y = 0u; y < 256u; ++y)
        {
            for (uint32_t x = 0u; x < 256u; ++x)
            {
                if (zc.zpsm == GS_PSM_Z32)
                { GSMem::WriteZ32(vramCpu.data(), kZbpBlock, 4u, x, y, zc.zInit); GSMem::WriteZ32(vramDx.data(), kZbpBlock, 4u, x, y, zc.zInit); }
                else
                { GSMem::WriteZ24(vramCpu.data(), kZbpBlock, 4u, x, y, zc.zInit); GSMem::WriteZ24(vramDx.data(), kZbpBlock, 4u, x, y, zc.zInit); }
            }
        }

        GSCpuBackend cpu; GSDx11Backend dx(baseCfg);
        cpu.Initialize(vramCpu.data(), static_cast<uint32_t>(vramCpu.size()));
        dx.Initialize(vramDx.data(), static_cast<uint32_t>(vramDx.size()));

        GSPrimitiveBatch batch{};
        batch.state.prim.type = 3u;
        batch.state.context.frame = {0u, 4u, GS_PSM_CT32, 0u};
        batch.state.context.zbuf = {kZbpPage, zc.zpsm, zc.zmask};
        batch.state.context.scissor = {0u, 255u, 0u, 255u};
        batch.state.context.test = (1ull << 16u) | (static_cast<uint64_t>(zc.ztst) << 17u);
        batch.vertices[0] = {60.0f,  60.0f,  static_cast<double>(zc.zDraw), 200, 80, 40, 255, 0, 0, 1, 0, 0, 0};
        batch.vertices[1] = {140.0f, 60.0f,  static_cast<double>(zc.zDraw), 200, 80, 40, 255, 0, 0, 1, 0, 0, 0};
        batch.vertices[2] = {100.0f, 140.0f, static_cast<double>(zc.zDraw), 200, 80, 40, 255, 0, 0, 1, 0, 0, 0};

        cpu.Submit(batch); cpu.Sync(GSSyncReason::Finish);
        dx.Submit(batch);  dx.Sync(GSSyncReason::Finish);

        uint32_t colorDiff = 0u, zDiff = 0u;
        for (uint32_t y = 0u; y < 256u; ++y)
        {
            for (uint32_t x = 0u; x < 256u; ++x)
            {
                if (cpu.ReadVram(GS_PSM_CT32, 0u, 4u, x, y) != dx.ReadVram(GS_PSM_CT32, 0u, 4u, x, y)) ++colorDiff;
                if (cpu.ReadVram(zc.zpsm, kZbpBlock, 4u, x, y) != dx.ReadVram(zc.zpsm, kZbpBlock, 4u, x, y)) ++zDiff;
            }
        }
        // 同步校验 SnapshotVram 整盘深度回拷一致性
        std::vector<uint8_t> snapCpu, snapDx;
        cpu.SnapshotVram(snapCpu); dx.SnapshotVram(snapDx);
        const bool snapMatch = (snapCpu.size() == snapDx.size() && std::memcmp(snapCpu.data(), snapDx.data(), snapCpu.size()) == 0);

        const bool pass = (colorDiff == 0u && zDiff == 0u && snapMatch);
        std::fprintf(stderr, "[compare] %s: z32Depth=%d colorDiff=%u/65536 zDiff=%u/65536 snap=%d -> %s\n",
                     zc.name, baseCfg.enableZ32Depth ? 1 : 0, colorDiff, zDiff, snapMatch ? 1 : 0, pass ? "PASS" : "FAIL");
        if (!pass) allPass = false;
    }
    return allPass;
}
```

---

### 5. 完整开关 / 环境变量清单

| 环境变量名 | `GSDx11Config` 字段 | 默认值 | 读取落点 | 关 / 能力不足回退动作 |
| :--- | :--- | :--- | :--- | :--- |
| `PS2X_DX11_TEX_MIRROR_LAYOUT` | `enableTexMirrorLayout` | `false` (`0`) | `gs_dx11_config.cpp` `LoadGSDx11ConfigFromEnv` | 关时：`nonIdxTex_` 不创建、不解码、不上传、`t1` 沿用 `vram_->TexSrv()` 与基线逐项一致；开但格式/创建失败时：`nonIdxTex_` 粘性回退，本图元回退 CPU，不触发整卡 `OnDeviceLost` |
| `PS2X_DX11_Z32_DEPTH` | `enableZ32Depth` | `false` (`0`) | `gs_dx11_config.cpp` `LoadGSDx11ConfigFromEnv` | 关时：`hwEvaluate` 维持 `if (!zmask \|\| ztst!=1) reject`，`zbp` 与 `batchZPages_` 保持旧口径零改动；开但 DSV 格式不支持 / ZTE=0 / DATE=1 / HW_RT 下 Z32 或 GEQUAL/GREATER 时回退 CPU，不触发整卡 `OnDeviceLost` |
| `PS2X_DX11_SWIZZLE_C16` | `enableSwizzleC16` | `false` (`0`) | `gs_dx11_config.cpp` `LoadGSDx11ConfigFromEnv` | 关时：CT16/CT16S 走旧 `AddrLinearBytes` 占位口径 |
| `PS2X_DX11_SWIZZLE_Z32` | `enableSwizzleZ32` | `false` (`0`) | `gs_dx11_config.cpp` `LoadGSDx11ConfigFromEnv` | 关且 `enableZ32Depth=0` 时：Z32/Z24 走旧线性占位口径；`enableZ32Depth=1` 时自动联动开启以保证 Z 写回地址一致 |
WebChannel 会话已建立并关闭 (SID=aL84ud...QAPA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_540d0cbbe02e8b2e requestId=r_b2214cc250276191 responseId=rc_8ec3c39fb3ffc99c
生成遥测: 出 19.3K tok · 解码 163.0 t/s (峰值 205) · 端到端 136.3 t/s · 首字 17.6s · 总 141.7s

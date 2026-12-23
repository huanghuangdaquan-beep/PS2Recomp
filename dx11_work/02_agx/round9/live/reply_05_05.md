生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 实现非索引纹理采样与深度写路径
[Agent 状态] 创建非索引纹理LRU解码槽位
[Agent 状态] 适配I_Z32与Z24深度写
[Agent 状态] 构建离屏比对与哈希夹具
[思考] 撰写您的C++与HLSL工程设计代码
模型输出:
### 结论：失败点定位与裁决

1. **非索引纹理 `B_Textured_CT32` 失败点（R6-D2）**
   - `gs_uav_common.hlsl` 将 `t1` 声明为 `Texture2D g_texTex`，`gs_uav_ps.hlsl` 在 `FLAG_TEX_MIRROR_LAYOUT` 开启时对 `t1` 执行 `g_texTex.Load(int3(tc, 0))`。
   - 但 `gs_dx11_backend.cpp` 的 `BindAndDrawBatch` / `BindAndDrawGroup` 仍把 `vram_->TexSrv()`（`D3D11_SRV_DIMENSION_BUFFER`，即 `StructuredBuffer<uint>` 且内部是 PS2 swizzle 布局）绑到 `t1`，导致资源维度失配且未解 swizzle。
   - **裁决**：新增独立自包含类 `GSDx11NonIndexedTexCache`（不复用 `GSDx11ClutState`，不引入 `GSDx11PageSet` / `gs_dx11_pages.h`），以 `vramWriteEpoch` 驱动失效；经 `GSMem::ReadCT32/CT24/CT16/CT16S` 解 swizzle 为行优先 `DXGI_FORMAT_R8G8B8A8_UNORM`，16 槽 LRU；键仅含 `(tbp0, tbw, psm, width, height, vramEpoch)`（不含 `ta0/ta1/aem/clutEpoch`）；大槽复用走 `UpdateSubresource` 子矩形上传；失败仅粘性关闭本模块回退 CPU，不触发整卡 `OnDeviceLost`。

2. **I_Z32 / Z24 深度写失败点与缺口（②）**
   - `gs_dx11_eval.cpp` 的 `hwEvaluate` 尚未接入 `enableZ32Depth`，`!gs.zbuf.zmask` 一律被拒。
   - `gs_dx11_backend.cpp` 存在三处深度接线缺陷：
     1. `batchZPages_` 原逻辑在 `zbuf.zmask == true`（禁写）时标脏，`!zmask`（真写深度）时漏标脏；
     2. `cb.zInfo[0]` 直接传了页单位 `gs.zbuf.zbp`，但 `AddrZ32Swizzle` 按块单位（`page << 5`）解释，`zbp != 0` 时写入错页（`fbInfo[0]` 同理）；
     3. `enableZ32Depth=1` 时需自动打开 `FLAG_SWIZZLE_Z32` 与 `vram_->SetSwizzleFlags(..., true)`，否则写回线性地址与 CPU swizzle 失配。
   - `gs_uav_ps.hlsl` 中 `uint(max(0.0f, (zd.x + zd.y) + 0.5f))` 先在 float32 相加再转 `uint`，会截断 `Z32 > 2^24` 的低位尾数；改用 `DsToUint32(zd)` 分段转 32 位无符号整数即可实现 M1 UAV 路径 Z32 逐位精确。
   - **裁决**：新增独立自包含类 `GSDx11DepthTarget`（不引入 `GSDx11PageSet` / `gs_dx11_pages.h`），完成 `R24G8_TYPELESS` / `R32_TYPELESS` 能力探测、DSV+SRV 复用与 LRU 槽管理；Z24↔D24 1:1 精确映射；Z32 在 `D32_FLOAT` 超 24 位尾数有损，故 **M1 UAV 路径用精确 32 位整数 Z，DSV 路径默认仅承接 Z24**；反深度归一化未完成前仅放行 `ztst == 1 (ALWAYS)`，`zte==0` / `date==1`（不论 `datm`）一律回退 CPU；`enableZ32Depth=0`（默认）时与基线逐项一致。

3. **配置与开关口径**
   - 复用 HEAD 已落地的 `GSDx11Config::enableTexMirrorLayout`（`PS2X_DX11_TEX_MIRROR_LAYOUT`，默认 `0`）与 `GSDx11Config::enableZ32Depth`（`PS2X_DX11_Z32_DEPTH`，默认 `0`），不新增破坏默认行为的开关。

---

### ① 非索引纹理解码槽位（完整文件）

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h
// R6-D2：非索引纹理（CT32/CT24/CT16/CT16S）最小自包含解码缓存（Texture2D + SRV，绑定 t1）。
// 不复用 CLUT 槽，不依赖 GSDx11PageSet / gs_dx11_pages.h，仅用 vramWriteEpoch 与 InvalidateVramCache 同步失效。
// 资源或格式探测失败仅粘性关闭本模块并回退基线/CPU，绝不触发整卡 OnDeviceLost。
#pragma once

#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <vector>
#include <wrl/client.h>

class GSDx11Device;

struct GSDx11NonIndexedTexStats
{
    uint64_t hits = 0ull;
    uint64_t misses = 0ull;
    uint64_t allocs = 0ull;
    uint64_t subrectReuses = 0ull;
    uint64_t evictions = 0ull;
    uint64_t invalidations = 0ull;
};

class GSDx11NonIndexedTexCache
{
public:
    static constexpr uint32_t kCapacity = 16u;
    static constexpr uint16_t kMaxTexDim = 1024u;

    GSDx11NonIndexedTexCache() noexcept = default;
    ~GSDx11NonIndexedTexCache() { Shutdown(); }

    GSDx11NonIndexedTexCache(const GSDx11NonIndexedTexCache &) = delete;
    GSDx11NonIndexedTexCache &operator=(const GSDx11NonIndexedTexCache &) = delete;

    // 探测 R8G8B8A8_UNORM 的 2D Texture Load/Sample 能力；失败仅粘性关闭本模块。
    bool Initialize(GSDx11Device &device, const uint8_t *hostVram, uint32_t vramSize) noexcept;
    void Shutdown() noexcept;
    void Reset() noexcept;

    // VRAM 发生写入或 TextureFlush 时调用：仅标记槽位逻辑失效，保留已分配 Texture2D 以便后续子矩形复用。
    void InvalidateVramCache() noexcept;

    bool Ready() const noexcept { return ready_ && !stickyFallback_; }
    bool StickyFallback() const noexcept { return stickyFallback_; }
    const char *LastError() const noexcept { return lastError_; }
    const GSDx11NonIndexedTexStats &Stats() const noexcept { return stats_; }

    static bool IsSupportedPsm(uint8_t psm) noexcept
    {
        return psm == GS_PSM_CT32 || psm == GS_PSM_CT24 ||
               psm == GS_PSM_CT16 || psm == GS_PSM_CT16S;
    }

    // 获取或构建 (tbp0, tbw, psm, width, height, vramWriteEpoch) 对应的 R8G8B8A8_UNORM SRV（绑定 t1）。
    // 键刻意不包含 ta0 / ta1 / aem / clutEpoch（CT24/CT16 Alpha 规则在 HLSL ApplyNonIndexedTexAlpha 实时展开）。
    ID3D11ShaderResourceView *EnsureTexSrv(const GSTex0Reg &tex0, uint16_t width, uint16_t height,
                                           uint32_t vramWriteEpoch) noexcept;

private:
    struct TexKey
    {
        uint32_t tbp0 = 0u;
        uint8_t tbw = 0u;
        uint8_t psm = 0u;
        uint16_t width = 0u;
        uint16_t height = 0u;
        uint32_t vramEpoch = 0u;

        bool operator==(const TexKey &o) const noexcept
        {
            return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm &&
                   width == o.width && height == o.height && vramEpoch == o.vramEpoch;
        }
    };

    struct TexSlot
    {
        bool valid = false;
        TexKey key{};
        uint64_t lastUseSeq = 0ull;
        uint16_t allocW = 0u;
        uint16_t allocH = 0u;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    void MarkStickyFallback(const char *reason) noexcept;
    bool RecreateSlot(TexSlot &slot, uint16_t width, uint16_t height) noexcept;
    void DecodeToRgba8(const GSTex0Reg &tex0, uint16_t width, uint16_t height, uint32_t *dstRgba) const noexcept;

    GSDx11Device *device_ = nullptr;
    const uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;

    bool ready_ = false;
    bool stickyFallback_ = false;
    char lastError_[160]{};

    std::array<TexSlot, kCapacity> slots_{};
    std::vector<uint32_t> scratchRgba_;
    uint64_t useSeq_ = 0ull;
    GSDx11NonIndexedTexStats stats_{};
};
```

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp
// R6-D2：CT32 / CT24 / CT16 / CT16S 非索引纹理经 GSMem 解 swizzle 上传为行优先 R8G8B8A8_UNORM。
#include "gs_dx11_non_indexed_tex.h"

#include "gs_dx11_device.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <limits>

namespace
{
// 将 16-bit RGBA5551 展开为行优先 R8G8B8A8_UNORM 字节序（小端 uint32_t: R|G<<8|B<<16|A<<24）。
// Alpha 仅编码原始 1-bit（0xFF 表示 A=1，0x00 表示 A=0），与 HLSL ApplyNonIndexedTexAlpha 的
// `outCol.a >= 0x80u ? ta1 : ((aem && rgbZero) ? 0u : ta0)` 精确对齐，避免 ta0/ta1/aem 进入缓存键。
inline uint32_t ExpandCt16ToRgba8(uint32_t raw16) noexcept
{
    const uint32_t r = (raw16 & 0x1Fu) << 3u;
    const uint32_t g = ((raw16 >> 5u) & 0x1Fu) << 3u;
    const uint32_t b = ((raw16 >> 10u) & 0x1Fu) << 3u;
    const uint32_t a = ((raw16 >> 15u) & 1u) != 0u ? 0xFFu : 0x00u;
    return r | (g << 8u) | (b << 16u) | (a << 24u);
}
} // namespace

void GSDx11NonIndexedTexCache::MarkStickyFallback(const char *reason) noexcept
{
    stickyFallback_ = true;
    ready_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "non_indexed_tex_fallback");
}

bool GSDx11NonIndexedTexCache::Initialize(GSDx11Device &device, const uint8_t *hostVram, uint32_t vramSize) noexcept
{
    Shutdown();
    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = vramSize;
    stickyFallback_ = false;
    lastError_[0] = '\0';

    if (!device.Ready() || device.Device() == nullptr || device.Context() == nullptr ||
        hostVram_ == nullptr || vramSize_ == 0u)
    {
        MarkStickyFallback("Device or hostVram not ready");
        return false;
    }

    // 能力探测：核实 HD 4400 / 目标驱动支持 R8G8B8A8_UNORM 的 2D Texture Load 与 Sample
    UINT sup = 0u;
    const UINT req = D3D11_FORMAT_SUPPORT_TEXTURE2D |
                     D3D11_FORMAT_SUPPORT_SHADER_LOAD |
                     D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
    if (FAILED(device.Device()->CheckFormatSupport(DXGI_FORMAT_R8G8B8A8_UNORM, &sup)) || (sup & req) != req)
    {
        MarkStickyFallback("DXGI_FORMAT_R8G8B8A8_UNORM Texture2D Load/Sample unsupported");
        return false;
    }

    useSeq_ = 0ull;
    stats_ = GSDx11NonIndexedTexStats{};
    ready_ = true;
    return true;
}

void GSDx11NonIndexedTexCache::Shutdown() noexcept
{
    for (auto &s : slots_)
    {
        s.srv.Reset();
        s.tex.Reset();
        s.valid = false;
        s.allocW = 0u;
        s.allocH = 0u;
        s.lastUseSeq = 0ull;
    }
    scratchRgba_.clear();
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    ready_ = false;
}

void GSDx11NonIndexedTexCache::Reset() noexcept
{
    useSeq_ = 0ull;
    InvalidateVramCache();
}

void GSDx11NonIndexedTexCache::InvalidateVramCache() noexcept
{
    for (auto &s : slots_)
    {
        s.valid = false;
    }
    ++stats_.invalidations;
}

bool GSDx11NonIndexedTexCache::RecreateSlot(TexSlot &slot, uint16_t width, uint16_t height) noexcept
{
    slot.srv.Reset();
    slot.tex.Reset();
    slot.valid = false;
    slot.allocW = 0u;
    slot.allocH = 0u;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(device_->Device()->CreateTexture2D(&td, nullptr, slot.tex.GetAddressOf())))
    {
        MarkStickyFallback("CreateTexture2D(nonIndexed R8G8B8A8_UNORM) failed");
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1u;
    if (FAILED(device_->Device()->CreateShaderResourceView(slot.tex.Get(), &srvd, slot.srv.GetAddressOf())))
    {
        slot.tex.Reset();
        MarkStickyFallback("CreateShaderResourceView(nonIndexed) failed");
        return false;
    }

    slot.allocW = width;
    slot.allocH = height;
    ++stats_.allocs;
    return true;
}

void GSDx11NonIndexedTexCache::DecodeToRgba8(const GSTex0Reg &tex0, uint16_t width, uint16_t height,
                                             uint32_t *dstRgba) const noexcept
{
    // GSMem Read* 签名接受非 const uint8_t*（只读不写），此处去 const 适配既有接口
    uint8_t *vram = const_cast<uint8_t *>(hostVram_);
    const uint32_t safeBw = (tex0.tbw == 0u) ? 1u : static_cast<uint32_t>(tex0.tbw);
    const uint32_t tbp0 = tex0.tbp0;

    switch (tex0.psm)
    {
    case GS_PSM_CT32:
        for (uint32_t y = 0u; y < height; ++y)
        {
            uint32_t *row = dstRgba + static_cast<size_t>(y) * width;
            for (uint32_t x = 0u; x < width; ++x)
            {
                row[x] = GSMem::ReadCT32(vram, tbp0, safeBw, x, y);
            }
        }
        break;
    case GS_PSM_CT24:
        for (uint32_t y = 0u; y < height; ++y)
        {
            uint32_t *row = dstRgba + static_cast<size_t>(y) * width;
            for (uint32_t x = 0u; x < width; ++x)
            {
                // 高 8 位填 0xFF 占位；实际 CT24 Alpha 由 HLSL 按当前 ta0/aem 实时覆盖
                row[x] = (GSMem::ReadCT24(vram, tbp0, safeBw, x, y) & 0x00FFFFFFu) | 0xFF000000u;
            }
        }
        break;
    case GS_PSM_CT16:
        for (uint32_t y = 0u; y < height; ++y)
        {
            uint32_t *row = dstRgba + static_cast<size_t>(y) * width;
            for (uint32_t x = 0u; x < width; ++x)
            {
                row[x] = ExpandCt16ToRgba8(GSMem::ReadCT16(vram, tbp0, safeBw, x, y));
            }
        }
        break;
    case GS_PSM_CT16S:
        for (uint32_t y = 0u; y < height; ++y)
        {
            uint32_t *row = dstRgba + static_cast<size_t>(y) * width;
            for (uint32_t x = 0u; x < width; ++x)
            {
                row[x] = ExpandCt16ToRgba8(GSMem::ReadCT16S(vram, tbp0, safeBw, x, y));
            }
        }
        break;
    default:
        break;
    }
}

ID3D11ShaderResourceView *GSDx11NonIndexedTexCache::EnsureTexSrv(const GSTex0Reg &tex0,
                                                                 uint16_t width, uint16_t height,
                                                                 uint32_t vramWriteEpoch) noexcept
{
    if (!Ready() || device_ == nullptr || device_->Device() == nullptr || device_->Context() == nullptr ||
        hostVram_ == nullptr)
    {
        return nullptr;
    }
    if (!IsSupportedPsm(tex0.psm) || width == 0u || height == 0u || width > kMaxTexDim || height > kMaxTexDim)
    {
        return nullptr;
    }

    const TexKey key{tex0.tbp0, tex0.tbw, tex0.psm, width, height, vramWriteEpoch};
    ++useSeq_;

    // 1. 命中检查：键不含 ta0/ta1/aem/clutEpoch，直接复用 SRV
    for (auto &s : slots_)
    {
        if (s.valid && s.key == key && s.srv != nullptr)
        {
            s.lastUseSeq = useSeq_;
            ++stats_.hits;
            return s.srv.Get();
        }
    }
    ++stats_.misses;

    // 2. 选槽策略：
    //    (a) 优先复用已失效且物理尺寸 >= (width, height) 中面积最小的槽（走子矩形上传，省 CreateTexture2D）；
    //    (b) 其次选尚未分配的空槽；
    //    (c) 槽满按 LRU（lastUseSeq 最小）淘汰。
    TexSlot *victim = nullptr;
    uint32_t bestArea = std::numeric_limits<uint32_t>::max();
    for (auto &s : slots_)
    {
        if (!s.valid && s.tex != nullptr && s.allocW >= width && s.allocH >= height)
        {
            const uint32_t area = static_cast<uint32_t>(s.allocW) * static_cast<uint32_t>(s.allocH);
            if (area < bestArea)
            {
                bestArea = area;
                victim = &s;
            }
        }
    }
    if (victim == nullptr)
    {
        for (auto &s : slots_)
        {
            if (!s.valid && s.tex == nullptr)
            {
                victim = &s;
                break;
            }
        }
    }
    if (victim == nullptr)
    {
        victim = &slots_[0];
        for (auto &s : slots_)
        {
            if (s.lastUseSeq < victim->lastUseSeq)
            {
                victim = &s;
            }
        }
        if (victim->valid) ++stats_.evictions;
    }

    // 3. 物理尺寸不足或首次分配时重建 Texture2D+SRV；大槽可直接复用并走子矩形上传
    const bool needAlloc = (victim->tex == nullptr || victim->srv == nullptr ||
                            victim->allocW < width || victim->allocH < height);
    if (needAlloc)
    {
        if (!RecreateSlot(*victim, width, height))
        {
            return nullptr;
        }
    }
    else if (victim->allocW != width || victim->allocH != height)
    {
        ++stats_.subrectReuses;
    }

    // 4. 经 GSMem 解 swizzle 至线性 RGBA8 暂存缓冲
    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (scratchRgba_.size() < pixelCount) scratchRgba_.resize(pixelCount);
    DecodeToRgba8(tex0, width, height, scratchRgba_.data());

    // 5. 大槽复用走 D3D11_BOX 子矩形 UpdateSubresource；同尺寸直接整图上传。
    //    HLSL 端按逻辑 g_texSize.xy 配合整数 Load 采样，不受底层物理 allocW/allocH 影响。
    const UINT rowPitch = static_cast<UINT>(width) * sizeof(uint32_t);
    if (victim->allocW == width && victim->allocH == height)
    {
        device_->Context()->UpdateSubresource(victim->tex.Get(), 0u, nullptr, scratchRgba_.data(), rowPitch, 0u);
    }
    else
    {
        const D3D11_BOX box{0u, 0u, 0u, width, height, 1u};
        device_->Context()->UpdateSubresource(victim->tex.Get(), 0u, &box, scratchRgba_.data(), rowPitch, 0u);
    }

    victim->valid = true;
    victim->key = key;
    victim->lastUseSeq = useSeq_;
    return victim->srv.Get();
}
```

---

### ② I_Z32 / Z24 DX 深度目标与深度门（完整文件）

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.h
// Q5-②：I_Z32 / Z24 DX 深度能力探测、DSV+SRV 复用、LRU 深度槽与统一深度门控。
// 不引入 GSDx11PageSet / gs_dx11_pages.h；资源/格式失败仅粘性关闭本模块回退 CPU，不触发整卡 OnDeviceLost。
// 精度口径：
//   - Z24 ↔ D24_UNORM_S8_UINT（R24G8_TYPELESS）：24 位整数 1:1 精确映射；
//   - Z32 在 D32_FLOAT 超 24 位尾数有损：M1 UAV 路径用精确 32 位整数 Z，DSV 路径默认仅承接 Z24；
//   - 反深度归一化未完成前，仅放行 ZTST==1(ALWAYS)，禁止套用 GEQUAL/GREATER。
#pragma once

#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <wrl/client.h>

class GSDx11Device;

struct GSDx11DepthCaps
{
    bool supportsD24S8 = false; // R24G8_TYPELESS + D24_UNORM_S8_UINT(DSV) + R24_UNORM_X8_TYPELESS(SRV)
    bool supportsD32F = false;  // R32_TYPELESS + D32_FLOAT(DSV) + R32_FLOAT(SRV)
};

struct GSDx11DepthGateInput
{
    GSDx11PathMode mode = GSDx11PathMode::UavM1;
    bool enableZ32Depth = false;
    bool depthTargetReady = false;
    bool supportsD24S8 = false;
    uint8_t zpsm = GS_PSM_Z32;
    bool zte = true;    // TEST.zte（bit16，PS2 深度测试总使能）
    uint8_t ztst = 1u;  // TEST.ztst（0=NEVER, 1=ALWAYS, 2=GEQUAL, 3=GREATER）
    bool zmask = true;  // ZBUF.zmsk（仓库极性：true=禁写深度，false=允许写深度）
    bool date = false;  // TEST.date（目标 Alpha 测试）
    bool datm = false;  // TEST.datm（目标 Alpha 比较位）
};

struct GSDx11DepthTargetStats
{
    uint64_t hits = 0ull;
    uint64_t misses = 0ull;
    uint64_t allocs = 0ull;
    uint64_t evictions = 0ull;
    uint64_t resolves = 0ull;
};

struct GSDx11DepthViews
{
    ID3D11DepthStencilView *dsv = nullptr;
    ID3D11ShaderResourceView *srv = nullptr;
    uint16_t width = 0u;
    uint16_t height = 0u;
};

class GSDx11DepthTarget
{
public:
    static constexpr uint32_t kCapacity = 8u;
    static constexpr uint16_t kMaxDim = 2048u;

    GSDx11DepthTarget() noexcept = default;
    ~GSDx11DepthTarget() { Shutdown(); }

    GSDx11DepthTarget(const GSDx11DepthTarget &) = delete;
    GSDx11DepthTarget &operator=(const GSDx11DepthTarget &) = delete;

    // 探测 R24G8_TYPELESS 与 R32_TYPELESS 格式支持；失败仅粘性关闭本模块。
    bool Initialize(GSDx11Device &device, uint8_t *hostVram, uint32_t vramSize) noexcept;
    void Shutdown() noexcept;
    void Reset() noexcept;
    void InvalidateVramCache() noexcept;

    bool Ready() const noexcept { return ready_ && !stickyFallback_; }
    bool StickyFallback() const noexcept { return stickyFallback_; }
    const GSDx11DepthCaps &Caps() const noexcept { return caps_; }
    const char *LastError() const noexcept { return lastError_; }
    const GSDx11DepthTargetStats &Stats() const noexcept { return stats_; }

    // 统一深度门控：对齐 zte/ztst/zmask/date/datm 与 enableZ32Depth 开关。
    static GSDx11EvalResult EvaluateDepthGate(const GSDx11DepthGateInput &in) noexcept;

    // Z24 ↔ D24 精确 1:1 映射辅助（24-bit 无符号整数 [0, 0xFFFFFF]）。
    static float EncodeZ24ToD24Unorm(uint32_t z24) noexcept
    {
        return static_cast<float>(z24 & 0x00FFFFFFu) / 16777215.0f;
    }
    static uint32_t DecodeD24UnormToZ24(float d) noexcept
    {
        if (d <= 0.0f) return 0u;
        if (d >= 1.0f) return 0x00FFFFFFu;
        return static_cast<uint32_t>(d * 16777215.0f + 0.5f) & 0x00FFFFFFu;
    }

    // 自检断言：校验 Z24↔D24 1:1 映射、Z32 float 有损事实、ZMSK 极性、GEQUAL/GREATER 禁用与默认关行为。
    static bool RunSelfCheck(char *errBuf = nullptr, size_t errBufSize = 0u) noexcept;

    // 获取或创建 DSV 路径深度槽（默认仅承接 Z24，保证与 D24_UNORM 1:1 精确映射）。
    bool AcquireDsvSlot(uint32_t zbpPages, uint8_t zbw, uint8_t zpsm,
                        uint16_t width, uint16_t height, uint32_t vramWriteEpoch,
                        GSDx11DepthViews &outViews) noexcept;

    // 将脏 DSV 槽同步回读并按 PS2 Z24 swizzle 写回 hostVram_（保留每个 32-bit 字的高 8 位）。
    bool ResolveDirtySlotsToHostVram() noexcept;

private:
    struct DepthKey
    {
        uint32_t zbpPages = 0u;
        uint8_t zbw = 0u;
        uint8_t zpsm = 0u;
        uint16_t width = 0u;
        uint16_t height = 0u;

        bool operator==(const DepthKey &o) const noexcept
        {
            return zbpPages == o.zbpPages && zbw == o.zbw && zpsm == o.zpsm &&
                   width == o.width && height == o.height;
        }
    };

    struct DepthSlot
    {
        bool valid = false;
        bool dirtyOnGpu = false;
        DepthKey key{};
        uint32_t vramEpoch = 0u;
        uint64_t lastUseSeq = 0ull;
        uint16_t allocW = 0u;
        uint16_t allocH = 0u;
        DXGI_FORMAT typelessFmt = DXGI_FORMAT_UNKNOWN;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    };

    void MarkStickyFallback(const char *reason) noexcept;
    bool RecreateD24Slot(DepthSlot &slot, uint16_t width, uint16_t height) noexcept;
    bool ResolveSingleSlot(DepthSlot &slot) noexcept;

    GSDx11Device *device_ = nullptr;
    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;

    bool ready_ = false;
    bool stickyFallback_ = false;
    GSDx11DepthCaps caps_{};
    char lastError_[160]{};

    std::array<DepthSlot, kCapacity> slots_{};
    uint64_t useSeq_ = 0ull;
    GSDx11DepthTargetStats stats_{};
};
```

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.cpp
// Q5-②：I_Z32 / Z24 深度能力探测、LRU DSV+SRV 槽管理与统一深度门控实现。
#include "gs_dx11_depth_target.h"

#include "gs_dx11_device.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <cstring>

void GSDx11DepthTarget::MarkStickyFallback(const char *reason) noexcept
{
    stickyFallback_ = true;
    ready_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "depth_target_fallback");
}

bool GSDx11DepthTarget::Initialize(GSDx11Device &device, uint8_t *hostVram, uint32_t vramSize) noexcept
{
    Shutdown();
    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = vramSize;
    stickyFallback_ = false;
    caps_ = GSDx11DepthCaps{};
    lastError_[0] = '\0';

    if (!device.Ready() || device.Device() == nullptr || device.Context() == nullptr ||
        hostVram_ == nullptr || vramSize_ == 0u)
    {
        MarkStickyFallback("Device or hostVram not ready");
        return false;
    }

    ID3D11Device *dev = device.Device();

    // 1. 探测 R24G8_TYPELESS + D24_UNORM_S8_UINT (DSV) + R24_UNORM_X8_TYPELESS (SRV)
    UINT supTypeless24 = 0u;
    UINT supDsv24 = 0u;
    UINT supSrv24 = 0u;
    const UINT reqTex = D3D11_FORMAT_SUPPORT_TEXTURE2D;
    const UINT reqDsv = D3D11_FORMAT_SUPPORT_DEPTH_STENCIL;
    const UINT reqSrv = D3D11_FORMAT_SUPPORT_SHADER_LOAD | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;

    if (SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_R24G8_TYPELESS, &supTypeless24)) &&
        SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_D24_UNORM_S8_UINT, &supDsv24)) &&
        SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_R24_UNORM_X8_TYPELESS, &supSrv24)) &&
        (supTypeless24 & reqTex) == reqTex &&
        (supDsv24 & reqDsv) == reqDsv &&
        (supSrv24 & reqSrv) == reqSrv)
    {
        caps_.supportsD24S8 = true;
    }

    // 2. 探测 R32_TYPELESS + D32_FLOAT (DSV) + R32_FLOAT (SRV)（仅记录能力，DSV 路径默认不承接有损 Z32）
    UINT supTypeless32 = 0u;
    UINT supDsv32 = 0u;
    UINT supSrv32 = 0u;
    if (SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_R32_TYPELESS, &supTypeless32)) &&
        SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_D32_FLOAT, &supDsv32)) &&
        SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_R32_FLOAT, &supSrv32)) &&
        (supTypeless32 & reqTex) == reqTex &&
        (supDsv32 & reqDsv) == reqDsv &&
        (supSrv32 & reqSrv) == reqSrv)
    {
        caps_.supportsD32F = true;
    }

    if (!caps_.supportsD24S8 && !caps_.supportsD32F)
    {
        MarkStickyFallback("Neither R24G8_TYPELESS nor R32_TYPELESS depth target supported");
        return false;
    }

    useSeq_ = 0ull;
    stats_ = GSDx11DepthTargetStats{};
    ready_ = true;
    return true;
}

void GSDx11DepthTarget::Shutdown() noexcept
{
    for (auto &s : slots_)
    {
        s.staging.Reset();
        s.srv.Reset();
        s.dsv.Reset();
        s.tex.Reset();
        s.valid = false;
        s.dirtyOnGpu = false;
        s.allocW = 0u;
        s.allocH = 0u;
        s.typelessFmt = DXGI_FORMAT_UNKNOWN;
    }
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    ready_ = false;
}

void GSDx11DepthTarget::Reset() noexcept
{
    useSeq_ = 0ull;
    for (auto &s : slots_)
    {
        s.valid = false;
        s.dirtyOnGpu = false;
    }
}

void GSDx11DepthTarget::InvalidateVramCache() noexcept
{
    for (auto &s : slots_)
    {
        s.valid = false;
    }
}

GSDx11EvalResult GSDx11DepthTarget::EvaluateDepthGate(const GSDx11DepthGateInput &in) noexcept
{
    // DATE（目标 Alpha 测试）与 DATM 需读取目标像素 Alpha 位，统一回退 CPU
    if (in.date)
    {
        return {false, GSDx11RejectReason::Date};
    }
    // 仅承接 Z32 / Z24（Z16 / Z16S 回退 CPU）
    if (in.zpsm != GS_PSM_Z32 && in.zpsm != GS_PSM_Z24)
    {
        return {false, GSDx11RejectReason::ZPsm};
    }
    // PS2 TEST.zte=0 属非标准态，保守回退 CPU
    if (!in.zte)
    {
        return {false, GSDx11RejectReason::ZWriteOrTest};
    }

    // 默认关（enableZ32Depth=false）：逐项维持仓库现有口径（仅放行 zmask==true 且 ztst==1）
    if (!in.enableZ32Depth)
    {
        if (!in.zmask || in.ztst != 1u)
        {
            return {false, GSDx11RejectReason::ZWriteOrTest};
        }
        return {true, GSDx11RejectReason::Ok};
    }

    // enableZ32Depth=true：反深度归一化未完成前，仅允许 ZTST==1(ALWAYS)；
    // NEVER(0) / GEQUAL(2) / GREATER(3) 一律回退 CPU，绝不套用反深度比较。
    if (in.ztst != 1u)
    {
        return {false, GSDx11RejectReason::ZWriteOrTest};
    }

    // zmask==true（禁写深度）：不改写 Z，直接放行
    if (in.zmask)
    {
        return {true, GSDx11RejectReason::Ok};
    }

    // zmask==false（允许写深度）：
    // - M1 UAV 路径：PS 通过 Double-Single + DsToUint32 写精确 32/24 位整数 Z，Z32 与 Z24 均放行；
    // - HW_RT DSV 路径：D32_FLOAT 对超 24 位 Z32 有尾数精度损失，故默认仅承接 Z24（1:1 D24_UNORM 映射）。
    if (in.mode == GSDx11PathMode::HwRtExperimental)
    {
        if (in.zpsm != GS_PSM_Z24)
        {
            return {false, GSDx11RejectReason::ZWriteOrTest};
        }
        if (!in.depthTargetReady || !in.supportsD24S8)
        {
            return {false, GSDx11RejectReason::CapabilityMissing};
        }
    }
    return {true, GSDx11RejectReason::Ok};
}

bool GSDx11DepthTarget::RunSelfCheck(char *errBuf, size_t errBufSize) noexcept
{
    auto fail = [&](const char *msg) noexcept {
        if (errBuf != nullptr && errBufSize > 0u)
        {
            std::snprintf(errBuf, errBufSize, "%s", msg);
        }
        return false;
    };

    // 1. Z24 ↔ D24 边界值 1:1 精确往返断言
    constexpr uint32_t kZ24Samples[] = {0x000000u, 0x000001u, 0x0000FFu, 0x7FFFFFu, 0x800000u, 0xFFFFFEu, 0xFFFFFFu};
    for (uint32_t z : kZ24Samples)
    {
        if (DecodeD24UnormToZ24(EncodeZ24ToD24Unorm(z)) != z)
        {
            return fail("Z24<->D24_UNORM round-trip mismatch");
        }
    }

    // 2. 验证 float32 对超 24 位 Z32 确实有损（支撑 DSV 路径拒收 Z32 的裁决）
    constexpr uint32_t kLossyZ32 = 0x01000001u;
    const float fZ32 = static_cast<float>(kLossyZ32);
    if (static_cast<uint32_t>(fZ32) == kLossyZ32)
    {
        return fail("Expected float32 precision loss for Z32 > 2^24");
    }

    // 3. 默认关（enableZ32Depth=false）：!zmask 必拒，zmask=true && ztst=1 必过
    GSDx11DepthGateInput g{};
    g.enableZ32Depth = false;
    g.zpsm = GS_PSM_Z32;
    g.zte = true;
    g.ztst = 1u;
    g.zmask = false;
    if (EvaluateDepthGate(g).accepted) return fail("Default-off gate accepted zmask=false");
    g.zmask = true;
    if (!EvaluateDepthGate(g).accepted) return fail("Default-off gate rejected zmask=true && ztst=1");

    // 4. 开启 enableZ32Depth：反深度未完成前 GEQUAL(2)/GREATER(3) 必拒
    g.enableZ32Depth = true;
    g.zmask = false;
    g.ztst = 2u;
    if (EvaluateDepthGate(g).accepted) return fail("Gate accepted GEQUAL(2) before reverse-Z");
    g.ztst = 3u;
    if (EvaluateDepthGate(g).accepted) return fail("Gate accepted GREATER(3) before reverse-Z");

    // 5. M1 UAV 放行 Z32/Z24 ALWAYS 写；HW_RT DSV 放行 Z24、拒收 Z32
    g.ztst = 1u;
    g.mode = GSDx11PathMode::UavM1;
    g.zpsm = GS_PSM_Z32;
    if (!EvaluateDepthGate(g).accepted) return fail("UavM1 gate rejected Z32 ALWAYS write");
    g.mode = GSDx11PathMode::HwRtExperimental;
    g.depthTargetReady = true;
    g.supportsD24S8 = true;
    if (EvaluateDepthGate(g).accepted) return fail("HwRt DSV gate accepted lossy Z32");
    g.zpsm = GS_PSM_Z24;
    if (!EvaluateDepthGate(g).accepted) return fail("HwRt DSV gate rejected exact Z24");

    // 6. DATE=1（不论 DATM=0/1）与 ZTE=0 必拒
    g.date = true;
    g.datm = false;
    if (EvaluateDepthGate(g).accepted) return fail("Gate accepted DATE=1 DATM=0");
    g.datm = true;
    if (EvaluateDepthGate(g).accepted) return fail("Gate accepted DATE=1 DATM=1");
    g.date = false;
    g.zte = false;
    if (EvaluateDepthGate(g).accepted) return fail("Gate accepted ZTE=0");

    return true;
}

bool GSDx11DepthTarget::RecreateD24Slot(DepthSlot &slot, uint16_t width, uint16_t height) noexcept
{
    slot.staging.Reset();
    slot.srv.Reset();
    slot.dsv.Reset();
    slot.tex.Reset();
    slot.valid = false;
    slot.dirtyOnGpu = false;
    slot.allocW = 0u;
    slot.allocH = 0u;
    slot.typelessFmt = DXGI_FORMAT_UNKNOWN;

    ID3D11Device *dev = device_->Device();

    // Typeless 纹理同时支持 DSV 写与 SRV 读，避免额外复制
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_R24G8_TYPELESS;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(dev->CreateTexture2D(&td, nullptr, slot.tex.GetAddressOf())))
    {
        MarkStickyFallback("CreateTexture2D(R24G8_TYPELESS) failed");
        return false;
    }

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
    dsvd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    dsvd.Texture2D.MipSlice = 0u;
    if (FAILED(dev->CreateDepthStencilView(slot.tex.Get(), &dsvd, slot.dsv.GetAddressOf())))
    {
        slot.tex.Reset();
        MarkStickyFallback("CreateDepthStencilView(D24_UNORM_S8_UINT) failed");
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1u;
    if (FAILED(dev->CreateShaderResourceView(slot.tex.Get(), &srvd, slot.srv.GetAddressOf())))
    {
        slot.dsv.Reset();
        slot.tex.Reset();
        MarkStickyFallback("CreateShaderResourceView(R24_UNORM_X8_TYPELESS) failed");
        return false;
    }

    slot.allocW = width;
    slot.allocH = height;
    slot.typelessFmt = DXGI_FORMAT_R24G8_TYPELESS;
    ++stats_.allocs;
    return true;
}

bool GSDx11DepthTarget::ResolveSingleSlot(DepthSlot &slot) noexcept
{
    if (!slot.dirtyOnGpu || slot.tex == nullptr || !Ready() ||
        device_ == nullptr || device_->Device() == nullptr || device_->Context() == nullptr ||
        hostVram_ == nullptr)
    {
        slot.dirtyOnGpu = false;
        return true;
    }

    // 延迟按需创建同尺寸 staging 纹理，避免未回读时白占 UMA 内存
    if (slot.staging == nullptr)
    {
        D3D11_TEXTURE2D_DESC sd{};
        sd.Width = slot.allocW;
        sd.Height = slot.allocH;
        sd.MipLevels = 1u;
        sd.ArraySize = 1u;
        sd.Format = slot.typelessFmt;
        sd.SampleDesc.Count = 1u;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device_->Device()->CreateTexture2D(&sd, nullptr, slot.staging.GetAddressOf())))
        {
            MarkStickyFallback("CreateTexture2D(depth staging) failed");
            return false;
        }
    }

    ID3D11DeviceContext *ctx = device_->Context();
    ctx->CopyResource(slot.staging.Get(), slot.tex.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(slot.staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)) || mapped.pData == nullptr)
    {
        MarkStickyFallback("Map(depth staging) failed");
        return false;
    }

    const GSMem::PixelOffsetFn offsetFn = GSMem::TargetPixelOffset(GS_PSM_Z24);
    const uint32_t zbpBlocks = slot.key.zbpPages << 5u;
    const uint32_t safeBw = (slot.key.zbw == 0u) ? 1u : static_cast<uint32_t>(slot.key.zbw);
    const auto *srcBase = static_cast<const uint8_t *>(mapped.pData);

    for (uint32_t y = 0u; y < slot.key.height; ++y)
    {
        const auto *row = reinterpret_cast<const uint32_t *>(srcBase + static_cast<size_t>(y) * mapped.RowPitch);
        for (uint32_t x = 0u; x < slot.key.width; ++x)
        {
            // R24G8_TYPELESS 低 24 位即为无损整数 D24，直接按 PS2 Z24 swizzle 写回并保留高 8 位
            const uint32_t z24 = row[x] & 0x00FFFFFFu;
            const uint64_t byteOff = (offsetFn != nullptr)
                                         ? offsetFn(zbpBlocks, safeBw, x, y)
                                         : (static_cast<uint64_t>(zbpBlocks) * 256ull +
                                            (static_cast<uint64_t>(y) * safeBw * 64ull + x) * 4ull);
            if (byteOff + 4ull <= vramSize_)
            {
                uint32_t cur = 0u;
                std::memcpy(&cur, hostVram_ + byteOff, 4u);
                cur = (cur & 0xFF000000u) | z24;
                std::memcpy(hostVram_ + byteOff, &cur, 4u);
            }
        }
    }

    ctx->Unmap(slot.staging.Get(), 0u);
    slot.dirtyOnGpu = false;
    ++stats_.resolves;
    return true;
}

bool GSDx11DepthTarget::AcquireDsvSlot(uint32_t zbpPages, uint8_t zbw, uint8_t zpsm,
                                       uint16_t width, uint16_t height, uint32_t vramWriteEpoch,
                                       GSDx11DepthViews &outViews) noexcept
{
    outViews = GSDx11DepthViews{};
    if (!Ready() || !caps_.supportsD24S8 || zpsm != GS_PSM_Z24) return false;
    if (width == 0u || height == 0u || width > kMaxDim || height > kMaxDim) return false;

    const DepthKey key{zbpPages, zbw, zpsm, width, height};
    ++useSeq_;

    // 1. 命中复用
    for (auto &s : slots_)
    {
        if (s.valid && s.key == key && s.vramEpoch == vramWriteEpoch && s.dsv != nullptr && s.srv != nullptr)
        {
            s.lastUseSeq = useSeq_;
            s.dirtyOnGpu = true;
            ++stats_.hits;
            outViews = GSDx11DepthViews{s.dsv.Get(), s.srv.Get(), s.allocW, s.allocH};
            return true;
        }
    }
    ++stats_.misses;

    // 2. 选槽：优先同尺寸失效槽，其次空槽，最后 LRU 淘汰（淘汰前先将脏槽回读至 hostVram_）
    DepthSlot *victim = nullptr;
    for (auto &s : slots_)
    {
        if (!s.valid && s.tex != nullptr && s.allocW == width && s.allocH == height &&
            s.typelessFmt == DXGI_FORMAT_R24G8_TYPELESS)
        {
            victim = &s;
            break;
        }
    }
    if (victim == nullptr)
    {
        for (auto &s : slots_)
        {
            if (!s.valid && s.tex == nullptr)
            {
                victim = &s;
                break;
            }
        }
    }
    if (victim == nullptr)
    {
        victim = &slots_[0];
        for (auto &s : slots_)
        {
            if (s.lastUseSeq < victim->lastUseSeq) victim = &s;
        }
        if (victim->dirtyOnGpu && !ResolveSingleSlot(*victim)) return false;
        if (victim->valid) ++stats_.evictions;
    }

    if (victim->tex == nullptr || victim->dsv == nullptr || victim->srv == nullptr ||
        victim->allocW != width || victim->allocH != height ||
        victim->typelessFmt != DXGI_FORMAT_R24G8_TYPELESS)
    {
        if (!RecreateD24Slot(*victim, width, height)) return false;
    }

    victim->valid = true;
    victim->dirtyOnGpu = true;
    victim->key = key;
    victim->vramEpoch = vramWriteEpoch;
    victim->lastUseSeq = useSeq_;
    outViews = GSDx11DepthViews{victim->dsv.Get(), victim->srv.Get(), victim->allocW, victim->allocH};
    return true;
}

bool GSDx11DepthTarget::ResolveDirtySlotsToHostVram() noexcept
{
    if (!Ready()) return false;
    for (auto &s : slots_)
    {
        if (s.dirtyOnGpu && !ResolveSingleSlot(s)) return false;
    }
    return true;
}
```

---

### ①+② 接线补丁（按 HEAD 现有接口函数级落地）

#### 补丁 1：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h`
- 落点：`struct GSDx11EvalContext` 定义末尾（`enableCsm2Clut` 之后插入以下字段）：
```h
    // R6-D2：非索引纹理解码槽开关与就绪态（默认 false，不影响旧路径）
    bool enableTexMirrorLayout = false;
    bool nonIndexedTexReady = false;
    // Q5-②：I_Z32 / Z24 深度写开关与 DSV 能力状态（默认 false，不影响旧路径）
    bool enableZ32Depth = false;
    bool depthTargetReady = false;
    bool supportsD24S8 = false;
```

#### 补丁 2：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp`
- 落点 1：文件顶部 `#include "runtime/gs/dx11/gs_dx11_eval.h"` 下方追加：
```cpp
#include "gs_dx11_depth_target.h"
```
- 落点 2：`hwEvaluate` 函数完整替换：
```cpp
GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept
{
    if (!ctx.dxReady || ctx.deviceLost) return Reject(GSDx11RejectReason::DeviceUnready);

    const auto &st = batch.state;
    const auto &gs = st.context;
    // P0-2：准入只放 3 顶点三角族；STRIP/FAN/POINT/LINE/SPRITE 回退 CPU
    if (batch.vertexCount != 3u || st.prim.type != GS_PRIM_TRIANGLE)
        return Reject(GSDx11RejectReason::PrimType);

    if (st.prim.tme && !ctx.enableTextureSample)
        return Reject(GSDx11RejectReason::TextureEnabled);
    if (st.prim.tme && !ctx.enableClutSample && IsIndexedTexPsm(gs.tex0.psm))
        return Reject(GSDx11RejectReason::TextureEnabled);

    if (gs.scissor.x0 > gs.scissor.x1 || gs.scissor.y0 > gs.scissor.y1 ||
        gs.scissor.x1 >= 2048u || gs.scissor.y1 >= 2048u)
        return Reject(GSDx11RejectReason::ScissorInvalid);

    if (gs.xyoffset.ofx != 0u || gs.xyoffset.ofy != 0u)
        return Reject(GSDx11RejectReason::XyOffset);

    if (gs.frame.fbw == 0u || !IsSupportedFbPsm(gs.frame.psm, ctx.mode)) return Reject(GSDx11RejectReason::FbPsm);
    if (EffectiveFbMask(gs.frame.psm, gs.frame.fbmsk) != 0u) return Reject(GSDx11RejectReason::FbMskNonzero);
    if (DecodeScanmskReg(st.scanmsk) != 0u) return Reject(GSDx11RejectReason::ScanmskActive);

    // Q5-②：统一走 GSDx11DepthTarget::EvaluateDepthGate（对齐 zte/ztst/zmask/date/datm）。
    // enableZ32Depth=false 时与旧口径逐项一致；开启后 M1 UAV 放行 Z32/Z24 ALWAYS 写，
    // HW_RT DSV 仅放行 Z24（D32_FLOAT 有损拒收 Z32），反深度未完成前禁止 GEQUAL/GREATER。
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    GSDx11DepthGateInput depthIn{};
    depthIn.mode = ctx.mode;
    depthIn.enableZ32Depth = ctx.enableZ32Depth;
    depthIn.depthTargetReady = ctx.depthTargetReady;
    depthIn.supportsD24S8 = ctx.supportsD24S8;
    depthIn.zpsm = gs.zbuf.psm;
    depthIn.zte = ((gs.test >> 16u) & 1u) != 0u; // TEST.zte（bit16）
    depthIn.ztst = test.ztst;
    depthIn.zmask = gs.zbuf.zmask;
    depthIn.date = test.date;
    depthIn.datm = test.datm;
    const GSDx11EvalResult depthRes = GSDx11DepthTarget::EvaluateDepthGate(depthIn);
    if (!depthRes.accepted) return depthRes;

    if (test.ate) return Reject(test.afail != 0u ? GSDx11RejectReason::AfailNotKeep : GSDx11RejectReason::Ate);
    if (test.afail != 0u) return Reject(GSDx11RejectReason::AfailNotKeep);
    if (st.pabe) return Reject(GSDx11RejectReason::Pabe);
    if (DecodeFbaReg(gs.fba)) return Reject(GSDx11RejectReason::Fba);
    if (st.prim.fge) return Reject(GSDx11RejectReason::Fge);
    if (DecodeDtheReg(st.dthe)) return Reject(GSDx11RejectReason::Dthe);
    if (!DecodeColclampReg(st.colclamp)) return Reject(GSDx11RejectReason::ColclampMask);
    if (st.prim.aa1) return Reject(GSDx11RejectReason::Aa1);

    bool needDualSource = false;
    if (st.prim.abe)
    {
        if (!ctx.enableHwBlend) return Reject(GSDx11RejectReason::AbeUnsupported);
        bool alphaOver128 = false;
        for (uint8_t i = 0u; i < 3u; ++i)
        {
            if (batch.vertices[i].a > 128u) alphaOver128 = true;
        }
        const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
        needDualSource = (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u && !alphaOver128);
        const GSDx11BlendMapping bm = mapBlend(st.prim, alpha, ctx.supportsDualSourceBlend, alphaOver128);
        if (!bm.supported && !needDualSource) return Reject(GSDx11RejectReason::AbeUnsupported);
    }

    if (st.prim.tme)
    {
        if (!IsSupportedTexPsm(gs.tex0.psm)) return Reject(GSDx11RejectReason::TexPsm);
        const GSDecodedTex1Reg tex1 = DecodeTex1Reg(gs.tex1);
        if (gs.tex0.tbw == 0u || st.textureWidth == 0u || st.textureHeight == 0u ||
            (st.linearFilter && tex1.mmin >= 2u) || gs.tex0.tfx >= 2u)
            return Reject(GSDx11RejectReason::TexCfgBad);

        if (IsIndexedTexPsm(gs.tex0.psm))
        {
            if (!IsSupportedClutPsm(gs.tex0.cpsm))
                return Reject(GSDx11RejectReason::TexPsm);
            if (gs.tex0.csm != 0u)
            {
                if (!ctx.enableCsm2Clut || st.texclut.cbw == 0u)
                    return Reject(GSDx11RejectReason::TexCfgBad);
            }
            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
                return Reject(GSDx11RejectReason::TexCfgBad);
        }
        else if (ctx.enableTexMirrorLayout)
        {
            // R6-D2：非索引纹理解码槽开启时，模块粘性回退或超 1024 尺寸即退回 CPU
            if (!ctx.nonIndexedTexReady)
                return Reject(GSDx11RejectReason::CapabilityMissing);
            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
                return Reject(GSDx11RejectReason::TexCfgBad);
        }

        const GSDx11PageSet texPages = EstimateTexPages(gs.tex0, st.textureWidth, st.textureHeight);
        if (texPages.intersects(ctx.gpuColorPages.unionWith(ctx.gpuZPages)))
            return Reject(GSDx11RejectReason::TexHwOwnedOverlap);
        if (texPages.intersects(ctx.batchColorPages.unionWith(ctx.batchZPages)))
            return Reject(GSDx11RejectReason::TexBatchOverlap);
    }

    if (!computePrimBbox(batch).valid) return Reject(GSDx11RejectReason::DegenerateOrCulled);
    if (needDualSource && !ctx.supportsDualSourceBlend) return Reject(GSDx11RejectReason::CapabilityMissing);
    return {true, GSDx11RejectReason::Ok};
}
```

#### 补丁 3：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`
- 落点 1：文件前向声明区域（`class GSDx11ClutState;` 旁）追加：
```h
class GSDx11NonIndexedTexCache;
class GSDx11DepthTarget;
```
- 落点 2：`GSDx11Backend` `public:` 诊断查询接口处追加（供离屏 compare 夹具读取计数）：
```h
    uint64_t AcceptedCount() const noexcept { return acceptedCount_; }
    uint64_t FallbackCount() const noexcept { return fallbackCount_; }
    uint64_t RejectCount(GSDx11RejectReason r) const noexcept
    {
        const size_t idx = static_cast<size_t>(r);
        return idx < rejectCounts_.size() ? rejectCounts_[idx] : 0ull;
    }
```
- 落点 3：`GSDx11Backend` `private:` 成员区（`clutState_` 之后）追加：
```h
    std::unique_ptr<GSDx11NonIndexedTexCache> nonIndexedTex_;
    std::unique_ptr<GSDx11DepthTarget> depthTarget_;
```

#### 补丁 4：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`
- 落点 1：文件顶部 `#include "gs_dx11_clut_state.h"` 下方追加：
```cpp
#include "gs_dx11_non_indexed_tex.h"
#include "gs_dx11_depth_target.h"
```
- 落点 2：`FillCbFromBatch`（完整函数体替换，补齐 `fbp/zbp` 页→块换算与 `enableZ32Depth` 下自动使能 `FLAG_SWIZZLE_Z32`）：
```cpp
void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlot, bool useIdxTex, bool enableEdgeCoverage,
                     bool enableTexMirrorLayout, bool enableSwizzleC16, bool enableSwizzleZ32,
                     bool enableZ32Depth) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    // fbp / zbp 在 GS 寄存器中为页单位（1 页 = 32 块），HLSL Addr*Swizzle 接收块号，需 << 5 换算
    cb.fbInfo[0] = gs.frame.fbp << 5u;
    cb.fbInfo[1] = gs.frame.fbw;
    cb.fbInfo[2] = gs.frame.psm;
    cb.fbInfo[3] = gs.frame.fbmsk;

    cb.zInfo[0] = enableZ32Depth ? (gs.zbuf.zbp << 5u) : gs.zbuf.zbp;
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

    // 开启 enableZ32Depth 时必须同步使能 FLAG_SWIZZLE_Z32，保证写入 VRAM 的 Z32/Z24 地址与 CPU swizzle 一致
    const bool swizzleZ32 = enableSwizzleZ32 || enableZ32Depth;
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
```
- 落点 3：`~GSDx11Backend`、`TryInitializeDevice`、`Reset`、`PrepareEvalContext`、`OnDeviceLost` 完整函数体替换：
```cpp
GSDx11Backend::~GSDx11Backend()
{
    FlushPending();
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (depthTarget_) depthTarget_->Shutdown();
    if (nonIndexedTex_) nonIndexedTex_->Shutdown();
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
    if (!vram_->Initialize(vram, vramSize, *device_))
    {
        return false;
    }
    // 开启 enableZ32Depth 时同步开启 Z32/Z24 swizzle 地址，保证与 CPU 侧对齐
    vram_->SetSwizzleFlags(config_.enableSwizzleC16, config_.enableSwizzleZ32 || config_.enableZ32Depth);
    vram_->SetIncrementalMirror(config_.incrementalTextureMirror);
    if (config_.enableHwRt)
    {
        hwRtResolve_ = std::make_unique<GSDx11HwRtResolver>();
        if (!hwRtResolve_->Initialize(vram, vramSize, *device_, config_.resolveTrace))
        {
            hwRtResolve_.reset();
        }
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

    // Q2：CLUT 模块初始化失败仅粘性关闭 CLUT
    clutState_ = std::make_unique<GSDx11ClutState>();
    if (config_.enableClutSample)
    {
        (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);
    }

    // R6-D2：非索引纹理解码槽仅在开关开启时初始化；失败仅粘性关闭本模块，不触发整卡丢失
    nonIndexedTex_ = std::make_unique<GSDx11NonIndexedTexCache>();
    if (config_.enableTexMirrorLayout)
    {
        (void)nonIndexedTex_->Initialize(*device_, vram, vramSize);
    }

    // Q5-②：深度目标模块仅在 enableZ32Depth 开启时做能力探测；失败仅粘性关闭本模块
    depthTarget_ = std::make_unique<GSDx11DepthTarget>();
    if (config_.enableZ32Depth)
    {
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
        if (clutState_) clutState_->Reset();
        if (nonIndexedTex_) nonIndexedTex_->Reset();
        if (depthTarget_) depthTarget_->Reset();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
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
    // R6-D2 与 Q5-② 开关与就绪态透传至 hwEvaluate
    ctx.enableTexMirrorLayout = config_.enableTexMirrorLayout;
    ctx.nonIndexedTexReady = nonIndexedTex_ && nonIndexedTex_->Ready();
    ctx.enableZ32Depth = config_.enableZ32Depth;
    ctx.depthTargetReady = depthTarget_ && depthTarget_->Ready();
    ctx.supportsD24S8 = depthTarget_ && depthTarget_->Caps().supportsD24S8;

    const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
    ctx.hasZ = config_.enableZ32Depth ? (!gs.zbuf.zmask && ctxTest.ztst == 1u)
                                      : (gs.zbuf.zmask && ctxTest.ztst == 1u);
    ctx.fbp = gs.frame.fbp;
    ctx.fbw = gs.frame.fbw;
    ctx.psm = gs.frame.psm;
    ctx.zbp = gs.zbuf.zbp;
    ctx.zpsm = gs.zbuf.psm;
    ctx.scX0 = gs.scissor.x0;
    ctx.scX1 = gs.scissor.x1;
    ctx.scY0 = gs.scissor.y0;
    ctx.scY1 = gs.scissor.y1;
    ctx.batchColorPages = batchColorPages_;
    ctx.batchZPages = batchZPages_;
    if (vram_)
    {
        ctx.gpuColorPages = vram_->GpuColorPages();
        ctx.gpuZPages = vram_->GpuZPages();
    }
}

void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
{
    deviceLost_ = true;
    dxReady_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (depthTarget_) depthTarget_->Shutdown();
    if (nonIndexedTex_) nonIndexedTex_->Shutdown();
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->MarkLost(true, reason, 0);
}
```
- 落点 4：`Submit` 中（1）所有 `if (clutState_) clutState_->InvalidateVramCache();` 旁（含 `BeginTransfer` / `UploadImage` / `TextureFlush` / `ClearFramebuffer` / `WriteVram` / `FlushBatcherV2Locked` 回退处）同步追加：
```cpp
if (nonIndexedTex_) nonIndexedTex_->InvalidateVramCache();
if (depthTarget_) depthTarget_->InvalidateVramCache();
```
- 落点 5：`Submit` 中索引纹理预检 `if (st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm)) { ... }` 之后、入队 `pending_` 之前，插入非索引纹理预检；并将 `batchZPages_` 标脏片段替换为：
```cpp
    // R6-D2：非索引纹理入队前确保 hostVram 已排干在途异步回读，并预检解码槽就绪；
    // 失败仅粘性关闭本模块并回退本图元至 CPU，绝不触发整卡 OnDeviceLost。
    if (config_.enableTexMirrorLayout && st.prim.tme && !IsIndexedTexPsmBackend(gs.tex0.psm))
    {
        if (vram_ && vram_->HasInFlightPull())
        {
            FlushPending();
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("Submit direct-tex drain device lost");
        }
        const bool texOk = nonIndexedTex_ && nonIndexedTex_->Ready() &&
                           (nonIndexedTex_->EnsureTexSrv(gs.tex0, st.textureWidth, st.textureHeight,
                                                         static_cast<uint32_t>(vramWriteEpoch_)) != nullptr);
        if (!texOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("Submit direct-tex fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            clutMemoValid_ = false;
            if (clutState_) clutState_->InvalidateVramCache();
            if (nonIndexedTex_) nonIndexedTex_->InvalidateVramCache();
            if (depthTarget_) depthTarget_->InvalidateVramCache();
            return;
        }
    }
```
```cpp
    batchColorPages_.orWith(estimateColorPages(box));
    // Q5-②：enableZ32Depth 开启时，zmask==false（允许写深度）才真正写 Z 页，必须标脏 batchZPages_；
    // 默认关时保留既有分支。
    if (config_.enableZ32Depth ? !batch.state.context.zbuf.zmask : batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
```
- 落点 6：`BindAndDrawBatch` 完整替换（R6-D13 纪律：先解析 `directTexSrv` 再 `Alloc`；复用 `FillCbFromBatch`；绑 `t1`）：
```cpp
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
    const bool useDirectDecodedTex = config_.enableTexMirrorLayout && config_.enableTextureSampling &&
                                     st.prim.tme && !isIndexed;

    if (!config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        if (config_.enableTextureSampling && st.prim.tme && !isIndexed && !useDirectDecodedTex)
        {
            vram_->CopyTextureMirror();
        }
    }
    vram_->UnbindUav();

    const bool useFullBboxQuad = config_.enableEdgeCoverage;
    const uint32_t drawVertCount = useFullBboxQuad ? 4u : 3u;

    // R6-D13：在 ring Alloc 前完成 CLUT/索引纹理/非索引解码槽 SRV 解析，防止失败遗留 mapped 状态
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    ID3D11ShaderResourceView *directTexSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight,
                                                 static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }
    else if (useDirectDecodedTex)
    {
        if (!nonIndexedTex_ || !nonIndexedTex_->Ready()) return false;
        directTexSrv = nonIndexedTex_->EnsureTexSrv(gs.tex0, st.textureWidth, st.textureHeight,
                                                    static_cast<uint32_t>(vramWriteEpoch_));
        if (directTexSrv == nullptr) return false;
    }
    else if (config_.enableTextureSampling && !isIndexed)
    {
        directTexSrv = vram_->TexSrv();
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
                    useDirectDecodedTex, config_.enableSwizzleC16, config_.enableSwizzleZ32,
                    config_.enableZ32Depth);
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

    // 绑定 t0(CLUT R32_UINT)、t1(非索引解码 Texture2D 或基线镜像)、t2(索引纹理 R8_UINT)
    ID3D11ShaderResourceView *srvs[4] = {clutSrv, directTexSrv, idxSrv, nullptr};
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor,
                             item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(drawVertCount, 0u);

    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}
```
- 落点 7：`BindAndDrawGroup` 中 `gClutSrv` / `gIdxSrv` 解析与 `srvs[4]`、`FillCbFromBatch` 调用同步按相同规则更新：
```cpp
    const bool gUseDirectDecodedTex = config_.enableTexMirrorLayout && config_.enableTextureSampling &&
                                      gSt.prim.tme && !gIsIndexed;
    ID3D11ShaderResourceView *gDirectTexSrv = nullptr;
    if (gUseDirectDecodedTex)
    {
        if (!nonIndexedTex_ || !nonIndexedTex_->Ready()) return false;
        gDirectTexSrv = nonIndexedTex_->EnsureTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight,
                                                     static_cast<uint32_t>(vramWriteEpoch_));
        if (gDirectTexSrv == nullptr) return false;
    }
    else if (config_.enableTextureSampling && !gIsIndexed)
    {
        gDirectTexSrv = vram_->TexSrv();
    }
    // ...
    ID3D11ShaderResourceView *srvs[4] = {gClutSrv, gDirectTexSrv, gIdxSrv, nullptr};
    // ... 两处 FillCbFromBatch 调用末位参数均改为：
    // FillCbFromBatch(cb, ..., gIsIndexed, <edgeCov>, gUseDirectDecodedTex,
    //                 config_.enableSwizzleC16, config_.enableSwizzleZ32, config_.enableZ32Depth);
```

#### 补丁 5：`ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl`
- 落点：`psMain` 之前新增 `DsToUint32`，并替换 `psMain` 内 `uint zv = ...` 一行（解决 Z32 超 24 位尾数在 float32 相加时被截断的问题）：
```hlsl
// Q5-②：将 double-single (hi, lo) 精确转为 32-bit 无符号整数，避免 zd.x + zd.y 在 float32 下截断 >24-bit Z32 尾数
uint DsToUint32(float2 ds)
{
    float hiClamped = max(0.0f, ds.x);
    if (hiClamped >= 4294967295.0f) return 0xFFFFFFFFu;
    uint hiU = uint(hiClamped);
    float fracPart = (hiClamped - float(hiU)) + ds.y;
    int loI = int(floor(fracPart + 0.5f));
    if (loI < 0)
    {
        uint mag = uint(-loI);
        return (hiU > mag) ? (hiU - mag) : 0u;
    }
    uint addU = uint(loI);
    return (hiU > (0xFFFFFFFFu - addU)) ? 0xFFFFFFFFu : (hiU + addU);
}
```
在 `psMain` 中将：
```hlsl
    uint zv = uint(max(0.0f, (zd.x + zd.y) + 0.5f));
```
替换为：
```hlsl
    uint zv = DsToUint32(zd);
```

---

### ③ 无窗口离屏 compare 夹具（完整文件）

=== FILE: ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp ===
```cpp
// File: ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp
// Q5-③：无窗口离屏 compare 夹具（不依赖 raylib 窗口；支持真机 HD4400 或 PS2X_GS_DX11_WARP=1）。
// 同帧执行 CPU 黄金基线、DX11 默认关路径与 DX11 新路径（TEX_MIRROR_LAYOUT + Z32_DEPTH），
// 逐像素比对 256x256（65536 像素）颜色/深度、准入/回退计数与 FNV-1a 64-bit 哈希，输出 PASS/FAIL。
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "lib/gs/dx11/gs_dx11_depth_target.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kWidth = 256u;
constexpr uint32_t kHeight = 256u;
constexpr uint32_t kTotalPixels = kWidth * kHeight; // 65536

constexpr uint32_t kFbp0Pages = 0u;     // FBP0：页 0（256x256 CT32 占 4x8=32 页）
constexpr uint32_t kFbp1Pages = 32u;    // FBP1：页 32（验证多 FBP 切换）
constexpr uint32_t kZbpPages = 64u;     // ZBP：页 64（非零页基址，验证 zbp<<5 换算）
constexpr uint32_t kTexCt32Blk = 3072u; // 非索引纹理块基址（页 96）
constexpr uint32_t kTexIdxBlk = 3584u;  // 索引纹理块基址（页 112）
constexpr uint32_t kClut0Blk = 4096u;   // CLUT0（页 128）
constexpr uint32_t kClut1Blk = 4128u;   // CLUT1（页 129）

uint64_t Fnv1a64(uint64_t h, uint32_t v) noexcept
{
    h ^= static_cast<uint64_t>(v);
    return h * 1099511628211ull;
}

// 打包 TEST 寄存器：zte(bit16) | ztst(bits17..18) | date(bit14) | datm(bit15)
uint64_t PackTestReg(bool zte, uint8_t ztst, bool date = false, bool datm = false) noexcept
{
    return (date ? (1ull << 14u) : 0ull) |
           (datm ? (1ull << 15u) : 0ull) |
           (zte ? (1ull << 16u) : 0ull) |
           (static_cast<uint64_t>(ztst & 3u) << 17u);
}

// 打包 ALPHA 寄存器：a(0..1) | b(2..3) | c(4..5) | d(6..7) | fix(32..39)
uint64_t PackAlphaReg(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint8_t fix) noexcept
{
    return static_cast<uint64_t>(a & 3u) |
           (static_cast<uint64_t>(b & 3u) << 2u) |
           (static_cast<uint64_t>(c & 3u) << 4u) |
           (static_cast<uint64_t>(d & 3u) << 6u) |
           (static_cast<uint64_t>(fix) << 32u);
}

GSPrimitiveBatch MakeBaseTri(uint32_t fbpPages, uint32_t zbpPages, uint8_t zpsm, bool zmask,
                             float x0, float y0, double z0,
                             float x1, float y1, double z1,
                             float x2, float y2, double z2) noexcept
{
    GSPrimitiveBatch b{};
    b.vertexCount = 3u;
    b.state.prim.type = GS_PRIM_TRIANGLE;
    b.state.prim.iip = true;
    b.state.prim.tme = false;
    b.state.prim.abe = false;
    b.state.prim.fst = true;
    b.state.colclamp = 1u; // CLAMP 模式

    auto &gs = b.state.context;
    gs.frame.fbp = fbpPages;
    gs.frame.fbw = 4u; // 4 * 64 = 256px
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;

    gs.zbuf.zbp = zbpPages;
    gs.zbuf.psm = zpsm;
    gs.zbuf.zmask = zmask;

    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kWidth - 1u;
    gs.scissor.y1 = kHeight - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.test = PackTestReg(/*zte=*/true, /*ztst=*/1u); // ALWAYS
    gs.alpha = PackAlphaReg(0u, 2u, 2u, 1u, 0x40u);   // (Cs - 0)*FIX/128 + Cd

    b.vertices[0] = GSVertex{x0, y0, z0, 220u, 60u, 40u, 0x80u, 0.0f, 0.0f, 1.0f, 0u, 0u, 0u};
    b.vertices[1] = GSVertex{x1, y1, z1, 40u, 200u, 80u, 0x80u, 1.0f, 0.0f, 1.0f, 1024u, 0u, 0u};
    b.vertices[2] = GSVertex{x2, y2, z2, 50u, 90u, 230u, 0x80u, 0.0f, 1.0f, 1.0f, 0u, 1024u, 0u};
    return b;
}

// 预填合成纹理与两套 CLUT 至后端 VRAM（统一通过 WriteVram 走 swizzle）
void SeedSyntheticTextures(GSRasterBackend &be)
{
    // 1. 64x64 CT32 棋盘渐变纹理
    for (uint32_t y = 0u; y < 64u; ++y)
    {
        for (uint32_t x = 0u; x < 64u; ++x)
        {
            const uint32_t r = (x * 4u) & 0xFFu;
            const uint32_t g = (y * 4u) & 0xFFu;
            const uint32_t b = (((x ^ y) & 8u) != 0u) ? 210u : 45u;
            const uint32_t a = 0x80u;
            be.WriteVram(GS_PSM_CT32, kTexCt32Blk, 1u, x, y, r | (g << 8u) | (b << 16u) | (a << 24u));
        }
    }

    // 2. 32x32 CT16 纹理（高位 A=0/1 交替，验证 TEXA ta0/ta1 切换不串槽）
    for (uint32_t y = 0u; y < 32u; ++y)
    {
        for (uint32_t x = 0u; x < 32u; ++x)
        {
            const uint32_t r5 = (x & 31u);
            const uint32_t g5 = (y & 31u);
            const uint32_t b5 = ((x + y) & 31u);
            const uint32_t a1 = ((x + y) & 1u);
            const uint32_t p16 = r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
            be.WriteVram(GS_PSM_CT16, kTexCt32Blk + 64u, 1u, x, y, p16);
        }
    }

    // 3. 32x32 T8 索引纹理 + 两套不同 CLUT（CT32 16x16）
    for (uint32_t y = 0u; y < 32u; ++y)
    {
        for (uint32_t x = 0u; x < 32u; ++x)
        {
            be.WriteVram(GS_PSM_T8, kTexIdxBlk, 1u, x, y, (x + y * 3u) & 0xFFu);
        }
    }
    for (uint32_t cy = 0u; cy < 16u; ++cy)
    {
        for (uint32_t cx = 0u; cx < 16u; ++cx)
        {
            const uint32_t i = cy * 16u + cx;
            be.WriteVram(GS_PSM_CT32, kClut0Blk, 1u, cx, cy, (i & 0xFFu) | ((255u - i) << 8u) | (0x60u << 16u) | (0x80u << 24u));
            be.WriteVram(GS_PSM_CT32, kClut1Blk, 1u, cx, cy, ((255u - i) & 0xFFu) | (0x30u << 8u) | (i << 16u) | (0x80u << 24u));
        }
    }
    be.TextureFlush();
}

struct CaseResult
{
    const char *name = "";
    uint32_t colorDiff = 0u;
    uint32_t depthDiff = 0u;
    uint64_t refColorHash = 0ull;
    uint64_t tstColorHash = 0ull;
    uint64_t refDepthHash = 0ull;
    uint64_t tstDepthHash = 0ull;
    uint64_t accepted = 0ull;
    uint64_t fallback = 0ull;
    bool pass = false;
};

template <typename Fn>
CaseResult RunCompareCase(const char *name, const GSDx11Config &dxCfg, uint32_t checkFbpPages,
                          uint32_t checkZbpPages, uint8_t checkZPsm, bool checkDepth, Fn &&emitPrims)
{
    std::vector<uint8_t> cpuVram(kVramBytes, 0u);
    std::vector<uint8_t> dxVram(kVramBytes, 0u);

    GSCpuBackend cpu;
    cpu.Initialize(cpuVram.data(), kVramBytes);

    GSDx11Backend dx(dxCfg);
    dx.Initialize(dxVram.data(), kVramBytes);

    GSContext clearCtx{};
    clearCtx.frame.fbp = checkFbpPages;
    clearCtx.frame.fbw = 4u;
    clearCtx.frame.psm = GS_PSM_CT32;
    clearCtx.scissor.x1 = kWidth - 1u;
    clearCtx.scissor.y1 = kHeight - 1u;
    cpu.ClearFramebuffer(clearCtx, 0x80102030u);
    dx.ClearFramebuffer(clearCtx, 0x80102030u);

    SeedSyntheticTextures(cpu);
    SeedSyntheticTextures(dx);

    emitPrims(cpu);
    emitPrims(dx);

    cpu.Flush();
    cpu.Sync(GSSyncReason::Finish);
    dx.Flush();
    dx.Sync(GSSyncReason::Finish);

    CaseResult r{};
    r.name = name;
    r.refColorHash = 14695981039346656037ull;
    r.tstColorHash = 14695981039346656037ull;
    r.refDepthHash = 14695981039346656037ull;
    r.tstDepthHash = 14695981039346656037ull;

    const uint32_t fbBlocks = checkFbpPages << 5u;
    const uint32_t zbBlocks = checkZbpPages << 5u;
    for (uint32_t y = 0u; y < kHeight; ++y)
    {
        for (uint32_t x = 0u; x < kWidth; ++x)
        {
            const uint32_t rc = cpu.ReadVram(GS_PSM_CT32, fbBlocks, 4u, x, y);
            const uint32_t tc = dx.ReadVram(GS_PSM_CT32, fbBlocks, 4u, x, y);
            r.refColorHash = Fnv1a64(r.refColorHash, rc);
            r.tstColorHash = Fnv1a64(r.tstColorHash, tc);
            if (rc != tc) ++r.colorDiff;

            if (checkDepth)
            {
                const uint32_t rz = cpu.ReadVram(checkZPsm, zbBlocks, 4u, x, y);
                const uint32_t tz = dx.ReadVram(checkZPsm, zbBlocks, 4u, x, y);
                r.refDepthHash = Fnv1a64(r.refDepthHash, rz);
                r.tstDepthHash = Fnv1a64(r.tstDepthHash, tz);
                if (rz != tz) ++r.depthDiff;
            }
        }
    }

    r.accepted = dx.AcceptedCount();
    r.fallback = dx.FallbackCount();
    r.pass = (r.colorDiff == 0u) && (!checkDepth || r.depthDiff == 0u);
    return r;
}

void PrintResult(const CaseResult &r)
{
    std::printf("[%s] %-28s colorDiff=%u/%u depthDiff=%u/%u accepted=%llu fallback=%llu "
                "cHash=%016llx/%016llx zHash=%016llx/%016llx\n",
                r.pass ? "PASS" : "FAIL",
                r.name,
                r.colorDiff, kTotalPixels,
                r.depthDiff, kTotalPixels,
                static_cast<unsigned long long>(r.accepted),
                static_cast<unsigned long long>(r.fallback),
                static_cast<unsigned long long>(r.refColorHash),
                static_cast<unsigned long long>(r.tstColorHash),
                static_cast<unsigned long long>(r.refDepthHash),
                static_cast<unsigned long long>(r.tstDepthHash));
}
} // namespace

int main()
{
    // 0. 深度门控与 Z24/Z32 精度自检断言
    char errBuf[160]{};
    if (!GSDx11DepthTarget::RunSelfCheck(errBuf, sizeof(errBuf)))
    {
        std::printf("[FAIL] DepthTarget::RunSelfCheck: %s\n", errBuf);
        return 1;
    }
    std::printf("[PASS] DepthTarget::RunSelfCheck\n");

    const GSDx11Config envCfg = LoadGSDx11ConfigFromEnv();
    GSDx11Config baseCfg = envCfg;
    baseCfg.backend = GSDx11BackendChoice::Dx11;
    baseCfg.enableCompare = true;
    baseCfg.enableEdgeCoverage = true;
    baseCfg.enableTexMirrorLayout = false;
    baseCfg.enableZ32Depth = false;

    GSDx11Config newCfg = baseCfg;
    newCfg.enableTexMirrorLayout = true;
    newCfg.enableSwizzleC16 = true;
    newCfg.enableSwizzleZ32 = true;
    newCfg.enableZ32Depth = true;
    newCfg.enableClutSample = true;
    newCfg.hwBlendOpen = true;
    newCfg.sameStateBatching = true;

    bool allPass = true;

    // 1. 纯色 + ABE 混合（同帧含两个 FBP，验证状态切批）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t0 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                  16.0f, 16.0f, 1000.0, 220.0f, 32.0f, 1000.0, 48.0f, 224.0f, 1000.0);
            be.Submit(t0);
            auto t1 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                  40.0f, 40.0f, 2000.0, 240.0f, 120.0f, 2000.0, 60.0f, 240.0f, 2000.0);
            t1.state.prim.abe = true; // FIX 透明混合
            be.Submit(t1);
            // 切换 FBP1 后再切回，确认不污染 FBP0
            auto tOtherFb = MakeBaseTri(kFbp1Pages, kZbpPages, GS_PSM_Z32, true,
                                        10.0f, 10.0f, 500.0, 120.0f, 20.0f, 500.0, 20.0f, 120.0f, 500.0);
            be.Submit(tOtherFb);
        };
        const auto res = RunCompareCase("A_Solid_ABE_MultiFBP", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass;
    }

    // 2. B_Textured_CT32（R6-D2 核心验收：colorDiff -> 0）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                 20.0f, 20.0f, 1000.0, 236.0f, 24.0f, 1000.0, 28.0f, 232.0f, 1000.0);
            t.state.prim.tme = true;
            t.state.textureWidth = 64u;
            t.state.textureHeight = 64u;
            t.state.context.tex0.tbp0 = kTexCt32Blk;
            t.state.context.tex0.tbw = 1u;
            t.state.context.tex0.psm = GS_PSM_CT32;
            t.state.context.tex0.tw = 6u;
            t.state.context.tex0.th = 6u;
            t.state.context.tex0.tfx = 1u; // DECAL
            t.state.context.tex0.tcc = 1u;
            be.Submit(t);
        };
        const auto res = RunCompareCase("B_Textured_CT32", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass && (res.accepted > 0ull);
    }

    // 3. CT16 非索引纹理 + 两次不同 TEXA(ta0/ta1/aem)，验证槽键不含 ta0/ta1/aem 且逐像素 0 差异
    {
        auto emit = [](GSRasterBackend &be) {
            auto t0 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                  16.0f, 16.0f, 1000.0, 120.0f, 16.0f, 1000.0, 16.0f, 120.0f, 1000.0);
            t0.state.prim.tme = true;
            t0.state.textureWidth = 32u;
            t0.state.textureHeight = 32u;
            t0.state.context.tex0.tbp0 = kTexCt32Blk + 64u;
            t0.state.context.tex0.tbw = 1u;
            t0.state.context.tex0.psm = GS_PSM_CT16;
            t0.state.context.tex0.tfx = 1u;
            t0.state.context.tex0.tcc = 1u;
            t0.state.texa.ta0 = 0x20u;
            t0.state.texa.ta1 = 0x80u;
            t0.state.texa.aem = true;
            be.Submit(t0);

            auto t1 = t0;
            t1.vertices[0].x = 128.0f; t1.vertices[0].y = 128.0f;
            t1.vertices[1].x = 240.0f; t1.vertices[1].y = 128.0f;
            t1.vertices[2].x = 128.0f; t1.vertices[2].y = 240.0f;
            t1.state.texa.ta0 = 0x55u;
            t1.state.texa.ta1 = 0xAAu;
            t1.state.texa.aem = false;
            be.Submit(t1);
        };
        const auto res = RunCompareCase("C_Textured_CT16_TexaSwitch", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass;
    }

    // 4. T8 索引纹理切换两套 CLUT（验证独立 CLUT 槽与非索引槽互不串扰）
    {
        auto emit = [](GSRasterBackend &be) {
            GSTexClutReg tc{};
            tc.cbw = 1u;
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                 16.0f, 16.0f, 1000.0, 124.0f, 20.0f, 1000.0, 20.0f, 124.0f, 1000.0);
            t.state.prim.tme = true;
            t.state.textureWidth = 32u;
            t.state.textureHeight = 32u;
            t.state.context.tex0.tbp0 = kTexIdxBlk;
            t.state.context.tex0.tbw = 1u;
            t.state.context.tex0.psm = GS_PSM_T8;
            t.state.context.tex0.cbp = kClut0Blk;
            t.state.context.tex0.cpsm = GS_PSM_CT32;
            t.state.context.tex0.cld = 1u;
            t.state.context.tex0.tfx = 1u;
            t.state.context.tex0.tcc = 1u;
            be.LoadClut(t.state.context.tex0, tc);
            be.Submit(t);

            auto t2 = t;
            t2.vertices[0].x = 132.0f; t2.vertices[0].y = 132.0f;
            t2.vertices[1].x = 240.0f; t2.vertices[1].y = 136.0f;
            t2.vertices[2].x = 136.0f; t2.vertices[2].y = 240.0f;
            t2.state.context.tex0.cbp = kClut1Blk;
            be.LoadClut(t2.state.context.tex0, tc);
            be.Submit(t2);
        };
        const auto res = RunCompareCase("D_Indexed_T8_MultiClut", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass;
    }

    // 5. Z24 深度写（enableZ32Depth=1，zmask=false, ztst=1 ALWAYS）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z24, /*zmask=*/false,
                                 24.0f, 24.0f, 0x00123456, 224.0f, 24.0f, 0x00654321, 24.0f, 224.0f, 0x00ABCDEF);
            be.Submit(t);
        };
        const auto res = RunCompareCase("E_DepthWrite_Z24_Enabled", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z24, true, emit);
        PrintResult(res);
        allPass = allPass && res.pass && (res.accepted > 0ull);
    }

    // 6. Z32 超 24 位精确整数深度写（enableZ32Depth=1 vs 默认关基线）
    {
        auto emit = [](GSRasterBackend &be) {
            // 刻意选 > 2^24 的 32-bit 整数 Z，检验 DsToUint32 无 float32 截断
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                 24.0f, 24.0f, 0x01234567, 224.0f, 24.0f, 0x01234567, 24.0f, 224.0f, 0x01234567);
            be.Submit(t);
        };
        const auto resOn = RunCompareCase("F1_DepthWrite_Z32_Enabled", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOn);
        const auto resOff = RunCompareCase("F2_DepthWrite_Z32_DefaultOff", baseCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOff);
        // 默认关时必须回退 CPU（accepted==0 && fallback>0）且与基线逐像素一致
        allPass = allPass && resOn.pass && (resOn.accepted > 0ull) &&
                  resOff.pass && (resOff.accepted == 0ull) && (resOff.fallback > 0ull);
    }

    std::printf("Q5_COMPARE_OVERALL: %s\n", allPass ? "PASS" : "FAIL");
    return allPass ? 0 : 1;
}
```
WebChannel 会话已建立并关闭 (SID=qkFQV1...i5tQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_04af335cd83a982a requestId=r_0b4a7f7a2a216f4f responseId=rc_a083a4aaaaf5ed39
生成遥测: 出 24.0K tok · 解码 141.3 t/s (峰值 319) · 端到端 89.6 t/s · 首字 92.5s · 总 266.7s

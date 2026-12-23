生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补齐非索引纹理解码槽位并实现 DX11 深度写入
[Agent 状态] 添加 CT32 非索引纹理解码槽位管理
[Agent 状态] 实现 I_Z32 与 Z24 深度写路径
[Agent 状态] 配置纹理解码与深度测试开关
[Agent 状态] 执行离屏渲染验收与深度一致性测试
[思考] 解析代码编写HLSL着色器补丁
模型输出:
### 结论与裁决

#### ① `B_Textured_CT32` `colorDiff=800` 根因与非索引槽位方案
1. **根因定位**：
   - `gs_uav_common.hlsl` 将 `g_texTex` 声明为 `Texture2D : register(t1)`，而 `gs_dx11_backend.cpp`（`BindAndDrawBatch` / `BindAndDrawGroup` / `FlushBatcherV2Locked`）在 `enableTexMirrorLayout=1` 时仍把 `vram_->TexSrv()`（`ID3D11Buffer` 的 1D 原始 swizzle 缓冲区 SRV）绑到 `t1`。`Texture2D.Load(int3(x,y,0))` 采样 Buffer SRV 类型不匹配且未解 swizzle，导致采样结果为 0 或错位，`colorDiff=800`。
   - **寄存器槽位核对（以仓库现行 `gs_uav_common.hlsl` 为准）**：当前着色器实际布局为 `t0 = g_clutTex (R32_UINT)`、`t1 = g_texTex (R8G8B8A8_UNORM)`、`t2 = g_idxTex (R8_UINT)`。非索引路径绑定 `t1`（`t0=t2=nullptr`），索引路径绑定 `t0+t2`（`t1=nullptr`），两者严格互斥；**保持 `t1` 不改槽号**可确保 `PS2X_DX11_TEX_MIRROR_LAYOUT=0` 基线与 V2 着色器零破坏。
2. **类设计取舍**：**独立新建 `GSDx11NonIndexedTex` 类**，不并入 `GSDx11ClutState`。
   - 理由：`GSDx11ClutState` 受 `enableClutSample` 门控并分配 `512×clutSlots` 环形 CLUT 纹理；`GSDx11NonIndexedTex` 受 `enableTexMirrorLayout` 门控。独立拆分可保证 `enableTexMirrorLayout=0` 时零分配、零上传、零绑定；且 `R8G8B8A8_UNORM` 探测或创建失败时仅本模块粘性回退，不污染 CLUT 状态，也不触发整卡 `OnDeviceLost`。
3. **键与内存上限口径**：
   - 槽位键 `(tbp0, tbw, psm, width, height, vramWriteEpoch)`。`ta0/ta1/aem` 与 `clutEpoch` **不纳入解码纹理键**：`gs_uav_ps.hlsl` 的 `ApplyNonIndexedTexAlpha` 在 PS 内实时按 `g_alphaState.z`/`FLAG_AEM` 展开 Alpha，非索引纹理不查 CLUT，剔除它们可避免仅改 `TEXA`/CLUT 时重复 CPU 解码与上传（合批拆分仍由 `DrawStateSig` 的 `texaPack`/`aem` 保证）。
   - 容量上限：`kCacheCapacity = 16` 槽 + 软字节上限 `kMaxCacheBytes = 32 MiB`（单槽最大 PS2 纹理 `1024×1024×4B = 4 MiB`，最坏 16 槽物理封顶 64 MiB，32 MiB 软上限在 12GB DDR3-1333 UMA 下占比 `<0.3%`）。复用 `scratchRgba8_` 避免热路径堆分配。
   - **渲染到纹理（RTT）别名一致性**：条目记录 `coveredPages`；GPU 写入后按页集精准失效（保留底层 `Texture2D` 物理分配供复用），解码前若 `vram_->GpuColorPages()/GpuZPages()/InFlightPages()` 与 `texPages` 相交则先 `PullGpuMasked(texPages)` 再解码。开启 `enableTexMirrorLayout=1` 时非索引路径不再走 `vram_->TexSrv()`，可跳过不必要的 4 MiB 整块 `CopyTextureMirror()`。

#### ② `I_Z32` / `Z24` DX 深度写可行性裁决与最小路径
1. **HD 4400 硬件能力与精度裁决**：
   - Intel HD 4400（D3D11 FL11.0）支持 `R24G8_TYPELESS`（`D24_UNORM_S8_UINT` DSV + `R24_UNORM_X8_TYPELESS` SRV）与 `R32_TYPELESS`（`D32_FLOAT` DSV + `R32_FLOAT` SRV），启动时经 `CheckFormatSupport` 探测，不支持即粘性回退 CPU。
   - **精度裁决**：
     - **`PSM_Z24`**：24 位无符号整数（`0..0x00FFFFFF`）与 `D24_UNORM_S8_UINT`（低 24 位无符号定点数）为 1:1 精确映射，**可用 DSV 纹理无损承接**。
     - **`PSM_Z32`**：32 位无符号整数（`0..0xFFFFFFFF`）而 `D32_FLOAT` 仅有 24 位尾数，高于 `2^24` 会丢低 8 位，**无法在 `D32_FLOAT` DSV 上实现 `diff=0/65536`**。
   - **架构裁决（双层最小路径）**：
     - **M1 UAV 路径（默认模式，精确主路径）**：`gs_uav_ps.hlsl` 已具备双单精度 Z 插值（48 位尾数）、精确 32/24 位整数 Z 测（`ztst=0/1/2/3`）、`AddrZ32Swizzle` 与 `g_zInfo.w==0` 写回。此前 `I_Z32` 走 CPU 回退由 **3 个实际缺口** 导致：
       1. `hwEvaluate` 拦截了 `!gs.zbuf.zmask || test.ztst != 1u`；
       2. **已有 Bug**：`FillCbFromBatch` / `BindAndDrawBatch` 将页单位 `gs.zbuf.zbp` 直接写入 `cb.zInfo[0]`，而 `AddrZ32Swizzle` 按块单位（`baseBlocks >> 5`）解析，导致非零 `zbp` 错写到页 0；
       3. **已有 Bug**：`Submit()` 第 378 行 `if (batch.state.context.zbuf.zmask) batchZPages_.orWith(...)` 极性写反（`zmask==false` 才是允许写深度），导致写入的 Z 页未标脏、不会 `PullGpu` 回拷。
     - **HW_RT / DSV 路径（`GSDx11DepthTarget` 最小路径）**：按 `(zbp, fbw, zpsm)` 维护 DSV+SRV 深度槽并接入 `OMSetDepthStencilState(GetDepthState(mapDepthFunc(ztst), !zmask))` 与 staging 回读边界。遵循反深度硬约束：**反深度归一化未完成前，DSV 路径仅放行 `PSM_Z24` 且 `ztst==1(ALWAYS)`**，`PSM_Z32`（浮点截断）与 `GEQUAL/GREATER` 一律回退 CPU；`zte==0` 与 `date==1`（含 `datm`）两路径均保守回退 CPU。
2. **开关**：`PS2X_DX11_Z32_DEPTH`（`config_.enableZ32Depth`，默认 `false`/`0`）。关时 eval 门、`zbp` 传递、`batchZPages_` 标记与基线逐项一致。

---

### ① 非索引解码纹理槽位（完整新文件）

=== FILE: src/lib/gs/dx11/gs_dx11_non_indexed_tex.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h
// R6-D2：非索引颜色纹理（CT32/CT24/CT16/CT16S）解码槽位管理。
// 参照 GSDx11ClutState 索引纹理缓存范式：
// 1) 由 hostVram 经 GSMem::ReadCT32/CT24/CT16/CT16S 解 swizzle 为行优先 R8G8B8A8_UNORM；
// 2) 固定上限 16 槽 + 32 MiB 软内存上限，LRU 淘汰；复用的大槽通过 UpdateSubresource 子矩形上传；
// 3) 资源/格式失败仅粘性关闭本模块（回退基线/CPU），不触发整卡 OnDeviceLost。
#pragma once

#include "runtime/gs/dx11/gs_dx11_pages.h"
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
    uint64_t uploads = 0ull;
    uint64_t evictions = 0ull;
    uint64_t pageInvalidations = 0ull;
    uint64_t fullInvalidations = 0ull;
    uint64_t allocBytes = 0ull;
};

class GSDx11NonIndexedTex
{
public:
    static constexpr uint32_t kCacheCapacity = 16u;
    // 软内存上限 32 MiB（单张 PS2 最大 1024x1024 RGBA8 = 4 MiB；适配 12GB DDR3 UMA）
    static constexpr uint64_t kMaxCacheBytes = 32ull * 1024ull * 1024ull;
    static constexpr uint32_t kMaxTexDim = 1024u;

    GSDx11NonIndexedTex() noexcept = default;
    ~GSDx11NonIndexedTex() { Shutdown(); }

    GSDx11NonIndexedTex(const GSDx11NonIndexedTex &) = delete;
    GSDx11NonIndexedTex &operator=(const GSDx11NonIndexedTex &) = delete;

    // 探测 R8G8B8A8_UNORM 的 TEXTURE2D + SHADER_LOAD + SHADER_SAMPLE 能力。
    // 失败仅置 stickyFallback_=true，不触发整卡设备丢失。
    bool Initialize(GSDx11Device &device, const uint8_t *hostVram, uint32_t vramSize) noexcept;
    void Shutdown() noexcept;
    void Reset() noexcept;

    bool Ready() const noexcept { return ready_ && !stickyFallback_; }
    const char *LastError() const noexcept { return lastError_; }
    const GSDx11NonIndexedTexStats &Stats() const noexcept { return stats_; }

    static bool IsSupportedPsm(uint8_t psm) noexcept;
    // 计算给定非索引纹理覆盖的 VRAM 物理页集合（tbp0 已是 256B 块单位）
    static GSDx11PageSet ComputeCoveredPages(const GSTex0Reg &tex0, uint16_t width, uint16_t height) noexcept;

    // Host->Local / WriteVram / ClearFramebuffer / TextureFlush 时全量失效（保留底层纹理以便复用）
    void InvalidateAll() noexcept;
    // GPU 写回颜色/深度脏页后，按页集精准失效存在地址别名的纹理槽位
    void InvalidatePages(const GSDx11PageSet &writtenPages) noexcept;

    // 获取或解码上传 (tbp0, tbw, psm, w, h, vramWriteEpoch) 对应的 R8G8B8A8_UNORM SRV（绑至 t1）。
    // 返回 nullptr 表示参数不受支持或创建失败（调用方应回退基线/CPU）。
    ID3D11ShaderResourceView *EnsureTexSrv(const GSTex0Reg &tex0,
                                           uint16_t width,
                                           uint16_t height,
                                           uint32_t vramWriteEpoch) noexcept;

private:
    struct TexKey
    {
        uint32_t tbp0 = 0u;
        uint8_t tbw = 0u;
        uint8_t psm = 0u;
        uint16_t width = 0u;
        uint16_t height = 0u;
        uint32_t uploadedEpoch = 0u;

        bool operator==(const TexKey &o) const noexcept
        {
            return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm &&
                   width == o.width && height == o.height && uploadedEpoch == o.uploadedEpoch;
        }
    };

    struct TexEntry
    {
        bool valid = false;
        TexKey key{};
        uint64_t lastUseSeq = 0ull;
        uint16_t allocW = 0u;
        uint16_t allocH = 0u;
        GSDx11PageSet coveredPages{};
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    void MarkStickyFallback(const char *reason) noexcept;
    void ReleaseEntryResources(TexEntry &entry) noexcept;
    void EnforceMemoryBudget(uint64_t incomingBytes, size_t protectedIdx) noexcept;
    void DecodeToScratchRgba8(const GSTex0Reg &tex0, uint32_t texW, uint32_t texH) noexcept;

    GSDx11Device *device_ = nullptr;
    const uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;

    bool ready_ = false;
    bool stickyFallback_ = false;
    char lastError_[160]{};

    std::array<TexEntry, kCacheCapacity> cache_{};
    // 复用解码行优先缓冲，避免每次上传在热路径反复堆分配
    std::vector<uint32_t> scratchRgba8_;
    uint64_t useSeq_ = 0ull;
    uint64_t totalAllocBytes_ = 0ull;
    GSDx11NonIndexedTexStats stats_{};
};
```

=== FILE: src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp
#include "gs_dx11_non_indexed_tex.h"

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>

bool GSDx11NonIndexedTex::IsSupportedPsm(uint8_t psm) noexcept
{
    const uint8_t masked = static_cast<uint8_t>(psm & 0x3Fu);
    return masked == GS_PSM_CT32 || masked == GS_PSM_CT24 ||
           masked == GS_PSM_CT16 || masked == GS_PSM_CT16S;
}

GSDx11PageSet GSDx11NonIndexedTex::ComputeCoveredPages(const GSTex0Reg &tex0,
                                                       uint16_t width,
                                                       uint16_t height) noexcept
{
    GSDx11PageSet pages{};
    if (width == 0u || height == 0u) return pages;
    const uint32_t bw = (tex0.tbw != 0u) ? tex0.tbw : 1u;
    const uint8_t psm = static_cast<uint8_t>(tex0.psm & 0x3Fu);
    const GSDx11Bbox box{0, 0, static_cast<int32_t>(width - 1u), static_cast<int32_t>(height - 1u)};
    // tex0.tbp0 已是 256B 块单位，直接传入页估计函数（切勿 <<5）
    return EstimateTargetPagesFast(tex0.tbp0, bw, psm, box);
}

void GSDx11NonIndexedTex::MarkStickyFallback(const char *reason) noexcept
{
    stickyFallback_ = true;
    ready_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "unknown");
}

bool GSDx11NonIndexedTex::Initialize(GSDx11Device &device,
                                     const uint8_t *hostVram,
                                     uint32_t vramSize) noexcept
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
        MarkStickyFallback("non-indexed tex init: device or hostVram not ready");
        return false;
    }

    // 能力探测：确认 HD4400 驱动支持 R8G8B8A8_UNORM 2D 纹理 + Load/Sample
    UINT support = 0u;
    const HRESULT hr = device.Device()->CheckFormatSupport(DXGI_FORMAT_R8G8B8A8_UNORM, &support);
    const UINT required = D3D11_FORMAT_SUPPORT_TEXTURE2D |
                          D3D11_FORMAT_SUPPORT_SHADER_LOAD |
                          D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
    if (FAILED(hr) || (support & required) != required)
    {
        MarkStickyFallback("non-indexed tex init: R8G8B8A8_UNORM format support missing");
        return false;
    }

    // 预留常用 256x256 解码 scratch（256 KiB），减少首帧抖动
    scratchRgba8_.reserve(256u * 256u);
    ready_ = true;
    return true;
}

void GSDx11NonIndexedTex::ReleaseEntryResources(TexEntry &entry) noexcept
{
    if (entry.tex)
    {
        const uint64_t bytes = static_cast<uint64_t>(entry.allocW) *
                               static_cast<uint64_t>(entry.allocH) * 4ull;
        totalAllocBytes_ = (totalAllocBytes_ >= bytes) ? (totalAllocBytes_ - bytes) : 0ull;
        stats_.allocBytes = totalAllocBytes_;
    }
    entry.srv.Reset();
    entry.tex.Reset();
    entry.allocW = 0u;
    entry.allocH = 0u;
    entry.valid = false;
    entry.coveredPages.clearAll();
}

void GSDx11NonIndexedTex::Shutdown() noexcept
{
    for (auto &e : cache_)
    {
        ReleaseEntryResources(e);
        e.lastUseSeq = 0ull;
        e.key = TexKey{};
    }
    scratchRgba8_.clear();
    scratchRgba8_.shrink_to_fit();
    totalAllocBytes_ = 0ull;
    stats_.allocBytes = 0ull;
    useSeq_ = 0ull;
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    ready_ = false;
}

void GSDx11NonIndexedTex::Reset() noexcept
{
    for (auto &e : cache_)
    {
        e.valid = false;
        e.coveredPages.clearAll();
        e.lastUseSeq = 0ull;
    }
    useSeq_ = 0ull;
    ++stats_.fullInvalidations;
}

void GSDx11NonIndexedTex::InvalidateAll() noexcept
{
    for (auto &e : cache_)
    {
        e.valid = false;
        e.coveredPages.clearAll();
    }
    ++stats_.fullInvalidations;
}

void GSDx11NonIndexedTex::InvalidatePages(const GSDx11PageSet &writtenPages) noexcept
{
    if (writtenPages.isEmpty()) return;
    for (auto &e : cache_)
    {
        if (e.valid && e.coveredPages.intersects(writtenPages))
        {
            // 仅标失效，保留 tex/srv 物理分配，下次重上传时直接 UpdateSubresource 复用
            e.valid = false;
            e.coveredPages.clearAll();
            ++stats_.pageInvalidations;
        }
    }
}

void GSDx11NonIndexedTex::EnforceMemoryBudget(uint64_t incomingBytes, size_t protectedIdx) noexcept
{
    while (totalAllocBytes_ + incomingBytes > kMaxCacheBytes)
    {
        size_t victim = kCacheCapacity;
        uint64_t oldestSeq = UINT64_MAX;
        for (size_t i = 0u; i < kCacheCapacity; ++i)
        {
            if (i == protectedIdx || !cache_[i].tex) continue;
            // 优先释放已失效槽，其次释放最久未用有效槽
            const uint64_t rank = cache_[i].valid ? cache_[i].lastUseSeq : 0ull;
            if (victim == kCacheCapacity || rank < oldestSeq)
            {
                oldestSeq = rank;
                victim = i;
            }
        }
        if (victim == kCacheCapacity) break;
        ReleaseEntryResources(cache_[victim]);
        ++stats_.evictions;
    }
}

void GSDx11NonIndexedTex::DecodeToScratchRgba8(const GSTex0Reg &tex0,
                                               uint32_t texW,
                                               uint32_t texH) noexcept
{
    scratchRgba8_.resize(static_cast<size_t>(texW) * static_cast<size_t>(texH));
    const uint32_t bp = tex0.tbp0;
    const uint32_t bw = (tex0.tbw != 0u) ? tex0.tbw : 1u;
    const uint8_t psm = static_cast<uint8_t>(tex0.psm & 0x3Fu);
    uint8_t *vramMut = const_cast<uint8_t *>(hostVram_);

    for (uint32_t y = 0u; y < texH; ++y)
    {
        uint32_t *dstRow = scratchRgba8_.data() + static_cast<size_t>(y) * texW;
        for (uint32_t x = 0u; x < texW; ++x)
        {
            uint32_t packed = 0u;
            switch (psm)
            {
            case GS_PSM_CT32:
                // 小端 R,G,B,A 字节序直接匹配 DXGI_FORMAT_R8G8B8A8_UNORM
                packed = GSMem::ReadCT32(vramMut, bp, bw, x, y);
                break;
            case GS_PSM_CT24:
                // 高 8 位 Alpha 由 PS ApplyNonIndexedTexAlpha 按当前 TEXA(ta0/aem) 实时展开
                packed = GSMem::ReadCT24(vramMut, bp, bw, x, y) & 0x00FFFFFFu;
                break;
            case GS_PSM_CT16:
            case GS_PSM_CT16S:
            {
                const uint32_t raw16 = (psm == GS_PSM_CT16)
                                           ? GSMem::ReadCT16(vramMut, bp, bw, x, y)
                                           : GSMem::ReadCT16S(vramMut, bp, bw, x, y);
                const uint32_t r = (raw16 & 0x1Fu) << 3u;
                const uint32_t g = ((raw16 >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw16 >> 10u) & 0x1Fu) << 3u;
                // bit15 展开为 0xFF/0x00，交由 PS 按 >=0x80 实时套用 ta1/ta0/aem
                const uint32_t a = ((raw16 >> 15u) & 1u) != 0u ? 0xFFu : 0x00u;
                packed = r | (g << 8u) | (b << 16u) | (a << 24u);
                break;
            }
            default:
                packed = 0u;
                break;
            }
            dstRow[x] = packed;
        }
    }
}

ID3D11ShaderResourceView *GSDx11NonIndexedTex::EnsureTexSrv(const GSTex0Reg &tex0,
                                                            uint16_t width,
                                                            uint16_t height,
                                                            uint32_t vramWriteEpoch) noexcept
{
    if (!Ready() || device_ == nullptr || !device_->Ready() || hostVram_ == nullptr)
        return nullptr;

    const uint8_t psm = static_cast<uint8_t>(tex0.psm & 0x3Fu);
    if (!IsSupportedPsm(psm) || width == 0u || height == 0u ||
        width > kMaxTexDim || height > kMaxTexDim)
    {
        return nullptr;
    }

    const TexKey key{
        tex0.tbp0,
        static_cast<uint8_t>((tex0.tbw != 0u) ? tex0.tbw : 1u),
        psm,
        width,
        height,
        vramWriteEpoch,
    };

    // 1. 命中查找
    for (auto &e : cache_)
    {
        if (e.valid && e.key == key && e.srv)
        {
            e.lastUseSeq = ++useSeq_;
            ++stats_.hits;
            return e.srv.Get();
        }
    }
    ++stats_.misses;

    // 2. 选择槽位：优先选失效且可直接复用的最小适配槽 -> 任意失效槽 -> LRU 最旧槽
    size_t slotIdx = kCacheCapacity;
    uint32_t bestArea = UINT32_MAX;
    const uint32_t reqArea = static_cast<uint32_t>(width) * static_cast<uint32_t>(height);
    for (size_t i = 0u; i < kCacheCapacity; ++i)
    {
        const auto &e = cache_[i];
        if (!e.valid && e.tex && e.allocW >= width && e.allocH >= height)
        {
            const uint32_t area = static_cast<uint32_t>(e.allocW) * static_cast<uint32_t>(e.allocH);
            if (area <= reqArea * 4u && area < bestArea)
            {
                bestArea = area;
                slotIdx = i;
            }
        }
    }
    if (slotIdx == kCacheCapacity)
    {
        for (size_t i = 0u; i < kCacheCapacity; ++i)
        {
            if (!cache_[i].valid)
            {
                slotIdx = i;
                break;
            }
        }
    }
    if (slotIdx == kCacheCapacity)
    {
        uint64_t oldest = UINT64_MAX;
        for (size_t i = 0u; i < kCacheCapacity; ++i)
        {
            if (cache_[i].lastUseSeq < oldest)
            {
                oldest = cache_[i].lastUseSeq;
                slotIdx = i;
            }
        }
        ++stats_.evictions;
    }

    TexEntry &slot = cache_[slotIdx];
    const uint32_t curArea = static_cast<uint32_t>(slot.allocW) * static_cast<uint32_t>(slot.allocH);
    // 尺寸不足或原有分配过大（>4 倍面积）时重建，防止小纹理长期占用大槽位
    const bool canReuseAlloc = slot.tex && slot.srv &&
                               slot.allocW >= width && slot.allocH >= height &&
                               curArea <= reqArea * 4u;
    if (!canReuseAlloc)
    {
        ReleaseEntryResources(slot);
        const uint64_t needBytes = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4ull;
        EnforceMemoryBudget(needBytes, slotIdx);

        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1u;
        td.ArraySize = 1u;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1u;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        HRESULT hr = device_->Device()->CreateTexture2D(&td, nullptr, slot.tex.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slot.tex)
        {
            MarkStickyFallback("non-indexed tex: CreateTexture2D failed");
            return nullptr;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MostDetailedMip = 0u;
        sd.Texture2D.MipLevels = 1u;

        hr = device_->Device()->CreateShaderResourceView(slot.tex.Get(), &sd, slot.srv.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slot.srv)
        {
            slot.tex.Reset();
            MarkStickyFallback("non-indexed tex: CreateShaderResourceView failed");
            return nullptr;
        }

        slot.allocW = width;
        slot.allocH = height;
        totalAllocBytes_ += needBytes;
        stats_.allocBytes = totalAllocBytes_;
    }

    // 3. CPU 经 GSMem 解 swizzle 并子矩形上传至 [0..width, 0..height]
    //    PS 端使用 Texture2D.Load 整数坐标，复用更大物理槽位不会产生 UV 缩放误差
    DecodeToScratchRgba8(tex0, width, height);

    D3D11_BOX dstBox{};
    dstBox.left = 0u;
    dstBox.top = 0u;
    dstBox.front = 0u;
    dstBox.right = width;
    dstBox.bottom = height;
    dstBox.back = 1u;
    device_->Context()->UpdateSubresource(slot.tex.Get(), 0u, &dstBox,
                                          scratchRgba8_.data(), width * 4u, 0u);

    slot.key = key;
    slot.coveredPages = ComputeCoveredPages(tex0, width, height);
    slot.lastUseSeq = ++useSeq_;
    slot.valid = true;
    ++stats_.uploads;
    return slot.srv.Get();
}
```

---

### ② I_Z32 / Z24 D3D11 深度纹理槽位（完整新文件）

=== FILE: src/lib/gs/dx11/gs_dx11_depth_target.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.h
// I_Z32 / Z24 D3D11 深度纹理槽位最小路径：
// - 能力探测 R24G8_TYPELESS (D24_UNORM_S8_UINT DSV + R24_UNORM_X8_TYPELESS SRV)
//   与 R32_TYPELESS (D32_FLOAT DSV + R32_FLOAT SRV)；
// - 按 (zbp, fbw, zpsm) 维护最多 8 个 LRU 深度槽，供 HW_RT / DSV 附着绑定与深度采样读回；
// - 精度边界：Z24 与 D24_UNORM 为 1:1 精确映射；Z32 在 D32_FLOAT 下超过 24 位尾数有损，
//   因此 M1 UAV 路径继续使用精确 32 位整数 UAV Z，DSV 路径默认仅承接 Z24（反深度未完成前仅 ALWAYS）。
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

    // 校验给定 zpsm 是否具备 DSV 硬件承接能力（Z24 需 D24S8；Z32 仅在显式允许有损 D32F 时返回 true）
    bool CanBindDsvForPsm(uint8_t zpsm, bool allowLossyD32F = false) const noexcept;

    // 按 (zbp, fbw, zpsm, width, height) 获取或创建深度槽（返回 DSV 与 SRV）
    bool AcquireSlot(uint32_t zbp, uint32_t fbw, uint8_t zpsm,
                     uint32_t width, uint32_t height,
                     GSDx11DepthSlotView &outView) noexcept;

    // 标记当前槽已被 GPU 写入深度（在 Sync/Present/ReadVram/CPU 回退前需回拷至 hostVram）
    void MarkSlotDirty(uint32_t zbp, uint32_t fbw, uint8_t zpsm, const GSDx11PageSet &pages) noexcept;

    // 使用 D3D11 ClearDepthStencilView 清空指定深度槽（zVal 为 PS2 整数深度值）
    bool ClearSlot(uint32_t zbp, uint32_t fbw, uint8_t zpsm, uint32_t zVal) noexcept;

    // 将全部 GPU 脏深度槽经 staging 回读并经 GSMem::WriteZ24/WriteZ32 写回 hostVram
    bool ReadbackAllDirtyToHostVram(GSDx11PageSet &outWrittenPages) noexcept;

    // Host 改写 VRAM 时使未脏槽失效（脏槽需先调用 ReadbackAllDirtyToHostVram）
    void InvalidateAll() noexcept;

private:
WebChannel 会话已建立并关闭 (SID=rH-9pu...1fIw)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_540d0cbbe02e8b2e requestId=r_ba2f28f3bf5cc846 responseId=rc_a51c967193824f02
生成遥测: 出 7.0K tok · 解码 49.8 t/s (峰值 1426) · 端到端 25.5 t/s · 首字 111.9s · 总 271.2s

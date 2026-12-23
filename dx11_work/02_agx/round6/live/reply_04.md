生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 实现基于脏页的纹理增量同步以优化带宽消耗
[Agent 状态] 更新 GSDx11Vram 镜像同步逻辑与页换算
[Agent 状态] 配置增量镜像开关并集成到渲染流水线
[Agent 状态] 验证纹理镜像在全量与增量模式下的正确性
[思考] 编写适用于 Direct3D 11 的 C++20 代码补丁
模型输出:
### 裁决要点

- **增量 vs 全量判定**：`gpuBuf_` 与 `texBuf_` 均为 4 MiB 1D `StructuredBuffer<uint>`（4 B 步长），拷贝期与 PSM 布局无关。开启 `PS2X_DX11_INCREMENTAL_MIRROR=1` 时，将 `mirrorDirty_` 中**字节相邻的连续 8 KiB 物理页**合并为段，逐段执行 `CopySubresourceRegion(texBuf_, 0, startByte, 0, 0, gpuBuf_, 0, &srcBox)`；命中以下任一条件立即回退整块 `CopyResource(texBuf_, gpuBuf_)`：开关关闭（默认 `0`）、`mirrorNeedsFullSync_ == true`、`forceFull == true`、脏页占比 $\ge 75\%$（`dirtyPages * 4 >= maxPages * 3`）、连续段数 $> 32$（`kMaxMirrorIncrementalRuns`）、或任意段出现 `startByte >= endByte` / 非 4 B 对齐 / 越过 `alignedSize_`。
- **页集取舍（独立 `mirrorDirty_` + `mirrorNeedsFullSync_`）**：绝不复用 `hostNewer_`（`PushGpu` 上传后即清）或 `gpuColor_`/`gpuZ_`（`PullGpu`/`PullGpuAsync` 入队回读后即清）。`PushGpu()` 与 GPU Draw（`NoteGpuWrites`）分别向 `mirrorDirty_` 做位或并入；回读路径绝不触碰 `mirrorDirty_`；`CopyTextureMirror()` 仅清 `mirrorDirty_`。无非索引纹理图元（`t1` 不绑定）的批次在增量模式下直接跳过镜像同步并保留 `mirrorDirty_`。
- **物理页口径校正**：按仓库 `gs_dx11_pages.h` 真值，PS2 GS 中 **256 B 是 1 Block（块）**，**1 Page（页）= 32 Blocks = 8192 B**（`kGSDx11PageBytes = 8192u`，`kGSDx11PageShift = 13u`，共 512 页 = 4 MiB）。同时修正 `T8H` / `T4HL` / `T4HH` 的物理页几何为 `64×32`（与 `CT32` 共用 32-bit 页高位通道，而非 `T8`/`T4` 的 `128×64`/`128×128`）。
- **屏障与并发口径**：所有外部接口均在 `GSDx11Backend::mtx_`（`std::recursive_mutex`）保护下串行入队 D3D11 ImmediateContext；`CopyTextureMirror()` 拷贝前经 `UnbindUav()` 同步解绑 `u0` 与 `t0/t1`，确保在 `Draw` 绑定 `t1=texSrv_` 前完成拷贝，且与 Q1 双 staging 槽异步回读对 `gpuBuf_` 均为只读操作，互不冲突。

---

### ① 页→矩形换算与增量拷贝

**结论**：
- 1D `StructuredBuffer<uint>` 增量镜像直接在 `GSDx11PageSet`（512 位 × 8 KiB）上扫描连续置位页，仅当物理页号相邻（`p` 与 `p+1` 均脏，字节区间首尾紧接）时合并为一个 `MirrorByteRange{startByte, endByte}`，以 `D3D11_BOX{startByte, 0, 0, endByte, 1, 1}` 和 `DstX = startByte` 调用 `CopySubresourceRegion`。
- 公开入口沿用 `GSDx11Vram::CopyTextureMirror(bool forceFull = false)`（零参默认兼容既有调用点），内部拆分为 `buildMirrorCopyRuns()`（页→字节段换算与连续段合并）、`updateMirrorIncremental()`（逐段 `CopySubresourceRegion`）及全量 `CopyResource` 三条路径。
- 像素矩形↔页换算 helper（`GetPsmPageGeometry` / `PageToPixelRect`）落地在 `gs_dx11_pages_estimate.h`，覆盖 `CT32`/`CT24`/`Z32`/`Z24`（`64×32`）、`CT16`/`CT16S`/`Z16`/`Z16S`（`64×64`）、`T8`（`128×64`）、`T4`（`128×128`）以及 `T8H`/`T4HL`/`T4HH`（`64×32`）。

#### 配置字段与环境变量读取补丁

**落点 1**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`，在 `struct GSDx11Config` 成员末尾（如 `enableSwizzleZ32` 之后）追加字段：

```cpp
    // R6-D5：DX11 纹理镜像增量同步开关（env: PS2X_DX11_INCREMENTAL_MIRROR，默认 false 沿用整块 CopyResource）
    bool incrementalTextureMirror = false;
```

**落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`，在 `LoadGSDx11ConfigFromEnv()` 读取其余 `PS2X_DX11_*` 布尔开关处追加：

```cpp
    // R6-D5：默认 0（false），关闭时保持每次 flush 整块 CopyResource(texBuf_, gpuBuf_) 零改动
    cfg.incrementalTextureMirror = ReadEnvBool("PS2X_DX11_INCREMENTAL_MIRROR", false);
```

*(若 `gs_dx11_config.cpp` 中既有 env 解析辅助函数名为 `ParseEnvBool` / `EnvFlag` 等，直接复用同一函数签名即可。)*

#### 页→像素矩形换算 Helper 补丁

**落点**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h`，在文件末尾（命名空间或 `EstimateTargetPagesFast` 之后）追加完整 helper：

```cpp
struct GSDx11PsmPageGeom
{
    uint32_t pageW = 64u;   // 单页（8192B = 32 blocks）像素宽
    uint32_t pageH = 32u;   // 单页像素高
    uint32_t blockW = 8u;   // 单块（256B）像素宽
    uint32_t blockH = 8u;   // 单块像素高
    uint32_t bitsPerPx = 32u;
};

struct GSDx11PixelRect
{
    uint32_t x0 = 0u; // 含
    uint32_t y0 = 0u; // 含
    uint32_t x1 = 0u; // 不含
    uint32_t y1 = 0u; // 不含
};

// R6-D5：按 PS2 GS 物理页（1 页 = 32 块 × 256B = 8192B）返回各 PSM 的页宽/行高几何。
// 注：T8H/T4HL/T4HH 硬件复用 32-bit CT32 高位通道，物理页尺寸为 64×32 而非 128×64/128×128。
inline constexpr GSDx11PsmPageGeom GetPsmPageGeometry(uint32_t psm) noexcept
{
    switch (psm & 0x3Fu)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
    case GS_PSM_T8H:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return GSDx11PsmPageGeom{64u, 32u, 8u, 8u, 32u};
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return GSDx11PsmPageGeom{64u, 64u, 16u, 8u, 16u};
    case GS_PSM_T8:
        return GSDx11PsmPageGeom{128u, 64u, 16u, 16u, 8u};
    case GS_PSM_T4:
        return GSDx11PsmPageGeom{128u, 128u, 32u, 16u, 4u};
    default:
        // 未知 PSM 按最保守 32-bit 物理页（64×32）处理
        return GSDx11PsmPageGeom{64u, 32u, 8u, 8u, 32u};
    }
}

// R6-D5：将单个物理页号（0..511，每页 8192B）换算为给定基址（单位：256B 块）与缓冲宽（单位：64px）下的像素矩形。
inline constexpr GSDx11PixelRect PageToPixelRect(uint32_t page, uint32_t baseBlocks,
                                                 uint32_t bw64, uint32_t psm) noexcept
{
    const GSDx11PsmPageGeom geom = GetPsmPageGeometry(psm);
    const uint32_t basePage = (baseBlocks >> 5u) & (kGSDx11PageCount - 1u);
    const uint32_t relPage = (page - basePage) & (kGSDx11PageCount - 1u);
    // bw64 单位为 64 像素；对 T8/T4（pageW=128）向上取整避免奇数 bw 少算最右页
    const uint32_t stridePx = (bw64 == 0u ? 1u : bw64) * 64u;
    const uint32_t stridePages = (stridePx + geom.pageW - 1u) / geom.pageW;
    const uint32_t pageCol = relPage % stridePages;
    const uint32_t pageRow = relPage / stridePages;
    return GSDx11PixelRect{
        pageCol * geom.pageW,
        pageRow * geom.pageH,
        (pageCol + 1u) * geom.pageW,
        (pageRow + 1u) * geom.pageH,
    };
}
```

#### 完整文件：`gs_dx11_vram.h` 与 `gs_dx11_vram.cpp`（在 HEAD Q1 双 staging + R6-D3 swizzle 基础上完整合入 R6-D5）

=== FILE: src/lib/gs/dx11/gs_dx11_vram.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
// 基于 HEAD（Q1 双 staging + 双 D3D11_QUERY_EVENT 异步回读 + R6-D3 swizzle 开关）
// R6-D5：新增独立 mirrorDirty_ / mirrorNeedsFullSync_ 与增量纹理镜像同步
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11_1.h>
#include <vector>
#include <wrl/client.h>

struct GSDx11VramStats
{
    uint64_t pushCalls = 0ull;
    uint64_t pullCalls = 0ull;
    uint64_t pushPages = 0ull;
    uint64_t pullPages = 0ull;
    // Q1：异步回读诊断计数（供 smoke 自检与性能观测）
    uint64_t asyncSubmitCalls = 0ull;
    uint64_t asyncHarvestCalls = 0ull;
    uint64_t asyncPendingSkips = 0ull;
    uint64_t asyncBusySkips = 0ull;
    // R6-D5：纹理镜像同步诊断计数（验证首帧全量、增量命中、空跳过与段数）
    uint64_t mirrorFullCopies = 0ull;
    uint64_t mirrorIncrCopies = 0ull;
    uint64_t mirrorSkipped = 0ull;
    uint64_t mirrorCopiedPages = 0ull;
    uint64_t mirrorCopyRegions = 0ull;
};

class GSDx11Vram
{
public:
    static constexpr uint32_t kStagingSlotCount = 2u;
    // R6-D5：单次增量同步允许的最大连续段数；超过时回退整块 CopyResource 避免驱动提交开销反超
    static constexpr uint32_t kMaxMirrorIncrementalRuns = 32u;

    GSDx11Vram() = default;
    ~GSDx11Vram();

    GSDx11Vram(const GSDx11Vram &) = delete;
    GSDx11Vram &operator=(const GSDx11Vram &) = delete;

    bool Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device) noexcept;
    void Reset() noexcept;
    void Shutdown() noexcept;

    // R6-D3：注入 CT16/C16S 与 Z32/Z24 swizzle 地址开关（默认 false，旧线性占位零改动）
    void SetSwizzleFlags(bool enableSwizzleC16, bool enableSwizzleZ32) noexcept;
    // R6-D5：注入增量纹理镜像开关（默认 false，关时沿用整块 CopyResource）
    void SetIncrementalMirror(bool enable) noexcept;
    bool IncrementalMirrorEnabled() const noexcept { return incrementalMirror_; }

    // R6-D5：强制失效纹理镜像（Reset / 设备丢失恢复 / HW_RT 跨路径全量交接使用）
    void InvalidateTextureMirror() noexcept;
    // R6-D5：统一记录 GPU 写入脏页，同时并入回读页集（gpuColor_/gpuZ_）与镜像脏页集（mirrorDirty_）
    void NoteGpuWrites(const GSDx11PageSet &colorPages, const GSDx11PageSet &zPages) noexcept;

    GSDx11PageSet &HostNewer() noexcept { return hostNewer_; }
    const GSDx11PageSet &HostNewer() const noexcept { return hostNewer_; }
    GSDx11PageSet &GpuColorPages() noexcept { return gpuColor_; }
    const GSDx11PageSet &GpuColorPages() const noexcept { return gpuColor_; }
    GSDx11PageSet &GpuZPages() noexcept { return gpuZ_; }
    const GSDx11PageSet &GpuZPages() const noexcept { return gpuZ_; }
    const GSDx11PageSet &MirrorDirtyPages() const noexcept { return mirrorDirty_; }
    bool MirrorNeedsFullSync() const noexcept { return mirrorNeedsFullSync_; }

    void PushGpu() noexcept;
    // 强制同步回拷：先同步收割全部 in-flight 异步槽，再同步回拷剩余脏页。
    void PullGpu() noexcept { pullGpuInternal(nullptr); }
    // P1-5：只回拷 dirty ∩ mask 的页集（同步）；mask 为空指针表示整块脏页。
    void PullGpuMasked(const GSDx11PageSet &mask) noexcept { pullGpuInternal(&mask); }
    // Q1：非阻塞异步回拷（仅 Present 显示路径使用）；返回本次是否有已就绪槽落盘到 hostVram_。
    bool PullGpuAsync() noexcept { return pullGpuAsyncInternal(nullptr); }
    bool PullGpuMaskedAsync(const GSDx11PageSet &mask) noexcept { return pullGpuAsyncInternal(&mask); }
    // Q1：显式查询是否仍有未收割的异步回拷槽（锁内调用）。
    bool HasInFlightPull() const noexcept;
    // R7-7：返回所有在途异步槽页集并集（索引纹理采样前判重叠用）。
    GSDx11PageSet InFlightPages() const noexcept;

    // P1-1 + R6-D5：flush 前同步只读纹理镜像供 PS 采样（t1）；forceFull=true 强制整块 CopyResource。
    void CopyTextureMirror(bool forceFull = false) noexcept;
    ID3D11ShaderResourceView *TexSrv() const noexcept { return texSrv_.Get(); }

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const noexcept;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) noexcept;
    void SnapshotVram(std::vector<uint8_t> &out) const;

    ID3D11Buffer *GpuBuffer() const noexcept { return gpuBuf_.Get(); }
    ID3D11ShaderResourceView *Srv() const noexcept { return srv_.Get(); }
    ID3D11UnorderedAccessView *Uav() const noexcept { return uav_.Get(); }
    void UnbindUav() const noexcept;
    void MarkUavBound(bool bound) noexcept { uavBound_ = bound; }

    bool Ready() const noexcept
    {
        if (hostVram_ == nullptr || vramSize_ == 0u || device_ == nullptr ||
            !device_->Ready() || !gpuBuf_ || !srv_ || !uav_)
        {
            return false;
        }
        for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
        {
            if (!slots_[i].staging || !slots_[i].eventQuery) return false;
        }
        return true;
    }
    const GSDx11VramStats &Stats() const noexcept { return stats_; }

private:
    struct StagingSlot
    {
        Microsoft::WRL::ComPtr<ID3D11Buffer> staging;
        Microsoft::WRL::ComPtr<ID3D11Query> eventQuery;
        GSDx11PageSet pages{};
        bool inFlight = false;
        uint64_t seq = 0ull;
    };

    struct MirrorByteRange
    {
        uint32_t startByte = 0u;
        uint32_t endByte = 0u;
    };

    enum class HarvestResult : uint8_t
    {
        Ready = 0u,
        Pending = 1u,
        Error = 2u,
    };

    // R6-D5：将 mirrorDirty_ 连续物理页合并为字节段；若段数 > kMaxMirrorIncrementalRuns 或边界非法则返回 false 触发全量回退。
    bool buildMirrorCopyRuns(uint32_t maxPages,
                             std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> &outRuns,
                             uint32_t &outRunCount,
                             uint32_t &outCopiedPages) const noexcept;
    // R6-D5：逐段 CopySubresourceRegion 增量更新 texBuf_ 并清 mirrorDirty_。
    void updateMirrorIncremental(ID3D11DeviceContext *ctx,
                                 const std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> &runs,
                                 uint32_t runCount,
                                 uint32_t copiedPages) noexcept;

    void pullGpuInternal(const GSDx11PageSet *mask) const noexcept;
    bool pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept;
    bool submitCopyToSlot(uint32_t slotIdx, const GSDx11PageSet &dirty, bool flushCtx) const noexcept;
    HarvestResult harvestSlot(uint32_t slotIdx, bool wait, bool &outCopied) const noexcept;
    bool harvestInOrder(bool wait, bool &outCopiedAny) const noexcept;
    void releaseStagingSlots() const noexcept;
    void handleDeviceLost(const char *stage, HRESULT hr) const noexcept;

    bool ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                            uint32_t x, uint32_t y, uint32_t vramSize,
                            uint32_t &outOffset, uint32_t &outBpp) const noexcept;

    // R6-D3：swizzle 地址开关（默认 false；关时 ComputePixelOffset 沿用旧线性占位口径）
    bool enableSwizzleC16_ = false;
    bool enableSwizzleZ32_ = false;
    // R6-D5：增量纹理镜像开关（默认 false，关时走整块 CopyResource）
    bool incrementalMirror_ = false;

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    uint32_t alignedSize_ = 0u;
    GSDx11Device *device_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11Buffer> gpuBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav_;
    // P1-1：只读纹理镜像（SRV 绑定，不做 UAV），由 gpuBuf_ 全量或增量同步。
    Microsoft::WRL::ComPtr<ID3D11Buffer> texBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texSrv_;

    // Q1：双 staging + 双 D3D11_QUERY_EVENT 轮换槽（const 读路径需收割故标 mutable）。
    mutable std::array<StagingSlot, kStagingSlotCount> slots_{};
    mutable uint32_t writeSlot_ = 0u;
    mutable uint64_t nextSeq_ = 1ull;

    mutable GSDx11PageSet hostNewer_{};
    mutable GSDx11PageSet gpuColor_{};
    mutable GSDx11PageSet gpuZ_{};
    // R6-D5：独立镜像脏页集与首帧/失效全量标记（mutable 以便 const handleDeviceLost 也能立刻失效）
    mutable GSDx11PageSet mirrorDirty_{};
    mutable bool mirrorNeedsFullSync_ = true;
    mutable bool uavBound_ = false;
    mutable GSDx11VramStats stats_{};
};
```

=== FILE: src/lib/gs/dx11/gs_dx11_vram.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
// 版本：v4（HEAD Q1 双 staging 异步回读 + R6-D3 swizzle + R6-D5 增量纹理镜像同步）
#include "gs_dx11_vram.h"

#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cstring>
#include <intrin.h>

GSDx11Vram::~GSDx11Vram()
{
    Shutdown();
}

bool GSDx11Vram::Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device) noexcept
{
    Shutdown();
    if (hostVram == nullptr || vramSize == 0u || !device.Ready()) return false;

    ID3D11Device *dev = device.Device();
    if (dev == nullptr) return false;

    hostVram_ = hostVram;
    vramSize_ = std::min(vramSize, kGSDx11VramBytes);
    alignedSize_ = (vramSize_ + 15u) & ~15u;
    device_ = &device;

    const uint32_t numElements = alignedSize_ / 4u; // A1：对齐 HLSL RWStructuredBuffer<uint>（4B 步长）

    // 4 MiB 结构化 VRAM 缓冲（uint 元素，供 UAV 光栅读写与 SRV 纹理采样）
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = alignedSize_;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 4u;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = hostVram_;
    HRESULT hr = dev->CreateBuffer(&bd, &initData, gpuBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !gpuBuf_) { Shutdown(); return false; }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_UNKNOWN;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    srvd.Buffer.FirstElement = 0u;
    srvd.Buffer.NumElements = numElements;
    hr = dev->CreateShaderResourceView(gpuBuf_.Get(), &srvd, srv_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !srv_) { Shutdown(); return false; }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format = DXGI_FORMAT_UNKNOWN;
    uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0u;
    uavd.Buffer.NumElements = numElements;
    hr = dev->CreateUnorderedAccessView(gpuBuf_.Get(), &uavd, uav_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !uav_) { Shutdown(); return false; }

    // P1-1：只读纹理镜像（SRV-only，不含 UAV 绑定位），避免 gpuBuf 同绑 SRV/UAV 冲突。
    // 创建时不附初始数据，首帧必须由 mirrorNeedsFullSync_=true 触发一次整块 CopyResource。
    D3D11_BUFFER_DESC tbd{};
    tbd.ByteWidth = alignedSize_;
    tbd.Usage = D3D11_USAGE_DEFAULT;
    tbd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    tbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    tbd.StructureByteStride = 4u;
    hr = dev->CreateBuffer(&tbd, nullptr, texBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !texBuf_) { Shutdown(); return false; }

    D3D11_SHADER_RESOURCE_VIEW_DESC tsrvd{};
    tsrvd.Format = DXGI_FORMAT_UNKNOWN;
    tsrvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    tsrvd.Buffer.FirstElement = 0u;
    tsrvd.Buffer.NumElements = numElements;
    hr = dev->CreateShaderResourceView(texBuf_.Get(), &tsrvd, texSrv_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !texSrv_) { Shutdown(); return false; }

    // Q1：创建双 staging 缓冲 + 双 D3D11_QUERY_EVENT 围栏，供跨帧非阻塞轮换回读。
    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth = alignedSize_;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    D3D11_QUERY_DESC qd{};
    qd.Query = D3D11_QUERY_EVENT;
    qd.MiscFlags = 0u;

    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        hr = dev->CreateBuffer(&sd, nullptr, slots_[i].staging.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slots_[i].staging) { Shutdown(); return false; }

        hr = dev->CreateQuery(&qd, slots_[i].eventQuery.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slots_[i].eventQuery) { Shutdown(); return false; }

        slots_[i].pages.clearAll();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
    }

    writeSlot_ = 0u;
    nextSeq_ = 1ull;
    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    // R6-D5：新建 texBuf_ 内容未定义，强制首帧全量铺满。
    mirrorDirty_.setAll();
    mirrorNeedsFullSync_ = true;
    uavBound_ = false;
    stats_ = GSDx11VramStats{};
    return true;
}

void GSDx11Vram::SetSwizzleFlags(bool enableSwizzleC16, bool enableSwizzleZ32) noexcept
{
    enableSwizzleC16_ = enableSwizzleC16;
    enableSwizzleZ32_ = enableSwizzleZ32;
}

void GSDx11Vram::SetIncrementalMirror(bool enable) noexcept
{
    incrementalMirror_ = enable;
}

void GSDx11Vram::InvalidateTextureMirror() noexcept
{
    mirrorDirty_.setAll();
    mirrorNeedsFullSync_ = true;
}

void GSDx11Vram::NoteGpuWrites(const GSDx11PageSet &colorPages, const GSDx11PageSet &zPages) noexcept
{
    // R6-D5：GPU 写入同时记入回读页集与镜像脏页集；PullGpu 只清前者，CopyTextureMirror 只清后者。
    gpuColor_.orWith(colorPages);
    gpuZ_.orWith(zPages);
    mirrorDirty_.orWith(colorPages);
    mirrorDirty_.orWith(zPages);
}

void GSDx11Vram::Reset() noexcept
{
    // Reset 后 hostVram_ 即将整块推送覆盖 gpuBuf_，所有在途异步槽均已过时，必须作废以免回写污染。
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        slots_[i].pages.clearAll();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
    }
    writeSlot_ = 0u;
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    hostNewer_.setAll();
    // R6-D5：Reset 后强制下次镜像同步走整块 CopyResource，防止残留旧帧 texBuf_ 数据。
    InvalidateTextureMirror();
    PushGpu();
}

void GSDx11Vram::releaseStagingSlots() const noexcept
{
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        slots_[i].eventQuery.Reset();
        slots_[i].staging.Reset();
        slots_[i].pages.clearAll();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
    }
    writeSlot_ = 0u;
}

void GSDx11Vram::handleDeviceLost(const char *stage, HRESULT hr) const noexcept
{
    // 失败槽立即释放 COM 资源不留泄漏，并标记镜像失效，防止后续恢复态误走增量。
    releaseStagingSlots();
    mirrorDirty_.setAll();
    mirrorNeedsFullSync_ = true;
    uavBound_ = false;
    if (device_ != nullptr)
    {
        device_->MarkLost(false, stage, static_cast<long>(hr));
    }
}

void GSDx11Vram::Shutdown() noexcept
{
    if (device_ != nullptr && device_->Ready()) UnbindUav();
    releaseStagingSlots();
    uav_.Reset();
    srv_.Reset();
    texSrv_.Reset();
    texBuf_.Reset();
    gpuBuf_.Reset();
    hostVram_ = nullptr;
    vramSize_ = 0u;
    alignedSize_ = 0u;
    device_ = nullptr;
    nextSeq_ = 1ull;
    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    mirrorDirty_.clearAll();
    mirrorNeedsFullSync_ = true;
    uavBound_ = false;
}

bool GSDx11Vram::HasInFlightPull() const noexcept
{
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) return true;
    }
    return false;
}

GSDx11PageSet GSDx11Vram::InFlightPages() const noexcept
{
    GSDx11PageSet out{};
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) out.orWith(slots_[i].pages);
    }
    return out;
}

void GSDx11Vram::UnbindUav() const noexcept
{
    if (device_ == nullptr || !device_->Ready()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    if (uavBound_)
    {
        // 解绑 OM UAV 槽位避免在绑定态下更新/拷贝缓冲；懒重绑由后端在下次 Draw 前做
        ID3D11RenderTargetView *rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ID3D11DepthStencilView *dsv = nullptr;
        ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
        ID3D11UnorderedAccessView *nullUav = nullptr;
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &nullUav, nullptr);
        for (auto *rtv : rtvs) { if (rtv != nullptr) rtv->Release(); }
        if (dsv != nullptr) dsv->Release();
        uavBound_ = false;
    }

    // R6-D5：同步解绑 t0 与 t1（texSrv_），避免对 texBuf_ 执行 CopySubresourceRegion 时仍挂在 PS SRV 槽。
    ID3D11ShaderResourceView *nullSrvs[2]{nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 2u, nullSrvs);
}

void GSDx11Vram::PushGpu() noexcept
{
    if (!Ready() || hostNewer_.isEmpty()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    UnbindUav();

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    uint32_t uploaded = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!hostNewer_.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && hostNewer_.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte >= endByte) continue;

        D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
        ctx->UpdateSubresource(gpuBuf_.Get(), 0u, &box, hostVram_ + startByte, 0u, 0u);
        uploaded += (p - startPage);
    }

    // Q1：主机新写入并推往 GPU 的页，必须从所有在途旧异步槽的页集中剔除，
    // 防止旧帧 staging 稍后收割时把过期 GPU 数据覆写回 hostVram_。
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight)
        {
            slots_[i].pages.clearBits(hostNewer_);
        }
    }

    // R6-D5：Host→Local 上传改写了 gpuBuf_，必须在清 hostNewer_ 前并入 mirrorDirty_，
    // 确保后续 CopyTextureMirror 将最新上传页同步至 texBuf_。
    mirrorDirty_.orWith(hostNewer_);
    gpuColor_.clearBits(hostNewer_);
    gpuZ_.clearBits(hostNewer_);
    hostNewer_.clearAll();
    ++stats_.pushCalls;
    stats_.pushPages += uploaded;
}

bool GSDx11Vram::buildMirrorCopyRuns(uint32_t maxPages,
                                     std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> &outRuns,
                                     uint32_t &outRunCount,
                                     uint32_t &outCopiedPages) const noexcept
{
    outRunCount = 0u;
    outCopiedPages = 0u;

    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!mirrorDirty_.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        // 仅当物理页号连续（字节区间首尾紧接）时合并为同一拷贝段
        while (p < maxPages && mirrorDirty_.test(p)) ++p;

        if (outRunCount >= kMaxMirrorIncrementalRuns)
        {
            // 连续段过多（>32）：回退整块 CopyResource，避免碎片化调用开销反超
            return false;
        }

        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t rawEnd = std::min(p * kGSDx11PageBytes, vramSize_);
        // StructuredBuffer<uint> 要求 D3D11_BOX 左右边界为 4B 倍数且不越出 alignedSize_
        const uint32_t endByte = std::min((rawEnd + 3u) & ~3u, alignedSize_);

        if (startByte >= endByte || (startByte & 3u) != 0u || (endByte & 3u) != 0u || endByte > alignedSize_)
        {
            return false;
        }

        outRuns[outRunCount++] = MirrorByteRange{startByte, endByte};
        outCopiedPages += (p - startPage);
    }
    return true;
}

void GSDx11Vram::updateMirrorIncremental(ID3D11DeviceContext *ctx,
                                         const std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> &runs,
                                         uint32_t runCount,
                                         uint32_t copiedPages) noexcept
{
    // 1D StructuredBuffer 仅沿 X 轴指定字节范围 [startByte, endByte)，DstX = startByte
    for (uint32_t i = 0u; i < runCount; ++i)
    {
        const D3D11_BOX srcBox{runs[i].startByte, 0u, 0u, runs[i].endByte, 1u, 1u};
        ctx->CopySubresourceRegion(texBuf_.Get(), 0u, runs[i].startByte, 0u, 0u,
                                   gpuBuf_.Get(), 0u, &srcBox);
    }

    // 仅清 mirrorDirty_，绝不触碰 gpuColor_/gpuZ_/hostNewer_
    mirrorDirty_.clearAll();
    ++stats_.mirrorIncrCopies;
    stats_.mirrorCopiedPages += copiedPages;
    stats_.mirrorCopyRegions += runCount;
}

void GSDx11Vram::CopyTextureMirror(bool forceFull) noexcept
{
    if (!Ready() || texBuf_ == nullptr || gpuBuf_ == nullptr) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    if (maxPages == 0u || alignedSize_ == 0u) return;

    // R6-D5：增量开启且已完成首帧全量、镜像脏页为空时直接跳过（0 字节流量）
    if (!forceFull && incrementalMirror_ && !mirrorNeedsFullSync_ && mirrorDirty_.isEmpty())
    {
        ++stats_.mirrorSkipped;
        return;
    }

    // 拷贝前解绑 u0 与 t0/t1，确保 gpuBuf_/texBuf_ 无绑定态冲突
    UnbindUav();

    const uint32_t dirtyPages = mirrorDirty_.count();
    // 开关关 / 首帧或失效全量 / 强制全量 / 脏页占比 >= 75% → 走整块 CopyResource
    bool useFull = forceFull || !incrementalMirror_ || mirrorNeedsFullSync_ ||
                   dirtyPages >= maxPages || (dirtyPages * 4u >= maxPages * 3u);

    std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> runs{};
    uint32_t runCount = 0u;
    uint32_t copiedPages = 0u;

    if (!useFull)
    {
        if (!buildMirrorCopyRuns(maxPages, runs, runCount, copiedPages))
        {
            useFull = true;
        }
        else if (runCount == 0u)
        {
            // 防御兜底：dirtyPages>0 但所有置位均超出 maxPages 时直接清位返回
            mirrorDirty_.clearAll();
            ++stats_.mirrorSkipped;
            return;
        }
    }

    if (useFull)
    {
        ctx->CopyResource(texBuf_.Get(), gpuBuf_.Get());
        mirrorDirty_.clearAll();
        mirrorNeedsFullSync_ = false;
        ++stats_.mirrorFullCopies;
        stats_.mirrorCopiedPages += maxPages;
        ++stats_.mirrorCopyRegions;
        return;
    }

    updateMirrorIncremental(ctx, runs, runCount, copiedPages);
}

bool GSDx11Vram::submitCopyToSlot(uint32_t slotIdx, const GSDx11PageSet &dirty, bool flushCtx) const noexcept
{
    if (!Ready() || dirty.isEmpty() || slotIdx >= kStagingSlotCount) return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    UnbindUav();

    StagingSlot &slot = slots_[slotIdx];
    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    if (dirty.count() >= maxPages)
    {
        ctx->CopyResource(slot.staging.Get(), gpuBuf_.Get());
    }
    else
    {
        // 只回拷连续脏页段，避免非全脏时搬运整块 4 MiB（节省 HD 4400 UMA 带宽）
        uint32_t p = 0u;
        while (p < maxPages)
        {
            if (!dirty.test(p)) { ++p; continue; }
            const uint32_t startPage = p;
            while (p < maxPages && dirty.test(p)) ++p;
            const uint32_t startByte = startPage * kGSDx11PageBytes;
            const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
            if (startByte >= endByte) continue;
            D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
            ctx->CopySubresourceRegion(slot.staging.Get(), 0u, startByte, 0u, 0u, gpuBuf_.Get(), 0u, &box);
        }
    }

    // 在当前槽末尾插入 EVENT 围栏并翻转槽位；flushCtx 确保异步命令立即递交核显执行
    ctx->End(slot.eventQuery.Get());
    if (flushCtx) ctx->Flush();

    slot.pages = dirty;
    slot.inFlight = true;
    slot.seq = nextSeq_++;
    writeSlot_ = (slotIdx + 1u) % kStagingSlotCount;

    // 回读方向只清 gpuColor_/gpuZ_，绝不清 mirrorDirty_（gpuBuf_ 与 texBuf_ 差异未消除）
    gpuColor_.clearBits(dirty);
    gpuZ_.clearBits(dirty);
    return true;
}

GSDx11Vram::HarvestResult GSDx11Vram::harvestSlot(uint32_t slotIdx, bool wait, bool &outCopied) const noexcept
{
    outCopied = false;
    if (slotIdx >= kStagingSlotCount) return HarvestResult::Error;
    StagingSlot &slot = slots_[slotIdx];
    if (!slot.inFlight) return HarvestResult::Ready;
    if (!Ready()) return HarvestResult::Error;

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return HarvestResult::Error;

    BOOL done = FALSE;
    if (wait)
    {
        // 强制同步路径：不带 DONOTWAIT 等待 GPU 完成；不用 Sleep 避免违反低延迟红线
        while (true)
        {
            HRESULT qhr = S_OK;
            qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), 0u);
            if (qhr == S_OK && done != FALSE) break;
            if (FAILED(qhr))
            {
                handleDeviceLost("VramPullQuerySync", qhr);
                return HarvestResult::Error;
            }
            YieldProcessor();
        }
    }
    else
    {
        // 非阻塞路径：DONOTWAIT 探测（标志位值为 1），未就绪立即返回并保留槽位
        HRESULT qhr = S_OK;
        qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), 1u);
        if (qhr == S_FALSE || (qhr == S_OK && done == FALSE))
        {
            ++stats_.asyncPendingSkips;
            return HarvestResult::Pending;
        }
        if (FAILED(qhr))
        {
            handleDeviceLost("VramPullQueryAsync", qhr);
            return HarvestResult::Error;
        }
    }

    // 排除已被 CPU 新写入但尚未 PushGpu 的页，避免旧 GPU 帧覆盖新主机数据
    GSDx11PageSet effective = slot.pages;
    effective.clearBits(hostNewer_);
    if (effective.isEmpty())
    {
        slot.pages.clearAll();
        slot.inFlight = false;
        slot.seq = 0ull;
        return HarvestResult::Ready;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const UINT mapFlags = wait ? 0u : D3D11_MAP_FLAG_DO_NOT_WAIT;
    const HRESULT hr = ctx->Map(slot.staging.Get(), 0u, D3D11_MAP_READ, mapFlags, &mapped);
    if (!wait && hr == DXGI_ERROR_WAS_STILL_DRAWING)
    {
        ++stats_.asyncPendingSkips;
        return HarvestResult::Pending;
    }
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        handleDeviceLost(wait ? "VramPullMapReadSync" : "VramPullMapReadAsync", hr);
        return HarvestResult::Error;
    }

    const auto *src = static_cast<const uint8_t *>(mapped.pData);
    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    uint32_t pulled = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!effective.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && effective.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte < endByte)
        {
            std::memcpy(hostVram_ + startByte, src + startByte, endByte - startByte);
            pulled += (p - startPage);
        }
    }
    ctx->Unmap(slot.staging.Get(), 0u);

    hostNewer_.clearBits(effective);
    slot.pages.clearAll();
    slot.inFlight = false;
    slot.seq = 0ull;

    ++stats_.pullCalls;
    stats_.pullPages += pulled;
    outCopied = (pulled > 0u);
    return HarvestResult::Ready;
}

bool GSDx11Vram::harvestInOrder(bool wait, bool &outCopiedAny) const noexcept
{
    outCopiedAny = false;
    uint32_t order[kStagingSlotCount]{};
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) order[count++] = i;
    }
    if (count == 0u) return true;

    if (count == 2u && slots_[order[0]].seq > slots_[order[1]].seq)
    {
        std::swap(order[0], order[1]);
    }

    if (wait && device_ != nullptr && device_->Context() != nullptr)
    {
        device_->Context()->Flush();
    }

    for (uint32_t k = 0u; k < count; ++k)
    {
        bool copied = false;
        const HarvestResult r = harvestSlot(order[k], wait, copied);
        if (r == HarvestResult::Error) return false;
        if (r == HarvestResult::Pending) break;
        if (copied) outCopiedAny = true;
    }
    return true;
}

void GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask) const noexcept
{
    if (!Ready()) return;

    bool drainedAny = false;
    if (!harvestInOrder(/*wait=*/true, drainedAny)) return;

    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (mask != nullptr) dirty = dirty.intersect(*mask);
    if (dirty.isEmpty()) return;

    const uint32_t slotIdx = writeSlot_;
    if (!submitCopyToSlot(slotIdx, dirty, /*flushCtx=*/true)) return;

    bool copied = false;
    (void)harvestSlot(slotIdx, /*wait=*/true, copied);
}

bool GSDx11Vram::pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept
{
    if (!Ready()) return false;

    bool harvestedAny = false;
    if (!harvestInOrder(/*wait=*/false, harvestedAny)) return false;
    if (harvestedAny) ++stats_.asyncHarvestCalls;

    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (mask != nullptr) dirty = dirty.intersect(*mask);
    if (dirty.isEmpty()) return harvestedAny;

    uint32_t freeSlot = kStagingSlotCount;
    for (uint32_t offset = 0u; offset < kStagingSlotCount; ++offset)
    {
        const uint32_t idx = (writeSlot_ + offset) % kStagingSlotCount;
        if (!slots_[idx].inFlight)
        {
            freeSlot = idx;
            break;
        }
    }
    if (freeSlot == kStagingSlotCount)
    {
        ++stats_.asyncBusySkips;
        return harvestedAny;
    }

    if (submitCopyToSlot(freeSlot, dirty, /*flushCtx=*/true))
    {
        ++stats_.asyncSubmitCalls;
    }
    return harvestedAny;
}

bool GSDx11Vram::ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                     uint32_t x, uint32_t y, uint32_t vramSize,
                                     uint32_t &outOffset, uint32_t &outBpp) const noexcept
{
    const uint32_t maskedPsm = psm & 0x3Fu;
    switch (maskedPsm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_Z32: case GS_PSM_Z24:
        outBpp = 4u;
        break;
    case GS_PSM_CT16: case GS_PSM_CT16S: case GS_PSM_Z16: case GS_PSM_Z16S:
        outBpp = 2u;
        break;
    default:
        return false;
    }

    const bool useSwizzle =
        (maskedPsm == GS_PSM_CT32 || maskedPsm == GS_PSM_CT24) ||
        ((maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S) && enableSwizzleC16_) ||
        ((maskedPsm == GS_PSM_Z32 || maskedPsm == GS_PSM_Z24) && enableSwizzleZ32_);

    if (useSwizzle)
    {
        if (const GSMem::PixelOffsetFn fn = GSMem::TargetPixelOffset(maskedPsm); fn != nullptr)
        {
            const uint64_t byteOff = fn(base, bw, x, y);
            if (byteOff + outBpp > vramSize) return false;
            outOffset = static_cast<uint32_t>(byteOff);
            return true;
        }
    }

    const uint32_t stridePx = (bw == 0u ? 1u : bw) * 64u;
    const uint64_t byteOff = static_cast<uint64_t>(base) * 256ull +
                             (static_cast<uint64_t>(y) * stridePx + x) * outBpp;
    if (byteOff + outBpp > vramSize) return false;
    outOffset = static_cast<uint32_t>(byteOff);
    return true;
}

uint32_t GSDx11Vram::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return 0u;
    pullGpuInternal(nullptr);

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return 0u;

    if (bpp == 2u)
    {
        uint16_t v16 = 0u;
        std::memcpy(&v16, hostVram_ + off, 2u);
        return v16;
    }
    uint32_t v32 = 0u;
    std::memcpy(&v32, hostVram_ + off, 4u);
    return (psm == GS_PSM_CT24 || psm == GS_PSM_Z24) ? (v32 & 0x00FFFFFFu) : v32;
}

void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return;

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return;

    if (bpp == 2u)
    {
        const uint16_t v16 = static_cast<uint16_t>(value & 0xFFFFu);
        std::memcpy(hostVram_ + off, &v16, 2u);
    }
    else if (psm == GS_PSM_CT24 || psm == GS_PSM_Z24)
    {
        uint32_t cur = 0u;
        std::memcpy(&cur, hostVram_ + off, 4u);
        cur = (cur & 0xFF000000u) | (value & 0x00FFFFFFu);
        std::memcpy(hostVram_ + off, &cur, 4u);
    }
    else
    {
        std::memcpy(hostVram_ + off, &value, 4u);
    }

    const uint32_t page = GSDx11PageSet::pageOfOffset(off);
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) slots_[i].pages.clear(page);
    }
    hostNewer_.set(page);
    gpuColor_.clear(page);
    gpuZ_.clear(page);
}

void GSDx11Vram::SnapshotVram(std::vector<uint8_t> &out) const
{
    if (hostVram_ == nullptr || vramSize_ == 0u)
    {
        out.clear();
        return;
    }
    pullGpuInternal(nullptr);
    out.assign(hostVram_, hostVram_ + vramSize_);
}
```

---

### ② 首次全量与失效重置

**结论**：
- `texBuf_` 创建时不传初始数据，首帧必须完成一次全量 `CopyResource` 后才清 `mirrorNeedsFullSync_ = false` 允许进入增量路径。
- **纹理 PSM 切换不强制全量**：`texBuf_` 是 4 MiB 原始字节镜像（无类型 1D `StructuredBuffer<uint>`），PS2 VRAM 字节本身与 PSM 无关，切换纹理 PSM 只改变 PS 解码方式，不产生 `gpuBuf_` 与 `texBuf_` 字节差。
- **各失效点插入位置（已全部落入上方源码）**：
  1. **`GSDx11Vram::Initialize()`**：`texBuf_` 新建后置 `mirrorDirty_.setAll(); mirrorNeedsFullSync_ = true;`。
  2. **`GSDx11Vram::Reset()`**：在 `PushGpu()` 之前调用 `InvalidateTextureMirror()`；`PushGpu()` 只推 `hostNewer_` 到 `gpuBuf_` 不清 `mirrorNeedsFullSync_`，保证 Reset 后首帧必走全量 `CopyResource`。
  3. **`GSDx11Vram::handleDeviceLost()`**：在 `releaseStagingSlots()` 后立即置 `mirrorDirty_.setAll(); mirrorNeedsFullSync_ = true;`，阻断异常态增量拷贝。
  4. **`GSDx11Vram::Shutdown()`**（由 **`GSDx11Backend::OnDeviceLost()`** 回调链调用）：释放 `texBuf_`/`texSrv_` 并重置 `mirrorNeedsFullSync_ = true`、`alignedSize_ = 0u`；设备失活后维持粘性 CPU 接管，若未来通过 `GSDx11Backend::Initialize()` → `TryInitializeDevice()` 重建设备，会重新进入 `GSDx11Vram::Initialize()` 强制首帧全量。

---

### ③ 页集来源、清位口径与并发

**结论**：
- **页集来源与清位隔离**：
  - **Host→Local 上传**（`UploadImage`、`BeginTransfer(dir 0/2)`、`ClearFramebuffer`、`WriteVram`、CPU 回退 `Submit`）：先写 `hostVram_` 标 `hostNewer_`；下次 `PushGpu()` 将 `hostNewer_` 推入 `gpuBuf_` 后，立即 `mirrorDirty_.orWith(hostNewer_)` 再清 `hostNewer_`，镜像随后的首次纹理绘制前刷新。
  - **GPU Draw**：`FlushPending()` 绘制成功后统一调用 `vram_->NoteGpuWrites(batchColorPages_, batchZPages_)`，同时并入 `gpuColor_`/`gpuZ_` 与 `mirrorDirty_`。
  - **GPU→Host 回读**（`PullGpu` / `PullGpuMasked` / `PullGpuAsync` / `PullGpuMaskedAsync`）：仅读取 `gpuBuf_` 到 staging，不改动 `gpuBuf_`，**不触发镜像更新，也绝不清 `mirrorDirty_`**。
  - **索引纹理批次**：在 HEAD 中，索引纹理走 `t0`（CLUT）+ `t2`（`R8_UINT` 索引纹理），`t1`（`texSrv_`）绑定为 `nullptr`；因此增量模式下仅当批次中存在**非索引纹理图元**（`st.prim.tme && !IsIndexedTexPsmBackend(gs.tex0.psm)`）时才调用 `CopyTextureMirror()`，否则跳过并保留 `mirrorDirty_`。
- **并发、绑定序与 Q1 异步回读关系**：
  - 锁口径：16 个接口入口全部持有 `GSDx11Backend::mtx_`（`std::recursive_mutex`），`mirrorDirty_`、`hostNewer_`、`gpuColor_`、`slots_` 均在锁内访问，无数据竞争。
  - 绑定序：D3D11 ImmediateContext 严格按序执行 `PushGpu()` → `CopyTextureMirror()`（内部先 `UnbindUav()` 解绑 `u0` 和 `t0/t1` → `CopySubresourceRegion`）→ `BindAndDraw*()`（绑 `t1=texSrv_` 与 `u0=uav_` → `Draw`），PS 绝不会采样到半更新镜像。
  - 与 Q1 双 staging 槽顺序：`submitCopyToSlot`（读 `gpuBuf_` → 写 `staging`）与 `CopyTextureMirror`（读 `gpuBuf_` → 写 `texBuf_`）对 `gpuBuf_` 均为只读操作；`harvestSlot` 只从 `staging` 拷往 `hostVram_` 不碰 `gpuBuf_`/`texBuf_`；`Present()` 异步回读清 `gpuColor_` 时不碰 `mirrorDirty_`，下帧纹理采样不漏拷。

#### `gs_dx11_backend.cpp` 函数级补丁（严格对齐 HEAD 签名与 Q1/Q2/R6-D1/D2/D3）

**落点 1**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` → 替换 `GSDx11Backend::TryInitializeDevice` 完整函数体（注入 `incrementalTextureMirror` 开关）：

```cpp
bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept
{
    // v2：设备默认构造 + Initialize(cfg)；状态机由 device 内部维护，就绪态不读 env
    device_ = std::make_unique<GSDx11Device>();
    if (!device_->Initialize(config_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Device: %s", device_->LastError());
        return false;
    }
    vram_ = std::make_unique<GSDx11Vram>();
    if (!vram_->Initialize(vram, vramSize, *device_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Vram: Initialize failed");
        return false;
    }
    vram_->SetSwizzleFlags(config_.enableSwizzleC16, config_.enableSwizzleZ32);
    // R6-D5：下发增量纹理镜像开关（默认 false 沿用整块 CopyResource）
    vram_->SetIncrementalMirror(config_.incrementalTextureMirror);

    shaders_ = std::make_unique<GSDx11Shaders>(*device_, config_);
    if (!shaders_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Shaders: %s", shaders_->LastError());
        return false;
    }
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, static_cast<uint32_t>(sizeof(VsInputCpu)), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, static_cast<uint32_t>(sizeof(GsDrawCbCpu)), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }

    // Q2：仅开启 CLUT 开关时初始化；失败时仅粘性关闭 CLUT，不影响非索引 DX11 路径
    clutState_ = std::make_unique<GSDx11ClutState>();
    if (config_.enableClutSample)
    {
        (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);
    }
    return true;
}
```

**落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` → 替换 `GSDx11Backend::BindAndDrawBatch` 头部 `if (!config_.batchFlushDrain)` 块（补齐旧逐图元排空路径的 `t1` 镜像同步）：

```cpp
    // R2-1：新行为不在每图元 Flush/Sync/PushGpu；CPU 排干与 PushGpu 只在批边界
    // （FlushPending 进入绘制循环前）做一次。旧的每图元排空由
    // PS2X_DX11_BATCH_DRAIN=0 恢复（旧代码保留在下面分支）。
    if (!config_.batchFlushDrain)
    {
        // 旧路径：每图元先排空 CPU 侧，避免 GPU 读到半写入的 4MiB VRAM。
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        // R6-D5：旧逐图元路径在非索引纹理采样（t1）前同步只读镜像，防止读到旧数据。
        const auto &drainSt = item.batch.state;
        if (config_.enableTextureSampling && drainSt.prim.tme &&
            !IsIndexedTexPsmBackend(drainSt.context.tex0.psm))
        {
            vram_->CopyTextureMirror();
        }
    }
    vram_->UnbindUav();
```

**落点 3**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` → 替换 `GSDx11Backend::FlushPending` 完整函数体（增量模式按非索引纹理存在性按需同步，且绘制成功后统一走 `NoteGpuWrites`）：

```cpp
void GSDx11Backend::FlushPending() noexcept
{
    if (pending_.empty()) return;
    if (!dxReady_ || deviceLost_)
    {
        for (const auto &item : pending_)
        {
            if (cpu_) cpu_->Submit(item.batch);
        }
        pending_.clear();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        return;
    }

    // R6-D5：仅非索引纹理图元实际绑定 t1（vram_->TexSrv()）；索引纹理走 t0+t2。
    // 增量模式下若本批无非索引纹理图元则跳过镜像拷贝，mirrorDirty_ 保留至下次需要 t1 的批次。
    bool anyDirectTextured = false;
    if (config_.enableTextureSampling)
    {
        for (const auto &item : pending_)
        {
            const auto &st = item.batch.state;
            if (st.prim.tme && !IsIndexedTexPsmBackend(st.context.tex0.psm))
            {
                anyDirectTextured = true;
                break;
            }
        }
    }

    // R2-1：批边界排空一次（新行为）。旧逐图元排空保留在 BindAndDrawBatch 内，由
    // PS2X_DX11_BATCH_DRAIN=0 启用。
    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        if (vram_)
        {
            vram_->PushGpu();
            // P1-1 + R6-D5：开关关闭时保持每次 flush 整块同步（旧行为零改动）；
            // 开关开启时仅在存在非索引纹理图元（绑定 t1）时同步。
            if (!config_.incrementalTextureMirror || (config_.enableTextureSampling && anyDirectTextured))
            {
                vram_->CopyTextureMirror();
            }
        }
    }

    bool drewOk = true;
    if (config_.sameStateBatching)
    {
        // R2-3：同状态签名连续图元合批进一次 Draw(3*n)（TRIANGLELIST），状态/重叠才拆批。
        size_t i = 0u;
        while (i < pending_.size())
        {
            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch, pending_[i].clutSlot, pending_[i].clutEpoch);
            size_t e = i + 1u;
            while (e < pending_.size())
            {
                if (MakeDrawStateSig(pending_[e].batch, pending_[e].clutSlot, pending_[e].clutEpoch) != key) break;
                // P0-3：仅 HW_RT（ROP/Early-Z 保序）允许跨重叠图元合批；UAV 软路径
                // 新图元与当前批内任一已入队图元 bbox 相交即拆批，保证写序。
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
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
            i = e;
        }
    }
    else
    {
        // 旧路径：逐图元发射，失败即标记设备丢失并按序回退剩余图元至 CPU。
        for (size_t i = 0u; i < pending_.size(); ++i)
        {
            if (!BindAndDrawBatch(pending_[i]))
            {
                OnDeviceLost("BindAndDrawBatch failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
        }
    }
    if (drewOk && !deviceLost_ && vram_)
    {
        // R6-D5：统一通过 NoteGpuWrites 同时标脏 gpuColor_/gpuZ_ 与 mirrorDirty_。
        vram_->NoteGpuWrites(batchColorPages_, batchZPages_);
        gpuWroteSinceSync_ = true;
    }
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}
```

**落点 4**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` → 替换 `GSDx11Backend::MaybeLogStats` 完整函数体（追加镜像统计输出）：

```cpp
void GSDx11Backend::MaybeLogStats() noexcept
{
    if (!config_.statsLogging) return;
    static uint32_t counter = 0u;
    const uint32_t interval = config_.diagIntervalFrames == 0u ? 60u : config_.diagIntervalFrames;
    if (++counter < interval) return;
    counter = 0u;
    std::fprintf(stderr, "[dx11-stats] accepted=%llu fallback=%llu clutSkip=%llu\n",
                 static_cast<unsigned long long>(acceptedCount_),
                 static_cast<unsigned long long>(fallbackCount_),
                 static_cast<unsigned long long>(clutSkipCount_));
    if (vram_)
    {
        const GSDx11VramStats &vs = vram_->Stats();
        std::fprintf(stderr,
                     "  mirror full=%llu incr=%llu skip=%llu pages=%llu regions=%llu\n",
                     static_cast<unsigned long long>(vs.mirrorFullCopies),
                     static_cast<unsigned long long>(vs.mirrorIncrCopies),
                     static_cast<unsigned long long>(vs.mirrorSkipped),
                     static_cast<unsigned long long>(vs.mirrorCopiedPages),
                     static_cast<unsigned long long>(vs.mirrorCopyRegions));
    }
    for (size_t i = 0u; i < rejectCounts_.size(); ++i)
    {
        if (rejectCounts_[i] != 0u)
            std::fprintf(stderr, "  reject[%s]=%llu\n",
                         RejectReasonName(static_cast<GSDx11RejectReason>(i)),
                         static_cast<unsigned long long>(rejectCounts_[i]));
    }
}
```

---

### ④ 边界页与跨路径交接

- **边界页（页内部分行脏）不漏不重**：
  - 镜像同步最小粒度为 1 个物理页（8192 B），`GSDx11PageSet` 按位去重。当页内仅有部分扫描线或边缘像素脏时，整页被置位并从 `gpuBuf_` 整页拷入 `texBuf_`；由于 `gpuBuf_` 本身始终持有该页未脏像素的最新字节，整页拷贝既不漏掉边界行，也不破坏同页未脏像素。
  - 若 `fbp`/`zbp` 块基址非 32 块对齐（`(baseBlocks & 31u) != 0`），写入端 `EstimateTargetPagesFast` / `EstimateTargetPagesPrecise` 已把跨页尾页一并标脏，`mirrorDirty_` 直接消费该页集即可覆盖跨页边界。
- **UAV 软路径与 HW_RT 路径切换的强制交接落点（配套 R6-D14，仅列落点）**：
  1. **HW_RT → VRAM Resolve 点（切回 UAV 或任意 PS 通过 `t1` 采样刚渲染的 RT 前）**：Resolve Pass 将 `ID3D11Texture2D` RTV/DSV 打包写回 `gpuBuf_` 后，立即调用 `vram_->NoteGpuWrites(resolvedColorPages, resolvedZPages)`，把 Resolve 覆盖页并入 `mirrorDirty_`。
  2. **HW_RT 保守全量 Resolve / 跨格式别名 Resolve 点**：若无法确定精确脏页子集，直接调用 `vram_->InvalidateTextureMirror()`，强制下次 `t1` 采样前整块同步。
  3. **UAV → HW_RT 切入点（VRAM-to-RT Upload）**：HW_RT 重建 RTV/DSV 直接读 `gpuBuf_`，无需强制刷新 `texBuf_`；但若该 HW_RT 批次的 PS 同时经 `t1` 采样 `texBuf_`，仍须在 Draw 前调用 `CopyTextureMirror()`。
- **能否复用 CPU 侧脏行缓存（R6-D7）的页/行口径**：
  - **结论**：可作为**上游标脏源**间接复用，但**不能**直接把“行”作为 DX11 镜像的拷贝单元。
  - **边界**：R6-D7 脏行缓存可用于收窄当前 `UploadImage` / `BeginTransfer` / `WriteVram` / `ClearFramebuffer` 中粗粒度的 `HostNewer().setAll()`——将脏行按 `GSMem::TargetPixelOffset` 或页步长归并到 `GSDx11PageSet`（8 KiB 物理页），从而显著减少 `PushGpu()` 并入 `mirrorDirty_` 的脏页数；但不能按扫描线直接发 `CopySubresourceRegion`，因为 PS2 VRAM 采用 2D swizzle，单条扫描线在物理字节流中是离散的 64 B/256 B 碎片，按行拆分会迅速突破 32 段上限并放大 HD 4400 驱动提交开销。

---

### ⑤ 带宽收益估算与验收

#### i3-4170 + HD 4400（12 GB DDR3-1333 UMA ≈ 20.8 GB/s）带宽与帧耗时账

单次整块 `CopyResource(texBuf_, gpuBuf_)` 需读 `gpuBuf_` 4 MiB + 写 `texBuf_` 4 MiB = **8 MiB UMA 流量**。在双核 CPU 与 HD 4400 共享 DDR3-1333 控制器的争用口径下（理论峰值 20.8 GB/s，实测有效拷贝带宽通常约 14–16 GB/s）：

| 场景（单次 Flush） | 脏页占比 / 拷贝量 | UMA 读写流量 | 理论耗时（20.8 GB/s） | 争用有效口径估算（14–16 GB/s） | 带宽变化 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| 整块 `CopyResource`（基线） | 100%（512 页 / 4 MiB） | 8.0 MiB | 0.38 ms | 0.50–0.57 ms | 基线 |
| 无新写 / 非 `t1` 批次（跳过） | 0%（0 页） | 0 MiB | 0.00 ms | 0.00 ms | -100% |
| 局部 UI / 小纹理更新 | 5%–15%（25–76 页 / 0.2–0.6 MiB） | 0.4–1.2 MiB | 0.02–0.06 ms | 0.03–0.09 ms（含少量驱动提交） | -85% 至 -95% |
| 640×448 CT32 全屏渲染目标 | ~27%（140 页 / 1.12 MiB） | 2.24 MiB | 0.11 ms | 0.14–0.16 ms | -73% |
| 典型单帧（10–20 次 Flush，纯 GPU/局部脏为主） | 基线 80–160 MiB → 增量约 4–24 MiB | 降至 5%–20% | 节省 ~3.6–7.0 ms | 节省 ~4.5–9.0 ms（需实机验证） | 视 `setAll()` 频率而定 |

- **残余风险**：
  1. 当前 `gs_dx11_backend.cpp` 中 `UploadImage`、`BeginTransfer(dir 0/2)`、`ClearFramebuffer`、`WriteVram` 及 CPU 回退 `Submit` 仍调用 `HostNewer().setAll()`，高频触发这些路径的帧会在 `PushGpu()` 后打满 512 页并回退全量拷贝（正确性不受影响，但增量命中率下降；需结合 R6-D7 收窄上行页集才能释放全部红利）。
  2. HD 4400（驱动 `20.19.15.4531`）在多段 `CopySubresourceRegion` 下的命令队列固定开销需实机对比 `PS2X_DX11_INCREMENTAL_MIRROR=0/1`，`kMaxMirrorIncrementalRuns=32` 与 75% 阈值可按实测曲线微调。

#### 验收口径（Smoke 自检）

1. **首帧全量与空跳过**：`Initialize` → `SetIncrementalMirror(true)` → `Reset()` → 调用 1 次 `CopyTextureMirror()`，断言 `mirrorFullCopies == 1`、`mirrorIncrCopies == 0`、`MirrorNeedsFullSync() == false`、`MirrorDirtyPages().isEmpty() == true`；紧接着再次调用 `CopyTextureMirror()`，断言 `mirrorSkipped == 1`。
2. **增量后 `t1` 采样与 CPU 逐像素一致**：设 `PS2X_DX11_TEXTURE_SAMPLE=1`、`PS2X_DX11_INCREMENTAL_MIRROR=1`，仅修改单个 CT32 页（64×32 像素）→ `PushGpu()` → `CopyTextureMirror()`，断言 `mirrorIncrCopies == 1`、`mirrorCopiedPages == 1`、`mirrorCopyRegions == 1`；经 `t1` 采样渲染到另一目标页后 `PullGpu()`，与 `GSCpuBackend` 逐像素比对 0 差异。
3. **跨 `PullGpu()` / `PullGpuAsync()` 不漏拷**：GPU 写页 $P$ → 触发 `Present()`（含异步回读）清掉 `gpuColor_` → 断言 `MirrorDirtyPages().test(P) == true` → 下一次非索引纹理 `FlushPending()` 后，断言 `texBuf_` 含页 $P$ 新内容且 `MirrorDirtyPages().isEmpty() == true`。
4. **碎片回退与 kill-switch 零改动**：构造 $\ge 33$ 个间隔 1 页的碎片脏页，断言命中 `kMaxMirrorIncrementalRuns` 回退整块拷贝（`mirrorFullCopies` 递增且采样无黑块）；以 `PS2X_DX11_INCREMENTAL_MIRROR=0` 运行完整 smoke，断言全程 `mirrorIncrCopies == 0`、`mirrorSkipped == 0`，与旧路径行为完全一致。
WebChannel 会话已建立并关闭 (SID=TGXEYH...gh8Q)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_4731a6e527a30df9 requestId=r_81b9609a2383603a responseId=rc_b014d8c6b8290af4
生成遥测: 出 16.2K tok · 解码 149.7 t/s (峰值 548) · 端到端 91.4 t/s · 首字 62.6s · 总 177.5s

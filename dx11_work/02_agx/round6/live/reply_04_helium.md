生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 实现基于脏页集的 DX11 纹理镜像增量拷贝与更新
[Agent 状态] 实现脏页到字节矩形的转换逻辑
[Agent 状态] 添加增量同步开关与重置机制
[Agent 状态] 配置脏页集更新与同步回读策略
[Agent 状态] 评估 HD4400 带宽收益与验收测试
[思考] 正在提取补丁文件中的纹理镜像方案
模型输出:
### 裁决要点

1. **页尺寸口径校正**：仓库 `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages.h` 中 **1 页 = 8 KiB（`kGSDx11PageBytes = 8192u`，32 块 × 256 B）**，`kGSDx11PageCount = 512u`，合计 4 MiB；题目表述中的“256 B”对应的是 GS **块（block）** 而非页（page）。本补丁严格对齐 `gs_dx11_pages.h` 的 8 KiB 页位图。
2. **拷贝路径裁决**：`gpuBuf_` 与 `texBuf_` 均为 4 MiB 1D `StructuredBuffer<uint>`，增量同步采用**连续脏页合并 + `CopySubresourceRegion`（按字节 `D3D11_BOX{startByte, 0, 0, endByte, 1, 1}`，`DstX = startByte`）**，拷贝期与 PSM 无关、无需 CPU 介入重排。
3. **页集取舍**：保留 HEAD 已有的 Q1 双 staging 槽（`slots_` / `D3D11_QUERY_EVENT`）与 R6-D3 swizzle 开关，新增**独立 `mirrorDirty_` + `mirrorNeedsFullSync_`**，与 `hostNewer_` / `gpuColor_` / `gpuZ_` 完全解耦清位，避免 `PushGpu()` 或 `PullGpu()`/`PullGpuAsync()` 清位导致漏拷。
4. **回退全量判据**：满足以下任一条件即回退整块 `CopyResource(texBuf_, gpuBuf_)`：
   - `PS2X_DX11_INCREMENTAL_MIRROR == 0`（默认关闭，旧行为零改动）
   - `forceFull == true` 或 `mirrorNeedsFullSync_ == true`（首帧 / `Reset()` / 设备丢失恢复）
   - 脏页占比 ≥ 75%（`dirtyPages * 4u >= maxPages * 3u`）
   - 连续脏页段数 > `kMaxMirrorIncrementalRuns`（32 段）
   - 区间越界、非 4 B 对齐或 `startByte >= endByte`
5. **屏障与并发口径**：`CopyTextureMirror()` 内先调用 `UnbindUav()` 同步解绑 `u0` 与 `t0/t1` SRV，再提交 `CopySubresourceRegion`/`CopyResource`，确保 PS 绝不采样半更新镜像；并发由 `GSDx11Backend::mtx_`（`std::recursive_mutex`）串行化；与 Q1 异步回读槽的目标资源（`staging` vs `texBuf_`）及状态位完全正交。

---

### ① 配置项新增（`gs_dx11_config.h` / `gs_dx11_config.cpp`）

**落点**：
- `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`：`struct GSDx11Config` 成员区新增字段（默认 `false`）。
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`：`LoadGSDx11ConfigFromEnv()` 环境变量读取段新增读取。

```cpp
// ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h -> struct GSDx11Config
    // R6-D5 / Q3：DX11 只读纹理镜像增量同步开关（默认关闭，沿用整块 CopyResource）
    bool incrementalTextureMirror = false;
```

```cpp
// ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp -> LoadGSDx11ConfigFromEnv()
    // env kill-switch: PS2X_DX11_INCREMENTAL_MIRROR=0/1（默认 0）
    if (const char *v = std::getenv("PS2X_DX11_INCREMENTAL_MIRROR"); v != nullptr && v[0] != '\0')
    {
        cfg.incrementalTextureMirror = (v[0] != '0');
    }
```

---

### ② 页↔像素几何换算 helper（`gs_dx11_pages_estimate.h` 增补）

**说明**：1D `StructuredBuffer` 拷贝直接按页字节区间 `[startByte, endByte)` 执行，与 PSM 无关；以下 helper 供上游/诊断将 `GSDx11PageSet` 的脏页号换算为像素矩形，覆盖 `CT32/CT24/Z32/Z24`、`CT16/CT16S/Z16/Z16S`、`T8`、`T4` 的页宽与行高差异。

- `T8H / T4HL / T4HH` 在 PS2 硬件上复用 32-bit `CT32` 的高位字节，物理页尺寸实为 **`64×32`**；下方按物理页口径给出，避免按 128×64/128×128 裁剪时漏页。

**落点**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h`（文件末尾 `namespace` 或全局函数区插入）：

```cpp
struct GSDx11PageGeometry
{
    uint32_t pageW = 64u;   // 单页像素宽
    uint32_t pageH = 32u;   // 单页像素高
    uint32_t blockW = 8u;   // 单块（256B）像素宽
    uint32_t blockH = 8u;   // 单块（256B）像素高
};

struct GSDx11PixelRect
{
    uint32_t x = 0u;
    uint32_t y = 0u;
    uint32_t w = 0u;
    uint32_t h = 0u;
};

inline constexpr GSDx11PageGeometry GetPsmPageGeometry(uint32_t psm) noexcept
{
    switch (psm & 0x3Fu)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
    case GS_PSM_T8H:   // 物理页复用 32-bit CT32，高 8 位存放索引
    case GS_PSM_T4HL:  // 物理页复用 32-bit CT32，高字节低 4 位
    case GS_PSM_T4HH:  // 物理页复用 32-bit CT32，高字节高 4 位
        return GSDx11PageGeometry{64u, 32u, 8u, 8u};
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return GSDx11PageGeometry{64u, 64u, 16u, 8u};
    case GS_PSM_T8:
        return GSDx11PageGeometry{128u, 64u, 16u, 16u};
    case GS_PSM_T4:
        return GSDx11PageGeometry{128u, 128u, 32u, 16u};
    default:
        return GSDx11PageGeometry{64u, 32u, 8u, 8u};
    }
}

// 将 8KiB VRAM 页号换算为目标缓冲区内的像素矩形（basePage 与 page 均以 8KiB 页为单位，bw 单位 64px）
inline constexpr GSDx11PixelRect PageToPixelRect(uint32_t psm, uint32_t basePage, uint32_t bw, uint32_t page) noexcept
{
    const GSDx11PageGeometry g = GetPsmPageGeometry(psm);
    // T8/T4 页宽 128px，对 64px 单位的 bw 向上取整，防止奇数 bw 漏算最右侧一页
    const uint32_t bwPixels = (bw == 0u ? 1u : bw) * 64u;
    const uint32_t stridePages = (bwPixels + g.pageW - 1u) / g.pageW;
    const uint32_t safeStride = stridePages == 0u ? 1u : stridePages;
    const uint32_t relPage = (page - basePage) & (kGSDx11PageCount - 1u);
    const uint32_t px = (relPage % safeStride) * g.pageW;
    const uint32_t py = (relPage / safeStride) * g.pageH;
    return GSDx11PixelRect{px, py, g.pageW, g.pageH};
}
```

---

### ③ 完整文件：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h`

保留 Q1 双 staging + 双 `D3D11_QUERY_EVENT` 异步回读与 R6-D3 swizzle 开关，合入 Q3 增量镜像成员与接口。

=== FILE: src/lib/gs/dx11/gs_dx11_vram.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
// 基于 HEAD（Q1 双 staging + 双 D3D11_QUERY_EVENT、R6-D3 swizzle 开关）
// R6-D5 / Q3 补丁：DX11 只读纹理镜像增量同步（独立 mirrorDirty_ + mirrorNeedsFullSync_）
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
    // R6-D5 / Q3：纹理镜像同步诊断计数（供 smoke 自检与带宽观测）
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
    // 连续脏页分段上限：超过 32 段时回退整块 CopyResource，避免碎片化提交反超带宽收益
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

    // R6-D5 / Q3：注入纹理镜像增量同步开关（默认 false，沿用整块 CopyResource）
    void SetIncrementalMirror(bool enable) noexcept;
    bool IncrementalMirrorEnabled() const noexcept { return incrementalMirror_; }

    // R6-D5 / Q3：使只读纹理镜像失效，强制下次 CopyTextureMirror 全量铺满
    void InvalidateTextureMirror() noexcept;
    // R6-D5 / Q3：GPU UAV 绘制成功后统一并入回读脏页集与镜像脏页集（二者独立清位）
    void NoteGpuWrites(const GSDx11PageSet &colorPages, const GSDx11PageSet &zPages) noexcept;
    bool MirrorNeedsFullSync() const noexcept { return mirrorNeedsFullSync_; }
    const GSDx11PageSet &MirrorDirtyPages() const noexcept { return mirrorDirty_; }

    GSDx11PageSet &HostNewer() noexcept { return hostNewer_; }
    const GSDx11PageSet &HostNewer() const noexcept { return hostNewer_; }
    GSDx11PageSet &GpuColorPages() noexcept { return gpuColor_; }
    const GSDx11PageSet &GpuColorPages() const noexcept { return gpuColor_; }
    GSDx11PageSet &GpuZPages() noexcept { return gpuZ_; }
    const GSDx11PageSet &GpuZPages() const noexcept { return gpuZ_; }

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

    // P1-1 + R6-D5：flush 前同步 gpuBuf_ 到只读纹理镜像（t1）；
    // incrementalMirror_=false 时沿用旧整块 CopyResource，true 时按连续脏页增量拷贝。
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

    void pullGpuInternal(const GSDx11PageSet *mask) const noexcept;
    bool pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept;
    bool submitCopyToSlot(uint32_t slotIdx, const GSDx11PageSet &dirty, bool flushCtx) const noexcept;
    HarvestResult harvestSlot(uint32_t slotIdx, bool wait, bool &outCopied) const noexcept;
    bool harvestInOrder(bool wait, bool &outCopiedAny) const noexcept;
    void releaseStagingSlots() const noexcept;
    void handleDeviceLost(const char *stage, HRESULT hr) const noexcept;
    bool buildMirrorRuns(uint32_t maxPages,
                         std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> &outRuns,
                         uint32_t &outRunCount,
                         uint32_t &outCopiedPages) const noexcept;

    bool ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                            uint32_t x, uint32_t y, uint32_t vramSize,
                            uint32_t &outOffset, uint32_t &outBpp) const noexcept;

    // R6-D3：swizzle 地址开关（默认 false；关时 ComputePixelOffset 沿用旧线性占位口径）
    bool enableSwizzleC16_ = false;
    bool enableSwizzleZ32_ = false;
    // R6-D5 / Q3：纹理镜像增量开关（默认 false）
    bool incrementalMirror_ = false;

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    uint32_t alignedSize_ = 0u;
    GSDx11Device *device_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11Buffer> gpuBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav_;
    // P1-1：只读纹理镜像（SRV 绑定，不做 UAV），CopyResource/CopySubresourceRegion 自 gpuBuf_。
    Microsoft::WRL::ComPtr<ID3D11Buffer> texBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texSrv_;

    // Q1：双 staging + 双 D3D11_QUERY_EVENT 轮换槽（const 读路径需收割故标 mutable）。
    mutable std::array<StagingSlot, kStagingSlotCount> slots_{};
    mutable uint32_t writeSlot_ = 0u;
    mutable uint64_t nextSeq_ = 1ull;

    mutable GSDx11PageSet hostNewer_{};
    mutable GSDx11PageSet gpuColor_{};
    mutable GSDx11PageSet gpuZ_{};
    // R6-D5 / Q3：独立镜像脏页位图与全量同步标志，避免与 hostNewer_/gpuColor_ 清位冲突
    mutable GSDx11PageSet mirrorDirty_{};
    mutable bool mirrorNeedsFullSync_ = true;
    mutable bool uavBound_ = false;
    mutable GSDx11VramStats stats_{};
};
```

---

### ④ 完整文件：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp`

完整合并 HEAD（Q1 双 staging 槽 + R6-D3 swizzle）与 Q3 增量镜像逻辑。

=== FILE: src/lib/gs/dx11/gs_dx11_vram.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
// 版本：v4（HEAD v3 Q1 双 staging + R6-D3 swizzle + R6-D5/Q3 纹理镜像增量同步）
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
    device_ = &device;

    alignedSize_ = (vramSize_ + 15u) & ~15u;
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
    // 创建时不提供初始数据，首帧必须由 mirrorNeedsFullSync_=true 触发全量 CopyResource。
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
    // R6-D5：新建 texBuf_ 内容未定义，强制首帧全量 CopyResource 铺满。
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
    // GPU UAV 写同时标脏回读集（gpuColor_/gpuZ_）与镜像集（mirrorDirty_）；
    // PullGpu 只清前者，CopyTextureMirror 只清后者，互不干扰。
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
    // R6-D5：Reset 后强制下次镜像采样前整块铺满 texBuf_。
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
    // 失败槽立即释放 COM 资源不留泄漏；同时重置镜像全量标志，走既有 MarkLost 粘性失活路径。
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

    // R6-D5：同步解绑 t0 与 t1（texSrv_），确保 CopySubresourceRegion/CopyResource 写入 texBuf_ 时无绑定冲突。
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

    // R6-D5：Host→Local 上传写入了 gpuBuf_，必须在清 hostNewer_ 前并入 mirrorDirty_，
    // 否则后续 CopyTextureMirror 看不到本次上传的纹理页。
    mirrorDirty_.orWith(hostNewer_);
    gpuColor_.clearBits(hostNewer_);
    gpuZ_.clearBits(hostNewer_);
    hostNewer_.clearAll();
    ++stats_.pushCalls;
    stats_.pushPages += uploaded;
}

bool GSDx11Vram::buildMirrorRuns(uint32_t maxPages,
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
        // 相邻脏页字节地址严格连续（p * 8KiB），直接合并为一段
        while (p < maxPages && mirrorDirty_.test(p)) ++p;

        if (outRunCount >= kMaxMirrorIncrementalRuns)
        {
            return false; // 段数超阈值，通知调用方回退整块 CopyResource
        }

        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t rawEnd = std::min(p * kGSDx11PageBytes, vramSize_);
        // StructuredBuffer<uint> 要求 D3D11_BOX 左右边界均为 4B 倍数且不超过 alignedSize_
        const uint32_t endByte = std::min((rawEnd + 3u) & ~3u, alignedSize_);

        if (startByte >= endByte || (startByte & 3u) != 0u || (endByte & 3u) != 0u || endByte > alignedSize_)
        {
            return false; // 越界或未按 4B 对齐，安全回退整块 CopyResource
        }

        outRuns[outRunCount++] = MirrorByteRange{startByte, endByte};
        outCopiedPages += (p - startPage);
    }
    return true;
}

void GSDx11Vram::CopyTextureMirror(bool forceFull) noexcept
{
    if (!Ready() || texBuf_ == nullptr || gpuBuf_ == nullptr) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    if (maxPages == 0u || alignedSize_ == 0u) return;

    // 增量模式且首帧全量已完成、镜像脏页为空：直接跳过，0 字节带宽开销
    if (!forceFull && incrementalMirror_ && !mirrorNeedsFullSync_ && mirrorDirty_.isEmpty())
    {
        ++stats_.mirrorSkipped;
        return;
    }

    // 拷贝前解绑 u0 与 t0/t1，确保 gpuBuf_/texBuf_ 无绑定态冲突且 PS 不采样半更新镜像
    UnbindUav();

    const uint32_t dirtyPages = mirrorDirty_.count();
    // 判定是否走全量 CopyResource：强制全量 / 开关关 / 需全量标记 / 脏页占比 >= 75%
    bool useFull = forceFull || !incrementalMirror_ || mirrorNeedsFullSync_ ||
                   dirtyPages >= maxPages || (dirtyPages * 4u >= maxPages * 3u);

    std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> runs{};
    uint32_t runCount = 0u;
    uint32_t copiedPages = 0u;

    if (!useFull)
    
WebChannel 会话已建立并关闭 (SID=mtduIK..._sCw)
执行阶段: ROUTED -> STREAMING
实际响应模型: Helium
会话坐标: conversationId=c_31897306372869d4 requestId=r_0b979020985828e8 responseId=rc_982186a6bb0ae192
生成遥测: 出 7.6K tok · 解码 72.7 t/s (峰值 382) · 端到端 36.6 t/s · 首字 23.2s · 总 206.9s

生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 实现纹理镜像增量更新以降低带宽压力
[Agent 状态] 添加脏页驱动增量拷贝逻辑
[Agent 状态] 实现纹理资源全量与增量同步
[Agent 状态] 集成环境配置项及异常回退
[Agent 状态] 验证采样一致性与带宽收益
[思考] 编写Direct3D后端源码补丁
模型输出:
## 一、裁决要点

1. **缓冲形态与页单位口径（避免 1D/2D 概念混用）**
   - 现状 `gpuBuf_` 与 `texBuf_` 均为 **4 MiB 1D `ID3D11Buffer`**（`D3D11_RESOURCE_MISC_BUFFER_STRUCTURED`，`StructureByteStride = 4u`），内存储原始 PS2 swizzle 字节流，并非 2D `ID3D11Texture2D`。
   - `GSDx11PageSet` 的 1 bit 对应 1 个 PS2 VRAM 页（`kGSDx11PageBytes` = 8 KiB = 32 块 × 256 B/块，`kGSDx11PageCount` = 512 页）；`gs_dx11_pages_estimate.h` 中的 `FastPageWidth/FastPageHeight` 覆盖 CT32/CT24/Z32/Z24（`64×32`）、CT16/CT16S/Z16/Z16S（`64×64`）、T8/T8H（`128×64`）、T4/T4HL/T4HH（`128×128`），单页均严格占 8 KiB。
   - **裁决**：实际 GPU 拷贝走 **1D Buffer 连续脏页合并 `CopySubresourceRegion`**（`D3D11_BOX{startByte, 0, 0, endByte, 1, 1}`，`DstX = startByte`），与 `PushGpu()` / `pullGpuInternal()` 口径完全一致且在拷贝期 PSM 无关；同时在 `gs_dx11_pages_estimate.h` 补齐 **PSM 页↔像素矩形换算函数**（`GetPsmPageGeometry` / `PageToPixelRect` / `EstimateTexturePages`），供纹理覆盖页裁剪、自检与后续 2D 缓存复用。

2. **独立 `mirrorDirty_` 页集与清位边界（核心防漏拷）**
   - **不可直接复用 `hostNewer_` 或 `gpuColor_ | gpuZ_`**，原因有二：
     - `PushGpu()` 上传后即清 `hostNewer_`，若镜像拷贝在 `PushGpu()` 之后读 `hostNewer_` 会完全漏拷 Host→Local 上传纹理；
     - `PullGpu()` / `PullGpuMasked()` 回拷后即清 `gpuColor_`/`gpuZ_`，跨帧 R2T 场景下若镜像依赖 `gpuColor_` 会在 `Present()` 后丢脏页；反之若镜像清 `gpuColor_` 会导致 `Present()` / `ReadVram()` 漏回拷。
   - **裁决**：在 `GSDx11Vram` 内维护独立位图 `mirrorDirty_` + 全量标记 `mirrorNeedsFullSync_`：

| 路径 | `hostNewer_` | `gpuColor_` / `gpuZ_` | `mirrorDirty_` | `mirrorNeedsFullSync_` |
| :--- | :--- | :--- | :--- | :--- |
| `Initialize()` / `Reset()` | `clearAll` / `setAll` | `clearAll` | `setAll` | `true`（强制首帧全量） |
| `PushGpu()` | 清位 | 清已上传页 | **OR 并入本次上传页** | 不变 |
| GPU Draw 完成 (`NoteGpuWrites`) | 不变 | OR 并入 `batchColor/Z` | **OR 并入 `batchColor \| batchZ`** | 不变 |
| `PullGpu()` / `PullGpuMasked()` | 清回拷页 | 清回拷页 | **不变**（回读不需要镜像） | 不变 |
| `CopyTextureMirror()` | 不变 | 不变 | **拷贝后 `clearAll`** | 拷贝后置 `false` |

3. **增量 vs 全量判定与回退**
   - 满足以下任一条件直接走整块 `CopyResource(texBuf_, gpuBuf_)`（零撕裂黑块兜底）：
     1. 开关关闭（`PS2X_DX11_INCREMENTAL_MIRROR` 默认 `0`，保持现有保守口径）；
     2. `mirrorNeedsFullSync_ == true`（`Initialize`/`Reset`/设备恢复/显式失效后首帧）；
     3. 脏页占比 ≥ 75%（`dirtyPages * 4 >= maxPages * 3`）或合并后连续段数 `> 32`（避免 HD 4400 驱动多段提交开销反超整块拷贝）；
     4. 任意段字节区间越界或未按 `StructureByteStride(4B)` 对齐。
   - 增量模式下若 `mirrorDirty_.isEmpty()` 或当前 `FlushPending()` 无纹理采样图元（`!anyTextured`），跳过本次镜像拷贝且**保留** `mirrorDirty_` 给下一次带纹理绘制。
   - **PSM 切换裁决**：因 `gpuBuf_`/`texBuf_` 均存原始 swizzle 字节，`tex0.psm` 切换仅改变 HLSL 解码寻址，不破坏 `texBuf_ == gpuBuf_` 字节等价性，故**不在 `tex0.psm` 切换时强制 4 MiB 全量失效**（否则每帧频繁切换 CT32/T8/T4 会让增量失效）；保留 `InvalidateTextureMirror()` 供 `Reset` / 设备恢复 / 异常诊断显式触发。

4. **采样一致性、屏障、并发锁与 Q1 异步回读顺序**
   - **D3D11 状态与绑定**：D3D11 即时上下文按提交顺序执行并由驱动隐式插入 hazard 屏障，无需 GL 式 `glMemoryBarrier`。但 `CopySubresourceRegion` / `CopyResource` 前必须同时解绑 `u0`（`gpuBuf_` UAV）与 `t1`（`texBuf_` SRV）——原 `UnbindUav()` 仅解绑了 `t0`，补丁中同步解绑 `t0..t1`。随后 `BindAndDrawGroup`/`BindAndDrawBatch` 再绑 `t1` 与 `u0` 并 `Draw`，确保 PS 绝不采样到半更新镜像。
   - **并发锁**：所有 `PushGpu` / `CopyTextureMirror` / `Draw` / `PullGpu` 均在 `GSDx11Backend::mtx_` 保护下串行进入即时上下文（锁序 `GS::m_stateMutex` → `GSDx11Backend::mtx_` → `GSCpuBackend`），无 `mirrorDirty_` 竞态。
   - **与 Q1 异步回读槽顺序**：帧内顺序为 `PushGpu(host→gpuBuf_)` → `CopyTextureMirror(gpuBuf_→texBuf_)` → `Draw(读 texBuf_，写 gpuBuf_)` → `NoteGpuWrites` → `[Present] EnqueueAsyncReadback(gpuBuf_→readStaging_[slot])`。`CopyTextureMirror` 与异步回读对 `gpuBuf_` 均为只读且不共享清位位图（回读只清 `gpuColor_/gpuZ_`，不清 `mirrorDirty_`），互不干扰；唯一红线是回读入队必须在当帧 `Draw` 之后、下一帧 `UpdateSubresource(gpuBuf_)` 之前。
   - **批内同写同读前提**：`FlushPending()` 循环中未在子组间插 `CopyTextureMirror`，依赖现有 `hwEvaluate` 用 `batchColorPages_` 拦截同批 R2T 重叠回退 CPU；若后续放开同批 R2T，必须在重叠子组边界拆分 flush 并补 `NoteGpuWrites` + `CopyTextureMirror`。

---

## 二、配置项与代码补丁

### 1. 配置项补丁（`gs_dx11_config.h` / `gs_dx11_config.cpp`）

- **落点 1**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h` → `struct GSDx11Config` 内追加字段（默认值 `false`，与现有保守全量口径一致）：

```cpp
    // Q3：纹理镜像增量拷贝开关；默认 false（保守整块 CopyResource），env PS2X_DX11_INCREMENTAL_MIRROR=1 开启。
    bool incrementalTextureMirror = false;
```

- **落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp` → `LoadGSDx11ConfigFromEnv()` 内读取 env（与现有 bool env 解析辅助函数同口径）：

```cpp
    // Q3：PS2X_DX11_INCREMENTAL_MIRROR=1 开启 texBuf_ 增量 CopySubresourceRegion；0/未设保持整块 CopyResource。
    if (const char *v = std::getenv("PS2X_DX11_INCREMENTAL_MIRROR"); v != nullptr && v[0] != '\0')
    {
        cfg.incrementalTextureMirror = (v[0] == '1' || v[0] == 't' || v[0] == 'T' || v[0] == 'y' || v[0] == 'Y');
    }
```

---

### 2. PSM 页↔矩形换算补丁（函数级追加）

- **落点**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h` 文件末尾追加（复用已有 `FastPageWidth` / `FastPageHeight` 口径，零重复定义）：

```cpp
// Q3：单页像素矩形描述（用于 PSM 页几何换算、纹理覆盖页估算与自检）
struct GSDx11PageRect
{
    uint32_t x = 0u;
    uint32_t y = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    bool valid = false;
};

// Q3：查询 PSM 对应的页像素宽高（8 KiB/页）与块像素宽高（256 B/块）。
// 覆盖 CT32/CT24/Z32/Z24 (64x32)、CT16/CT16S/Z16/Z16S (64x64)、T8/T8H (128x64)、T4/T4HL/T4HH (128x128)。
inline void GetPsmPageGeometry(uint8_t psm,
                               uint32_t &outPageW, uint32_t &outPageH,
                               uint32_t &outBlockW, uint32_t &outBlockH) noexcept
{
    outPageW = FastPageWidth(psm);
    outPageH = FastPageHeight(psm);
    switch (psm)
    {
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        outBlockW = 16u;
        outBlockH = 8u;
        break;
    case GS_PSM_T8:
    case GS_PSM_T8H:
        outBlockW = 16u;
        outBlockH = 16u;
        break;
    case GS_PSM_T4:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        outBlockW = 32u;
        outBlockH = 16u;
        break;
    default: // CT32 / CT24 / Z32 / Z24
        outBlockW = 8u;
        outBlockH = 8u;
        break;
    }
}

// Q3：将 VRAM 页号反算为指定 (baseBlocks, bw, psm) 缓冲坐标系下的 2D 像素瓦片矩形。
// baseBlocks 单位为 256B 块（fbp<<5 或 tex0.tbp0）；bw 单位为 64 像素（fbw/tbw）。
inline GSDx11PageRect PageToPixelRect(uint32_t pageIndex, uint32_t baseBlocks,
                                      uint32_t bw, uint8_t psm) noexcept
{
    GSDx11PageRect rect{};
    if (bw == 0u || pageIndex >= kGSDx11PageCount) return rect;

    uint32_t pageW = 0u, pageH = 0u, blockW = 0u, blockH = 0u;
    GetPsmPageGeometry(psm, pageW, pageH, blockW, blockH);
    if (pageW == 0u || pageH == 0u) return rect;

    // 与 EstimateTargetPagesFast 保持同一向上取整行跨页数，防 T8/T4 奇数 bw 漏列。
    const uint32_t stridePages = std::max<uint32_t>(1u, (bw * 64u + pageW - 1u) / pageW);
    const uint32_t basePage = (baseBlocks >> 5u) & (kGSDx11PageCount - 1u);
    const uint32_t relPage = (pageIndex - basePage) & (kGSDx11PageCount - 1u);

    const uint32_t tileCol = relPage % stridePages;
    const uint32_t tileRow = relPage / stridePages;
    rect.x = tileCol * pageW;
    rect.y = tileRow * pageH;
    rect.width = pageW;
    rect.height = pageH;
    rect.valid = true;
    return rect;
}

// Q3：计算纹理 (tbp0Blocks, tbw, psm, texW, texH) 覆盖的保守 VRAM 页集。
inline GSDx11PageSet EstimateTexturePages(uint32_t tbp0Blocks, uint32_t tbw, uint8_t psm,
                                          uint32_t texW, uint32_t texH) noexcept
{
    if (texW == 0u || texH == 0u) return GSDx11PageSet{};
    const uint32_t effTbw = tbw == 0u ? 1u : tbw;
    GSDx11Bbox box{};
    box.minX = 0;
    box.minY = 0;
    box.maxX = static_cast<int32_t>(texW - 1u);
    box.maxY = static_cast<int32_t>(texH - 1u);
    box.valid = true;
    return EstimateTargetPagesFast(tbp0Blocks, effTbw, psm, box);
}
```

---

### 3. 完整文件：`gs_dx11_vram.h` 与 `gs_dx11_vram.cpp`

=== FILE: src/lib/gs/dx11/gs_dx11_vram.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
// 来源：reply_11（r_b4f595dbb8de7f0e/rc_8b3b44d29b7e8ff6，4 Neon）+ Q3 纹理镜像增量拷贝补丁
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_types.h"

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
    // Q3：纹理镜像同步统计（区分全量、增量、空跳过与拷贝页/段数）
    uint64_t mirrorFullCopies = 0ull;
    uint64_t mirrorIncrCopies = 0ull;
    uint64_t mirrorSkipped = 0ull;
    uint64_t mirrorCopiedPages = 0ull;
    uint64_t mirrorCopyRegions = 0ull;
};

class GSDx11Vram
{
public:
    GSDx11Vram() = default;
    ~GSDx11Vram();

    GSDx11Vram(const GSDx11Vram &) = delete;
    GSDx11Vram &operator=(const GSDx11Vram &) = delete;

    bool Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device) noexcept;
    void Reset() noexcept;
    void Shutdown() noexcept;

    GSDx11PageSet &HostNewer() noexcept { return hostNewer_; }
    const GSDx11PageSet &HostNewer() const noexcept { return hostNewer_; }
    GSDx11PageSet &GpuColorPages() noexcept { return gpuColor_; }
    const GSDx11PageSet &GpuColorPages() const noexcept { return gpuColor_; }
    GSDx11PageSet &GpuZPages() noexcept { return gpuZ_; }
    const GSDx11PageSet &GpuZPages() const noexcept { return gpuZ_; }

    // Q3：增量镜像开关、失效重置、GPU 写入登记与状态只读查询
    void SetIncrementalMirror(bool enabled) noexcept { incrementalMirror_ = enabled; }
    bool IncrementalMirrorEnabled() const noexcept { return incrementalMirror_; }
    void InvalidateTextureMirror() noexcept;
    void NoteGpuWrites(const GSDx11PageSet &colorPages, const GSDx11PageSet &zPages) noexcept;
    const GSDx11PageSet &MirrorDirtyPages() const noexcept { return mirrorDirty_; }
    bool MirrorNeedsFullSync() const noexcept { return mirrorNeedsFullSync_; }

    void PushGpu() noexcept;
    void PullGpu() noexcept { pullGpuInternal(nullptr); }
    // P1-5：只回拷 dirty ∩ mask 的页集；mask 为空指针表示整块脏页。
    void PullGpuMasked(const GSDx11PageSet &mask) noexcept { pullGpuInternal(&mask); }
    // P1-1 + Q3：flush 前把 gpuBuf 同步到只读镜像供 PS 采样（t1）；默认按开关走增量或全量，
    // forceFull=true 强制整块 CopyResource。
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
        return hostVram_ != nullptr && vramSize_ > 0u && device_ != nullptr &&
               device_->Ready() && gpuBuf_ && readStaging_ && srv_ && uav_;
    }
    const GSDx11VramStats &Stats() const noexcept { return stats_; }

private:
    void pullGpuInternal(const GSDx11PageSet *mask) const noexcept;
    static bool ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                   uint32_t x, uint32_t y, uint32_t vramSize,
                                   uint32_t &outOffset, uint32_t &outBpp) noexcept;

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    uint32_t alignedSize_ = 0u;
    GSDx11Device *device_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11Buffer> gpuBuf_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> readStaging_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav_;
    // P1-1：只读纹理镜像（SRV 绑定，不做 UAV），从 gpuBuf_ 同步。
    Microsoft::WRL::ComPtr<ID3D11Buffer> texBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texSrv_;

    mutable GSDx11PageSet hostNewer_{};
    mutable GSDx11PageSet gpuColor_{};
    mutable GSDx11PageSet gpuZ_{};
    // Q3：独立镜像脏页集（记录 gpuBuf_ 相对 texBuf_ 更新过的页，不与 PushGpu/PullGpu 清位冲突）
    mutable GSDx11PageSet mirrorDirty_{};
    mutable bool mirrorNeedsFullSync_ = true;
    bool incrementalMirror_ = false;
    mutable bool uavBound_ = false;
    mutable GSDx11VramStats stats_{};
};
```
=== END FILE ===

=== FILE: src/lib/gs/dx11/gs_dx11_vram.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
// 版本：v2 + Q3 纹理镜像增量拷贝补丁
// v2/A4：host 侧 Read/WriteVram 已由后端委托 cpu_ swizzle 路径，本类内线性偏移仅为 UAV 侧占位；
// v2/A6：M1 UAV 路径不写深度（PS 只写颜色 UAV）；写 Z 收窄到二期 HW_RT（SV_Depth=float(zv)/16777216.0）。
// v1 来源：reply_12（r_2c6c945f7d7b2349/rc_09b9ba59a2af5f67）+ reply_26（A1，r_30a72e870a7b4206/rc_f9db10f56011582b）
#include "gs_dx11_vram.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace
{
// Q3：单次增量镜像允许的最大非连续 CopySubresourceRegion 段数；
// 超过此阈值时 HD 4400 驱动多段提交开销易反超单次 CopyResource，直接回退整块拷贝。
constexpr uint32_t kMaxMirrorIncrementalRuns = 32u;

struct MirrorByteRange
{
    uint32_t startByte = 0u;
    uint32_t endByte = 0u;
};
} // namespace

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
    const uint32_t numElements = alignedSize_ / 4u; // A1：对齐
WebChannel 会话已建立并关闭 (SID=KpJUdV...H7fw)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_68c2c4b5fe916c5b requestId=r_ad8cfa91658822a8 responseId=rc_98c0d3542f293e12
生成遥测: 出 4.6K tok · 解码 22.6 t/s (峰值 284) · 端到端 13.8 t/s · 首字 107.0s · 总 332.8s

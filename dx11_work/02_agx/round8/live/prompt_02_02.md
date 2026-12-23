# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q2 · R6-D2 CT32 非索引纹理解码槽位 + I_Z32 深度写（DX11）

## 背景与现状（HEAD 工作树；源码原文贴入，行号以贴入文件为准）

目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。新路径默认关，旧基线逐项一致；禁止游戏名/特定地址/图元/纹理尺寸特化。

### 现状缺口（round6 已核对）
- **CT32 非索引纹理**：R6-D2 只落了 PS Load 分支 + CB bit8（`PS2X_DX11_TEX_MIRROR_LAYOUT`）；当 `enableTexMirrorLayout=1` 时，B_Textured_CT32 场景 `colorDiff=800`——缺 R8G8B8A8_UNORM 解码 Texture2D + SRV 槽位的完整生命周期（创建/尺寸变化/失效/flush/槽满淘汰/PS 采样绑定）。round6 补丁只给了解码函数 `DecodeNonIndexedTextureToRgba8`/`UploadDecodedNonIndexedTexture`（见参考件），未接槽位管理与后端绑定。
- **I_Z32 深度**：当前 Z32/Z24 走 CPU 回退，未走 DX 深度写；`enableSwizzleZ32` 仅影响地址 swizzle 占位口径。需要给 DX 深度写最小路径 + 开关 + 验收口径。

### 现有可复用结构
- `GSDx11ClutState`：512×clutSlots R32_UINT CLUT 纹理 + R8_UINT 索引纹理缓存（`IdxTexKey`/`IdxTexEntry`/`kIdxCacheCapacity=16`，LRU `lastUseSeq` 淘汰），可作为非索引解码槽位的参照范式。
- `GSDx11Vram`：gpuBuf/srv/uav + 只读纹理镜像 texBuf_/texSrv_；脏页/回读槽/在途页集 `InFlightPages()`；镜像失效 `InvalidateTextureMirror()`。
- 后端深度路径：`OMSetDepthStencilState(GetDepthState(mapDepthFunc(ztst), !zmask))`（backend.cpp:1033/1102/1444）；PS `gs_uav_ps.hlsl`/`gs_uav_common.hlsl`。
- 自检：`dx11_compare_selfcheck.cpp`（离屏 compare，diff=0/65536 口径）。

## 要回答的问题（先结论后完整可编译补丁）

### ① CT32/CT24/CT16/CT16S 非索引解码槽位（完整生命周期）
参照 `GSDx11ClutState` 索引缓存范式，给出非索引解码纹理槽位管理（可放新 `GSDx11NonIndexedTex` 类或并入现有类，说明取舍）：
- 槽位键：`(tbp0, tbw, psm, w, h, vramWriteEpoch, ta0/ta1/aem, clutEpoch?)`；条目 `ComPtr<ID3D11Texture2D> + ComPtr<ID3D11ShaderResourceView> + allocW/allocH + lastUseSeq + coveredPages + uploadedEpoch`；容量上限与 LRU 淘汰口径（参照 16 槽，给内存上限估算）。
- 创建/复用：解码走 `GSMem::ReadCT32/ReadCT24/ReadCT16/ReadCT16S`（与 CPU Oracle 同套页/块/列查找表）生成 R8G8B8A8_UNORM 行优先缓冲；`UpdateSubresource` 子矩形上传；尺寸变化/地址别名/CLUT 或 TEXA 变化/host 写脏/`TextureFlush` 时失效重建。
- 绑定：PS 采样 t0（非索引 RGBA8 SRV）与 t1（CLUT，索引路径才用）互斥；槽满淘汰最旧条目并释放；解码/上传失败粘性回退基线（不触发整卡 OnDeviceLost）。
- 开关：`PS2X_DX11_TEX_MIRROR_LAYOUT`（默认 0；关时与基线逐项一致，槽位不创建/不上传/不绑定）；解码缓冲复用 scratch 避免热路径分配。
- 验收：开关开时 B_Textured_CT32 `colorDiff→0`（离屏 compare diff=0/65536）；关时 diff 口径与基线一致；补 CT24/CT16/CT16S 对照用例。

### ② I_Z32 / Z24 DX 深度写最小路径
- 判断 Z32/Z24 可否在 HD4400 上用 D3D11 深度纹理（`DXGI_FORMAT_R32_TYPELESS`/`D32_FLOAT` 或 `R24G8_TYPELESS`/`D24_UNORM_S8_UINT`）承接；不可行/能力不足时回退 CPU。
- 最小路径：RT 深度槽创建/按 ZBP 绑定/`zte/ztst/zmask/date/datm` 映射；深度值在 PS 输出/RT 附着的编码口径；与现有 `GetDepthState`/`OMSetDepthStencilState` 接线；深度读回（采样 RT 深度）与回拷边界。
- 开关：`PS2X_DX11_Z32_DEPTH`（默认 0）；关时走现有 CPU 回退逐项一致；给出离屏深度对照用例（Z 写/Z 测通过/拒绝/zmask 关写）。

### ③ 交付格式
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值、读取落点；保留 CPU/基线回退与能力探测。
- 禁止游戏名/特定地址/特定图元/纹理尺寸特化。

## 现状源码与参考件 FILE 块


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
// 来源：reply_11（r_b4f595dbb8de7f0e/rc_8b3b44d29b7e8ff6，4 Neon）
// Q1 补丁：双 staging + 双 D3D11_QUERY_EVENT 异步回读与强制同步收割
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
    // R6-D5：纹理镜像同步诊断计数（首帧全量、增量命中、空跳过、段数）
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
    // R6-D5：单次增量同步允许的最大连续段数；超过时回退整块 CopyResource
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
    // R6-D5：强制失效纹理镜像（Reset / 设备丢失恢复 / 跨路径全量交接使用）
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
    // R6-D14：从在途 UAV 异步回读槽剔除已被 HW_RT resolve 写回 hostVram_ 的页，防止旧槽倒灌覆盖
    void DiscardInFlightPages(const GSDx11PageSet &pages) const noexcept;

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

    enum class HarvestResult : uint8_t
    {
        Ready = 0u,
        Pending = 1u,
        Error = 2u,
    };

    struct MirrorByteRange
    {
        uint32_t startByte = 0u;
        uint32_t endByte = 0u;
    };

    // R6-D5：将 mirrorDirty_ 连续物理页合并为字节段；段数超限或边界非法返回 false 触发全量回退。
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
    // P1-1：只读纹理镜像（SRV 绑定，不做 UAV），CopyResource 自 gpuBuf_。
    Microsoft::WRL::ComPtr<ID3D11Buffer> texBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texSrv_;

    // Q1：双 staging + 双 D3D11_QUERY_EVENT 轮换槽（const 读路径需收割故标 mutable）。
    mutable std::array<StagingSlot, kStagingSlotCount> slots_{};
    mutable uint32_t writeSlot_ = 0u;
    mutable uint64_t nextSeq_ = 1ull;

    mutable GSDx11PageSet hostNewer_{};
    mutable GSDx11PageSet gpuColor_{};
    mutable GSDx11PageSet gpuZ_{};
    // R6-D5：独立镜像脏页集与首帧/失效全量标记（mutable 以便 const handleDeviceLost 立即失效）
    mutable GSDx11PageSet mirrorDirty_{};
    mutable bool mirrorNeedsFullSync_ = true;
    mutable bool uavBound_ = false;
    mutable GSDx11VramStats stats_{};
};

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h
// Q2：DX11 M1 UAV 路径 CLUT 与索引纹理资源管理。
// 1) 512 x clutSlots R32_UINT 环形 CLUT 纹理（t0）+ 512 项持久化 shadow CLUT；
// 2) R8_UINT 索引纹理缓存（t2），由 hostVram 经 GSMem 解码上传，避免在 HLSL 重复 swizzle。
// 资源创建失败仅粘性关闭 CLUT 路径，不触发整卡 OnDeviceLost。
#pragma once

#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <vector>
#include <wrl/client.h>

class GSDx11Device;

class GSDx11ClutState
{
public:
    static constexpr uint32_t kEntriesPerSlot = 512u;
    static constexpr uint32_t kIdxCacheCapacity = 16u;

    GSDx11ClutState() noexcept = default;
    ~GSDx11ClutState() { Shutdown(); }

    GSDx11ClutState(const GSDx11ClutState &) = delete;
    GSDx11ClutState &operator=(const GSDx11ClutState &) = delete;

    // 探测 R32_UINT / R8_UINT 格式能力并创建 512 x clutSlots 环形 CLUT 纹理。
    // 失败时置 ready_=false（粘性回退 CPU，不触发整卡设备丢失）。
    bool Initialize(GSDx11Device &device, const uint8_t *hostVram, uint32_t vramSize, uint32_t clutSlots) noexcept;
    void Shutdown() noexcept;
    void Reset() noexcept;

    bool Ready() const noexcept { return ready_ && !stickyFallback_; }
    const char *LastError() const noexcept { return lastError_; }

    // VRAM 内容被 Host->Local / WriteVram / ClearFramebuffer / TextureFlush 改动时调用。
    // 仅使索引纹理缓存与 CSM2 备忘录失效；保留 CSM1 shadow CLUT（硬件 CLUT 缓存独立于 VRAM）。
    void InvalidateVramCache() noexcept;

    // 响应 LoadClut：按 CLD(0..5)/CSM(0=CSM1,1=CSM2)/CPSM/CSA/CBW/COU/COV
    // 从 hostVram 解码并上传至下一环形槽，返回当前有效槽号与代次。
    bool LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, uint32_t vramWriteEpoch,
                  uint32_t &outSlot, uint32_t &outEpoch) noexcept;

    // CSM2 下游戏可能仅改 TEXCLUT 而不重发 TEX0；在 Submit 前校验并在必要时按需上传 CSM2 槽。
    bool EnsureCsm2ForDraw(const GSTex0Reg &tex0, const GSTexClutReg &texclut, uint32_t vramWriteEpoch,
                           uint32_t &outSlot, uint32_t &outEpoch) noexcept;

    // 获取或构建 (tbp0, tbw, psm, w, h, vramWriteEpoch) 对应的 R8_UINT 索引纹理 SRV（绑定到 t2）。
    ID3D11ShaderResourceView *EnsureIndexedTexSrv(const GSTex0Reg &tex0, uint16_t width, uint16_t height,
                                                  uint32_t vramWriteEpoch) noexcept;

    ID3D11ShaderResourceView *ClutSrv() const noexcept { return clutSrv_.Get(); }
    uint32_t CurrentSlot() const noexcept { return currentSlot_; }
    uint32_t CurrentEpoch() const noexcept { return clutEpoch_; }

    // R7-3：CSM1 最近一次上传的槽号/失效序号（CSM2 走独立游标，互不污染）。
    uint32_t Csm1Slot() const noexcept { return csm1Slot_; }
    uint32_t Csm1Epoch() const noexcept { return csm1Epoch_; }

private:
    struct IdxTexKey
    {
        uint32_t tbp0 = 0;
        uint8_t tbw = 0;
        uint8_t psm = 0;
        uint16_t width = 0;
        uint16_t height = 0;
        uint32_t vramEpoch = 0;

        bool operator==(const IdxTexKey &o) const noexcept
        {
            return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm &&
                   width == o.width && height == o.height && vramEpoch == o.vramEpoch;
        }
    };

    struct IdxTexEntry
    {
        bool valid = false;
        IdxTexKey key{};
        uint64_t lastUseSeq = 0;
        uint16_t allocW = 0;
        uint16_t allocH = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    void MarkStickyFallback(const char *reason) noexcept;
    uint32_t ReadClutEntryPacked(uint32_t cpsm, uint32_t cbp, uint32_t bw, uint32_t x, uint32_t y) const noexcept;
    uint8_t ReadIndexedTexel(uint8_t psm, uint32_t tbp0, uint32_t tbw, uint32_t x, uint32_t y) const noexcept;
    bool UploadClutRow(uint32_t slot, const uint32_t *entries512) noexcept;

    GSDx11Device *device_ = nullptr;
    const uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0;
    uint32_t clutSlots_ = 64u;

    bool ready_ = false;
    bool stickyFallback_ = false;
    bool hasUploadedAny_ = false;
    char lastError_[160]{};

    Microsoft::WRL::ComPtr<ID3D11Texture2D> clutTex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> clutSrv_;

    // 模拟 GS 硬件 1 KiB CLUT 缓存（统一展开为 512 x R32_UINT：RGB8 + 原始 A8/A1）
    std::array<uint32_t, kEntriesPerSlot> shadowClut_{};
    uint32_t currentSlot_ = 0;
    uint32_t clutEpoch_ = 1u;

    // R7-3：CSM1 / CSM2 各自独立的上传游标与代次，避免 CSM2 绘制后切回 CSM1 错采临时槽。
    uint32_t csm1Slot_ = 0;
    uint32_t csm1Epoch_ = 0;
    uint32_t csm2Slot_ = 0;
    uint32_t csm2Epoch_ = 0;

    // CLD=2/3/4/5 依赖的硬件 CBP0 / CBP1 寄存器镜像
    uint32_t cbp0_ = 0;
    uint32_t cbp1_ = 0;
    bool cbp0Valid_ = false;
    bool cbp1Valid_ = false;

    // CSM2 最近一次上传备忘录，避免同帧同参数重复上传
    bool csm2MemoValid_ = false;
    uint32_t csm2MemoEpoch_ = 0;
    uint32_t csm2MemoCbp_ = 0;
    uint8_t csm2MemoCpsm_ = 0;
    uint8_t csm2MemoPsm_ = 0;
    uint8_t csm2MemoCbw_ = 0;
    uint8_t csm2MemoCou_ = 0;
    uint16_t csm2MemoCov_ = 0;
    uint32_t csm2MemoSlot_ = 0;

    std::array<IdxTexEntry, kIdxCacheCapacity> idxCache_{};
    std::vector<uint8_t> scratchIdx_;
    uint64_t useSeq_ = 0;
};

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
// 来源：reply_17（r_faec27f7eac6785c/rc_4938017e8c48cb9d，段 1）
//       reply_18（r_2f12e359454646ea/rc_d653f635c36a915f，段 2）
//       reply_19（r_1f1c83d7da94c84a/rc_daff58ffdc8463e0，段 3，COMPLETED）
#include "runtime/gs/dx11/gs_dx11_backend.h"

#include "gs_dx11_device.h"
#include "gs_dx11_ring.h"
#include "gs_dx11_shaders.h"
#include "gs_dx11_batcher.h"
#include "gs_dx11_vram.h"
#include "gs_dx11_hwrt_resolve.h"
#include "gs_dx11_clut_state.h"
#include "runtime/gs/dx11/gs_dx11_regs.h"
#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/ps2_memory.h"

#include <bit>
#include <cstdio>
#include <cstring>

namespace
{
struct VsInputCpu
{
    float pos[2];
    float color[4];
    float tex[2];
    float q;
    uint32_t uv[2];
    float fog;
    float zDs[2];
};
static_assert(sizeof(VsInputCpu) == 56u, "VsInputCpu must match HLSL VsInput");

struct alignas(16) GsDrawCbCpu
{
    uint32_t fbInfo[4];
    uint32_t zInfo[4];
    uint32_t scissor[4];
    uint32_t texInfo[4];
    uint32_t texSize[4];
    uint32_t texClut[4];
    uint32_t texClamp[4];
    uint32_t alphaState[4];
    uint32_t flags[4];
    uint32_t bbox[4];
    uint32_t mask[4][4];
    float vPos[3][4];
    float vCol[3][4];
    float vTex[3][4];
    uint32_t vZBits[3][4];
};
static_assert(sizeof(GsDrawCbCpu) == 416u, "GsDrawCbCpu must match HLSL GsDrawCB (16B aligned)");
static_assert(sizeof(GsDrawCbCpu) % 16u == 0u, "GsDrawCbCpu cbuffer size must be 16B aligned");

bool IsIndexedTexPsmBackend(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H ||
           psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

// 脏页估计两套实现见 gs_dx11_pages_estimate.h（Precise 逐像素 swizzle；Fast 页步长保守上界）。

// P1-5：由 display1/2 与 dispfb1/2 计算显示矩形覆盖的 VRAM 页集（swizzle 地址口径）。
GSDx11PageSet ComputeDisplayPages(const GSRegisters *regs) noexcept
{
    GSDx11PageSet out{};
    if (regs == nullptr) return out;
    for (int slot = 0; slot < 2; ++slot)
    {
        const uint64_t dispfb = slot == 0 ? regs->dispfb1 : regs->dispfb2;
        const uint64_t display = slot == 0 ? regs->display1 : regs->display2;
        const uint32_t fbp = static_cast<uint32_t>(dispfb & 0x1FFu);
        const uint32_t fbw = static_cast<uint32_t>((dispfb >> 9) & 0x3Fu);
        const uint32_t psm = static_cast<uint32_t>((dispfb >> 15) & 0x1Fu);
        if (fbw == 0u) continue;
        const uint32_t dw = static_cast<uint32_t>((display >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display >> 23) & 0x0Fu);
        const uint32_t width = (dw + 1u) / (magh + 1u);
        const uint32_t height = dh + 1u;
        const GSMem::PixelOffsetFn offset = GSMem::TargetPixelOffset(psm);
        for (uint32_t y = 0u; y < height && y < 1024u; ++y)
        {
            for (uint32_t x = 0u; x < width && x < 2048u; ++x)
            {
                uint32_t byteOff;
                if (offset != nullptr)
                    byteOff = offset(fbp, fbw, x, y);
                else
                    byteOff = fbp * 256u + y * fbw * 64u * 4u + x * 4u;
                out.set(GSDx11PageSet::pageOfOffset(byteOff));
            }
        }
    }
    return out;
}

// R2-3：合批状态签名。连续图元该签名一致才合并进一次 Draw；任一 OM/纹理/混合状态
// 不同即拆批（避免把两套 OM 状态混在一次 Draw 里）。
// round2-fix P1-3：字段表与 FillCbFromBatch 实际打入 CB 的字段对齐，避免两份口径漂移。
struct DrawStateSig
{
    // 帧缓冲 / 深度目标
    uint32_t fbp = 0, fbw = 0, psm = 0, fbmsk = 0, zbp = 0, zpsm = 0;
    // 纹理基址/尺寸/CLUT 族
    uint32_t tex0Tbp0 = 0, tex0Tbw = 0, tex0Psm = 0, tex0Tw = 0, tex0Th = 0, tex0Csa = 0;
    uint32_t tex0Tfx = 0, tex0Tcc = 0, tex0Cbp = 0, tex0Cpsm = 0, tex0Cou = 0, tex0Cld = 0, tex0Csm = 0;
    // Q2：补齐 CSM2 的 cbw/cov 与 CLUT 槽号/失效序号，彻底阻断跨 CLUT 合批
    uint32_t texClutCbw = 0, texClutCov = 0, clutSlot = 0, clutEpoch = 0;
    // 纹理寻址 clamp
    uint64_t clampPack = 0; // wms|(wmt<<2)|(minu<<8)|(maxu<<24)|(minv<<40)|(maxv<<56) 打包比较
    // texa / tex1
    uint32_t texaPack = 0;  // ta0|(ta1<<8)
    uint32_t tex1Mmin = 0;
    // 混合 / prim 标志
    uint32_t alphaWord = 0, primWord = 0, flagsWord = 0;
    uint16_t scX0 = 0, scY0 = 0, scX1 = 0, scY1 = 0;
    uint8_t ztst = 0, zmask = 0, ate = 0, atst = 0, afail = 0;
    // 测试/状态族：date/pabe/fba/dthe/fge/aa1/scanmsk
    uint8_t date = 0, pabe = 0, fba = 0, dthe = 0, fge = 0, aa1 = 0, scanmsk = 0;
    // round3 B4：补齐此前漏入键的字段（与 CB 打包字段表共用同一真值，避免漂移）
    uint8_t aref = 0, datm = 0, aem = 0, colclamp = 0;
    uint16_t xyOffX = 0, xyOffY = 0;
    uint32_t tex1Pack = 0; // lcm|mxl<<1|mmag<<4|mtba<<5|l<<6|k<<8（k 为有符号 12 位打包）
    uint32_t fogPack = 0;  // fogR|fogG<<8|fogB<<16
    uint64_t dimx = 0;     // round6 R6-4：DIMX 完整 64 位（16 个 4-bit 槽），不再截断为 32 位
    uint32_t ctxt = 0;
    bool operator==(const DrawStateSig &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm && fbmsk == o.fbmsk && zbp == o.zbp && zpsm == o.zpsm &&
               tex0Tbp0 == o.tex0Tbp0 && tex0Tbw == o.tex0Tbw && tex0Psm == o.tex0Psm &&
               tex0Tw == o.tex0Tw && tex0Th == o.tex0Th && tex0Csa == o.tex0Csa &&
               tex0Tfx == o.tex0Tfx && tex0Tcc == o.tex0Tcc && tex0Cbp == o.tex0Cbp && tex0Cpsm == o.tex0Cpsm &&
               tex0Cou == o.tex0Cou && tex0Cld == o.tex0Cld && tex0Csm == o.tex0Csm &&
               texClutCbw == o.texClutCbw && texClutCov == o.texClutCov &&
               clutSlot == o.clutSlot && clutEpoch == o.clutEpoch &&
               clampPack == o.clampPack && texaPack == o.texaPack && tex1Mmin == o.tex1Mmin &&
               alphaWord == o.alphaWord && primWord == o.primWord && flagsWord == o.flagsWord &&
               scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
               ztst == o.ztst && zmask == o.zmask && ate == o.ate && atst == o.atst && afail == o.afail &&
               date == o.date && pabe == o.pabe && fba == o.fba && dthe == o.dthe && fge == o.fge &&
               aa1 == o.aa1 && scanmsk == o.scanmsk &&
               aref == o.aref && datm == o.datm && aem == o.aem && colclamp == o.colclamp &&
               xyOffX == o.xyOffX && xyOffY == o.xyOffY && tex1Pack == o.tex1Pack &&
               fogPack == o.fogPack && dimx == o.dimx && ctxt == o.ctxt;
    }
};

DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch, uint32_t clutSlot, uint32_t clutEpoch) noexcept
{
    const auto &gs = batch.state.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);
    DrawStateSig s{};
    s.fbp = gs.frame.fbp; s.fbw = gs.frame.fbw; s.psm = gs.frame.psm; s.fbmsk = gs.frame.fbmsk;
    s.zbp = gs.zbuf.zbp; s.zpsm = gs.zbuf.psm;
    s.tex0Tbp0 = gs.tex0.tbp0; s.tex0Tbw = gs.tex0.tbw; s.tex0Psm = gs.tex0.psm;
    s.tex0Tw = gs.tex0.tw; s.tex0Th = gs.tex0.th; s.tex0Csa = gs.tex0.csa;
    s.tex0Tfx = gs.tex0.tfx; s.tex0Tcc = gs.tex0.tcc;
    s.tex0Cbp = gs.tex0.cbp; s.tex0Cpsm = gs.tex0.cpsm; s.tex0Cou = batch.state.texclut.cou;
    s.tex0Cld = gs.tex0.cld; s.tex0Csm = gs.tex0.csm;
    s.texClutCbw = batch.state.texclut.cbw;
    s.texClutCov = batch.state.texclut.cov;
    s.clutSlot = clutSlot;
    s.clutEpoch = clutEpoch;
    s.clampPack = static_cast<uint64_t>(cl.wms) | (static_cast<uint64_t>(cl.wmt) << 2u) |
                  (static_cast<uint64_t>(cl.minu) << 8u) | (static_cast<uint64_t>(cl.maxu) << 24u) |
                  (static_cast<uint64_t>(cl.minv) << 40u) | (static_cast<uint64_t>(cl.maxv) << 56u);
    s.texaPack = static_cast<uint32_t>(batch.state.texa.ta0 | (batch.state.texa.ta1 << 8u));
    s.tex1Mmin = t1.mmin;
    s.alphaWord = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u) | (alpha.fix << 8u));
    const auto &pr = batch.state.prim;
    s.primWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) | ((pr.fst ? 1u : 0u) << 5));
    s.flagsWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) |
                                       ((batch.state.linearFilter ? 1u : 0u) << 5) | ((pr.fst ? 1u : 0u) << 6));
    s.scX0 = gs.scissor.x0; s.scY0 = gs.scissor.y0; s.scX1 = gs.scissor.x1; s.scY1 = gs.scissor.y1;
    s.ztst = test.ztst; s.zmask = gs.zbuf.zmask ? 1u : 0u;
    s.ate = test.ate ? 1u : 0u; s.atst = test.atst; s.afail = test.afail;
    s.date = test.date ? 1u : 0u;
    s.pabe = batch.state.pabe ? 1u : 0u;
    s.fba = DecodeFbaReg(gs.fba) ? 1u : 0u;
    s.dthe = DecodeDtheReg(batch.state.dthe) ? 1u : 0u;
    s.fge = pr.fge ? 1u : 0u;
    s.aa1 = pr.aa1 ? 1u : 0u;
    s.scanmsk = DecodeScanmskReg(batch.state.scanmsk);
    // round3 B4：补齐漏键字段
    s.aref = test.aref;
    s.datm = test.datm ? 1u : 0u;
    s.aem = batch.state.texa.aem ? 1u : 0u;
    s.colclamp = DecodeColclampReg(batch.state.colclamp) ? 1u : 0u;
    s.xyOffX = gs.xyoffset.ofx;
    s.xyOffY = gs.xyoffset.ofy;
    // round6 R6-4：mxl/l/k 显式掩码，避免上游脏高位污染相邻位；mmin 已单独存 tex1Mmin 入键比较。
    s.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                  (static_cast<uint32_t>(t1.mxl & 0x7u) << 1u) |
                  (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                  (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                  (static_cast<uint32_t>(t1.l & 0x3u) << 6u) |
                  (static_cast<uint32_t>(static_cast<uint16_t>(t1.k & 0xFFFu)) << 8u);
    s.fogPack = static_cast<uint32_t>(batch.state.fogR) |
                (static_cast<uint32_t>(batch.state.fogG) << 8u) |
                (static_cast<uint32_t>(batch.state.fogB) << 16u);
    s.dimx = batch.state.dimx;
    s.ctxt = pr.ctxt ? 1u : 0u;
    return s;
}

// 复用的 CB / 顶点填充：逐图元路径与合批路径共用，避免两份状态打包口径漂移。
void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlot, bool useIdxTex, bool enableEdgeCoverage,
                     bool enableTexMirrorLayout, bool enableSwizzleC16, bool enableSwizzleZ32) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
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
    // R6-D1/D2/D3：bit7=EDGE_COVERAGE、bit8=TEX_MIRROR_LAYOUT、bit9=SWIZZLE_C16、bit10=SWIZZLE_Z32；
    // 不改变 sizeof(GsDrawCbCpu)==416u，所有新位默认 0（旧路径零改动）
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (enableEdgeCoverage ? 128u : 0u) |
                  (enableTexMirrorLayout ? (1u << 8u) : 0u) |
                  (enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (enableSwizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = clutSlot;
    // g_flags.z：bit0=CSM2 标志，bit1=索引纹理走 t2(g_idxTex) 标志；不改变 sizeof(GsDrawCbCpu)==416u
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

void FillVertsFromBatch(VsInputCpu *verts, const GSPrimitiveBatch &b) noexcept
{
    // P0-2：TRIANGLELIST 拓扑，每图元 3 顶点（v0,v1,v2），图元间不插入连接点。
    for (uint32_t k = 0u; k < 3u; ++k)
    {
        const auto &sv = b.vertices[k];
        verts[k] = VsInputCpu{{sv.x, sv.y}, {float(sv.r), float(sv.g), float(sv.b), float(sv.a)},
                              {sv.s, sv.t}, sv.q, {sv.u, sv.v}, float(sv.fog), {float(sv.z), 0.0f}};
    }
}
} // namespace

GSDx11Backend::GSDx11Backend(const GSDx11Config &config) noexcept
    : config_(config), cpu_(std::make_unique<GSCpuBackend>())
{
    lastError_[0] = '\0';
}

GSDx11Backend::~GSDx11Backend()
{
    FlushPending();
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->Shutdown();
}

void GSDx11Backend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    displayRegs_ = regs;
    if (cpu_) cpu_->SetDisplayRegisters(regs);
}

void GSDx11Backend::SetCpuRasterThreads(uint32_t participants) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (cpu_) cpu_->SetRasterThreads(participants);
}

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
        return false;
    }
    vram_->SetSwizzleFlags(config_.enableSwizzleC16, config_.enableSwizzleZ32);
    // R6-D5：下发增量纹理镜像开关（默认 false 沿用整块 CopyResource）
    vram_->SetIncrementalMirror(config_.incrementalTextureMirror);
    // R6-D14：仅在 enableHwRt 显式开启时装配 HW_RT resolve 管理器；默认关路径不装配、行为不变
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
    // Q6：V2 batcher 子系统默认关；仅在 config 显式开启且 V2 shader 族编译成功时装配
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

    // Q2：仅开启 CLUT 开关时初始化；失败时仅粘性关闭 CLUT，不影响非索引 DX11 路径
    clutState_ = std::make_unique<GSDx11ClutState>();
    if (config_.enableClutSample)
    {
        (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);
    }
    return true;
}

void GSDx11Backend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!cpu_) cpu_ = std::make_unique<GSCpuBackend>();
    cpu_->SetAsync(config_.enableCpuAsync);
    if (displayRegs_ != nullptr) cpu_->SetDisplayRegisters(displayRegs_);
    cpu_->Initialize(vram, vramSize);

    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    deviceLost_ = false;

    if (TryInitializeDevice(vram, vramSize))
    {
        dxReady_ = true;
    }
    else
    {
        dxReady_ = false;
        if (constRing_) constRing_->Shutdown();
        if (vertexRing_) vertexRing_->Shutdown();
        if (shaders_) shaders_->Shutdown();
        if (vram_) vram_->Shutdown();
        if (device_) device_->Shutdown();
    }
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

    // 粘性 deviceLost_ 口径：设备已丢失时不在此处强行复活，维持 CPU 接管
    if (dxReady_ && !deviceLost_)
    {
        if (clutState_) clutState_->Reset();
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
    // R2-4：混合/纹理门默认仍关（未验风险回退 CPU）；env PS2X_DX11_HW_BLEND /
    // PS2X_DX11_TEXTURE_SAMPLE=1 时放开，走已有 mapBlend 与纹理 PSM/重叠判定。
    ctx.enableHwBlend = config_.hwBlendOpen;
    ctx.enableTextureSample = config_.enableTextureSampling;
    // Q2：配置开启且 clutState_ 就绪（未粘性回退）才放行索引纹理
    ctx.enableClutSample = config_.enableClutSample && (clutState_ && clutState_->Ready());
    ctx.enableCsm2Clut = config_.enableCsm2Clut;
    // v2/A5：hasZ 与 eval 放行条件一致——ZMSK=1 且 ZTST==1(Always) 才算使用深度
    const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
    ctx.hasZ = gs.zbuf.zmask && ctxTest.ztst == 1u;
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

void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    // P1-4 合批层级：累积由 sameStateBatching 独立控制（enableBatching 为总开关）。
    // 两个开关都关时才每图元先冲刷挂起图元、保证严格保序；任一开启即累积进 pending_。
    if (!config_.enableBatching && !config_.sameStateBatching && !pending_.empty()) FlushPending();

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
        // Q1：回退路径同步收割后检查设备粘性丢失，失败即走 OnDeviceLost 接管 CPU
        if (device_ && !device_->Ready()) OnDeviceLost("Submit fallback device lost");
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
        return;
    }

    uint32_t drawClutSlot = clutSlotCursor_;
    uint32_t drawClutEpoch = clutEpoch_;

    // Q2：索引纹理入队前完成 CSM2 槽更新与 R8_UINT 索引纹理就绪校验；
    // 若资源创建失败则仅粘性关闭 CLUT 并回退本图元至 CPU，不触发整卡 OnDeviceLost。
    const auto &st = batch.state;
    const auto &gs = st.context;
    if (st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm))
    {
        bool clutOk = (clutState_ && clutState_->Ready());
        if (clutOk && gs.tex0.csm != 0u)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            // R7-6：CSM2 预检回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit csm2 precheck device lost");
            clutOk = clutState_->EnsureCsm2ForDraw(
                gs.tex0, st.texclut, static_cast<uint32_t>(vramWriteEpoch_), drawClutSlot, drawClutEpoch);
            if (clutOk)
            {
                clutSlotCursor_ = drawClutSlot;
                clutEpoch_ = drawClutEpoch;
            }
        }
        else if (clutOk && gs.tex0.csm == 0u)
        {
            // R7-3：CSM1 绑定取 CLUT 模块自跟踪的 CSM1 槽/代次，不沿用可能被 CSM2 污染的游标。
            drawClutSlot = clutState_->Csm1Slot();
            drawClutEpoch = clutState_->Csm1Epoch();
            clutSlotCursor_ = drawClutSlot;
            clutEpoch_ = drawClutEpoch;
        }
        if (clutOk)
        {
            // R7-7：索引纹理读取前，若存在在途异步槽，先排干避免读到未回收旧 hostVram_。
            if (vram_ && vram_->HasInFlightPull())
            {
                FlushPending();
                vram_->PullGpu();
                if (device_ && !device_->Ready()) OnDeviceLost("Submit index-tex drain device lost");
            }
            clutOk = (clutState_->EnsureIndexedTexSrv(
                          gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_)) != nullptr);
        }
        if (!clutOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            // R7-6：CLUT/索引纹理回退回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit clut fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            clutMemoValid_ = false;
            if (clutState_) clutState_->InvalidateVramCache();
            return;
        }
    }

    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    if (IsBatcherV2Active())
    {
        const GSDx11BatchKey key = GSDx11BatcherV2::BuildBatchKey(batch, bm, drawClutSlot, drawClutEpoch, vramWriteEpoch_);
        if (!batcherV2_->CanMerge(batch, key, box, config_.enableHwRt))
        {
            if (!FlushBatcherV2Locked())
            {
                ++fallbackCount_;
                if (cpu_) cpu_->Submit(batch);
                if (vram_) vram_->HostNewer().setAll();
                ++vramWriteEpoch_;
                clutMemoValid_ = false;
                if (clutState_) clutState_->InvalidateVramCache();
                return;
            }
        }
        batcherV2_->Append(batch, key, bm, box);
    }
    else
    {
        pending_.push_back(PendingBatch{batch, bm, box, drawClutSlot, drawClutEpoch});
    }

    auto estimateColorPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：frame.fbp 为页单位，estimate 第一参数按块单位（256B/块）解释，先 <<5 换算。
        const uint32_t fbpBlocks = batch.state.context.frame.fbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(fbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.frame.psm, b);
        return EstimateTargetPagesFast(fbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.frame.psm, b);
    };
    auto estimateZPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：zbuf.zbp 为页单位，同样 <<5 转块单位再入 estimate。
        const uint32_t zbpBlocks = batch.state.context.zbuf.zbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(zbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.zbuf.psm, b);
        return EstimateTargetPagesFast(zbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.zbuf.psm, b);
    };
    batchColorPages_.orWith(estimateColorPages(box));
    // v2/A5：放行图元 zmask=1，深度页随 zmask 跟踪（只读 Z 测试已在 eval 门拒回 CPU）
    if (batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
}

void GSDx11Backend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // v2/A7：CLUT 备忘录追加比较纹理基址/宽度/PSM，避免 tbp0/tbw/psm 变化时误判同 CLUT
    const bool sameClut = clutMemoValid_ && clutMemoEpoch_ == vramWriteEpoch_ &&
                          lastClutTex0_.tbp0 == tex0.tbp0 && lastClutTex0_.tbw == tex0.tbw &&
                          lastClutTex0_.psm == tex0.psm &&
                          lastClutTex0_.cbp == tex0.cbp && lastClutTex0_.cpsm == tex0.cpsm &&
                          lastClutTex0_.csm == tex0.csm && lastClutTex0_.csa == tex0.csa &&
                          lastClutTex0_.cld == tex0.cld && lastClutReg_.cbw == texclut.cbw &&
                          lastClutReg_.cou == texclut.cou && lastClutReg_.cov == texclut.cov;
    if (sameClut)
    {
        ++clutSkipCount_;
        return;
    }

    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("LoadClut device lost");
    }
    if (cpu_) cpu_->LoadClut(tex0, texclut);

    if (dxReady_ && !deviceLost_ && config_.enableClutSample && clutState_ && clutState_->Ready())
    {
        uint32_t newSlot = clutSlotCursor_;
        uint32_t newEpoch = clutEpoch_;
        if (clutState_->LoadClut(tex0, texclut, static_cast<uint32_t>(vramWriteEpoch_), newSlot, newEpoch))
        {
            clutSlotCursor_ = newSlot;
            clutEpoch_ = newEpoch;
        }
    }
    else
    {
        clutSlotCursor_ = (clutSlotCursor_ + 1u) % config_.clutSlots;
        ++clutEpoch_;
    }
    lastClutTex0_ = tex0;
    lastClutReg_ = texclut;
    clutMemoEpoch_ = vramWriteEpoch_;
    clutMemoValid_ = true;
}

void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
    }
    if (command.direction == 0u || command.direction == 2u)
    {
        // R7-2：Host→Local 标全盘 hostNewer 前，先排干在途异步槽与残留 GPU 脏页，
        // 否则随后 PushGpu 会用旧 hostVram_ 覆写并剔除未收割的显示页/离屏脏页。
        if (vram_ && dxReady_ && !deviceLost_ &&
            (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
        {
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
        }
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    if (cpu_) cpu_->BeginTransfer(command);
}

void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    // R7-2：整图上传前先排干在途异步槽与残留 GPU 脏页，避免旧 hostVram_ 覆写在途显示页。
    if (vram_ && dxReady_ && !deviceLost_ &&
        (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("UploadImage device lost");
    }
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
}

void GSDx11Backend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (cpu_) cpu_->Flush();
    if (device_ && dxReady_ && !deviceLost_)
    {
        device_->NoteFlush();
        if (device_->CheckDeviceRemoved()) OnDeviceLost(device_->LastError());
    }
}

void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
    if (cpu_) cpu_->TextureFlush();
    // 同步 CPU 侧最新纹理上传至 GPU VRAM 副本
    if (vram_ && dxReady_ && !deviceLost_) vram_->PushGpu();
}

void GSDx11Backend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (reason == GSSyncReason::Reset)
    {
        Reset();
        if (cpu_) cpu_->Sync(reason);
        return;
    }
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ &&
        (reason == GSSyncReason::Finish || reason == GSSyncReason::LocalToHost ||
         reason == GSSyncReason::Presentation || reason == GSSyncReason::DebugReadback))
    {
        // R7-1：只要存在在途异步槽或残留 GPU 脏页，Sync 都必须排干；不能只看 gpuWroteSinceSync_，
        // 否则 Present 异步回读后未收割的槽与离屏脏页会被后续 Sync 跳过。
        const bool needPull = gpuWroteSinceSync_ || vram_->HasInFlightPull() ||
                              !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty();
        if (needPull)
        {
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("Sync device lost");
            // 仅在排干确认无在途槽且无残留脏页时才清标记；异步路径可能仍有在途槽，保留标记。
            if (!vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty())
                gpuWroteSinceSync_ = false;
        }
    }
    if (cpu_) cpu_->Sync(reason);
}

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 一期呈现边界：GPU 脏页 PullGpu 回拷 host 后由 CPU Present 产出 PresentationFrame 交 raylib；
    // 二期再议独立 IDXGISwapChain1。设备丢失时跳过 GPU 步骤直接返回 CPU 帧。
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        // P1-5：显示区域（display1/2 矩形）∩ GPU 脏页集再回拷；无 GPU 写（脏页空）则跳过。
        // regionPresentPull=false 时回退整块脏页回拷（旧行为）。
        if (vram_)
        {
            // Q1：asyncPull 且非回放比对时走非阻塞异步回读；enableCompare/回放比对强制同步。
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");
            // R6-D14：HW_RT (RTV/DSV) resolve 仅在装配且有脏/在途槽时触发；默认未装配，路径不变。
            if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
            {
                const bool ok = useAsyncPull
                                    ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                    : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                if (!ok) OnDeviceLost("Present hwrt resolve lost");
            }
            // R7-1：异步回读或保留离屏脏页时不得清 gpuWroteSinceSync_；
            // 仅同步路径且排干后无在途槽、无残留脏页才清标记。
            if (!useAsyncPull && !config_.regionPresentPull &&
                !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty() &&
                (!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight()))
            {
                gpuWroteSinceSync_ = false;
            }
        }
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
    }
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}

bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // GPU 清屏路径未验默认关，一期直接走 CPU 权威实现
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("ClearFramebuffer device lost");
    }
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    return ok;
}

uint32_t GSDx11Backend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("ConsumeLocalToHost device lost");
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
}

uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend*>(this)->FlushPending();
    // v2/A4：先 PullGpu 回拷 GPU 脏页，再走 cpu_ 的 PS2 swizzle 地址解析（vram_ 内线性偏移仅为占位）
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("ReadVram device lost");
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSDx11Backend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("WriteVram device lost");
        gpuWroteSinceSync_ = false;
    }
    // v2/A4：写路径同样经 cpu_ swizzle 落到 host VRAM，再整页标脏待 PushGpu
    if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
    if (vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend*>(this)->FlushPending();
    // 一期 host VRAM 为权威：先 PullGpu 回拷 GPU 脏页，再交给 CPU 侧快照，避免拿到 GPU 副本偏差
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("SnapshotVram device lost");
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->SnapshotVram(out);
}

GSTransferSnapshot GSDx11Backend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_ ? cpu_->GetTransferSnapshot() : GSTransferSnapshot{};
}

bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
{
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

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

    // R6-D1：开关开启时用 4 顶点 TRIANGLESTRIP 展开完整 g_bbox 四边形，
    // 消除 Draw(3)+TRIANGLELIST 导致的右下半盒截断；开关关闭时保持旧 Draw(3) 零改动。
    const bool useFullBboxQuad = config_.enableEdgeCoverage;
    const uint32_t drawVertCount = useFullBboxQuad ? 4u : 3u;

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    // R6-D13：先校验索引纹理/CLUT SRV 就绪再 Alloc，防止失败提前 return 导致 ring mapped_ 锁死
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(drawVertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    GsDrawCbCpu cb{};
    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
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
                  (st.prim.fst ? 64u : 0u) | (useFullBboxQuad ? 128u : 0u) |
                  (config_.enableTexMirrorLayout ? (1u << 8u) : 0u) |
                  (config_.enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (config_.enableSwizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = item.clutSlot;
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (isIndexed ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(item.bbox.minX);
    cb.bbox[1] = static_cast<uint32_t>(item.bbox.minY);
    cb.bbox[2] = static_cast<uint32_t>(item.bbox.maxX);
    cb.bbox[3] = static_cast<uint32_t>(item.bbox.maxY);
    // cb.mask[4][4] 已零初始化，保留 16B 步长掩码槽供后续扩展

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
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);
    if (useFullBboxQuad)
    {
        // 占位填充第 4 顶点，防止 IA 读取 vid=3 时触发 D3D11 调试层越界告警
        verts[3] = verts[2];
    }

    // D3D11 要求 Draw 前解除动态缓冲映射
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

    // 绑定 t0(512xclutSlots R32_UINT)、t1(非索引纹理)、t2(索引纹理 R8_UINT)
    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
        idxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    // D3D11 PS UAV 通过 OMSetRenderTargetsAndUnorderedAccessViews 绑至 u0
    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(drawVertCount, 0u); // 单图元：旧路径 3 顶点 TRIANGLELIST；R6-D1 开 4 顶点 TRIANGLESTRIP

    // 绘制结束显式解绑 UAV 与 t0..t3 SRV，防止驱动状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}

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
    if (gIsIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        gClutSrv = clutState_->ClutSrv();
        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
    }

    // 同状态组共享一次 RS/IA Layout/VS/PS/Samplers/SRVs/Blend/Depth/UAV 绑定
    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    ID3D11ShaderResourceView *srvs[4] = {
        gClutSrv,
        (config_.enableTextureSampling && !gIsIndexed) ? vram_->TexSrv() : nullptr,
        gIdxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
    {
        const float bf[4] = {first.blend.blendFactor, first.blend.blendFactor,
                             first.blend.blendFactor, first.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(first.batch.state.context.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !first.batch.state.context.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    bool ok = true;
    const UINT stride = sizeof(VsInputCpu);
    if (config_.enableEdgeCoverage)
    {
        // R6-D1：M1 UAV 路径下 PS 从 GsDrawCB 读取单三角形顶点与 bbox，
        // 组内逐图元更新 CB 并以 TRIANGLESTRIP + Draw(4,0) 展开完整 bbox，
        // 同步修复单图元半盒截断与多图元合批只写 first.batch 的缺陷。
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
                            config_.enableTexMirrorLayout, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32);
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
        // 现状路径（PS2X_DX11_EDGE_COVERAGE=0 默认零改动）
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
                            config_.enableTexMirrorLayout, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32);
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

    // 绘制结束解绑 UAV 与 t0..t3 SRV，防止状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return ok;
}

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
            if (!config_.incrementalTextureMirror ||
                (config_.enableTextureSampling && anyDirectTextured))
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
                // 新图元与当前批内任一已入队图元 bbox 相交即拆批（agx round5 复核：
                // 仅判相邻会漏拆 A-C 跨接，必须与批内全部已有图元比较），保证后提交
                // 图元覆盖前者的写序。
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
    if (vertexRing_ && constRing_)
    {
        const GSDx11RingStats &rs = vertexRing_->Stats();
        const GSDx11RingStats &cs = constRing_->Stats();
        std::fprintf(stderr,
                     "  ring vtx(wrap=%llu disc=%llu noOw=%llu fb=%llu fail=%llu) "
                     "cb(wrap=%llu disc=%llu fail=%llu)\n",
                     static_cast<unsigned long long>(rs.wrapCount),
                     static_cast<unsigned long long>(rs.discardCount),
                     static_cast<unsigned long long>(rs.noOverwriteCount),
                     static_cast<unsigned long long>(rs.discardFallbackCount),
                     static_cast<unsigned long long>(rs.mapFailCount),
                     static_cast<unsigned long long>(cs.wrapCount),
                     static_cast<unsigned long long>(cs.discardCount),
                     static_cast<unsigned long long>(cs.mapFailCount));
    }
    for (size_t i = 0u; i < rejectCounts_.size(); ++i)
    {
        if (rejectCounts_[i] != 0u)
            std::fprintf(stderr, "  reject[%s]=%llu\n",
                         RejectReasonName(static_cast<GSDx11RejectReason>(i)),
                         static_cast<unsigned long long>(rejectCounts_[i]));
    }
}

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
    };

    if (!dxReady_ || deviceLost_ || !device_ || !device_->Ready() || !shaders_ ||
        !shaders_->ReadyV2() || !vram_ || !vram_->Ready())
    {
        replayAllToCpu();
        return false;
    }

    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        vram_->CopyTextureMirror();
    }
    vram_->UnbindUav();

    const GSPrimitiveBatch &rep = batcherV2_->PendingSources().front();
    const auto &st = rep.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) { replayAllToCpu(); return false; }
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight,
                                                 static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) { replayAllToCpu(); return false; }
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

    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
        idxSrv,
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

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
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
    ctx->VSSetShaderResources(0u, 4u, nullSrvs);

    vram_->GpuColorPages().orWith(batchColorPages_);
    vram_->GpuZPages().orWith(batchZPages_);
    gpuWroteSinceSync_ = true;
    batcherV2_->ClearPending();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
    return true;
}

void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
{
    deviceLost_ = true;
    dxReady_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->MarkLost(true, reason, 0);
}

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config)
{
    return std::make_unique<GSDx11Backend>(config);
}

std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs)
{
    const GSDx11Config &cfg = LoadGSDx11ConfigFromEnv();
    if (cfg.backend == GSDx11BackendChoice::Dx11)
    {
        auto dx = std::make_unique<GSDx11Backend>(cfg);
        if (displayRegs != nullptr) dx->SetDisplayRegisters(displayRegs);
        return dx;
    }
    auto cpu = std::make_unique<GSCpuBackend>();
    if (displayRegs != nullptr) cpu->SetDisplayRegisters(displayRegs);
    return cpu;
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
// 来源：reply_15（r_01345860203e581d/rc_3b425eec3a8e4ac2，4 Neon；回执阶段 STREAMING，正文自检完整，待编译验证）
// Target: ps_5_0, Entry: psMain（纯 UAV 写回 Pass 无 RTV 绑定，SM5.0 入口返回 void）
// 已由 C++ hwEvaluate 回退 CPU，本着色器不处理：
//   DATE / ATE / AFAIL!=KEEP / PABE / FBA / FGE / DTHE / COLCLAMP=MASK / FBMSK / 线点精灵
// 【待实测风险】：
//   1) INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；2) ZTST 反深度前提；
//   3) TEX1.mmin 过滤口径；4) HIGHLIGHT(tfx>=2) 归一化；
//   5) 深度管线缺口（VS z=0.0 / PS 不写 SV_Depth / 整数 Z 比较口径）

#include "gs_uav_common.hlsl"

bool IsIndexedTexPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T8 || psm == PSM_T8H || psm == PSM_T4HL || psm == PSM_T4HH;
}

bool IsT4FamilyPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T4HL || psm == PSM_T4HH;
}

uint4 ApplyNonIndexedTexAlpha(uint4 outCol, uint psm)
{
    if (psm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (aem && rgbZero) ? 0u : ta0;
    }
    else if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (outCol.a >= 0x80u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    return outCol;
}

// R6-D2：按整数 texel 坐标读取已解 swizzle 的 R8G8B8A8_UNORM 纹理，不依赖槽位物理尺寸
uint4 FetchNonIndexedTexel(uint2 tc, uint psm)
{
    float4 sampled = g_texTex.Load(int3(int(tc.x), int(tc.y), 0));
    uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
    return ApplyNonIndexedTexAlpha(outCol, psm);
}

uint4 FetchIndexedTexel(uint2 tc)
{
    uint psm = g_texInfo.z;
    uint cpsm = g_texClut.y;
    uint csa = g_texClut.w;
    bool isCsm2 = (g_flags.z & CLUT_FLAG_CSM2) != 0u;
    bool useIdxTex = (g_flags.z & CLUT_FLAG_USE_IDXTEX) != 0u;

    // 从 t2(R8_UINT) 精确读取 C++ GSMem 解码后的索引，无浮点舍入误差
    uint rawIdx = useIdxTex
                      ? g_idxTex.Load(int3(int(tc.x), int(tc.y), 0))
                      : uint(clamp(g_texTex.Load(int3(int(tc.x), int(tc.y), 0)).r * 255.0f + 0.5f, 0.0f, 255.0f));

    bool isT4 = IsT4FamilyPsm(psm);
    bool isClut16 = (cpsm == PSM_CT16 || cpsm == PSM_CT16S);
    uint idx = isT4 ? (rawIdx & 0xFu) : (rawIdx & 0xFFu);

    if (!isCsm2)
    {
        // CSM1：16-bit CLUT 为 512 项（csa 为 5-bit 0..31），32-bit CLUT 为 256 项
        if (isClut16)
        {
            idx = (idx + ((csa & 0x1Fu) * 16u)) & 0x1FFu;
        }
        else if (isT4)
        {
            idx = (idx + ((csa & 0xFu) * 16u)) & 0xFFu;
        }
        else
        {
            idx = idx & 0xFFu;
        }
    }
    // CSM2：C++ 侧已按 cbw/cou/cov 提取到当前槽 [0..count-1]，直接用 idx 查表

    uint packed = g_clutTex.Load(int3(int(idx), int(g_flags.y), 0));
    uint4 col = uint4(packed & 0xFFu,
                      (packed >> 8u) & 0xFFu,
                      (packed >> 16u) & 0xFFu,
                      (packed >> 24u) & 0xFFu);

    // 按当前 TEXA(ta0/ta1/aem) 实时展开 16-bit / 24-bit CLUT Alpha
    if (isClut16)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (col.a != 0u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    else if (cpsm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (aem && rgbZero) ? 0u : ta0;
    }
    return col;
}

uint4 SampleTex(float uCoord, float vCoord)
{
    uint2 dim = max(g_texSize.xy, uint2(1u, 1u));
    uint psm = g_texInfo.z;
    // 线性过滤仅在 FLAG_LINEAR 开启且 TEX1.mmin 非 min 档时启用
    bool useLinear = ((g_flags.x & FLAG_LINEAR) != 0u) && (g_texClamp.w < 2u);

    if (IsIndexedTexPsm(psm))
    {
        if (!useLinear)
        {
            uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
            return FetchIndexedTexel(tc);
        }
        float fx = uCoord - 0.5f;
        float fy = vCoord - 0.5f;
        int x0 = int(floor(fx));
        int y0 = int(floor(fy));
        float ax = frac(fx);
        float ay = frac(fy);
        float4 c00 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0), dim)));
        float4 c10 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0), dim)));
        float4 c01 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0 + 1), dim)));
        float4 c11 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0 + 1), dim)));
        float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
        return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
    }

    // R6-D2 门控路径（PS2X_DX11_TEX_MIRROR_LAYOUT=1）：整数 Load + 4-tap ClampWrap 双线性
    if ((g_flags.x & FLAG_TEX_MIRROR_LAYOUT) != 0u)
    {
        if (!useLinear)
        {
            uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
            return FetchNonIndexedTexel(tc, psm);
        }
        float fx = uCoord - 0.5f;
        float fy = vCoord - 0.5f;
        int x0 = int(floor(fx));
        int y0 = int(floor(fy));
        float ax = frac(fx);
        float ay = frac(fy);
        float4 c00 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0, y0), dim), psm));
        float4 c10 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0 + 1, y0), dim), psm));
        float4 c01 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0, y0 + 1), dim), psm));
        float4 c11 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0 + 1, y0 + 1), dim), psm));
        float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
        return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
    }

    // 现状路径（PS2X_DX11_TEX_MIRROR_LAYOUT=0 默认零改动）
    uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
    float2 uvNorm = (float2(tc) + 0.5f) / float2(dim);
    float4 sampled = useLinear
                         ? g_texTex.SampleLevel(g_sampLinear, uvNorm, 0.0f)
                         : g_texTex.SampleLevel(g_sampPoint, uvNorm, 0.0f);
    uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
    return ApplyNonIndexedTexAlpha(outCol, psm);
}

void psMain(GsvIn pin)
{
    // 1. Scissor 裁剪
    uint px = uint(pin.position.x);
    uint py = uint(pin.position.y);
    if (px < g_scissor.x || px > g_scissor.z || py < g_scissor.y || py > g_scissor.w) discard;

    // 像素中心重心坐标
    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = g_vPos[0].xy;
    float2 v1 = g_vPos[1].xy;
    float2 v2 = g_vPos[2].xy;

    float w0 = 0.0f;
    float w1 = 0.0f;
    float w2 = 0.0f;
    if ((g_flags.x & FLAG_EDGE_COVERAGE) != 0u)
    {
        // R6-D1：逐行对齐 gs_cpu_backend.cpp DrawTriangle ——
        // 1) 以 v2 为基准顶点求 denom，退化阈值 abs(denom) < 0.001f；
        // 2) winding * invAbsDenom 乘法顺序求 w0/w1，w2 = 1 - w0 - w1；
        // 3) kEdgeEpsilon = 1.0e-4f 内扩容差，消除贴边/接缝漏像素。
        float denom = (v1.y - v2.y) * (v0.x - v2.x) + (v2.x - v1.x) * (v0.y - v2.y);
        if (abs(denom) < 0.001f) discard;

        float winding = (denom < 0.0f) ? -1.0f : 1.0f;
        float invAbsDenom = 1.0f / abs(denom);
        w0 = (((v1.y - v2.y) * (p.x - v2.x) + (v2.x - v1.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w1 = (((v2.y - v0.y) * (p.x - v2.x) + (v0.x - v2.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w2 = 1.0f - w0 - w1;
        if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f) discard;
    }
    else
    {
        // 现状路径（PS2X_DX11_EDGE_COVERAGE=0 默认零改动）
        float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
        if (area == 0.0f) discard;

        w1 = ((v2.x - v0.x) * (p.y - v0.y) - (v2.y - v0.y) * (p.x - v0.x)) / (-area);
        w2 = ((v1.x - v0.x) * (p.y - v0.y) - (v1.y - v0.y) * (p.x - v0.x)) / area;
        w0 = 1.0f - w1 - w2;
        if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) discard;
    }

    // 双单精度 Z 重心插值 + 整数 Z 测试
    float2 z0 = dsFromDoubles(g_vZBits[0].x, g_vZBits[0].y);
    float2 z1 = dsFromDoubles(g_vZBits[1].x, g_vZBits[1].y);
    float2 z2 = dsFromDoubles(g_vZBits[2].x, g_vZBits[2].y);
    float2 zd = dsAdd(z0, dsAdd(dsMul(dsSub(z1, z0), float2(w1, 0.0f)),
                                dsMul(dsSub(z2, z0), float2(w2, 0.0f))));
    uint zv = uint(max(0.0f, (zd.x + zd.y) + 0.5f));

    uint zPsm = g_zInfo.y;
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    // R6-D3：按 FLAG_SWIZZLE_Z32 分派 Z32/Z24 swizzle 或旧线性地址
    uint zAddr = AddrZBufferBytes(g_zInfo.x, g_fbInfo.y, px, py, zPsm, g_flags.x);
    uint zWord = g_vram[zAddr >> 2u];
    uint zOld = (zBpp == 2u) ? ReadVram16(zAddr)
                             : ((zPsm == PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    zv &= zMaskVal;

    uint ztst = g_zInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;

    // 2-3. 顶点颜色插值 + 纹理取样与合成
    float4 cVert = ((g_flags.x & FLAG_IIP) != 0u)
                       ? (g_vCol[0] * w0 + g_vCol[1] * w1 + g_vCol[2] * w2)
                       : g_vCol[2];
    uint4 src = uint4(clamp(cVert + 0.5f, 0.0f, 255.0f));

    if ((g_flags.x & FLAG_TME) != 0u)
    {
        float uC = 0.0f;
        float vC = 0.0f;
        if ((g_flags.x & FLAG_FST) != 0u)
        {
            float2 uv = g_vTex[0].zw * w0 + g_vTex[1].zw * w1 + g_vTex[2].zw * w2;
            uC = uv.x / 16.0f;
            vC = uv.y / 16.0f;
        }
        else
        {
            float2 st = g_vTex[0].xy * w0 + g_vTex[1].xy * w1 + g_vTex[2].xy * w2;
            float qVal = max(g_vPos[0].z * w0 + g_vPos[1].z * w1 + g_vPos[2].z * w2, 1e-6f);
            uC = (st.x / qVal) * float(g_texSize.x);
            vC = (st.y / qVal) * float(g_texSize.y);
        }
        uint4 texel = SampleTex(uC, vC);
        bool tcc = (g_alphaState.w != 0u);
        if (g_texInfo.w == 0u) // MODULATE
        {
            src.rgb = min((src.rgb * texel.rgb) >> 7u, uint3(255u, 255u, 255u));
            if (tcc) src.a = min((src.a * texel.a) >> 7u, 255u);
        }
        else // DECAL（tfx>=2 HIGHLIGHT 已由 C++ 侧回退）
        {
            src.rgb = texel.rgb;
            if (tcc) src.a = texel.a;
        }
    }

    // 【待实测】FGE 雾化一期由 C++ 准入层回退；pin.fog 仅保留透传占位

    // 4. 混合（Cs/Cd/0/FIX；不支持组合已在准入层回退，此处保守默认）
    uint fbPsm = g_fbInfo.z;
    uint fbBpp = IsPsm16(fbPsm) ? 2u : 4u;
    // R6-D3：按 FLAG_SWIZZLE_C16 分派 CT16/CT16S swizzle 或旧线性地址
    uint fbAddr = AddrColorBufferBytes(g_fbInfo.x, g_fbInfo.y, px, py, fbPsm, g_flags.x);
    uint fbWord = g_vram[fbAddr >> 2u];
    uint rawDst = (fbBpp == 2u) ? ReadVram16(fbAddr) : fbWord;
    uint4 dst = UnpackPsmColor(rawDst, fbPsm);

    uint4 outCol = src;
    if ((g_flags.x & FLAG_ABE) != 0u)
    {
        uint aSel = g_alphaState.x & 3u;
        uint bSel = (g_alphaState.x >> 2u) & 3u;
        uint cSel = (g_alphaState.x >> 4u) & 3u;
        uint dSel = (g_alphaState.x >> 6u) & 3u;
        int3 ca = (aSel == 0u) ? int3(src.rgb) : ((aSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cb = (bSel == 0u) ? int3(src.rgb) : ((bSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cd = (dSel == 0u) ? int3(src.rgb) : ((dSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int cf = (cSel == 0u) ? int(src.a) : int(g_alphaState.y);
        outCol.rgb = uint3(clamp(((ca - cb) * cf) / 128 + cd, 0, 255));
    }

    // 5. 写回 VRAM（FBMSK 已在准入层拦截；32-bit 单图元无竞争直写，16-bit 原子 RMW）
    uint packed = PackPsmColor(outCol, fbPsm);
    if (fbBpp == 2u)
    {
        WriteVram16Atomic(fbAddr, packed);
    }
    else
    {
        g_vram[fbAddr >> 2u] = (fbPsm == PSM_CT24)
                                   ? ((fbWord & 0xFF000000u) | (packed & 0x00FFFFFFu))
                                   : packed;
    }

    // 写回深度（g_zInfo.w == 0 即 zmask==false 时写入）
    if (g_zInfo.w == 0u)
    {
        if (zBpp == 2u) WriteVram16Atomic(zAddr, zv);
        else g_vram[zAddr >> 2u] = (zPsm == PSM_Z24) ? ((zWord & 0xFF000000u) | (zv & 0x00FFFFFFu)) : zv;
    }
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
// 来源：reply_14（r_5cb8f14a4dfdf1f6/rc_20850cfdd5fa1644，4 Neon，COMPLETED 整文件）
// SM5.0 M1 UAV 公共头：禁用 fp64、禁用 fragment interlock、cbuffer 严格 16B 对齐

static const uint PSM_CT32  = 0u;
static const uint PSM_CT24  = 1u;
static const uint PSM_CT16  = 2u;
static const uint PSM_CT16S = 10u;
static const uint PSM_T8    = 19u;
static const uint PSM_T4    = 20u;
static const uint PSM_T8H   = 27u;
static const uint PSM_T4HL  = 36u;
static const uint PSM_T4HH  = 44u;
static const uint PSM_Z32   = 48u;
static const uint PSM_Z24   = 49u;
static const uint PSM_Z16   = 50u;
static const uint PSM_Z16S  = 58u;

static const uint FLAG_ABE       = 1u << 0u;
static const uint FLAG_IIP       = 1u << 1u;
static const uint FLAG_TME       = 1u << 2u;
static const uint FLAG_FGE       = 1u << 3u;
static const uint FLAG_AEM       = 1u << 4u;
static const uint FLAG_LINEAR    = 1u << 5u;
static const uint FLAG_FST       = 1u << 6u;
// R6-D1：边覆盖/重心对齐门控位（由 PS2X_DX11_EDGE_COVERAGE 控制，默认 0）
static const uint FLAG_EDGE_COVERAGE = 1u << 7u;
// R6-D2：非索引纹理经 C++ GSMem 解 swizzle 上传 + Load 采样门控位（PS2X_DX11_TEX_MIRROR_LAYOUT，默认 0）
static const uint FLAG_TEX_MIRROR_LAYOUT = 1u << 8u;
// R6-D3：CT16/CT16S 与 Z32/Z24 swizzle 地址门控位（PS2X_DX11_SWIZZLE_C16 / PS2X_DX11_SWIZZLE_Z32，默认 0）
static const uint FLAG_SWIZZLE_C16       = 1u << 9u;
static const uint FLAG_SWIZZLE_Z32      = 1u << 10u;

// g_flags.z 子标志
static const uint CLUT_FLAG_CSM2       = 1u << 0u;
static const uint CLUT_FLAG_USE_IDXTEX = 1u << 1u;

cbuffer GsDrawCB : register(b0)
{
    uint4  g_fbInfo;      // x=fbp(块号), y=fbw(64px单位), z=fbPsm, w=fbmsk
    uint4  g_zInfo;       // x=zbp(块号), y=zPsm, z=ztst(0..3), w=zmask(0写/1禁写)
    uint4  g_scissor;     // x=x0, y=y0, z=x1, w=y1
    uint4  g_texInfo;     // x=tbp0(字节), y=tex0.tbw, z=tex0.psm, w=tex0.tfx
    uint4  g_texSize;     // x=textureWidth, y=textureHeight, z=tex0.tw, w=tex0.th
    uint4  g_texClut;     // x=cbp, y=cpsm, z=cou, w=csa
    uint4  g_texClamp;    // x=wms|(wmt<<2), y=minu|(maxu<<16), z=minv|(maxv<<16), w=tex1.mmin
    uint4  g_alphaState;  // x=a|(b<<2)|(c<<4)|(d<<6), y=fix, z=ta0|(ta1<<8), w=tcc
    uint4  g_flags;       // x=FLAG_* 打包位, y=clutRow, z=CLUT_FLAG_*, w=0
    uint4  g_bbox;        // x=minX, y=minY, z=maxX, w=maxY
    uint4  g_mask[4];     // 16B 步长对齐掩码数组（禁止 uint[16]）
    float4 g_vPos[3];     // xy=屏幕坐标, z=q, w=fog
    float4 g_vCol[3];     // rgba (0..255)
    float4 g_vTex[3];     // xy=st, zw=uv
    uint4  g_vZBits[3];   // x=double lo32, y=double hi32, zw=0
};

RWStructuredBuffer<uint> g_vram : register(u0);
Texture2D<uint>          g_clutTex : register(t0); // 512 x clutSlots R32_UINT 环形 CLUT
Texture2D                g_texTex  : register(t1); // 非索引纹理 SRV
Texture2D<uint>          g_idxTex  : register(t2); // 索引纹理 R8_UINT（C++ 经 GSMem 解 swizzle）
SamplerState             g_sampPoint  : register(s0);
SamplerState             g_sampLinear : register(s1);

struct VsInput
{
    float2 pos   : POSITION;
    float4 color : COLOR;
    float2 tex   : TEXCOORD0;
    float  q     : TEXCOORD1;
    uint2  uv    : TEXCOORD2;
    float  fog   : TEXCOORD3;
    float2 zDs   : TEXCOORD4; // 双单精度 Z (hi, lo)
};

struct GsvIn
{
    float4 position : SV_Position;
    float4 color    : COLOR;
    float2 tex      : TEXCOORD0;
    float  q        : TEXCOORD1;
    float2 uv       : TEXCOORD2;
    float  fog      : TEXCOORD3;
    float2 zDs      : TEXCOORD4;
};

// --- Double-Single (48-bit 有效尾数，替代 Haswell 缺失的 fp64 shader ops) ---
// 【待实测】整数 Z 比较口径、深度管线缺口（VS z=0.0 / PS 不写 SV_Depth）
float2 dsTwoSum(float a, float b)
{
    float s = a + b;
    float v = s - a;
    float e = (a - (s - v)) + (b - v);
    return float2(s, e);
}

float2 dsAdd(float2 a, float2 b)
{
    float2 s = dsTwoSum(a.x, b.x);
    float2 t = dsTwoSum(a.y, b.y);
    s.y += t.x;
    s = dsTwoSum(s.x, s.y);
    s.y += t.y;
    return dsTwoSum(s.x, s.y);
}

float2 dsSub(float2 a, float2 b)
{
    return dsAdd(a, float2(-b.x, -b.y));
}

float2 dsTwoProd(float a, float b)
{
    float p = a * b;
    float split = 4097.0f;
    float ca = split * a;
    float ah = ca - (ca - a);
    float al = a - ah;
    float cb = split * b;
    float bh = cb - (cb - b);
    float bl = b - bh;
    float err = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
    return float2(p, err);
}

float2 dsMul(float2 a, float2 b)
{
    float2 p = dsTwoProd(a.x, b.x);
    p.y += a.x * b.y + a.y * b.x;
    return dsTwoSum(p.x, p.y);
}

// IEEE-754 fp64 (loBits, hiBits) -> double-single float2(hi, lo)
float2 dsFromDoubles(uint loBits, uint hiBits)
{
    int exp64 = int((hiBits >> 20u) & 0x7FFu) - 1023;
    if (exp64 < -120 || exp64 > 120) return float2(0.0f, 0.0f);
    float sgn = ((hiBits & 0x80000000u) != 0u) ? -1.0f : 1.0f;
    uint mantHi = (hiBits & 0x000FFFFFu) | 0x00100000u;
    uint top24 = (mantHi << 3u) | (loBits >> 29u);
    uint bot24 = (loBits >> 5u) & 0x00FFFFFFu;
    float hiVal = sgn * float(top24) * ldexp(1.0f, exp64 - 23);
    float loVal = sgn * float(bot24) * ldexp(1.0f, exp64 - 47);
    return dsAdd(float2(hiVal, 0.0f), float2(loVal, 0.0f));
}

// --- 纹理寻址：0=REPEAT, 1=CLAMP, 2=REGION_CLAMP, 3=REGION_REPEAT ---
uint ClampWrapAxis(int coord, uint dim, uint mode, uint minVal, uint maxVal)
{
    if (dim == 0u) return 0u;
    if (mode == 1u) return uint(clamp(coord, 0, int(dim) - 1));
    if (mode == 2u) return uint(clamp(coord, int(minVal), int(maxVal))) % dim;
    if (mode == 3u) return ((uint(coord) & minVal) | maxVal) % dim;
    return uint(coord) % dim;
}

uint2 ClampWrap(int2 coord, uint2 dim)
{
    uint wms = g_texClamp.x & 3u;
    uint wmt = (g_texClamp.x >> 2u) & 3u;
    uint minu = g_texClamp.y & 0xFFFFu;
    uint maxu = (g_texClamp.y >> 16u) & 0xFFFFu;
    uint minv = g_texClamp.z & 0xFFFFu;
    uint maxv = (g_texClamp.z >> 16u) & 0xFFFFu;
    return uint2(ClampWrapAxis(coord.x, dim.x, wms, minu, maxu),
                 ClampWrapAxis(coord.y, dim.y, wmt, minv, maxv));
}

// --- PSM 通道布局与 VRAM 地址辅助 ---
bool IsPsm16(uint psm)
{
    return psm == PSM_CT16 || psm == PSM_CT16S || psm == PSM_Z16 || psm == PSM_Z16S;
}

uint4 PsmChannelMask(uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S) return uint4(0x1Fu, 0x1Fu, 0x1Fu, 0x1u);
    if (psm == PSM_CT24) return uint4(0xFFu, 0xFFu, 0xFFu, 0x0u);
    return uint4(0xFFu, 0xFFu, 0xFFu, 0xFFu);
}

uint PackPsmColor(uint4 rgba, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint r5 = (rgba.r >> 3u) & 0x1Fu;
        uint g5 = (rgba.g >> 3u) & 0x1Fu;
        uint b5 = (rgba.b >> 3u) & 0x1Fu;
        uint a1 = (rgba.a >= 0x80u) ? 1u : 0u;
        return r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
    }
    return (rgba.r & 0xFFu) | ((rgba.g & 0xFFu) << 8u) |
           ((rgba.b & 0xFFu) << 16u) | ((rgba.a & 0xFFu) << 24u);
}

uint4 UnpackPsmColor(uint raw, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint a = ((raw >> 15u) & 1u) != 0u ? ((g_alphaState.z >> 8u) & 0xFFu) : (g_alphaState.z & 0xFFu);
        return uint4((raw & 0x1Fu) << 3u, ((raw >> 5u) & 0x1Fu) << 3u, ((raw >> 10u) & 0x1Fu) << 3u, a);
    }
    uint a = (psm == PSM_CT24) ? (g_alphaState.z & 0xFFu) : ((raw >> 24u) & 0xFFu);
    return uint4(raw & 0xFFu, (raw >> 8u) & 0xFFu, (raw >> 16u) & 0xFFu, a);
}

uint AddrLinearBytes(uint baseBlocks, uint bw64, uint x, uint y, uint bpp)
{
    // 【实现待定】线性地址占位；完整 PS2 页/块 swizzle 映射待与 GSCpuBackend 对齐
    uint stride = max(bw64, 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

// R7-4：CT32/CT24 PS2 页/块/列 swizzle 地址，与 PixelStorageTraits<C32>::Address 对齐。
// 表值取自 GSMem::BlockTableC32 / ColumnTable32（ps2_gs_memory.cpp）。
static const uint kC32BlockTable[4][8] =
{
    {  0u,  1u,  4u,  5u, 16u, 17u, 20u, 21u },
    {  2u,  3u,  6u,  7u, 18u, 19u, 22u, 23u },
    {  8u,  9u, 12u, 13u, 24u, 25u, 28u, 29u },
    { 10u, 11u, 14u, 15u, 26u, 27u, 30u, 31u }
};
static const uint kC32ColTable[8][8] =
{
    {  0u,  1u,  4u,  5u,  8u,  9u, 12u, 13u },
    {  2u,  3u,  6u,  7u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u, 24u, 25u, 28u, 29u },
    { 18u, 19u, 22u, 23u, 26u, 27u, 30u, 31u },
    { 32u, 33u, 36u, 37u, 40u, 41u, 44u, 45u },
    { 34u, 35u, 38u, 39u, 42u, 43u, 46u, 47u },
    { 48u, 49u, 52u, 53u, 56u, 57u, 60u, 61u },
    { 50u, 51u, 54u, 55u, 58u, 59u, 62u, 63u }
};

uint AddrC32Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks / 32u;
    uint row = (y / 32u) * max(bw64, 1u);
    uint col = x / 64u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks % 32u;
    uint px = x % 64u;
    uint py = y % 32u;
    uint yBlock = (py / 8u) % 4u;
    uint xBlock = px / 8u;
    uint blockId = kC32BlockTable[yBlock][xBlock];
    uint colId = kC32ColTable[py % 8u][px % 8u];

    uint slot = (block0 + blockId) * 64u + colId;
    uint pixelAddr = page * 2048u + slot;
    return (pixelAddr * 4u) & 0x3FFFFFu;
}

// Z32/Z24 块表（ps2_gs_memory.cpp BlockTableZ32，与 C32 共享 kC32ColTable）
static const uint kZ32BlockTable[4][8] =
{
    { 24u, 25u, 28u, 29u,  8u,  9u, 12u, 13u },
    { 26u, 27u, 30u, 31u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u,  0u,  1u,  4u,  5u },
    { 18u, 19u, 22u, 23u,  2u,  3u,  6u,  7u }
};

// CT16 块表（ps2_gs_memory.cpp BlockTableC16，64x64 页内 8 行 x 4 列共 32 块，每块 16x8 像素）
static const uint kC16BlockTable[8][4] =
{
    {  0u,  2u,  8u, 10u },
    {  1u,  3u,  9u, 11u },
    {  4u,  6u, 12u, 14u },
    {  5u,  7u, 13u, 15u },
    { 16u, 18u, 24u, 26u },
    { 17u, 19u, 25u, 27u },
    { 20u, 22u, 28u, 30u },
    { 21u, 23u, 29u, 31u }
};

// CT16S 块表（ps2_gs_memory.cpp BlockTableC16S）
static const uint kC16SBlockTable[8][4] =
{
    {  0u,  2u, 16u, 18u },
    {  1u,  3u, 17u, 19u },
    {  8u, 10u, 24u, 26u },
    {  9u, 11u, 25u, 27u },
    {  4u,  6u, 20u, 22u },
    {  5u,  7u, 21u, 23u },
    { 12u, 14u, 28u, 30u },
    { 13u, 15u, 29u, 31u }
};

// 16 位列序折叠表（与 ps2_gs_psmct16.h columnTable16 一致；((py>>1)&3)*32 叠加即等价 8x16 ColumnTable16）
static const uint kC16ColTable[2][16] =
{
    { 0u, 2u, 8u, 10u, 16u, 18u, 24u, 26u, 1u, 3u, 9u, 11u, 17u, 19u, 25u, 27u },
    { 4u, 6u, 12u, 14u, 20u, 22u, 28u, 30u, 5u, 7u, 13u, 15u, 21u, 23u, 29u, 31u }
};

// Z32/Z24 swizzle 字节地址（64x32 页、8x8 块、4B/像素，掩码 0x3FFFFF）
uint AddrZ32Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks >> 5u;
    uint row = (y >> 5u) * max(bw64, 1u);
    uint col = x >> 6u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks & 0x1Fu;
    uint px = x & 0x3Fu;
    uint py = y & 0x1Fu;
    uint blockId = kZ32BlockTable[py >> 3u][px >> 3u];
    uint colId = kC32ColTable[py & 7u][px & 7u];

    // (block0 + blockId) 跨 32 块时自动进位到下一页（32*64*4 = 8192B）
    uint slot = (block0 + blockId) * 64u + colId;
    uint pixelAddr = page * 2048u + slot;
    return (pixelAddr * 4u) & 0x3FFFFFu;
}

// CT16 swizzle 字节地址（64x64 页、16x8 块、2B/像素，返回 2 字节对齐地址，掩码 0x3FFFFF）
uint AddrC16Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks >> 5u;
    // 16 位页高为 64 像素（y >> 6），页宽为 64 像素（x >> 6）
    uint row = (y >> 6u) * max(bw64, 1u);
    uint col = x >> 6u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks & 0x1Fu;
    uint px = x & 0x3Fu;
    uint py = y & 0x3Fu;
    uint blockId = kC16BlockTable[(py >> 3u) & 7u][(px >> 4u) & 3u];
    uint colPx = ((py >> 1u) & 3u) * 32u + kC16ColTable[py & 1u][px & 0xFu];

    // 1 页 = 4096 像素，1 块 = 128 像素；bit1 决定 32 位字内低/高半字
    uint slot = (block0 + blockId) * 128u + colPx;
    uint pixelAddr = page * 4096u + slot;
    return (pixelAddr * 2u) & 0x3FFFFFu;
}

// CT16S swizzle 字节地址（64x64 页、16x8 块、BlockTableC16S 块序，掩码 0x3FFFFF）
uint AddrC16SSwizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks >> 5u;
    uint row = (y >> 6u) * max(bw64, 1u);
    uint col = x >> 6u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks & 0x1Fu;
    uint px = x & 0x3Fu;
    uint py = y & 0x3Fu;
    uint blockId = kC16SBlockTable[(py >> 3u) & 7u][(px >> 4u) & 3u];
    uint colPx = ((py >> 1u) & 3u) * 32u + kC16ColTable[py & 1u][px & 0xFu];

    uint slot = (block0 + blockId) * 128u + colPx;
    uint pixelAddr = page * 4096u + slot;
    return (pixelAddr * 2u) & 0x3FFFFFu;
}

// 16 位半字读取辅助（与 WriteVram16Atomic 高低半字 shift 完全对称）
uint ReadVram16(uint byteAddr)
{
    uint wordVal = g_vram[byteAddr >> 2u];
    uint shift = (byteAddr & 2u) * 8u;
    return (wordVal >> shift) & 0xFFFFu;
}

// 颜色目标地址分派（FLAG_SWIZZLE_C16 对应 C++ cfg.enableSwizzleC16，关时沿用 AddrLinearBytes）
uint AddrColorBufferBytes(uint baseBlocks, uint bw64, uint x, uint y, uint fbPsm, uint flags)
{
    if (fbPsm == PSM_CT16)
    {
        return ((flags & FLAG_SWIZZLE_C16) != 0u)
                   ? AddrC16Swizzle(baseBlocks, bw64, x, y)
                   : AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    }
    if (fbPsm == PSM_CT16S)
    {
        return ((flags & FLAG_SWIZZLE_C16) != 0u)
                   ? AddrC16SSwizzle(baseBlocks, bw64, x, y)
                   : AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    }
    return AddrC32Swizzle(baseBlocks, bw64, x, y);
}

// 深度目标地址分派（FLAG_SWIZZLE_Z32 对应 C++ cfg.enableSwizzleZ32，关时沿用 AddrLinearBytes）
uint AddrZBufferBytes(uint baseBlocks, uint bw64, uint x, uint y, uint zPsm, uint flags)
{
    if ((zPsm == PSM_Z32 || zPsm == PSM_Z24) && ((flags & FLAG_SWIZZLE_Z32) != 0u))
    {
        return AddrZ32Swizzle(baseBlocks, bw64, x, y);
    }
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    return AddrLinearBytes(baseBlocks, bw64, x, y, zBpp);
}

// 16-bit 原子半字 RMW（带 out 原值参数）
void WriteVram16Atomic(uint byteAddr, uint val16)
{
    uint wordIdx = byteAddr >> 2u;
    uint shift = (byteAddr & 2u) * 8u;
    uint clearMask = ~(0xFFFFu << shift);
    uint prevVal = 0u;
    InterlockedAnd(g_vram[wordIdx], clearMask, prevVal);
    InterlockedOr(g_vram[wordIdx], (val16 & 0xFFFFu) << shift, prevVal);
}

----- END FILE -----


----- FILE: dx11_work/02_agx/round6/code_q2/patches/backend_cpp_decode_nont_indexed_texture.cpp -----
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdint>
#include <vector>

// R6-D2：经 GSMem 逐像素解 swizzle 生成行优先 RGBA8（R8G8B8A8_UNORM），
// 与 CPU Oracle（GSMem::ReadTexture）共享同一套页/块/列查找表，HLSL 不重复维护寻址。
void DecodeNonIndexedTextureToRgba8(const uint8_t *hostVram,
                                    const GSTex0Reg &tex0,
                                    uint32_t texW,
                                    uint32_t texH,
                                    std::vector<uint32_t> &outRgba8)
{
    outRgba8.resize(static_cast<size_t>(texW) * static_cast<size_t>(texH));
    // tex0.tbp0 为 256B 块号，tex0.tbw 为 64px 页宽单位
    const uint32_t bp = tex0.tbp0;
    const uint32_t bw = (tex0.tbw != 0u) ? tex0.tbw : 1u;
    const uint8_t psm = static_cast<uint8_t>(tex0.psm & 0x3Fu);

    for (uint32_t y = 0u; y < texH; ++y)
    {
        uint32_t *dstRow = outRgba8.data() + static_cast<size_t>(y) * texW;
        for (uint32_t x = 0u; x < texW; ++x)
        {
            uint32_t packed = 0u;
            switch (psm)
            {
            case GS_PSM_CT32:
                // 小端内存序为 R,G,B,A，直接匹配 DXGI_FORMAT_R8G8B8A8_UNORM
                packed = GSMem::ReadCT32(const_cast<uint8_t *>(hostVram), bp, bw, x, y);
                break;
            case GS_PSM_CT24:
                // 高 8 位 alpha 由 PS 按当前 TEXA(ta0/aem) 实时展开
                packed = GSMem::ReadCT24(const_cast<uint8_t *>(hostVram), bp, bw, x, y) & 0x00FFFFFFu;
                break;
            case GS_PSM_CT16:
            case GS_PSM_CT16S:
            {
                const uint32_t raw16 = (psm == GS_PSM_CT16)
                                           ? GSMem::ReadCT16(const_cast<uint8_t *>(hostVram), bp, bw, x, y)
                                           : GSMem::ReadCT16S(const_cast<uint8_t *>(hostVram), bp, bw, x, y);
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

// 上传到 D3D11 R8G8B8A8_UNORM SRV 纹理的左上角 [0..texW, 0..texH] 子矩形（复用大槽位亦不缩放错位）
void UploadDecodedNonIndexedTexture(ID3D11DeviceContext *ctx,
                                    ID3D11Texture2D *texSrvTex,
                                    const std::vector<uint32_t> &rgba8,
                                    uint32_t texW,
                                    uint32_t texH)
{
    D3D11_BOX dstBox{};
    dstBox.left = 0u;
    dstBox.top = 0u;
    dstBox.front = 0u;
    dstBox.right = texW;
    dstBox.bottom = texH;
    dstBox.back = 1u;
    ctx->UpdateSubresource(texSrvTex, 0u, &dstBox, rgba8.data(), texW * 4u, 0u);
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round6/code_q2/patches/config_h_fields.cpp -----
    // R6-D2：非索引纹理经 C++ GSMem 解 swizzle 上传 + HLSL Load 采样（PS2X_DX11_TEX_MIRROR_LAYOUT，默认 0）
    bool enableTexMirrorLayout = false;
    // R6-D3：CT16 / CT16S swizzle 地址（PS2X_DX11_SWIZZLE_C16，默认 0）
    bool enableSwizzleC16 = false;
    // R6-D3：Z32 / Z24 swizzle 地址（PS2X_DX11_SWIZZLE_Z32，默认 0）
    bool enableSwizzleZ32 = false;
----- END FILE -----


----- FILE: dx11_work/02_agx/round6/code_q2/patches/backend_cpp_cb_flags.cpp -----
// 与 gs_uav_common.hlsl FLAG_* 逐位对应，三项均默认 false（旧路径零改动）
if (cfg_.enableTexMirrorLayout) cb.flags[0] |= (1u << 8u);  // FLAG_TEX_MIRROR_LAYOUT
if (cfg_.enableSwizzleC16)      cb.flags[0] |= (1u << 9u);  // FLAG_SWIZZLE_C16
if (cfg_.enableSwizzleZ32)      cb.flags[0] |= (1u << 10u); // FLAG_SWIZZLE_Z32
----- END FILE -----


----- FILE: dx11_work/02_agx/round6/code_q2/patches/vram_cpp_offset_read_write.cpp -----
#include "runtime/gs/ps2_gs_memory.h"

#include <cstring>

uint32_t GSDx11Vram::ComputePixelOffset(uint32_t psm,
                                        uint32_t baseBlocks,
                                        uint32_t bw64,
                                        uint32_t x,
                                        uint32_t y) const noexcept
{
    const uint32_t maskedPsm = psm & 0x3Fu;
    const bool useSwizzle =
        (maskedPsm == GS_PSM_CT32 || maskedPsm == GS_PSM_CT24) ||
        ((maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S) && enableSwizzleC16_) ||
        ((maskedPsm == GS_PSM_Z32 || maskedPsm == GS_PSM_Z24) && enableSwizzleZ32_);

    if (useSwizzle)
    {
        if (const GSMem::PixelOffsetFn fn = GSMem::TargetPixelOffset(maskedPsm); fn != nullptr)
        {
            // 与 HLSL AddrC32Swizzle / AddrC16Swizzle / AddrC16SSwizzle / AddrZ32Swizzle 逐位一致
            return fn(baseBlocks, bw64, x, y);
        }
    }

    // 开关关闭时保持现状线性占位口径，旧行为零改动
    const uint32_t bpp = (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
                          maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
                             ? 2u
                             : 4u;
    const uint32_t stride = (bw64 != 0u ? bw64 : 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

uint32_t GSDx11Vram::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    if (hostVram_ == nullptr || vramSize_ < 4u) return 0u;
    const uint32_t maskedPsm = psm & 0x3Fu;
    const uint32_t offset = ComputePixelOffset(maskedPsm, base, bw, x, y);
    if (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
        maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
    {
        uint16_t val16 = 0u;
        std::memcpy(&val16, hostVram_ + (offset & (vramSize_ - 2u)), sizeof(val16));
        return static_cast<uint32_t>(val16);
    }
    uint32_t val32 = 0u;
    std::memcpy(&val32, hostVram_ + (offset & (vramSize_ - 4u)), sizeof(val32));
    return (maskedPsm == GS_PSM_CT24 || maskedPsm == GS_PSM_Z24) ? (val32 & 0x00FFFFFFu) : val32;
}

void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (hostVram_ == nullptr || vramSize_ < 4u) return;
    const uint32_t maskedPsm = psm & 0x3Fu;
    const uint32_t offset = ComputePixelOffset(maskedPsm, base, bw, x, y);
    if (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
        maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
    {
        const uint16_t val16 = static_cast<uint16_t>(value & 0xFFFFu);
        std::memcpy(hostVram_ + (offset & (vramSize_ - 2u)), &val16, sizeof(val16));
        return;
    }
    const uint32_t aligned = offset & (vramSize_ - 4u);
    if (maskedPsm == GS_PSM_CT24 || maskedPsm == GS_PSM_Z24)
    {
        uint32_t oldVal = 0u;
        std::memcpy(&oldVal, hostVram_ + aligned, sizeof(oldVal));
        const uint32_t merged = (oldVal & 0xFF000000u) | (value & 0x00FFFFFFu);
        std::memcpy(hostVram_ + aligned, &merged, sizeof(merged));
        return;
    }
    std::memcpy(hostVram_ + aligned, &value, sizeof(value));
}
----- END FILE -----


----- FILE: dx11_work/03_impl/round7_selfcheck_compare.txt -----
[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[compare] A_Solid: glActive=1 accepted=1 fallback=0 diff=0/65536 -> PASS
[gs:prim] idx=1 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x0 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[compare] B_Textured: glActive=1 accepted=1 fallback=0 diff=0/65536 -> PASS
[gs:prim] idx=2 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[gs:prim] idx=3 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[compare] C_ABE: glActive=1 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=4 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[compare] D_xyOffset: glActive=1 accepted=1 fallback=0 diff=0/65536 -> PASS
[compare] STATUS: PASS
EXIT=0

----- END FILE -----


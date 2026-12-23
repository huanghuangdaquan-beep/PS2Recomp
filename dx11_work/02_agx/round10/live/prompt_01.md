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


# Q1 · Z32 深度收尾 + F_ZWrite 506 修复（DX11，按 HEAD 接口）

## 背景与现状（round9 已落地，勿推倒重做）

HEAD 已落 `gs_dx11_non_indexed_tex.{h,cpp}`、`gs_dx11_depth_target.{h,cpp}` 与 eval/backend/HLSL 接线；`PS2X_DX11_Z32_DEPTH=1` 下 I_Z32 `accepted=1 fallback=0` 但 **zDiff=286**；`F_ZWrite` 开启态 **edgeDiff=506**（默认关为 fallback=1 diff=0，默认关不受影响）。

已核实的未闭环点（`round9_impl_report.md` §13.3）：
- `GSDx11DepthTarget::AcquireDsvSlot` / `ResolveDirtySlotsToHostVram` 在 `gs_dx11_backend.cpp` 流程中**从未被调用**；DSV 槽生命周期与 host 回读未接入 Submit/Resolve/Present；`depthTarget_` 目前只做能力探测/门控/`InvalidateVramCache`。
- Z32 仍走 M1 UAV 整数 Z 写，`zbp<<5` / `DsToUint32` 路径尚有 286 像素 Z 差。
- 夹具 `tests/gs_dx11_q5_compare_test.cpp`（round9 抽取件）未落位编译；其 include 路径为 `lib/gs/dx11/gs_dx11_depth_target.h`，需按 HEAD PRIVATE include 目录适配。

## 交付要求（先结论后完整代码；新路径默认 0 开关，env 名+字段+默认值+读取落点齐全）

### ① DSV 槽生命周期接入 Submit/Resolve/Present 完整补丁

按 HEAD `GSDx11DepthTarget` 现有签名（见嵌入头）接线，给 `gs_dx11_backend.h/.cpp` 完整函数级补丁：
- **acquire/bind**：Submit 或渲染目标绑定点，按 `zbp/zbw/zpsm/width/height/vramWriteEpoch` 调 `AcquireDsvSlot`；DSV 绑定到当前上下文；记录槽 dirty。
- **释放/回读**：Resolve（`Sync`/拉取）与 Present 前，按 fence 同步口径调 `ResolveDirtySlotsToHostVram()` 把脏 DSV 槽回读并按 PS2 Z24 swizzle 写回 hostVram（保留高 8 位）；槽 LRU 淘汰/失效口径对齐现有 `InvalidateVramCache`。
- **fence 同步**：DSV 写入与回读之间的 GPU 顺序同步（复用现有 fence/PullGpu 口径，不新增独立阻塞线程）。
- **门控与粘性回退**：`PS2X_DX11_Z32_DEPTH` 默认 0；模块 `StickyFallback()` 或探测失败时回退 CPU 精确路径，不触发整卡 OnDeviceLost；格式探测 D24S8（R24G8_TYPELESS/D24_UNORM_S8_UINT/R24_UNORM_X8_TYPELESS）与 D32_FLOAT（R32_TYPELESS/D32_FLOAT/R32_FLOAT）。
- 明确：DSV 路径默认仅承接 Z24（1:1 精确映射）；Z32 超 24 位尾数有损，M1 UAV 整数 Z 路径保留；反深度归一化未完成前仅放行 ZTST==1(ALWAYS)，GEQUAL/GREATER 不套用。

### ② zDiff=286 根因修正

定位 286 像素 Z 差根因（候选：DSV 槽未 acquire/绑定导致深度未写；UAV `zbp<<5` 页偏移/swizzle 错位；`DsToUint32` 映射位口径；ZMSK/date/datm 极性；未写 lane 被覆盖）。给根因一句话 + 落点 file:line + 最小修正补丁；修复后期望 I_Z32 用例 zDiff 归零或给出可解释的残余边界差。

### ③ F_ZWrite edgeDiff=506 根因与修正

定位开启 F_ZWrite 后 506 边缘/像素差根因（候选：ZMSK 禁写极性被反转；深度写未经过 DSV；ZBUF 宽度/页宽与 RT 尺寸不一致；date/datm 目标 Alpha 测试串到深度路径）。给根因 + 修正补丁 + 断言口径；默认关行为必须与现状一致（fallback=1 diff=0）。

### ④ 比较夹具落位版

给 `=== FILE: ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp ===` 完整落位版：include 路径按 HEAD PRIVATE include 目录（`runtime/gs/dx11/...`）；覆盖 I_Z32_WriteTest、F_ZWrite、Z24 1:1 映射、Z32 float 有损事实、ZMSK 极性、GEQUAL/GREATER 禁用、默认关行为；断言与预期数字写明（zDiff/edgeDiff 达标口径；未达标时标注待真机复测，不臆造 PASS）。

### ⑤ 验证口径

给自检断言、编译命令（CMake 目标/离线批）、默认关回归必须与现状一致的说明；禁止游戏名/特定地址/图元/纹理尺寸特化；保留 CPU/手写回退。

## 嵌入源码（核对用，禁止照抄旧 ABI）


----- FILE: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h -----
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h
// 来源：reply_17（r_faec27f7eac6785c/rc_4938017e8c48cb9d，4 Neon）
// 接口签名已按真实 gs_backend.h 核对（Present->PresentationFrame / ClearFramebuffer->bool /
// Consume->uint32_t / ReadVram 5 参 / WriteVram 6 参）。
#pragma once

#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_backend.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

struct GSRegisters;
class GSCpuBackend;
class GSDx11Device;
class GSDx11Vram;
class GSDx11Shaders;
class GSDx11RingBuffer;
class GSDx11ClutState;
class GSDx11BatcherV2;
class GSDx11HwRtResolver;
class GSDx11NonIndexedTexCache;
class GSDx11DepthTarget;

namespace ps2x::feedback { class RecompFeedbackEngine; }

class GSDx11Backend final : public GSRasterBackend
{
public:
    explicit GSDx11Backend(const GSDx11Config &config = LoadGSDx11ConfigFromEnv()) noexcept;
    ~GSDx11Backend() override;

    GSDx11Backend(const GSDx11Backend &) = delete;
    GSDx11Backend &operator=(const GSDx11Backend &) = delete;
    GSDx11Backend(GSDx11Backend &&) = delete;
    GSDx11Backend &operator=(GSDx11Backend &&) = delete;

    // 非虚辅助扩展（不改动 GSRasterBackend 16 个纯虚 + 虚析构签名）
    void SetDisplayRegisters(const GSRegisters *regs) noexcept;
    void SetCpuRasterThreads(uint32_t participants) noexcept;

    // 反馈引擎接线（总闸关闭时 feedback_=nullptr，Present 热路径单次判空跳过）
    using EeSliceSyncFn = std::function<void(uint32_t)>;
    void SetFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine,
                           EeSliceSyncFn eeSliceSync = nullptr) noexcept;
    bool IsDxReady() const noexcept { return dxReady_ && !deviceLost_; }
    bool IsDeviceLost() const noexcept { return deviceLost_; }
    const char *LastError() const noexcept { return lastError_; }

    // 16 个纯虚方法（与 gs_backend.h 逐字一致）
    void Initialize(uint8_t *vram, uint32_t vramSize) override;
    void Reset() override;
    void Submit(const GSPrimitiveBatch &batch) override;
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override;
    void BeginTransfer(const GSTransferCommand &command) override;
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override;
    void Flush() override;
    void TextureFlush() override;
    void Sync(GSSyncReason reason) override;
    PresentationFrame Present(const GSPresentationRequest &request) override;
    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override;
    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;
    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;
    void SnapshotVram(std::vector<uint8_t> &out) const override;
    GSTransferSnapshot GetTransferSnapshot() const override;

    // R2-6：可观测性计数（只读快照，供面板/周期日志使用；默认不打印）
    uint64_t AcceptedCount() const noexcept { return acceptedCount_; }
    uint64_t FallbackCount() const noexcept { return fallbackCount_; }
    uint64_t ClutSkipCount() const noexcept { return clutSkipCount_; }
    uint64_t RejectCount(uint32_t reason) const noexcept
    {
        return reason < rejectCounts_.size() ? rejectCounts_[reason] : 0ull;
    }

private:
    struct PendingBatch
    {
        GSPrimitiveBatch batch{};
        GSDx11BlendMapping blend{};
        GSDx11Bbox bbox{};
        uint32_t clutSlot = 0u;  // 锁定提交时刻的 CLUT 槽号，禁止跨 CLUT 合批
        uint32_t clutEpoch = 0u; // 锁定提交时刻的 CLUT 失效序号
    };

    bool TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept;
    void FlushPending() noexcept;
    void PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept;
    bool BindAndDrawBatch(const PendingBatch &item) noexcept;
    // R2-3：把同一状态签名的连续图元合批进一次 Draw(4*count)。失败返回 false，
    // 调用方回退逐图元 Draw。
    bool BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept;
    void OnDeviceLost(const char *reason) noexcept;
    void MaybeLogStats() noexcept;
    // Q6：V2 batcher 子系统（默认关；IsBatcherV2Active 仅在 batcherV2_ 就绪且设备可用时为真）
    bool IsBatcherV2Active() const noexcept { return batcherV2_ && batcherV2Ready_ && dxReady_ && !deviceLost_; }
    bool FlushBatcherV2Locked() noexcept;
    void SampleTelemetryAndSyncHotSwitchLocked() noexcept;

    GSDx11Config config_{};
    const GSRegisters *displayRegs_ = nullptr;
    std::unique_ptr<GSCpuBackend> cpu_;
    std::unique_ptr<GSDx11Device> device_;
    std::unique_ptr<GSDx11Vram> vram_;
    std::unique_ptr<GSDx11Shaders> shaders_;
    std::unique_ptr<GSDx11RingBuffer> vertexRing_;
    std::unique_ptr<GSDx11RingBuffer> constRing_;
    std::unique_ptr<GSDx11ClutState> clutState_;
    std::unique_ptr<GSDx11NonIndexedTexCache> nonIndexedTex_;
    std::unique_ptr<GSDx11DepthTarget> depthTarget_;
    std::unique_ptr<GSDx11BatcherV2> batcherV2_;
    bool batcherV2Ready_ = false;
    // R6-D14：HW_RT (RTV/DSV) → staging → hostVram 围栏 resolve 管理器；默认随 enableHwRt(关) 不装配
    std::unique_ptr<GSDx11HwRtResolver> hwRtResolve_;

    std::vector<PendingBatch> pending_;
    GSDx11PageSet batchColorPages_{};
    GSDx11PageSet batchZPages_{};
    mutable std::recursive_mutex mtx_;

    bool dxReady_ = false;
    bool deviceLost_ = false;
    bool clutMemoValid_ = false;
    GSTex0Reg lastClutTex0_{};
    GSTexClutReg lastClutReg_{};
    uint64_t vramWriteEpoch_ = 0ull;
    uint64_t clutMemoEpoch_ = 0ull;
    uint32_t clutSlotCursor_ = 0u;
    uint32_t clutEpoch_ = 1u;

    uint64_t acceptedCount_ = 0ull;
    uint64_t fallbackCount_ = 0ull;
    uint64_t clutSkipCount_ = 0ull;
    ps2x::feedback::RecompFeedbackEngine *feedback_ = nullptr; // 关闭时 nullptr，零 QPC
    EeSliceSyncFn eeSliceSyncFn_;
    uint64_t feedbackFrameIndex_ = 0ull;
    uint64_t prevSampleTimestampUs_ = 0ull;
    uint64_t prevAcceptedCount_ = 0ull;
    uint64_t prevFallbackCount_ = 0ull;
    uint64_t frameDrawCalls_ = 0ull;
    uint64_t frameUploadBytes_ = 0ull;
    std::array<uint64_t, 32> rejectCounts_{};
    // R2-5：自上次回拷以来是否有 GPU 写入；无脏页时 Present 跳过 PullGpu。
    mutable bool gpuWroteSinceSync_ = false;
    char lastError_[256]{};
};

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config);
std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs = nullptr);

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
// 来源：reply_17（r_faec27f7eac6785c/rc_4938017e8c48cb9d，段 1）
//       reply_18（r_2f12e359454646ea/rc_d653f635c36a915f，段 2）
//       reply_19（r_1f1c83d7da94c84a/rc_daff58ffdc8463e0，段 3，COMPLETED）
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/recomp_feedback.h"

#include "gs_dx11_device.h"
#include "gs_dx11_ring.h"
#include "gs_dx11_shaders.h"
#include "gs_dx11_batcher.h"
#include "gs_dx11_vram.h"
#include "gs_dx11_hwrt_resolve.h"
#include "gs_dx11_clut_state.h"
#include "gs_dx11_non_indexed_tex.h"
#include "gs_dx11_depth_target.h"
#include "runtime/gs/dx11/gs_dx11_regs.h"
#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/gs_capture_hook.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/ps2_memory.h"

#include <algorithm>
#include <bit>
#include <chrono>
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
                     bool useDirectDecodedTex, bool enableSwizzleC16, bool enableSwizzleZ32,
                     bool enableZ32Depth) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = enableZ32Depth ? (gs.zbuf.zbp << 5u) : gs.zbuf.zbp;
    cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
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
    // R6-D1/D2/D3：bit7=EDGE_COVERAGE、bit8=TEX_MIRROR_LAYOUT(直达解码槽)、bit9=SWIZZLE_C16、bit10=SWIZZLE_Z32；
    // 不改变 sizeof(GsDrawCbCpu)==416u，所有新位默认 0（旧路径零改动）
    const bool swizzleZ32 = enableSwizzleZ32 || enableZ32Depth;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (enableEdgeCoverage ? 128u : 0u) |
                  (useDirectDecodedTex ? (1u << 8u) : 0u) |
                  (enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (swizzleZ32 ? (1u << 10u) : 0u);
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
    if (depthTarget_) depthTarget_->Shutdown();
    if (nonIndexedTex_) nonIndexedTex_->Shutdown();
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
    vram_->SetSwizzleFlags(config_.enableSwizzleC16, config_.enableSwizzleZ32 || config_.enableZ32Depth);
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
    // R2-4：混合/纹理门默认仍关（未验风险回退 CPU）；env PS2X_DX11_HW_BLEND /
    // PS2X_DX11_TEXTURE_SAMPLE=1 时放开，走已有 mapBlend 与纹理 PSM/重叠判定。
    ctx.enableHwBlend = config_.hwBlendOpen;
    ctx.enableTextureSample = config_.enableTextureSampling;
    // Q2：配置开启且 clutState_ 就绪（未粘性回退）才放行索引纹理
    ctx.enableClutSample = config_.enableClutSample && (clutState_ && clutState_->Ready());
    ctx.enableCsm2Clut = config_.enableCsm2Clut;
    // R6-D2 与 Q5-② 开关与就绪态透传至 hwEvaluate
    ctx.enableTexMirrorLayout = config_.enableTexMirrorLayout;
    ctx.nonIndexedTexReady = nonIndexedTex_ && nonIndexedTex_->Ready();
    ctx.enableZ32Depth = config_.enableZ32Depth;
    ctx.depthTargetReady = depthTarget_ && depthTarget_->Ready();
    ctx.supportsD24S8 = depthTarget_ && depthTarget_->Caps().supportsD24S8;
    // v2/A5：hasZ 与 eval 放行条件一致——ZMSK=1 且 ZTST==1(Always) 才算使用深度；
    // Q5-②：enableZ32Depth 开启时，zmask==false（允许写深度）才计入 hasZ。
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
    // v2/A5：放行图元 zmask=1，深度页随 zmask 跟踪（只读 Z 测试已在 eval 门拒回 CPU）；
    // Q5-②：enableZ32Depth 开启时，zmask==false（允许写深度）才真正写 Z 页，必须标脏 batchZPages_。
    if (config_.enableZ32Depth ? !batch.state.context.zbuf.zmask : batch.state.context.zbuf.zmask)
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
            // round10 R10-1：DSV 脏槽随 GPU 排干后回读 hostVram（Z24 swizzle 写回、保留高 8 位）；
            // 模块未就绪/粘性回退时内部直接返回 false，不影响主路径。
            if (depthTarget_) depthTarget_->ResolveDirtySlotsToHostVram();
            if (device_ && !device_->Ready()) OnDeviceLost("Sync device lost");
            // 仅在排干确认无在途槽且无残留脏页时才清标记；异步路径可能仍有在途槽，保留标记。
            if (!vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty())
                gpuWroteSinceSync_ = false;
        }
    }
    if (cpu_) cpu_->Sync(reason);
}

void GSDx11Backend::SetFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine,
                                      EeSliceSyncFn eeSliceSync) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    feedback_ = engine;
    eeSliceSyncFn_ = std::move(eeSliceSync);
    feedbackFrameIndex_ = 0ull;
    prevSampleTimestampUs_ = 0ull;
    prevAcceptedCount_ = acceptedCount_;
    prevFallbackCount_ = fallbackCount_;
    frameDrawCalls_ = 0ull;
    frameUploadBytes_ = 0ull;
}

void GSDx11Backend::SampleTelemetryAndSyncHotSwitchLocked() noexcept
{
    if (feedback_ == nullptr || !feedback_->IsEnabled())
    {
        return;
    }

    // 仅在反馈总闸开启时调用时钟，关闭路径零 QPC
    const auto nowUs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
    const float frameMs = (prevSampleTimestampUs_ != 0ull && nowUs > prevSampleTimestampUs_)
                              ? static_cast<float>(nowUs - prevSampleTimestampUs_) * 0.001f
                              : 16.667f;
    prevSampleTimestampUs_ = nowUs;

    ps2x::feedback::FrameTelemetrySample sample{};
    sample.frameIndex = ++feedbackFrameIndex_;
    sample.timestampUs = nowUs;
    sample.frameTimeMs = frameMs;
    sample.gsPrims = static_cast<uint32_t>(
        std::min<uint64_t>(acceptedCount_ - prevAcceptedCount_, 0xFFFFFFFFull));
    sample.gsDraws = static_cast<uint32_t>(std::min<uint64_t>(frameDrawCalls_, 0xFFFFFFFFull));
    sample.gsUploadBytes = static_cast<uint32_t>(std::min<uint64_t>(frameUploadBytes_, 0xFFFFFFFFull));
    sample.fallbackCount = static_cast<uint32_t>(
        std::min<uint64_t>(fallbackCount_ - prevFallbackCount_, 0xFFFFFFFFull));
    sample.backendChoice = (dxReady_ && !deviceLost_) ? 1u : 0u;

    prevAcceptedCount_ = acceptedCount_;
    prevFallbackCount_ = fallbackCount_;
    frameDrawCalls_ = 0ull;
    frameUploadBytes_ = 0ull;

    // 写入帧环形缓冲；窗口边界异步触发后台热点评估与白名单决策
    feedback_->RecordFrameAndTick(sample);

    // 仅同步白名单可热切项；BackendSwitch/EnableHwRt/EnableCpuAsync/RingBytesResize/
    // ShaderSemanticsSwitch 由决策层 TryApplyHotSwitch 直接拒绝，此处绝不触碰
    const ps2x::feedback::HotSwitchableState &hs = feedback_->CurrentHotState();

    config_.sameStateBatching = hs.sameStateBatching;
    config_.batchMaxPrims = std::clamp(hs.batchMaxPrims, 16u, 4096u);
    config_.regionPresentPull = hs.regionPresentPull;

    // 互斥约束 1：compare 模式强制同步回读，禁止热切打开 asyncPull
    config_.asyncPull = config_.enableCompare ? false : hs.asyncPull;

    // 互斥约束 2：V2 batcher 子开关强依赖主开关 useBatcherV2 且实例就绪
    if (config_.useBatcherV2 && batcherV2Ready_ && batcherV2_)
    {
        config_.useBatcherV2MaxPrims = std::clamp(hs.batcherV2MaxPrims, 16u, 4096u);
    }

    // 异步下发 eeSliceBudget 至 EeScheduler，在下次安全点生效，零锁竞争
    if (eeSliceSyncFn_)
    {
        eeSliceSyncFn_(std::clamp(hs.eeSliceBudget, 256u, 4096u));
    }
}

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame frame{};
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
            // round10 R10-1：Present 前把脏 DSV 槽回读 hostVram（与 hwRtResolve 同序，先 RT 后深度）。
            if (depthTarget_) depthTarget_->ResolveDirtySlotsToHostVram();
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

    // 帧边界采样与白名单热切同步（关闭时 feedback_==nullptr，单次判空跳过）
    if (feedback_ != nullptr)
    {
        SampleTelemetryAndSyncHotSwitchLocked();
    }

    frame = cpu_ ? cpu_->Present(request) : PresentationFrame{};
    } // 离开 mtx_ 后提交，避免与录像器控制锁形成锁序反转
    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(frame);
    }
    return frame;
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
    ID3D11ShaderResourceView *directTexSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }
    else if (config_.enableTexMirrorLayout && config_.enableTextureSampling && st.prim.tme)
    {
        // R6-D2：直达非索引解码槽（CT32/CT24/CT16/CT16S）；失败回退本图元至 CPU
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

    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);
    const bool enableSwizzleZ32 = config_.enableSwizzleZ32;
    const bool enableZ32Depth = config_.enableZ32Depth;
    const bool useDirectDecodedTex = config_.enableTexMirrorLayout && config_.enableTextureSampling &&
                                     st.prim.tme && !isIndexed;

    GsDrawCbCpu cb{};
    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = enableZ32Depth ? (gs.zbuf.zbp << 5u) : gs.zbuf.zbp;
    cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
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
    const bool swizzleZ32 = enableSwizzleZ32 || enableZ32Depth;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (useFullBboxQuad ? 128u : 0u) |
                  (useDirectDecodedTex ? (1u << 8u) : 0u) |
                  (config_.enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (swizzleZ32 ? (1u << 10u) : 0u);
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
        directTexSrv,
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
    const bool gUseDirectDecodedTex = config_.enableTexMirrorLayout && config_.enableTextureSampling &&
                                      gSt.prim.tme && !gIsIndexed;
    ID3D11ShaderResourceView *gClutSrv = nullptr;
    ID3D11ShaderResourceView *gIdxSrv = nullptr;
    ID3D11ShaderResourceView *gDirectTexSrv = nullptr;
    if (gIsIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        gClutSrv = clutState_->ClutSrv();
        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
    }
    else if (gUseDirectDecodedTex)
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
        gDirectTexSrv,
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
                            gUseDirectDecodedTex, config_.enableSwizzleC16,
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
                            gUseDirectDecodedTex, config_.enableSwizzleC16,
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
    ID3D11ShaderResourceView *directTexSrv = nullptr;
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
    if (depthTarget_) depthTarget_->Shutdown();
    if (nonIndexedTex_) nonIndexedTex_->Shutdown();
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


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.h -----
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
#ifndef NOMINMAX
#define NOMINMAX
#endif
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
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_depth_target.cpp -----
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
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h
// R6-D2：非索引纹理（CT32/CT24/CT16/CT16S）最小自包含解码缓存（Texture2D + SRV，绑定 t1）。
// 不复用 CLUT 槽，不依赖 GSDx11PageSet / gs_dx11_pages.h，仅用 vramWriteEpoch 与 InvalidateVramCache 同步失效。
// 资源或格式探测失败仅粘性关闭本模块并回退基线/CPU，绝不触发整卡 OnDeviceLost。
#pragma once

#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#ifndef NOMINMAX
#define NOMINMAX
#endif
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
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp -----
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
    uint32_t bestArea = UINT32_MAX;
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
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h -----
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h
// 来源：reply_07（r_09ea1c3e25821a43/rc_1f14e95f2852cde7，4 Neon）基础枚举/接口
//       + reply_26（补读同步/A2 补丁新增 TextureEnabled 拒绝理由，r_30a72e870a7b4206/rc_f9db10f56011582b，4 Neon）
// 说明：reply_26 曾给出一套简化枚举（DeviceNotReady/UnsupportedPrim/...），与既有 27 理由集不兼容，
//       已弃用；此处保留既有全量枚举，仅追加 TextureEnabled。
#pragma once

#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/dx11/gs_dx11_regs.h"
#include "runtime/gs/gs_types.h"

#include <cstdint>

// 与 D3D11 枚举值 1:1 对齐，避免公有头文件引入 <d3d11.h>/<windows.h> 引发 raylib 符号冲突
enum class GSDx11BlendOp : uint32_t
{
    Add = 1u,         // D3D11_BLEND_OP_ADD
    Subtract = 2u,    // D3D11_BLEND_OP_SUBTRACT
    RevSubtract = 3u, // D3D11_BLEND_OP_REV_SUBTRACT
};

enum class GSDx11BlendFactor : uint32_t
{
    Zero = 1u,           // D3D11_BLEND_ZERO
    One = 2u,            // D3D11_BLEND_ONE
    SrcAlpha = 5u,       // D3D11_BLEND_SRC_ALPHA
    InvSrcAlpha = 6u,    // D3D11_BLEND_INV_SRC_ALPHA
    BlendFactor = 14u,   // D3D11_BLEND_BLEND_FACTOR
    InvBlendFactor = 15u,// D3D11_BLEND_INV_BLEND_FACTOR
    Src1Alpha = 18u,     // D3D11_BLEND_SRC1_ALPHA
    InvSrc1Alpha = 19u,  // D3D11_BLEND_INV_SRC1_ALPHA
};

enum class GSDx11ComparisonFunc : uint32_t
{
    Never = 1u,        // D3D11_COMPARISON_NEVER
    Greater = 5u,      // D3D11_COMPARISON_GREATER
    GreaterEqual = 7u, // D3D11_COMPARISON_GREATER_EQUAL
    Always = 8u,       // D3D11_COMPARISON_ALWAYS
};

enum class GSDx11PathMode : uint8_t
{
    UavM1 = 0,
    HwRtExperimental = 1,
};

enum class GSDx11RejectReason : uint8_t
{
    Ok = 0,
    DeviceUnready,
    PrimType,
    ScissorInvalid,
    FbPsm,
    FbMskNonzero,
    ScanmskActive,
    ZPsm,
    ZWriteOrTest,
    Date,
    Ate,
    AfailNotKeep,
    Pabe,
    Fba,
    Fge,
    Dthe,
    ColclampMask,
    Aa1,
    AbeUnsupported,
    TexPsm,
    TexCfgBad,
    TexHwOwnedOverlap,
    TexBatchOverlap,
    DegenerateOrCulled,
    CapabilityMissing,
    MixedState,
    BboxOverlap,
    TextureEnabled, // 补读同步/A2：t0/t1 纹理与 CLUT 缓存【实现待定】，一期暂拒回退 CPU
    XyOffset,       // xyoffset 非零：变换层扣减（减号）未实现前回退 CPU
};

const char *RejectReasonName(GSDx11RejectReason reason) noexcept;

struct GSDx11Bbox
{
    int32_t minX = 0;
    int32_t minY = 0;
    int32_t maxX = -1;
    int32_t maxY = -1;
    bool valid = false;
};

struct GSDx11EvalContext
{
    GSDx11PathMode mode = GSDx11PathMode::UavM1;
    bool dxReady = false;
    bool deviceLost = false;
    bool supportsDualSourceBlend = false;
    bool enableHwBlend = false; // 一期默认 false，待实测风险闭环后再放开
    bool enableTextureSample = false; // R2-4：只读采样副本路径开关，默认 false
    bool enableClutSample = false;    // P1-1：CLUT 索引采样开关，默认关（调色板路径未验）
    bool enableCsm2Clut = false;      // Q2：CSM2 硬件混合 CLUT 开关，默认关（保守回退 CPU）
    // Q5：非索引解码槽 / I_Z32·Z24 深度写开关与就绪态（默认 false，不影响旧路径）
    bool enableTexMirrorLayout = false;
    bool nonIndexedTexReady = false;
    bool enableZ32Depth = false;
    bool depthTargetReady = false;
    bool supportsD24S8 = false;
    bool hasZ = false;

    uint32_t fbp = 0;
    uint32_t fbw = 0;
    uint8_t psm = 0;
    uint32_t zbp = 0;
    uint8_t zpsm = 0;
    uint16_t scX0 = 0;
    uint16_t scX1 = 0;
    uint16_t scY0 = 0;
    uint16_t scY1 = 0;

    GSDx11PageSet batchColorPages{};
    GSDx11PageSet batchZPages{};
    GSDx11PageSet gpuColorPages{};
    GSDx11PageSet gpuZPages{};
};

struct GSDx11EvalResult
{
    bool accepted = false;
    GSDx11RejectReason reason = GSDx11RejectReason::Ok;

    const char *ReasonName() const noexcept { return RejectReasonName(reason); }
};

struct GSDx11BlendMapping
{
    bool supported = false;
    GSDx11BlendOp blendOp = GSDx11BlendOp::Add;
    GSDx11BlendFactor srcBlend = GSDx11BlendFactor::SrcAlpha;
    GSDx11BlendFactor destBlend = GSDx11BlendFactor::InvSrcAlpha;
    float blendFactor = 0.0f;
    bool dualSource = false;
};

GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept;
bool sameTarget(const GSDx11EvalContext &a, const GSDx11EvalContext &b) noexcept;
GSDx11Bbox computePrimBbox(const GSPrimitiveBatch &batch) noexcept;
bool bboxIntersects(const GSDx11Bbox &a, const GSDx11Bbox &b) noexcept;

GSDx11BlendMapping mapBlend(const GSPrimReg &prim,
                            const GSDecodedAlphaReg &alpha,
                            bool supportsDualSource,
                            bool alphaMayExceed128 = false) noexcept;

// 强依赖反深度前提（PS2 Z 越大越近）；HW_RT 未完成 0..1 归一化与反深度翻转前不得套用
GSDx11ComparisonFunc mapDepthFunc(uint8_t ztst) noexcept;

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp
// 版本：v2（来源：第 29 轮结论 r_c5f0a34c1f2f41a6/rc_a37b293a1fad4530，4 Neon；按 B1/B2/B3/B4 落地）
// 相对 v1：
//   B1(A5) 深度门收窄：M1/HW_RT 均仅放行 ZMSK=1 且 ZTST==1(Always)；
//   B2(A6) M1 UAV 不写深度；写 Z 收窄到二期 HW_RT（PS 输出 SV_Depth=float(zv)/16777216.0）；
//   B3     alphaOver128 初值由 tme 误取改为 false，逐顶点判 a>128；
//   B4     A2 tme 早拒保留；dual-source 单 RTV、ATST 整数比较口径保留。
// v1 来源：reply_08（r_38d48eb1817d208b/rc_75565f37b87333d6）+ reply_26（A2，r_30a72e870a7b4206/rc_f9db10f56011582b）
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "gs_dx11_depth_target.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
constexpr const char *kReasonNames[] = {
    "OK", "DEVICE_UNREADY", "PRIM_TYPE", "SCISSOR_INVALID", "FB_PSM",
    "FBMSK_NONZERO", "SCANMSK_ACTIVE", "Z_PSM", "Z_WRITE_OR_TEST", "DATE",
    "ATE", "AFAIL_NOT_KEEP", "PABE", "FBA", "FGE", "DTHE", "COLCLAMP_MASK",
    "AA1", "ABE_UNSUPPORTED", "TEX_PSM", "TEX_CFG_BAD", "TEX_HW_OWNED_OVERLAP",
    "TEX_BATCH_OVERLAP", "DEGENERATE_OR_CULLED", "CAPABILITY_MISSING",
    "MIXED_STATE", "BBOX_OVERLAP", "TEXTURE_ENABLED", "XY_OFFSET",
};

bool IsSupportedFbPsm(uint8_t psm, GSDx11PathMode mode) noexcept
{
    if (mode == GSDx11PathMode::HwRtExperimental) return psm == GS_PSM_CT32;
    return psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S;
}

bool IsSupportedZPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_Z32 || psm == GS_PSM_Z24;
}

bool IsSupportedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_CT16: case GS_PSM_CT16S:
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsIndexedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsSupportedClutPsm(uint8_t cpsm) noexcept
{
    return cpsm == GS_PSM_CT32 || cpsm == GS_PSM_CT24 ||
           cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
}

uint32_t EffectiveFbMask(uint8_t psm, uint32_t fbmsk) noexcept
{
    if (psm == GS_PSM_CT24) return fbmsk & 0x00FFFFFFu;
    if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) return fbmsk & 0x80F8F8F8u;
    return fbmsk;
}

GSDx11PageSet EstimateTexPages(const GSTex0Reg &tex0, uint16_t texW, uint16_t texH) noexcept
{
    const uint32_t baseByte = tex0.tbp0 * 256u;
    const uint32_t stridePx = std::max<uint32_t>(static_cast<uint32_t>(tex0.tbw) * 64u, texW);
    const uint32_t totalPx = stridePx * static_cast<uint32_t>(texH);
    uint32_t sizeBytes = totalPx * 4u;
    if (tex0.psm == GS_PSM_T4) sizeBytes = (totalPx + 1u) / 2u;
    else if (tex0.psm == GS_PSM_T8) sizeBytes = totalPx;
    else if (tex0.psm == GS_PSM_CT16 || tex0.psm == GS_PSM_CT16S) sizeBytes = totalPx * 2u;
    return GSDx11PageSet::pagesForRect(baseByte, sizeBytes);
}

inline GSDx11EvalResult Reject(GSDx11RejectReason r) noexcept { return {false, r}; }
} // namespace

const char *RejectReasonName(GSDx11RejectReason reason) noexcept
{
    const size_t idx = static_cast<size_t>(reason);
    return idx < std::size(kReasonNames) ? kReasonNames[idx] : "UNKNOWN";
}

GSDx11Bbox computePrimBbox(const GSPrimitiveBatch &batch) noexcept
{
    GSDx11Bbox box{};
    if (batch.vertexCount < 3u) return box;
    // 【实现待定】核实 gs_frontend 是否已对 GSVertex::x/y 减去 xyoffset
    const auto &v0 = batch.vertices[0];
    const auto &v1 = batch.vertices[1];
    const auto &v2 = batch.vertices[2];
    if (!std::isfinite(v0.x) || !std::isfinite(v0.y) ||
        !std::isfinite(v1.x) || !std::isfinite(v1.y) ||
        !std::isfinite(v2.x) || !std::isfinite(v2.y)) return box;

    const float area2 = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (area2 == 0.0f) return box;

    const auto &sc = batch.state.context.scissor;
    box.minX = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.x, v1.x, v2.x}))), sc.x0);
    box.maxX = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.x, v1.x, v2.x}))), sc.x1);
    box.minY = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.y, v1.y, v2.y}))), sc.y0);
    box.maxY = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.y, v1.y, v2.y}))), sc.y1);
    box.valid = (box.minX <= box.maxX) && (box.minY <= box.maxY);
    return box;
}

bool bboxIntersects(const GSDx11Bbox &a, const GSDx11Bbox &b) noexcept
{
    return a.valid && b.valid && a.minX <= b.maxX && a.maxX >= b.minX && a.minY <= b.maxY && a.maxY >= b.minY;
}

bool sameTarget(const GSDx11EvalContext &a, const GSDx11EvalContext &b) noexcept
{
    if (a.fbp != b.fbp || a.fbw != b.fbw || a.psm != b.psm ||
        a.scX0 != b.scX0 || a.scX1 != b.scX1 || a.scY0 != b.scY0 || a.scY1 != b.scY1 || a.hasZ != b.hasZ)
        return false;
    return !a.hasZ || (a.zbp == b.zbp && a.zpsm == b.zpsm);
}

GSDx11BlendMapping mapBlend(const GSPrimReg &prim,
                            const GSDecodedAlphaReg &alpha,
                            bool supportsDualSource,
                            bool alphaMayExceed128) noexcept
{
    GSDx11BlendMapping out{};
    if (!prim.abe)
    {
        out.supported = true;
        out.blendOp = GSDx11BlendOp::Add;
        out.srcBlend = GSDx11BlendFactor::One;
        out.destBlend = GSDx11BlendFactor::Zero;
        return out;
    }

    // C==1(Ad)、选择子==3、FIX>0x80、As>128 均强制回退
    if (alpha.a == 3u || alpha.b == 3u || alpha.c == 3u || alpha.d == 3u || alpha.c == 1u) return out;
    if (alpha.c == 2u && alpha.fix > 0x80u) return out;
    if (alpha.c == 0u && alphaMayExceed128) return out;

    const auto make = [&](GSDx11BlendOp op, GSDx11BlendFactor src, GSDx11BlendFactor dst,
                          float factor, bool dual) noexcept {
        out.supported = true;
        out.blendOp = op;
        out.srcBlend = src;
        out.destBlend = dst;
        out.blendFactor = factor;
        out.dualSource = dual;
        return out;
    };

    const float fixF = static_cast<float>(alpha.fix) / 128.0f;
    const auto srcA = supportsDualSource ? GSDx11BlendFactor::Src1Alpha : GSDx11BlendFactor::SrcAlpha;

    // 待实测风险：INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；(0,1,0,1) 要求双源能力
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
        return supportsDualSource
                   ? make(GSDx11BlendOp::Add, GSDx11BlendFactor::Src1Alpha, GSDx11BlendFactor::InvSrc1Alpha, 0.0f, true)
                   : out;
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::InvBlendFactor, fixF, false);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    return out;
}

GSDx11ComparisonFunc mapDepthFunc(uint8_t ztst) noexcept
{
    // 强依赖反深度前提（PS2 Z 越大越近）；HW_RT 未完成 0..1 归一化与反深度翻转前不得套用
    switch (ztst)
    {
    case 0u: return GSDx11ComparisonFunc::Never;
    case 1u: return GSDx11ComparisonFunc::Always;
    case 2u: return GSDx11ComparisonFunc::GreaterEqual;
    case 3u: return GSDx11ComparisonFunc::Greater;
    default: return GSDx11ComparisonFunc::Always; // 非法 ztst 保守回落 Always
    }
}

GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept
{
    if (!ctx.dxReady || ctx.deviceLost) return Reject(GSDx11RejectReason::DeviceUnready);

    const auto &st = batch.state;
    const auto &gs = st.context;
    // P0-2：准入只放 3 顶点三角族；STRIP/FAN/POINT/LINE/SPRITE 回退 CPU，
    // 避免 TRIANGLELIST 拓扑下把非三角图元当三角发射产生杂散三角形。
    if (batch.vertexCount != 3u || st.prim.type != GS_PRIM_TRIANGLE)
        return Reject(GSDx11RejectReason::PrimType);

    // R2-4：纹理采样只读副本路径未解锁（enableTextureSample=false）时，带纹理图元早拒并完整
    // 回退 GSCpuBackend，避免采样黑块；下方纹理 PSM/配置/页重叠检查保留为路径放开时的判定。
    if (st.prim.tme && !ctx.enableTextureSample)
        return Reject(GSDx11RejectReason::TextureEnabled);
    // P1-1：CLUT 索引采样未解锁（enableClutSample=false）时，T8/T4 继续回退 CPU。
    if (st.prim.tme && !ctx.enableClutSample && IsIndexedTexPsm(gs.tex0.psm))
        return Reject(GSDx11RejectReason::TextureEnabled);

    if (gs.scissor.x0 > gs.scissor.x1 || gs.scissor.y0 > gs.scissor.y1 ||
        gs.scissor.x1 >= 2048u || gs.scissor.y1 >= 2048u)
        return Reject(GSDx11RejectReason::ScissorInvalid);

    // agx round5 复核（P0-1）：xyoffset 须在变换层按减号扣减；该扣减未实现前，
    // 非零 xyoffset 图元回退 CPU，避免顶点未平移导致出 NDC / 越界污染。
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
    // B2(A6)：M1 UAV 路径不写深度（PS 只写颜色 UAV）。写 Z 仅在二期 HW_RT 开放：
    //   PS 必须输出 SV_Depth = float(zv)/16777216.0；VS bbox 四边形 z 不得取 0.0，
    //   否则整批像素被系统性错拒。整数 Z 归一化 / 反深度翻转在 HW_RT 未完成前，
    //   mapDepthFunc 不套用深度比较。

    if (test.date) return Reject(GSDx11RejectReason::Date);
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
        bool alphaOver128 = false; // B3：初值不取 tme；逐顶点判 a>128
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
        // 待实测风险：TEX1.mmin、HIGHLIGHT(tfx>=2) 归一化、VS 齐次除法
        if (gs.tex0.tbw == 0u || st.textureWidth == 0u || st.textureHeight == 0u ||
            (st.linearFilter && tex1.mmin >= 2u) || gs.tex0.tfx >= 2u)
            return Reject(GSDx11RejectReason::TexCfgBad);

        // Q2 CLUT 准入：校验 CPSM 合法性与 CSM2 开关；CSM2 且 cbw==0 拒绝回退 CPU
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
    uint zv = DsToUint32(zd);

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


----- FILE: dx11_work/02_agx/round9/code_q5/ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp -----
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
----- END FILE -----


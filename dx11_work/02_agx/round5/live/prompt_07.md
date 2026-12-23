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


# Q7【DX11 渲染级逐像素自检 / 回放 harness 设计】

## 现状（HEAD=dd71039，源码原文见文末 FILE 块）

- 既有对比自检：`smoke/gs_compare_selfcheck.cpp`（CPU↔glhw，同 4MiB vram、同组 batch，Present 后逐像素 `GSMem::ReadCT32` 比较，输出 diff/总数/首差异坐标；Case：纯色三角、CT32 纹理、ABE、xyoffset）。
- DX11 后端：`GSDx11Backend(config)`（`gs_dx11_backend.h:29`），`Initialize(vram,size)` → `Submit/LoadClut/BeginTransfer/Flush/TextureFlush/Sync/Present/ReadVram...`；内部持 `cpu_` 回退；准入拒绝时整图元回退 CPU；可观测计数 `AcceptedCount/FallbackCount/ClutSkipCount/RejectCount(reason)`。
- DX11 配置：`GSDx11Config`（`PS2X_DX11_SAME_STATE_BATCH`、`PS2X_DX11_HW_BLEND`、`enableTextureSampling`、`enableClutSample`、`preciseDirtyPages` 等，默认口径见 config.h）。
- 限制：当前准入仅放 3 顶点三角族；索引纹理/CSM2/深度测试/xyoffset 等未解锁项回退 CPU；自检必须如实记录 accepted/fallback 计数，不伪造通过。

## 请给 `smoke/dx11_compare_selfcheck.cpp` 完整设计

1. **同构双后端流程**：两份独立 4MiB vram（CPU 参考 / DX11），同一组 `GSPrimitiveBatch` 与 `GSPresentationRequest`，分别 `Initialize → Submit(序列) → LoadClut(需要时) → Flush → Sync(Finish) → Present`；DX11 侧记录 `AcceptedCount/FallbackCount/RejectCount`。
2. **逐像素比较**：帧矩形内按 PSM 经 GSMem 读回（CT32/CT16 口径），CPU vram 与 DX11 `ReadVram`/快照逐像素比对，输出 diff 像素数/总数、首差异坐标、每 Case 的 accepted/fallback 计数；拒绝回退的用例单独标注 `FALLBACK`，不计入 GPU 像素一致率。
3. **用例矩阵**（每个给 batch 构造要点，对照 gs_compare_selfcheck.cpp 风格）：
   - A 纯色三角（CT32，zmask=1/ztst=Always）；
   - B CT32 纹理（tme=1，tcc=0，简单 UV，REPEAT）；
   - C T8 + CLUT（索引纹理，CLUT 256 色；前置 Q2 开关）；
   - D ABE 混合（alpha 组合固定 src/dst，顶点 alpha 与纹理 alpha 分别覆盖）；
   - E xyoffset 非零（12.4 定点；当前准入回退 CPU，标注 FALLBACK 行为）；
   - F Z 写/测（Z32，zmask=1，ztst=Always；对比深度写入后的颜色帧；未解锁项如实标注）。
4. **默认开关改 1 的判定门槛**：给出 `PS2X_DX11_SAME_STATE_BATCH`（同态合批）与 `PS2X_DX11_HW_BLEND`（GPU 混合）从默认 0 翻 1 的量化门槛——如哪些 Case GPU accepted 率、像素一致率（diff 像素占比阈值）、连续帧/多 bbox 用例无回退、HD4400 真机通过；分开关给门槛，不捆绑。
5. **构建与运行口径**：独立于 runtime 构建的 smoke 程序；`PS2X_ENABLE_DX11=ON` 编译依赖；WARP/硬件设备失败的退出码口径；env 开关清单（与 config.h 一致）。
6. **未验证风险**：回退 CPU 用例的一致性不算 GPU 验收；CLUT/纹理未解锁用例只能记 FALLBACK；逐像素比较受反深度/未归一化口径限制的部分如何标注。

## 交付格式

- 先给裁决要点（harness 边界、双后端隔离、计数口径、门槛分级）。
- 给**完整可编译的 harness 源码**（`=== FILE: smoke/dx11_compare_selfcheck.cpp ===` 块），含 batch 构造、双后端驱动、比较与统计输出、main 退出码；需要的辅助结构/常量一并给出，不省略 include。
- 给构建脚本口径（可对照 `compile_dx11.bat`）与未验证风险。

## 现状源码 FILE 块


----- FILE: dx11_work/03_impl/smoke/gs_compare_selfcheck.cpp -----
// round4 CPU↔glhw 回放对比自检（独立于 runtime 构建，直构后端）。
// 同一份 4MiB VRAM、同一组 GSBatch，分别喂 GSCpuBackend（参考）与 GSGlHwBackend（PS2X_GS_BACKEND=gl 路径），
// Submit -> Flush -> Present 后逐像素比较帧矩形 CT32 内容，打印每 Case 差异像素数/总数与首差异坐标。
// 一致写 PASS；不一致如实列出；GL 未放行的用例按诊断拒绝计数记录，不伪造通过。
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/glhw/gs_gl_config.h"
#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kFbp = 0u;
constexpr uint32_t kFbpBlocks = kFbp << 5u;
constexpr uint32_t kFbw = 4u;
constexpr uint32_t kWidth = kFbw * 64u;
constexpr uint32_t kHeight = 256u;

// 纯色三角（参考 CPU 与 GL 都应画到重心 (120,120)）。
GSPrimitiveBatch MakeBaseTriangle() noexcept
{
    GSPrimitiveBatch batch{};
    batch.vertexCount = 3u;
    batch.state.prim.type = GS_PRIM_TRIANGLE;
    batch.state.prim.iip = false;
    batch.state.prim.tme = false;
    batch.state.prim.fge = false;
    batch.state.prim.abe = false;
    batch.state.prim.aa1 = false;
    batch.state.prim.fst = false;
    batch.state.colclamp = 1u;
    batch.state.dthe = 0u;
    batch.state.pabe = false;
    batch.state.scanmsk = 0u;

    GSContext &gs = batch.state.context;
    gs.frame.fbp = kFbp;
    gs.frame.fbw = kFbw;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kWidth - 1u;
    gs.scissor.y1 = kHeight - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.fba = 0u;
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    gs.test = (1ull << 16u) | (1ull << 17u);

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    return batch;
}

GSPresentationRequest MakeRequest() noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull;
    req.display1 = (static_cast<uint64_t>(kWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(GS_PSM_CT32) & 0x1Full) << 15u);
    GSFrameReg src{};
    src.fbp = kFbp;
    src.fbw = kFbw;
    src.psm = GS_PSM_CT32;
    src.fbmsk = 0u;
    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = kFbp;
    req.contextFrames[0] = src;
    return req;
}

struct CompareResult
{
    uint64_t total = 0u;
    uint64_t diff = 0u;
    uint32_t firstX = UINT32_MAX;
    uint32_t firstY = UINT32_MAX;
    uint32_t glAccepted = 0u;
    uint32_t glFallback = 0u;
    bool glActive = false;
};

// 在同一个 vram 上先后跑 CPU 与 GL，比较帧矩形 CT32 像素。
CompareResult CompareCase(const char *tag, const GSPrimitiveBatch &batch)
{
    CompareResult res{};
    GSPresentationRequest req = MakeRequest();

    // ---- CPU 参考后端 ----
    std::vector<uint8_t> cpuVram(kVramBytes, 0u);
    GSCpuBackend cpuBackend;
    cpuBackend.Initialize(cpuVram.data(), static_cast<uint32_t>(cpuVram.size()));
    cpuBackend.Submit(batch);
    cpuBackend.Flush();
    cpuBackend.Present(req);

    // ---- GL 硬件后端 ----
    std::vector<uint8_t> glVram(kVramBytes, 0u);
    GSGlConfig glCfg{};
    glCfg.requestedPath = GSGlPathMode::Fbo33;
    glCfg.enablePboReadback = true;
    glCfg.pboNonBlocking = false;
    glCfg.enablePersistentRing = false;
    glCfg.enableDepthTest = false;
    glCfg.enableDiagnostics = true;
    glCfg.diagnosticsIntervalFrames = 0u;
    glCfg.failTest = GSGlFailTest::None;
    GSGlHwBackend glBackend(glCfg);
    glBackend.Initialize(glVram.data(), static_cast<uint32_t>(glVram.size()));
    glBackend.Submit(batch);
    glBackend.Flush();
    glBackend.Present(req);

    const GSGlDiagnosticsSnapshot diag = glBackend.GetDiagnosticsSnapshot();
    res.glActive = glBackend.IsHardwareActive() && !glBackend.IsDeviceLost();
    res.glAccepted = static_cast<uint32_t>(diag.gpuAcceptedPrims);
    res.glFallback = static_cast<uint32_t>(diag.cpuFallbackPrims);

    for (uint32_t y = 0u; y < kHeight; ++y)
    {
        for (uint32_t x = 0u; x < kWidth; ++x)
        {
            ++res.total;
            const uint32_t cpuPx = GSMem::ReadCT32(cpuVram.data(), kFbpBlocks, kFbw, x, y);
            const uint32_t glPx = glBackend.ReadVram(GS_PSM_CT32, kFbpBlocks, kFbw, x, y);
            if (cpuPx != glPx)
            {
                ++res.diff;
                if (res.diff == 1u)
                {
                    res.firstX = x;
                    res.firstY = y;
                }
            }
        }
    }

    std::printf("[compare] %s: glActive=%d accepted=%u fallback=%u diff=%llu/%llu",
                tag, res.glActive ? 1 : 0, res.glAccepted, res.glFallback,
                static_cast<unsigned long long>(res.diff), static_cast<unsigned long long>(res.total));
    if (res.diff > 0u)
    {
        std::printf(" firstDiff=(%u,%u)", res.firstX, res.firstY);
    }
    std::printf(" -> %s\n", res.diff == 0u ? "PASS" : "DIFF");
    std::fflush(stdout);
    return res;
}

// Case B：带 CT32 纹理的三角（tme=1，简单 UV）。
GSPrimitiveBatch MakeTexturedBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u;
    gs.tex0.tbw = 4u;
    gs.tex0.psm = GS_PSM_CT32;
    gs.tex0.tw = 4u;
    gs.tex0.th = 4u;
    gs.tex0.tcc = 0u;
    gs.tex0.tfx = 0u;
    gs.clamp = 0ull; // REPEAT/REPEAT
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].u = static_cast<uint16_t>(64u * i);
        b.vertices[i].v = static_cast<uint16_t>(64u * i);
        b.vertices[i].s = static_cast<float>(i) / 3.0f;
        b.vertices[i].t = static_cast<float>(i) / 3.0f;
    }
    return b;
}

// Case C：ABE 混合（CS*As + Cd，alpha a=0,b=2,c=0,d=1 -> AdditiveSrcAlpha）。
GSPrimitiveBatch MakeAbeBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.abe = true;
    // alpha 位域：A bits0..1=0, B bits2..3=2, C bits4..5=0, D bits6..7=2。
    b.state.context.alpha = (0u) | (2u << 2u) | (0u << 4u) | (2u << 6u);
    for (uint32_t i = 0u; i < 3u; ++i)
        b.vertices[i].a = 200u;
    return b;
}

// Case D：非零 xyoffset（12.4 定点，16 = 1.0 像素）。
GSPrimitiveBatch MakeOffsetBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.xyoffset.ofx = 16u;
    b.state.context.xyoffset.ofy = 16u;
    return b;
}
} // namespace

int main()
{
    const CompareResult a = CompareCase("A_Solid", MakeBaseTriangle());
    const CompareResult b = CompareCase("B_Textured", MakeTexturedBatch());
    const CompareResult c = CompareCase("C_ABE", MakeAbeBatch());
    const CompareResult d = CompareCase("D_xyOffset", MakeOffsetBatch());

    const bool allPass = (a.diff == 0u) && (b.diff == 0u) && (c.diff == 0u) && (d.diff == 0u);
    std::printf("[compare] STATUS: %s\n", allPass ? "PASS" : "DIFF");
    std::fflush(stdout);
    return allPass ? 0 : 4;
}

----- END FILE -----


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

    GSDx11Config config_{};
    const GSRegisters *displayRegs_ = nullptr;
    std::unique_ptr<GSCpuBackend> cpu_;
    std::unique_ptr<GSDx11Device> device_;
    std::unique_ptr<GSDx11Vram> vram_;
    std::unique_ptr<GSDx11Shaders> shaders_;
    std::unique_ptr<GSDx11RingBuffer> vertexRing_;
    std::unique_ptr<GSDx11RingBuffer> constRing_;
    std::unique_ptr<GSDx11ClutState> clutState_;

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
    std::array<uint64_t, 32> rejectCounts_{};
    // R2-5：自上次回拷以来是否有 GPU 写入；无脏页时 Present 跳过 PullGpu。
    mutable bool gpuWroteSinceSync_ = false;
    char lastError_[256]{};
};

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config);
std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs = nullptr);

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h -----
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h
// 来源：reply_05（r_3feae65422dedc5e/rc_c0616bb33dbe25d3，4 Neon）基础结构
//       + reply_21（补读同步追加字段，r_fb9772423daa866e/rc_7ad6b01671118d6a，4 Neon）
#pragma once

#include <cstdint>

enum class GSDx11BackendChoice : uint8_t
{
    Cpu = 0,
    Dx11 = 1,
};

enum class GSDx11FailTestMode : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
};

struct GSDx11Config
{
    GSDx11BackendChoice backend = GSDx11BackendChoice::Cpu; // PS2X_GS_BACKEND: "cpu"|"dx11"
    bool enableCompare = false;                             // PS2X_GS_COMPARE: 0..1
    uint32_t compareTolerance = 0;                          // PS2X_GS_COMPARE_TOLERANCE: 0..255
    GSDx11FailTestMode failTest = GSDx11FailTestMode::None; // PS2X_GS_FAIL_TEST: ""|"context"|"shaders"

    // 未验证路径，默认全部 OFF
    bool enableHwRt = false;                                // PS2X_GS_DX11_HW_RT: 0..1
    bool enableBatching = false;                            // PS2X_GS_DX11_BATCH: 0..1
    bool enableRingReuse = false;                           // PS2X_GS_DX11_RING_REUSE: 0..1
    bool enableD1D2 = false;                                // PS2X_GS_DX11_D1D2: 0..1
    bool enableGpuTiming = false;                           // PS2X_GS_DX11_GPU_TIMING: 0..1

    uint32_t clutSlots = 64;                                // PS2X_GS_DX11_CLUT_SLOTS: [8,256] pow2
    bool enablePerfProbe = false;                           // PS2X_GS_DX11_PERF_PROBE: 0..1
    uint32_t diagIntervalFrames = 60;                       // PS2X_GS_DX11_DIAG_INTERVAL: [1,3600]
    uint32_t errCheckBudget = 64;                           // PS2X_GS_DX11_ERR_CHECK_BUDGET: [1,4096]

    bool enablePerfLadder = false;                          // PS2X_GS_DX11_PERF_LADDER: 0..1
    uint32_t targetFps = 60;                                // PS2X_GS_DX11_TARGET_FPS: [15,240]
    bool enableCpuAsync = false;                            // PS2X_GS_DX11_CPU_ASYNC: 0..1
    bool useWarpAdapter = false;                            // PS2X_GS_DX11_WARP: 0..1

    // ---- 补读同步追加（reply_21；上游 sec_4.1/4.2 开关口径，一期默认 OFF）----
    uint32_t batchMaxPrims = 256u;     // PS2X_DX11_BATCH_MAX: clamp [1,256]（BATCH=0 时不生效）
    uint32_t skipEmptyMask = 0u;       // PS2X_DX11_SKIP_EMPTY: 0..15 (b0:sprOut b1:sprEmp b2:triDeg b3:triBox; 一期默认0只计数)
    bool enableDynamicRing = false;    // PS2X_DX11_DYNAMIC_RING: primsBuf DYNAMIC+DISCARD 替代 UpdateSubresource
    uint8_t perfProbeMode = 0u;         // PS2X_DX11_PERF_PROBE(0|1|2) / PS2X_DX11_NULL_PS=1(=1); 1/2态【实现待定】
    // 一期诊断开关（默认 OFF，关闭时零 QPC；具体采样字段【实现待定】）
    bool enableFrameDiag = false;       // PS2X_DX11_FRAME_DIAG（增 prims/draws/coveredPx/area/kicks/64哈希/>500ms尖刺）
    bool enablePrimDiag = false;        // PS2X_DX11_PRIM_DIAG（每60帧 Top-3(type,fb,zb,tex)与邻帧顶点哈希）
    bool enableCoveredPx = false;      // PS2X_DX11_COVERED_PX（CPU 几何覆盖估计计入 coveredPx_）
    bool enableHwRtSurvey = false;     // PS2X_DX11_HW_RT_SURVEY（纯计数调研：ZTST/zmask/ABE/ALPHA/ATST/AFAIL/PSM/页重叠）
    uint32_t surveyEvery = 60u;        // PS2X_DX11_SURVEY_EVERY: [1,3600]
    bool enableUpdDiag = false;        // PS2X_DX11_UPD_DIAG（上传路径 QPC 分解）
    uint32_t updEvery = 60u;           // PS2X_DX11_UPD_EVERY: [1,3600]
    // PS2X_DX11_INST_SLOT：一期不做；PS2X_DX11_PRESENT_INTERVAL：二期交换链【实现待定】

    // ---- v2 第二轮补读同步（第 29 轮口径）----
    bool enableShaderCache = false;       // PS2X_DX11_SHADER_CACHE: 0..1（DXBC 磁盘缓存，默认 OFF）
    bool presentFallback = true;          // PS2X_GS_PRESENT_FALLBACK: 非黑像素≤256 时用上下文帧
    bool skipVk = false;                 // PS2X_DX11_SKIP_VK: 本项目无 VK，仅记录口径，不接 Vulkan
    uint32_t ringBytes = 32u * 1024u * 1024u; // PS2X_DX11_RING_BYTES: clamp 16..64 MiB，320B 对齐

    // ---- round2 增量（digest R2-21..R2-81）：新行为默认 ON，env 可回退旧行为 ----
    // R2-1：不在每图元 Flush/Sync/PushGpu，排空只在批边界做一次。
    //       PS2X_DX11_BATCH_DRAIN=0 回退到旧的每图元排空（旧代码保留）。
    bool batchFlushDrain = true;
    // R2-2：脏页按 bbox 像素区间逐行估算，不再整行 fbw*64*bpp 标脏。
    //       PS2X_DX11_PRECISE_PAGES=0 回退整行估算（旧 EstimateTargetPages 保留）。
    bool preciseDirtyPages = true;
    // R2-3：同状态键连续图元合批进一次 Draw(4*n)，状态变化才 flush。
    //       PS2X_DX11_SAME_STATE_BATCH=0 回退逐图元 Draw。
    bool sameStateBatching = false;   // PS2X_DX11_SAME_STATE_BATCH: 0..1（回放验证前保守默认关）
    // R2-4：纹理采样只读副本（SRV）路径；round2-fix 默认 ON，关闭时 tme 仍回退 CPU。
    bool enableTextureSampling = true;  // PS2X_DX11_TEXTURE_SAMPLE: 0..1
    // R2-4：CLUT 256×1 查找表采样（T8/T4 索引）；round2-fix 仍默认 OFF（调色板路径未验）。
    bool enableClutSample = false;      // PS2X_DX11_CLUT_SAMPLE: 0..1
    bool enableCsm2Clut = false;        // PS2X_DX11_CLUT_CSM2: 0..1（默认 0，CSM2 保守回退 CPU）
    // R2-4：放开混合门（走已有 mapBlend/blend state）；round2-fix 默认 ON，不支持组合仍回退。
    bool hwBlendOpen = false;           // PS2X_DX11_HW_BLEND: 0..1（混合未实测前保守默认关）
    // R2-5：Present 仅回拷显示区域/无 GPU 脏页时跳过 PullGpu；PS2X_DX11_REGION_PULL=0 恢复整块回拷。
    bool regionPresentPull = true;
    // Q1：Present 显示路径用双 staging + EVENT 非阻塞异步回读；其他路径/回放比对强制同步。
    //       PS2X_DX11_ASYNC_PULL=1 放开；默认 0 保守同步路径不变。enableCompare 开启时强制同步。
    bool asyncPull = false;
    // R2-6：PS2X_DX11_STATS=1 周期打印 accepted/fallback/reject 计数；默认 OFF。
    bool statsLogging = false;
};

const GSDx11Config &LoadGSDx11ConfigFromEnv();

inline bool IsDx11BackendRequestedFromEnv() noexcept
{
    return LoadGSDx11ConfigFromEnv().backend == GSDx11BackendChoice::Dx11;
}

inline const char *FailTestModeName(GSDx11FailTestMode mode) noexcept
{
    switch (mode)
    {
    case GSDx11FailTestMode::Context: return "context";
    case GSDx11FailTestMode::Shaders: return "shaders";
    case GSDx11FailTestMode::None:
    default: return "none";
    }
}

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/gs_types.h -----
#pragma once

#include <cstddef>
#include <array>
#include <cstdint>
#include <vector>

enum GSPrimType : uint8_t
{
    GS_PRIM_POINT = 0,
    GS_PRIM_LINE = 1,
    GS_PRIM_LINESTRIP = 2,
    GS_PRIM_TRIANGLE = 3,
    GS_PRIM_TRISTRIP = 4,
    GS_PRIM_TRIFAN = 5,
    GS_PRIM_SPRITE = 6,
};

enum GSPsm : uint8_t
{
    GS_PSM_CT32 = 0,
    GS_PSM_CT24 = 1,
    GS_PSM_CT16 = 2,
    GS_PSM_CT16S = 10,
    GS_PSM_T8 = 19,
    GS_PSM_T4 = 20,
    GS_PSM_T8H = 27,
    GS_PSM_T4HL = 36,
    GS_PSM_T4HH = 44,
    GS_PSM_Z32 = 48,
    GS_PSM_Z24 = 49,
    GS_PSM_Z16 = 50,
    GS_PSM_Z16S = 58,
};

enum GSGifFormat : uint8_t
{
    GIF_FMT_PACKED = 0,
    GIF_FMT_REGLIST = 1,
    GIF_FMT_IMAGE = 2,
    GIF_FMT_DISABLED = 3,
};

enum GSRegId : uint8_t
{
    GS_REG_PRIM = 0x00,
    GS_REG_RGBAQ = 0x01,
    GS_REG_ST = 0x02,
    GS_REG_UV = 0x03,
    GS_REG_XYZF2 = 0x04,
    GS_REG_XYZ2 = 0x05,
    GS_REG_TEX0_1 = 0x06,
    GS_REG_TEX0_2 = 0x07,
    GS_REG_CLAMP_1 = 0x08,
    GS_REG_CLAMP_2 = 0x09,
    GS_REG_FOG = 0x0A,
    GS_REG_XYZF3 = 0x0C,
    GS_REG_XYZ3 = 0x0D,
    GS_REG_AD = 0x0F,
    GS_REG_TEX1_1 = 0x14,
    GS_REG_TEX1_2 = 0x15,
    GS_REG_TEX2_1 = 0x16,
    GS_REG_TEX2_2 = 0x17,
    GS_REG_XYOFFSET_1 = 0x18,
    GS_REG_XYOFFSET_2 = 0x19,
    GS_REG_PRMODECONT = 0x1A,
    GS_REG_PRMODE = 0x1B,
    GS_REG_TEXCLUT = 0x1C,
    GS_REG_SCANMSK = 0x22,
    GS_REG_MIPTBP1_1 = 0x34,
    GS_REG_MIPTBP1_2 = 0x35,
    GS_REG_MIPTBP2_1 = 0x36,
    GS_REG_MIPTBP2_2 = 0x37,
    GS_REG_TEXA = 0x3B,
    GS_REG_FOGCOL = 0x3D,
    GS_REG_TEXFLUSH = 0x3F,
    GS_REG_SCISSOR_1 = 0x40,
    GS_REG_SCISSOR_2 = 0x41,
    GS_REG_ALPHA_1 = 0x42,
    GS_REG_ALPHA_2 = 0x43,
    GS_REG_DIMX = 0x44,
    GS_REG_DTHE = 0x45,
    GS_REG_COLCLAMP = 0x46,
    GS_REG_TEST_1 = 0x47,
    GS_REG_TEST_2 = 0x48,
    GS_REG_PABE = 0x49,
    GS_REG_FBA_1 = 0x4A,
    GS_REG_FBA_2 = 0x4B,
    GS_REG_FRAME_1 = 0x4C,
    GS_REG_FRAME_2 = 0x4D,
    GS_REG_ZBUF_1 = 0x4E,
    GS_REG_ZBUF_2 = 0x4F,
    GS_REG_BITBLTBUF = 0x50,
    GS_REG_TRXPOS = 0x51,
    GS_REG_TRXREG = 0x52,
    GS_REG_TRXDIR = 0x53,
    GS_REG_HWREG = 0x54,
    GS_REG_SIGNAL = 0x60,
    GS_REG_FINISH = 0x61,
    GS_REG_LABEL = 0x62,
};

struct GSVertex
{
    float x = 0.0f;
    float y = 0.0f;
    double z = 0.0;
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 0;
    float q = 1.0f;
    float s = 0.0f;
    float t = 0.0f;
    uint16_t u = 0;
    uint16_t v = 0;
    uint8_t fog = 0;
};

struct GSFrameReg
{
    uint32_t fbp = 0;
    uint32_t fbw = 0;
    uint8_t psm = 0;
    uint32_t fbmsk = 0;
};

struct GSZbufReg
{
    uint32_t zbp = 0;
    uint8_t psm = 0;
    bool zmask = false;
};

struct GSScissorReg
{
    uint16_t x0 = 0;
    uint16_t x1 = 0;
    uint16_t y0 = 0;
    uint16_t y1 = 0;
};

struct GSTex0Reg
{
    uint32_t tbp0 = 0;
    uint8_t tbw = 0;
    uint8_t psm = 0;
    uint8_t tw = 0;
    uint8_t th = 0;
    uint8_t tcc = 0;
    uint8_t tfx = 0;
    uint32_t cbp = 0;
    uint8_t cpsm = 0;
    uint8_t csm = 0;
    uint8_t csa = 0;
    uint8_t cld = 0;
};

struct GSXYOffsetReg
{
    uint16_t ofx = 0;
    uint16_t ofy = 0;
};

struct GSTexaReg
{
    uint8_t ta0 = 0;
    bool aem = false;
    uint8_t ta1 = 0;
};

struct GSTexClutReg
{
    uint8_t cbw = 0;
    uint8_t cou = 0;
    uint16_t cov = 0;
};

struct GSContext
{
    GSFrameReg frame;
    GSScissorReg scissor;
    GSTex0Reg tex0;
    GSXYOffsetReg xyoffset;
    GSZbufReg zbuf;
    uint64_t tex1 = 0;
    uint64_t miptbp1 = 0;
    uint64_t miptbp2 = 0;
    uint64_t clamp = 0;
    uint64_t alpha = 0;
    uint64_t test = 0;
    uint64_t fba = 0;
};

struct GSPrimReg
{
    GSPrimType type = GS_PRIM_POINT;
    bool iip = false;
    bool tme = false;
    bool fge = false;
    bool abe = false;
    bool aa1 = false;
    bool fst = false;
    bool ctxt = false;
    bool fix = false;
};

struct GSBitBltBuf
{
    uint32_t sbp = 0;
    uint8_t sbw = 0;
    uint8_t spsm = 0;
    uint32_t dbp = 0;
    uint8_t dbw = 0;
    uint8_t dpsm = 0;
};

struct GSTrxPos
{
    uint16_t ssax = 0;
    uint16_t ssay = 0;
    uint16_t dsax = 0;
    uint16_t dsay = 0;
    uint8_t dir = 0;
};

struct GSTrxReg
{
    uint16_t rrw = 0;
    uint16_t rrh = 0;
};

struct GSDrawState
{
    GSContext context{};
    GSPrimReg prim{};
    GSTexaReg texa{};
    GSTexClutReg texclut{};
    bool pabe = false;
    uint64_t scanmsk = 0;
    uint64_t dimx = 0;
    uint64_t dthe = 0;
    uint64_t colclamp = 0;
    uint8_t fogR = 0;
    uint8_t fogG = 0;
    uint8_t fogB = 0;
    uint16_t textureWidth = 1;
    uint16_t textureHeight = 1;
    bool linearFilter = false;
};

struct GSPrimitiveBatch
{
    // 容量 8：生产前端 buildDrawBatch 仍 clamp 到 3；容量放宽仅用于自检构造 strip/fan 4 顶点图元。
    std::array<GSVertex, 8> vertices{};
    uint8_t vertexCount = 0;
    GSDrawState state{};
};

struct GSTransferCommand
{
    GSBitBltBuf bitbltbuf{};
    GSTrxPos trxpos{};
    GSTrxReg trxreg{};
    uint32_t direction = 3;
};

struct GSTransferSnapshot
{
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t totalPixels = 0;
    uint32_t copiedPixels = 0;
    uint32_t direction = 3;
    size_t localToHostPendingBytes = 0;
};

struct GSPresentationRequest
{
    uint64_t pmode = 0;
    uint64_t smode2 = 0;
    uint64_t dispfb1 = 0;
    uint64_t display1 = 0;
    uint64_t dispfb2 = 0;
    uint64_t display2 = 0;
    uint64_t bgcolor = 0;
    uint64_t vsyncTick = 0;
    GSFrameReg contextFrames[2]{};
    GSFrameReg preferredSource{};
    uint32_t preferredDestFbp = 0;
    bool hasPreferredSource = false;
};

struct PresentationFrame
{
    std::vector<uint8_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t displayFbp = 0;
    uint32_t sourceFbp = 0;
    bool usedPreferred = false;

    explicit operator bool() const
    {
        return !pixels.empty() && width != 0u && height != 0u;
    }
};

enum class GSSyncReason : uint8_t
{
    Finish,
    LocalToHost,
    Presentation,
    DebugReadback,
    Reset,
};

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/gs_backend.h -----
#pragma once

#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <vector>

class GSRasterBackend
{
public:
    virtual ~GSRasterBackend() = default;

    virtual void Initialize(uint8_t *vram, uint32_t vramSize) = 0;
    virtual void Reset() = 0;

    virtual void Submit(const GSPrimitiveBatch &batch) = 0;
    virtual void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) = 0;

    virtual void BeginTransfer(const GSTransferCommand &command) = 0;
    virtual void UploadImage(const uint8_t *data, uint32_t sizeBytes) = 0;

    virtual void Flush() = 0;
    virtual void TextureFlush() = 0;
    virtual void Sync(GSSyncReason reason) = 0;
    virtual PresentationFrame Present(const GSPresentationRequest &request) = 0;

    virtual bool ClearFramebuffer(const GSContext &context, uint32_t rgba) = 0;
    virtual uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) = 0;

    virtual uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const = 0;
    virtual void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) = 0;
    virtual void SnapshotVram(std::vector<uint8_t> &out) const = 0;
    virtual GSTransferSnapshot GetTransferSnapshot() const = 0;
};

----- END FILE -----


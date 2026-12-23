// Standalone GL hardware backend (GSGlHwBackend) closed-loop self-check
// (not part of the runtime build).
// 验证链路：GSGlHwBackend -> FBO 离屏光栅 ->
//   Case 1: 纯 GPU 显示区 PBO 读回 + ReadVram 拉回 + GSMem::ReadCT32 交叉核对
//   Case 2: 混合宿主脏页（PullGpuPagesToHost 路径）+ 三处一致性核对
// GL 上下文不可用或设备丢失时打印 FALLBACK 并以 0 退出。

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
constexpr uint32_t kFrameFbp = 0u;
// PS2 FRAME.FBW 单位为 64 像素：scissor (0,0)-(255,255) 宽 256px，至少需 fbw=4（4*64=256px）
constexpr uint32_t kFrameFbw = 4u;
constexpr uint32_t kFrameWidth = kFrameFbw * 64u;
constexpr uint32_t kFrameHeight = 256u;

// 三角重心测试点 (120, 120) 与宿主混合测试点 (10, 10)
constexpr uint32_t kTriPx = 120u;
constexpr uint32_t kTriPy = 120u;
constexpr uint32_t kHostPx = 10u;
constexpr uint32_t kHostPy = 10u;
constexpr uint32_t kHostExpectedRgba = 0xFF336699u; // R=0x99, G=0x66, B=0x33, A=0xFF

const char *RejectReasonName(GSGlRejectReason r) noexcept
{
    switch (r)
    {
    case GSGlRejectReason::None: return "None";
    case GSGlRejectReason::BackendFallbackOnly: return "BackendFallbackOnly";
    case GSGlRejectReason::InvalidVertexCount: return "InvalidVertexCount";
    case GSGlRejectReason::UnsupportedPrimType: return "UnsupportedPrimType";
    case GSGlRejectReason::UnsupportedFramePsm: return "UnsupportedFramePsm";
    case GSGlRejectReason::UnsupportedFrameMask: return "UnsupportedFrameMask";
    case GSGlRejectReason::UnsupportedDepthConfig: return "UnsupportedDepthConfig";
    case GSGlRejectReason::UnsupportedAlphaTest: return "UnsupportedAlphaTest";
    case GSGlRejectReason::UnsupportedDestAlphaTest: return "UnsupportedDestAlphaTest";
    case GSGlRejectReason::UnsupportedAlphaBlend: return "UnsupportedAlphaBlend";
    case GSGlRejectReason::UnsupportedTexturePsm: return "UnsupportedTexturePsm";
    case GSGlRejectReason::UnsupportedTextureClampOrFilter: return "UnsupportedTextureClampOrFilter";
    case GSGlRejectReason::UnsupportedFogOrDitherOrScanmsk: return "UnsupportedFogOrDitherOrScanmsk";
    case GSGlRejectReason::CulledByScissor: return "CulledByScissor";
    default: return "Unknown";
    }
}

bool CheckTriangleColor(uint32_t rgba) noexcept
{
    const uint32_t r = rgba & 0xFFu;
    const uint32_t g = (rgba >> 8u) & 0xFFu;
    const uint32_t b = (rgba >> 16u) & 0xFFu;
    const uint32_t a = (rgba >> 24u) & 0xFFu;
    // 纯色未混合 CT32 (255, 60, 60, 255)，允许 float<->UNORM8 往返 ±2 容差
    return r >= 253u && g >= 58u && g <= 62u && b >= 58u && b <= 62u && a == 255u;
}

uint32_t ReadFramePixelRgba(const PresentationFrame &frame, uint32_t x, uint32_t y) noexcept
{
    if (x >= frame.width || y >= frame.height)
    {
        return 0u;
    }
    const size_t offset = (static_cast<size_t>(y) * static_cast<size_t>(frame.width) + static_cast<size_t>(x)) * 4u;
    if (offset + 4u > frame.pixels.size())
    {
        return 0u;
    }
    uint32_t rgba = 0u;
    std::memcpy(&rgba, frame.pixels.data() + offset, 4u);
    return rgba;
}

GSPrimitiveBatch MakeSolidTriangleBatch() noexcept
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
    gs.frame.fbp = kFrameFbp;
    gs.frame.fbw = kFrameFbw;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kFrameWidth - 1u;
    gs.scissor.y1 = kFrameHeight - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.fba = 0u;

    // 仓库 ZMSK 极性口径：zmask=true 表示禁止写 Z；test 置 ZTE(bit16)=1、ZTST(bits17..18)=1(Always)
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    gs.test = (1ull << 16u) | (1ull << 17u);

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    return batch;
}

GSPresentationRequest MakePresentationRequest() noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull; // 启用电路 1 (en1)
    // DecodeDisplayRegDims 口径：magh=(bits23..26)+1=1, magv=(bits27..28)+1=1,
    // dw=(bits32..43)+1=256, dh=(bits44..54)+1=256
    req.display1 = (static_cast<uint64_t>(kFrameWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kFrameHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFrameFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFrameFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(GS_PSM_CT32) & 0x1Full) << 15u);

    GSFrameReg src{};
    src.fbp = kFrameFbp;
    src.fbw = kFrameFbw;
    src.psm = GS_PSM_CT32;
    src.fbmsk = 0u;

    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = kFrameFbp;
    req.contextFrames[0] = src;
    return req;
}

void PrintDiagnostics(const char *tag, const GSGlDiagnosticsSnapshot &d)
{
    std::printf("[selfcheck_hw:%s] diag: gpuAccepted=%llu cpuFallback=%llu batches=%llu verts=%llu "
                "pboReadbacks=%llu pboWaits=%llu uploadBytes=%llu readbackBytes=%llu\n",
                tag,
                static_cast<unsigned long long>(d.gpuAcceptedPrims),
                static_cast<unsigned long long>(d.cpuFallbackPrims),
                static_cast<unsigned long long>(d.batchesSubmitted),
                static_cast<unsigned long long>(d.totalVerticesSubmitted),
                static_cast<unsigned long long>(d.pboReadbackCount),
                static_cast<unsigned long long>(d.pboSyncWaitCount),
                static_cast<unsigned long long>(d.vramUploadBytes),
                static_cast<unsigned long long>(d.vramReadbackBytes));
    for (size_t i = 0; i < d.rejectCounts.size(); ++i)
    {
        if (d.rejectCounts[i] != 0u)
        {
            std::printf("[selfcheck_hw:%s] reject[%s]=%llu\n",
                        tag,
                        RejectReasonName(static_cast<GSGlRejectReason>(i)),
                        static_cast<unsigned long long>(d.rejectCounts[i]));
        }
    }
    std::fflush(stdout);
}

void PrintPixel(const char *label, uint32_t x, uint32_t y, uint32_t rgba)
{
    std::printf("[selfcheck_hw] %s@(%u,%u) RGBA=(%u,%u,%u,%u) raw=0x%08X\n",
                label,
                x,
                y,
                rgba & 0xFFu,
                (rgba >> 8u) & 0xFFu,
                (rgba >> 16u) & 0xFFu,
                (rgba >> 24u) & 0xFFu,
                rgba);
    std::fflush(stdout);
}

// 用例 1：纯 GPU 显示区（走 Present 路径 C 双 PBO 收割 + ReadVram 按页拉回）
bool RunPureGpuPboCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram)
{
    std::fill(vram.begin(), vram.end(), 0u);
    backend.Reset();
    backend.ResetDiagnostics();

    const GSPrimitiveBatch batch = MakeSolidTriangleBatch();
    const GSPresentationRequest req = MakePresentationRequest();

    backend.Submit(batch);
    backend.Flush();
    const PresentationFrame frame = backend.Present(req);

    // 1) 校验 PBO 产出的显示帧像素
    const uint32_t presentPx = ReadFramePixelRgba(frame, kTriPx, kTriPy);
    PrintPixel("case1_present_pbo", kTriPx, kTriPy, presentPx);

    // 2) 校验 ReadVram（触发 GPU 脏页按需拉回 hostVram_）
    const uint32_t readVramPx = backend.ReadVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case1_readvram", kTriPx, kTriPy, readVramPx);

    // 3) 直接用 GSMem::ReadCT32 交叉核对 host VRAM
    const uint32_t gsMemPx = GSMem::ReadCT32(vram.data(), kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case1_gsmem_ct32", kTriPx, kTriPy, gsMemPx);

    const GSGlDiagnosticsSnapshot diag = backend.GetDiagnosticsSnapshot();
    PrintDiagnostics("case1_pbo", diag);

    const bool okAccepted = (diag.gpuAcceptedPrims == 1u && diag.cpuFallbackPrims == 0u && diag.batchesSubmitted >= 1u);
    const bool okPbo = (frame.width == kFrameWidth && frame.height == kFrameHeight &&
                        diag.pboReadbackCount >= 1u && CheckTriangleColor(presentPx));
    const bool okReadback = CheckTriangleColor(readVramPx) && (readVramPx == gsMemPx);

    std::printf("[selfcheck_hw] CASE1(PureGPU-PBO): accepted=%d pbo=%d readback_match=%d -> %s\n",
                okAccepted ? 1 : 0,
                okPbo ? 1 : 0,
                okReadback ? 1 : 0,
                (okAccepted && okPbo && okReadback) ? "PASS" : "FAIL");
    std::fflush(stdout);
    return okAccepted && okPbo && okReadback;
}

// 用例 2：混合回退路径（宿主 WriteVram 标脏 + GPU 三角 -> 触发 Present 路径 B PullGpuPagesToHost）
bool RunMixedPullCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram)
{
    std::fill(vram.begin(), vram.end(), 0u);
    backend.Reset();
    backend.ResetDiagnostics();

    // 写入一个不在三角内的宿主像素，使显示矩形同时包含 hostDirty 与 gpuDirty，强制进入 PullGpuPagesToHost 分支
    backend.WriteVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kHostPx, kHostPy, kHostExpectedRgba);

    const GSPrimitiveBatch batch = MakeSolidTriangleBatch();
    const GSPresentationRequest req = MakePresentationRequest();

    backend.Submit(batch);
    backend.Flush();
    const PresentationFrame frame = backend.Present(req);

    // 1) 三角重心点三处核对
    const uint32_t presentTri = ReadFramePixelRgba(frame, kTriPx, kTriPy);
    const uint32_t readVramTri = backend.ReadVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    const uint32_t gsMemTri = GSMem::ReadCT32(vram.data(), kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case2_present_tri", kTriPx, kTriPy, presentTri);
    PrintPixel("case2_readvram_tri", kTriPx, kTriPy, readVramTri);
    PrintPixel("case2_gsmem_tri", kTriPx, kTriPy, gsMemTri);

    // 2) 宿主写入点三处核对（确保 GPU 回写未覆盖无关像素）
    const uint32_t presentHost = ReadFramePixelRgba(frame, kHostPx, kHostPy);
    const uint32_t readVramHost = backend.ReadVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kHostPx, kHostPy);
    const uint32_t gsMemHost = GSMem::ReadCT32(vram.data(), kFrameFbp, kFrameFbw, kHostPx, kHostPy);
    PrintPixel("case2_present_host", kHostPx, kHostPy, presentHost);
    PrintPixel("case2_readvram_host", kHostPx, kHostPy, readVramHost);
    PrintPixel("case2_gsmem_host", kHostPx, kHostPy, gsMemHost);

    const GSGlDiagnosticsSnapshot diag = backend.GetDiagnosticsSnapshot();
    PrintDiagnostics("case2_mixed_pull", diag);

    const bool okAccepted = (diag.gpuAcceptedPrims == 1u && diag.cpuFallbackPrims == 0u && diag.batchesSubmitted >= 1u);
    const bool okTri = CheckTriangleColor(presentTri) && CheckTriangleColor(readVramTri) && (readVramTri == gsMemTri);
    const bool okHost = (presentHost == kHostExpectedRgba) &&
                        (readVramHost == kHostExpectedRgba) &&
                        (gsMemHost == kHostExpectedRgba);

    std::printf("[selfcheck_hw] CASE2(Mixed-Pull): accepted=%d tri=%d host_preserved=%d -> %s\n",
                okAccepted ? 1 : 0,
                okTri ? 1 : 0,
                okHost ? 1 : 0,
                (okAccepted && okTri && okHost) ? "PASS" : "FAIL");
    std::fflush(stdout);
    return okAccepted && okTri && okHost;
}
} // namespace

int main()
{
    std::vector<uint8_t> vram(kVramBytes, 0u);

    // 显式构造保守配置并开启诊断，不依赖外部环境变量
    GSGlConfig cfg{};
    cfg.requestedPath = GSGlPathMode::Fbo33;
    cfg.enablePboReadback = true;
    cfg.pboNonBlocking = false;
    cfg.enablePersistentRing = false;
    cfg.enableDepthTest = false;
    cfg.enableDiagnostics = true;
    cfg.diagnosticsIntervalFrames = 0u; // 由自检主动打印快照
    cfg.failTest = GSGlFailTest::None;

    GSGlHwBackend backend(cfg);
    backend.Initialize(vram.data(), static_cast<uint32_t>(vram.size()));

    if (!backend.IsHardwareActive() || backend.IsDeviceLost())
    {
        std::printf("[selfcheck_hw] STATUS: FALLBACK (GL hardware inactive or device lost) - delegate CPU\n");
        std::fflush(stdout);
        return 0;
    }

    std::printf("[selfcheck_hw] STATUS: GSGlHwBackend ready glVer=%u pathMode=%u\n",
                backend.GetActiveGlVersionPacked(),
                static_cast<unsigned>(backend.GetActivePathMode()));
    std::fflush(stdout);

    const bool pass1 = RunPureGpuPboCase(backend, vram);
    const bool pass2 = RunMixedPullCase(backend, vram);
    const bool allPass = pass1 && pass2 && !backend.IsDeviceLost();

    std::printf("[selfcheck_hw] STATUS: %s\n", allPass ? "PASS" : "FAIL");
    std::fflush(stdout);
    return allPass ? 0 : 3;
}
```

---

## 3. `glhw` 闭环回写链路审查与最小修正

逐条审查 `GSGlHwBackend` 在“GPU 渲染 → 回写 host VRAM → `ReadVram`/`SnapshotVram` 可读”上的 5 个环节：

### 3.1 `ReadVram` / `WriteVram` 脏页计算与拉回（**存在实 bug，必须修正**）
- **问题定位**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 的 `GSGlHwBackend::ReadVram` 与 `GSGlHwBackend::WriteVram`。
  - `EvaluateGlBatch`、`ComputeFallbackTargetPages`、`Present`、`ClearFramebuffer` 传入 `ComputeGsPagesForRect` 的第一参数全部是 **`fbp * 32u`**（64-word block 单位，1 page = 32 blocks）。
  - 但 `ReadVram` 与 `WriteVram` 直接传了原始 `base`（`GSRasterBackend::ReadVram/WriteVram` 与 `GSMem::ReadCT32/WriteCT32` 的 `base` 均为页号 `fbp`），**漏乘 `32u`**。`fbp == 0` 时碰巧掩盖；一旦双缓冲或离屏 RT 使用 `fbp != 0`，`pixelPage` 会错算 32 倍，导致 `pending_->touchedPages.Intersects(pixelPage)` 与 `vram_->HasGpuDirtyOverlap(pixelPage)` 全部漏检，`ReadVram` 读不到 GPU 渲染结果，`WriteVram` 也会标错脏页。
  - 同时，若 `ReadVram` 中 `guard.IsBound()` 失败，未调用 `OnDeviceLostLocked` 保持粘性失活语义一致。
- **配置/开关**：无需新增 env 开关，属纯口径修正（保持现有默认行为）。
- **最小补丁**（替换 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `GSGlHwBackend::ReadVram` 与 `GSGlHwBackend::WriteVram` 完整函数体）：
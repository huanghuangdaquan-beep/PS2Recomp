// Standalone glhw (GSGlHwBackend) closed-loop self-check (not part of the runtime build).
// round3 续（agx round4 reply_01）：直构 GSGlHwBackend 端到端验证 GPU 渲染 -> 回写 host VRAM 链路。
//
// 用例 1（纯 GPU / 双 PBO 路径）：仅提交 GPU 三角 -> Flush -> Present(双 PBO 收割)，
//   校验 PresentationFrame 重心像素 + ReadVram 按需拉回 + GSMem::ReadCT32 三处一致。
// 用例 2（混合 Pull 路径）：先 WriteVram 写宿主脏像素，再提交同一 GPU 三角，
//   触发 Present 路径 B PullGpuPagesToHost，同时核对三角重心与宿主像素三处一致。
//
// 上下文不可用 / 设备丢失时打印 FALLBACK 并以 0 退出（不计 PASS）。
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
// round6 R6-1/R6-7：非零 fbp 用例（页单位）；Read/WriteVram base 契约为块单位，先 <<5 换算。
constexpr uint32_t kFrameFbpNonzero = 64u;
constexpr uint32_t kFbpNonzeroBlocks = kFrameFbpNonzero << 5u;
// PS2 FRAME.FBW 单位为 64 像素：scissor (0,0)-(255,255) 宽 256px，至少需 fbw=4（4*64=256px）
constexpr uint32_t kFrameFbw = 4u;
constexpr uint32_t kFrameWidth = kFrameFbw * 64u;
constexpr uint32_t kFrameHeight = 256u;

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

// 纯色未混合 CT32 (255, 60, 60, 255)，允许 float<->UNORM8 往返 ±2 容差
bool CheckTriangleColor(uint32_t rgba) noexcept
{
    const uint32_t r = rgba & 0xFFu;
    const uint32_t g = (rgba >> 8u) & 0xFFu;
    const uint32_t b = (rgba >> 16u) & 0xFFu;
    const uint32_t a = (rgba >> 24u) & 0xFFu;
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

GSPrimitiveBatch MakeSolidTriangleBatch(uint32_t fbp, uint32_t ofx, uint32_t ofy) noexcept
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
    gs.frame.fbp = fbp;
    gs.frame.fbw = kFrameFbw;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kFrameWidth - 1u;
    gs.scissor.y1 = kFrameHeight - 1u;
    gs.xyoffset.ofx = ofx;
    gs.xyoffset.ofy = ofy;
    gs.fba = 0u;

    // ZMSK 极性口径：zmask=true 表示禁止写 Z；test 置 ZTE(bit16)=1、ZTST(bits17..18)=1(Always)
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    gs.test = (1ull << 16u) | (1ull << 17u);

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    return batch;
}

GSPresentationRequest MakePresentationRequest(uint32_t fbp) noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull; // 启用电路 1 (en1)
    // dw=(bits32..43)+1=256, dh=(bits44..54)+1=256
    req.display1 = (static_cast<uint64_t>(kFrameWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kFrameHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(fbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFrameFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(GS_PSM_CT32) & 0x1Full) << 15u);

    GSFrameReg src{};
    src.fbp = fbp;
    src.fbw = kFrameFbw;
    src.psm = GS_PSM_CT32;
    src.fbmsk = 0u;

    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = fbp;
    req.contextFrames[0] = src;
    return req;
}

void PrintDiagnostics(const char *tag, const GSGlDiagnosticsSnapshot &d)
{
    std::printf("[selfcheck3:%s] diag: gpuAccepted=%llu cpuFallback=%llu batches=%llu verts=%llu "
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
    for (size_t i = 0u; i < d.rejectCounts.size(); ++i)
    {
        if (d.rejectCounts[i] != 0u)
        {
            std::printf("[selfcheck3:%s] reject[%s]=%llu\n",
                        tag, RejectReasonName(static_cast<GSGlRejectReason>(i)),
                        static_cast<unsigned long long>(d.rejectCounts[i]));
        }
    }
    std::fflush(stdout);
}

void PrintPixel(const char *label, uint32_t x, uint32_t y, uint32_t rgba)
{
    std::printf("[selfcheck3] %s@(%u,%u) RGBA=(%u,%u,%u,%u) raw=0x%08X\n",
                label, x, y, rgba & 0xFFu, (rgba >> 8u) & 0xFFu,
                (rgba >> 16u) & 0xFFu, (rgba >> 24u) & 0xFFu, rgba);
    std::fflush(stdout);
}

// 用例 1：纯 GPU 显示区（Present 路径 C 双 PBO 收割 + ReadVram 按页拉回）
bool RunPureGpuPboCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram)
{
    std::fill(vram.begin(), vram.end(), 0u);
    backend.Reset();
    backend.ResetDiagnostics();

    const GSPrimitiveBatch batch = MakeSolidTriangleBatch(kFrameFbp, 0u, 0u);
    const GSPresentationRequest req = MakePresentationRequest(kFrameFbp);

    backend.Submit(batch);
    backend.Flush();
    const PresentationFrame frame = backend.Present(req);

    const uint32_t presentPx = ReadFramePixelRgba(frame, kTriPx, kTriPy);
    PrintPixel("case1_present_pbo", kTriPx, kTriPy, presentPx);

    const uint32_t readVramPx = backend.ReadVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case1_readvram", kTriPx, kTriPy, readVramPx);

    const uint32_t gsMemPx = GSMem::ReadCT32(vram.data(), kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case1_gsmem_ct32", kTriPx, kTriPy, gsMemPx);

    const GSGlDiagnosticsSnapshot diag = backend.GetDiagnosticsSnapshot();
    PrintDiagnostics("case1_pbo", diag);

    const bool okAccepted = (diag.gpuAcceptedPrims == 1u && diag.cpuFallbackPrims == 0u && diag.batchesSubmitted >= 1u);
    const bool okPbo = (frame.width == kFrameWidth && frame.height == kFrameHeight &&
                        diag.pboReadbackCount >= 1u && CheckTriangleColor(presentPx));
    const bool okReadback = CheckTriangleColor(readVramPx) && (readVramPx == gsMemPx);

    std::printf("[selfcheck3] CASE1(PureGPU-PBO): accepted=%d pbo=%d readback_match=%d -> %s\n",
                okAccepted ? 1 : 0, okPbo ? 1 : 0, okReadback ? 1 : 0,
                (okAccepted && okPbo && okReadback) ? "PASS" : "FAIL");
    std::fflush(stdout);
    return okAccepted && okPbo && okReadback;
}

// 用例 2：混合回退路径（宿主 WriteVram 标脏 + GPU 三角 -> Present 路径 B PullGpuPagesToHost）
bool RunMixedPullCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram)
{
    std::fill(vram.begin(), vram.end(), 0u);
    backend.Reset();
    backend.ResetDiagnostics();

    // 写入一个不在三角内的宿主像素，使显示矩形同时包含 hostDirty 与 gpuDirty，进入 PullGpuPagesToHost 分支
    backend.WriteVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kHostPx, kHostPy, kHostExpectedRgba);

    const GSPrimitiveBatch batch = MakeSolidTriangleBatch(kFrameFbp, 0u, 0u);
    const GSPresentationRequest req = MakePresentationRequest(kFrameFbp);

    backend.Submit(batch);
    backend.Flush();
    const PresentationFrame frame = backend.Present(req);

    const uint32_t presentTri = ReadFramePixelRgba(frame, kTriPx, kTriPy);
    const uint32_t readVramTri = backend.ReadVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    const uint32_t gsMemTri = GSMem::ReadCT32(vram.data(), kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case2_present_tri", kTriPx, kTriPy, presentTri);
    PrintPixel("case2_readvram_tri", kTriPx, kTriPy, readVramTri);
    PrintPixel("case2_gsmem_tri", kTriPx, kTriPy, gsMemTri);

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

    std::printf("[selfcheck3] CASE2(Mixed-Pull): accepted=%d tri=%d host_preserved=%d -> %s\n",
                okAccepted ? 1 : 0, okTri ? 1 : 0, okHost ? 1 : 0,
                (okAccepted && okTri && okHost) ? "PASS" : "FAIL");
    std::fflush(stdout);
    return okAccepted && okTri && okHost;
}

// 用例 3：非零 base（fbp=64 页单位 -> 块单位 fbp<<5）的 Read/WriteVram 闭环（round6 R6-1）。
// 不经过 GPU RT：直接宿主侧写两个像素，ReadVram 与 GSMem::ReadCT32 交叉核对，验证 base 口径不再 ×32 过换算。
// 非零 fbp 的 GPU RT 回写、CT32 纹理采样、ABE 混合的端到端用例列入下一轮（见 round3_fix_report.md）。
bool RunOffsetFbpCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram)
{
    std::fill(vram.begin(), vram.end(), 0u);
    backend.Reset();
    backend.ResetDiagnostics();

    // 宿主像素（base≠0，块单位），一像素取主机色，一像素取三角色
    backend.WriteVram(GS_PSM_CT32, kFbpNonzeroBlocks, kFrameFbw, kHostPx, kHostPy, kHostExpectedRgba);
    backend.WriteVram(GS_PSM_CT32, kFbpNonzeroBlocks, kFrameFbw, kTriPx, kTriPy, 0xFF3C3CFFu);

    const uint32_t readVramHost = backend.ReadVram(GS_PSM_CT32, kFbpNonzeroBlocks, kFrameFbw, kHostPx, kHostPy);
    const uint32_t gsMemHost = GSMem::ReadCT32(vram.data(), kFbpNonzeroBlocks, kFrameFbw, kHostPx, kHostPy);
    const uint32_t readVramTri = backend.ReadVram(GS_PSM_CT32, kFbpNonzeroBlocks, kFrameFbw, kTriPx, kTriPy);
    const uint32_t gsMemTri = GSMem::ReadCT32(vram.data(), kFbpNonzeroBlocks, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case3_readvram_host", kHostPx, kHostPy, readVramHost);
    PrintPixel("case3_gsmem_host", kHostPx, kHostPy, gsMemHost);
    PrintPixel("case3_readvram_tri", kTriPx, kTriPy, readVramTri);
    PrintPixel("case3_gsmem_tri", kTriPx, kTriPy, gsMemTri);

    const GSGlDiagnosticsSnapshot diag = backend.GetDiagnosticsSnapshot();
    PrintDiagnostics("case3_nonzero_base", diag);

    const bool okHost = (readVramHost == kHostExpectedRgba) && (gsMemHost == kHostExpectedRgba);
    const bool okTri = CheckTriangleColor(readVramTri) && (readVramTri == gsMemTri);

    std::printf("[selfcheck3] CASE3(NonZero-Base): host_preserved=%d tri_match=%d -> %s\n",
                okHost ? 1 : 0, okTri ? 1 : 0,
                (okHost && okTri) ? "PASS" : "FAIL");
    std::fflush(stdout);
    return okHost && okTri;
}
// round4 拓扑展开：基于纯色三角配置，覆盖图元类型/顶点数/顶点。
GSPrimitiveBatch MakeTopoBatch(GSPrimType type, uint32_t count, const GSVertex *verts) noexcept
{
    GSPrimitiveBatch batch = MakeSolidTriangleBatch(0u, 0u, 0u);
    batch.state.prim.type = type;
    batch.vertexCount = count;
    for (uint32_t i = 0u; i < count; ++i)
    {
        batch.vertices[i] = verts[i];
    }
    return batch;
}

// 拓扑用例通用：提交展开后的图元 -> Flush -> Present，校验重心像素三处一致。
bool RunTopoCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram,
                 const char *tag, const GSPrimitiveBatch &batch)
{
    std::fill(vram.begin(), vram.end(), 0u);
    backend.Reset();
    backend.ResetDiagnostics();

    const GSPresentationRequest req = MakePresentationRequest(kFrameFbp);
    backend.Submit(batch);
    backend.Flush();
    const PresentationFrame frame = backend.Present(req);

    const uint32_t presentPx = ReadFramePixelRgba(frame, kTriPx, kTriPy);
    const uint32_t readVramPx = backend.ReadVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    const uint32_t gsMemPx = GSMem::ReadCT32(vram.data(), kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel(tag, kTriPx, kTriPy, presentPx);
    PrintPixel("readvram", kTriPx, kTriPy, readVramPx);
    PrintPixel("gsmem", kTriPx, kTriPy, gsMemPx);

    const GSGlDiagnosticsSnapshot diag = backend.GetDiagnosticsSnapshot();
    PrintDiagnostics(tag, diag);

    const bool okAccepted = (diag.gpuAcceptedPrims >= 1u && diag.cpuFallbackPrims == 0u);
    const bool okPx = CheckTriangleColor(presentPx) && CheckTriangleColor(readVramPx) && (readVramPx == gsMemPx);
    std::printf("[selfcheck3] %s: accepted=%d pixel_match=%d -> %s\n", tag,
                okAccepted ? 1 : 0, okPx ? 1 : 0, (okAccepted && okPx) ? "PASS" : "FAIL");
    std::fflush(stdout);
    return okAccepted && okPx;
}

// 用例 4：TRISTRIP 4 顶点 -> 2 三角形（round4 拓扑展开）。
bool RunStripCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram)
{
    GSVertex verts[4] = {
        GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0},
        GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0},
        GSVertex{100.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0},
        GSVertex{140.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0}};
    return RunTopoCase(backend, vram, "CASE4(Strip-4v)",
                       MakeTopoBatch(GS_PRIM_TRISTRIP, 4u, verts));
}

// 用例 5：SPRITE 2 顶点 -> 2 三角形 quad（round4 拓扑展开）。
bool RunSpriteCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram)
{
    GSVertex verts[2] = {
        GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0},
        GSVertex{140.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0}};
    return RunTopoCase(backend, vram, "CASE5(Sprite-2v)",
                       MakeTopoBatch(GS_PRIM_SPRITE, 2u, verts));
}
} // namespace

int main()
{
    std::vector<uint8_t> vram(kVramBytes, 0u);

    GSGlConfig cfg{};
    cfg.requestedPath = GSGlPathMode::Fbo33;
    cfg.enablePboReadback = true;
    cfg.pboNonBlocking = false;
    cfg.enablePersistentRing = false;
    cfg.enableDepthTest = false;
    cfg.enableDiagnostics = true;
    cfg.diagnosticsIntervalFrames = 0u;
    cfg.failTest = GSGlFailTest::None;

    GSGlHwBackend backend(cfg);
    backend.Initialize(vram.data(), static_cast<uint32_t>(vram.size()));

    if (!backend.IsHardwareActive() || backend.IsDeviceLost())
    {
        std::printf("[selfcheck3] STATUS: FALLBACK (GL hardware inactive or device lost) - delegate CPU\n");
        std::fflush(stdout);
        return 0;
    }

    std::printf("[selfcheck3] STATUS: GSGlHwBackend ready glVer=%u pathMode=%u\n",
                backend.GetActiveGlVersionPacked(), static_cast<unsigned>(backend.GetActivePathMode()));
    std::fflush(stdout);

    const bool pass1 = RunPureGpuPboCase(backend, vram);
    const bool pass2 = RunMixedPullCase(backend, vram);
    const bool pass3 = RunOffsetFbpCase(backend, vram);
    const bool pass4 = RunStripCase(backend, vram);
    const bool pass5 = RunSpriteCase(backend, vram);
    const bool allPass = pass1 && pass2 && pass3 && pass4 && pass5 && !backend.IsDeviceLost();

    std::printf("[selfcheck3] STATUS: %s\n", allPass ? "PASS" : "FAIL");
    std::fflush(stdout);
    return allPass ? 0 : 3;
}

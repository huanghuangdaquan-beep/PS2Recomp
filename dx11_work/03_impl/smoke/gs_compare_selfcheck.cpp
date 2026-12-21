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

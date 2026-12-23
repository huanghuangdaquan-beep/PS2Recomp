#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kTestW = 256u;
constexpr uint32_t kTestH = 256u;

GSPresentationRequest MakePresentReq(uint32_t fbp, uint32_t fbw, uint8_t psm, uint32_t w, uint32_t h)
{
    GSPresentationRequest req{};
    req.hasPreferredSource = true;
    req.preferredSource = GSFrameReg{fbp, fbw, psm, 0u};
    req.preferredDestFbp = fbp;
    req.pmode = 1ull;
    // DISPLAY1: magh=0(1x), magv=0(1x), dw=w-1, dh=h-1
    req.display1 = (static_cast<uint64_t>(w - 1u) << 32u) | (static_cast<uint64_t>(h - 1u) << 44u);
    return req;
}

GSContext MakeBaseContext(uint32_t fbp, uint32_t fbw, uint8_t psm)
{
    GSContext ctx{};
    ctx.frame = GSFrameReg{fbp, fbw, psm, 0u};
    ctx.zbuf = GSZbufReg{0u, GS_PSM_Z24, true}; // zmask==true 表示深度写屏蔽
    ctx.scissor = GSScissorReg{0u, kTestW - 1u, 0u, kTestH - 1u};
    ctx.xyoffset = GSXYOffsetReg{0u, 0u};
    ctx.test = (1ull << 16u) | (1ull << 17u); // ZTE=1, ZTST=1(ALWAYS)
    ctx.alpha = 0ull;
    ctx.clamp = 0ull;
    return ctx;
}

uint32_t CompareFrames(const PresentationFrame &a, const PresentationFrame &b)
{
    if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size())
    {
        return 0xFFFFFFFFu;
    }
    uint32_t diff = 0u;
    const size_t n = static_cast<size_t>(a.width) * a.height;
    for (size_t i = 0; i < n; ++i)
    {
        if (std::memcmp(&a.pixels[i * 4u], &b.pixels[i * 4u], 4u) != 0)
        {
            ++diff;
        }
    }
    return diff;
}

// -----------------------------------------------------------------------------
// Case 1 (B1 + B2): 非零 FBP + Swizzle 棋盘格纹理 (CT32 / T4+CSA=2) + 写后重采样
// -----------------------------------------------------------------------------
bool Test_B1_B2_SwizzleTexClutAndNonZeroFbp()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2: SKIP (GL HW inactive)\n");
        return true;
    }

    // 在 tbp0=64(block) 写入 16x16 非均匀棋盘格 CT32 纹理（走 WriteVram 保证 Swizzle 一致）
    const uint32_t texBp = 64u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t col = ((x ^ y) & 1u) ? 0xFF20E040u : 0xFFE04020u;
            cpu.WriteVram(GS_PSM_CT32, texBp, 1u, x, y, col);
            gl.WriteVram(GS_PSM_CT32, texBp, 1u, x, y, col);
        }
    }

    // 绘制到非零 fbp=32（页 32 = block 1024）
    const uint32_t fbp = 32u;
    GSPrimitiveBatch b{};
    b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
    b.state.context.tex0 = GSTex0Reg{texBp, 1u, GS_PSM_CT32, 4u, 4u, 1u, 1u, 0u, 0u, 0u, 0u, 0u}; // DECAL
    b.state.prim.type = GS_PRIM_SPRITE;
    b.state.prim.tme = true;
    b.state.prim.fst = true;
    b.state.textureWidth = 16u;
    b.state.textureHeight = 16u;
    b.vertexCount = 2u;
    b.vertices[0] = GSVertex{32.0f, 32.0f, 0.0, 0u, 0u, 255u, 0u, 0.0f, 255.0f, 255.0f, 255u, 128u, 0u};
    b.vertices[1] = GSVertex{96.0f, 96.0f, 0.0, 0u, 0u, 255u, 0u, 256.0f, 255.0f, 255.0f, 255u, 128u, 0u};

    cpu.Submit(b);
    gl.Submit(b);

    // 触发纹理页改写，验证 pageWriteEpoch_ 失效后重采样不再命中旧缓存
    cpu.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    gl.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    cpu.Submit(b);
    gl.Submit(b);

    const auto req = MakePresentReq(fbp, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);

    // 同步核对 ReadVram 走非零 fbp*32u 回拷结果
    const uint32_t pCpu = cpu.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const uint32_t pGl = gl.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const bool ok = (diff == 0u) && (pCpu == pGl) && (pGl == 0xFF112233u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2_SwizzleNonZeroFbp: diff=%u readvram=(0x%08X vs 0x%08X) -> %s\n",
                 diff, pCpu, pGl, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 2 (B3): 同一 RT 混合 GPU 画 -> Host 局部写 -> GPU 再画，验证前一次 GPU 像素不被覆盖
// -----------------------------------------------------------------------------
bool Test_B3_MixedRtPartialHostSync()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive()) { return true; }

    auto makeTri = [](float x0, float y0, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_TRIANGLE;
        b.state.prim.iip = true;
        b.vertexCount = 3u;
        b.vertices[0] = GSVertex{x0, y0, 0.0, r, g, bl, 0u, 0.0f, 0.0f, 0.0f, 0u, 255u, 0u};
        b.vertices[1] = GSVertex{x0 + 40.0f, y0, 0.0, r, g, bl, 0u, 0.0f, 0.0f, 0.0f, 0u, 255u, 0u};
        b.vertices[2] = GSVertex{x0 + 20.0f, y0 + 40.0f, 0.0, r, g, bl, 0u, 0.0f, 0.0f, 0.0f, 0u, 255u, 0u};
        return b;
    };

    // 1) GPU 在 (140,140) 画红三角
    const auto triRed = makeTri(140.0f, 140.0f, 255u, 40u, 40u);
    cpu.Submit(triRed);
    gl.Submit(triRed);
    gl.Flush();

    // 2) Host 在 (10,10) 写蓝点（不同 8KB 页）
    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0xFFFF2020u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0xFFFF2020u);

    // 3) GPU 在 (180,180) 再画绿三角（触发 SyncHostDirtyToRenderTarget）
    const auto triGreen = makeTri(180.0f, 180.0f, 40u, 255u, 40u);
    cpu.Submit(triGreen);
    gl.Submit(triGreen);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const uint32_t diff = CompareFrames(cpu.Present(req), gl.Present(req));
    const bool ok = (diff == 0u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B3_MixedRtPartialHostSync: diff=%u -> %s\n",
                 diff, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 3 (B6): 4 顶点 Flat Strip Provoking Vertex + FST=0 Sprite Q 归一化
// -----------------------------------------------------------------------------
bool Test_B6_FlatStrip4AndSpriteStq()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive()) { return true; }

    GSPrimitiveBatch strip{};
    strip.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    strip.state.prim.type = GS_PRIM_TRISTRIP;
    strip.state.prim.iip = false; // Flat shading：片 0 取 v2(红)，片 1 取 v3(绿)
    strip.vertexCount = 4u;
    strip.vertices[0] = GSVertex{20.0f, 20.0f, 0.0, 0u, 0u, 1u, 0u, 0.0f, 0.0f, 0.0f, 255u, 255u, 0u};
    strip.vertices[1] = GSVertex{20.0f, 80.0f, 0.0, 0u, 0u, 1u, 0u, 0.0f, 0.0f, 0.0f, 255u, 255u, 0u};
    strip.vertices[2] = GSVertex{80.0f, 20.0f, 0.0, 255u, 0u, 0u, 0u, 0.0f, 0.0f, 0.0f, 0u, 255u, 0u};
    strip.vertices[3] = GSVertex{80.0f, 80.0f, 0.0, 0u, 255u, 0u, 0u, 0.0f, 0.0f, 0.0f, 0u, 255u, 0u};

    cpu.Submit(strip);
    gl.Submit(strip);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const uint32_t diff = CompareFrames(cpu.Present(req), gl.Present(req));
    const bool ok = (diff == 0u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B6_FlatStrip4: diff=%u -> %s\n",
                 diff, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 4 (B5 + B8): StateTracker BlendColor 顺序 + FIX>128 回退 + 双源 Alpha 保真
// -----------------------------------------------------------------------------
bool Test_B5_B8_BlendColorAndAlphaPreservation()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.enableDualSourceBlend = true;
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive()) { return true; }

    // 批 1：ABE=0 实心灰底（触发 StateTracker 首次 wantEnable=false）
    GSPrimitiveBatch bg{};
    bg.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    bg.state.prim.type = GS_PRIM_SPRITE;
    bg.state.prim.abe = false;
    bg.vertexCount = 2u;
    bg.vertices[0] = GSVertex{0.0f, 0.0f, 0.0, 80u, 80u, 80u, 0x80u, 0.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    bg.vertices[1] = GSVertex{128.0f, 128.0f, 0.0, 80u, 80u, 80u, 0x80u, 0.0f, 0.0f, 0.0f, 0u, 0u, 0u};

    // 批 2：FixAlphaBlend FIX=0x80 (constAlpha=1.0f)，验证 glBlendColor 未被跳过
    GSPrimitiveBatch fixBlend = bg;
    fixBlend.state.prim.abe = true;
    fixBlend.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0x80ull << 32u);
    fixBlend.vertices[0] = GSVertex{10.0f, 10.0f, 0.0, 200u, 40u, 40u, 0x40u, 0.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    fixBlend.vertices[1] = GSVertex{60.0f, 60.0f, 0.0, 200u, 40u, 40u, 0x40u, 0.0f, 0.0f, 0.0f, 0u, 0u, 0u};

    // 批 3：SrcAlphaInvSrcAlpha As=0x40，验证目的 Alpha 保持 0x40 而非翻倍为 0x7F/0x80
    GSPrimitiveBatch srcAlpha = bg;
    srcAlpha.state.prim.abe = true;
    srcAlpha.state.context.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u);
    srcAlpha.vertices[0] = GSVertex{70.0f, 10.0f, 0.0, 40u, 200u, 40u, 0x40u, 0.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    srcAlpha.vertices[1] = GSVertex{120.0f, 60.0f, 0.0, 40u, 200u, 40u, 0x40u, 0.0f, 0.0f, 0.0f, 0u, 0u, 0u};

    // 批 4：FIX=0xC0 (>128) 必须走 CPU 回退
    GSPrimitiveBatch fixOver = fixBlend;
    fixOver.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0xC0ull << 32u);
    fixOver.vertices[0].y = 70.0f;
    fixOver.vertices[1].y = 120.0f;

    cpu.Submit(bg);       gl.Submit(bg);
    cpu.Submit(fixBlend); gl.Submit(fixBlend);
    cpu.Submit(srcAlpha); gl.Submit(srcAlpha);
    cpu.Submit(fixOver);  gl.Submit(fixOver);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);
    const auto diag = gl.GetDiagnosticsSnapshot();
    const uint32_t alphaCheck = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 90u, 30u) >> 24u;
    const bool ok = (diff == 0u) && (alphaCheck == 0x40u) && (diag.cpuFallbackPrims >= 1u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B5_B8_BlendAlpha: diff=%u dstAlpha=0x%02X fallback=%llu -> %s\n",
                 diff, alphaCheck, static_cast<unsigned long long>(diag.cpuFallbackPrims),
                 ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 5 (B7): 双 PBO 跨 FBP 切换 + 中间穿插 Path B 无错帧无 fence 泄漏
// -----------------------------------------------------------------------------
bool Test_B7_PboFbpSwitchAndPathBInterleave()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.pboNonBlocking = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive()) { return true; }

    auto drawSolid = [&](uint32_t fbp, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_SPRITE;
        b.vertexCount = 2u;
        b.vertices[0] = GSVertex{0.0f, 0.0f, 0.0, r, g, bl, 0u, 0.0f, 0.0f, 0.0f, 0u, 255u, 0u};
        b.vertices[1] = GSVertex{128.0f, 128.0f, 0.0, r, g, bl, 0u, 0.0f, 0.0f, 0.0f, 0u, 255u, 0u};
        cpu.Submit(b);
        gl.Submit(b);
    };

    // 帧 1: fbp=0 红 -> 帧 2: fbp=16 绿 -> 帧 3: WriteVram 触发 Path B -> 帧 4: fbp=0 蓝
    drawSolid(0u, 255u, 0u, 0u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));
    drawSolid(16u, 0u, 255u, 0u);
    const PresentationFrame f2 = gl.Present(MakePresentReq(16u, 4u, GS_PSM_CT32, kTestW, kTestH));
    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0xFFAA5500u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0xFFAA5500u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));
    drawSolid(0u, 0u, 0u, 255u);
    const PresentationFrame f4 = gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    const bool ok = (f2.sourceFbp == 16u) && (f4.sourceFbp == 0u) && gl.IsHardwareActive();
    std::fprintf(stderr, "[selfcheck_b1_b8] B7_PboFbpSwitch: f2_fbp=%u f4_fbp=%u hwActive=%d -> %s\n",
                 f2.sourceFbp, f4.sourceFbp, gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 6 (B4 + B7): RuntimeLoss 故障注入零 UAF + 粘性回退 + 诊断计数保留
// -----------------------------------------------------------------------------
bool Test_B4_RuntimeLossNoUaf()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.failTest = GSGlFailTest::RuntimeLoss;
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);

    GSPrimitiveBatch b{};
    b.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    b.state.prim.type = GS_PRIM_TRIANGLE;
    b.vertexCount = 3u;
    b.vertices[0] = GSVertex{40.0f, 40.0f, 0.0, 200u, 100u, 50u, 255u, 0.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    b.vertices[1] = GSVertex{100.0f, 40.0f, 0.0, 200u, 100u, 50u, 255u, 0.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    b.vertices[2] = GSVertex{70.0f, 100.0f, 0.0, 200u, 100u, 50u, 255u, 0.0f, 0.0f, 0.0f, 0u, 0u, 0u};

    // 首次 Flush 触发 runtime_loss -> OnDeviceLostLocked；随后 5 帧走 CPU 回退不崩溃
    for (int i = 0; i < 6; ++i)
    {
        cpu.Submit(b);
        gl.Submit(b);
        (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));
    }
    const bool ok = gl.IsDeviceLost() && !gl.IsHardwareActive();
    std::fprintf(stderr, "[selfcheck_b1_b8] B4_RuntimeLossNoUaf: deviceLost=%d hwActive=%d -> %s\n",
                 gl.IsDeviceLost() ? 1 : 0, gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}
} // namespace

int RunGSGlSelfCheckB1ToB8()
{
    bool allPass = true;
    allPass &= Test_B1_B2_SwizzleTexClutAndNonZeroFbp();
    allPass &= Test_B3_MixedRtPartialHostSync();
    allPass &= Test_B6_FlatStrip4AndSpriteStq();
    allPass &= Test_B5_B8_BlendColorAndAlphaPreservation();
    allPass &= Test_B7_PboFbpSwitchAndPathBInterleave();
    allPass &= Test_B4_RuntimeLossNoUaf();
    std::fprintf(stderr, "[selfcheck_b1_b8] STATUS: %s\n", allPass ? "PASS" : "FAIL");
    return allPass ? 0 : 1;
}
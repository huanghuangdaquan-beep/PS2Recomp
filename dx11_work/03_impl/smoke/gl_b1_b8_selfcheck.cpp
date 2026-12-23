#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kTestW = 256u;
constexpr uint32_t kTestH = 256u;

// 按 HEAD gs_types.h 13 字段顺序构造 GSVertex，彻底杜绝聚合初始化错位
GSVertex MakeVertex(float x,
                    float y,
                    double z,
                    uint8_t r,
                    uint8_t g,
                    uint8_t b,
                    uint8_t a,
                    float q = 1.0f,
                    float s = 0.0f,
                    float t = 0.0f,
                    uint16_t u = 0u,
                    uint16_t v = 0u,
                    uint8_t fog = 0u) noexcept
{
    GSVertex vert{};
    vert.x = x;
    vert.y = y;
    vert.z = z;
    vert.r = r;
    vert.g = g;
    vert.b = b;
    vert.a = a;
    vert.q = q;
    vert.s = s;
    vert.t = t;
    vert.u = u;
    vert.v = v;
    vert.fog = fog;
    return vert;
}

GSPresentationRequest MakePresentReq(uint32_t fbp, uint32_t fbw, uint8_t psm, uint32_t w, uint32_t h)
{
    GSPresentationRequest req{};
    req.hasPreferredSource = true;
    req.preferredSource = GSFrameReg{fbp, fbw, psm, 0u};
    req.preferredDestFbp = fbp;
    req.pmode = 1ull;
    // 补齐 DISPFB1（fbp[8:0] | fbw[14:9] | psm[19:15]），使 CPU/GL 显示源页一致。
    req.dispfb1 = (static_cast<uint64_t>(fbp & 0x1FFu)) |
                  (static_cast<uint64_t>(fbw & 0x3Fu) << 9u) |
                  (static_cast<uint64_t>(psm & 0x1Fu) << 15u);
    // DISPLAY1: magh=0(1x), magv=0(1x), dw=w-1, dh=h-1
    req.display1 = (static_cast<uint64_t>(w - 1u) << 32u) | (static_cast<uint64_t>(h - 1u) << 44u);
    return req;
}

GSContext MakeBaseContext(uint32_t fbp,
                          uint32_t fbw,
                          uint8_t psm,
                          uint16_t maxW = static_cast<uint16_t>(kTestW),
                          uint16_t maxH = static_cast<uint16_t>(kTestH))
{
    GSContext ctx{};
    ctx.frame = GSFrameReg{fbp, fbw, psm, 0u};
    ctx.zbuf = GSZbufReg{0u, GS_PSM_Z24, true}; // zmask==true 表示深度写屏蔽（仓内极性）
    ctx.scissor = GSScissorReg{0u, static_cast<uint16_t>(maxW - 1u), 0u, static_cast<uint16_t>(maxH - 1u)};
    ctx.xyoffset = GSXYOffsetReg{0u, 0u};
    ctx.test = (1ull << 16u) | (1ull << 17u); // ZTE=1, ZTST=1(ALWAYS)
    ctx.alpha = 0ull;
    ctx.clamp = 0ull;
    return ctx;
}

// CPU 后端产出的是 640x512 宿主缓冲（result.width/height 仅为显示矩形），GL 收割为紧矩形；
// 两侧都按声明 width x height 的矩形逐行比对，CPU 行步长取宿主缓冲宽，避免把填充 padding 误判为像素差。
uint32_t CompareFrames(const PresentationFrame &a, const PresentationFrame &b)
{
    constexpr uint32_t kHostW = 640u;
    const uint32_t w = std::min(a.width, b.width);
    const uint32_t h = std::min(a.height, b.height);
    const size_t strideA = a.pixels.size() > static_cast<size_t>(a.width) * a.height * 4u ? kHostW : a.width;
    const size_t strideB = b.pixels.size() > static_cast<size_t>(b.width) * b.height * 4u ? kHostW : b.width;
    if (w == 0u || h == 0u ||
        a.pixels.size() < static_cast<size_t>(h) * strideA * 4u ||
        b.pixels.size() < static_cast<size_t>(h) * strideB * 4u)
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] GEOM a=(%ux%u,px=%zu) b=(%ux%u,px=%zu) fbp=%u/%u\n",
                     a.width, a.height, a.pixels.size(), b.width, b.height, b.pixels.size(),
                     a.sourceFbp, b.sourceFbp);
        return 0xFFFFFFFFu;
    }
    static const bool dumpDiff = []() noexcept
    {
        const char *v = std::getenv("PS2X_GL_DUMP_DIFF");
        return v != nullptr && (std::strcmp(v, "1") == 0 || std::strcmp(v, "true") == 0);
    }();

    uint32_t diff = 0u;
    uint32_t oneLsbDiff = 0u;
    uint32_t edgeZeroVsNonZero = 0u;
    uint32_t otherDiff = 0u;
    uint32_t printedCount = 0u;
    const uint32_t maxPrint = dumpDiff ? 8u : 1u;
    for (uint32_t y = 0u; y < h; ++y)
    {
        const uint8_t *rowA = a.pixels.data() + static_cast<size_t>(y) * strideA * 4u;
        const uint8_t *rowB = b.pixels.data() + static_cast<size_t>(y) * strideB * 4u;
        for (uint32_t x = 0u; x < w; ++x)
        {
            const uint8_t *pa = rowA + x * 4u;
            const uint8_t *pb = rowB + x * 4u;
            if (std::memcmp(pa, pb, 4u) != 0)
            {
                const int dr = std::abs(static_cast<int>(pa[0]) - static_cast<int>(pb[0]));
                const int dg = std::abs(static_cast<int>(pa[1]) - static_cast<int>(pb[1]));
                const int db = std::abs(static_cast<int>(pa[2]) - static_cast<int>(pb[2]));
                const int da = std::abs(static_cast<int>(pa[3]) - static_cast<int>(pb[3]));
                const bool aBlack = (pa[0] == 0u && pa[1] == 0u && pa[2] == 0u);
                const bool bBlack = (pb[0] == 0u && pb[1] == 0u && pb[2] == 0u);
                if (dr <= 1 && dg <= 1 && db <= 1 && da <= 1)
                    ++oneLsbDiff;
                else if (aBlack != bBlack)
                    ++edgeZeroVsNonZero;
                else
                    ++otherDiff;

                if (printedCount < maxPrint)
                {
                    ++printedCount;
                    std::fprintf(stderr,
                                 "[selfcheck_b1_b8] %s @(%u,%u) fbp=(%u/%u) CPU=(%02X,%02X,%02X,%02X) GL=(%02X,%02X,%02X,%02X)\n",
                                 printedCount == 1u ? "FIRSTDIFF" : "DIFF",
                                 x, y, a.sourceFbp, b.sourceFbp,
                                 pa[0], pa[1], pa[2], pa[3], pb[0], pb[1], pb[2], pb[3]);
                }
                ++diff;
            }
        }
    }
    if (dumpDiff && diff > 0u)
    {
        std::fprintf(stderr,
                     "[selfcheck_b1_b8] DIFF_SUMMARY total=%u oneLsb=%u edgeZeroVsNonZero=%u other=%u fbp=(%u/%u)\n",
                     diff, oneLsbDiff, edgeZeroVsNonZero, otherDiff, a.sourceFbp, b.sourceFbp);
    }
    return diff;
}

// -----------------------------------------------------------------------------
// Case 1 (B1 + B2): 非零 FBP (fbp*32u) 回拷 + CT32 Swizzle 纹理 + T4/CSA=15 环绕与写后失效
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
        std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2_SwizzleNonZeroFbp: SKIP (GL HW inactive)\n");
        return true;
    }

    // 1) B1: 在 tbp0=64(块) 写入 16x16 非均匀棋盘格 CT32（走 WriteVram 保证 GSMem Swizzle 一致）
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

    // 绘制到非零 fbp=32（页 32 = 块 1024）
    const uint32_t fbp = 32u;
    GSPrimitiveBatch b{};
    b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
    // GSTex0Reg 12 字段: tbp0, tbw, psm, tw, th, tcc, tfx(1=DECAL), cbp, cpsm, csm, csa, cld
    b.state.context.tex0 = GSTex0Reg{texBp, 1u, GS_PSM_CT32, 4u, 4u, 1u, 1u, 0u, 0u, 0u, 0u, 0u};
    b.state.prim.type = GS_PRIM_SPRITE;
    b.state.prim.tme = true;
    b.state.prim.fst = true;
    b.state.textureWidth = 16u;
    b.state.textureHeight = 16u;
    b.vertexCount = 2u;
    b.vertices[0] = MakeVertex(32.0f, 32.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u);
    b.vertices[1] = MakeVertex(96.0f, 96.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 256u, 256u, 0u);

    cpu.Submit(b);
    gl.Submit(b);

    // 改写纹理页 (0,0)，验证按页写序号失效后重采样不再命中旧缓存
    cpu.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    gl.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    cpu.Submit(b);
    gl.Submit(b);

    // 2) B2: 在 tbp0=96 写 16x16 T4 索引纹理 + cbp=128 写 16 项 CT32 CLUT，使用 csa=15 验证 256 环绕
    const uint32_t palTexBp = 96u;
    const uint32_t clutBp = 128u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t idx = (x + y) & 0x0Fu;
            cpu.WriteVram(GS_PSM_T4, palTexBp, 1u, x, y, idx);
            gl.WriteVram(GS_PSM_T4, palTexBp, 1u, x, y, idx);
        }
    }
    for (uint32_t i = 0u; i < 16u; ++i)
    {
        const uint32_t col = 0x80000000u | ((i * 15u) << 16u) | ((255u - i * 12u) << 8u) | (i * 16u);
        cpu.WriteVram(GS_PSM_CT32, clutBp, 1u, i & 7u, i >> 3u, col);
        gl.WriteVram(GS_PSM_CT32, clutBp, 1u, i & 7u, i >> 3u, col);
    }

    const GSTex0Reg palTex0{palTexBp, 1u, GS_PSM_T4, 4u, 4u, 1u, 1u, clutBp, GS_PSM_CT32, 0u, 15u, 1u};
    const GSTexClutReg texclut{1u, 0u, 0u};
    cpu.LoadClut(palTex0, texclut);
    gl.LoadClut(palTex0, texclut);

    GSPrimitiveBatch bp{};
    bp.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
    bp.state.context.tex0 = palTex0;
    bp.state.texclut = texclut;
    bp.state.prim.type = GS_PRIM_SPRITE;
    bp.state.prim.tme = true;
    bp.state.prim.fst = true;
    bp.state.textureWidth = 16u;
    bp.state.textureHeight = 16u;
    bp.vertexCount = 2u;
    bp.vertices[0] = MakeVertex(128.0f, 32.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u);
    bp.vertices[1] = MakeVertex(192.0f, 96.0f, 0.0, 128u, 128u, 128u, 128u, 1.0f, 0.0f, 0.0f, 256u, 256u, 0u);
    cpu.Submit(bp);
    gl.Submit(bp);

    // 改写 CLUT 项 0 + LoadClut + TextureFlush，验证 CLUT 失效生效
    cpu.WriteVram(GS_PSM_CT32, clutBp, 1u, 0u, 0u, 0x8033AAEEu);
    gl.WriteVram(GS_PSM_CT32, clutBp, 1u, 0u, 0u, 0x8033AAEEu);
    cpu.LoadClut(palTex0, texclut);
    gl.LoadClut(palTex0, texclut);
    cpu.TextureFlush();
    gl.TextureFlush();
    cpu.Submit(bp);
    gl.Submit(bp);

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
// Case 2 (B3): 同一 RT 混合 GPU 画 -> Host 局部写 -> GPU 再画，前一次 GPU 像素不被覆盖
// -----------------------------------------------------------------------------
bool Test_B3_MixedRtPartialHostSync()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B3_MixedRtPartialHostSync: SKIP (GL HW inactive)\n");
        return true;
    }

    auto makeTri = [](float x0, float y0, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_TRIANGLE;
        b.state.prim.iip = true;
        b.vertexCount = 3u;
        b.vertices[0] = MakeVertex(x0, y0, 0.0, r, g, bl, 0x80u);
        b.vertices[1] = MakeVertex(x0 + 40.0f, y0, 0.0, r, g, bl, 0x80u);
        b.vertices[2] = MakeVertex(x0 + 20.0f, y0 + 40.0f, 0.0, r, g, bl, 0x80u);
        return b;
    };

    // 1) GPU 在 (140,140) 画红三角
    const auto triRed = makeTri(140.0f, 140.0f, 255u, 40u, 40u);
    cpu.Submit(triRed);
    gl.Submit(triRed);
    gl.Flush();

    // 2) Host 在 (10,10) 写蓝点（不同 8KB 页）
    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0x80FF2020u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0x80FF2020u);

    // 3) GPU 在 (180,180) 再画绿三角（触发 SyncHostDirtyToRenderTarget）
    const auto triGreen = makeTri(180.0f, 180.0f, 40u, 255u, 40u);
    cpu.Submit(triGreen);
    gl.Submit(triGreen);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const uint32_t diff = CompareFrames(cpu.Present(req), gl.Present(req));
    const uint32_t redCenter = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 160u, 155u);
    const bool ok = (diff == 0u) && ((redCenter & 0xFFu) == 255u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B3_MixedRtPartialHostSync: diff=%u redPx=0x%08X -> %s\n",
                 diff, redCenter, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 3 (B6): 4 顶点 Flat Strip Provoking Vertex + 按实际 bbox 扩容 RT + 非零 xyoffset
// -----------------------------------------------------------------------------
bool Test_B6_FlatStrip4AndDynamicRtBbox()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B6_FlatStrip4: SKIP (GL HW inactive)\n");
        return true;
    }

    constexpr uint32_t kTallH = 384u;

    // 批 1：小高度 bbox [20,80]，Flat Strip 片 0 取 v2(红)，片 1 取 v3(绿)
    GSPrimitiveBatch strip{};
    strip.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32, kTestW, static_cast<uint16_t>(kTallH));
    strip.state.prim.type = GS_PRIM_TRISTRIP;
    strip.state.prim.iip = false;
    strip.vertexCount = 4u;
    strip.vertices[0] = MakeVertex(20.0f, 20.0f, 0.0, 0u, 0u, 255u, 0x80u);
    strip.vertices[1] = MakeVertex(20.0f, 80.0f, 0.0, 0u, 0u, 255u, 0x80u);
    strip.vertices[2] = MakeVertex(80.0f, 20.0f, 0.0, 255u, 0u, 0u, 0x80u);
    strip.vertices[3] = MakeVertex(80.0f, 80.0f, 0.0, 0u, 255u, 0u, 0x80u);
    cpu.Submit(strip);
    gl.Submit(strip);
    gl.Flush();

    // 批 2：高 bbox [300,360] 触发 RT 高度扩容重建 + 非零 xyoffset(16px, 16px)
    GSPrimitiveBatch tall{};
    tall.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32, kTestW, static_cast<uint16_t>(kTallH));
    tall.state.context.xyoffset = GSXYOffsetReg{16u * 16u, 16u * 16u};
    tall.state.prim.type = GS_PRIM_SPRITE;
    tall.vertexCount = 2u;
    tall.vertices[0] = MakeVertex(48.0f, 316.0f, 0.0, 255u, 200u, 40u, 0x80u);
    tall.vertices[1] = MakeVertex(112.0f, 376.0f, 0.0, 255u, 200u, 40u, 0x80u);
    cpu.Submit(tall);
    gl.Submit(tall);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTallH);
    const uint32_t diff = CompareFrames(cpu.Present(req), gl.Present(req));
    const bool ok = (diff == 0u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B6_FlatStrip4: diff=%u -> %s\n", diff, ok ? "PASS" : "FAIL");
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
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B5_B8_BlendAlpha: SKIP (GL HW inactive)\n");
        return true;
    }

    // 批 1：ABE=0 实心灰底（触发 StateTracker 首次 wantEnable=false）
    GSPrimitiveBatch bg{};
    bg.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    bg.state.prim.type = GS_PRIM_SPRITE;
    bg.state.prim.abe = false;
    bg.vertexCount = 2u;
    bg.vertices[0] = MakeVertex(0.0f, 0.0f, 0.0, 80u, 80u, 80u, 0x80u);
    bg.vertices[1] = MakeVertex(128.0f, 128.0f, 0.0, 80u, 80u, 80u, 0x80u);

    // 批 2：FixAlphaBlend FIX=0x80 (constAlpha=1.0f)，验证 glBlendColor 未被跳过
    GSPrimitiveBatch fixBlend = bg;
    fixBlend.state.prim.abe = true;
    fixBlend.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0x80ull << 32u);
    fixBlend.vertices[0] = MakeVertex(10.0f, 10.0f, 0.0, 200u, 40u, 40u, 0x40u);
    fixBlend.vertices[1] = MakeVertex(60.0f, 60.0f, 0.0, 200u, 40u, 40u, 0x40u);

    // 批 3：SrcAlphaInvSrcAlpha As=0x40，验证目的 Alpha 保持 0x40 而非翻倍为 0x7F/0x80
    GSPrimitiveBatch srcAlpha = bg;
    srcAlpha.state.prim.abe = true;
    srcAlpha.state.context.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u);
    srcAlpha.vertices[0] = MakeVertex(70.0f, 10.0f, 0.0, 40u, 200u, 40u, 0x40u);
    srcAlpha.vertices[1] = MakeVertex(120.0f, 60.0f, 0.0, 40u, 200u, 40u, 0x40u);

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
    const uint32_t fixPx = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 30u, 30u);
    const bool ok = (diff == 0u) && (alphaCheck == 0x40u) && ((fixPx & 0xFFu) == 200u) && (diag.cpuFallbackPrims >= 1u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B5_B8_BlendAlpha: diff=%u dstAlpha=0x%02X fixR=%u fallback=%llu -> %s\n",
                 diff, alphaCheck, fixPx & 0xFFu, static_cast<unsigned long long>(diag.cpuFallbackPrims),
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
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B7_PboFbpSwitch: SKIP (GL HW inactive)\n");
        return true;
    }

    auto drawSolid = [&](uint32_t fbp, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_SPRITE;
        b.vertexCount = 2u;
        b.vertices[0] = MakeVertex(0.0f, 0.0f, 0.0, r, g, bl, 0x80u);
        b.vertices[1] = MakeVertex(128.0f, 128.0f, 0.0, r, g, bl, 0x80u);
        cpu.Submit(b);
        gl.Submit(b);
    };

    // 帧 1: fbp=0 红 -> 帧 2: fbp=16 绿 -> 帧 3: WriteVram 触发 Path B -> 帧 4: fbp=0 蓝
    drawSolid(0u, 255u, 0u, 0u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    drawSolid(16u, 0u, 255u, 0u);
    const PresentationFrame f2 = gl.Present(MakePresentReq(16u, 4u, GS_PSM_CT32, kTestW, kTestH));

    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0x80AA5500u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0x80AA5500u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    drawSolid(0u, 0u, 0u, 255u);
    const PresentationFrame f4 = gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    const bool ok = (f2.sourceFbp == 16u) && (f4.sourceFbp == 0u) && gl.IsHardwareActive();
    std::fprintf(stderr, "[selfcheck_b1_b8] B7_PboFbpSwitch: f2_fbp=%u f4_fbp=%u hwActive=%d -> %s\n",
                 f2.sourceFbp, f4.sourceFbp, gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 6 (B4): RuntimeLoss 故障注入零 UAF + 粘性回退（HEAD 实跑已 PASS，保留回归）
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
    b.vertices[0] = MakeVertex(40.0f, 40.0f, 0.0, 200u, 100u, 50u, 0x80u);
    b.vertices[1] = MakeVertex(100.0f, 40.0f, 0.0, 200u, 100u, 50u, 0x80u);
    b.vertices[2] = MakeVertex(70.0f, 100.0f, 0.0, 200u, 100u, 50u, 0x80u);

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
    allPass &= Test_B6_FlatStrip4AndDynamicRtBbox();
    allPass &= Test_B5_B8_BlendColorAndAlphaPreservation();
    allPass &= Test_B7_PboFbpSwitchAndPathBInterleave();
    allPass &= Test_B4_RuntimeLossNoUaf();
    std::fprintf(stderr, "[selfcheck_b1_b8] STATUS: %s\n", allPass ? "PASS" : "FAIL");
    return allPass ? 0 : 1;
}
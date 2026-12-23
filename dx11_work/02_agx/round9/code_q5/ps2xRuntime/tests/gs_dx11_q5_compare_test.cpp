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
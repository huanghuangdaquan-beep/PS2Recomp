// File: dx11_work/03_impl/smoke/dx11_batcher_v2_selfcheck.cpp
// 无窗口离屏真机对照自检：验证 GSDx11BatcherV2 状态键、合批/拆批边界、溢出回退，
// 以及三条绘制路径（基线直绘 / V2 合批 / 保守回退）在 256x256 CT32 下的像素一致性（diff == 0 / 65536）。

#include "gs_dx11_batcher.h"
#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/gs_backend.h"
#include "runtime/gs/gs_types.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kFbWidth = 256u;
constexpr uint32_t kFbHeight = 256u;
constexpr uint32_t kTotalPixels = kFbWidth * kFbHeight; // 65536

// 参数化最小上下文构造：禁止硬编码游戏资产、特定 VRAM 魔数地址或特定纹理尺寸特化
GSPrimitiveBatch MakeBaseBatch(uint8_t primType,
                               uint32_t fbpPages,
                               bool textured,
                               bool abe,
                               uint32_t tbpBlocks,
                               uint32_t cbpBlocks,
                               uint8_t tpsm) noexcept
{
    GSPrimitiveBatch b{};
    auto &st = b.state;
    auto &gs = st.context;

    gs.frame.fbp = fbpPages;
    gs.frame.fbw = kFbWidth / 64u; // 4 => 256px
    gs.frame.psm = 0u;             // PSMCT32
    gs.frame.fbmsk = 0u;

    gs.zbuf.zbp = 128u;
    gs.zbuf.psm = 0u;              // PSMZ32
    gs.zbuf.zmask = 1u;            // 遵循 DX11 eval 极性：zmask=1 表示屏蔽 Z 写

    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = static_cast<uint16_t>(kFbWidth - 1u);
    gs.scissor.y1 = static_cast<uint16_t>(kFbHeight - 1u);

    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;

    // TEST: zte=0, ztst=1 (ALWAYS), ate=0, date=0
    gs.test = (1ull << 17u);
    // ALPHA: (Cs - Cd) * As + Cd => a=0, b=1, c=0, d=1, fix=0x80
    gs.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u) | (0x80ull << 32u);

    st.prim.type = primType;
    st.prim.iip = 1u;
    st.prim.tme = textured ? 1u : 0u;
    st.prim.fge = 0u;
    st.prim.abe = abe ? 1u : 0u;
    st.prim.aa1 = 0u;
    st.prim.fst = 1u;
    st.prim.ctxt = 0u;
    st.colclamp = 1u;

    if (textured)
    {
        gs.tex0.tbp0 = tbpBlocks;
        gs.tex0.tbw = 1u; // 64px
        gs.tex0.psm = tpsm;
        gs.tex0.tw = 6u;  // 64
        gs.tex0.th = 6u;  // 64
        gs.tex0.tcc = 1u; // RGBA
        gs.tex0.tfx = 0u; // MODULATE
        gs.tex0.cbp = cbpBlocks;
        gs.tex0.cpsm = 0u; // PSMCT32 CLUT
        gs.tex0.csm = 0u;  // CSM1
        gs.tex0.csa = 0u;
        gs.tex0.cld = 1u;
        st.textureWidth = 64u;
        st.textureHeight = 64u;
        st.texa.ta0 = 0x80u;
        st.texa.ta1 = 0x80u;
        st.texa.aem = 0u;
    }
    return b;
}

GSVertex MakeVert(float x, float y, double z,
                  uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                  int32_t u, int32_t v) noexcept
{
    GSVertex vtx{};
    vtx.x = x;
    vtx.y = y;
    vtx.z = z;
    vtx.r = r;
    vtx.g = g;
    vtx.b = b;
    vtx.a = a;
    vtx.u = static_cast<float>(u);
    vtx.v = static_cast<float>(v);
    vtx.s = static_cast<float>(u) / 64.0f;
    vtx.t = static_cast<float>(v) / 64.0f;
    vtx.q = 1.0f;
    vtx.fog = 0u;
    return vtx;
}

GSDx11Bbox ComputeBox(const GSPrimitiveBatch &b) noexcept
{
    GSDx11Bbox box{};
    if (b.vertexCount == 0u) return box;
    float minX = b.vertices[0].x, maxX = b.vertices[0].x;
    float minY = b.vertices[0].y, maxY = b.vertices[0].y;
    for (uint32_t i = 1u; i < b.vertexCount; ++i)
    {
        minX = std::min(minX, b.vertices[i].x);
        maxX = std::max(maxX, b.vertices[i].x);
        minY = std::min(minY, b.vertices[i].y);
        maxY = std::max(maxY, b.vertices[i].y);
    }
    box.minX = static_cast<int32_t>(minX);
    box.minY = static_cast<int32_t>(minY);
    box.maxX = static_cast<int32_t>(maxX);
    box.maxY = static_cast<int32_t>(maxY);
    box.valid = true;
    return box;
}

// 合成测试帧序列：覆盖 Solid 三角形 / 2 顶点 Sprite / CT32 纹理 / T8+跨 CLUT / 重叠 ABE
std::vector<GSPrimitiveBatch> BuildSyntheticFrameSequence()
{
    std::vector<GSPrimitiveBatch> seq;
    seq.reserve(32u);

    for (uint32_t i = 0u; i < 4u; ++i)
    {
        GSPrimitiveBatch b = MakeBaseBatch(GS_PRIM_TRIANGLE, 0u, false, false, 0u, 0u, 0u);
        const float ox = 8.0f + static_cast<float>(i) * 40.0f;
        b.vertexCount = 3u;
        b.vertices[0] = MakeVert(ox, 8.0f, 100.0, static_cast<uint8_t>(40u + i * 40u), 180u, 90u, 0x80u, 0, 0);
        b.vertices[1] = MakeVert(ox + 30.0f, 8.0f, 100.0, 200u, static_cast<uint8_t>(60u + i * 30u), 120u, 0x80u, 0, 0);
        b.vertices[2] = MakeVert(ox + 15.0f, 38.0f, 100.0, 90u, 110u, 220u, 0x80u, 0, 0);
        seq.push_back(b);
    }

    for (uint32_t i = 0u; i < 4u; ++i)
    {
        GSPrimitiveBatch b = MakeBaseBatch(GS_PRIM_SPRITE, 0u, false, false, 0u, 0u, 0u);
        const float ox = 8.0f + static_cast<float>(i) * 52.0f;
        b.vertexCount = 2u;
        b.vertices[0] = MakeVert(ox, 52.0f, 120.0, 0u, 0u, 0u, 0x80u, 0, 0);
        b.vertices[1] = MakeVert(ox + 42.0f, 88.0f, 120.0, static_cast<uint8_t>(50u + i * 45u), 160u, 210u, 0x80u, 0, 0);
        seq.push_back(b);
    }

    for (uint32_t i = 0u; i < 2u; ++i)
    {
        GSPrimitiveBatch b = MakeBaseBatch(GS_PRIM_SPRITE, 0u, true, false, 2048u, 0u, 0u);
        const float ox = 8.0f + static_cast<float>(i) * 72.0f;
        b.vertexCount = 2u;
        b.vertices[0] = MakeVert(ox, 100.0f, 140.0, 0x80u, 0x80u, 0x80u, 0x80u, 0, 0);
        b.vertices[1] = MakeVert(ox + 64.0f, 164.0f, 140.0, 0x80u, 0x80u, 0x80u, 0x80u, 64, 64);
        seq.push_back(b);
    }

    // 两组不同 CBP 的 T8+CLUT Sprite，验证跨 CLUT 绝不合批
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        GSPrimitiveBatch b = MakeBaseBatch(GS_PRIM_SPRITE, 0u, true, false, 3072u, 4096u + i * 32u, 0x13u /* PSMT8 */);
        const float ox = 152.0f + static_cast<float>(i) * 48.0f;
        b.vertexCount = 2u;
        b.vertices[0] = MakeVert(ox, 100.0f, 150.0, 0x80u, 0x80u, 0x80u, 0x80u, 0, 0);
        b.vertices[1] = MakeVert(ox + 44.0f, 144.0f, 150.0, 0x80u, 0x80u, 0x80u, 0x80u, 64, 64);
        seq.push_back(b);
    }

    // 重叠 ABE 半透明三角形，验证 UAV 重叠拆批与混合一致性
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        GSPrimitiveBatch b = MakeBaseBatch(GS_PRIM_TRIANGLE, 0u, false, true, 0u, 0u, 0u);
        const float shift = static_cast<float>(i) * 16.0f;
        b.vertexCount = 3u;
        b.vertices[0] = MakeVert(20.0f + shift, 176.0f, 160.0, 220u, 40u, 40u, 0x40u, 0, 0);
        b.vertices[1] = MakeVert(96.0f + shift, 176.0f, 160.0, 40u, 220u, 40u, 0x40u, 0, 0);
        b.vertices[2] = MakeVert(58.0f + shift, 240.0f, 160.0, 40u, 40u, 220u, 0x40u, 0, 0);
        seq.push_back(b);
    }
    return seq;
}

void SeedDeterministicTextureAndClut(GSBackend &backend)
{
    for (uint32_t y = 0u; y < 64u; ++y)
    {
        for (uint32_t x = 0u; x < 64u; ++x)
        {
            const uint32_t rgba = ((x * 4u) & 0xFFu) |
                                  (((y * 4u) & 0xFFu) << 8u) |
                                  ((((x ^ y) * 4u) & 0xFFu) << 16u) |
                                  (0x80u << 24u);
            backend.WriteVram(0u, 2048u, 1u, x, y, rgba);
            backend.WriteVram(0x13u, 3072u, 1u, x, y, (x + y * 3u) & 0xFFu);
        }
    }
    for (uint32_t i = 0u; i < 256u; ++i)
    {
        const uint32_t c0 = (i & 0xFFu) | (((255u - i) & 0xFFu) << 8u) | (0x40u << 16u) | (0x80u << 24u);
        const uint32_t c1 = (0x40u) | ((i & 0xFFu) << 8u) | (((255u - i) & 0xFFu) << 16u) | (0x80u << 24u);
        backend.WriteVram(0u, 4096u, 1u, i & 15u, i >> 4u, c0);
        backend.WriteVram(0u, 4128u, 1u, i & 15u, i >> 4u, c1);
    }
}

// 阶段 1：GSDx11BatcherV2 离屏真机单元自检（Case 1–8）
bool RunBatcherV2UnitChecks(GSDx11Device &device)
{
    GSDx11Config cfg{};
    cfg.useBatcherV2 = true;
    cfg.useBatcherV2MaxPrims = 8u;
    cfg.useBatcherV2SpriteIb = true;
    cfg.useBatcherV2UavInst = true;

    GSDx11BatcherV2 batcher;
    if (!batcher.Initialize(device, cfg))
    {
        std::fprintf(stderr, "[FAIL] GSDx11BatcherV2::Initialize failed\n");
        return false;
    }

    const GSDx11BlendMapping bm{};

    // Case 7：缺字段保守拆批（fbw=0 => keyComplete=0）
    {
        GSPrimitiveBatch bad = MakeBaseBatch(GS_PRIM_TRIANGLE, 0u, false, false, 0u, 0u, 0u);
        bad.state.context.frame.fbw = 0u;
        bad.vertexCount = 3u;
        const GSDx11BatchKey badKey = GSDx11BatcherV2::BuildBatchKey(bad, bm, 0u, 0u, 0ull);
        if (badKey.keyComplete != 0u)
        {
            std::fprintf(stderr, "[FAIL] Case 7: expected keyComplete==0\n");
            return false;
        }
        GSPrimitiveBatch good = MakeBaseBatch(GS_PRIM_TRIANGLE, 0u, false, false, 0u, 0u, 0u);
        good.vertexCount = 3u;
        const GSDx11BatchKey goodKey = GSDx11BatcherV2::BuildBatchKey(good, bm, 0u, 0u, 0ull);
        batcher.Append(good, goodKey, bm, ComputeBox(good));
        if (batcher.CanMerge(bad, badKey, ComputeBox(bad), true) || batcher.Stats().incompleteKeySplits == 0u)
        {
            std::fprintf(stderr, "[FAIL] Case 7: incomplete key must split\n");
            return false;
        }
        batcher.ClearPending();
    }

    // Case 4：跨 CLUT 槽号/Epoch 强制拆批
    {
        GSPrimitiveBatch t0 = MakeBaseBatch(GS_PRIM_SPRITE, 0u, true, false, 3072u, 4096u, 0x13u);
        t0.vertexCount = 2u;
        t0.vertices[0] = MakeVert(0.0f, 0.0f, 1.0, 128u, 128u, 128u, 128u, 0, 0);
        t0.vertices[1] = MakeVert(16.0f, 16.0f, 1.0, 128u, 128u, 128u, 128u, 16, 16);
        const GSDx11BatchKey kSlot0 = GSDx11BatcherV2::BuildBatchKey(t0, bm, 0u, 1u, 10ull);
        const GSDx11BatchKey kSlot1 = GSDx11BatcherV2::BuildBatchKey(t0, bm, 1u, 1u, 10ull);
        const GSDx11BatchKey kEpoch2 = GSDx11BatcherV2::BuildBatchKey(t0, bm, 0u, 2u, 10ull);

        batcher.Append(t0, kSlot0, bm, ComputeBox(t0));
        if (batcher.CanMerge(t0, kSlot1, ComputeBox(t0), true) ||
            batcher.CanMerge(t0, kEpoch2, ComputeBox(t0), true))
        {
            std::fprintf(stderr, "[FAIL] Case 4: cross-CLUT merge must be rejected\n");
            return false;
        }
        batcher.ClearPending();
    }

    // Case 5：UAV 重叠 bbox 拆批检查
    {
        GSPrimitiveBatch a = MakeBaseBatch(GS_PRIM_TRIANGLE, 0u, false, true, 0u, 0u, 0u);
        a.vertexCount = 3u;
        a.vertices[0] = MakeVert(10.0f, 10.0f, 1.0, 255u, 0u, 0u, 64u, 0, 0);
        a.vertices[1] = MakeVert(50.0f, 10.0f, 1.0, 255u, 0u, 0u, 64u, 0, 0);
        a.vertices[2] = MakeVert(30.0f, 50.0f, 1.0, 255u, 0u, 0u, 64u, 0, 0);
        GSPrimitiveBatch b = a;
        b.vertices[0].x += 10.0f; b.vertices[1].x += 10.0f; b.vertices[2].x += 10.0f;

        const GSDx11BatchKey k = GSDx11BatcherV2::BuildBatchKey(a, bm, 0u, 0u, 0ull);
        batcher.Append(a, k, bm, ComputeBox(a));
        if (batcher.CanMerge(b, k, ComputeBox(b), false) || !batcher.CanMerge(b, k, ComputeBox(b), true))
        {
            std::fprintf(stderr, "[FAIL] Case 5: UAV bbox overlap split mismatch\n");
            return false;
        }
        batcher.ClearPending();
    }

    // Case 2：静态 Sprite IB 提交校验
    {
        GSPrimitiveBatch s0 = MakeBaseBatch(GS_PRIM_SPRITE, 0u, false, false, 0u, 0u, 0u);
        s0.vertexCount = 2u;
        s0.vertices[0] = MakeVert(0.0f, 0.0f, 1.0, 100u, 100u, 100u, 128u, 0, 0);
        s0.vertices[1] = MakeVert(10.0f, 10.0f, 1.0, 100u, 100u, 100u, 128u, 0, 0);
        const GSDx11BatchKey k = GSDx11BatcherV2::BuildBatchKey(s0, bm, 0u, 0u, 0ull);

        batcher.Append(s0, k, bm, ComputeBox(s0));
        s0.vertices[0].x = 20.0f; s0.vertices[1].x = 30.0f;
        batcher.Append(s0, k, bm, ComputeBox(s0));

        GSDx11BatchV2Submission sub{};
        if (!batcher.BuildAndUpload(device, cfg, false, sub) ||
            !sub.indexedSprite || sub.primCount != 2u || sub.vertexCount != 8u || sub.ib == nullptr)
        {
            std::fprintf(stderr, "[FAIL] Case 2: Sprite IB submission mismatch\n");
            return false;
        }
        batcher.ClearPending();
    }

    // Case 6：UAV Instancing 提交校验（FL >= 10_0）
    if (batcher.SupportsInstancing())
    {
        GSPrimitiveBatch tri = MakeBaseBatch(GS_PRIM_TRIANGLE, 0u, false, false, 0u, 0u, 0u);
        tri.vertexCount = 3u;
        tri.vertices[0] = MakeVert(0.0f, 0.0f, 1.0, 200u, 100u, 50u, 128u, 0, 0);
        tri.vertices[1] = MakeVert(16.0f, 0.0f, 1.0, 200u, 100u, 50u, 128u, 0, 0);
        tri.vertices[2] = MakeVert(8.0f, 16.0f, 1.0, 200u, 100u, 50u, 128u, 0, 0);
        const GSDx11BatchKey k = GSDx11BatcherV2::BuildBatchKey(tri, bm, 0u, 0u, 0ull);

        batcher.Append(tri, k, bm, ComputeBox(tri));
        GSDx11BatchV2Submission sub{};
        if (!batcher.BuildAndUpload(device, cfg, false, sub) ||
            !sub.uavInstanced || sub.instSrv == nullptr || sub.ib == nullptr)
        {
            std::fprintf(stderr, "[FAIL] Case 6: UAV instancing submission mismatch\n");
            return false;
        }
        batcher.ClearPending();
    }

    // Case 8：maxPrims 上限切批 + 顶点数超 maxRingVerts_(16384) 触发 spillVb_ + PendingSources 回退校验
    {
        GSDx11Config spillCfg = cfg;
        spillCfg.useBatcherV2MaxPrims = 128u;
        spillCfg.useBatcherV2UavInst = false; // 关闭实例化，强制走 VB 上传触发 spillVb_
        GSDx11BatcherV2 spillBatcher;
        if (!spillBatcher.Initialize(device, spillCfg))
        {
            std::fprintf(stderr, "[FAIL] Case 8: spillBatcher init failed\n");
            return false;
        }

        // 每个 64 顶点 TriStrip 展开为 62*3=186 顶点；95 个即 17670 > 16384，必触发 spillUploads
        GSPrimitiveBatch strip = MakeBaseBatch(GS_PRIM_TRISTRIP, 0u, false, false, 0u, 0u, 0u);
        strip.vertexCount = 64u;
        for (uint32_t v = 0u; v < 64u; ++v)
        {
            strip.vertices[v] = MakeVert(static_cast<float>(v), (v & 1u) ? 10.0f : 0.0f, 1.0, 128u, 128u, 128u, 128u, 0, 0);
        }
        const GSDx11BatchKey k = GSDx11BatcherV2::BuildBatchKey(strip, bm, 0u, 0u, 0ull);
        const GSDx11Bbox box = ComputeBox(strip);

        for (uint32_t i = 0u; i < 95u; ++i)
        {
            if (!spillBatcher.CanMerge(strip, k, box, true))
            {
                std::fprintf(stderr, "[FAIL] Case 8: unexpected split before maxPrims at i=%u\n", i);
                return false;
            }
            spillBatcher.Append(strip, k, bm, box);
        }

        // 验证 PendingSources 完整保留全部 95 条源图元，保证任何时刻可无损回退重放
        if (spillBatcher.PendingSources().size() != 95u)
        {
            std::fprintf(stderr, "[FAIL] Case 8: PendingSources size=%zu (expected 95)\n",
                         spillBatcher.PendingSources().size());
            return false;
        }

        GSDx11BatchV2Submission sub{};
        if (!spillBatcher.BuildAndUpload(device, spillCfg, false, sub) ||
            spillBatcher.Stats().spillUploads != 1u || sub.vb == nullptr || sub.startVertex != 0u ||
            sub.vertexCount != 95u * 186u)
        {
            std::fprintf(stderr, "[FAIL] Case 8: spillVb upload mismatch (spillUploads=%llu verts=%u)\n",
                         static_cast<unsigned long long>(spillBatcher.Stats().spillUploads), sub.vertexCount);
            return false;
        }

        // 验证达到 maxPrims=128 上限后 CanMerge 必须返回 false
        for (uint32_t i = 95u; i < 128u; ++i)
        {
            spillBatcher.Append(strip, k, bm, box);
        }
        if (spillBatcher.CanMerge(strip, k, box, true))
        {
            std::fprintf(stderr, "[FAIL] Case 8: CanMerge must return false at maxPrims boundary\n");
            return false;
        }
        spillBatcher.ClearPending();
    }

    const auto &st = batcher.Stats();
    std::printf("[PASS] Unit checks: draws=%llu prims=%llu stateSplits=%llu uavSplits=%llu incompleteSplits=%llu spriteIb=%llu instDraws=%llu\n",
                static_cast<unsigned long long>(st.totalDraws),
                static_cast<unsigned long long>(st.totalPrims),
                static_cast<unsigned long long>(st.stateSplits),
                static_cast<unsigned long long>(st.uavOverlapSplits),
                static_cast<unsigned long long>(st.incompleteKeySplits),
                static_cast<unsigned long long>(st.spriteIbDraws),
                static_cast<unsigned long long>(st.instancedDraws));
    return true;
}

// 阶段 2：离屏运行单个后端路径并逐像素读回 256x256 CT32
bool RunBackendPathAndReadback(const GSDx11Config &cfg,
                               const std::vector<GSPrimitiveBatch> &seq,
                               std::vector<uint32_t> &outPixels)
{
    std::vector<uint8_t> vram(kVramBytes, 0u);
    auto backend = CreateGSDx11Backend(cfg); // 若仓库工厂仅读 env，可改用对应 SetConfig 注入
    if (!backend)
    {
        std::fprintf(stderr, "[FAIL] CreateGSDx11Backend returned null\n");
        return false;
    }

    backend->Initialize(vram.data(), static_cast<uint32_t>(vram.size()));
    SeedDeterministicTextureAndClut(*backend);

    GSContext clearCtx{};
    clearCtx.frame.fbp = 0u;
    clearCtx.frame.fbw = kFbWidth / 64u;
    clearCtx.frame.psm = 0u;
    clearCtx.scissor.x0 = 0u;
    clearCtx.scissor.y0 = 0u;
    clearCtx.scissor.x1 = static_cast<uint16_t>(kFbWidth - 1u);
    clearCtx.scissor.y1 = static_cast<uint16_t>(kFbHeight - 1u);
    backend->ClearFramebuffer(clearCtx, 0x80102030u);

    for (const auto &batch : seq)
    {
        backend->Submit(batch);
    }
    backend->Flush();

    outPixels.resize(kTotalPixels);
    for (uint32_t y = 0u; y < kFbHeight; ++y)
    {
        for (uint32_t x = 0u; x < kFbWidth; ++x)
        {
            outPixels[y * kFbWidth + x] = backend->ReadVram(0u, 0u, kFbWidth / 64u, x, y);
        }
    }
    return true;
}

uint32_t CountPixelDiffs(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b) noexcept
{
    uint32_t diffs = 0u;
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0u; i < n; ++i)
    {
        if (a[i] != b[i]) ++diffs;
    }
    return diffs;
}
} // namespace

int main(int argc, char **argv)
{
    bool allowWarp = false;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--allow-warp") == 0) allowWarp = true;
    }

    GSDx11Device device;
    if (!device.Initialize(allowWarp))
    {
        std::fprintf(stderr, "[FAIL] Offscreen D3D11 device init failed (allowWarp=%d)\n", allowWarp ? 1 : 0);
        return 1;
    }

    if (!RunBatcherV2UnitChecks(device)) return 2;

    const std::vector<GSPrimitiveBatch> seq = BuildSyntheticFrameSequence();

    // 路径 A：基线直绘（关闭 V2 与同状态合批，同步回读）
    GSDx11Config baseCfg{};
    baseCfg.enableCompare = true;
    baseCfg.asyncPull = false;
    baseCfg.sameStateBatching = false;
    baseCfg.useBatcherV2 = false;
    baseCfg.enableTextureSample = true;
    baseCfg.enableClutSample = true;

    // 路径 B：V2 合批（开启 Sprite IB + UAV Instancing）
    GSDx11Config v2Cfg = baseCfg;
    v2Cfg.sameStateBatching = true;
    v2Cfg.useBatcherV2 = true;
    v2Cfg.useBatcherV2MaxPrims = 256u;
    v2Cfg.useBatcherV2SpriteIb = true;
    v2Cfg.useBatcherV2UavInst = true;

    // 路径 C：保守回退（maxPrims=1 且关 SpriteIB/UAVInst，验证与基线逐像素等价）
    GSDx11Config fallbackCfg = v2Cfg;
    fallbackCfg.useBatcherV2MaxPrims = 1u;
    fallbackCfg.useBatcherV2SpriteIb = false;
    fallbackCfg.useBatcherV2UavInst = false;

    std::vector<uint32_t> pxBase, pxV2, pxFallback;
    if (!RunBackendPathAndReadback(baseCfg, seq, pxBase) ||
        !RunBackendPathAndReadback(v2Cfg, seq, pxV2) ||
        !RunBackendPathAndReadback(fallbackCfg, seq, pxFallback))
    {
        return 3;
    }

    const uint32_t diffV2 = CountPixelDiffs(pxBase, pxV2);
    const uint32_t diffFallback = CountPixelDiffs(pxBase, pxFallback);
    std::printf("[COMPARE] V2 vs Base: diff=%u/%u | Fallback vs Base: diff=%u/%u\n",
                diffV2, kTotalPixels, diffFallback, kTotalPixels);

    if (diffV2 != 0u || diffFallback != 0u)
    {
        std::fprintf(stderr, "[FAIL] Pixel mismatch detected (expected 0/%u)\n", kTotalPixels);
        return 4;
    }

    std::printf("[PASS] dx11_batcher_v2_selfcheck passed (diff=0/%u)\n", kTotalPixels);
    return 0;
}
生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完善DX11后端自检程序、帧呈现逻辑与编译配置
[Agent 状态] 完善dx11_batcher_v2_selfcheck.cpp自检逻辑
[Agent 状态] 抽取DX11帧上传与呈现辅助函数
[Agent 状态] 实现sccache冷构建性能采样脚本
[Agent 状态] 配置CMake优化开关与LTO切换逻辑
[思考] 重新梳理dx11_batcher_v2_selfcheck.cpp代码以防截断
模型输出:
## 核心结论与定位

1. **① 自检完整交付**：`dx11_batcher_v2_selfcheck.cpp` 补齐 Case 8（顶点数超过 `maxRingVerts_(16384)` 触发 `spillVb_` 溢出、`PendingSources()` 无损回退重放）与三路离屏真机渲染比对入口（基线直绘 / V2 合批 / 保守回退，256×256 CT32 严格校验 `diff == 0 / 65536`）。
2. **② D9 `UploadFrame` / Present Helper**：抽取 `gs_dx11_present_helper.{h,cpp}`，将显示页掩码计算、呈现模式互斥裁决（`ReuseLastFrame` / `DirectCpuVram` / `StagingMaskedPull` / `GpuPresentReadback`）、主机 VRAM→RGBA8 解码、持久化 `DYNAMIC` 纹理上传（`UploadFrameToTexture`）及 `STAGING` 纹理回拷解耦，消除 HD4400 DDR3-1333 UMA 上的重复拷贝；默认关闭新开关，异常无损回退 CPU Present。
3. **③ & ④ 根因联动定位**：现状 `ps2xRuntime/cmake/ReleaseMode.cmake` 将 `/GL`（第 40 行）与 `/LTCG`（第 56 行）无条件硬编码在 `if(MSVC)` 中，导致即使 `dev_build_ninja.ps1` 传 `-DPS2X_ENABLE_LTO=OFF` 仍携带 `/GL`+`/LTCG`，致使 `sccache` 将 MSVC 编译全部判为 Non-cacheable（且第 74 行 `${ipo_error}` 大小写有误）。须先在 `ReleaseMode.cmake` 落地 `PS2X_FAST_ITER`（默认 `OFF`，支持 `ENV{PS2X_FAST_ITER}`）统一门控 `/GL`、`/LTCG` 与 IPO，再联动 `dev_build_ninja.ps1` 与 T0–T3 采样脚本验收。

## ① 完整自检源文件（含 Case 1–8 与三路真机像素比对）

=== FILE: dx11_work/03_impl/smoke/dx11_batcher_v2_selfcheck.cpp ===
```cpp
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
```

- **收益**：无窗口即可在 HD4400 真机离线闭环验证 V2 合批、Sprite IB、UAV 实例化、`spillVb_` 溢出与回退路径的零像素偏差（`0/65536`）。
- **风险**：若当前后端工厂尚未重载 `CreateGSDx11Backend(const GSDx11Config&)`，需补 5 行工厂透传或通过 env 注入；旧驱动不支持 `R32_UINT`/`R8_UINT` 时 CLUT 会粘性降级，需保证对比三路处于同一能力分支。

## ② Q7 D9 `UploadFrame` / Present Helper 补充抽取

### 呈现路径分流与防重复拷贝口径

| 呈现模式（`GSDx11PresentMode`） | 触发条件 | 是否走 Staging/回拷 | 避免重复拷贝的关键点 |
| :--- | :--- | :--- | :--- |
| `ReuseLastFrame` | `enablePresentReuse=true` 且显示参数、`vramEpoch`、`gpuDrawEpoch` 均未变 | 否 | 0 次拷贝，直接复用缓存 `PresentationFrame` |
| `DirectCpuVram` | `dispMask & gpuDirtyMask == 0`（纯 CPU/2D 传图帧） | 否 | 跳过所有 D3D11 staging Copy/Map，直接从主机 `vram_` 解码 |
| `StagingMaskedPull` | `dispMask & gpuDirtyMask != 0` 且无 GPU 端线性呈现纹理 | 是（仅拉脏页） | 仅拉回交集页子集，避免 4MB 全量回拷 |
| `GpuPresentReadback` | 存在 GPU 端线性 RGBA8 呈现纹理 | 是（复用持久化 staging 纹理） | 与 `StagingMaskedPull` **严格互斥**，清空 VRAM pull mask 杜绝双拷 |

- **新增配置项**（落点：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`）：
  - `bool enablePresentReuse = false;`（env：`PS2X_DX11_PRESENT_REUSE=0`，默认关）
  - `bool enableDynamicUploadFrame = false;`（env：`PS2X_DX11_DYNAMIC_UPLOAD_FRAME=0`，默认关）
- **调用方与回退边界**：由 `GSDx11Backend::Present` 在 `mtx_` 锁内调用；遇到 `deviceLost_`、尺寸为 0、非标准 PSM 或 `Map`/`CreateTexture2D` 失败时返回 `false` 并回退到 `cpuFallback_.Present(request)`；仅 `DXGI_ERROR_DEVICE_REMOVED`/`RESET`/`HUNG` 才置 `outDeviceLost=true`。

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.h
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <d3d11_1.h>
#include <vector>
#include <wrl/client.h>

enum class GSDx11PresentMode : uint8_t
{
    ReuseLastFrame = 0u,
    DirectCpuVram = 1u,
    StagingMaskedPull = 2u,
    GpuPresentReadback = 3u
};

struct GSDx11PresentStateKey
{
    uint32_t fbp = 0u, fbw = 0u, psm = 0u;
    uint32_t width = 0u, height = 0u;
    uint64_t vramEpoch = 0ull, gpuDrawEpoch = 0ull;

    bool operator==(const GSDx11PresentStateKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm &&
               width == o.width && height == o.height &&
               vramEpoch == o.vramEpoch && gpuDrawEpoch == o.gpuDrawEpoch;
    }
};

class GSDx11PresentHelper
{
public:
    GSDx11PresentHelper() noexcept = default;
    ~GSDx11PresentHelper() { Shutdown(); }

    GSDx11PresentHelper(const GSDx11PresentHelper &) = delete;
    GSDx11PresentHelper &operator=(const GSDx11PresentHelper &) = delete;

    void Shutdown() noexcept;
    void InvalidateCache() noexcept;

    // 计算显示区覆盖的 512 页保守位图（8 x uint64_t = 512 bit）
    static void ComputeDisplayPageMask(uint32_t fbpPages, uint32_t fbwBlocks, uint32_t psm,
                                       uint32_t width, uint32_t height, uint64_t outMask[8]) noexcept;

    // 互斥裁决 Present 路径，杜绝 VRAM 回拷与纹理回拷同时触发
    GSDx11PresentMode ResolvePresentMode(const GSDx11PresentStateKey &key,
                                         const uint64_t dispMask[8],
                                         const uint64_t gpuDirtyMask[8],
                                         bool enablePresentReuse,
                                         bool hasGpuPresentTexture,
                                         uint64_t outPullMask[8]) const noexcept;

    // 主机 4MB VRAM 按 PSM 解码至持久化 RGBA8 缓存（fbp 内部 <<5 转块单位）
    bool DecodeVramDisplayToRgba8(const uint8_t *vram, uint32_t vramSize,
                                  uint32_t fbpPages, uint32_t fbwBlocks, uint32_t psm,
                                  uint32_t width, uint32_t height,
                                  const GSDx11PresentStateKey &key) noexcept;

    // UploadFrame：持久化 DYNAMIC 纹理 + MAP_WRITE_DISCARD，避免 UpdateSubresource 隐式双拷
    bool UploadFrameToTexture(GSDx11Device &device, const uint8_t *rgbaSrc, uint32_t srcPitchBytes,
                              uint32_t width, uint32_t height, bool &outDeviceLost) noexcept;

    // GPU 端线性呈现纹理经持久化 STAGING 纹理回拷到主机缓存
    bool ReadbackPresentTextureToCache(GSDx11Device &device, ID3D11Texture2D *gpuPresentTex,
                                       uint32_t width, uint32_t height,
                                       const GSDx11PresentStateKey &key, bool &outDeviceLost) noexcept;

    ID3D11Texture2D *DynamicUploadTexture() const noexcept { return dynamicUploadTex_.Get(); }
    ID3D11ShaderResourceView *DynamicUploadSrv() const noexcept { return dynamicUploadSrv_.Get(); }
    const std::vector<uint8_t> &CachedRgba8() const noexcept { return cachedRgba_; }
    uint32_t CachedWidth() const noexcept { return cachedW_; }
    uint32_t CachedHeight() const noexcept { return cachedH_; }
    bool HasValidCache() const noexcept { return cacheValid_ && !cachedRgba_.empty(); }

private:
    bool EnsureDynamicTexture(ID3D11Device *dev, uint32_t width, uint32_t height, bool &outDeviceLost) noexcept;
    bool EnsureStagingTexture(ID3D11Device *dev, uint32_t width, uint32_t height, bool &outDeviceLost) noexcept;
    static bool IsDeviceLostHr(HRESULT hr) noexcept;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> dynamicUploadTex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> dynamicUploadSrv_;
    uint32_t dynamicW_ = 0u, dynamicH_ = 0u;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> stagingReadbackTex_;
    uint32_t stagingW_ = 0u, stagingH_ = 0u;

    std::vector<uint8_t> cachedRgba_;
    uint32_t cachedW_ = 0u, cachedH_ = 0u;
    GSDx11PresentStateKey lastKey_{};
    bool cacheValid_ = false;
};
```

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.cpp
#include "gs_dx11_present_helper.h"

#include "ps2_gs_psmct16.h"
#include "ps2_gs_psmct16s.h"
#include "ps2_gs_psmct24.h"
#include "ps2_gs_psmct32.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr uint32_t kGsTotalPages = 512u;
constexpr uint32_t kPsmCt32 = 0x00u;
constexpr uint32_t kPsmCt24 = 0x01u;
constexpr uint32_t kPsmCt16 = 0x02u;
constexpr uint32_t kPsmCt16S = 0x0Au;

inline uint32_t Expand5To8(uint32_t v5) noexcept { return (v5 << 3u) | (v5 >> 2u); }

inline uint32_t Rgba5551ToRgba8888(uint16_t p16) noexcept
{
    return Expand5To8(p16 & 0x1Fu) |
           (Expand5To8((p16 >> 5u) & 0x1Fu) << 8u) |
           (Expand5To8((p16 >> 10u) & 0x1Fu) << 16u) |
           ((p16 & 0x8000u) ? 0xFF000000u : 0u);
}
} // namespace

void GSDx11PresentHelper::Shutdown() noexcept
{
    dynamicUploadSrv_.Reset();
    dynamicUploadTex_.Reset();
    stagingReadbackTex_.Reset();
    dynamicW_ = dynamicH_ = stagingW_ = stagingH_ = 0u;
    InvalidateCache();
}

void GSDx11PresentHelper::InvalidateCache() noexcept
{
    cacheValid_ = false;
    cachedW_ = cachedH_ = 0u;
    lastKey_ = GSDx11PresentStateKey{};
}

bool GSDx11PresentHelper::IsDeviceLostHr(HRESULT hr) noexcept
{
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG;
}

void GSDx11PresentHelper::ComputeDisplayPageMask(uint32_t fbpPages, uint32_t fbwBlocks, uint32_t psm,
                                                 uint32_t width, uint32_t height, uint64_t outMask[8]) noexcept
{
    std::memset(outMask, 0, sizeof(uint64_t) * 8u);
    if (width == 0u || height == 0u) return;

    const uint32_t bw = std::max(fbwBlocks, 1u);
    // CT32/CT24 每页 64x32；CT16/CT16S 每页 64x64（保守超集）
    const uint32_t pageH = (psm == kPsmCt16 || psm == kPsmCt16S) ? 64u : 32u;
    const uint32_t pagesX = std::max(1u, (width + 63u) / 64u);
    const uint32_t pagesY = std::max(1u, (height + pageH - 1u) / pageH);

    for (uint32_t py = 0u; py < pagesY; ++py)
    {
        for (uint32_t px = 0u; px < pagesX; ++px)
        {
            const uint32_t page = (fbpPages + py * bw + px) % kGsTotalPages;
            outMask[page >> 6u] |= (1ull << (page & 63u));
        }
    }
}

GSDx11PresentMode GSDx11PresentHelper::ResolvePresentMode(const GSDx11PresentStateKey &key,
                                                          const uint64_t dispMask[8],
                                                          const uint64_t gpuDirtyMask[8],
                                                          bool enablePresentReuse,
                                                          bool hasGpuPresentTexture,
                                                          uint64_t outPullMask[8]) const noexcept
{
    std::memset(outPullMask, 0, sizeof(uint64_t) * 8u);
    if (enablePresentReuse && cacheValid_ && (key == lastKey_) &&
        cachedW_ == key.width && cachedH_ == key.height && !cachedRgba_.empty())
    {
        return GSDx11PresentMode::ReuseLastFrame;
    }

    bool hasDirtyOverlap = false;
    for (uint32_t i = 0u; i < 8u; ++i)
    {
        outPullMask[i] = dispMask[i] & gpuDirtyMask[i];
        if (outPullMask[i] != 0ull) hasDirtyOverlap = true;
    }
    if (!hasDirtyOverlap) return GSDx11PresentMode::DirectCpuVram;

    if (hasGpuPresentTexture)
    {
        std::memset(outPullMask, 0, sizeof(uint64_t) * 8u); // 互斥防双拷
        return GSDx11PresentMode::GpuPresentReadback;
    }
    return GSDx11PresentMode::StagingMaskedPull;
}

bool GSDx11PresentHelper::DecodeVramDisplayToRgba8(const uint8_t *vram, uint32_t vramSize,
                                                   uint32_t fbpPages, uint32_t fbwBlocks, uint32_t psm,
                                                   uint32_t width, uint32_t height,
                                                   const GSDx11PresentStateKey &key) noexcept
{
    if (vram == nullptr || vramSize < (4u * 1024u * 1024u) || width == 0u || height == 0u) return false;

    const uint32_t baseBlocks = fbpPages << 5u; // R6-1：页单位转块单位
    const uint32_t bw = std::max(fbwBlocks, 1u);
    const size_t needBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    if (cachedRgba_.size() != needBytes) cachedRgba_.resize(needBytes);

    uint32_t *dst = reinterpret_cast<uint32_t *>(cachedRgba_.data());
    for (uint32_t y = 0u; y < height; ++y)
    {
        uint32_t *row = dst + static_cast<size_t>(y) * width;
        switch (psm)
        {
        case kPsmCt32:
            for (uint32_t x = 0u; x < width; ++x) row[x] = GSMem::ReadCT32(vram, baseBlocks, bw, x, y) | 0xFF000000u;
            break;
        case kPsmCt24:
            for (uint32_t x = 0u; x < width; ++x) row[x] = (GSMem::ReadCT24(vram, baseBlocks, bw, x, y) & 0x00FFFFFFu) | 0xFF000000u;
            break;
        case kPsmCt16:
            for (uint32_t x = 0u; x < width; ++x) row[x] = Rgba5551ToRgba8888(GSMem::ReadCT16(vram, baseBlocks, bw, x, y)) | 0xFF000000u;
            break;
        case kPsmCt16S:
            for (uint32_t x = 0u; x < width; ++x) row[x] = Rgba5551ToRgba8888(GSMem::ReadCT16S(vram, baseBlocks, bw, x, y)) | 0xFF000000u;
            break;
        default:
            return false;
        }
    }
    cachedW_ = width;
    cachedH_ = height;
    lastKey_ = key;
    cacheValid_ = true;
    return true;
}

bool GSDx11PresentHelper::EnsureDynamicTexture(ID3D11Device *dev, uint32_t width, uint32_t height, bool &outDeviceLost) noexcept
{
    outDeviceLost = false;
    if (dev == nullptr || width == 0u || height == 0u) return false;
    if (dynamicUploadTex_ && dynamicW_ == width && dynamicH_ == height) return true;

    dynamicUploadSrv_.Reset();
    dynamicUploadTex_.Reset();

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    HRESULT hr = dev->CreateTexture2D(&desc, nullptr, dynamicUploadTex_.GetAddressOf());
    if (FAILED(hr)) { outDeviceLost = IsDeviceLostHr(hr); return false; }

    hr = dev->CreateShaderResourceView(dynamicUploadTex_.Get(), nullptr, dynamicUploadSrv_.GetAddressOf());
    if (FAILED(hr)) { dynamicUploadTex_.Reset(); outDeviceLost = IsDeviceLostHr(hr); return false; }

    dynamicW_ = width;
    dynamicH_ = height;
    return true;
}

bool GSDx11PresentHelper::EnsureStagingTexture(ID3D11Device *dev, uint32_t width, uint32_t height, bool &outDeviceLost) noexcept
{
    outDeviceLost = false;
    if (dev == nullptr || width == 0u || height == 0u) return false;
    if (stagingReadbackTex_ && stagingW_ == width && stagingH_ == height) return true;

    stagingReadbackTex_.Reset();
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    const HRESULT hr = dev->CreateTexture2D(&desc, nullptr, stagingReadbackTex_.GetAddressOf());
    if (FAILED(hr)) { outDeviceLost = IsDeviceLostHr(hr); return false; }

    stagingW_ = width;
    stagingH_ = height;
    return true;
}

bool GSDx11PresentHelper::UploadFrameToTexture(GSDx11Device &device, const uint8_t *rgbaSrc, uint32_t srcPitchBytes,
                                               uint32_t width, uint32_t height, bool &outDeviceLost) noexcept
{
    outDeviceLost = false;
    ID3D11Device *dev = device.Device();
    ID3D11DeviceContext *ctx = device.Context();
    if (dev == nullptr || ctx == nullptr || rgbaSrc == nullptr || width == 0u || height == 0u) return false;
    if (!EnsureDynamicTexture(dev, width, height, outDeviceLost)) return false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(dynamicUploadTex_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped);
    if (FAILED(hr)) { outDeviceLost = IsDeviceLostHr(hr); return false; }

    const uint32_t rowBytes = width * 4u;
    const uint32_t copyPitch = (srcPitchBytes >= rowBytes) ? srcPitchBytes : rowBytes;
    uint8_t *dst = static_cast<uint8_t *>(mapped.pData);
    if (mapped.RowPitch == copyPitch && copyPitch == rowBytes)
    {
        std::memcpy(dst, rgbaSrc, static_cast<size_t>(rowBytes) * height);
    }
    else
    {
        for (uint32_t y = 0u; y < height; ++y)
            std::memcpy(dst + static_cast<size_t>(y) * mapped.RowPitch, rgbaSrc + static_cast<size_t>(y) * copyPitch, rowBytes);
    }
    ctx->Unmap(dynamicUploadTex_.Get(), 0u);
    return true;
}

bool GSDx11PresentHelper::ReadbackPresentTextureToCache(GSDx11Device &device, ID3D11Texture2D *gpuPresentTex,
                                                        uint32_t width, uint32_t height,
                                                        const GSDx11PresentStateKey &key, bool &outDeviceLost) noexcept
{
    outDeviceLost = false;
    ID3D11Device *dev = device.Device();
    ID3D11DeviceContext *ctx = device.Context();
    if (dev == nullptr || ctx == nullptr || gpuPresentTex == nullptr || width == 0u || height == 0u) return false;
    if (!EnsureStagingTexture(dev, width, height, outDeviceLost)) return false;

    ctx->CopyResource(stagingReadbackTex_.Get(), gpuPresentTex);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(stagingReadbackTex_.Get(), 0u, D3D11_MAP_READ, 0u, &mapped);
    if (FAILED(hr)) { outDeviceLost = IsDeviceLostHr(hr); return false; }

    const uint32_t rowBytes = width * 4u;
    const size_t needBytes = static_cast<size_t>(rowBytes) * height;
    if (cachedRgba_.size() != needBytes) cachedRgba_.resize(needBytes);

    const uint8_t *src = static_cast<const uint8_t *>(mapped.pData);
    for (uint32_t y = 0u; y < height; ++y)
        std::memcpy(cachedRgba_.data() + static_cast<size_t>(y) * rowBytes, src + static_cast<size_t>(y) * mapped.RowPitch, rowBytes);
    ctx->Unmap(stagingReadbackTex_.Get(), 0u);

    cachedW_ = width;
    cachedH_ = height;
    lastKey_ = key;
    cacheValid_ = true;
    return true;
}
```

### `GSDx11Backend::Present` 接入落点补丁
- **落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`，函数 `GSDx11Backend::Present(const GSPresentationRequest &request)`，位于 `mtx_` 持锁且 `FlushLocked()` 之后，替换原全量拉回与解码段：

```cpp
uint64_t dispMask[8]{};
uint64_t pullMask[8]{};
GSDx11PresentHelper::ComputeDisplayPageMask(dispFbpPages, dispFbwBlocks, dispPsm, dispW, dispH, dispMask);

GSDx11PresentStateKey pkey{dispFbpPages, dispFbwBlocks, dispPsm, dispW, dispH, vramWriteEpoch_, gpuDrawEpoch_};
const GSDx11PresentMode mode = presentHelper_.ResolvePresentMode(
    pkey, dispMask, gpuDirtyPageMask_, config_.enablePresentReuse, /*hasGpuPresentTexture=*/false, pullMask);

bool ok = false;
if (mode == GSDx11PresentMode::ReuseLastFrame)
{
    ok = presentHelper_.HasValidCache();
}
else if (mode == GSDx11PresentMode::DirectCpuVram)
{
    ok = presentHelper_.DecodeVramDisplayToRgba8(vram_, vramSize_, dispFbpPages, dispFbwBlocks, dispPsm, dispW, dispH, pkey);
}
else if (mode == GSDx11PresentMode::StagingMaskedPull && PullGpuMaskedLocked(pullMask))
{
    ok = presentHelper_.DecodeVramDisplayToRgba8(vram_, vramSize_, dispFbpPages, dispFbwBlocks, dispPsm, dispW, dispH, pkey);
}
if (!ok) return cpuFallback_.Present(request); // 任一异常或未支持 PSM 无损回退 CPU
```

- **收益**：纯 CPU/Host 传图帧跳过 D3D11 staging，静止帧支持零拷贝复用，`UploadFrameToTexture` 复用持久化 `DYNAMIC` 纹理避免驱动二次拷贝。
- **风险**：开启 `PS2X_DX11_PRESENT_REUSE=1` 要求所有修改 `vram_` 的路径均递增 `vramWriteEpoch_`，否则可能显示旧帧，故默认保持关闭。

## ③ 独立目录冷构建 + `sccache` T0–T3 采样脚本与验收口径

### `dev_build_ninja.ps1` 补全（联动 `PS2X_FAST_ITER` + 结构化指标输出）

=== FILE: dx11_work/03_impl/dev_build_ninja.ps1 ===
```powershell
# 落盘路径：dx11_work/03_impl/dev_build_ninja.ps1
# 独立目录 Ninja + sccache 构建脚本（不改动 baseline_build，不删除任何缓存文件）
param(
    [switch]$Reconfigure,
    [switch]$ZeroStats,            # 仅清零 sccache 内存统计计数器（不删磁盘缓存）
    [switch]$ReleaseLto,           # 加此开关按发布基线开启 LTO；默认迭代传 PS2X_FAST_ITER=ON
    [switch]$KeepPch,
    [switch]$DisableUnity,
    [int]$UnityBatchSize = 32,
    [switch]$DisableSccache,       # Kill-switch：置为 true 时直连 cl.exe
    [string]$Dx11        = "ON",
    [string]$OpenGL      = "ON",
    [int]$Jobs           = 4,      # i3-4170(2C4T) 建议 4；内存吃紧或开 LTO 建议 3
    [string]$BuildDir    = "",
    [string]$Target      = "ps2EntryRunner"
)

$ErrorActionPreference = "Stop"

$root   = "C:\Users\nb\Desktop\ps2recomp"
$build  = if ([string]::IsNullOrWhiteSpace($BuildDir)) { "$root\dx11_work\ninja_build" } else { $BuildDir }
$logDir = "$root\dx11_work\03_impl"
$ts     = Get-Date -Format "yyyyMMdd_HHmmss"
$log    = "$logDir\dev_ninja_build_$ts.log"

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw "vswhere.exe not found at $vswhere" }
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ([string]::IsNullOrWhiteSpace($vsPath)) { throw "VS2022 x64 C++ toolset not found." }
$vsDevCmd = Join-Path $vsPath "Common7\Tools\VsDevCmd.bat"
cmd /c "`"$vsDevCmd`" -arch=amd64 -host_arch=amd64 && set" | ForEach-Object {
    if ($_ -match "^([^=]+)=(.*)$") { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process") }
}

$ninjaCmd   = Get-Command ninja.exe -ErrorAction Stop
$sccacheCmd = Get-Command sccache.exe -ErrorAction SilentlyContinue
$useSccache = (-not $DisableSccache) -and ($null -ne $sccacheCmd)
if ($useSccache) { $env:SCCACHE_IDLE_TIMEOUT = "3600" }

$fastIterFlag = if ($ReleaseLto) { "OFF" } else { "ON" }
"=== dev_build_ninja ($ts) useSccache=$useSccache FAST_ITER=$fastIterFlag LTO=$($ReleaseLto.IsPresent) Jobs=$Jobs BuildDir=$build ===" |
    Tee-Object -FilePath $log -Append

if ($useSccache -and $ZeroStats) {
    & $sccacheCmd.Source --zero-stats 2>&1 | Tee-Object -FilePath $log -Append
}

$cfgSec = 0.0
if ($Reconfigure -or -not (Test-Path "$build\build.ninja")) {
    $ltoFlag   = if ($ReleaseLto) { "ON" } else { "OFF" }
    $pchFlag   = if ($useSccache -and -not $KeepPch) { "OFF" } else { "ON" }
    $unityFlag = if ($DisableUnity) { "OFF" } else { "ON" }
    $scFlag    = if ($useSccache) { "ON" } else { "OFF" }

    $cfgArgs = @(
        "-S", $root, "-B", $build, "-G", "Ninja",
        "-DCMAKE_MAKE_PROGRAM=$($ninjaCmd.Source)",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=cl.exe", "-DCMAKE_CXX_COMPILER=cl.exe",
        "-DCMAKE_POLICY_DEFAULT_CMP0141=NEW",
        "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded",
        "-DPS2X_FAST_ITER=$fastIterFlag",
        "-DPS2X_ENABLE_SCCACHE=$scFlag",
        "-DPS2X_ENABLE_LTO=$ltoFlag",
        "-DPS2X_ENABLE_RUNNER_PCH=$pchFlag",
        "-DPS2X_ENABLE_RUNNER_UNITY_BUILD=$unityFlag",
        "-DPS2X_RUNNER_UNITY_BUILD_BATCH_SIZE=$UnityBatchSize",
        "-DPS2X_ENABLE_DX11=$Dx11", "-DPS2X_ENABLE_OPENGL=$OpenGL",
        "-DPS2X_BUILD_RECOMP=OFF", "-DPS2X_BUILD_ANALYZER=OFF",
        "-DPS2X_BUILD_TEST=OFF", "-DPS2X_BUILD_STUDIO=OFF"
    )
    if ($useSccache) {
        $cfgArgs += @("-DCMAKE_C_COMPILER_LAUNCHER=$($sccacheCmd.Source)", "-DCMAKE_CXX_COMPILER_LAUNCHER=$($sccacheCmd.Source)")
    } else {
        $cfgArgs += @("-DCMAKE_C_COMPILER_LAUNCHER=", "-DCMAKE_CXX_COMPILER_LAUNCHER=")
    }

    "--- cmake configure ---" | Tee-Object -FilePath $log -Append
    $swCfg = [System.Diagnostics.Stopwatch]::StartNew()
    & cmake @cfgArgs 2>&1 | Tee-Object -FilePath $log -Append
    $cfgExit = $LASTEXITCODE
    $swCfg.Stop()
    $cfgSec = $swCfg.Elapsed.TotalSeconds
    if ($cfgExit -ne 0) { throw "CMake configure failed with exit code $cfgExit" }
}

"--- cmake build --target $Target -j $Jobs ---" | Tee-Object -FilePath $log -Append
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$buildLines = & cmake --build $build --target $Target -j $Jobs 2>&1
$buildExit = $LASTEXITCODE
$sw.Stop()

$buildLines | Tee-Object -FilePath $log -Append
$ninjaSteps = ($buildLines | Where-Object { $_ -match '^\[(\d+)/(\d+)\]\s+' }).Count

"RESULT EXIT=$buildExit CFG_SEC={0:N2} BUILD_SEC={1:N2} NINJA_STEPS=$ninjaSteps BUILD_DIR=$build LOG=$log" -f $cfgSec, $sw.Elapsed.TotalSeconds |
    Tee-Object -FilePath $log -Append

if ($useSccache) {
    "--- sccache --show-stats ---" | Tee-Object -FilePath $log -Append
    & $sccacheCmd.Source --show-stats 2>&1 | Tee-Object -FilePath $log -Append
}
exit $buildExit
```

### T0–T3 自动化采样脚本（pwsh 7，不删已有缓存）

=== FILE: dx11_work/03_impl/sample_sccache_t0_t3.ps1 ===
```powershell
# 落盘路径：dx11_work/03_impl/sample_sccache_t0_t3.ps1
# 独立目录冷 configure -> T0 全量编译 -> T1 改单 cpp -> T2 改 runner 头 -> T3 再改单 cpp（还原验证命中）
# 严禁删除任何 sccache 磁盘缓存目录；finally 保证无损恢复测试修改的源文件。
param(
    [switch]$DisableSccache,       # Kill-switch：跑无 sccache 基线对照
    [switch]$ReleaseLto,           # 可选：开 LTO 对照发布基线
    [int]$Jobs = 4,                # i3-4170(2C4T) 建议 4；内存紧/开 LTO 建议 3
    [string]$SingleCpp    = "ps2xRuntime\src\lib\gs\dx11\gs_dx11_batcher.cpp",
    [string]$RunnerHeader = "ps2xRuntime\include\runtime\ps2_runtime.h"
)

$ErrorActionPreference = "Stop"

$root      = "C:\Users\nb\Desktop\ps2recomp"
$devScript = "$root\dx11_work\03_impl\dev_build_ninja.ps1"
$ts        = Get-Date -Format "yyyyMMdd_HHmmss"
$coldBuild = "$root\dx11_work\ninja_sample_$ts"
$outCsv    = "$root\dx11_work\03_impl\sccache_sample_$ts.csv"

$cppPath = Join-Path $root $SingleCpp
$hdrPath = Join-Path $root $RunnerHeader
if (-not (Test-Path $cppPath)) { throw "SingleCpp not found: $cppPath" }
if (-not (Test-Path $hdrPath)) { throw "RunnerHeader not found: $hdrPath" }

$origCpp = Get-Content -Raw -Path $cppPath
$origHdr = Get-Content -Raw -Path $hdrPath

function Parse-SccacheStats([string[]]$Lines) {
    $res = [ordered]@{ Requests = 0; Hits = 0; Misses = 0; NonCacheable = 0; HitRatePct = 0.0 }
    foreach ($ln in $Lines) {
        if ($ln -match '^\s*Compile requests\s+(\d+)')        { $res.Requests     = [int]$matches[1] }
        elseif ($ln -match '^\s*Cache hits\s+(\d+)')          { $res.Hits         = [int]$matches[1] }
        elseif ($ln -match '^\s*Cache misses\s+(\d+)')        { $res.Misses       = [int]$matches[1] }
        elseif ($ln -match '^\s*Non-cacheable calls\s+(\d+)') { $res.NonCacheable = [int]$matches[1] }
    }
    $denom = $res.Hits + $res.Misses
    if ($denom -gt 0) { $res.HitRatePct = [math]::Round((100.0 * $res.Hits) / $denom, 2) }
    return $res
}

function Invoke-Stage([string]$StageName, [switch]$DoReconfigure) {
    $argsMap = @{ BuildDir = $coldBuild; Jobs = $Jobs; ZeroStats = $true }
    if ($DoReconfigure)  { $argsMap.Reconfigure    = $true }
    if ($DisableSccache) { $argsMap.DisableSccache = $true }
    if ($ReleaseLto)     { $argsMap.ReleaseLto     = $true }

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $out = & $devScript @argsMap 2>&1
    $exitCode = $LASTEXITCODE
    $sw.Stop()
    if ($exitCode -ne 0) {
        $out | ForEach-Object { Write-Host $_ }
        throw "Stage $StageName failed with exit code $exitCode"
    }

    $cfgSec = 0.0; $buildSec = 0.0; $ninjaSteps = 0
    foreach ($ln in $out) {
        if ($ln -match 'CFG_SEC=([0-9.]+)\s+BUILD_SEC=([0-9.]+)\s+NINJA_STEPS=(\d+)') {
            $cfgSec = [double]$matches[1]; $buildSec = [double]$matches[2]; $ninjaSteps = [int]$matches[3]
        }
    }
    $sc = if ($DisableSccache) { [ordered]@{ Requests=0; Hits=0; Misses=0; NonCacheable=0; HitRatePct=0.0 } } else { Parse-SccacheStats $out }

    return [pscustomobject]@{
        Stage = $StageName; Sccache = (-not $DisableSccache); Lto = $ReleaseLto.IsPresent; Jobs = $Jobs
        CfgSec = $cfgSec; BuildSec = $buildSec; WallSec = [math]::Round($sw.Elapsed.TotalSeconds, 2)
        NinjaSteps = $ninjaSteps; Requests = $sc.Requests; Hits = $sc.Hits
        Misses = $sc.Misses; NonCacheable = $sc.NonCacheable; HitRatePct = $sc.HitRatePct
    }
}

$records = New-Object System.Collections.Generic.List[object]
try {
    # T0：独立空目录冷 configure + 全量构建
    $records.Add((Invoke-Stage -StageName "T0_ColdCfg_FullBuild" -DoReconfigure))
    # T1：改单个 .cpp
    Add-Content -Path $cppPath -Value "`n// sccache_sample_T1_$ts"
    $records.Add((Invoke-Stage -StageName "T1_EditSingleCpp"))
    # T2：改 runner 公共头文件
    Add-Content -Path $hdrPath -Value "`n// sccache_sample_T2_$ts"
    $records.Add((Invoke-Stage -StageName "T2_EditRunnerHeader"))
    # T3：还原头文件与单 cpp（验证再次改回单 cpp / 历史状态时的缓存命中）
    Set-Content -Path $hdrPath -Value $origHdr -NoNewline
    Set-Content -Path $cppPath -Value $origCpp -NoNewline
    $records.Add((Invoke-Stage -StageName "T3_RestoreAndRebuild"))
}
finally {
    Set-Content -Path $cppPath -Value $origCpp -NoNewline
    Set-Content -Path $hdrPath -Value $origHdr -NoNewline
}

$records | Export-Csv -Path $outCsv -NoTypeInformation -Encoding UTF8
$records | Format-Table -AutoSize
Write-Host "CSV saved: $outCsv (ColdBuildDir retained at $coldBuild; sccache disk cache untouched)"
```

### 通过 / 失败验收口径
- **PASS 条件（全部满足）**：
  1. `NonCacheable == 0`（无 `/GL` 或 `/Fp` 导致的不可缓存退化；第三方 `.rc`/汇编允许 `<= 5`）。
  2. **T1** 仅改单 `.cpp`：`NinjaSteps <= 3`（编单目标 + 归档 + 链接），`Misses == 1`。
  3. **T2** 改 runner 头：未依赖该头的模块不触发重编。
  4. **T3** 还原复编：`HitRatePct >= 95%`（理想 `100%`），`Misses == 0`。
  5. **相对基线对比**：同 `-Jobs` 下与 `-DisableSccache` 实测 `BuildSec` 做逐阶段记录（不预设加速比），要求 T3 与二次冷目录 T0 明显短于无缓存基线且无 LTCG 链接长停顿。

- **收益**：不污染现有构建目录与磁盘缓存，自动输出可复现 CSV，直接暴露 `/GL` 穿透与头文件波及范围。
- **风险**：临时 `ninja_sample_<ts>` 目录会占用磁盘空间需事后按需清理；若带 `-ReleaseLto` 在 12GB 内存上运行，须传 `-Jobs 3` 防换页。

## ④ `ReleaseMode.cmake` `/GL` + `/LTCG` 迭代口径（`PS2X_FAST_ITER`）

- **优先级与默认口径**：显式 `-DPS2X_FAST_ITER=ON|OFF` > `ENV{PS2X_FAST_ITER}` > 默认 `OFF`。
- **关键约束**：`PS2X_FAST_ITER=ON` 时仅关闭 `/GL`、`/LTCG` 和 `INTERPROCEDURAL_OPTIMIZATION_RELEASE`；完整保留 `/O2`、`/Ob2`、`/fp:precise`（`PS2X_FAST_MATH=OFF` 默认不变）与 `PS2X_CPU_BASELINE`/`PS2X_AVX2` CPU 基线；同时修复原文件第 74 行 `${ipo_error}` 拼写。

=== FILE: ps2xRuntime/cmake/ReleaseMode.cmake ===
```cmake
include(CheckIPOSupported)

# 从环境变量读取 PS2X_FAST_ITER 默认值（显式 -DPS2X_FAST_ITER=... 优先于环境变量）
set(_ps2x_fast_iter_default OFF)
if(DEFINED ENV{PS2X_FAST_ITER})
    string(TOUPPER "$ENV{PS2X_FAST_ITER}" _ps2x_fast_iter_env)
    if(_ps2x_fast_iter_env STREQUAL "1" OR _ps2x_fast_iter_env STREQUAL "ON" OR
       _ps2x_fast_iter_env STREQUAL "TRUE" OR _ps2x_fast_iter_env STREQUAL "YES")
        set(_ps2x_fast_iter_default ON)
    endif()
endif()

# 默认 OFF，发布基线不受影响；ON 时关闭 /GL、/LTCG 与 IPO，保留 /O2、/Ob2、/fp:precise 与 CPU 基线
option(PS2X_FAST_ITER "Disable LTO (/GL, /LTCG, IPO) in Release builds for fast iteration and sccache" ${_ps2x_fast_iter_default})
option(PS2X_ENABLE_LTO "Link Release targets with interprocedural optimization" ON)

# Fast math: OFF keeps /fp:precise so VU1/EE FP results stay bit-exact (FMA fusion can
# diverge after ~80 boots). ON switches to /fp:fast for graphics-friendly but less precise math.
# NOTE: MSVC /fp:precise already disables cross-expression FMA contraction; if the Release build
# is ever switched to clang-cl, append `-ffp-contract=off` to keep the same precision guarantee.
option(PS2X_FAST_MATH "Enable /fp:fast in Release builds (may break VU1 bit-exact FP)" OFF)

# CPU baseline:
#   sse2  -> 不传 /arch，保持 x64 默认 SSE2 基线（最老机器可跑，无 AVX 要求）
#   avx   -> /arch:AVX（AVX1；不含 AVX2，Sandy Bridge/AVX1 机器可跑）
#   avx2  -> /arch:AVX2（x86-64-v3，Haswell 及以后；老 CPU 会 SIGILL）
# PS2X_AVX2=ON 是历史兼容开关，等价于 PS2X_CPU_BASELINE=avx2。
option(PS2X_AVX2 "Enable /arch:AVX2 (x86-64-v3) in Release builds" OFF)
set(PS2X_CPU_BASELINE "avx" CACHE STRING "Release CPU baseline: sse2 | avx | avx2")
set_property(CACHE PS2X_CPU_BASELINE PROPERTY STRINGS sse2 avx avx2)

check_ipo_supported(RESULT IPO_SUPPORTED OUTPUT IPO_ERROR)

function(EnableFastReleaseMode TargetName)
    # 统一门控 LTO：PS2X_FAST_ITER=ON 或 PS2X_ENABLE_LTO=OFF 均彻底移除 /GL + /LTCG + IPO
    set(_ps2x_use_lto OFF)
    if(PS2X_ENABLE_LTO AND NOT PS2X_FAST_ITER)
        set(_ps2x_use_lto ON)
    endif()

    message("> Enabling optimization for: ${TargetName} (LTO=${_ps2x_use_lto}, FAST_ITER=${PS2X_FAST_ITER})")
    if(MSVC)
        if(PS2X_FAST_MATH)
            set(_ps2x_fp_flag "/fp:fast")
        else()
            set(_ps2x_fp_flag "/fp:precise")
        endif()

        if(PS2X_AVX2 OR PS2X_CPU_BASELINE STREQUAL "avx2")
            set(_ps2x_arch_flag "/arch:AVX2")
        elseif(PS2X_CPU_BASELINE STREQUAL "avx")
            set(_ps2x_arch_flag "/arch:AVX")
        else()
            set(_ps2x_arch_flag "")
        endif()

        set(_ps2x_rel_opts
            /O2        # 保留常规速度优化
            /Ob2       # 保留激进内联
            /Oi        # 内建函数
            /Gy        # 函数级 COMDAT 链接
            /Gw        # 全局数据 COMDAT
            /GF        # 字符串池化
            /Zc:inline # 移除未引用内联
            /DNDEBUG
            /GS-       # 关闭缓冲区安全检查
            ${_ps2x_fp_flag}
            /Qspectre- # 关闭 Spectre 缓解（cl.exe）
        )
        # 仅在启用 LTO 时附加 /GL，避免阻断 sccache
        if(_ps2x_use_lto)
            list(APPEND _ps2x_rel_opts /GL)
        endif()
        if(NOT _ps2x_arch_flag STREQUAL "")
            list(APPEND _ps2x_rel_opts ${_ps2x_arch_flag})
        endif()

        target_compile_options(${TargetName} PRIVATE
            $<$<CONFIG:Release>:${_ps2x_rel_opts}>
        )

        if(TARGET ${TargetName})
            set(_ps2x_link_opts
                /OPT:REF # 移除未引用段
                /OPT:ICF # 折叠相同 COMDAT
            )
            if(_ps2x_use_lto)
                list(APPEND _ps2x_link_opts /LTCG)
            endif()
            target_link_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:${_ps2x_link_opts}>
            )
        endif()
    endif()

    if(NOT _ps2x_use_lto)
        return()
    endif()

    if(IPO_SUPPORTED)
        set_property(TARGET ${TargetName} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    else()
        message(WARNING "Interprocedural optimization not supported: ${IPO_ERROR}")
    endif()
endfunction()
```

- **收益**：修复了 `PS2X_ENABLE_LTO=OFF` 仍硬编码 `/GL`+`/LTCG` 的缺陷，使 `PS2X_FAST_ITER=ON` 解锁 `sccache` 命中并降低 12GB 内存机器的链接峰值；默认 `OFF` 保证发布基线零改动。
- **风险**：`PS2X_FAST_ITER=ON` 无跨 TU 内联，仅用于日常功能与正确性迭代，不可替代 `PS2X_FAST_ITER=OFF` 作为最终性能基准。
WebChannel 会话已建立并关闭 (SID=o9_-UP...ozcg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_de24473e32f11f94 requestId=r_edb55a9f5b510c1a responseId=rc_46a9c7092a698b23
生成遥测: 出 16.7K tok · 解码 153.9 t/s (峰值 386) · 端到端 125.6 t/s · 首字 17.3s · 总 132.7s

#include "gs_dx11_batcher.h"
#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <wrl/client.h>

namespace
{

uint32_t PackRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) | (static_cast<uint32_t>(a) << 24u);
}

// 无窗口离屏 GPU 读回辅助：将 DYNAMIC 缓冲拷入 STAGING 缓冲后逐字节核对
template <typename T>
bool ReadbackBuffer(ID3D11Device *dev,
                    ID3D11DeviceContext *ctx,
                    ID3D11Buffer *srcBuf,
                    uint32_t firstElem,
                    uint32_t elemCount,
                    std::vector<T> &out) noexcept
{
    if (!dev || !ctx || !srcBuf || elemCount == 0u)
        return false;

    const uint32_t byteSize = elemCount * static_cast<uint32_t>(sizeof(T));
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = byteSize;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    Microsoft::WRL::ComPtr<ID3D11Buffer> staging;
    if (FAILED(dev->CreateBuffer(&desc, nullptr, staging.GetAddressOf())))
        return false;

    D3D11_BOX srcBox{};
    srcBox.left = firstElem * static_cast<uint32_t>(sizeof(T));
    srcBox.right = srcBox.left + byteSize;
    srcBox.top = 0u;
    srcBox.bottom = 1u;
    srcBox.front = 0u;
    srcBox.back = 1u;
    ctx->CopySubresourceRegion(staging.Get(), 0u, 0u, 0u, 0u, srcBuf, 0u, &srcBox);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)))
        return false;
    out.resize(elemCount);
    std::memcpy(out.data(), mapped.pData, byteSize);
    ctx->Unmap(staging.Get(), 0u);
    return true;
}

// 合成通用图元批次（不依赖任何游戏名、特定地址或特定纹理尺寸）
GSPrimitiveBatch MakeSyntheticBatch(uint8_t primType,
                                    bool iip,
                                    bool tme,
                                    float x0,
                                    float y0,
                                    float w,
                                    float h,
                                    uint8_t r,
                                    uint8_t g,
                                    uint8_t b,
                                    uint8_t a,
                                    double z) noexcept
{
    GSPrimitiveBatch batch{};
    batch.state.context.frame.fbp = 0x10u;
    batch.state.context.frame.fbw = 10u; // 640px
    batch.state.context.frame.psm = 0u;  // PSMCT32
    batch.state.context.frame.fbmsk = 0u;
    batch.state.context.zbuf.zbp = 0x20u;
    batch.state.context.zbuf.psm = 0u;
    batch.state.context.zbuf.zmask = false;
    batch.state.context.scissor.x0 = 0u;
    batch.state.context.scissor.y0 = 0u;
    batch.state.context.scissor.x1 = 639u;
    batch.state.context.scissor.y1 = 447u;
    batch.state.prim.type = static_cast<GSPrimType>(primType);
    batch.state.prim.iip = iip;
    batch.state.prim.tme = tme;

    if (tme)
    {
        batch.state.context.tex0.tbp0 = 0x100u;
        batch.state.context.tex0.tbw = 4u;
        batch.state.context.tex0.psm = 0x13u; // PSMT8 (CLUT 索引纹理)
        batch.state.context.tex0.tw = 8u;
        batch.state.context.tex0.th = 8u;
        batch.state.textureWidth = 256u;
        batch.state.textureHeight = 256u;
    }

    auto fillV = [&](GSVertex &v, float px, float py, uint8_t cr, uint8_t cg, uint8_t cb, uint8_t ca, double vz) {
        v.x = px; v.y = py; v.z = vz;
        v.r = cr; v.g = cg; v.b = cb; v.a = ca;
        v.q = 1.0f; v.s = px / 256.0f; v.t = py / 256.0f;
        v.u = static_cast<int32_t>(px); v.v = static_cast<int32_t>(py);
    };

    if (primType == GS_PRIM_SPRITE)
    {
        batch.vertexCount = 2u;
        fillV(batch.vertices[0], x0, y0, 10u, 20u, 30u, 40u, z * 0.5);
        // PS2 Sprite 规范：颜色与深度统一继承尾顶点 v1
        fillV(batch.vertices[1], x0 + w, y0 + h, r, g, b, a, z);
    }
    else
    {
        batch.vertexCount = 3u;
        fillV(batch.vertices[0], x0, y0, 11u, 22u, 33u, 44u, z);
        fillV(batch.vertices[1], x0 + w, y0, 55u, 66u, 77u, 88u, z);
        fillV(batch.vertices[2], x0, y0 + h, r, g, b, a, z);
    }
    return batch;
}

GSDx11Bbox MakeBox(int32_t x0, int32_t y0, int32_t x1, int32_t y1) noexcept
{
    GSDx11Bbox b{};
    b.valid = true;
    b.minX = x0; b.minY = y0; b.maxX = x1; b.maxY = y1;
    return b;
}

} // namespace

int main()
{
    // 无窗口创建 DX11 离屏设备（硬件优先，自动回退 WARP）
    GSDx11Device device{};
    GSDx11Config initCfg{};
    if (!device.Initialize(initCfg))
    {
        std::fprintf(stderr, "[FAIL] Offscreen GSDx11Device::Initialize failed\n");
        return 1;
    }

    ID3D11Device *dev = device.Device();
    ID3D11DeviceContext *ctx = device.Context();
    GSDx11BlendMapping defaultBm{};
    defaultBm.supported = true;

    // -------------------------------------------------------------------------
    // 路径 1：常规直传顶点流（VB）+ R6-1 fbp/zbp << 5 块号校验
    // -------------------------------------------------------------------------
    {
        GSDx11Config cfg{};
        cfg.useBatcherV2MaxPrims = 64u;
        cfg.useBatcherV2SpriteIb = false;
        cfg.useBatcherV2UavInst = false;

        GSDx11BatcherV2 batcher{};
        if (!batcher.Initialize(device, cfg))
            return 2;

        const auto b0 = MakeSyntheticBatch(GS_PRIM_TRIANGLE, false, false, 10.0f, 10.0f, 20.0f, 20.0f, 200u, 100u, 50u, 255u, 1024.25);
        const auto b1 = MakeSyntheticBatch(GS_PRIM_TRIANGLE, false, false, 40.0f, 10.0f, 20.0f, 20.0f, 10u, 20u, 30u, 255u, 2048.50);
        const auto k0 = GSDx11BatcherV2::BuildBatchKey(b0, defaultBm, 0u, 1u, 1ull);
        const auto k1 = GSDx11BatcherV2::BuildBatchKey(b1, defaultBm, 0u, 1u, 1ull);

        batcher.Append(b0, k0, defaultBm, MakeBox(10, 10, 30, 30));
        if (!batcher.CanMerge(b1, k1, MakeBox(40, 10, 60, 30), true))
            return 3;
        batcher.Append(b1, k1, defaultBm, MakeBox(40, 10, 60, 30));

        GSDx11BatchV2Submission sub{};
        if (!batcher.BuildAndUpload(device, cfg, false, sub) ||
            sub.indexedSprite || sub.uavInstanced || sub.primCount != 2u || sub.vertexCount != 6u)
            return 4;

        std::vector<GSDx11BatchVertexV2> verts;
        std::vector<GSDx11BatchCbV2> cbs;
        if (!ReadbackBuffer(dev, ctx, sub.vb, sub.startVertex, sub.vertexCount, verts) ||
            !ReadbackBuffer(dev, ctx, sub.batchCb, 0u, 1u, cbs))
            return 5;

        const uint32_t expCol0 = PackRgba(200u, 100u, 50u, 255u);
        const uint32_t expCol1 = PackRgba(10u, 20u, 30u, 255u);
        if (verts[0].colorRgba != expCol0 || verts[2].colorRgba != expCol0 ||
            verts[3].colorRgba != expCol1 || verts[5].colorRgba != expCol1 ||
            cbs[0].fbInfo[0] != (0x10u << 5u) || cbs[0].zInfo[0] != (0x20u << 5u))
            return 6;

        batcher.ClearPending();
        batcher.EndFrame();
    }

    // -------------------------------------------------------------------------
    // 路径 2：Sprite 静态索引缓冲（IB）+ CLUT 纹理常量（texCb）
    // -------------------------------------------------------------------------
    {
        GSDx11Config cfg{};
        cfg.useBatcherV2MaxPrims = 64u;
        cfg.useBatcherV2SpriteIb = true;
        cfg.useBatcherV2UavInst = false;

        GSDx11BatcherV2 batcher{};
        if (!batcher.Initialize(device, cfg))
            return 10;

        const auto s0 = MakeSyntheticBatch(GS_PRIM_SPRITE, false, true, 0.0f, 0.0f, 32.0f, 16.0f, 0xAAu, 0xBBu, 0xCCu, 0xFFu, 500.0);
        const auto s1 = MakeSyntheticBatch(GS_PRIM_SPRITE, false, true, 64.0f, 0.0f, 32.0f, 16.0f, 0x11u, 0x22u, 0x33u, 0xFFu, 600.0);
        const auto ks0 = GSDx11BatcherV2::BuildBatchKey(s0, defaultBm, 5u, 7u, 2ull);
        const auto ks1 = GSDx11BatcherV2::BuildBatchKey(s1, defaultBm, 5u, 7u, 2ull);

        batcher.Append(s0, ks0, defaultBm, MakeBox(0, 0, 32, 16));
        if (!batcher.CanMerge(s1, ks1, MakeBox(64, 0, 96, 16), true))
            return 11;
        batcher.Append(s1, ks1, defaultBm, MakeBox(64, 0, 96, 16));

        GSDx11BatchV2Submission sub{};
        if (!batcher.BuildAndUpload(device, cfg, true, sub) ||
            !sub.indexedSprite || sub.uavInstanced || sub.ib == nullptr ||
            sub.primCount != 2u || sub.vertexCount != 8u || batcher.Stats().spriteIbDraws != 1ull)
            return 12;

        std::vector<GSDx11BatchVertexV2> verts;
        std::vector<GSDx11BatchCbV2> cbs;
        if (!ReadbackBuffer(dev, ctx, sub.vb, sub.startVertex, sub.vertexCount, verts) ||
            !ReadbackBuffer(dev, ctx, sub.batchCb, 0u, 1u, cbs))
            return 13;

        const uint32_t expS0 = PackRgba(0xAAu, 0xBBu, 0xCCu, 0xFFu);
        for (size_t i = 0; i < 4; ++i)
        {
            if (verts[i].colorRgba != expS0)
                return 14;
        }
        // 验证 CLUT 槽号与 USE_IDXTEX(bit1) 标志精确写入 b0
        if (cbs[0].flags[1] != 5u || (cbs[0].flags[2] & 2u) == 0u)
            return 15;
    }

    // -------------------------------------------------------------------------
    // 路径 3：UAV Instanced + 三大保守拆批铁律验证
    // -------------------------------------------------------------------------
    {
        GSDx11Config cfg{};
        cfg.useBatcherV2MaxPrims = 64u;
        cfg.useBatcherV2SpriteIb = false;
        cfg.useBatcherV2UavInst = true;

        GSDx11BatcherV2 batcher{};
        if (!batcher.Initialize(device, cfg))
            return 20;

        const auto t0 = MakeSyntheticBatch(GS_PRIM_TRIANGLE, true, true, 0.0f, 0.0f, 16.0f, 16.0f, 100u, 150u, 200u, 255u, 100.0);
        const auto t1 = MakeSyntheticBatch(GS_PRIM_TRIANGLE, true, true, 32.0f, 0.0f, 16.0f, 16.0f, 100u, 150u, 200u, 255u, 100.0);
        const auto tOverlap = MakeSyntheticBatch(GS_PRIM_TRIANGLE, true, true, 8.0f, 8.0f, 16.0f, 16.0f, 100u, 150u, 200u, 255u, 100.0);

        const auto kt0 = GSDx11BatcherV2::BuildBatchKey(t0, defaultBm, 2u, 10u, 5ull);
        const auto kt1 = GSDx11BatcherV2::BuildBatchKey(t1, defaultBm, 2u, 10u, 5ull);
        const auto ktDiffClutSlot = GSDx11BatcherV2::BuildBatchKey(t1, defaultBm, 3u, 10u, 5ull);
        const auto ktDiffClutEpoch = GSDx11BatcherV2::BuildBatchKey(t1, defaultBm, 2u, 11u, 5ull);

        batcher.Append(t0, kt0, defaultBm, MakeBox(0, 0, 16, 16));

        // 铁律 1：严禁跨 CLUT 合批（clutSlot 或 clutEpoch 任一不同必须拆批）
        if (batcher.CanMerge(t1, ktDiffClutSlot, MakeBox(32, 0, 48, 16), true) ||
            batcher.CanMerge(t1, ktDiffClutEpoch, MakeBox(32, 0, 48, 16), true) ||
            batcher.Stats().stateSplits != 2ull)
        {
            std::fprintf(stderr, "[FAIL] Rule1 violated: cross-CLUT must split\n");
            return 21;
        }

        // 铁律 2：缺字段 key（fbw==0 或 tme==1 且 tbw==0 -> keyComplete==0）强制保守拆批
        auto tIncomplete = t1;
        tIncomplete.state.context.frame.fbw = 0u;
        const auto kInc = GSDx11BatcherV2::BuildBatchKey(tIncomplete, defaultBm, 2u, 10u, 5ull);
        if (kInc.keyComplete != 0u ||
            batcher.CanMerge(tIncomplete, kInc, MakeBox(64, 0, 80, 16), true) ||
            batcher.Stats().incompleteKeySplits != 1ull)
        {
            std::fprintf(stderr, "[FAIL] Rule2 violated: incomplete key must split\n");
            return 22;
        }

        // 铁律 3：UAV BBox 重叠必须拆批（allowUavOverlap == false）
        if (batcher.CanMerge(tOverlap, kt0, MakeBox(8, 8, 24, 24), false) ||
            batcher.Stats().uavOverlapSplits != 1ull)
        {
            std::fprintf(stderr, "[FAIL] Rule3 violated: UAV overlapping bbox must split\n");
            return 23;
        }

        // 正常同 CLUT 无重叠合批
        if (!batcher.CanMerge(t1, kt1, MakeBox(32, 0, 48, 16), false))
            return 24;
        batcher.Append(t1, kt1, defaultBm, MakeBox(32, 0, 48, 16));

        GSDx11BatchV2Submission sub{};
        if (!batcher.BuildAndUpload(device, cfg, true, sub))
            return 25;

        if (batcher.SupportsInstancing())
        {
            if (!sub.uavInstanced || sub.instSrv == nullptr || sub.ib == nullptr ||
                sub.primCount != 2u || batcher.Stats().instancedDraws != 1ull)
                return 26;

            std::vector<GSDx11BatchCbV2> cbs;
            if (!ReadbackBuffer(dev, ctx, sub.batchCb, 0u, 1u, cbs) ||
                cbs[0].flags[1] != 2u || cbs[0].flags[3] != sub.baseInstance)
                return 27;
        }
    }

    std::printf("[PASS] gs_dx11_batcher_v2_offscreen_test: 3 draw paths & 3 split rules verified.\n");
    return 0;
}
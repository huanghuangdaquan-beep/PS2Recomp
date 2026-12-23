生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 建立 DX11 V2 合批自检机制并优化构建流程
[Agent 状态] 实现 DX11 V2 绘制路径离屏对照自检
[Agent 状态] 抽取 DX11 帧上传与呈现辅助函数
[Agent 状态] 建立冷构建 sccache 采样脚本
[Agent 状态] 实现 PS2X_FAST_ITER LTO 迭代开关
[思考] 查阅项目配置以了解相关呈现机制
模型输出:
## 核心结论与关键定位

1. **① V2 Batcher 离屏对照自检**：`GSDx11BatcherV2` 在单测层可完全脱离窗口，直接基于无 SwapChain 的 `GSDx11Device` 验证 `BuildBatchKey` / `CanMerge` / `Append` / `BuildAndUpload` / `Stats` / `PendingSources` 的全部边界；在真机像素对照层，同帧实例化「基线直绘」「V2 合批」「强制回退」三路 `GSDx11Backend`，以 256×256 CT32（65536 像素）离屏执行 `Submit` → `Flush` → `ReadVram`/`SnapshotVram`，逐像素断言 `diff == 0 / 65536`，同步校验 `stateSplits`、`uavOverlapSplits`、`incompleteKeySplits`、`spillUploads`、`spriteIbDraws`、`instancedDraws` 与 `PendingSources()` 无损回退。
2. **② Q7 D9 `UploadFrame` / Present Helper 抽取**：DX11 呈现链路在 HD4400 DDR3-1333 UMA（~20.8GB/s）上存在三处易发重复拷贝点——全量 4MB VRAM 回拷未按显示页裁剪、无 GPU 脏页时仍触发 staging Copy/Map、`UploadFrame` 每次重建纹理或走隐式驱动 staging。通过抽取独立 `gs_dx11_present_helper.{h,cpp}`，将显示页掩码计算、呈现源裁决（`ReuseLastFrame` / `DirectCpuVram` / `StagingMaskedPull` / `GpuPresentReadback` 互斥）、VRAM→RGBA8 解码、持久化 `DYNAMIC` 纹理上传和 `STAGING` 回拷解耦，默认保持保守基线开关，避免双重回拷。
3. **③ & ④ 联动根因定位（`ReleaseMode.cmake` 现存缺陷）**：现状 `ps2xRuntime/cmake/ReleaseMode.cmake` 将 `/GL`（第 40 行）和 `/LTCG`（第 56 行）**无条件硬编码**在 `if(MSVC)` 内，而 `if(NOT PS2X_ENABLE_LTO) return() endif()` 位于其后。这导致即便 `dev_build_ninja.ps1` 传入 `-DPS2X_ENABLE_LTO=OFF`，MSVC 仍带 `/GL` + `/LTCG`，**直接造成 `sccache` 将全部 `.cpp` 判为 Non-cacheable 而完全无法命中缓存**（同时第 74 行 `${ipo_error}` 大小写与 `IPO_ERROR` 不一致）。必须先在 `ReleaseMode.cmake` 引入 `PS2X_FAST_ITER`（默认 `OFF`，支持 `ENV{PS2X_FAST_ITER}`）并把 `/GL`、`/LTCG` 与 `INTERPROCEDURAL_OPTIMIZATION_RELEASE` 统一受控，再由 `dev_build_ninja.ps1` 和 T0–T3 采样脚本联动验证。

## ① Q6 V2 Batcher 三条绘制路径离屏真机对照自检

### 必须覆盖的状态组合与断言判据

| 用例编号 | 覆盖场景与路径 | 关键断言判据 |
| :--- | :--- | :--- |
| **Case 1** | Solid 三角形 / TriStrip / TriFan 同状态连续提交（V2 常规 VB 路径） | `totalDraws == 1`、`totalPrims == N`、`stateSplits == 0`；三路 VRAM 比对 `diff == 0 / 65536` |
| **Case 2** | 2 顶点 `GS_PRIM_SPRITE` 连续提交（V2 静态 Sprite IB 路径） | `spriteIbDraws >= 1`、`outSub.indexedSprite == true`、`vertexCount == 4 * N`；像素 `diff == 0 / 65536` |
| **Case 3** | 带纹理 CT32 同状态合批 vs 切换 `tbp0`/`fbp`/`scissor` 拆批 | 同状态合批 `stateSplits == 0`；切 `fbp`/`tbp0`/`scissor` 必触发 `stateSplits += 1`；像素 `diff == 0 / 65536` |
| **Case 4** | T8+CLUT 同槽合批 vs **跨 `clutSlot`/`clutEpoch` 强制拆批** | 严禁跨 CLUT 合批：`clutSlot` 或 `clutEpoch` 变化时 `CanMerge == false` 且 `stateSplits += 1`；像素 `diff == 0 / 65536` |
| **Case 5** | ABE 半透明叠加：非重叠合批 vs **重叠 bbox 触发 UAV 冲突拆批** | `allowUavOverlap=false` 且 bbox 相交时 `uavOverlapSplits += 1`；`allowUavOverlap=true` 时允许合并；像素 `diff == 0 / 65536` |
| **Case 6** | UAV Instancing 路径（`useBatcherV2UavInst=true`）与 `flags[3]=baseInst` 环回 | FL>=10_0 时 `instancedDraws >= 1`、`outSub.uavInstanced == true`、`instSrv != nullptr`；像素 `diff == 0 / 65536` |
| **Case 7** | 缺字段保守拆批（`fbw=0` 或 `tme=1 && texW=0` → `keyComplete=0`） | `key.keyComplete == 0`、`CanMerge == false`、`incompleteKeySplits >= 1` |
| **Case 8** | 溢出与回退：`primCount >= maxPrims` 切批 + 顶点超 `maxRingVerts_(16384)` 触发 `spillVb_` + `PendingSources()` 回退重放 | `spillUploads >= 1`；`PendingSources().size() == primCount`；将 `PendingSources()` 逐个回放给基线路径，结果 `diff == 0 / 65536` |

### 最小后端 / 设备桩接口与数据构造要求
- **无窗口设备桩**：复用 `GSDx11Device::Initialize()` 内部 `D3D11CreateDevice`（不创建 `IDXGISwapChain` / `HWND`），直接跑在 HD4400 真机硬件上；仅当显式传入 `--allow-warp` 时允许回退 `D3D_DRIVER_TYPE_WARP` 用于无 GPU CI，默认硬件失败即返回非零退出码。
- **最小 VRAM 与纹理构造**：分配 4MB 主机 `std::vector<uint8_t>(4u * 1024u * 1024u, 0u)`，用确定性 LCG 填充 64×64 CT32 纹理与 256 项 CSM1 CLUT（不依赖任何游戏资产、特定 VRAM 魔数地址或硬编码尺寸），通过 `GSContext` 指定 `fbp=0`、`fbw=4`（256px）、`fpsm=CT32`、`scissor=[0,255]×[0,255]`。
- **配置与开关要求**：自检通过构造独立 `GSDx11Config` 实例分别跑基线（`useBatcherV2=false, sameStateBatching=false`）、V2（`useBatcherV2=true`）和强制回退（清空/回放 `PendingSources()`），不修改进程全局默认配置（默认仍为保守关闭）。

### 完整自检源文件

=== FILE: dx11_work/03_impl/smoke/dx11_batcher_v2_selfcheck.cpp ===
```cpp
// File: dx11_work/03_impl/smoke/dx11_batcher_v2_selfcheck.cpp
// 无窗口离屏真机对照自检：验证 GSDx11BatcherV2 状态键、合批/拆批边界、溢出回退，
// 以及三条绘制路径（基线直绘 / V2 合批 / PendingSources 回退）在 256x256 CT32 下的像素一致性（diff == 0 / 65536）。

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
#include <string>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kFbWidth = 256u;
constexpr uint32_t kFbHeight = 256u;
constexpr uint32_t kTotalPixels = kFbWidth * kFbHeight; // 65536

// 最小无窗口上下文构造器：不硬编码游戏资产，使用参数化 FBP/TBP/CBP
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
    gs.zbuf.zmask = 1u;            // 按 DX11 eval 口径：zmask=1 表示屏蔽 Z 写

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

// 构造测试帧的合成图元序列：覆盖 Solid / Sprite / Textured CT32 / T8+CLUT / ABE / 多 FBP 切换
std::vector<GSPrimitiveBatch> BuildSyntheticFrameSequence()
{
    std::vector<GSPrimitiveBatch> seq;
    seq.reserve(32u);

    // 1) 4 个非重叠 Solid 三角形（应合批）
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

    // 2) 4 个非重叠 2 顶点 Sprite（走静态 Sprite IB 路径）
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        GSPrimitiveBatch b = MakeBaseBatch(GS_PRIM_SPRITE, 0u, false, false, 0u, 0u, 0u);
        const float ox = 8.0f + static_cast<float>(i) * 52.0f;
        b.vertexCount = 2u;
        b.vertices[0] = MakeVert(ox, 52.0f, 120.0, 0u, 0u, 0u, 0x80u, 0, 0);
        b.vertices[1] = MakeVert(ox + 42.0f, 88.0f, 120.0, static_cast<uint8_t>(50u + i * 45u), 160u, 210u, 0x80u, 0, 0);
        seq.push_back(b);
    }

    // 3) 2 个 Textured CT32 Sprite（tbp0=2048 blocks）
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        GSPrimitiveBatch b = MakeBaseBatch(GS_PRIM_SPRITE, 0u, true, false, 2048u, 0u, 0u);
        const float ox = 8.0f + static_cast<float>(i) * 72.0f;
        b.vertexCount = 2u;
        b.vertices[0] = MakeVert(ox, 100.0f, 140.0, 0x80u, 0x80u, 0x80u, 0x80u, 0, 0);
        b.vertices[1] = MakeVert(ox + 64.0f, 164.0f, 140.0, 0x80u, 0x80u, 0x80u, 0x80u, 64, 64);
        seq.push_back(b);
    }

    // 4) 2 个 T8+CLUT Sprite，分别指向不同 CBP（验证跨 CLUT 绝不合批）
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        GSPrimitiveBatch b = MakeBaseBatch(GS_PRIM_SPRITE, 0u, true, false, 3072u, 4096u + i * 32u, 0x13u /* PSMT8 */);
        const float ox = 152.0f + static_cast<float>(i) * 48.0f;
        b.vertexCount = 2u;
        b.vertices[0] = MakeVert(ox, 100.0f, 150.0, 0x80u, 0x80u, 0x80u, 0x80u, 0, 0);
        b.vertices[1] = MakeVert(ox + 44.0f, 144.0f, 150.0, 0x80u, 0x80u, 0x80u, 0x80u, 64, 64);
        seq.push_back(b);
    }

    // 5) 2 个重叠 ABE 半透明三角形（触发 UAV 重叠拆批并校验混合结果一致）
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

// 用确定性样式初始化纹理与 CLUT 区域（避免任何游戏特化）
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
            backend.WriteVram(0u /* CT32 */, 2048u, 1u, x, y, rgba);
            backend.WriteVram(0x13u /* PSMT8 */, 3072u, 1u, x, y, (x + y * 3u) & 0xFFu);
        }
    }
    // 写入两组不同 CLUT，区分跨 CLUT 渲染结果
    for (uint32_t i = 0u; i < 256u; ++i)
    {
        const uint32_t c0 = (i & 0xFFu) | (((255u - i) & 0xFFu) << 8u) | (0x40u << 16u) | (0x80u << 24u);
        const uint32_t c1 = (0x40u) | ((i & 0xFFu) << 8u) | (((255u - i) & 0xFFu) << 16u) | (0x80u << 24u);
        backend.WriteVram(0u, 4096u, 1u, i & 15u, i >> 4u, c0);
        backend.WriteVram(0u, 4128u, 1u, i & 15u, i >> 4u, c1);
    }
}

// 阶段 1：直接针对 GSDx11BatcherV2 做无窗口真机单元自检（合批/拆批/溢出/UAV 实例化/回退）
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

    // 1.1 缺字段保守拆批（fbw=0 => keyComplete=0）
    {
        GSPrimitiveBatch bad = MakeBaseBatch(GS_PRIM_TRIANGLE, 0u, false, false, 0u, 0u, 0u);
        bad.state.context.frame.fbw = 0u;
        bad.vertexCount = 3u;
        const GSDx11BatchKey badKey = GSDx11BatcherV2::BuildBatchKey(bad, bm, 0u, 0u, 0ull);
        if (badKey.keyComplete != 0u)
        {
            std::fprintf(stderr, "[FAIL] Case 7: expected keyComplete==0 for fbw==0\n");
            return false;
        }
        GSPrimitiveBatch good = MakeBaseBatch(GS_PRIM_TRIANGLE, 0u, false, false, 0u, 0u, 0u);
        good.vertexCount = 3u;
        const GSDx11BatchKey goodKey = GSDx11BatcherV2::BuildBatchKey(good, bm, 0u, 0u, 0ull);
        batcher.Append(good, goodKey, bm, ComputeBox(good));
        if (batcher.CanMerge(bad, badKey, ComputeBox(bad), true))
        {
            std::fprintf(stderr, "[FAIL] Case 7: incomplete key must not merge\n");
            return false;
        }
        if (batcher.Stats().incompleteKeySplits == 0u)
        {
            std::fprintf(stderr, "[FAIL] Case 7: expected incompleteKeySplits > 0\n");
            return false;
        }
        batcher.ClearPending();
    }

    // 1.2 跨 CLUT 槽号/Epoch 强拆检查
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
            std::fprintf(stderr, "[FAIL] Case 4: cross-CLUT slot/epoch merge must be rejected\n");
            return false;
        }
        batcher.ClearPending();
    }

    // 1.3 UAV 重叠 bbox 拆批检查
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
        if (batcher.CanMerge(b, k, ComputeBox(b), false))
        {
            std::fprintf(stderr, "[FAIL] Case 5: overlapping UAV bbox must split when allowUavOverlap=false\n");
            return false;
        }
        if (!batcher.CanMerge(b, k, ComputeBox(b), true))
        {
            std::fprintf(stderr, "[FAIL] Case 5: overlapping bbox should merge when allowUavOverlap=true\n");
            return false;
        }
        batcher.ClearPending();
    }

    // 1.4 静态 Sprite IB 提交与计数校验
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
        if (batcher.PendingSources().size() != 2u)
        {
            std::fprintf(stderr, "[FAIL] Case 8: PendingSources size mismatch for fallback replay\n");
            return false;
        }
        batcher.ClearPending();
    }

    // 1.5 UAV Instancing 提交校验（FL >= 10_0）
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

    // 1.6 顶点超 maxRingVerts_(16384) 触发 spillVb_ 溢出校验（关闭 UAV Instancing 以走 VB 上传）
    {
        GSDx11Config spillCfg = cfg;
        spillCfg.useBatcherV2MaxPrims = 1024u;
        spillCfg.useBatcherV2UavInst = false;
        GSDx11BatcherV2 spillBatcher;
        if (!spillBatcher.Initialize(device, spillCfg))
        {
            std::fprintf(stderr, "[FAIL] Case 8: spillBatcher init failed\n");
            return false;
        }

        // 每个 64 顶点 TriStrip 产生 62*3=186 顶点；95 个即 > 16384 顶点，必触发 spillUploads
        GSPrimitiveBatch strip = MakeBaseBatch(GS_PRIM_TRISTRIP, 0u, false, false, 0u, 0u, 0u);
        strip.vertexCount = 64u;
        for (uint32_t v = 0u; v < 64u; ++v)
        {
            strip.vertices[v] = MakeVert(static_cast<float>(v), (v & 1u) ? 10.0f : 0.0f, 1.0, 
WebChannel 会话已建立并关闭 (SID=WWRkjI...EN_g)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_de24473e32f11f94 requestId=r_93d2924b867c6dcf responseId=rc_2b6768d189535845
生成遥测: 出 6.4K tok · 解码 66.3 t/s (峰值 503) · 端到端 35.1 t/s · 首字 58.5s · 总 180.3s

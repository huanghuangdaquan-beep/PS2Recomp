// round5-fix DX11 渲染级逐像素对比自检（独立于 runtime 构建，直构后端）。
// R6-D2/D3：拆分 edgeDiff(cpuOnly+dxOnly) 与 colorDiff(bothDiffColor) 并单记 firstColorDiff；
//           补齐 G_Solid_CT16 / H_Solid_CT16S / I_Z32_WriteTest 用例。
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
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
// Z32 独立页基址（放在 4x8=32 页颜色缓冲之后，避免与 FBP=0 混叠）
constexpr uint32_t kZbp = 32u;
constexpr uint32_t kBg = 0xFF604020u;

constexpr uint32_t PackBg16(uint32_t rgba) noexcept
{
    const uint32_t r5 = ((rgba >> 0u) & 0xFFu) >> 3u;
    const uint32_t g5 = ((rgba >> 8u) & 0xFFu) >> 3u;
    const uint32_t b5 = ((rgba >> 16u) & 0xFFu) >> 3u;
    const uint32_t a1 = (((rgba >> 24u) & 0xFFu) >= 0x80u) ? 1u : 0u;
    return r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
}

uint32_t ExpectedBgForPsm(uint8_t psm) noexcept
{
    if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) return PackBg16(kBg);
    if (psm == GS_PSM_CT24) return kBg & 0x00FFFFFFu;
    return kBg;
}

uint32_t ReadVramByPsm(uint8_t *vram, uint8_t psm, uint32_t bpBlocks, uint32_t bw, uint32_t x, uint32_t y) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:  return GSMem::ReadCT32(vram, bpBlocks, bw, x, y);
    case GS_PSM_CT24:  return GSMem::ReadCT24(vram, bpBlocks, bw, x, y) & 0x00FFFFFFu;
    case GS_PSM_CT16:  return GSMem::ReadCT16(vram, bpBlocks, bw, x, y) & 0xFFFFu;
    case GS_PSM_CT16S: return GSMem::ReadCT16S(vram, bpBlocks, bw, x, y) & 0xFFFFu;
    case GS_PSM_Z32:   return GSMem::ReadZ32(vram, bpBlocks, bw, x, y);
    case GS_PSM_Z24:   return GSMem::ReadZ24(vram, bpBlocks, bw, x, y) & 0x00FFFFFFu;
    default:           return 0u;
    }
}

uint32_t MaskValueForPsm(uint8_t psm, uint32_t val) noexcept
{
    if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) return val & 0xFFFFu;
    if (psm == GS_PSM_CT24 || psm == GS_PSM_Z24) return val & 0x00FFFFFFu;
    return val;
}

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

GSPresentationRequest MakeRequest(uint8_t psm) noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull;
    req.display1 = (static_cast<uint64_t>(kWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(psm) & 0x1Full) << 15u);
    GSFrameReg src{};
    src.fbp = kFbp;
    src.fbw = kFbw;
    src.psm = psm;
    src.fbmsk = 0u;
    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = kFbp;
    req.contextFrames[0] = src;
    return req;
}

struct Bbox
{
    int32_t minX = INT32_MAX, minY = INT32_MAX, maxX = INT32_MIN, maxY = INT32_MIN;
    uint32_t count = 0u;
    void Add(int32_t x, int32_t y) noexcept
    {
        minX = std::min(minX, x); minY = std::min(minY, y);
        maxX = std::max(maxX, x); maxY = std::max(maxY, y);
        ++count;
    }
};

struct CompareResult
{
    uint64_t total = 0u;
    uint64_t diff = 0u;
    uint64_t edgeDiff = 0u;      // 边覆盖差 = cpuOnly + dxOnly
    uint64_t colorDiff = 0u;     // 颜色差 = bothDiffColor
    uint64_t zDiff = 0u;         // 深度缓冲差异像素数
    uint32_t firstX = UINT32_MAX, firstY = UINT32_MAX, firstCpu = 0u, firstDx = 0u;
    uint32_t firstColorX = UINT32_MAX, firstColorY = UINT32_MAX, firstColorCpu = 0u, firstColorDx = 0u;
    uint64_t accepted = 0u;
    uint64_t fallback = 0u;
    bool dxActive = false;
    bool dxLost = false;
    uint64_t snapMismatch = 0u;
    Bbox cpuOnly;
    Bbox dxOnly;
    uint64_t bothDiffColor = 0u;
    uint64_t bothSame = 0u;
};

CompareResult CompareCase(const char *tag, const GSPrimitiveBatch &batch, bool checkZ = false)
{
    CompareResult res{};
    const uint8_t fbPsm = static_cast<uint8_t>(batch.state.context.frame.psm & 0x3Fu);
    const uint8_t zPsm = static_cast<uint8_t>(batch.state.context.zbuf.psm & 0x3Fu);
    const uint32_t zbpBlocks = static_cast<uint32_t>(batch.state.context.zbuf.zbp) << 5u;
    const uint32_t bgVal = ExpectedBgForPsm(fbPsm);
    GSPresentationRequest req = MakeRequest(fbPsm);

    std::vector<uint8_t> cpuVram(kVramBytes, 0u);
    GSCpuBackend cpuBackend;
    cpuBackend.Initialize(cpuVram.data(), static_cast<uint32_t>(cpuVram.size()));
    cpuBackend.ClearFramebuffer(batch.state.context, kBg);
    cpuBackend.Submit(batch);
    cpuBackend.Flush();
    cpuBackend.Present(req);

    std::vector<uint8_t> dxVram(kVramBytes, 0u);
    GSDx11Config dxCfg = LoadGSDx11ConfigFromEnv();
    dxCfg.enableTextureSampling = true;
    dxCfg.enableCompare = true;
    dxCfg.asyncPull = false;
    GSDx11Backend dxBackend(dxCfg);
    dxBackend.Initialize(dxVram.data(), static_cast<uint32_t>(dxVram.size()));
    dxBackend.ClearFramebuffer(batch.state.context, kBg);
    dxBackend.Submit(batch);
    dxBackend.Flush();
    dxBackend.Present(req);

    res.dxActive = dxBackend.IsDxReady();
    res.dxLost = dxBackend.IsDeviceLost();
    res.accepted = dxBackend.AcceptedCount();
    res.fallback = dxBackend.FallbackCount();

    std::vector<uint8_t> snap;
    dxBackend.SnapshotVram(snap);

    for (uint32_t y = 0u; y < kHeight; ++y)
    {
        for (uint32_t x = 0u; x < kWidth; ++x)
        {
            ++res.total;
            const uint32_t cpuPx = ReadVramByPsm(cpuVram.data(), fbPsm, kFbpBlocks, kFbw, x, y);
            const uint32_t dxHost = MaskValueForPsm(fbPsm, dxBackend.ReadVram(fbPsm, kFbpBlocks, kFbw, x, y));
            const uint32_t dxSnap = ReadVramByPsm(snap.data(), fbPsm, kFbpBlocks, kFbw, x, y);
            if (dxHost != dxSnap) ++res.snapMismatch;

            const bool cpuNonBg = cpuPx != bgVal;
            const bool dxNonBg = dxHost != bgVal;
            if (cpuNonBg && dxNonBg)
            {
                if (cpuPx == dxHost) ++res.bothSame;
                else
                {
                    ++res.bothDiffColor;
                    ++res.colorDiff;
                    if (res.colorDiff == 1u)
                    {
                        res.firstColorX = x; res.firstColorY = y;
                        res.firstColorCpu = cpuPx; res.firstColorDx = dxHost;
                    }
                }
            }
            else if (cpuNonBg && !dxNonBg) { res.cpuOnly.Add(static_cast<int32_t>(x), static_cast<int32_t>(y)); ++res.edgeDiff; }
            else if (!cpuNonBg && dxNonBg) { res.dxOnly.Add(static_cast<int32_t>(x), static_cast<int32_t>(y)); ++res.edgeDiff; }

            if (cpuPx != dxHost)
            {
                ++res.diff;
                if (res.diff == 1u)
                {
                    res.firstX = x; res.firstY = y;
                    res.firstCpu = cpuPx; res.firstDx = dxHost;
                }
            }

            if (checkZ)
            {
                const uint32_t cpuZ = ReadVramByPsm(cpuVram.data(), zPsm, zbpBlocks, kFbw, x, y);
                const uint32_t dxZ = MaskValueForPsm(zPsm, dxBackend.ReadVram(zPsm, zbpBlocks, kFbw, x, y));
                if (cpuZ != dxZ) ++res.zDiff;
            }
        }
    }

    const bool passed = (res.diff == 0u) && (!checkZ || res.zDiff == 0u);
    std::printf("[dx11-compare] %s: dxActive=%d lost=%d accepted=%llu fallback=%llu diff=%llu/%llu",
                tag, res.dxActive ? 1 : 0, res.dxLost ? 1 : 0,
                static_cast<unsigned long long>(res.accepted),
                static_cast<unsigned long long>(res.fallback),
                static_cast<unsigned long long>(res.diff), static_cast<unsigned long long>(res.total));
    if (res.diff > 0u)
        std::printf(" firstDiff=(%u,%u) cpu=0x%08X dx=0x%08X", res.firstX, res.firstY, res.firstCpu, res.firstDx);
    if (res.colorDiff > 0u)
        std::printf(" firstColorDiff=(%u,%u) cpu=0x%08X dx=0x%08X",
                    res.firstColorX, res.firstColorY, res.firstColorCpu, res.firstColorDx);
    std::printf(" | edgeDiff=%llu colorDiff=%llu cpuOnly=%u dxOnly=%u bothDiffColor=%llu bothSame=%llu snapMismatch=%llu",
                static_cast<unsigned long long>(res.edgeDiff),
                static_cast<unsigned long long>(res.colorDiff),
                res.cpuOnly.count, res.dxOnly.count,
                static_cast<unsigned long long>(res.bothDiffColor),
                static_cast<unsigned long long>(res.bothSame),
                static_cast<unsigned long long>(res.snapMismatch));
    if (checkZ) std::printf(" zDiff=%llu", static_cast<unsigned long long>(res.zDiff));
    if (res.dxOnly.count > 0u)
        std::printf(" dxOnlyBbox=[%d,%d..%d,%d]", res.dxOnly.minX, res.dxOnly.minY, res.dxOnly.maxX, res.dxOnly.maxY);
    if (res.cpuOnly.count > 0u)
        std::printf(" cpuOnlyBbox=[%d,%d..%d,%d]", res.cpuOnly.minX, res.cpuOnly.minY, res.cpuOnly.maxX, res.cpuOnly.maxY);
    std::printf(" -> %s\n", passed ? "PASS" : "DIFF");
    std::fflush(stdout);
    return res;
}

GSPrimitiveBatch MakeTexturedBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u; gs.tex0.tbw = 4u; gs.tex0.psm = GS_PSM_CT32;
    gs.tex0.tw = 4u; gs.tex0.th = 4u; gs.tex0.tcc = 0u; gs.tex0.tfx = 0u;
    gs.clamp = 0ull;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].u = static_cast<uint16_t>(64u * i);
        b.vertices[i].v = static_cast<uint16_t>(64u * i);
        b.vertices[i].s = static_cast<float>(i) / 3.0f;
        b.vertices[i].t = static_cast<float>(i) / 3.0f;
    }
    return b;
}

GSPrimitiveBatch MakeClutBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u; gs.tex0.tbw = 4u; gs.tex0.psm = GS_PSM_T8;
    gs.tex0.tw = 4u; gs.tex0.th = 4u; gs.tex0.cbp = 0u; gs.tex0.cpsm = GS_PSM_CT32;
    gs.tex0.csm = 0u; gs.tex0.cld = 1u; gs.tex0.tcc = 0u; gs.tex0.tfx = 0u;
    b.state.texclut.cbw = 4u; b.state.texclut.cou = 0u; b.state.texclut.cov = 0u;
    gs.clamp = 0ull;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].u = static_cast<uint16_t>(64u * i);
        b.vertices[i].v = static_cast<uint16_t>(64u * i);
        b.vertices[i].s = static_cast<float>(i) / 3.0f;
        b.vertices[i].t = static_cast<float>(i) / 3.0f;
    }
    return b;
}

GSPrimitiveBatch MakeAbeBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.abe = true;
    b.state.context.alpha = (0u) | (2u << 2u) | (0u << 4u) | (2u << 6u);
    for (uint32_t i = 0u; i < 3u; ++i) b.vertices[i].a = 200u;
    return b;
}

GSPrimitiveBatch MakeOffsetBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.xyoffset.ofx = 16u;
    b.state.context.xyoffset.ofy = 16u;
    return b;
}

GSPrimitiveBatch MakeZWriteBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.zbuf.zmask = false;
    return b;
}

// Case G：CT16 纯色三角（fbmsk 低 3 位无效位 0x00070707，验证 EffectiveFbMask 放行与 AddrC16Swizzle）
GSPrimitiveBatch MakeCt16Batch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.frame.psm = GS_PSM_CT16;
    b.state.context.frame.fbmsk = 0x00070707u;
    return b;
}

// Case H：CT16S 纯色三角（验证 BlockTableC16S 与 16 位原子半字写回）
GSPrimitiveBatch MakeCt16SBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.frame.psm = GS_PSM_CT16S;
    b.state.context.frame.fbmsk = 0u;
    return b;
}

// Case I：Z32 独立页深度比对（当前 B1 门控下回退 CPU，开放 Z 写后直测 AddrZ32Swizzle）
GSPrimitiveBatch MakeZ32SwizzleBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.zbuf.zbp = kZbp;
    b.state.context.zbuf.psm = GS_PSM_Z32;
    b.state.context.zbuf.zmask = false;
    b.vertices[0].z = 1048576.0;
    b.vertices[1].z = 2097152.0;
    b.vertices[2].z = 3145728.0;
    return b;
}
} // namespace

int main()
{
    const CompareResult a = CompareCase("A_Solid", MakeBaseTriangle());
    const CompareResult b = CompareCase("B_Textured_CT32", MakeTexturedBatch());
    const CompareResult c = CompareCase("C_T8_CLUT", MakeClutBatch());
    const CompareResult d = CompareCase("D_ABE", MakeAbeBatch());
    const CompareResult e = CompareCase("E_xyOffset", MakeOffsetBatch());
    const CompareResult f = CompareCase("F_ZWrite", MakeZWriteBatch());
    const CompareResult g = CompareCase("G_Solid_CT16", MakeCt16Batch());
    const CompareResult h = CompareCase("H_Solid_CT16S", MakeCt16SBatch());
    const CompareResult i = CompareCase("I_Z32_WriteTest", MakeZ32SwizzleBatch(), true);

    const uint64_t gpuAccepted = a.accepted + b.accepted + c.accepted + d.accepted +
                                 e.accepted + f.accepted + g.accepted + h.accepted + i.accepted;
    const bool allPass = (a.diff == 0u) && (b.diff == 0u) && (c.diff == 0u) &&
                         (d.diff == 0u) && (e.diff == 0u) && (f.diff == 0u) &&
                         (g.diff == 0u) && (h.diff == 0u) && (i.diff == 0u && i.zDiff == 0u);

    std::printf("[dx11-compare] STATUS: %s gpuAccepted=%llu\n", allPass ? "PASS" : "DIFF",
                static_cast<unsigned long long>(gpuAccepted));
    std::fflush(stdout);
    if (gpuAccepted == 0u) return 3;
    return allPass ? 0 : 4;
}
```

---

### 5. 收尾：CPU 端逐位对照 Oracle 清单与 ④ 准入白名单 / `fbmsk` 现状核对

#### CPU 端逐位对照 Oracle 清单
- `ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp`：
  - `GSMem::InitLookupTables()`（177–194 行）：构建 `PageTableC32/Z32/C16/C16S/Z16/Z16S/P8/P4`。
  - `GSMem::ReadTexture(TexturePageCache&, const u8*, u32 psm, u32 bp, u32 bw, u32 x, u32 y)`（196–229 行）：纹理采样总入口。
  - `GSMem::TargetPixelOffset(u32 psm)`（352–375 行）：返回 `PixelOffsetFn`（签名 `u32(u32 bp, u32 bw, u32 x, u32 y)`），覆盖 `C32/C24/C16/C16S/Z32/Z24/Z16/Z16S`，可直接与 HLSL `Addr*Swizzle` 做 4MiB 字节偏移逐位比对。
  - `GSMem::ReadCT32/WriteCT32`、`ReadCT24/WriteCT24`、`ReadCT16/WriteCT16`、`ReadCT16S/WriteCT16S`、`ReadZ32/WriteZ32`、`ReadZ24/WriteZ24`、`ReadZ16/WriteZ16`、`ReadZ16S/WriteZ16S`（377–510 行）：逐像素 VRAM 读写 Oracle。
- `ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h`：
  - `GSPSMCT32::addrPSMCT32(uint32_t block, uint32_t width, uint32_t x, uint32_t y)`（29–39 行）：CT32/CT24 纯算术字节偏移 Oracle。
- `ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h`：
  - `GSPSMCT16::addrPSMCT16Like`、`addrPSMCT16`、`addrPSMCT16S`、`addrPSMZ16`、`addrPSMZ16S`（58–94 行）：16 位颜色/深度纯算术字节偏移 Oracle。
- `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`：
  - `GSCpuBackend::Submit` / `ClearFramebuffer` / `ReadVram` / `WriteVram`：端到端光栅化、纹理采样、混合与写回 Oracle。

#### ④ `gs_dx11_eval.cpp` 准入白名单、`fbmsk` 掩码口径与当前地址错位组合
- **白名单现状**：
  - `IsSupportedFbPsm`（26–30 行）：`M1Uav` 放行 `CT32 / CT24 / CT16 / CT16S`；`HwRtExperimental` 仅放行 `CT32`。
  - `IsSupportedZPsm`（32–35 行）：放行 `Z32 / Z24`；`Z16 / Z16S` 拒绝（`ZPsm`）。
  - `IsSupportedTexPsm`（37–46 行）：放行 `CT32 / CT24 / CT16 / CT16S` 及索引族（索引族另受 `enableClutSample` 门控）。
  - `EffectiveFbMask`（66–71 行）：`CT32` 全 32 位；`CT24` 掩 `0x00FFFFFFu`；`CT16 / CT16S` 掩 `0x80F8F8F8u`（低位丢弃 bit 允许非零，仍可准入）。
- **当前即便准入也会地址错位的组合**：
  1. **`M1Uav` + `frame.psm = CT16 / CT16S`**（`fbmsk & 0x80F8F8F8u == 0`、`zmask=1`、`ztst=1`）：**现已放行**，在 `PS2X_DX11_SWIZZLE_C16=0` 时走 `AddrLinearBytes`，颜色读写地址全盘错位。
  2. **`M1Uav` + `tme=1` + 非索引 `CT32 / CT24 / CT16 / CT16S`**（`enableTextureSampling=true`）：**现已放行**，在 `PS2X_DX11_TEX_MIRROR_LAYOUT=0` 时镜像布局与 `SampleLevel` 归一化坐标错位。
  3. **`M1Uav` + `zbuf.psm = Z32 / Z24`**：当前被 B1 门控（`!gs.zbuf.zmask || test.ztst != 1u` 拒绝）遮蔽未触发写错；**后续一旦放开只读 Z 测试或 Z 写回**，在 `PS2X_DX11_SWIZZLE_Z32=0` 时 `AddrLinearBytes` 会立即导致 Z 读写地址错位。
WebChannel 会话已建立并关闭 (SID=1JzQZU...9w9w)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_13d6846aea8df2a6 requestId=r_d7c0e97a2df409d7 responseId=rc_7666043a78c7b4a6
生成遥测: 出 19.3K tok · 解码 150.8 t/s (峰值 479) · 端到端 125.5 t/s · 首字 19.4s · 总 153.6s
# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Round11 Q5 · CT16 / CT16S 默认关残留 DIFF：HEAD linear 占位还是自检期望错误？

## 实测与目标

DX11 compare 自检（`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp`，最新日志 `round10_reg_dx11_compare_selfcheck.txt`）：
- `G_CT16` colorDiff=**1154**；
- `H_CT16S` edgeDiff=**1198**；
- 运行时 `PS2X_GS_SWIZZLE_C16=0`、`PS2X_DX11_Z32_DEPTH=0`（Z32/特殊 swizzle 均关，走默认路径）。

需要给出**归因证明或最小修复**，并明确这是：
1. HEAD DX11 对 CT16/CT16S 仍使用 linear/未实现占位（纹理上传、页布局、swizzle、CLUT/CSA 或颜色转换不一致）；
2. 还是自检用例的几何/像素/期望值/格式字节序/行 stride 设定与真实 PS2 语义不符；
3. 或是默认关开关没有真正隔离某条已实现但未经真机验证的路径（若如此，应保持默认关并给出关闭后的可复现差异/降级结论，而不是强行改期望值）。

## 必须回答

1. 对照 CPU 后端与 `ps2_gs_psmct16.h`：CT16（16-bit color，RGBA5551/RGB565 等以实际 PSM 定义为准）与 CT16S 的存储格式、页/列/行 swizzle、字节序、alpha/color mask、depth/framebuffer 与纹理采样差异；给精确 file:line、公式和与实测像素分布（1154/1198 个差异）的对应推断。
2. 定位 DX11 路径：`gs_dx11_eval.cpp`、`gs_dx11_vram.cpp`、`gs_dx11_non_indexed_tex.{h,cpp}`、HLSL（`gs_v2_*`/`gs_uav_*`）、`gs_dx11_clut_state.cpp`、`gs_dx11_config.*` 中是否存在 CT16 专用格式/转换；说明当前 D3D 格式（如 DXGI_FORMAT_B5G6R5_UNORM/B5G5R5A1_UNORM）、CPU 期望格式与 PS2 位域是否一致。
3. 若为实现缺陷：给**增量**函数级补丁/完整文件；新行为默认 0 开关（env+字段+默认值+读取落点），失败或不支持时回退 CPU 精确路径；不改变其他 PSM 与 Z32/CLUT 既有行为。
4. 若为自检用例错误：给测试增量（修正数据生成、期望、stride、裁剪/坐标、字节序或 flush/sync），但**不得通过把阈值放大或删除断言制造 PASS**；若差异源于真机未确认的硬件行为，给“待真机/PS2 参考数据”的明确标记与最小复现 dump（前 N 个差异像素、坐标、CPU/DX 解码值、帧尺寸）。
5. 给编译/运行命令、环境变量矩阵（默认、`PS2X_GS_SWIZZLE_C16=1` 若仍存在、相关 Z32/edge/CLUT 开关）、预期数字与未完成项。

## 前情

round10 已处理 CT32/Z32/F_ZWrite/CLUT 与 DX11 compare 回归；本轮日志仍是 CT16/CT16S 残留。若 round10 抽取补丁中已有 CT16 相关修改，请在复核当前 HEAD 后去重；没有合入的补丁需标注“未验证/可能过时”，不得视为已修复。

## 子代理1 审计补充（最新裁决方向）

- 默认关时：GPU DX11 路径对 C16/CT16 走 **linear 地址占位**，而 CPU 后端按 **GSMem swizzle** 访问；同时 DX11 eval 可能没有显式的 C16 不支持/拒绝门，导致“被接收但布局错误”的脏 diff。请优先核实这一因果链。
- 建议新增明确的 `enableSwizzleC16`（或与现有 C16 swizzle 开关同名的配置项；以 HEAD 实际字段为准）与**拒绝原因/回退计数**：默认关时 G/H 用例在 DX11 侧显式回退 CPU 精确路径（并在日志/统计中标记 `unsupportedC16Layout` 或等价原因），不得静默用 linear 布局参与像素比较。
- **不应默认开启 C16 swizzle，也不应修改 CT16/CT16S 断言或阈值**；若要实现 GPU swizzle，需要独立开关、逐像素等价测试和真机复核。当前轮次的保守目标是：默认关行为可解释、CPU 回退计数正确、比较结果不再把“未实现的 GPU 布局”误报为渲染器 bug；若实测证明 CPU 基准自身错误，再按证据给测试修正。

## 嵌入源码


----- FILE: dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp -----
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

struct ZPix
{
    uint32_t x = 0u, y = 0u;
    uint32_t cpuZ = 0u, dxZ = 0u;
    bool inBbox = false;
};

struct CompareResult
{
    uint64_t total = 0u;
    uint64_t diff = 0u;
    uint64_t edgeDiff = 0u;      // 边覆盖差 = cpuOnly + dxOnly
    uint64_t colorDiff = 0u;     // 颜色差 = bothDiffColor
    uint64_t zDiff = 0u;         // 深度缓冲差异像素数
    std::vector<ZPix> zPix;     // zDiff 明细（最多 16 条）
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
                if (cpuZ != dxZ)
                {
                    ++res.zDiff;
                    const bool inBbox = (x >= 100u && x <= 140u && y >= 100u && y <= 140u);
                    if (res.zPix.size() < 16u)
                        res.zPix.push_back(ZPix{x, y, cpuZ, dxZ, inBbox});
                }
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
    if (checkZ)
    {
        std::printf(" zDiff=%llu", static_cast<unsigned long long>(res.zDiff));
        for (const ZPix &p : res.zPix)
            std::printf("\n    Zpix=(%u,%u) cpuZ=0x%08X dxZ=0x%08X inBbox=%s",
                        p.x, p.y, p.cpuZ, p.dxZ, p.inBbox ? "yes" : "no");
    }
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

----- END FILE -----


----- FILE: dx11_work/03_impl/round10_reg_dx11_compare_selfcheck.txt -----
[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=253/65536 firstDiff=(138,102) cpu=0xFF3C3CFF dx=0xFF604020 | edgeDiff=253 colorDiff=0 cpuOnly=253 dxOnly=0 bothDiffColor=0 bothSame=547 snapMismatch=0 cpuOnlyBbox=[114,102..138,138] -> DIFF
[gs:prim] idx=1 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x0 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] B_Textured_CT32: dxActive=1 lost=0 accepted=1 fallback=0 diff=800/65536 firstDiff=(100,100) cpu=0xFF2D1E3F dx=0xFF000000 firstColorDiff=(100,100) cpu=0xFF2D1E3F dx=0xFF000000 | edgeDiff=253 colorDiff=547 cpuOnly=253 dxOnly=0 bothDiffColor=547 bothSame=0 snapMismatch=0 cpuOnlyBbox=[114,102..138,138] -> DIFF
[gs:prim] idx=2 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x13 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=4 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=3 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x13 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=4 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] C_T8_CLUT: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 | edgeDiff=0 colorDiff=0 cpuOnly=0 dxOnly=0 bothDiffColor=0 bothSame=800 snapMismatch=0 -> PASS
[gs:prim] idx=4 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[gs:prim] idx=5 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[dx11-compare] D_ABE: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 | edgeDiff=0 colorDiff=0 cpuOnly=0 dxOnly=0 bothDiffColor=0 bothSame=800 snapMismatch=0 -> PASS
[gs:prim] idx=6 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=7 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] E_xyOffset: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 | edgeDiff=0 colorDiff=0 cpuOnly=0 dxOnly=0 bothDiffColor=0 bothSame=800 snapMismatch=0 -> PASS
[gs:prim] idx=8 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=9 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] F_ZWrite: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 | edgeDiff=0 colorDiff=0 cpuOnly=0 dxOnly=0 bothDiffColor=0 bothSame=1600 snapMismatch=0 -> PASS
[gs:prim] idx=10 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x2 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] G_Solid_CT16: dxActive=1 lost=0 accepted=1 fallback=0 diff=1126/65536 firstDiff=(162,70) cpu=0x0000B000 dx=0x00009CFF firstColorDiff=(162,70) cpu=0x0000B000 dx=0x00009CFF | edgeDiff=0 colorDiff=1126 cpuOnly=0 dxOnly=0 bothDiffColor=1126 bothSame=64410 snapMismatch=0 -> DIFF
[gs:prim] idx=11 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0xa tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] H_Solid_CT16S: dxActive=1 lost=0 accepted=1 fallback=0 diff=1168/65536 firstDiff=(162,70) cpu=0x0000B104 dx=0x00009CFF | edgeDiff=1168 colorDiff=0 cpuOnly=795 dxOnly=373 bothDiffColor=0 bothSame=5 snapMismatch=0 dxOnlyBbox=[128,70..191,121] cpuOnlyBbox=[100,100..139,138] -> DIFF
[gs:prim] idx=12 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=13 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] I_Z32_WriteTest: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 | edgeDiff=0 colorDiff=0 cpuOnly=0 dxOnly=0 bothDiffColor=0 bothSame=800 snapMismatch=0 zDiff=0 -> PASS
[dx11-compare] STATUS: DIFF gpuAccepted=4

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h -----
#ifndef PS2_GS_PSMCT16_H
#define PS2_GS_PSMCT16_H

#include <cstdint>

namespace GSPSMCT16
{

    static constexpr uint8_t blockTable16[8][4] = {
        {0, 2, 8, 10},
        {1, 3, 9, 11},
        {4, 6, 12, 14},
        {5, 7, 13, 15},
        {16, 18, 24, 26},
        {17, 19, 25, 27},
        {20, 22, 28, 30},
        {21, 23, 29, 31},
    };

    static constexpr uint8_t blockTable16S[8][4] = {
        {0, 2, 16, 18},
        {1, 3, 17, 19},
        {8, 10, 24, 26},
        {9, 11, 25, 27},
        {4, 6, 20, 22},
        {5, 7, 21, 23},
        {12, 14, 28, 30},
        {13, 15, 29, 31},
    };

    static constexpr uint8_t blockTableZ16[8][4] = {
        {24, 26, 16, 18},
        {25, 27, 17, 19},
        {28, 30, 20, 22},
        {29, 31, 21, 23},
        {8, 10, 0, 2},
        {9, 11, 1, 3},
        {12, 14, 4, 6},
        {13, 15, 5, 7},
    };

    static constexpr uint8_t blockTableZ16S[8][4] = {
        {24, 26, 8, 10},
        {25, 27, 9, 11},
        {16, 18, 0, 2},
        {17, 19, 1, 3},
        {28, 30, 12, 14},
        {29, 31, 13, 15},
        {20, 22, 4, 6},
        {21, 23, 5, 7},
    };

    static constexpr uint8_t columnTable16[2][16] = {
        {0, 2, 8, 10, 16, 18, 24, 26, 1, 3, 9, 11, 17, 19, 25, 27},
        {4, 6, 12, 14, 20, 22, 28, 30, 5, 7, 13, 15, 21, 23, 29, 31},
    };

    inline uint32_t addrPSMCT16Like(uint32_t block,
                                    uint32_t width,
                                    uint32_t x,
                                    uint32_t y,
                                    const uint8_t (&blockTable)[8][4])
    {
        const uint32_t pagesPerRow = (width != 0u) ? width : 1u;
        const uint32_t page = (block >> 5u) + (y >> 6u) * pagesPerRow + (x >> 6u);
        const uint32_t blockId = (block & 0x1Fu) + blockTable[(y >> 3u) & 0x7u][(x >> 4u) & 0x3u];
        const uint32_t pageOffset = (blockId >> 5u) << 13u;
        const uint32_t localBlock = blockId & 0x1Fu;
        const uint32_t columnOffset = ((y >> 1u) & 0x3u) * 64u;
        return (page << 13u) + pageOffset + localBlock * 256u + columnOffset +
               static_cast<uint32_t>(columnTable16[y & 0x1u][x & 0x0Fu]) * 2u;
    }

    inline uint32_t addrPSMCT16(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTable16);
    }

    inline uint32_t addrPSMCT16S(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTable16S);
    }

    inline uint32_t addrPSMZ16(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTableZ16);
    }

    inline uint32_t addrPSMZ16S(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTableZ16S);
    }

}

#endif

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_memory.h -----
#pragma once

#include <cstdint>
#include <cstring>
#include <type_traits>
#include <array>
#include <span>

#include "types.h"
#include "runtime/gs/gs_texture_page_cache.h"

namespace GSMem
{
	constexpr usz MEMORY_SIZE = 4_mb;
	constexpr usz GS_PAGE_SIZE = TexturePageCache::kPageSize;

	// these are all the same regardless of storage mode
	constexpr usz BLOCKS_PER_PAGE = 32;
	constexpr usz COLUMNS_PER_BLOCK = 4;

	// note:
	// there are others (FFX uses 0x11 as an alias for CT24)
	// these are just the official ones
	enum class PixelStorageMode
	{
		C32 = 0x00, // 32 bit color
		C24 = 0x01, // 24 bit color
		C16 = 0x02, // 16 bit color
		C16S = 0x0A, // 16 bit color (32 bit compatible memory layout)
		P8 = 0x13, // 8 bit index
		P4 = 0x14, // 4 bit index
		P8H = 0x1B, // 8 bit index (stored in upper 8 bits of 32 bit)
		P4HL = 0x24, // 4 bit index (stored in low nibble of upper 8 bits of 32 bit)
		P4HH = 0x2C, // 4 bit index (stored in high nibble of upper 8 bits of 32 bit)
		Z32 = 0x30, // 32 bit depth
		Z24 = 0x31, // 24 bit depth
		Z16 = 0x32, // 16 bit depth
		Z16S = 0x3A, // 16 bit depth (32 bit compatible memory layout)
		Max = 0x3F // 6 bits of values
	};


	inline constexpr PixelStorageMode C32 = PixelStorageMode::C32;
	inline constexpr PixelStorageMode C24 = PixelStorageMode::C24;
	inline constexpr PixelStorageMode C16 = PixelStorageMode::C16;
	inline constexpr PixelStorageMode C16S = PixelStorageMode::C16S;
	inline constexpr PixelStorageMode P8 = PixelStorageMode::P8;
	inline constexpr PixelStorageMode P4 = PixelStorageMode::P4;
	inline constexpr PixelStorageMode P8H = PixelStorageMode::P8H;
	inline constexpr PixelStorageMode P4HL = PixelStorageMode::P4HL;
	inline constexpr PixelStorageMode P4HH = PixelStorageMode::P4HH;
	inline constexpr PixelStorageMode Z32 = PixelStorageMode::Z32;
	inline constexpr PixelStorageMode Z24 = PixelStorageMode::Z24;
	inline constexpr PixelStorageMode Z16 = PixelStorageMode::Z16;
	inline constexpr PixelStorageMode Z16S = PixelStorageMode::Z16S;

	struct Extent2D
	{
		u32 x{ 0 };
		u32 y{ 0 };
	};

	template<typename T, usz Width, usz Height>
	using LookupTable = std::array<std::array<T, Width>, Height>;

	constexpr bool IsValidPsm(PixelStorageMode psm)
	{
		switch (psm)
		{
		case C32:
		case Z32:
		case C24:
		case Z24:
		case C16:
		case C16S:
		case Z16:
		case Z16S:
		case P8:
		case P8H:
		case P4:
		case P4HH:
		case P4HL:
			return true;
		}

		return false;
	}

	// Bits per pixel in unpacked format (GS memory)
	constexpr usz UnpackedBitWidth(PixelStorageMode psm)
	{
		switch (psm)
		{
		case C32:
		case Z32:
		case C24:
		case Z24:
		case P8H:  // unpacked to alpha of 32
		case P4HH: // unpacked to alpha of 32
		case P4HL: // unpacked to alpha of 32
			return 32;
		case C16:
		case C16S:
		case Z16:
		case Z16S:
			return 16;
		case P8:
			return 8;
		case P4:
			return 4;
		}

		return 32;
	}

	// bits per pixel (packed width)
	constexpr usz BitsPerPixel(PixelStorageMode psm)
	{
		switch (psm)
		{
		case C32:
		case Z32:
			return 32;
		case C24:
		case Z24:
			return 24;
		case C16:
		case C16S:
		case Z16:
		case Z16S:
			return 16;
		case P8:
		case P8H:
			return 8;
		case P4:
		case P4HH:
		case P4HL:
			return 4;
		default:
			break;
		}

		return 32;
	}

	constexpr bool IsDepth(PixelStorageMode psm)
	{
		switch (psm)
		{
		case Z16:
		case Z16S:
		case Z24:
		case Z32:
			return true;
		default:
			break;
		}

		return false;
	}

	constexpr bool IsColor(PixelStorageMode psm)
	{
		return !IsDepth(psm);
	}

	constexpr bool IsPaletted(PixelStorageMode psm)
	{
		switch (psm)
		{
		case P8:
		case P8H:
		case P4:
		case P4HL:
		case P4HH:
			return true;
		}

		return false;
	}

	template<usz BitCount>
	struct BitStorageHelper;

	template<>
	struct BitStorageHelper<4>
	{
		using Type = u8;
	};

	template<>
	struct BitStorageHelper<8>
	{
		using Type = u8;
	};

	template<>
	struct BitStorageHelper<16>
	{
		using Type = u16;
	};

	template<>
	struct BitStorageHelper<24>
	{
		using Type = u32;
	};

	template<>
	struct BitStorageHelper<32>
	{
		using Type = u32;
	};

	template<PixelStorageMode psm>
	struct PixelStorageTraits
	{
		// page extent, in units of pixels
		static constexpr Extent2D PageExtent();

		// block size in a page, in units of blocks
		static constexpr Extent2D BlockExtent();

		// column extent in a block, in units of pixels
		static constexpr Extent2D ColumnExtent();

		// block count in a page (always 32 for valid psm)
		static constexpr usz BlocksPerPage();

		// pixel count in a block
		static constexpr usz PixelsPerBlock();

		// pixel count in a page
		static constexpr usz PixelsPerPage();

		using BlockLookupTableT = LookupTable<u8, BlockExtent().x, BlockExtent().y>;
		using ColumnLookupTableT = LookupTable<u16, ColumnExtent().x, ColumnExtent().y>;
		using PageLookupTableT = std::array<LookupTable<u16, PageExtent().x, PageExtent().y>, BlocksPerPage()>;

		// calculates the column offset
		static constexpr usz ColumnId(const ColumnLookupTableT& table, u32 x, u32 y);

		// calculates the block offset
		static constexpr usz BlockId(const BlockLookupTableT& table, u32 x, u32 y);

		// calculates the page offset
		static constexpr usz PageId(u32 base, u32 bw, u32 x, u32 y);

		// sets up the lookup table which precomputes a bunch of math for us
		static constexpr void InitPageLookupTable(PageLookupTableT& table, const BlockLookupTableT& block_table, const ColumnLookupTableT& column_table);

		// gets a pixel address
		static constexpr u32 Address(const PageLookupTableT& table, u32 block, u32 bw, u32 x, u32 y);

		using PackedT = BitStorageHelper<BitsPerPixel(psm)>::Type;
		using UnapckedT = BitStorageHelper<UnpackedBitWidth(psm)>::Type;

		// returns a offset into a 32 bit word (P8H, P4HH, P4HL)
		static constexpr usz BitOffset();

		// writes the pixel
		static constexpr void Write(const PageLookupTableT& table, u8* data, u32 block, u32 bw, u32 x, u32 y, PackedT value);

		// reads the pixel
		static constexpr auto Read(const PageLookupTableT& table, const u8* data, u32 block, u32 bw, u32 x, u32 y, TexturePageCache* cache = nullptr) -> PackedT;

		static_assert(BlocksPerPage() == BLOCKS_PER_PAGE);
		static_assert(IsValidPsm(psm));
	};

	template<PixelStorageMode psm>
	constexpr Extent2D PixelStorageTraits<psm>::PageExtent()
	{
		switch (psm)
		{
		case C32:
		case Z32:
		case C24:
		case Z24:
		case P8H:
		case P4HL:
		case P4HH:
			return { 64, 32 };
		case C16:
		case C16S:
		case Z16:
		case Z16S:
			return { 64, 64 };
		case P8:
			return { 128, 64 };
		case P4:
			return { 128, 128 };
		}
	}

	template<PixelStorageMode psm>
	constexpr Extent2D PixelStorageTraits<psm>::BlockExtent()
	{
		switch (psm)
		{
		case C32:
		case C24:
		case P8H:
		case P4HL:
		case P4HH:
		case Z32:
		case Z24:
		case P8:
			return { 8, 4 };
		case C16:
		case C16S:
		case Z16:
		case Z16S:
		case P4:
			return { 4, 8 };
		default:
			break;
		}

		return { 0, 0 };
	}

	template<PixelStorageMode psm>
	constexpr Extent2D PixelStorageTraits<psm>::ColumnExtent()
	{
		switch (psm)
		{
		case C32:
		case Z32:
		case C24:
		case P8H:
		case P4HL:
		case P4HH:
			return { 8, 8 };
		case C16:
		case C16S:
		case Z16:
		case Z16S:
			return { 16, 8 };
		case P8:
			return { 16, 16 };
		case P4:
			return { 32, 16 };
		}

		return { 0, 0 };
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::BlocksPerPage()
	{
		const auto extent = BlockExtent();

		return static_cast<usz>(extent.x) * static_cast<usz>(extent.y);
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::PixelsPerBlock()
	{
		constexpr auto extent = ColumnExtent();

		return static_cast<usz>(extent.x) * extent.y;
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::PixelsPerPage()
	{
		constexpr auto extent = PageExtent();

		return static_cast<usz>(extent.x) * extent.y;
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::ColumnId(const ColumnLookupTableT& table, u32 x, u32 y)
	{
		constexpr auto extent = ColumnExtent();

		// wrap along the column extent
		y = y % extent.y;
		x = x % extent.x;

		return table[y][x];
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::BlockId(const BlockLookupTableT& table, u32 x, u32 y)
	{
		constexpr auto block_extent = BlockExtent();
		constexpr auto column_extent = ColumnExtent();

		y = (y / column_extent.y) % block_extent.y;
		x = (x / column_extent.x) % block_extent.x;

		return table[y][x];
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::PageId(u32 base, u32 bw, u32 x, u32 y)
	{
		constexpr auto page_extent = PageExtent();

		const u32 base_page = base / BlocksPerPage();
		const u32 row = (y / page_extent.y) * ((bw * 64) / page_extent.x); // T8 and T4 need a / 2 of bw
		const u32 col = x / page_extent.x;

		return static_cast<usz>(base_page) + row + col;
	}

	template<PixelStorageMode psm>
	constexpr void PixelStorageTraits<psm>::InitPageLookupTable(PageLookupTableT& table, const BlockLookupTableT& block_table, const ColumnLookupTableT& column_table)
	{
		constexpr auto page_extent = PageExtent();
		constexpr auto pixels_per_block = PixelsPerBlock();
		constexpr auto blocks_per_page = BlocksPerPage();

		for (usz block = 0; block < blocks_per_page; ++block)
		{
			for (usz y = 0; y < page_extent.y; ++y)
			{
				for (usz x = 0; x < page_extent.x; ++x)
				{
					table[block][y][x] = ((block + BlockId(block_table, x, y)) * PixelsPerBlock()) + ColumnId(column_table, x, y);
				}
			}
		}
	}

	template<PixelStorageMode psm>
	constexpr u32 PixelStorageTraits<psm>::Address(const PageLookupTableT& table, u32 block, u32 bw, u32 x, u32 y)
	{
		constexpr auto block_count = BlocksPerPage();
		constexpr auto page_extent = PageExtent();
		constexpr auto pixels_per_page = PixelsPerPage();

		const u32 page = PageId(block, bw, x, y);

		block = block % block_count;
		y = y % page_extent.y;
		x = x % page_extent.x;

		return (page * PixelsPerPage()) + table[block][y][x];
	}

	template<PixelStorageMode psm>
	constexpr usz PixelStorageTraits<psm>::BitOffset()
	{
		switch (psm)
		{
		case P8H:
		case P4HL:
			return 24;
		case P4HH:
			return 28;
		default:
			break;
		}

		return 0;
	}

	template<PixelStorageMode psm>
	constexpr void PixelStorageTraits<psm>::Write(const PageLookupTableT& table, u8* data, u32 block, u32 bw, u32 x, u32 y, PackedT value)
	{
		const u32 pixel_addr = Address(table, block, bw, x, y);
		const u32 bits = pixel_addr * UnpackedBitWidth(psm) + BitOffset();
		const u32 byte_addr = (bits / 8) & (MEMORY_SIZE - sizeof(PackedT));
		const u32 shift = bits % 8;

		u8* ptr = &data[byte_addr];

		PackedT old;
		std::memcpy(&old, ptr, sizeof(PackedT));

		switch (psm)
		{
		case C32:
		case Z32:
		case C16:
		case C16S:
		case Z16:
		case Z16S:
		case P8:
		case P8H:
			std::memcpy(ptr, &value, sizeof(PackedT));
			break;
		case C24:
		case Z24:
			// RMW
			value = (old & 0xFF000000) | (value & 0x00FFFFFF);
			std::memcpy(ptr, &value, sizeof(PackedT));
			break;
		case P4:
		case P4HL:
		case P4HH:
			// RMW
			value = (old &~(0x0F << shift)) | ((value & 0x0F) << shift);
			std::memcpy(ptr, &value, sizeof(PackedT));
			break;
		default:
			break;
		}
	}

	template<PixelStorageMode psm>
	constexpr auto PixelStorageTraits<psm>::Read(const PageLookupTableT& table, const u8* data, u32 block, u32 bw, u32 x, u32 y, TexturePageCache* cache) -> PackedT
	{
		const u32 pixel_addr = Address(table, block, bw, x, y);
		const u32 bits = pixel_addr * UnpackedBitWidth(psm) + BitOffset();
		const u32 byte_addr = (bits / 8) & (MEMORY_SIZE - sizeof(PackedT));
		const u32 shift = bits % 8;

		const u8* source = cache ? cache->Resolve(data, byte_addr) : data + byte_addr;
		PackedT v;
		std::memcpy(&v, source, sizeof(PackedT));

		switch (psm)
		{
		case C32:
		case Z32:
		case C16:
		case C16S:
		case Z16:
		case Z16S:
		case P8:
		case P8H:
			return v;
		case C24:
		case Z24:
			return v & 0x00FFFFFF;
		case P4:
		case P4HL:
		case P4HH:
			return (v >> shift) & 0x0F;
		default:
			break;
		}

		return static_cast<PackedT>(0xFFFF00FFu);
	}

	void InitLookupTables();

    // Shares swizzle, VRAM wrapping, and lane extraction with the direct reads.
    u32 ReadTexture(TexturePageCache& cache, const u8* data, u32 psm, u32 bp, u32 bw, u32 x, u32 y);

    // ReadTexture with the format resolved once, for samplers that fetch many texels of one texture.
    TextureFetchFn TextureFetcher(u32 psm);

    // TextureFetcher for the 2x2 texels of a bilinear sample.
    TextureQuadFetchFn TextureQuadFetcher(u32 psm);

    // Byte offset of a colour or depth pixel, so a read-modify-write addresses it once.
    // Null for formats that are not drawable targets.
    using PixelOffsetFn = u32 (*)(u32 bp, u32 bw, u32 x, u32 y);
    PixelOffsetFn TargetPixelOffset(u32 psm);

    // Page tables of the drawable targets (filled by InitLookupTables).
    extern PixelStorageTraits<C32>::PageLookupTableT PageTableC32;
    extern PixelStorageTraits<Z32>::PageLookupTableT PageTableZ32;
    extern PixelStorageTraits<C16>::PageLookupTableT PageTableC16;
    extern PixelStorageTraits<C16S>::PageLookupTableT PageTableC16S;
    extern PixelStorageTraits<Z16>::PageLookupTableT PageTableZ16;
    extern PixelStorageTraits<Z16S>::PageLookupTableT PageTableZ16S;

    // What TargetPixelOffset(psm) returns, for a format known at compile time, so the rasterizer's
    // per-pixel addressing inlines instead of going through a function pointer.
    template <PixelStorageMode psm>
    inline u32 TargetOffset(u32 bp, u32 bw, u32 x, u32 y)
    {
        using Traits = PixelStorageTraits<psm>;
        const auto &table = []() -> const typename Traits::PageLookupTableT &
        {
            if constexpr (psm == C32 || psm == C24)
                return PageTableC32;
            else if constexpr (psm == Z32 || psm == Z24)
                return PageTableZ32;
            else if constexpr (psm == C16)
                return PageTableC16;
            else if constexpr (psm == C16S)
                return PageTableC16S;
            else if constexpr (psm == Z16)
                return PageTableZ16;
            else
                return PageTableZ16S;
        }();
        const u32 pixel_addr = Traits::Address(table, bp, bw, x, y);
        const u32 bits = pixel_addr * UnpackedBitWidth(psm) + Traits::BitOffset();
        return (bits / 8) & (MEMORY_SIZE - sizeof(typename Traits::PackedT));
    }

	void WriteCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteP8(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteP4(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);
	void WriteP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	void WriteNull(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value);

	u32 ReadCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadP8(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadP4(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y);
	u32 ReadP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y);

	u32 ReadNull(u8* data, u32 bp, u32 bw, u32 x, u32 y);
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp -----
#include <array>

#include "runtime/gs/ps2_gs_memory.h"

namespace GSMem
{
    using C32Traits  = PixelStorageTraits<C32>;
    using Z32Traits  = PixelStorageTraits<Z32>;
    using C16Traits  = PixelStorageTraits<C16>;
    using C16STraits = PixelStorageTraits<C16S>;
    using Z16Traits  = PixelStorageTraits<Z16>;
    using Z16STraits = PixelStorageTraits<Z16S>;
    using P8Traits   = PixelStorageTraits<P8>;
    using P4Traits   = PixelStorageTraits<P4>;

    using C32PageLookupTable    = C32Traits::PageLookupTableT;
    using C32BlockLookupTableT  = C32Traits::BlockLookupTableT;
    using Z32PageLookupTableT = Z32Traits::PageLookupTableT;
    using Z32BlockLookupTableT = Z32Traits::BlockLookupTableT;

    // column table is shared
    using C32ColumnLookupTableT = C32Traits::ColumnLookupTableT;

    using C16PageLookupTable   = C16Traits::PageLookupTableT;
    using C16BlockLookupTable  = C16Traits::BlockLookupTableT;
    using Z16PageLookupTable   = Z16Traits::PageLookupTableT;
    using Z16BlockLookupTable  = Z16Traits::BlockLookupTableT;

    using C16SPageLookupTable  = C16STraits::PageLookupTableT;
    using C16SBlockLookupTable = C16STraits::BlockLookupTableT;
    using Z16SPageLookupTable  = Z16STraits::PageLookupTableT;
    using Z16SBlockLookupTable = Z16STraits::BlockLookupTableT;

    // column table is shared
    using C16ColumnLookupTable = C16Traits::ColumnLookupTableT;

    using P8PageLookupTable   = P8Traits::PageLookupTableT;
    using P8BlockLookupTable  = P8Traits::BlockLookupTableT;
    using P8ColumnLookupTable = P8Traits::ColumnLookupTableT;

    using P4PageLookupTable   = P4Traits::PageLookupTableT;
    using P4BlockLookupTable  = P4Traits::BlockLookupTableT;
    using P4ColumnLookupTable = P4Traits::ColumnLookupTableT;

    static constexpr C32BlockLookupTableT BlockTableC32
    {{
        {  0,  1,  4,  5, 16, 17, 20, 21 },
        {  2,  3,  6,  7, 18, 19, 22, 23 },
        {  8,  9, 12, 13, 24, 25, 28, 29 },
        { 10, 11, 14, 15, 26, 27, 30, 31 }
    }};

    static constexpr Z32BlockLookupTableT BlockTableZ32
    {{
        { 24, 25, 28, 29,  8,  9, 12, 13 },
        { 26, 27, 30, 31, 10, 11, 14, 15 },
        { 16, 17, 20, 21,  0,  1,  4,  5 },
        { 18, 19, 22, 23,  2,  3,  6,  7 }
    }};

    static constexpr C16BlockLookupTable BlockTableC16
    {{
        {  0,  2,  8, 10 },
        {  1,  3,  9, 11 },
        {  4,  6, 12, 14 },
        {  5,  7, 13, 15 },
        { 16, 18, 24, 26 },
        { 17, 19, 25, 27 },
        { 20, 22, 28, 30 },
        { 21, 23, 29, 31 }
    }};

    static constexpr C16SBlockLookupTable BlockTableC16S
    {{
        {  0,  2, 16, 18 },
        {  1,  3, 17, 19 },
        {  8, 10, 24, 26 },
        {  9, 11, 25, 27 },
        {  4,  6, 20, 22 },
        {  5,  7, 21, 23 },
        { 12, 14, 28, 30 },
        { 13, 15, 29, 31 }
    }};

    static constexpr Z16BlockLookupTable BlockTableZ16
    {{
        { 24, 26, 16, 18 },
        { 25, 27, 17, 19 },
        { 28, 30, 20, 22 },
        { 29, 31, 21, 23 },
        {  8, 10,  0,  2 },
        {  9, 11,  1,  3 },
        { 12, 14,  4,  6 },
        { 13, 15,  5,  7 }
    }};

    static constexpr Z16SBlockLookupTable BlockTableZ16S
    {{
        { 24, 26,  8, 10 },
        { 25, 27,  9, 11 },
        { 16, 18,  0,  2 },
        { 17, 19,  1,  3 },
        { 28, 30, 12, 14 },
        { 29, 31, 13, 15 },
        { 20, 22,  4,  6 },
        { 21, 23,  5,  7 }
    }};

    static constexpr P8BlockLookupTable BlockTableP8
    {{
        {  0,  1,  4,  5, 16, 17, 20, 21},
        {  2,  3,  6,  7, 18, 19, 22, 23},
        {  8,  9, 12, 13, 24, 25, 28, 29},
        { 10, 11, 14, 15, 26, 27, 30, 31}
    }};

    static constexpr P4BlockLookupTable BlockTableP4
    {{
        {  0,  2,  8, 10 },
        {  1,  3,  9, 11 },
        {  4,  6, 12, 14 },
        {  5,  7, 13, 15 },
        { 16, 18, 24, 26 },
        { 17, 19, 25, 27 },
        { 20, 22, 28, 30 },
        { 21, 23, 29, 31 }
    }};

    // column layout is shared between c32 and z32
    static constexpr C32ColumnLookupTableT ColumnTable32
    {{
        {  0,  1,  4,  5,  8,  9, 12, 13 },
        {  2,  3,  6,  7, 10, 11, 14, 15 },
        { 16, 17, 20, 21, 24, 25, 28, 29 },
        { 18, 19, 22, 23, 26, 27, 30, 31 },
        { 32, 33, 36, 37, 40, 41, 44, 45 },
        { 34, 35, 38, 39, 42, 43, 46, 47 },
        { 48, 49, 52, 53, 56, 57, 60, 61 },
        { 50, 51, 54, 55, 58, 59, 62, 63 },
    }};

    static constexpr C16ColumnLookupTable ColumnTable16
    {{
        {   0,   2,   8,  10,  16,  18,  24,  26,   1,   3,   9,  11,  17,  19,  25,  27 },
        {   4,   6,  12,  14,  20,  22,  28,  30,   5,   7,  13,  15,  21,  23,  29,  31 },
        {  32,  34,  40,  42,  48,  50,  56,  58,  33,  35,  41,  43,  49,  51,  57,  59 },
        {  36,  38,  44,  46,  52,  54,  60,  62,  37,  39,  45,  47,  53,  55,  61,  63 },
        {  64,  66,  72,  74,  80,  82,  88,  90,  65,  67,  73,  75,  81,  83,  89,  91 },
        {  68,  70,  76,  78,  84,  86,  92,  94,  69,  71,  77,  79,  85,  87,  93,  95 },
        {  96,  98, 104, 106, 112, 114, 120, 122,  97,  99, 105, 107, 113, 115, 121, 123 },
        { 100, 102, 108, 110, 116, 118, 124, 126, 101, 103, 109, 111, 117, 119, 125, 127 }
    }};

    static constexpr P8ColumnLookupTable ColumnTable8
    {{
        {   0,   4,  16,  20,  32,  36,  48,  52,   2,   6,  18,  22,  34,  38,  50,  54 },
        {   8,  12,  24,  28,  40,  44,  56,  60,  10,  14,  26,  30,  42,  46,  58,  62 },
        {  33,  37,  49,  53,   1,   5,  17,  21,  35,  39,  51,  55,   3,   7,  19,  23 },
        {  41,  45,  57,  61,   9,  13,  25,  29,  43,  47,  59,  63,  11,  15,  27,  31 },
        {  96, 100, 112, 116,  64,  68,  80,  84,  98, 102, 114, 118,  66,  70,  82,  86 },
        { 104, 108, 120, 124,  72,  76,  88,  92, 106, 110, 122, 126,  74,  78,  90,  94 },
        {  65,  69,  81,  85,  97, 101, 113, 117,  67,  71,  83,  87,  99, 103, 115, 119 },
        {  73,  77,  89,  93, 105, 109, 121, 125,  75,  79,  91,  95, 107, 111, 123, 127 },
        { 128, 132, 144, 148, 160, 164, 176, 180, 130, 134, 146, 150, 162, 166, 178, 182 },
        { 136, 140, 152, 156, 168, 172, 184, 188, 138, 142, 154, 158, 170, 174, 186, 190 },
        { 161, 165, 177, 181, 129, 133, 145, 149, 163, 167, 179, 183, 131, 135, 147, 151 },
        { 169, 173, 185, 189, 137, 141, 153, 157, 171, 175, 187, 191, 139, 143, 155, 159 },
        { 224, 228, 240, 244, 192, 196, 208, 212, 226, 230, 242, 246, 194, 198, 210, 214 },
        { 232, 236, 248, 252, 200, 204, 216, 220, 234, 238, 250, 254, 202, 206, 218, 222 },
        { 193, 197, 209, 213, 225, 229, 241, 245, 195, 199, 211, 215, 227, 231, 243, 247 },
        { 201, 205, 217, 221, 233, 237, 249, 253, 203, 207, 219, 223, 235, 239, 251, 255 }
    }};

    static constexpr P4ColumnLookupTable ColumnTable4
    {{
        {   0,   8,  32,  40,  64,  72,  96, 104,   2,  10,  34,  42,  66,  74,  98, 106,   4,  12,  36,  44,  68,  76, 100, 108,   6,  14,  38,  46,  70,  78, 102, 110 },
        {  16,  24,  48,  56,  80,  88, 112, 120,  18,  26,  50,  58,  82,  90, 114, 122,  20,  28,  52,  60,  84,  92, 116, 124,  22,  30,  54,  62,  86,  94, 118, 126 },
        {  65,  73,  97, 105,   1,   9,  33,  41,  67,  75,  99, 107,   3,  11,  35,  43,  69,  77, 101, 109,   5,  13,  37,  45,  71,  79, 103, 111,   7,  15,  39,  47 },
        {  81,  89, 113, 121,  17,  25,  49,  57,  83,  91, 115, 123,  19,  27,  51,  59,  85,  93, 117, 125,  21,  29,  53,  61,  87,  95, 119, 127,  23,  31,  55,  63 },
        { 192, 200, 224, 232, 128, 136, 160, 168, 194, 202, 226, 234, 130, 138, 162, 170, 196, 204, 228, 236, 132, 140, 164, 172, 198, 206, 230, 238, 134, 142, 166, 174 },
        { 208, 216, 240, 248, 144, 152, 176, 184, 210, 218, 242, 250, 146, 154, 178, 186, 212, 220, 244, 252, 148, 156, 180, 188, 214, 222, 246, 254, 150, 158, 182, 190 },
        { 129, 137, 161, 169, 193, 201, 225, 233, 131, 139, 163, 171, 195, 203, 227, 235, 133, 141, 165, 173, 197, 205, 229, 237, 135, 143, 167, 175, 199, 207, 231, 239 },
        { 145, 153, 177, 185, 209, 217, 241, 249, 147, 155, 179, 187, 211, 219, 243, 251, 149, 157, 181, 189, 213, 221, 245, 253, 151, 159, 183, 191, 215, 223, 247, 255 },
        { 256, 264, 288, 296, 320, 328, 352, 360, 258, 266, 290, 298, 322, 330, 354, 362, 260, 268, 292, 300, 324, 332, 356, 364, 262, 270, 294, 302, 326, 334, 358, 366 },
        { 272, 280, 304, 312, 336, 344, 368, 376, 274, 282, 306, 314, 338, 346, 370, 378, 276, 284, 308, 316, 340, 348, 372, 380, 278, 286, 310, 318, 342, 350, 374, 382 },
        { 321, 329, 353, 361, 257, 265, 289, 297, 323, 331, 355, 363, 259, 267, 291, 299, 325, 333, 357, 365, 261, 269, 293, 301, 327, 335, 359, 367, 263, 271, 295, 303 },
        { 337, 345, 369, 377, 273, 281, 305, 313, 339, 347, 371, 379, 275, 283, 307, 315, 341, 349, 373, 381, 277, 285, 309, 317, 343, 351, 375, 383, 279, 287, 311, 319 },
        { 448, 456, 480, 488, 384, 392, 416, 424, 450, 458, 482, 490, 386, 394, 418, 426, 452, 460, 484, 492, 388, 396, 420, 428, 454, 462, 486, 494, 390, 398, 422, 430 },
        { 464, 472, 496, 504, 400, 408, 432, 440, 466, 474, 498, 506, 402, 410, 434, 442, 468, 476, 500, 508, 404, 412, 436, 444, 470, 478, 502, 510, 406, 414, 438, 446 },
        { 385, 393, 417, 425, 449, 457, 481, 489, 387, 395, 419, 427, 451, 459, 483, 491, 389, 397, 421, 429, 453, 461, 485, 493, 391, 399, 423, 431, 455, 463, 487, 495 },
        { 401, 409, 433, 441, 465, 473, 497, 505, 403, 411, 435, 443, 467, 475, 499, 507, 405, 413, 437, 445, 469, 477, 501, 509, 407, 415, 439, 447, 471, 479, 503, 511 },
    }};

    // this is going to be massive (an entire page of addess lookups)
    C32PageLookupTable  PageTableC32{ };
    Z32PageLookupTableT PageTableZ32{ };
    C16PageLookupTable  PageTableC16{ };
    C16SPageLookupTable PageTableC16S{ };
    Z16PageLookupTable  PageTableZ16{ };
    Z16SPageLookupTable PageTableZ16S{ };
    static P8PageLookupTable   PageTableP8{ };
    static P4PageLookupTable   PageTableP4{ };

    void InitLookupTables()
    {
        // 32 bit
        PixelStorageTraits<C32>::InitPageLookupTable(PageTableC32, BlockTableC32, ColumnTable32);
        PixelStorageTraits<Z32>::InitPageLookupTable(PageTableZ32, BlockTableZ32, ColumnTable32);

        // 16 bit
        PixelStorageTraits<C16>::InitPageLookupTable(PageTableC16, BlockTableC16, ColumnTable16);
        PixelStorageTraits<C16S>::InitPageLookupTable(PageTableC16S, BlockTableC16S, ColumnTable16);
        PixelStorageTraits<Z16>::InitPageLookupTable(PageTableZ16, BlockTableZ16, ColumnTable16);
        PixelStorageTraits<Z16S>::InitPageLookupTable(PageTableZ16S, BlockTableZ16S, ColumnTable16);

        // 8 bit
        PixelStorageTraits<P8>::InitPageLookupTable(PageTableP8, BlockTableP8, ColumnTable8);

        // 4 bit
        PixelStorageTraits<P4>::InitPageLookupTable(PageTableP4, BlockTableP4, ColumnTable4);
    }

    u32 ReadTexture(TexturePageCache& cache, const u8* data, u32 psm, u32 bp, u32 bw, u32 x, u32 y)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return PixelStorageTraits<C32>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case C24:
            return PixelStorageTraits<C24>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case C16:
            return PixelStorageTraits<C16>::Read(PageTableC16, data, bp, bw, x, y, &cache);
        case C16S:
            return PixelStorageTraits<C16S>::Read(PageTableC16S, data, bp, bw, x, y, &cache);
        case P8:
            return PixelStorageTraits<P8>::Read(PageTableP8, data, bp, bw, x, y, &cache);
        case P4:
            return PixelStorageTraits<P4>::Read(PageTableP4, data, bp, bw, x, y, &cache);
        case P8H:
            return PixelStorageTraits<P8H>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case P4HL:
            return PixelStorageTraits<P4HL>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case P4HH:
            return PixelStorageTraits<P4HH>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case Z32:
            return PixelStorageTraits<Z32>::Read(PageTableZ32, data, bp, bw, x, y, &cache);
        case Z24:
            return PixelStorageTraits<Z24>::Read(PageTableZ32, data, bp, bw, x, y, &cache);
        case Z16:
            return PixelStorageTraits<Z16>::Read(PageTableZ16, data, bp, bw, x, y, &cache);
        case Z16S:
            return PixelStorageTraits<Z16S>::Read(PageTableZ16S, data, bp, bw, x, y, &cache);
        default:
            return 0u;
        }
    }

    namespace
    {
        template <PixelStorageMode psm, const auto& table>
        PS2_FLATTEN u32 FetchTexel(TexturePageCache& cache, const u8* data, u32 bp, u32 bw, u32 x, u32 y)
        {
            return PixelStorageTraits<psm>::Read(table, data, bp, bw, x, y, &cache);
        }

        // The address arithmetic of PixelStorageTraits::Read/Write, without the access.
        template <PixelStorageMode psm, const auto& table>
        u32 PixelOffset(u32 bp, u32 bw, u32 x, u32 y)
        {
            using Traits = PixelStorageTraits<psm>;
            const u32 pixel_addr = Traits::Address(table, bp, bw, x, y);
            const u32 bits = pixel_addr * UnpackedBitWidth(psm) + Traits::BitOffset();
            return (bits / 8) & (MEMORY_SIZE - sizeof(typename Traits::PackedT));
        }

        u32 FetchNothing(TexturePageCache&, const u8*, u32, u32, u32, u32)
        {
            return 0u;
        }

        template <PixelStorageMode psm, const auto& table>
        PS2_FLATTEN void FetchQuad(TexturePageCache& cache, const u8* data, u32 bp, u32 bw, u32 u0, u32 u1, u32 v0, u32 v1, u32* out)
        {
            using Traits = PixelStorageTraits<psm>;
            constexpr Extent2D extent = Traits::PageExtent();
            const u32 x = u0 % extent.x;
            const u32 y = v0 % extent.y;
            if (u1 == u0 + 1u && v1 == v0 + 1u && x + 1u < extent.x && y + 1u < extent.y)
            {
                // Neighbours within one page tile share the page lookup; a base pointer that is not page
                // aligned can still spread them over two 8 KB pages, so check before resolving once.
                const auto& block = table[bp % Traits::BlocksPerPage()];
                const u32 page = static_cast<u32>(Traits::PageId(bp, bw, u0, v0)) * static_cast<u32>(Traits::PixelsPerPage());
                const u32 addresses[4] = {page + block[y][x], page + block[y][x + 1u], page + block[y + 1u][x], page + block[y + 1u][x + 1u]};
                u32 bits[4];
                u32 bytes[4];
                for (int i = 0; i < 4; ++i)
                {
                    bits[i] = static_cast<u32>(addresses[i] * UnpackedBitWidth(psm) + Traits::BitOffset());
                    bytes[i] = (bits[i] / 8) & (MEMORY_SIZE - sizeof(typename Traits::PackedT));
                }
                const u32 page0 = bytes[0] / TexturePageCache::kPageSize;
                if (bytes[1] / TexturePageCache::kPageSize == page0 && bytes[2] / TexturePageCache::kPageSize == page0 &&
                    bytes[3] / TexturePageCache::kPageSize == page0)
                {
                    // The other three reads would hit the page without changing anything but the recorded reads.
                    const u8* pageBytes = cache.Resolve(data, bytes[0]) - (bytes[0] % TexturePageCache::kPageSize);
                    cache.ResolveAgain(3u);
                    for (int i = 0; i < 4; ++i)
                    {
                        typename Traits::PackedT v;
                        std::memcpy(&v, pageBytes + (bytes[i] % TexturePageCache::kPageSize), sizeof(v));
                        switch (psm)
                        {
                        case C24:
                        case Z24:
                            out[i] = v & 0x00FFFFFFu;
                            break;
                        case P4:
                        case P4HL:
                        case P4HH:
                            out[i] = (v >> (bits[i] % 8)) & 0x0Fu;
                            break;
                        default:
                            out[i] = v;
                            break;
                        }
                    }
                    return;
                }
            }
            out[0] = Traits::Read(table, data, bp, bw, u0, v0, &cache);
            out[1] = Traits::Read(table, data, bp, bw, u1, v0, &cache);
            out[2] = Traits::Read(table, data, bp, bw, u0, v1, &cache);
            out[3] = Traits::Read(table, data, bp, bw, u1, v1, &cache);
        }

        void FetchNoQuad(TexturePageCache&, const u8*, u32, u32, u32, u32, u32, u32, u32* out)
        {
            out[0] = out[1] = out[2] = out[3] = 0u;
        }
    }

    TextureFetchFn TextureFetcher(u32 psm)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return FetchTexel<C32, PageTableC32>;
        case C24:
            return FetchTexel<C24, PageTableC32>;
        case C16:
            return FetchTexel<C16, PageTableC16>;
        case C16S:
            return FetchTexel<C16S, PageTableC16S>;
        case P8:
            return FetchTexel<P8, PageTableP8>;
        case P4:
            return FetchTexel<P4, PageTableP4>;
        case P8H:
            return FetchTexel<P8H, PageTableC32>;
        case P4HL:
            return FetchTexel<P4HL, PageTableC32>;
        case P4HH:
            return FetchTexel<P4HH, PageTableC32>;
        case Z32:
            return FetchTexel<Z32, PageTableZ32>;
        case Z24:
            return FetchTexel<Z24, PageTableZ32>;
        case Z16:
            return FetchTexel<Z16, PageTableZ16>;
        case Z16S:
            return FetchTexel<Z16S, PageTableZ16S>;
        default:
            return FetchNothing;
        }
    }

    TextureQuadFetchFn TextureQuadFetcher(u32 psm)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return FetchQuad<C32, PageTableC32>;
        case C24:
            return FetchQuad<C24, PageTableC32>;
        case C16:
            return FetchQuad<C16, PageTableC16>;
        case C16S:
            return FetchQuad<C16S, PageTableC16S>;
        case P8:
            return FetchQuad<P8, PageTableP8>;
        case P4:
            return FetchQuad<P4, PageTableP4>;
        case P8H:
            return FetchQuad<P8H, PageTableC32>;
        case P4HL:
            return FetchQuad<P4HL, PageTableC32>;
        case P4HH:
            return FetchQuad<P4HH, PageTableC32>;
        case Z32:
            return FetchQuad<Z32, PageTableZ32>;
        case Z24:
            return FetchQuad<Z24, PageTableZ32>;
        case Z16:
            return FetchQuad<Z16, PageTableZ16>;
        case Z16S:
            return FetchQuad<Z16S, PageTableZ16S>;
        default:
            return FetchNoQuad;
        }
    }

    PixelOffsetFn TargetPixelOffset(u32 psm)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return PixelOffset<C32, PageTableC32>;
        case C24:
            return PixelOffset<C24, PageTableC32>;
        case C16:
            return PixelOffset<C16, PageTableC16>;
        case C16S:
            return PixelOffset<C16S, PageTableC16S>;
        case Z32:
            return PixelOffset<Z32, PageTableZ32>;
        case Z24:
            return PixelOffset<Z24, PageTableZ32>;
        case Z16:
            return PixelOffset<Z16, PageTableZ16>;
        case Z16S:
            return PixelOffset<Z16S, PageTableZ16S>;
        default:
            return nullptr;
        }
    }

    void WriteCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C32>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C24>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z32>::Write(PageTableZ32, data, bp, bw, x, y, value);
    }

    void WriteZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z24>::Write(PageTableZ32, data, bp, bw, x, y, value);
    }

    void WriteCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C16>::Write(PageTableC16, data, bp, bw, x, y, value);
    }

    void WriteCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C16S>::Write(PageTableC16S, data, bp, bw, x, y, value);
    }

    void WriteZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z16>::Write(PageTableZ16, data, bp, bw, x, y, value);
    }

    void WriteZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z16S>::Write(PageTableZ16S, data, bp, bw, x, y, value);
    }

    void WriteP8(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P8>::Write(PageTableP8, data, bp, bw, x, y, value);
    }

    void WriteP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P8H>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteP4(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P4>::Write(PageTableP4, data, bp, bw, x, y, value);
    }

    void WriteP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P4HL>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P4HH>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteNull(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
    }

    u32 ReadCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C32>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z32>::Read(PageTableZ32, data, bp, bw, x, y);
    }

    u32 ReadCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C24>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z24>::Read(PageTableZ32, data, bp, bw, x, y);
    }

    u32 ReadCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C16>::Read(PageTableC16, data, bp, bw, x, y);
    }

    u32 ReadCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C16S>::Read(PageTableC16S, data, bp, bw, x, y);
    }

    u32 ReadZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z16>::Read(PageTableZ16, data, bp, bw, x, y);
    }

    u32 ReadZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z16S>::Read(PageTableZ16S, data, bp, bw, x, y);
    }

    u32 ReadP8(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P8>::Read(PageTableP8, data, bp, bw, x, y);
    }

    u32 ReadP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P8H>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadP4(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P4>::Read(PageTableP4, data, bp, bw, x, y);
    }

    u32 ReadP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P4HL>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P4HH>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadNull(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return 0;
    }
}



----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp
// 版本：v2（来源：第 29 轮结论 r_c5f0a34c1f2f41a6/rc_a37b293a1fad4530，4 Neon；按 B1/B2/B3/B4 落地）
// 相对 v1：
//   B1(A5) 深度门收窄：M1/HW_RT 均仅放行 ZMSK=1 且 ZTST==1(Always)；
//   B2(A6) M1 UAV 不写深度；写 Z 收窄到二期 HW_RT（PS 输出 SV_Depth=float(zv)/16777216.0）；
//   B3     alphaOver128 初值由 tme 误取改为 false，逐顶点判 a>128；
//   B4     A2 tme 早拒保留；dual-source 单 RTV、ATST 整数比较口径保留。
// v1 来源：reply_08（r_38d48eb1817d208b/rc_75565f37b87333d6）+ reply_26（A2，r_30a72e870a7b4206/rc_f9db10f56011582b）
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "gs_dx11_depth_target.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
constexpr const char *kReasonNames[] = {
    "OK", "DEVICE_UNREADY", "PRIM_TYPE", "SCISSOR_INVALID", "FB_PSM",
    "FBMSK_NONZERO", "SCANMSK_ACTIVE", "Z_PSM", "Z_WRITE_OR_TEST", "DATE",
    "ATE", "AFAIL_NOT_KEEP", "PABE", "FBA", "FGE", "DTHE", "COLCLAMP_MASK",
    "AA1", "ABE_UNSUPPORTED", "TEX_PSM", "TEX_CFG_BAD", "TEX_HW_OWNED_OVERLAP",
    "TEX_BATCH_OVERLAP", "DEGENERATE_OR_CULLED", "CAPABILITY_MISSING",
    "MIXED_STATE", "BBOX_OVERLAP", "TEXTURE_ENABLED", "XY_OFFSET",
};

bool IsSupportedFbPsm(uint8_t psm, GSDx11PathMode mode) noexcept
{
    if (mode == GSDx11PathMode::HwRtExperimental) return psm == GS_PSM_CT32;
    return psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S;
}

bool IsSupportedZPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_Z32 || psm == GS_PSM_Z24;
}

bool IsSupportedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_CT16: case GS_PSM_CT16S:
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsIndexedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsSupportedClutPsm(uint8_t cpsm) noexcept
{
    return cpsm == GS_PSM_CT32 || cpsm == GS_PSM_CT24 ||
           cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
}

uint32_t EffectiveFbMask(uint8_t psm, uint32_t fbmsk) noexcept
{
    if (psm == GS_PSM_CT24) return fbmsk & 0x00FFFFFFu;
    if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) return fbmsk & 0x80F8F8F8u;
    return fbmsk;
}

GSDx11PageSet EstimateTexPages(const GSTex0Reg &tex0, uint16_t texW, uint16_t texH) noexcept
{
    const uint32_t baseByte = tex0.tbp0 * 256u;
    const uint32_t stridePx = std::max<uint32_t>(static_cast<uint32_t>(tex0.tbw) * 64u, texW);
    const uint32_t totalPx = stridePx * static_cast<uint32_t>(texH);
    uint32_t sizeBytes = totalPx * 4u;
    if (tex0.psm == GS_PSM_T4) sizeBytes = (totalPx + 1u) / 2u;
    else if (tex0.psm == GS_PSM_T8) sizeBytes = totalPx;
    else if (tex0.psm == GS_PSM_CT16 || tex0.psm == GS_PSM_CT16S) sizeBytes = totalPx * 2u;
    return GSDx11PageSet::pagesForRect(baseByte, sizeBytes);
}

inline GSDx11EvalResult Reject(GSDx11RejectReason r) noexcept { return {false, r}; }
} // namespace

const char *RejectReasonName(GSDx11RejectReason reason) noexcept
{
    const size_t idx = static_cast<size_t>(reason);
    return idx < std::size(kReasonNames) ? kReasonNames[idx] : "UNKNOWN";
}

GSDx11Bbox computePrimBbox(const GSPrimitiveBatch &batch) noexcept
{
    GSDx11Bbox box{};
    if (batch.vertexCount < 3u) return box;
    // 【实现待定】核实 gs_frontend 是否已对 GSVertex::x/y 减去 xyoffset
    const auto &v0 = batch.vertices[0];
    const auto &v1 = batch.vertices[1];
    const auto &v2 = batch.vertices[2];
    if (!std::isfinite(v0.x) || !std::isfinite(v0.y) ||
        !std::isfinite(v1.x) || !std::isfinite(v1.y) ||
        !std::isfinite(v2.x) || !std::isfinite(v2.y)) return box;

    const float area2 = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (area2 == 0.0f) return box;

    const auto &sc = batch.state.context.scissor;
    box.minX = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.x, v1.x, v2.x}))), sc.x0);
    box.maxX = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.x, v1.x, v2.x}))), sc.x1);
    box.minY = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.y, v1.y, v2.y}))), sc.y0);
    box.maxY = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.y, v1.y, v2.y}))), sc.y1);
    box.valid = (box.minX <= box.maxX) && (box.minY <= box.maxY);
    return box;
}

bool bboxIntersects(const GSDx11Bbox &a, const GSDx11Bbox &b) noexcept
{
    return a.valid && b.valid && a.minX <= b.maxX && a.maxX >= b.minX && a.minY <= b.maxY && a.maxY >= b.minY;
}

bool sameTarget(const GSDx11EvalContext &a, const GSDx11EvalContext &b) noexcept
{
    if (a.fbp != b.fbp || a.fbw != b.fbw || a.psm != b.psm ||
        a.scX0 != b.scX0 || a.scX1 != b.scX1 || a.scY0 != b.scY0 || a.scY1 != b.scY1 || a.hasZ != b.hasZ)
        return false;
    return !a.hasZ || (a.zbp == b.zbp && a.zpsm == b.zpsm);
}

GSDx11BlendMapping mapBlend(const GSPrimReg &prim,
                            const GSDecodedAlphaReg &alpha,
                            bool supportsDualSource,
                            bool alphaMayExceed128) noexcept
{
    GSDx11BlendMapping out{};
    if (!prim.abe)
    {
        out.supported = true;
        out.blendOp = GSDx11BlendOp::Add;
        out.srcBlend = GSDx11BlendFactor::One;
        out.destBlend = GSDx11BlendFactor::Zero;
        return out;
    }

    // C==1(Ad)、选择子==3、FIX>0x80、As>128 均强制回退
    if (alpha.a == 3u || alpha.b == 3u || alpha.c == 3u || alpha.d == 3u || alpha.c == 1u) return out;
    if (alpha.c == 2u && alpha.fix > 0x80u) return out;
    if (alpha.c == 0u && alphaMayExceed128) return out;

    const auto make = [&](GSDx11BlendOp op, GSDx11BlendFactor src, GSDx11BlendFactor dst,
                          float factor, bool dual) noexcept {
        out.supported = true;
        out.blendOp = op;
        out.srcBlend = src;
        out.destBlend = dst;
        out.blendFactor = factor;
        out.dualSource = dual;
        return out;
    };

    const float fixF = static_cast<float>(alpha.fix) / 128.0f;
    const auto srcA = supportsDualSource ? GSDx11BlendFactor::Src1Alpha : GSDx11BlendFactor::SrcAlpha;

    // 待实测风险：INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；(0,1,0,1) 要求双源能力
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
        return supportsDualSource
                   ? make(GSDx11BlendOp::Add, GSDx11BlendFactor::Src1Alpha, GSDx11BlendFactor::InvSrc1Alpha, 0.0f, true)
                   : out;
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::InvBlendFactor, fixF, false);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    return out;
}

GSDx11ComparisonFunc mapDepthFunc(uint8_t ztst) noexcept
{
    // 强依赖反深度前提（PS2 Z 越大越近）；HW_RT 未完成 0..1 归一化与反深度翻转前不得套用
    switch (ztst)
    {
    case 0u: return GSDx11ComparisonFunc::Never;
    case 1u: return GSDx11ComparisonFunc::Always;
    case 2u: return GSDx11ComparisonFunc::GreaterEqual;
    case 3u: return GSDx11ComparisonFunc::Greater;
    default: return GSDx11ComparisonFunc::Always; // 非法 ztst 保守回落 Always
    }
}

GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept
{
    if (!ctx.dxReady || ctx.deviceLost) return Reject(GSDx11RejectReason::DeviceUnready);

    const auto &st = batch.state;
    const auto &gs = st.context;
    // P0-2：准入只放 3 顶点三角族；STRIP/FAN/POINT/LINE/SPRITE 回退 CPU，
    // 避免 TRIANGLELIST 拓扑下把非三角图元当三角发射产生杂散三角形。
    if (batch.vertexCount != 3u || st.prim.type != GS_PRIM_TRIANGLE)
        return Reject(GSDx11RejectReason::PrimType);

    // R2-4：纹理采样只读副本路径未解锁（enableTextureSample=false）时，带纹理图元早拒并完整
    // 回退 GSCpuBackend，避免采样黑块；下方纹理 PSM/配置/页重叠检查保留为路径放开时的判定。
    if (st.prim.tme && !ctx.enableTextureSample)
        return Reject(GSDx11RejectReason::TextureEnabled);
    // P1-1：CLUT 索引采样未解锁（enableClutSample=false）时，T8/T4 继续回退 CPU。
    if (st.prim.tme && !ctx.enableClutSample && IsIndexedTexPsm(gs.tex0.psm))
        return Reject(GSDx11RejectReason::TextureEnabled);

    if (gs.scissor.x0 > gs.scissor.x1 || gs.scissor.y0 > gs.scissor.y1 ||
        gs.scissor.x1 >= 2048u || gs.scissor.y1 >= 2048u)
        return Reject(GSDx11RejectReason::ScissorInvalid);

    // agx round5 复核（P0-1）：xyoffset 须在变换层按减号扣减；该扣减未实现前，
    // 非零 xyoffset 图元回退 CPU，避免顶点未平移导致出 NDC / 越界污染。
    if (gs.xyoffset.ofx != 0u || gs.xyoffset.ofy != 0u)
        return Reject(GSDx11RejectReason::XyOffset);

    if (gs.frame.fbw == 0u || !IsSupportedFbPsm(gs.frame.psm, ctx.mode)) return Reject(GSDx11RejectReason::FbPsm);
    if (EffectiveFbMask(gs.frame.psm, gs.frame.fbmsk) != 0u) return Reject(GSDx11RejectReason::FbMskNonzero);
    if (DecodeScanmskReg(st.scanmsk) != 0u) return Reject(GSDx11RejectReason::ScanmskActive);

    // Q5-②：统一走 GSDx11DepthTarget::EvaluateDepthGate（对齐 zte/ztst/zmask/date/datm）。
    // enableZ32Depth=false 时与旧口径逐项一致；开启后 M1 UAV 放行 Z32/Z24 ALWAYS 写，
    // HW_RT DSV 仅放行 Z24（D32_FLOAT 有损拒收 Z32），反深度未完成前禁止 GEQUAL/GREATER。
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    GSDx11DepthGateInput depthIn{};
    depthIn.mode = ctx.mode;
    depthIn.enableZ32Depth = ctx.enableZ32Depth;
    depthIn.depthTargetReady = ctx.depthTargetReady;
    depthIn.supportsD24S8 = ctx.supportsD24S8;
    depthIn.zpsm = gs.zbuf.psm;
    depthIn.zte = ((gs.test >> 16u) & 1u) != 0u; // TEST.zte（bit16）
    depthIn.ztst = test.ztst;
    depthIn.zmask = gs.zbuf.zmask;
    depthIn.date = test.date;
    depthIn.datm = test.datm;
    const GSDx11EvalResult depthRes = GSDx11DepthTarget::EvaluateDepthGate(depthIn);
    if (!depthRes.accepted) return depthRes;
    // B2(A6)：M1 UAV 路径不写深度（PS 只写颜色 UAV）。写 Z 仅在二期 HW_RT 开放：
    //   PS 必须输出 SV_Depth = float(zv)/16777216.0；VS bbox 四边形 z 不得取 0.0，
    //   否则整批像素被系统性错拒。整数 Z 归一化 / 反深度翻转在 HW_RT 未完成前，
    //   mapDepthFunc 不套用深度比较。

    if (test.date) return Reject(GSDx11RejectReason::Date);
    if (test.ate) return Reject(test.afail != 0u ? GSDx11RejectReason::AfailNotKeep : GSDx11RejectReason::Ate);
    if (test.afail != 0u) return Reject(GSDx11RejectReason::AfailNotKeep);
    if (st.pabe) return Reject(GSDx11RejectReason::Pabe);
    if (DecodeFbaReg(gs.fba)) return Reject(GSDx11RejectReason::Fba);
    if (st.prim.fge) return Reject(GSDx11RejectReason::Fge);
    if (DecodeDtheReg(st.dthe)) return Reject(GSDx11RejectReason::Dthe);
    if (!DecodeColclampReg(st.colclamp)) return Reject(GSDx11RejectReason::ColclampMask);
    if (st.prim.aa1) return Reject(GSDx11RejectReason::Aa1);

    bool needDualSource = false;
    if (st.prim.abe)
    {
        if (!ctx.enableHwBlend) return Reject(GSDx11RejectReason::AbeUnsupported);
        bool alphaOver128 = false; // B3：初值不取 tme；逐顶点判 a>128
        for (uint8_t i = 0u; i < 3u; ++i)
        {
            if (batch.vertices[i].a > 128u) alphaOver128 = true;
        }
        const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
        needDualSource = (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u && !alphaOver128);
        const GSDx11BlendMapping bm = mapBlend(st.prim, alpha, ctx.supportsDualSourceBlend, alphaOver128);
        if (!bm.supported && !needDualSource) return Reject(GSDx11RejectReason::AbeUnsupported);
    }

    if (st.prim.tme)
    {
        if (!IsSupportedTexPsm(gs.tex0.psm)) return Reject(GSDx11RejectReason::TexPsm);
        const GSDecodedTex1Reg tex1 = DecodeTex1Reg(gs.tex1);
        // 待实测风险：TEX1.mmin、HIGHLIGHT(tfx>=2) 归一化、VS 齐次除法
        if (gs.tex0.tbw == 0u || st.textureWidth == 0u || st.textureHeight == 0u ||
            (st.linearFilter && tex1.mmin >= 2u) || gs.tex0.tfx >= 2u)
            return Reject(GSDx11RejectReason::TexCfgBad);

        // Q2 CLUT 准入：校验 CPSM 合法性与 CSM2 开关；CSM2 且 cbw==0 拒绝回退 CPU
        if (IsIndexedTexPsm(gs.tex0.psm))
        {
            if (!IsSupportedClutPsm(gs.tex0.cpsm))
                return Reject(GSDx11RejectReason::TexPsm);
            if (gs.tex0.csm != 0u)
            {
                if (!ctx.enableCsm2Clut || st.texclut.cbw == 0u)
                    return Reject(GSDx11RejectReason::TexCfgBad);
            }
            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
                return Reject(GSDx11RejectReason::TexCfgBad);
        }
        else if (ctx.enableTexMirrorLayout)
        {
            // R6-D2：非索引纹理解码槽开启时，模块粘性回退或超 1024 尺寸即退回 CPU
            if (!ctx.nonIndexedTexReady)
                return Reject(GSDx11RejectReason::CapabilityMissing);
            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
                return Reject(GSDx11RejectReason::TexCfgBad);
        }

        const GSDx11PageSet texPages = EstimateTexPages(gs.tex0, st.textureWidth, st.textureHeight);
        if (texPages.intersects(ctx.gpuColorPages.unionWith(ctx.gpuZPages)))
            return Reject(GSDx11RejectReason::TexHwOwnedOverlap);
        if (texPages.intersects(ctx.batchColorPages.unionWith(ctx.batchZPages)))
            return Reject(GSDx11RejectReason::TexBatchOverlap);
    }

    if (!computePrimBbox(batch).valid) return Reject(GSDx11RejectReason::DegenerateOrCulled);
    if (needDualSource && !ctx.supportsDualSourceBlend) return Reject(GSDx11RejectReason::CapabilityMissing);
    return {true, GSDx11RejectReason::Ok};
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
// 版本：v3（Q1 双 staging + 双 D3D11_QUERY_EVENT 异步回读与强制同步收割）
// v2/A4：host 侧 Read/WriteVram 已由后端委托 cpu_ swizzle 路径，本类内线性偏移仅为 UAV 侧占位；
// v2/A6：M1 UAV 路径不写深度（PS 只写颜色 UAV）；写 Z 收窄到二期 HW_RT（SV_Depth=float(zv)/16777216.0）。
// v1 来源：reply_12（r_2c6c945f7d7b2349/rc_09b9ba59a2af5f67）+ reply_26（A1，r_30a72e870a7b4206/rc_f9db10f56011582b）
#include "gs_dx11_vram.h"

#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cstring>
#include <intrin.h>

GSDx11Vram::~GSDx11Vram()
{
    Shutdown();
}

bool GSDx11Vram::Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device) noexcept
{
    Shutdown();
    if (hostVram == nullptr || vramSize == 0u || !device.Ready()) return false;

    ID3D11Device *dev = device.Device();
    if (dev == nullptr) return false;

    hostVram_ = hostVram;
    vramSize_ = std::min(vramSize, kGSDx11VramBytes);
    alignedSize_ = (vramSize_ + 15u) & ~15u;
    device_ = &device;

    const uint32_t numElements = alignedSize_ / 4u; // A1：对齐 HLSL RWStructuredBuffer<uint>（4B 步长）

    // 4 MiB 结构化 VRAM 缓冲（uint 元素，供 UAV 光栅读写与 SRV 纹理采样）
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = alignedSize_;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 4u;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = hostVram_;
    HRESULT hr = dev->CreateBuffer(&bd, &initData, gpuBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !gpuBuf_) { Shutdown(); return false; }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_UNKNOWN;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    srvd.Buffer.FirstElement = 0u;
    srvd.Buffer.NumElements = numElements;
    hr = dev->CreateShaderResourceView(gpuBuf_.Get(), &srvd, srv_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !srv_) { Shutdown(); return false; }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format = DXGI_FORMAT_UNKNOWN;
    uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0u;
    uavd.Buffer.NumElements = numElements;
    hr = dev->CreateUnorderedAccessView(gpuBuf_.Get(), &uavd, uav_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !uav_) { Shutdown(); return false; }

    // P1-1：只读纹理镜像（SRV-only，不含 UAV 绑定位），避免 gpuBuf 同绑 SRV/UAV 冲突。
    D3D11_BUFFER_DESC tbd{};
    tbd.ByteWidth = alignedSize_;
    tbd.Usage = D3D11_USAGE_DEFAULT;
    tbd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    tbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    tbd.StructureByteStride = 4u;
    hr = dev->CreateBuffer(&tbd, nullptr, texBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !texBuf_) { Shutdown(); return false; }

    D3D11_SHADER_RESOURCE_VIEW_DESC tsrvd{};
    tsrvd.Format = DXGI_FORMAT_UNKNOWN;
    tsrvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    tsrvd.Buffer.FirstElement = 0u;
    tsrvd.Buffer.NumElements = numElements;
    hr = dev->CreateShaderResourceView(texBuf_.Get(), &tsrvd, texSrv_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !texSrv_) { Shutdown(); return false; }

    // Q1：创建双 staging 缓冲 + 双 D3D11_QUERY_EVENT 围栏，供跨帧非阻塞轮换回读。
    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth = alignedSize_;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    D3D11_QUERY_DESC qd{};
    qd.Query = D3D11_QUERY_EVENT;
    qd.MiscFlags = 0u;

    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        hr = dev->CreateBuffer(&sd, nullptr, slots_[i].staging.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slots_[i].staging) { Shutdown(); return false; }

        hr = dev->CreateQuery(&qd, slots_[i].eventQuery.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slots_[i].eventQuery) { Shutdown(); return false; }

        slots_[i].pages.clearAll();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
    }

    writeSlot_ = 0u;
    nextSeq_ = 1ull;
    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    // R6-D5：新建 texBuf_ 内容未定义，强制首帧全量铺满。
    mirrorDirty_.setAll();
    mirrorNeedsFullSync_ = true;
    uavBound_ = false;
    stats_ = GSDx11VramStats{};
    return true;
}

void GSDx11Vram::SetSwizzleFlags(bool enableSwizzleC16, bool enableSwizzleZ32) noexcept
{
    enableSwizzleC16_ = enableSwizzleC16;
    enableSwizzleZ32_ = enableSwizzleZ32;
}

void GSDx11Vram::SetIncrementalMirror(bool enable) noexcept
{
    incrementalMirror_ = enable;
}

void GSDx11Vram::InvalidateTextureMirror() noexcept
{
    mirrorDirty_.setAll();
    mirrorNeedsFullSync_ = true;
}

void GSDx11Vram::NoteGpuWrites(const GSDx11PageSet &colorPages, const GSDx11PageSet &zPages) noexcept
{
    // R6-D5：GPU 写入同时记入回读页集与镜像脏页集；PullGpu 只清前者，CopyTextureMirror 只清后者。
    gpuColor_.orWith(colorPages);
    gpuZ_.orWith(zPages);
    mirrorDirty_.orWith(colorPages);
    mirrorDirty_.orWith(zPages);
}

void GSDx11Vram::Reset() noexcept
{
    // Reset 后 hostVram_ 即将整块推送覆盖 gpuBuf_，所有在途异步槽均已过时，必须作废以免回写污染。
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        slots_[i].pages.clearAll();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
    }
    writeSlot_ = 0u;
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    hostNewer_.setAll();
    // R6-D5：Reset 后强制下次镜像同步走整块 CopyResource，防止残留旧帧 texBuf_ 数据。
    InvalidateTextureMirror();
    PushGpu();
}

void GSDx11Vram::releaseStagingSlots() const noexcept
{
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        slots_[i].eventQuery.Reset();
        slots_[i].staging.Reset();
        slots_[i].pages.clearAll();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
    }
    writeSlot_ = 0u;
}

void GSDx11Vram::handleDeviceLost(const char *stage, HRESULT hr) const noexcept
{
    // 失败槽立即释放 COM 资源不留泄漏，并走既有 MarkLost 粘性失活路径阻止继续排队。
    releaseStagingSlots();
    // R6-D5：标记镜像失效，防止后续恢复态误走增量。
    mirrorDirty_.setAll();
    mirrorNeedsFullSync_ = true;
    uavBound_ = false;
    if (device_ != nullptr)
    {
        device_->MarkLost(false, stage, static_cast<long>(hr));
    }
}

void GSDx11Vram::Shutdown() noexcept
{
    if (device_ != nullptr && device_->Ready()) UnbindUav();
    releaseStagingSlots();
    uav_.Reset();
    srv_.Reset();
    texSrv_.Reset();
    texBuf_.Reset();
    gpuBuf_.Reset();
    hostVram_ = nullptr;
    vramSize_ = 0u;
    alignedSize_ = 0u;
    device_ = nullptr;
    nextSeq_ = 1ull;
    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    mirrorDirty_.clearAll();
    mirrorNeedsFullSync_ = true;
    uavBound_ = false;
}

bool GSDx11Vram::HasInFlightPull() const noexcept
{
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) return true;
    }
    return false;
}

GSDx11PageSet GSDx11Vram::InFlightPages() const noexcept
{
    GSDx11PageSet out{};
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) out.orWith(slots_[i].pages);
    }
    return out;
}

void GSDx11Vram::DiscardInFlightPages(const GSDx11PageSet &pages) const noexcept
{
    if (pages.isEmpty()) return;
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight)
        {
            slots_[i].pages.clearBits(pages);
        }
    }
}

void GSDx11Vram::UnbindUav() const noexcept
{
    if (device_ == nullptr || !device_->Ready()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    if (uavBound_)
    {
        // 解绑 OM UAV 槽位避免在绑定态下更新缓冲；懒重绑由后端在下次 Draw 前做
        ID3D11RenderTargetView *rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ID3D11DepthStencilView *dsv = nullptr;
        ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
        ID3D11UnorderedAccessView *nullUav = nullptr;
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &nullUav, nullptr);
        for (auto *rtv : rtvs) { if (rtv != nullptr) rtv->Release(); }
        if (dsv != nullptr) dsv->Release();
        uavBound_ = false;
    }

    // R6-D5：同步解绑 t0 与 t1（texSrv_），避免对 texBuf_ 执行 CopySubresourceRegion 时仍挂在 PS SRV 槽。
    ID3D11ShaderResourceView *nullSrvs[2]{nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 2u, nullSrvs);
}

void GSDx11Vram::PushGpu() noexcept
{
    if (!Ready() || hostNewer_.isEmpty()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    UnbindUav();

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    uint32_t uploaded = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!hostNewer_.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && hostNewer_.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte >= endByte) continue;

        D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
        ctx->UpdateSubresource(gpuBuf_.Get(), 0u, &box, hostVram_ + startByte, 0u, 0u);
        uploaded += (p - startPage);
    }

    // Q1：主机新写入并推往 GPU 的页，必须从所有在途旧异步槽的页集中剔除，
    // 防止旧帧 staging 稍后收割时把过期 GPU 数据覆写回 hostVram_。
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight)
        {
            slots_[i].pages.clearBits(hostNewer_);
        }
    }

    // R6-D5：Host→Local 上传改写了 gpuBuf_，清 hostNewer_ 前并入 mirrorDirty_，
    // 确保后续 CopyTextureMirror 将最新上传页同步至 texBuf_。
    mirrorDirty_.orWith(hostNewer_);
    gpuColor_.clearBits(hostNewer_);
    gpuZ_.clearBits(hostNewer_);
    hostNewer_.clearAll();
    ++stats_.pushCalls;
    stats_.pushPages += uploaded;
}

bool GSDx11Vram::buildMirrorCopyRuns(uint32_t maxPages,
                                     std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> &outRuns,
                                     uint32_t &outRunCount,
                                     uint32_t &outCopiedPages) const noexcept
{
    outRunCount = 0u;
    outCopiedPages = 0u;

    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!mirrorDirty_.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        // 仅当物理页号连续（字节区间首尾紧接）时合并为同一拷贝段
        while (p < maxPages && mirrorDirty_.test(p)) ++p;

        if (outRunCount >= kMaxMirrorIncrementalRuns)
        {
            // 连续段过多（>32）：回退整块 CopyResource，避免碎片化调用开销反超
            return false;
        }

        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t rawEnd = std::min(p * kGSDx11PageBytes, vramSize_);
        // StructuredBuffer<uint> 要求 D3D11_BOX 左右边界为 4B 倍数且不越出 alignedSize_
        const uint32_t endByte = std::min((rawEnd + 3u) & ~3u, alignedSize_);

        if (startByte >= endByte || (startByte & 3u) != 0u || (endByte & 3u) != 0u || endByte > alignedSize_)
        {
            return false;
        }

        outRuns[outRunCount++] = MirrorByteRange{startByte, endByte};
        outCopiedPages += (p - startPage);
    }
    return true;
}

void GSDx11Vram::updateMirrorIncremental(ID3D11DeviceContext *ctx,
                                         const std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> &runs,
                                         uint32_t runCount,
                                         uint32_t copiedPages) noexcept
{
    // 1D StructuredBuffer 仅沿 X 轴指定字节范围 [startByte, endByte)，DstX = startByte
    for (uint32_t i = 0u; i < runCount; ++i)
    {
        const D3D11_BOX srcBox{runs[i].startByte, 0u, 0u, runs[i].endByte, 1u, 1u};
        ctx->CopySubresourceRegion(texBuf_.Get(), 0u, runs[i].startByte, 0u, 0u,
                                   gpuBuf_.Get(), 0u, &srcBox);
    }

    // 仅清 mirrorDirty_，绝不触碰 gpuColor_/gpuZ_/hostNewer_
    mirrorDirty_.clearAll();
    ++stats_.mirrorIncrCopies;
    stats_.mirrorCopiedPages += copiedPages;
    stats_.mirrorCopyRegions += runCount;
}

void GSDx11Vram::CopyTextureMirror(bool forceFull) noexcept
{
    if (!Ready() || texBuf_ == nullptr || gpuBuf_ == nullptr) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    if (maxPages == 0u || alignedSize_ == 0u) return;

    // R6-D5：增量开启且已完成首帧全量、镜像脏页为空时直接跳过（0 字节流量）
    if (!forceFull && incrementalMirror_ && !mirrorNeedsFullSync_ && mirrorDirty_.isEmpty())
    {
        ++stats_.mirrorSkipped;
        return;
    }

    // 拷贝前解绑 u0 与 t0/t1，确保 gpuBuf_/texBuf_ 无绑定态冲突
    UnbindUav();

    const uint32_t dirtyPages = mirrorDirty_.count();
    // 开关关 / 首帧或失效全量 / 强制全量 / 脏页占比 >= 75% → 走整块 CopyResource
    const bool useFull = forceFull || !incrementalMirror_ || mirrorNeedsFullSync_ ||
                         dirtyPages >= maxPages || (dirtyPages * 4u >= maxPages * 3u);

    std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> runs{};
    uint32_t runCount = 0u;
    uint32_t copiedPages = 0u;

    bool doIncremental = !useFull;
    if (doIncremental)
    {
        if (!buildMirrorCopyRuns(maxPages, runs, runCount, copiedPages))
        {
            doIncremental = false;
        }
        else if (runCount == 0u)
        {
            // 防御兜底：dirtyPages>0 但所有置位均超出 maxPages 时直接清位返回
            mirrorDirty_.clearAll();
            ++stats_.mirrorSkipped;
            return;
        }
    }

    if (!doIncremental)
    {
        ctx->CopyResource(texBuf_.Get(), gpuBuf_.Get());
        mirrorDirty_.clearAll();
        mirrorNeedsFullSync_ = false;
        ++stats_.mirrorFullCopies;
        stats_.mirrorCopiedPages += maxPages;
        ++stats_.mirrorCopyRegions;
        return;
    }

    updateMirrorIncremental(ctx, runs, runCount, copiedPages);
}

bool GSDx11Vram::submitCopyToSlot(uint32_t slotIdx, const GSDx11PageSet &dirty, bool flushCtx) const noexcept
{
    if (!Ready() || dirty.isEmpty() || slotIdx >= kStagingSlotCount) return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    UnbindUav();

    StagingSlot &slot = slots_[slotIdx];
    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    if (dirty.count() >= maxPages)
    {
        ctx->CopyResource(slot.staging.Get(), gpuBuf_.Get());
    }
    else
    {
        // 只回拷连续脏页段，避免非全脏时搬运整块 4 MiB（节省 HD 4400 UMA 带宽）
        uint32_t p = 0u;
        while (p < maxPages)
        {
            if (!dirty.test(p)) { ++p; continue; }
            const uint32_t startPage = p;
            while (p < maxPages && dirty.test(p)) ++p;
            const uint32_t startByte = startPage * kGSDx11PageBytes;
            const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
            if (startByte >= endByte) continue;
            D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
            ctx->CopySubresourceRegion(slot.staging.Get(), 0u, startByte, 0u, 0u, gpuBuf_.Get(), 0u, &box);
        }
    }

    // 在当前槽末尾插入 EVENT 围栏并翻转槽位；flushCtx 确保异步命令立即递交核显执行
    ctx->End(slot.eventQuery.Get());
    if (flushCtx) ctx->Flush();

    slot.pages = dirty;
    slot.inFlight = true;
    slot.seq = nextSeq_++;
    writeSlot_ = (slotIdx + 1u) % kStagingSlotCount;

    // agx round5 复核（P1-5）：入队时只清掉本次实际提交拷贝的脏页，
    // 离屏/未命中 mask 的脏页继续保留在 gpuColor_/gpuZ_ 中。
    gpuColor_.clearBits(dirty);
    gpuZ_.clearBits(dirty);
    return true;
}

GSDx11Vram::HarvestResult GSDx11Vram::harvestSlot(uint32_t slotIdx, bool wait, bool &outCopied) const noexcept
{
    outCopied = false;
    if (slotIdx >= kStagingSlotCount) return HarvestResult::Error;
    StagingSlot &slot = slots_[slotIdx];
    if (!slot.inFlight) return HarvestResult::Ready;
    if (!Ready()) return HarvestResult::Error;

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return HarvestResult::Error;

    BOOL done = FALSE;
    if (wait)
    {
        // 强制同步路径：不带 DONOTWAIT 等待 GPU 完成；不用 Sleep 避免违反低延迟红线
        while (true)
        {
            HRESULT qhr = S_OK;
            qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), 0u);
            if (qhr == S_OK && done != FALSE) break;
            if (FAILED(qhr))
            {
                handleDeviceLost("VramPullQuerySync", qhr);
                return HarvestResult::Error;
            }
            YieldProcessor();
        }
    }
    else
    {
        // 非阻塞路径：DONOTWAIT 探测，未就绪立即返回并保留槽位。
        // 本机 SDK 10.0.22621 的 d3d11.h 未导出 D3D11_ASYNC_GETDATA_DONOTWAIT 常量，
        // 该异步 GetData 标志位值为 1（D3D11_MAP_FLAG_DO_NOT_WAIT 同值口径）。
        HRESULT qhr = S_OK;
        qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), 1u);
        if (qhr == S_FALSE || (qhr == S_OK && done == FALSE))
        {
            ++stats_.asyncPendingSkips;
            return HarvestResult::Pending;
        }
        if (FAILED(qhr))
        {
            handleDeviceLost("VramPullQueryAsync", qhr);
            return HarvestResult::Error;
        }
    }

    // 排除已被 CPU 新写入但尚未 PushGpu 的页，避免旧 GPU 帧覆盖新主机数据
    GSDx11PageSet effective = slot.pages;
    effective.clearBits(hostNewer_);
    if (effective.isEmpty())
    {
        slot.pages.clearAll();
        slot.inFlight = false;
        slot.seq = 0ull;
        return HarvestResult::Ready;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const UINT mapFlags = wait ? 0u : D3D11_MAP_FLAG_DO_NOT_WAIT;
    const HRESULT hr = ctx->Map(slot.staging.Get(), 0u, D3D11_MAP_READ, mapFlags, &mapped);
    if (!wait && hr == DXGI_ERROR_WAS_STILL_DRAWING)
    {
        // 驱动事件已 signaled 但 staging 尚未解绑：非阻塞态保留槽位下帧再探，不判丢失
        ++stats_.asyncPendingSkips;
        return HarvestResult::Pending;
    }
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        handleDeviceLost(wait ? "VramPullMapReadSync" : "VramPullMapReadAsync", hr);
        return HarvestResult::Error;
    }

    const auto *src = static_cast<const uint8_t *>(mapped.pData);
    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    uint32_t pulled = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!effective.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && effective.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte < endByte)
        {
            std::memcpy(hostVram_ + startByte, src + startByte, endByte - startByte);
            pulled += (p - startPage);
        }
    }
    ctx->Unmap(slot.staging.Get(), 0u);

    hostNewer_.clearBits(effective);
    slot.pages.clearAll();
    slot.inFlight = false;
    slot.seq = 0ull;

    ++stats_.pullCalls;
    stats_.pullPages += pulled;
    outCopied = (pulled > 0u);
    return HarvestResult::Ready;
}

bool GSDx11Vram::harvestInOrder(bool wait, bool &outCopiedAny) const noexcept
{
    outCopiedAny = false;
    // 收集所有在途槽并按提交序号 seq 升序排列，保证 hostVram_ 严格按时间顺序更新
    uint32_t order[kStagingSlotCount]{};
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) order[count++] = i;
    }
    if (count == 0u) return true;

    if (count == 2u && slots_[order[0]].seq > slots_[order[1]].seq)
    {
        std::swap(order[0], order[1]);
    }

    if (wait && device_ != nullptr && device_->Context() != nullptr)
    {
        // 同步收割前刷出命令缓冲，确保在途 EVENT 能被 GPU 执行
        device_->Context()->Flush();
    }

    for (uint32_t k = 0u; k < count; ++k)
    {
        bool copied = false;
        const HarvestResult r = harvestSlot(order[k], wait, copied);
        if (r == HarvestResult::Error) return false;
        if (r == HarvestResult::Pending)
        {
            // 旧槽未就绪时停止探测更新的槽，防止逆序落盘
            break;
        }
        if (copied) outCopiedAny = true;
    }
    return true;
}

void GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask) const noexcept
{
    if (!Ready()) return;

    // 第一步：强制同步排干所有在途异步槽，确保此前已清脏页位的 GPU 写入全部落回 hostVram_
    bool drainedAny = false;
    if (!harvestInOrder(/*wait=*/true, drainedAny)) return;

    // 第二步：计算剩余脏页（可选与 mask 求交），若为空则直接返回
    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (mask != nullptr) dirty = dirty.intersect(*mask);
    if (dirty.isEmpty()) return;

    const uint32_t slotIdx = writeSlot_;
    if (!submitCopyToSlot(slotIdx, dirty, /*flushCtx=*/true)) return;

    bool copied = false;
    (void)harvestSlot(slotIdx, /*wait=*/true, copied);
}

bool GSDx11Vram::pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept
{
    if (!Ready()) return false;

    // 第一步：非阻塞探测并收割已 signaled 的旧槽（可能把上一帧结果显示到 hostVram_）
    bool harvestedAny = false;
    if (!harvestInOrder(/*wait=*/false, harvestedAny)) return false;
    if (harvestedAny) ++stats_.asyncHarvestCalls;

    // 第二步：仅把当前 脏页 ∩ mask 提交到空闲槽；双槽全忙则跳过提交，保留脏页下帧再探（绝不回拷整帧 4MiB）
    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (mask != nullptr) dirty = dirty.intersect(*mask);
    if (dirty.isEmpty()) return harvestedAny;

    uint32_t freeSlot = kStagingSlotCount;
    for (uint32_t offset = 0u; offset < kStagingSlotCount; ++offset)
    {
        const uint32_t idx = (writeSlot_ + offset) % kStagingSlotCount;
        if (!slots_[idx].inFlight)
        {
            freeSlot = idx;
            break;
        }
    }
    if (freeSlot == kStagingSlotCount)
    {
        ++stats_.asyncBusySkips;
        return harvestedAny;
    }

    if (submitCopyToSlot(freeSlot, dirty, /*flushCtx=*/true))
    {
        ++stats_.asyncSubmitCalls;
    }
    return harvestedAny;
}

bool GSDx11Vram::ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                     uint32_t x, uint32_t y, uint32_t vramSize,
                                     uint32_t &outOffset, uint32_t &outBpp) const noexcept
{
    const uint32_t maskedPsm = psm & 0x3Fu;
    switch (maskedPsm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_Z32: case GS_PSM_Z24:
        outBpp = 4u;
        break;
    case GS_PSM_CT16: case GS_PSM_CT16S: case GS_PSM_Z16: case GS_PSM_Z16S:
        outBpp = 2u;
        break;
    default:
        return false; // 未支持 PSM 安全返回
    }

    // R6-D3：CT32/CT24 始终对齐 CPU Oracle 页/块/列 swizzle；
    // CT16/CT16S 与 Z32/Z24 仅在对应开关开启时走 Oracle，关时保留旧线性占位口径。
    const bool useSwizzle =
        (maskedPsm == GS_PSM_CT32 || maskedPsm == GS_PSM_CT24) ||
        ((maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S) && enableSwizzleC16_) ||
        ((maskedPsm == GS_PSM_Z32 || maskedPsm == GS_PSM_Z24) && enableSwizzleZ32_);

    if (useSwizzle)
    {
        if (const GSMem::PixelOffsetFn fn = GSMem::TargetPixelOffset(maskedPsm); fn != nullptr)
        {
            const uint64_t byteOff = fn(base, bw, x, y);
            if (byteOff + outBpp > vramSize) return false;
            outOffset = static_cast<uint32_t>(byteOff);
            return true;
        }
    }

    // 线性地址占位（旧口径；开关关闭时行为零改动）
    const uint32_t stridePx = (bw == 0u ? 1u : bw) * 64u;
    const uint64_t byteOff = static_cast<uint64_t>(base) * 256ull +
                             (static_cast<uint64_t>(y) * stridePx + x) * outBpp;
    if (byteOff + outBpp > vramSize) return false;
    outOffset = static_cast<uint32_t>(byteOff);
    return true;
}

uint32_t GSDx11Vram::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return 0u;
    pullGpuInternal(nullptr);

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return 0u;

    if (bpp == 2u)
    {
        uint16_t v16 = 0u;
        std::memcpy(&v16, hostVram_ + off, 2u);
        return v16;
    }
    uint32_t v32 = 0u;
    std::memcpy(&v32, hostVram_ + off, 4u);
    return (psm == GS_PSM_CT24 || psm == GS_PSM_Z24) ? (v32 & 0x00FFFFFFu) : v32;
}

void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return;

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return;

    if (bpp == 2u)
    {
        const uint16_t v16 = static_cast<uint16_t>(value & 0xFFFFu);
        std::memcpy(hostVram_ + off, &v16, 2u);
    }
    else if (psm == GS_PSM_CT24 || psm == GS_PSM_Z24)
    {
        uint32_t cur = 0u;
        std::memcpy(&cur, hostVram_ + off, 4u);
        cur = (cur & 0xFF000000u) | (value & 0x00FFFFFFu);
        std::memcpy(hostVram_ + off, &cur, 4u);
    }
    else
    {
        std::memcpy(hostVram_ + off, &value, 4u);
    }

    const uint32_t page = GSDx11PageSet::pageOfOffset(off);
    // 剔除在途异步槽中同一页，防止旧 GPU 数据回写覆盖本次主机写入
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) slots_[i].pages.clear(page);
    }
    hostNewer_.set(page);
    gpuColor_.clear(page);
    gpuZ_.clear(page);
}

void GSDx11Vram::SnapshotVram(std::vector<uint8_t> &out) const
{
    if (hostVram_ == nullptr || vramSize_ == 0u)
    {
        out.clear();
        return;
    }
    pullGpuInternal(nullptr);
    out.assign(hostVram_, hostVram_ + vramSize_);
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h
// R6-D2：非索引纹理（CT32/CT24/CT16/CT16S）最小自包含解码缓存（Texture2D + SRV，绑定 t1）。
// 不复用 CLUT 槽，不依赖 GSDx11PageSet / gs_dx11_pages.h，仅用 vramWriteEpoch 与 InvalidateVramCache 同步失效。
// 资源或格式探测失败仅粘性关闭本模块并回退基线/CPU，绝不触发整卡 OnDeviceLost。
#pragma once

#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <vector>
#include <wrl/client.h>

class GSDx11Device;

struct GSDx11NonIndexedTexStats
{
    uint64_t hits = 0ull;
    uint64_t misses = 0ull;
    uint64_t allocs = 0ull;
    uint64_t subrectReuses = 0ull;
    uint64_t evictions = 0ull;
    uint64_t invalidations = 0ull;
};

class GSDx11NonIndexedTexCache
{
public:
    static constexpr uint32_t kCapacity = 16u;
    static constexpr uint16_t kMaxTexDim = 1024u;

    GSDx11NonIndexedTexCache() noexcept = default;
    ~GSDx11NonIndexedTexCache() { Shutdown(); }

    GSDx11NonIndexedTexCache(const GSDx11NonIndexedTexCache &) = delete;
    GSDx11NonIndexedTexCache &operator=(const GSDx11NonIndexedTexCache &) = delete;

    // 探测 R8G8B8A8_UNORM 的 2D Texture Load/Sample 能力；失败仅粘性关闭本模块。
    bool Initialize(GSDx11Device &device, const uint8_t *hostVram, uint32_t vramSize) noexcept;
    void Shutdown() noexcept;
    void Reset() noexcept;

    // VRAM 发生写入或 TextureFlush 时调用：仅标记槽位逻辑失效，保留已分配 Texture2D 以便后续子矩形复用。
    void InvalidateVramCache() noexcept;

    bool Ready() const noexcept { return ready_ && !stickyFallback_; }
    bool StickyFallback() const noexcept { return stickyFallback_; }
    const char *LastError() const noexcept { return lastError_; }
    const GSDx11NonIndexedTexStats &Stats() const noexcept { return stats_; }

    static bool IsSupportedPsm(uint8_t psm) noexcept
    {
        return psm == GS_PSM_CT32 || psm == GS_PSM_CT24 ||
               psm == GS_PSM_CT16 || psm == GS_PSM_CT16S;
    }

    // 获取或构建 (tbp0, tbw, psm, width, height, vramWriteEpoch) 对应的 R8G8B8A8_UNORM SRV（绑定 t1）。
    // 键刻意不包含 ta0 / ta1 / aem / clutEpoch（CT24/CT16 Alpha 规则在 HLSL ApplyNonIndexedTexAlpha 实时展开）。
    ID3D11ShaderResourceView *EnsureTexSrv(const GSTex0Reg &tex0, uint16_t width, uint16_t height,
                                           uint32_t vramWriteEpoch) noexcept;

private:
    struct TexKey
    {
        uint32_t tbp0 = 0u;
        uint8_t tbw = 0u;
        uint8_t psm = 0u;
        uint16_t width = 0u;
        uint16_t height = 0u;
        uint32_t vramEpoch = 0u;

        bool operator==(const TexKey &o) const noexcept
        {
            return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm &&
                   width == o.width && height == o.height && vramEpoch == o.vramEpoch;
        }
    };

    struct TexSlot
    {
        bool valid = false;
        TexKey key{};
        uint64_t lastUseSeq = 0ull;
        uint16_t allocW = 0u;
        uint16_t allocH = 0u;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    void MarkStickyFallback(const char *reason) noexcept;
    bool RecreateSlot(TexSlot &slot, uint16_t width, uint16_t height) noexcept;
    void DecodeToRgba8(const GSTex0Reg &tex0, uint16_t width, uint16_t height, uint32_t *dstRgba) const noexcept;

    GSDx11Device *device_ = nullptr;
    const uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;

    bool ready_ = false;
    bool stickyFallback_ = false;
    char lastError_[160]{};

    std::array<TexSlot, kCapacity> slots_{};
    std::vector<uint32_t> scratchRgba_;
    uint64_t useSeq_ = 0ull;
    GSDx11NonIndexedTexStats stats_{};
};
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.cpp
// R6-D2：CT32 / CT24 / CT16 / CT16S 非索引纹理经 GSMem 解 swizzle 上传为行优先 R8G8B8A8_UNORM。
#include "gs_dx11_non_indexed_tex.h"

#include "gs_dx11_device.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <limits>

namespace
{
// 将 16-bit RGBA5551 展开为行优先 R8G8B8A8_UNORM 字节序（小端 uint32_t: R|G<<8|B<<16|A<<24）。
// Alpha 仅编码原始 1-bit（0xFF 表示 A=1，0x00 表示 A=0），与 HLSL ApplyNonIndexedTexAlpha 的
// `outCol.a >= 0x80u ? ta1 : ((aem && rgbZero) ? 0u : ta0)` 精确对齐，避免 ta0/ta1/aem 进入缓存键。
inline uint32_t ExpandCt16ToRgba8(uint32_t raw16) noexcept
{
    const uint32_t r = (raw16 & 0x1Fu) << 3u;
    const uint32_t g = ((raw16 >> 5u) & 0x1Fu) << 3u;
    const uint32_t b = ((raw16 >> 10u) & 0x1Fu) << 3u;
    const uint32_t a = ((raw16 >> 15u) & 1u) != 0u ? 0xFFu : 0x00u;
    return r | (g << 8u) | (b << 16u) | (a << 24u);
}
} // namespace

void GSDx11NonIndexedTexCache::MarkStickyFallback(const char *reason) noexcept
{
    stickyFallback_ = true;
    ready_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "non_indexed_tex_fallback");
}

bool GSDx11NonIndexedTexCache::Initialize(GSDx11Device &device, const uint8_t *hostVram, uint32_t vramSize) noexcept
{
    Shutdown();
    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = vramSize;
    stickyFallback_ = false;
    lastError_[0] = '\0';

    if (!device.Ready() || device.Device() == nullptr || device.Context() == nullptr ||
        hostVram_ == nullptr || vramSize_ == 0u)
    {
        MarkStickyFallback("Device or hostVram not ready");
        return false;
    }

    // 能力探测：核实 HD 4400 / 目标驱动支持 R8G8B8A8_UNORM 的 2D Texture Load 与 Sample
    UINT sup = 0u;
    const UINT req = D3D11_FORMAT_SUPPORT_TEXTURE2D |
                     D3D11_FORMAT_SUPPORT_SHADER_LOAD |
                     D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
    if (FAILED(device.Device()->CheckFormatSupport(DXGI_FORMAT_R8G8B8A8_UNORM, &sup)) || (sup & req) != req)
    {
        MarkStickyFallback("DXGI_FORMAT_R8G8B8A8_UNORM Texture2D Load/Sample unsupported");
        return false;
    }

    useSeq_ = 0ull;
    stats_ = GSDx11NonIndexedTexStats{};
    ready_ = true;
    return true;
}

void GSDx11NonIndexedTexCache::Shutdown() noexcept
{
    for (auto &s : slots_)
    {
        s.srv.Reset();
        s.tex.Reset();
        s.valid = false;
        s.allocW = 0u;
        s.allocH = 0u;
        s.lastUseSeq = 0ull;
    }
    scratchRgba_.clear();
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    ready_ = false;
}

void GSDx11NonIndexedTexCache::Reset() noexcept
{
    useSeq_ = 0ull;
    InvalidateVramCache();
}

void GSDx11NonIndexedTexCache::InvalidateVramCache() noexcept
{
    for (auto &s : slots_)
    {
        s.valid = false;
    }
    ++stats_.invalidations;
}

bool GSDx11NonIndexedTexCache::RecreateSlot(TexSlot &slot, uint16_t width, uint16_t height) noexcept
{
    slot.srv.Reset();
    slot.tex.Reset();
    slot.valid = false;
    slot.allocW = 0u;
    slot.allocH = 0u;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(device_->Device()->CreateTexture2D(&td, nullptr, slot.tex.GetAddressOf())))
    {
        MarkStickyFallback("CreateTexture2D(nonIndexed R8G8B8A8_UNORM) failed");
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1u;
    if (FAILED(device_->Device()->CreateShaderResourceView(slot.tex.Get(), &srvd, slot.srv.GetAddressOf())))
    {
        slot.tex.Reset();
        MarkStickyFallback("CreateShaderResourceView(nonIndexed) failed");
        return false;
    }

    slot.allocW = width;
    slot.allocH = height;
    ++stats_.allocs;
    return true;
}

void GSDx11NonIndexedTexCache::DecodeToRgba8(const GSTex0Reg &tex0, uint16_t width, uint16_t height,
                                             uint32_t *dstRgba) const noexcept
{
    // GSMem Read* 签名接受非 const uint8_t*（只读不写），此处去 const 适配既有接口
    uint8_t *vram = const_cast<uint8_t *>(hostVram_);
    const uint32_t safeBw = (tex0.tbw == 0u) ? 1u : static_cast<uint32_t>(tex0.tbw);
    const uint32_t tbp0 = tex0.tbp0;

    switch (tex0.psm)
    {
    case GS_PSM_CT32:
        for (uint32_t y = 0u; y < height; ++y)
        {
            uint32_t *row = dstRgba + static_cast<size_t>(y) * width;
            for (uint32_t x = 0u; x < width; ++x)
            {
                row[x] = GSMem::ReadCT32(vram, tbp0, safeBw, x, y);
            }
        }
        break;
    case GS_PSM_CT24:
        for (uint32_t y = 0u; y < height; ++y)
        {
            uint32_t *row = dstRgba + static_cast<size_t>(y) * width;
            for (uint32_t x = 0u; x < width; ++x)
            {
                // 高 8 位填 0xFF 占位；实际 CT24 Alpha 由 HLSL 按当前 ta0/aem 实时覆盖
                row[x] = (GSMem::ReadCT24(vram, tbp0, safeBw, x, y) & 0x00FFFFFFu) | 0xFF000000u;
            }
        }
        break;
    case GS_PSM_CT16:
        for (uint32_t y = 0u; y < height; ++y)
        {
            uint32_t *row = dstRgba + static_cast<size_t>(y) * width;
            for (uint32_t x = 0u; x < width; ++x)
            {
                row[x] = ExpandCt16ToRgba8(GSMem::ReadCT16(vram, tbp0, safeBw, x, y));
            }
        }
        break;
    case GS_PSM_CT16S:
        for (uint32_t y = 0u; y < height; ++y)
        {
            uint32_t *row = dstRgba + static_cast<size_t>(y) * width;
            for (uint32_t x = 0u; x < width; ++x)
            {
                row[x] = ExpandCt16ToRgba8(GSMem::ReadCT16S(vram, tbp0, safeBw, x, y));
            }
        }
        break;
    default:
        break;
    }
}

ID3D11ShaderResourceView *GSDx11NonIndexedTexCache::EnsureTexSrv(const GSTex0Reg &tex0,
                                                                 uint16_t width, uint16_t height,
                                                                 uint32_t vramWriteEpoch) noexcept
{
    if (!Ready() || device_ == nullptr || device_->Device() == nullptr || device_->Context() == nullptr ||
        hostVram_ == nullptr)
    {
        return nullptr;
    }
    if (!IsSupportedPsm(tex0.psm) || width == 0u || height == 0u || width > kMaxTexDim || height > kMaxTexDim)
    {
        return nullptr;
    }

    const TexKey key{tex0.tbp0, tex0.tbw, tex0.psm, width, height, vramWriteEpoch};
    ++useSeq_;

    // 1. 命中检查：键不含 ta0/ta1/aem/clutEpoch，直接复用 SRV
    for (auto &s : slots_)
    {
        if (s.valid && s.key == key && s.srv != nullptr)
        {
            s.lastUseSeq = useSeq_;
            ++stats_.hits;
            return s.srv.Get();
        }
    }
    ++stats_.misses;

    // 2. 选槽策略：
    //    (a) 优先复用已失效且物理尺寸 >= (width, height) 中面积最小的槽（走子矩形上传，省 CreateTexture2D）；
    //    (b) 其次选尚未分配的空槽；
    //    (c) 槽满按 LRU（lastUseSeq 最小）淘汰。
    TexSlot *victim = nullptr;
    uint32_t bestArea = UINT32_MAX;
    for (auto &s : slots_)
    {
        if (!s.valid && s.tex != nullptr && s.allocW >= width && s.allocH >= height)
        {
            const uint32_t area = static_cast<uint32_t>(s.allocW) * static_cast<uint32_t>(s.allocH);
            if (area < bestArea)
            {
                bestArea = area;
                victim = &s;
            }
        }
    }
    if (victim == nullptr)
    {
        for (auto &s : slots_)
        {
            if (!s.valid && s.tex == nullptr)
            {
                victim = &s;
                break;
            }
        }
    }
    if (victim == nullptr)
    {
        victim = &slots_[0];
        for (auto &s : slots_)
        {
            if (s.lastUseSeq < victim->lastUseSeq)
            {
                victim = &s;
            }
        }
        if (victim->valid) ++stats_.evictions;
    }

    // 3. 物理尺寸不足或首次分配时重建 Texture2D+SRV；大槽可直接复用并走子矩形上传
    const bool needAlloc = (victim->tex == nullptr || victim->srv == nullptr ||
                            victim->allocW < width || victim->allocH < height);
    if (needAlloc)
    {
        if (!RecreateSlot(*victim, width, height))
        {
            return nullptr;
        }
    }
    else if (victim->allocW != width || victim->allocH != height)
    {
        ++stats_.subrectReuses;
    }

    // 4. 经 GSMem 解 swizzle 至线性 RGBA8 暂存缓冲
    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (scratchRgba_.size() < pixelCount) scratchRgba_.resize(pixelCount);
    DecodeToRgba8(tex0, width, height, scratchRgba_.data());

    // 5. 大槽复用走 D3D11_BOX 子矩形 UpdateSubresource；同尺寸直接整图上传。
    //    HLSL 端按逻辑 g_texSize.xy 配合整数 Load 采样，不受底层物理 allocW/allocH 影响。
    const UINT rowPitch = static_cast<UINT>(width) * sizeof(uint32_t);
    if (victim->allocW == width && victim->allocH == height)
    {
        device_->Context()->UpdateSubresource(victim->tex.Get(), 0u, nullptr, scratchRgba_.data(), rowPitch, 0u);
    }
    else
    {
        const D3D11_BOX box{0u, 0u, 0u, width, height, 1u};
        device_->Context()->UpdateSubresource(victim->tex.Get(), 0u, &box, scratchRgba_.data(), rowPitch, 0u);
    }

    victim->valid = true;
    victim->key = key;
    victim->lastUseSeq = useSeq_;
    return victim->srv.Get();
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp
// Q2：CLUT 512 项环形 R32_UINT 纹理 + R8_UINT 索引纹理缓存。
// 索引/调色板像素一律走仓库 GSMem ReadP8/ReadP4/ReadCT32/ReadCT16 等访问器，
// 保证与 CPU 后端 swizzle 口径零偏差；不在 HLSL 重复实现 swizzle。
#include "gs_dx11_clut_state.h"

#include "gs_dx11_device.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace
{
bool IsT4Family(uint8_t psm) noexcept
{
    return psm == GS_PSM_T4 || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

bool IsClut16Psm(uint32_t cpsm) noexcept
{
    return cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
}

// 将 16-bit RGBA5551 打包为 R32_UINT：低 24 位存展开 RGB8，bit24 保留原始 1-bit Alpha。
// Alpha 的 ta0/ta1/aem 展开延迟到 HLSL，避免只改 TEXA 不重发 LoadClut 时颜色过时。
inline uint32_t PackClut16ToR32(uint32_t raw16) noexcept
{
    const uint32_t r = (raw16 & 0x1Fu) << 3u;
    const uint32_t g = ((raw16 >> 5u) & 0x1Fu) << 3u;
    const uint32_t b = ((raw16 >> 10u) & 0x1Fu) << 3u;
    const uint32_t aBit = (raw16 >> 15u) & 1u;
    return r | (g << 8u) | (b << 16u) | (aBit << 24u);
}
} // namespace

void GSDx11ClutState::MarkStickyFallback(const char *reason) noexcept
{
    stickyFallback_ = true;
    ready_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "clut_fallback");
}

bool GSDx11ClutState::Initialize(GSDx11Device &device, const uint8_t *hostVram,
                                 uint32_t vramSize, uint32_t clutSlots) noexcept
{
    Shutdown();
    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = vramSize;
    clutSlots_ = std::clamp<uint32_t>(clutSlots, 8u, 256u);
    stickyFallback_ = false;
    lastError_[0] = '\0';

    if (!device.Ready() || device.Device() == nullptr || device.Context() == nullptr ||
        hostVram_ == nullptr || vramSize_ == 0u)
    {
        MarkStickyFallback("Device or hostVram not ready");
        return false;
    }

    ID3D11Device *dev = device.Device();

    // 能力探测：核实 HD 4400 / 目标驱动支持 R32_UINT 与 R8_UINT 的 2D Texture Load
    UINT sup32 = 0u;
    UINT sup8 = 0u;
    const UINT reqFlags = D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_LOAD;
    if (FAILED(dev->CheckFormatSupport(DXGI_FORMAT_R32_UINT, &sup32)) || (sup32 & reqFlags) != reqFlags)
    {
        MarkStickyFallback("DXGI_FORMAT_R32_UINT Texture2D Load unsupported");
        return false;
    }
    if (FAILED(dev->CheckFormatSupport(DXGI_FORMAT_R8_UINT, &sup8)) || (sup8 & reqFlags) != reqFlags)
    {
        MarkStickyFallback("DXGI_FORMAT_R8_UINT Texture2D Load unsupported");
        return false;
    }

    // 创建 512 x clutSlots R32_UINT 环形 CLUT 纹理（默认 512x64x4B = 128 KiB）
    D3D11_TEXTURE2D_DESC td{};
    td.Width = kEntriesPerSlot;
    td.Height = clutSlots_;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_R32_UINT;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    std::vector<uint32_t> initZeros(static_cast<size_t>(kEntriesPerSlot) * clutSlots_, 0u);
    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = initZeros.data();
    initData.SysMemPitch = kEntriesPerSlot * sizeof(uint32_t);

    if (FAILED(dev->CreateTexture2D(&td, &initData, clutTex_.GetAddressOf())))
    {
        MarkStickyFallback("CreateTexture2D(clutTex) failed");
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_R32_UINT;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1u;
    if (FAILED(dev->CreateShaderResourceView(clutTex_.Get(), &srvd, clutSrv_.GetAddressOf())))
    {
        MarkStickyFallback("CreateShaderResourceView(clutSrv) failed");
        clutTex_.Reset();
        return false;
    }

    shadowClut_.fill(0u);
    currentSlot_ = 0u;
    clutEpoch_ = 1u;
    hasUploadedAny_ = false;
    cbp0Valid_ = false;
    cbp1Valid_ = false;
    csm2MemoValid_ = false;
    ready_ = true;
    return true;
}

void GSDx11ClutState::Shutdown() noexcept
{
    for (auto &e : idxCache_)
    {
        e.srv.Reset();
        e.tex.Reset();
        e.valid = false;
        e.allocW = 0u;
        e.allocH = 0u;
    }
    clutSrv_.Reset();
    clutTex_.Reset();
    scratchIdx_.clear();
    device_ = nullptr;
    ready_ = false;
}

void GSDx11ClutState::Reset() noexcept
{
    shadowClut_.fill(0u);
    currentSlot_ = 0u;
    ++clutEpoch_;
    hasUploadedAny_ = false;
    csm1Slot_ = 0u;
    csm1Epoch_ = 0u;
    csm2Slot_ = 0u;
    csm2Epoch_ = 0u;
    cbp0_ = 0u;
    cbp1_ = 0u;
    cbp0Valid_ = false;
    cbp1Valid_ = false;
    csm2MemoValid_ = false;
    InvalidateVramCache();
}

void GSDx11ClutState::InvalidateVramCache() noexcept
{
    // VRAM 内容变更使索引纹理缓存与 CSM2 备忘录失效；shadowClut_ 保留直到下次 CLD 加载
    for (auto &e : idxCache_)
    {
        e.valid = false;
    }
    csm2MemoValid_ = false;
}

uint32_t GSDx11ClutState::ReadClutEntryPacked(uint32_t cpsm, uint32_t cbp, uint32_t bw,
                                              uint32_t x, uint32_t y) const noexcept
{
    if (hostVram_ == nullptr) return 0u;
    const uint32_t safeBw = (bw == 0u) ? 1u : bw;
    // GSMem Read* 形参为非 const u8*（只读不写），此处去 const 适配既有签名，不改 GSMem。
    uint8_t *vram = const_cast<uint8_t*>(hostVram_);
    switch (cpsm)
    {
    case GS_PSM_CT32:
        return GSMem::ReadCT32(vram, cbp, safeBw, x, y);
    case GS_PSM_CT24:
        return GSMem::ReadCT24(vram, cbp, safeBw, x, y);
    case GS_PSM_CT16:
        return PackClut16ToR32(GSMem::ReadCT16(vram, cbp, safeBw, x, y));
    case GS_PSM_CT16S:
        return PackClut16ToR32(GSMem::ReadCT16S(vram, cbp, safeBw, x, y));
    default:
        return 0u;
    }
}

uint8_t GSDx11ClutState::ReadIndexedTexel(uint8_t psm, uint32_t tbp0, uint32_t tbw,
                                          uint32_t x, uint32_t y) const noexcept
{
    if (hostVram_ == nullptr) return 0u;
    const uint32_t safeBw = (tbw == 0u) ? 1u : tbw;
    uint8_t *vram = const_cast<uint8_t*>(hostVram_);
    switch (psm)
    {
    case GS_PSM_T8:  return static_cast<uint8_t>(GSMem::ReadP8(vram, tbp0, safeBw, x, y) & 0xFFu);
    case GS_PSM_T4:  return static_cast<uint8_t>(GSMem::ReadP4(vram, tbp0, safeBw, x, y) & 0x0Fu);
    case GS_PSM_T8H: return static_cast<uint8_t>(GSMem::ReadP8H(vram, tbp0, safeBw, x, y) & 0xFFu);
    case GS_PSM_T4HL:return static_cast<uint8_t>(GSMem::ReadP4HL(vram, tbp0, safeBw, x, y) & 0x0Fu);
    case GS_PSM_T4HH:return static_cast<uint8_t>(GSMem::ReadP4HH(vram, tbp0, safeBw, x, y) & 0x0Fu);
    default:         return 0u;
    }
}

bool GSDx11ClutState::UploadClutRow(uint32_t slot, const uint32_t *entries512) noexcept
{
    if (!Ready() || device_ == nullptr || device_->Context() == nullptr || clutTex_ == nullptr)
        return false;

    // R7-5：槽环回写到 CSM2 备忘录所在行时，备忘录已被覆写，必须失效。
    if (csm2MemoValid_ && slot == csm2MemoSlot_) csm2MemoValid_ = false;

    D3D11_BOX box{};
    box.left = 0u;
    box.right = kEntriesPerSlot;
    box.top = slot;
    box.bottom = slot + 1u;
    box.front = 0u;
    box.back = 1u;

    device_->Context()->UpdateSubresource(
        clutTex_.Get(), 0u, &box, entries512, kEntriesPerSlot * sizeof(uint32_t), 0u);
    hasUploadedAny_ = true;
    return true;
}

bool GSDx11ClutState::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut,
                               uint32_t vramWriteEpoch, uint32_t &outSlot, uint32_t &outEpoch) noexcept
{
    if (!Ready()) return false;

    // 1. 解析 CLD 加载门控（0=不加载, 1=总加载, 2=总加载+写CBP0, 3=总加载+写CBP1,
    //    4=CBP!=CBP0才加载, 5=CBP!=CBP1才加载）
    bool shouldLoad = false;
    switch (tex0.cld)
    {
    case 0u: shouldLoad = false; break;
    case 1u: shouldLoad = true; break;
    case 2u: shouldLoad = true; cbp0_ = tex0.cbp; cbp0Valid_ = true; break;
    case 3u: shouldLoad = true; cbp1_ = tex0.cbp; cbp1Valid_ = true; break;
    case 4u:
        if (!cbp0Valid_ || cbp0_ != tex0.cbp) { shouldLoad = true; cbp0_ = tex0.cbp; cbp0Valid_ = true; }
        break;
    case 5u:
        if (!cbp1Valid_ || cbp1_ != tex0.cbp) { shouldLoad = true; cbp1_ = tex0.cbp; cbp1Valid_ = true; }
        break;
    default:
        shouldLoad = true;
        break;
    }

    if (!shouldLoad)
    {
        // R7-3：CSM1 未加载（CLD=0/4/5 命中备忘录）时，返回 CSM1 自己的上次槽号；
        // 不能沿用 currentSlot_，否则 CSM2 绘制后会错采 CSM2 临时槽。
        if (!hasUploadedAny_)
        {
            if (!UploadClutRow(currentSlot_, shadowClut_.data()))
            {
                MarkStickyFallback("Initial CLUT upload failed");
                return false;
            }
            csm1Slot_ = currentSlot_;
            csm1Epoch_ = clutEpoch_;
        }
        outSlot = csm1Slot_;
        outEpoch = csm1Epoch_;
        return true;
    }

    const bool isT4 = IsT4Family(tex0.psm);
    const uint32_t count = isT4 ? 16u : 256u;
    const bool clut16 = IsClut16Psm(tex0.cpsm);

    // 2. CSM2（csm != 0）：直接按 texclut(cbw/cou/cov) 线性读出至临时行，不覆盖 CSM1 shadowClut_
    if (tex0.csm != 0u)
    {
        return EnsureCsm2ForDraw(tex0, texclut, vramWriteEpoch, outSlot, outEpoch);
    }

    // 3. CSM1（csm == 0）：按硬件块内布局写入持久化 512 项 shadowClut_
    const uint32_t entryMask = clut16 ? 0x1FFu : 0xFFu;
    const uint32_t csaOffset = clut16
                                   ? (static_cast<uint32_t>(tex0.csa & 0x1Fu) * 16u)
                                   : (isT4 ? (static_cast<uint32_t>(tex0.csa & 0xFu) * 16u) : 0u);

    for (uint32_t i = 0u; i < count; ++i)
    {
        uint32_t cx = 0u;
        uint32_t cy = 0u;
        if (isT4)
        {
            // CSM1 T4：8x2 块排列
            cx = i & 7u;
            cy = i >> 3u;
        }
        else
        {
            // CSM1 T8：16x16 排列，硬件 bit3 与 bit4 交换（每 32 项内两段 8 项对调）
            const uint32_t swiz = (i & 0xE7u) | ((i & 0x08u) << 1u) | ((i & 0x10u) >> 1u);
            cx = swiz & 0xFu;
            cy = swiz >> 4u;
        }
        const uint32_t packed = ReadClutEntryPacked(tex0.cpsm, tex0.cbp, 1u, cx, cy);
        shadowClut_[(csaOffset + i) & entryMask] = packed;
    }

    // 推进槽环并上传 512 项整行（2 KiB），不与前序未完成 Draw 竞争同一槽位
    currentSlot_ = (currentSlot_ + 1u) % clutSlots_;
    ++clutEpoch_;
    if (!UploadClutRow(currentSlot_, shadowClut_.data()))
    {
        MarkStickyFallback("UploadClutRow(CSM1) failed");
        return false;
    }
    csm1Slot_ = currentSlot_;
    csm1Epoch_ = clutEpoch_;
    outSlot = currentSlot_;
    outEpoch = clutEpoch_;
    return true;
}

bool GSDx11ClutState::EnsureCsm2ForDraw(const GSTex0Reg &tex0, const GSTexClutReg &texclut,
                                        uint32_t vramWriteEpoch, uint32_t &outSlot, uint32_t &outEpoch) noexcept
{
    if (!Ready()) return false;

    const bool hit = csm2MemoValid_ &&
                     csm2MemoEpoch_ == csm2Epoch_ &&
                     csm2MemoCbp_ == tex0.cbp &&
                     csm2MemoCpsm_ == tex0.cpsm &&
                     csm2MemoPsm_ == tex0.psm &&
                     csm2MemoCbw_ == texclut.cbw &&
                     csm2MemoCou_ == texclut.cou &&
                     csm2MemoCov_ == texclut.cov;
    if (hit)
    {
        outSlot = csm2MemoSlot_;
        outEpoch = csm2Epoch_;
        return true;
    }

    const bool isT4 = IsT4Family(tex0.psm);
    const uint32_t count = isT4 ? 16u : 256u;
    const uint32_t bw = (texclut.cbw == 0u) ? 1u : static_cast<uint32_t>(texclut.cbw);
    const uint32_t baseX = static_cast<uint32_t>(texclut.cou) * 16u;
    const uint32_t baseY = static_cast<uint32_t>(texclut.cov);

    std::array<uint32_t, kEntriesPerSlot> csm2Row{};
    for (uint32_t i = 0u; i < count; ++i)
    {
        csm2Row[i] = ReadClutEntryPacked(tex0.cpsm, tex0.cbp, bw, baseX + i, baseY);
    }

    // R7-3：CSM2 走独立游标，不占用 CSM1 currentSlot_；避免回环后 CSM1 错采临时槽。
    csm2Slot_ = (csm2Slot_ + 1u) % clutSlots_;
    ++csm2Epoch_;
    if (!UploadClutRow(csm2Slot_, csm2Row.data()))
    {
        MarkStickyFallback("UploadClutRow(CSM2) failed");
        return false;
    }

    csm2MemoValid_ = true;
    csm2MemoEpoch_ = csm2Epoch_;
    csm2MemoCbp_ = tex0.cbp;
    csm2MemoCpsm_ = tex0.cpsm;
    csm2MemoPsm_ = tex0.psm;
    csm2MemoCbw_ = texclut.cbw;
    csm2MemoCou_ = texclut.cou;
    csm2MemoCov_ = texclut.cov;
    csm2MemoSlot_ = csm2Slot_;

    outSlot = csm2Slot_;
    outEpoch = csm2Epoch_;
    return true;
}

ID3D11ShaderResourceView *GSDx11ClutState::EnsureIndexedTexSrv(const GSTex0Reg &tex0,
                                                               uint16_t width, uint16_t height,
                                                               uint32_t vramWriteEpoch) noexcept
{
    if (!Ready() || device_ == nullptr || device_->Device() == nullptr || device_->Context() == nullptr)
        return nullptr;
    if (width == 0u || height == 0u || width > 1024u || height > 1024u)
        return nullptr;

    const IdxTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, width, height, vramWriteEpoch};
    ++useSeq_;

    // 1. 缓存命中检查：同 (tbp0, tbw, psm, w, h, vramWriteEpoch) 直接复用 SRV
    for (auto &e : idxCache_)
    {
        if (e.valid && e.key == key && e.srv != nullptr)
        {
            e.lastUseSeq = useSeq_;
            return e.srv.Get();
        }
    }

    // 2. 优先复用同尺寸的失效槽（省去 CreateTexture2D），否则按 LRU 淘汰最旧槽
    IdxTexEntry *victim = nullptr;
    for (auto &e : idxCache_)
    {
        if (!e.valid && e.tex != nullptr && e.allocW == width && e.allocH == height)
        {
            victim = &e;
            break;
        }
    }
    if (victim == nullptr)
    {
        victim = &idxCache_[0];
        for (auto &e : idxCache_)
        {
            if (!e.valid && e.tex == nullptr)
            {
                victim = &e;
                break;
            }
            if (e.lastUseSeq < victim->lastUseSeq)
            {
                victim = &e;
            }
        }
    }

    // 3. 首次分配或尺寸变化时创建 R8_UINT 2D 纹理与 SRV（失败仅粘性关闭 CLUT）
    if (victim->tex == nullptr || victim->allocW != width || victim->allocH != height)
    {
        victim->srv.Reset();
        victim->tex.Reset();

        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1u;
        td.ArraySize = 1u;
        td.Format = DXGI_FORMAT_R8_UINT;
        td.SampleDesc.Count = 1u;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(device_->Device()->CreateTexture2D(&td, nullptr, victim->tex.GetAddressOf())))
        {
            MarkStickyFallback("CreateTexture2D(idxTex R8_UINT) failed");
            return nullptr;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format = DXGI_FORMAT_R8_UINT;
        srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvd.Texture2D.MipLevels = 1u;
        if (FAILED(device_->Device()->CreateShaderResourceView(victim->tex.Get(), &srvd, victim->srv.GetAddressOf())))
        {
            victim->tex.Reset();
            MarkStickyFallback("CreateShaderResourceView(idxSrv) failed");
            return nullptr;
        }
        victim->allocW = width;
        victim->allocH = height;
    }

    // 4. 经 GSMem 逐像素解 swizzle 写入线性 R8 缓冲并上传至 t2
    const size_t totalBytes = static_cast<size_t>(width) * height;
    if (scratchIdx_.size() < totalBytes) scratchIdx_.resize(totalBytes);

    for (uint32_t y = 0u; y < height; ++y)
    {
        uint8_t *dstRow = scratchIdx_.data() + static_cast<size_t>(y) * width;
        for (uint32_t x = 0u; x < width; ++x)
        {
            dstRow[x] = ReadIndexedTexel(tex0.psm, tex0.tbp0, tex0.tbw, x, y);
        }
    }

    device_->Context()->UpdateSubresource(
        victim->tex.Get(), 0u, nullptr, scratchIdx_.data(), width, 0u);

    victim->valid = true;
    victim->key = key;
    victim->lastUseSeq = useSeq_;
    return victim->srv.Get();
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp
// 来源：reply_05（r_3feae65422dedc5e/rc_c0616bb33dbe25d3，4 Neon）基础解析
//       + reply_21（补读同步追加上游别名与新项，r_fb9772423daa866e/rc_7ad6b01671118d6a，4 Neon）
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <string>

namespace
{
std::string ReadEnvRaw(const char *name)
{
    if (name == nullptr) return {};
#if defined(_MSC_VER)
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr) return {};
    std::string out(buf);
    std::free(buf);
    return out;
#else
    const char *val = std::getenv(name);
    return val != nullptr ? std::string(val) : std::string{};
#endif
}

std::string NormalizeToken(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())) != 0) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0) s.pop_back();
    for (char &ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

bool ParseBoolEnv(const char *name, bool defaultVal)
{
    const std::string t = NormalizeToken(ReadEnvRaw(name));
    if (t.empty()) return defaultVal;
    if (t == "1" || t == "true" || t == "yes" || t == "on") return true;
    if (t == "0" || t == "false" || t == "no" || t == "off") return false;
    return defaultVal;
}

uint32_t ParseUintClampedEnv(const char *name, uint32_t defaultVal, uint32_t minVal, uint32_t maxVal)
{
    const std::string t = NormalizeToken(ReadEnvRaw(name));
    if (t.empty() || t[0] == '-' || t[0] == '+') return defaultVal;
    char *endPtr = nullptr;
    const unsigned long parsed = std::strtoul(t.c_str(), &endPtr, 10);
    if (endPtr == t.c_str() || *endPtr != '\0') return defaultVal;
    const uint32_t val = static_cast<uint32_t>(
        std::min<unsigned long>(parsed, std::numeric_limits<uint32_t>::max()));
    return std::clamp(val, minVal, maxVal);
}

uint32_t RoundUpPow2(uint32_t v) noexcept
{
    if (v <= 1u) return 1u;
    --v;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1u;
}

GSDx11Config ParseAllConfigFromEnv()
{
    GSDx11Config cfg{};
    const std::string backendTok = NormalizeToken(ReadEnvRaw("PS2X_GS_BACKEND"));
    if (backendTok == "dx11") cfg.backend = GSDx11BackendChoice::Dx11;
    else if (backendTok == "cpu") cfg.backend = GSDx11BackendChoice::Cpu;

    cfg.enableCompare = ParseBoolEnv("PS2X_GS_COMPARE", false);
    cfg.compareTolerance = ParseUintClampedEnv("PS2X_GS_COMPARE_TOLERANCE", 0u, 0u, 255u);

    const std::string failTok = NormalizeToken(ReadEnvRaw("PS2X_GS_FAIL_TEST"));
    if (failTok == "context") cfg.failTest = GSDx11FailTestMode::Context;
    else if (failTok == "shaders") cfg.failTest = GSDx11FailTestMode::Shaders;

    cfg.enableHwRt = ParseBoolEnv("PS2X_GS_DX11_HW_RT", false);
    cfg.enableBatching = ParseBoolEnv("PS2X_GS_DX11_BATCH", false);
    cfg.enableRingReuse = ParseBoolEnv("PS2X_GS_DX11_RING_REUSE", false);
    cfg.enableD1D2 = ParseBoolEnv("PS2X_GS_DX11_D1D2", false);
    cfg.enableGpuTiming = ParseBoolEnv("PS2X_GS_DX11_GPU_TIMING", false);

    const uint32_t rawClut = ParseUintClampedEnv("PS2X_GS_DX11_CLUT_SLOTS", 64u, 8u, 256u);
    cfg.clutSlots = std::clamp(RoundUpPow2(rawClut), 8u, 256u);

    cfg.enablePerfProbe = ParseBoolEnv("PS2X_GS_DX11_PERF_PROBE", false);
    cfg.diagIntervalFrames = ParseUintClampedEnv("PS2X_GS_DX11_DIAG_INTERVAL", 60u, 1u, 3600u);
    cfg.errCheckBudget = ParseUintClampedEnv("PS2X_GS_DX11_ERR_CHECK_BUDGET", 64u, 1u, 4096u);
    cfg.enablePerfLadder = ParseBoolEnv("PS2X_GS_DX11_PERF_LADDER", false);
    cfg.targetFps = ParseUintClampedEnv("PS2X_GS_DX11_TARGET_FPS", 60u, 15u, 240u);
    cfg.enableCpuAsync = ParseBoolEnv("PS2X_GS_DX11_CPU_ASYNC", false);
    cfg.useWarpAdapter = ParseBoolEnv("PS2X_GS_DX11_WARP", false);

    // ---- 补读同步追加（reply_21）：上游别名 + 新诊断项 ----
    // 别名：PS2X_GS_DX11=1（GS 后端）与 PS2X_DX11=1（present 路径口径，sec_4.2）同义启用 DX11
    if (ParseBoolEnv("PS2X_GS_DX11", false) || ParseBoolEnv("PS2X_DX11", false))
        cfg.backend = GSDx11BackendChoice::Dx11;
    if (!ReadEnvRaw("PS2X_DX11_BATCH").empty())
        cfg.enableBatching = ParseBoolEnv("PS2X_DX11_BATCH", cfg.enableBatching);
    cfg.batchMaxPrims = ParseUintClampedEnv("PS2X_DX11_BATCH_MAX", 256u, 1u, 256u);
    if (!ReadEnvRaw("PS2X_DX11_STAT_EVERY").empty())
    {
        const uint32_t statN = ParseUintClampedEnv("PS2X_DX11_STAT_EVERY", 10u, 0u, 3600u);
        cfg.diagIntervalFrames = (statN == 0u) ? 1u : statN;
    }
    cfg.skipEmptyMask = ParseUintClampedEnv("PS2X_DX11_SKIP_EMPTY", 0u, 0u, 15u);
    cfg.enableDynamicRing = ParseBoolEnv("PS2X_DX11_DYNAMIC_RING", false);

    uint32_t probe = ParseUintClampedEnv("PS2X_DX11_PERF_PROBE", cfg.enablePerfProbe ? 1u : 0u, 0u, 2u);
    if (probe == 0u && ParseBoolEnv("PS2X_DX11_NULL_PS", false)) probe = 1u;
    cfg.perfProbeMode = static_cast<uint8_t>(probe);
    cfg.enablePerfProbe = (cfg.perfProbeMode > 0u);

    cfg.enableFrameDiag = ParseBoolEnv("PS2X_DX11_FRAME_DIAG", false);
    cfg.enablePrimDiag = ParseBoolEnv("PS2X_DX11_PRIM_DIAG", false);
    cfg.enableCoveredPx = ParseBoolEnv("PS2X_DX11_COVERED_PX", false);
    cfg.enableHwRtSurvey = ParseBoolEnv("PS2X_DX11_HW_RT_SURVEY", false);
    cfg.surveyEvery = ParseUintClampedEnv("PS2X_DX11_SURVEY_EVERY", 60u, 1u, 3600u);
    cfg.enableUpdDiag = ParseBoolEnv("PS2X_DX11_UPD_DIAG", false);
    cfg.updEvery = ParseUintClampedEnv("PS2X_DX11_UPD_EVERY", 60u, 1u, 3600u);

    // v2：DXBC 磁盘缓存（默认 OFF）、Present 回退帧、跳过 VK（仅口径）、环形缓冲容量
    cfg.enableShaderCache = ParseBoolEnv("PS2X_DX11_SHADER_CACHE", false);
    cfg.presentFallback = ParseBoolEnv("PS2X_GS_PRESENT_FALLBACK", true);
    cfg.skipVk = ParseBoolEnv("PS2X_DX11_SKIP_VK", false);
    const uint32_t minRing = 16u * 1024u * 1024u;
    const uint32_t maxRing = 64u * 1024u * 1024u;
    cfg.ringBytes = ParseUintClampedEnv("PS2X_DX11_RING_BYTES", 32u * 1024u * 1024u, minRing, maxRing);

    // round2 增量：新行为默认 ON，env 可回退（旧实现保留在分支里）
    cfg.batchFlushDrain = ParseBoolEnv("PS2X_DX11_BATCH_DRAIN", true);
    cfg.preciseDirtyPages = ParseBoolEnv("PS2X_DX11_PRECISE_PAGES", true);
    // agx round5 复核（P1-4）：回放逐像素验证前合批保守默认关；env 置 1 可显式放开。
    cfg.sameStateBatching = ParseBoolEnv("PS2X_DX11_SAME_STATE_BATCH", false);
    cfg.enableTextureSampling = ParseBoolEnv("PS2X_DX11_TEXTURE_SAMPLE", true);
    cfg.enableClutSample = ParseBoolEnv("PS2X_DX11_CLUT_SAMPLE", false);
    cfg.enableCsm2Clut = ParseBoolEnv("PS2X_DX11_CLUT_CSM2", false);
    // agx round5 复核（P1-2）：混合双源/alpha>128 翻倍尚未真机逐像素实测，
    // 未实测前默认关，保守回退 CPU 混合；env PS2X_DX11_HW_BLEND=1 可显式开启。
    cfg.hwBlendOpen = ParseBoolEnv("PS2X_DX11_HW_BLEND", false);
    cfg.regionPresentPull = ParseBoolEnv("PS2X_DX11_REGION_PULL", true);
    cfg.asyncPull = ParseBoolEnv("PS2X_DX11_ASYNC_PULL", false);
    cfg.statsLogging = ParseBoolEnv("PS2X_DX11_STATS", false);
    cfg.resolveTrace = ParseBoolEnv("PS2X_DX11_RESOLVE_TRACE", false);
    // R6-D1：PS2X_DX11_EDGE_COVERAGE，默认 0(false)；显式置 1/true 时启用完整 bbox 四边形与 CPU 同口径重心容差
    cfg.enableEdgeCoverage = ParseBoolEnv("PS2X_DX11_EDGE_COVERAGE", false);
    // R6-D2/D3：三项新门控开关默认均关，保留旧路径零改动
    cfg.enableTexMirrorLayout = ParseBoolEnv("PS2X_DX11_TEX_MIRROR_LAYOUT", false);
    cfg.enableSwizzleC16 = ParseBoolEnv("PS2X_DX11_SWIZZLE_C16", false);
    cfg.enableSwizzleZ32 = ParseBoolEnv("PS2X_DX11_SWIZZLE_Z32", false);
    cfg.enableZ32Depth = ParseBoolEnv("PS2X_DX11_Z32_DEPTH", false);
    // R6-D5：增量镜像同步默认关；关时保持每次 flush 整块 CopyResource 零改动
    cfg.incrementalTextureMirror = ParseBoolEnv("PS2X_DX11_INCREMENTAL_MIRROR", false);
    // Q6：V2 batcher 子系统默认关；子开关默认 0（回执 swizzle 默认为 1，按本轮默认关约束下调）
    cfg.useBatcherV2 = ParseBoolEnv("PS2X_DX11_BATCHER_V2", false);
    cfg.useBatcherV2SpriteIb = ParseBoolEnv("PS2X_DX11_BATCHER_V2_SPRITE_IB", false);
    cfg.useBatcherV2UavInst = ParseBoolEnv("PS2X_DX11_BATCHER_V2_UAV_INST", false);
    cfg.useBatcherV2Swizzle = ParseBoolEnv("PS2X_DX11_TEX_SWIZZLE", false);
    cfg.useBatcherV2MaxPrims = ParseUintClampedEnv("PS2X_DX11_BATCHER_V2_MAX_PRIMS", 256u, 1u, 1024u);
    // D9：present helper 一期封装/自检，默认关
    cfg.usePresentHelper = ParseBoolEnv("PS2X_DX11_PRESENT_HELPER", false);
    return cfg;
}
} // namespace

const GSDx11Config &LoadGSDx11ConfigFromEnv()
{
    static const GSDx11Config s_cached = ParseAllConfigFromEnv();
    return s_cached;
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_ps.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_ps.hlsl
// Target: ps_5_0（无 RTV，纯 u0 UAV 写回，入口返回 void）
// 入口：
//   1) psV2Main     : 48B 顶点硬件光栅直插值（默认 V2 路径）
//   2) psV2InstMain : UAV 实例化盒路径（从 t3 StructuredBuffer 读取逐图元顶点并重心插值）

#include "gs_v2_common.hlsl"

uint4 V2LookupClut(uint rawIdx)
{
    uint psm = g_v2TexInfo.z;
    uint cpsm = g_v2TexClut.y;
    uint csa = g_v2TexClut.w;
    bool isCsm2 = (g_v2Flags.z & V2_CLUT_CSM2) != 0u;
    bool isT4 = V2IsT4Family(psm);
    bool isClut16 = (cpsm == V2_PSM_CT16 || cpsm == V2_PSM_CT16S);
    uint idx = isT4 ? (rawIdx & 0xFu) : (rawIdx & 0xFFu);

    if (!isCsm2)
    {
        if (isClut16) idx = (idx + ((csa & 0x1Fu) * 16u)) & 0x1FFu;
        else if (isT4) idx = (idx + ((csa & 0xFu) * 16u)) & 0xFFu;
        else idx = idx & 0xFFu;
    }

    uint packed = g_v2ClutTex.Load(int3(int(idx), int(g_v2Flags.y), 0));
    uint4 col = uint4(packed & 0xFFu, (packed >> 8u) & 0xFFu,
                      (packed >> 16u) & 0xFFu, (packed >> 24u) & 0xFFu);

    bool aem = (g_v2Flags.x & V2_FLAG_AEM) != 0u;
    uint ta0 = g_v2AlphaState.z & 0xFFu;
    uint ta1 = (g_v2AlphaState.z >> 8u) & 0xFFu;
    bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
    if (isClut16) col.a = (col.a != 0u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    else if (cpsm == V2_PSM_CT24) col.a = (aem && rgbZero) ? 0u : ta0;
    return col;
}

uint4 V2FetchTexel(uint2 tc)
{
    uint psm = g_v2TexInfo.z;
    uint tbp0 = g_v2TexInfo.x;
    uint tbw = g_v2TexInfo.y;
    bool useSwizzle = (g_v2Flags.x & V2_FLAG_TEX_SWIZZLE) != 0u;
    bool useIdxTex = (g_v2Flags.z & V2_CLUT_USE_IDXTEX) != 0u;

    if (V2IsIndexedPsm(psm))
    {
        uint rawIdx = 0u;
        if (useIdxTex)
        {
            // 优先读取 C++ GSMem 解码后的精确 R8_UINT 索引纹理（与 Q2 保持一致）
            rawIdx = g_v2IdxTex.Load(int3(int(tc.x), int(tc.y), 0));
        }
        else if (psm == V2_PSM_T8H || psm == V2_PSM_T4HL || psm == V2_PSM_T4HH)
        {
            uint addr = useSwizzle ? V2Addr32Swizzle(tbp0, tbw, tc.x, tc.y, false)
                                   : V2AddrLinearBytes(tbp0, tbw, tc.x, tc.y, 4u);
            uint w = g_v2VramRead[(addr >> 2u) & V2_VRAM_WORD_MASK];
            rawIdx = (psm == V2_PSM_T8H) ? ((w >> 24u) & 0xFFu)
                   : (psm == V2_PSM_T4HL) ? ((w >> 24u) & 0xFu)
                                          : ((w >> 28u) & 0xFu);
        }
        else if (psm == V2_PSM_T8)
        {
            uint addr = useSwizzle ? V2AddrT8Swizzle(tbp0, tbw, tc.x, tc.y)
                                   : V2AddrLinearBytes(tbp0, tbw, tc.x, tc.y, 1u);
            uint w = g_v2VramRead[(addr >> 2u) & V2_VRAM_WORD_MASK];
            rawIdx = (w >> ((addr & 3u) * 8u)) & 0xFFu;
        }
        else // PSM_T4
        {
            uint pxAddr = useSwizzle ? V2AddrT4PixelSwizzle(tbp0, tbw, tc.x, tc.y)
                                     : (tbp0 * 512u + tc.y * max(tbw, 1u) * 64u + tc.x);
            uint byteAddr = (pxAddr >> 1u) & (V2_VRAM_BYTES - 1u);
            uint w = g_v2VramRead[(byteAddr >> 2u) & V2_VRAM_WORD_MASK];
            uint b = (w >> ((byteAddr & 3u) * 8u)) & 0xFFu;
            rawIdx = ((pxAddr & 1u) != 0u) ? ((b >> 4u) & 0xFu) : (b & 0xFu);
        }
        return V2LookupClut(rawIdx);
    }

    uint4 col;
    if (psm == V2_PSM_CT16 || psm == V2_PSM_CT16S)
    {
        uint addr = useSwizzle ? V2Addr16Swizzle(tbp0, tbw, tc.x, tc.y, psm == V2_PSM_CT16S)
                               : V2AddrLinearBytes(tbp0, tbw, tc.x, tc.y, 2u);
        uint w = g_v2VramRead[(addr >> 2u) & V2_VRAM_WORD_MASK];
        uint raw16 = (w >> ((addr & 2u) * 8u)) & 0xFFFFu;
        col = V2UnpackPsmColor(raw16, psm);
        bool aem = (g_v2Flags.x & V2_FLAG_AEM) != 0u;
        if (aem && ((raw16 >> 15u) == 0u) && col.r == 0u && col.g == 0u && col.b == 0u) col.a = 0u;
    }
    else
    {
        uint addr = useSwizzle ? V2Addr32Swizzle(tbp0, tbw, tc.x, tc.y, false)
                               : V2AddrLinearBytes(tbp0, tbw, tc.x, tc.y, 4u);
        uint raw32 = g_v2VramRead[(addr >> 2u) & V2_VRAM_WORD_MASK];
        col = V2UnpackPsmColor(raw32, psm);
        if (psm == V2_PSM_CT24)
        {
            bool aem = (g_v2Flags.x & V2_FLAG_AEM) != 0u;
            if (aem && col.r == 0u && col.g == 0u && col.b == 0u) col.a = 0u;
        }
    }
    return col;
}

uint4 V2SampleTex(float uCoord, float vCoord)
{
    uint2 dim = max(g_v2TexSize.xy, uint2(1u, 1u));
    bool useLinear = ((g_v2Flags.x & V2_FLAG_LINEAR) != 0u) && (g_v2TexClamp.w < 2u);
    if (!useLinear)
    {
        return V2FetchTexel(V2ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim));
    }
    float fx = uCoord - 0.5f;
    float fy = vCoord - 0.5f;
    int x0 = int(floor(fx));
    int y0 = int(floor(fy));
    float ax = frac(fx);
    float ay = frac(fy);
    float4 c00 = float4(V2FetchTexel(V2ClampWrap(int2(x0, y0), dim)));
    float4 c10 = float4(V2FetchTexel(V2ClampWrap(int2(x0 + 1, y0), dim)));
    float4 c01 = float4(V2FetchTexel(V2ClampWrap(int2(x0, y0 + 1), dim)));
    float4 c11 = float4(V2FetchTexel(V2ClampWrap(int2(x0 + 1, y0 + 1), dim)));
    float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
    return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
}

void V2ShadeAndWrite(uint px, uint py, float4 cVert, float2 st, float q, float2 uv, float2 zDs)
{
    if (px < g_v2Scissor.x || px > g_v2Scissor.z || py < g_v2Scissor.y || py > g_v2Scissor.w) discard;

    // 1. 深度测试（与仓库 ZMSK 极性一致：M1 仅放行 ZMSK=1 && ZTST==1）
    uint zPsm = g_v2ZInfo.y;
    uint zBpp = V2IsPsm16(zPsm) ? 2u : 4u;
    uint zAddr = V2AddrZBytes(g_v2ZInfo.x, g_v2FbInfo.y, px, py, zPsm, g_v2Flags.x);
    uint zWord = g_v2Vram[(zAddr >> 2u) & V2_VRAM_WORD_MASK];
    uint zOld = (zBpp == 2u) ? V2ReadVram16(zAddr)
                             : ((zPsm == V2_PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == V2_PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    uint zv = uint(max(0.0f, (zDs.x + zDs.y) + 0.5f)) & zMaskVal;
    uint ztst = g_v2ZInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;

    // 2. 颜色与纹理合成
    uint4 src = uint4(clamp(cVert + 0.5f, 0.0f, 255.0f));
    if ((g_v2Flags.x & V2_FLAG_TME) != 0u)
    {
        float uC, vC;
        if ((g_v2Flags.x & V2_FLAG_FST) != 0u)
        {
            uC = uv.x / 16.0f;
            vC = uv.y / 16.0f;
        }
        else
        {
            float qSafe = (abs(q) > 1e-6f) ? q : 1e-6f;
            uC = (st.x / qSafe) * float(g_v2TexSize.x);
            vC = (st.y / qSafe) * float(g_v2TexSize.y);
        }
        uint4 texel = V2SampleTex(uC, vC);
        bool tcc = (g_v2AlphaState.w & 0xFFu) != 0u;
        uint tfx = (g_v2AlphaState.w >> 8u) & 0xFFu;
        if (tfx == 0u) // MODULATE
        {
            src.rgb = min((src.rgb * texel.rgb) >> 7u, uint3(255u, 255u, 255u));
            if (tcc) src.a = min((src.a * texel.a) >> 7u, 255u);
        }
        else // DECAL
        {
            src.rgb = texel.rgb;
            if (tcc) src.a = texel.a;
        }
    }

    // 3. 混合与写回 VRAM
    uint fbPsm = g_v2FbInfo.z;
    uint fbBpp = V2IsPsm16(fbPsm) ? 2u : 4u;
    uint fbAddr = V2AddrColorBytes(g_v2FbInfo.x, g_v2FbInfo.y, px, py, fbPsm, g_v2Flags.x);
    uint fbWord = g_v2Vram[(fbAddr >> 2u) & V2_VRAM_WORD_MASK];
    uint rawDst = (fbBpp == 2u) ? V2ReadVram16(fbAddr) : fbWord;
    uint4 dst = V2UnpackPsmColor(rawDst, fbPsm);

    uint4 outCol = src;
    if ((g_v2Flags.x & V2_FLAG_ABE) != 0u)
    {
        uint aSel = g_v2AlphaState.x & 3u;
        uint bSel = (g_v2AlphaState.x >> 2u) & 3u;
        uint cSel = (g_v2AlphaState.x >> 4u) & 3u;
        uint dSel = (g_v2AlphaState.x >> 6u) & 3u;
        int3 ca = (aSel == 0u) ? int3(src.rgb) : ((aSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cb = (bSel == 0u) ? int3(src.rgb) : ((bSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cd = (dSel == 0u) ? int3(src.rgb) : ((dSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int cf = (cSel == 0u) ? int(src.a) : int(g_v2AlphaState.y);
        outCol.rgb = uint3(clamp(((ca - cb) * cf) / 128 + cd, 0, 255));
    }

    uint packed = V2PackPsmColor(outCol, fbPsm);
    if (fbBpp == 2u)
        V2WriteVram16Atomic(fbAddr, packed);
    else
        g_v2Vram[(fbAddr >> 2u) & V2_VRAM_WORD_MASK] =
            (fbPsm == V2_PSM_CT24) ? ((fbWord & 0xFF000000u) | (packed & 0x00FFFFFFu)) : packed;

    if (g_v2ZInfo.w == 0u)
    {
        if (zBpp == 2u) V2WriteVram16Atomic(zAddr, zv);
        else g_v2Vram[(zAddr >> 2u) & V2_VRAM_WORD_MASK] =
            (zPsm == V2_PSM_Z24) ? ((zWord & 0xFF000000u) | (zv & 0x00FFFFFFu)) : zv;
    }
}

void psV2Main(PsV2Input pin)
{
    V2ShadeAndWrite(uint(pin.position.x), uint(pin.position.y),
                    pin.color, pin.st, pin.q, pin.uv, pin.zDs);
}

void psV2InstMain(PsV2InstInput pin)
{
    uint px = uint(pin.position.x);
    uint py = uint(pin.position.y);
    GsV2UavInstance inst = g_v2InstBuf[pin.instIdx];

    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = inst.vPos[0].xy;
    float2 v1 = inst.vPos[1].xy;
    float2 v2 = inst.vPos[2].xy;

    // 对齐 R6-D1 重心与 1e-4 边容差
    float denom = (v1.y - v2.y) * (v0.x - v2.x) + (v2.x - v1.x) * (v0.y - v2.y);
    if (abs(denom) < 0.001f) discard;
    float winding = (denom < 0.0f) ? -1.0f : 1.0f;
    float invAbsDenom = 1.0f / abs(denom);
    float w0 = (((v1.y - v2.y) * (p.x - v2.x) + (v2.x - v1.x) * (p.y - v2.y)) * winding) * invAbsDenom;
    float w1 = (((v2.y - v0.y) * (p.x - v2.x) + (v0.x - v2.x) * (p.y - v2.y)) * winding) * invAbsDenom;
    float w2 = 1.0f - w0 - w1;
    if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f) discard;

    float4 cVert = ((g_v2Flags.x & V2_FLAG_IIP) != 0u)
                       ? (inst.vCol[0] * w0 + inst.vCol[1] * w1 + inst.vCol[2] * w2)
                       : inst.vCol[2];
    float2 st = inst.vTex[0].xy * w0 + inst.vTex[1].xy * w1 + inst.vTex[2].xy * w2;
    float2 uv = inst.vTex[0].zw * w0 + inst.vTex[1].zw * w1 + inst.vTex[2].zw * w2;
    float q = inst.vPos[0].z * w0 + inst.vPos[1].z * w1 + inst.vPos[2].z * w2;
    float2 zDs = inst.vZDs[0].xy * w0 + inst.vZDs[1].xy * w1 + inst.vZDs[2].xy * w2;

    V2ShadeAndWrite(px, py, cVert, st, q, uv, zDs);
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_common.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_common.hlsl
// Target: SM5.0 (vs_5_0 / ps_5_0), FL11_0/11_1 (HD 4400 兼容：零 fp64、零 ROV)
// V2 独立公共头：48B 顶点 + 80B b0 + 64B b1 + t0..t3/u0 隔离槽位

static const uint V2_PSM_CT32  = 0u;
static const uint V2_PSM_CT24  = 1u;
static const uint V2_PSM_CT16  = 2u;
static const uint V2_PSM_CT16S = 10u;
static const uint V2_PSM_T8    = 19u;
static const uint V2_PSM_T4    = 20u;
static const uint V2_PSM_T8H   = 27u;
static const uint V2_PSM_T4HL  = 36u;
static const uint V2_PSM_T4HH  = 44u;
static const uint V2_PSM_Z32   = 48u;
static const uint V2_PSM_Z24   = 49u;
static const uint V2_PSM_Z16   = 50u;
static const uint V2_PSM_Z16S  = 58u;

static const uint V2_VRAM_BYTES     = 4194304u; // 4 MiB PS2 GS VRAM
static const uint V2_VRAM_WORD_MASK = 1048575u; // (4 MiB / 4) - 1

// g_v2Flags.x 位定义（与 C++ GSDx11BatchCbV2::flags[0] 逐位一致）
static const uint V2_FLAG_ABE           = 1u << 0u;
static const uint V2_FLAG_IIP           = 1u << 1u;
static const uint V2_FLAG_TME           = 1u << 2u;
static const uint V2_FLAG_FGE           = 1u << 3u;
static const uint V2_FLAG_AEM           = 1u << 4u;
static const uint V2_FLAG_LINEAR        = 1u << 5u;
static const uint V2_FLAG_FST           = 1u << 6u;
static const uint V2_FLAG_EDGE_COVERAGE = 1u << 7u;
static const uint V2_FLAG_TEX_SWIZZLE   = 1u << 8u;
static const uint V2_FLAG_SWIZZLE_C16   = 1u << 9u;
static const uint V2_FLAG_SWIZZLE_Z32   = 1u << 10u;

// g_v2Flags.z 子标志
static const uint V2_CLUT_CSM2       = 1u << 0u;
static const uint V2_CLUT_USE_IDXTEX = 1u << 1u;

// 80B 严格 16B 对齐批常量缓冲（b0）
cbuffer GsV2BatchCB : register(b0)
{
    uint4 g_v2FbInfo;     // x=fbpBlocks(fbp<<5), y=fbw(64px), z=fbPsm, w=fbmsk
    uint4 g_v2ZInfo;      // x=zbpBlocks(zbp<<5), y=zPsm, z=ztst(0..3), w=zmask(0写/1禁写)
    uint4 g_v2Scissor;    // x=x0, y=y0, z=x1, w=y1
    uint4 g_v2AlphaState; // x=a|b<<2|c<<4|d<<6, y=fix, z=ta0|ta1<<8, w=tcc|(tfx<<8)
    uint4 g_v2Flags;      // x=V2_FLAG_*, y=clutSlot, z=V2_CLUT_*, w=baseInstanceOffset
};

// 64B 严格 16B 对齐纹理常量缓冲（b1）
cbuffer GsV2TexSampleCB : register(b1)
{
    uint4 g_v2TexInfo;    // x=tbp0Blocks, y=tbw, z=texPsm, w=texFlags
    uint4 g_v2TexSize;    // x=texW, y=texH, z=tw, w=th
    uint4 g_v2TexClut;    // x=cbp, y=cpsm, z=cou, w=csa
    uint4 g_v2TexClamp;   // x=wms|(wmt<<2), y=minu|(maxu<<16), z=minv|(maxv<<16), w=tex1.mmin
};

// UAV 实例化盒数据结构（208B，16B 对齐，仅 useBatcherV2UavInst=1 使用）
struct GsV2UavInstance
{
    uint4  bbox;          // minX, minY, maxX, maxY
    float4 vPos[3];       // xy=屏幕坐标, z=q, w=fog
    float4 vCol[3];       // rgba (0..255)
    float4 vTex[3];       // xy=st, zw=uv
    float4 vZDs[3];       // xy=zDs(hi,lo), zw=0
};

RWStructuredBuffer<uint>            g_v2Vram     : register(u0);
Texture2D<uint>                     g_v2ClutTex  : register(t0); // 512 x clutSlots R32_UINT
StructuredBuffer<uint>              g_v2VramRead : register(t1); // 4 MiB 只读 VRAM 镜像
Texture2D<uint>                     g_v2IdxTex   : register(t2); // 可选 R8_UINT 索引纹理回退
StructuredBuffer<GsV2UavInstance>   g_v2InstBuf  : register(t3); // 实例化盒缓冲

// 48B 顶点输入（与 C++ GSDx11BatchVertexV2 逐字节一致）
struct VsV2Input
{
    float2 pos       : POSITION;
    float2 zDs       : TEXCOORD0;
    float4 color     : COLOR0;     // R8G8B8A8_UNORM -> 0..1
    float  fog       : TEXCOORD1;
    float2 st        : TEXCOORD2;
    float  q         : TEXCOORD3;
    uint   primFlags : TEXCOORD4;
    float2 uv        : TEXCOORD5;
};

struct PsV2Input
{
    float4 position  : SV_Position;
    float4 color     : COLOR0;     // 0..255（VS 侧乘 255，减少 PS 乘法）
    float2 st        : TEXCOORD0;
    float  q         : TEXCOORD1;
    noperspective float2 uv : TEXCOORD2; // FST 非透视插值
    float  fog       : TEXCOORD3;
    float2 zDs       : TEXCOORD4;
};

struct PsV2InstInput
{
    float4 position        : SV_Position;
    nointerpolation uint instIdx : TEXCOORD0; // 绝对实例索引 = baseInstanceOffset + SV_InstanceID
};

// --- PSM 与打包辅助 ---
bool V2IsPsm16(uint psm)
{
    return psm == V2_PSM_CT16 || psm == V2_PSM_CT16S || psm == V2_PSM_Z16 || psm == V2_PSM_Z16S;
}

bool V2IsIndexedPsm(uint psm)
{
    return psm == V2_PSM_T8 || psm == V2_PSM_T4 || psm == V2_PSM_T8H ||
           psm == V2_PSM_T4HL || psm == V2_PSM_T4HH;
}

bool V2IsT4Family(uint psm)
{
    return psm == V2_PSM_T4 || psm == V2_PSM_T4HL || psm == V2_PSM_T4HH;
}

uint V2PackPsmColor(uint4 rgba, uint psm)
{
    if (psm == V2_PSM_CT16 || psm == V2_PSM_CT16S)
    {
        uint r5 = (rgba.r >> 3u) & 0x1Fu;
        uint g5 = (rgba.g >> 3u) & 0x1Fu;
        uint b5 = (rgba.b >> 3u) & 0x1Fu;
        uint a1 = (rgba.a >= 0x80u) ? 1u : 0u;
        return r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
    }
    return (rgba.r & 0xFFu) | ((rgba.g & 0xFFu) << 8u) |
           ((rgba.b & 0xFFu) << 16u) | ((rgba.a & 0xFFu) << 24u);
}

uint4 V2UnpackPsmColor(uint raw, uint psm)
{
    if (psm == V2_PSM_CT16 || psm == V2_PSM_CT16S)
    {
        uint a = ((raw >> 15u) & 1u) != 0u
                     ? ((g_v2AlphaState.z >> 8u) & 0xFFu)
                     : (g_v2AlphaState.z & 0xFFu);
        return uint4((raw & 0x1Fu) << 3u, ((raw >> 5u) & 0x1Fu) << 3u, ((raw >> 10u) & 0x1Fu) << 3u, a);
    }
    uint a = (psm == V2_PSM_CT24) ? (g_v2AlphaState.z & 0xFFu) : ((raw >> 24u) & 0xFFu);
    return uint4(raw & 0xFFu, (raw >> 8u) & 0xFFu, (raw >> 16u) & 0xFFu, a);
}

// --- PS2 GSMem Swizzle 表（与 ps2_gs_memory.cpp / ps2_gs_psm*.h 逐 bit 对齐） ---
static const uint kV2BlockC32[4][8] = {
    {  0u,  1u,  4u,  5u, 16u, 17u, 20u, 21u },
    {  2u,  3u,  6u,  7u, 18u, 19u, 22u, 23u },
    {  8u,  9u, 12u, 13u, 24u, 25u, 28u, 29u },
    { 10u, 11u, 14u, 15u, 26u, 27u, 30u, 31u }
};
static const uint kV2BlockZ32[4][8] = {
    { 24u, 25u, 28u, 29u,  8u,  9u, 12u, 13u },
    { 26u, 27u, 30u, 31u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u,  0u,  1u,  4u,  5u },
    { 18u, 19u, 22u, 23u,  2u,  3u,  6u,  7u }
};
static const uint kV2Col32[8][8] = {
    {  0u,  1u,  4u,  5u,  8u,  9u, 12u, 13u },
    {  2u,  3u,  6u,  7u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u, 24u, 25u, 28u, 29u },
    { 18u, 19u, 22u, 23u, 26u, 27u, 30u, 31u },
    { 32u, 33u, 36u, 37u, 40u, 41u, 44u, 45u },
    { 34u, 35u, 38u, 39u, 42u, 43u, 46u, 47u },
    { 48u, 49u, 52u, 53u, 56u, 57u, 60u, 61u },
    { 50u, 51u, 54u, 55u, 58u, 59u, 62u, 63u }
};
static const uint kV2BlockC16[8][4] = {
    {  0u,  2u,  8u, 10u }, {  1u,  3u,  9u, 11u },
    {  4u,  6u, 12u, 14u }, {  5u,  7u, 13u, 15u },
    { 16u, 18u, 24u, 26u }, { 17u, 19u, 25u, 27u },
    { 20u, 22u, 28u, 30u }, { 21u, 23u, 29u, 31u }
};
static const uint kV2BlockC16S[8][4] = {
    {  0u,  2u, 16u, 18u }, {  1u,  3u, 17u, 19u },
    {  8u, 10u, 24u, 26u }, {  9u, 11u, 25u, 27u },
    {  4u,  6u, 20u, 22u }, {  5u,  7u, 21u, 23u },
    { 12u, 14u, 28u, 30u }, { 13u, 15u, 29u, 31u }
};
static const uint kV2Col16[2][16] = {
    { 0u, 2u, 8u, 10u, 16u, 18u, 24u, 26u, 1u, 3u, 9u, 11u, 17u, 19u, 25u, 27u },
    { 4u, 6u, 12u, 14u, 20u, 22u, 28u, 30u, 5u, 7u, 13u, 15u, 21u, 23u, 29u, 31u }
};

uint V2AddrLinearBytes(uint baseBlocks, uint bw64, uint x, uint y, uint bpp)
{
    uint stride = max(bw64, 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & (V2_VRAM_BYTES - 1u);
}
// 32-bit 颜色/深度 swizzle（显式 pagesPerRow = max(1u, bw64)，对齐 ps2_gs_psmct32.h / psmz32.h）
uint V2Addr32Swizzle(uint baseBlocks, uint bw64, uint x, uint y, bool isDepth)
{
    uint pagesPerRow = max(1u, bw64);
    uint page = (baseBlocks >> 5u) + (y >> 5u) * pagesPerRow + (x >> 6u);
    uint blk = (baseBlocks & 31u) + (isDepth ? kV2BlockZ32[(y >> 3u) & 3u][(x >> 3u) & 7u]
                                             : kV2BlockC32[(y >> 3u) & 3u][(x >> 3u) & 7u]);
    uint col = kV2Col32[y & 7u][x & 7u];
    uint pixelAddr = (page << 11u) + (blk << 6u) + col;
    return (pixelAddr << 2u) & (V2_VRAM_BYTES - 4u);
}

// 16-bit 颜色 swizzle（pagesPerRow = max(1u, bw64)，对齐 ps2_gs_psmct16.h / psmct16s.h）
uint V2Addr16Swizzle(uint baseBlocks, uint bw64, uint x, uint y, bool is16S)
{
    uint pagesPerRow = max(1u, bw64);
    uint page = (baseBlocks >> 5u) + (y >> 6u) * pagesPerRow + (x >> 6u);
    uint blk = (baseBlocks & 31u) + (is16S ? kV2BlockC16S[(y >> 3u) & 7u][(x >> 4u) & 3u]
                                           : kV2BlockC16[(y >> 3u) & 7u][(x >> 4u) & 3u]);
    uint col = ((y >> 1u) & 3u) * 32u + kV2Col16[y & 1u][x & 15u];
    uint pixelAddr = (page << 12u) + (blk << 7u) + col;
    return (pixelAddr << 1u) & (V2_VRAM_BYTES - 2u);
}

// T8 块内列序闭式映射（16x16 块分 4 列，每列 16x4 像素 = 64B）
uint V2SwizzleCol8(uint x, uint y)
{
    uint col = (y >> 2u) & 3u;
    uint ry  = y & 3u;
    uint rx  = x ^ ((col & 1u) << 2u); // 奇数列翻转 bit2，对齐 ps2_gs_psmt8.h
    uint byteInCol = ((ry & 2u) << 4u) | ((rx & 8u) << 1u) | ((ry & 1u) << 3u) |
                     ((rx & 2u) << 1u) | ((rx & 4u) >> 1u) | (rx & 1u);
    return (col << 6u) + byteInCol;
}

// T8 字节地址（修复 tbw<2 时 bw>>1==0 跨页行回绕：pagesPerRow = max(1u, bw64 >> 1u)）
uint V2AddrT8Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint pagesPerRow = max(1u, bw64 >> 1u);
    uint page = (baseBlocks >> 5u) + (y >> 6u) * pagesPerRow + (x >> 7u);
    uint blk = (baseBlocks & 31u) + kV2BlockC32[(y >> 4u) & 3u][(x >> 4u) & 7u];
    uint col = V2SwizzleCol8(x & 15u, y & 15u);
    return ((page << 13u) + (blk << 8u) + col) & (V2_VRAM_BYTES - 1u);
}

// T4 块内列序闭式映射（32x16 块分 4 列，每列 32x4 像素 = 128 nibbles）
uint V2SwizzleCol4(uint x, uint y)
{
    uint col = (y >> 2u) & 3u;
    uint ry  = y & 3u;
    uint rx  = x ^ ((col & 1u) << 3u); // 奇数列翻转 bit3，对齐 ps2_gs_psmt4.h
    uint nibInCol = ((ry & 2u) << 5u) | ((rx & 16u) << 1u) | ((ry & 1u) << 4u) |
                    ((rx & 4u) << 1u) | ((rx & 8u) >> 1u) | (rx & 3u);
    return (col << 7u) + nibInCol;
}

// T4 像素（nibble）地址（修复 tbw<2：pagesPerRow = max(1u, bw64 >> 1u)）
uint V2AddrT4PixelSwizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint pagesPerRow = max(1u, bw64 >> 1u);
    uint page = (baseBlocks >> 5u) + (y >> 7u) * pagesPerRow + (x >> 7u);
    uint blk = (baseBlocks & 31u) + kV2BlockC16[(y >> 4u) & 7u][(x >> 5u) & 3u];
    uint col = V2SwizzleCol4(x & 31u, y & 15u);
    return (page << 14u) + (blk << 9u) + col;
}

// 颜色缓冲地址分派（与 R6-D3 FLAG_SWIZZLE_C16 口径一致）
uint V2AddrColorBytes(uint baseBlocks, uint bw64, uint x, uint y, uint fbPsm, uint flags)
{
    if (fbPsm == V2_PSM_CT16)
        return ((flags & V2_FLAG_SWIZZLE_C16) != 0u) ? V2Addr16Swizzle(baseBlocks, bw64, x, y, false)
                                                     : V2AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    if (fbPsm == V2_PSM_CT16S)
        return ((flags & V2_FLAG_SWIZZLE_C16) != 0u) ? V2Addr16Swizzle(baseBlocks, bw64, x, y, true)
                                                     : V2AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    return V2Addr32Swizzle(baseBlocks, bw64, x, y, false);
}

// 深度缓冲地址分派（与 R6-D3 FLAG_SWIZZLE_Z32 口径一致）
uint V2AddrZBytes(uint baseBlocks, uint bw64, uint x, uint y, uint zPsm, uint flags)
{
    if ((zPsm == V2_PSM_Z32 || zPsm == V2_PSM_Z24) && ((flags & V2_FLAG_SWIZZLE_Z32) != 0u))
        return V2Addr32Swizzle(baseBlocks, bw64, x, y, true);
    return V2AddrLinearBytes(baseBlocks, bw64, x, y, V2IsPsm16(zPsm) ? 2u : 4u);
}

uint V2ReadVram16(uint byteAddr)
{
    uint wordVal = g_v2Vram[(byteAddr >> 2u) & V2_VRAM_WORD_MASK];
    uint shift = (byteAddr & 2u) * 8u;
    return (wordVal >> shift) & 0xFFFFu;
}

void V2WriteVram16Atomic(uint byteAddr, uint val16)
{
    uint wordIdx = (byteAddr >> 2u) & V2_VRAM_WORD_MASK;
    uint shift = (byteAddr & 2u) * 8u;
    uint clearMask = ~(0xFFFFu << shift);
    uint prevVal = 0u;
    InterlockedAnd(g_v2Vram[wordIdx], clearMask, prevVal);
    InterlockedOr(g_v2Vram[wordIdx], (val16 & 0xFFFFu) << shift, prevVal);
}

// 纹理寻址裁剪：0=REPEAT, 1=CLAMP, 2=REGION_CLAMP, 3=REGION_REPEAT
uint V2ClampWrapAxis(int coord, uint dim, uint mode, uint minVal, uint maxVal)
{
    if (dim == 0u) return 0u;
    if (mode == 1u) return uint(clamp(coord, 0, int(dim) - 1));
    if (mode == 2u) return uint(clamp(coord, int(minVal), int(maxVal))) % dim;
    if (mode == 3u) return ((uint(coord) & minVal) | maxVal) % dim;
    return uint(coord) % dim;
}

uint2 V2ClampWrap(int2 coord, uint2 dim)
{
    uint wms = g_v2TexClamp.x & 3u;
    uint wmt = (g_v2TexClamp.x >> 2u) & 3u;
    uint minu = g_v2TexClamp.y & 0xFFFFu;
    uint maxu = (g_v2TexClamp.y >> 16u) & 0xFFFFu;
    uint minv = g_v2TexClamp.z & 0xFFFFu;
    uint maxv = (g_v2TexClamp.z >> 16u) & 0xFFFFu;
    return uint2(V2ClampWrapAxis(coord.x, dim.x, wms, minu, maxu),
                 V2ClampWrapAxis(coord.y, dim.y, wmt, minv, maxv));
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
// 来源：reply_15（r_01345860203e581d/rc_3b425eec3a8e4ac2，4 Neon；回执阶段 STREAMING，正文自检完整，待编译验证）
// Target: ps_5_0, Entry: psMain（纯 UAV 写回 Pass 无 RTV 绑定，SM5.0 入口返回 void）
// 已由 C++ hwEvaluate 回退 CPU，本着色器不处理：
//   DATE / ATE / AFAIL!=KEEP / PABE / FBA / FGE / DTHE / COLCLAMP=MASK / FBMSK / 线点精灵
// 【待实测风险】：
//   1) INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；2) ZTST 反深度前提；
//   3) TEX1.mmin 过滤口径；4) HIGHLIGHT(tfx>=2) 归一化；
//   5) 深度管线缺口（VS z=0.0 / PS 不写 SV_Depth / 整数 Z 比较口径）

#include "gs_uav_common.hlsl"

bool IsIndexedTexPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T8 || psm == PSM_T8H || psm == PSM_T4HL || psm == PSM_T4HH;
}

bool IsT4FamilyPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T4HL || psm == PSM_T4HH;
}

// Q5-②：将 double-single (hi, lo) 精确转为 32-bit 无符号整数，避免 zd.x + zd.y 在 float32 下截断 >24-bit Z32 尾数
uint DsToUint32(float2 ds)
{
    if (ds.x < 0.0f || (ds.x == 0.0f && ds.y <= 0.0f)) return 0u;

    if (ds.x >= 4294967296.0f)
    {
        if (ds.x > 4294967296.0f || ds.y >= -0.5f) return 0xFFFFFFFFu;
        precise float negOff = floor(-ds.y + 0.5f);
        uint subU = uint(max(negOff, 1.0f));
        return (subU >= 0xFFFFFFFFu) ? 0u : (0xFFFFFFFFu - (subU - 1u));
    }

    uint hiU = uint(ds.x);
    precise float fracPart = (ds.x - float(hiU)) + ds.y;
    int loI = int(floor(fracPart + 0.5f));
    if (loI < 0)
    {
        uint mag = uint(-loI);
        return (hiU > mag) ? (hiU - mag) : 0u;
    }
    uint addU = uint(loI);
    return (hiU > (0xFFFFFFFFu - addU)) ? 0xFFFFFFFFu : (hiU + addU);
}

uint4 ApplyNonIndexedTexAlpha(uint4 outCol, uint psm)
{
    if (psm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (aem && rgbZero) ? 0u : ta0;
    }
    else if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (outCol.a >= 0x80u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    return outCol;
}

// R6-D2：按整数 texel 坐标读取已解 swizzle 的 R8G8B8A8_UNORM 纹理，不依赖槽位物理尺寸
uint4 FetchNonIndexedTexel(uint2 tc, uint psm)
{
    float4 sampled = g_texTex.Load(int3(int(tc.x), int(tc.y), 0));
    uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
    return ApplyNonIndexedTexAlpha(outCol, psm);
}

uint4 FetchIndexedTexel(uint2 tc)
{
    uint psm = g_texInfo.z;
    uint cpsm = g_texClut.y;
    uint csa = g_texClut.w;
    bool isCsm2 = (g_flags.z & CLUT_FLAG_CSM2) != 0u;
    bool useIdxTex = (g_flags.z & CLUT_FLAG_USE_IDXTEX) != 0u;

    // 从 t2(R8_UINT) 精确读取 C++ GSMem 解码后的索引，无浮点舍入误差
    uint rawIdx = useIdxTex
                      ? g_idxTex.Load(int3(int(tc.x), int(tc.y), 0))
                      : uint(clamp(g_texTex.Load(int3(int(tc.x), int(tc.y), 0)).r * 255.0f + 0.5f, 0.0f, 255.0f));

    bool isT4 = IsT4FamilyPsm(psm);
    bool isClut16 = (cpsm == PSM_CT16 || cpsm == PSM_CT16S);
    uint idx = isT4 ? (rawIdx & 0xFu) : (rawIdx & 0xFFu);

    if (!isCsm2)
    {
        // CSM1：16-bit CLUT 为 512 项（csa 为 5-bit 0..31），32-bit CLUT 为 256 项
        if (isClut16)
        {
            idx = (idx + ((csa & 0x1Fu) * 16u)) & 0x1FFu;
        }
        else if (isT4)
        {
            idx = (idx + ((csa & 0xFu) * 16u)) & 0xFFu;
        }
        else
        {
            idx = idx & 0xFFu;
        }
    }
    // CSM2：C++ 侧已按 cbw/cou/cov 提取到当前槽 [0..count-1]，直接用 idx 查表

    uint packed = g_clutTex.Load(int3(int(idx), int(g_flags.y), 0));
    uint4 col = uint4(packed & 0xFFu,
                      (packed >> 8u) & 0xFFu,
                      (packed >> 16u) & 0xFFu,
                      (packed >> 24u) & 0xFFu);

    // 按当前 TEXA(ta0/ta1/aem) 实时展开 16-bit / 24-bit CLUT Alpha
    if (isClut16)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (col.a != 0u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    else if (cpsm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (aem && rgbZero) ? 0u : ta0;
    }
    return col;
}

uint4 SampleTex(float uCoord, float vCoord)
{
    uint2 dim = max(g_texSize.xy, uint2(1u, 1u));
    uint psm = g_texInfo.z;
    // 线性过滤仅在 FLAG_LINEAR 开启且 TEX1.mmin 非 min 档时启用
    bool useLinear = ((g_flags.x & FLAG_LINEAR) != 0u) && (g_texClamp.w < 2u);

    if (IsIndexedTexPsm(psm))
    {
        if (!useLinear)
        {
            uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
            return FetchIndexedTexel(tc);
        }
        float fx = uCoord - 0.5f;
        float fy = vCoord - 0.5f;
        int x0 = int(floor(fx));
        int y0 = int(floor(fy));
        float ax = frac(fx);
        float ay = frac(fy);
        float4 c00 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0), dim)));
        float4 c10 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0), dim)));
        float4 c01 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0 + 1), dim)));
        float4 c11 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0 + 1), dim)));
        float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
        return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
    }

    // R6-D2 门控路径（PS2X_DX11_TEX_MIRROR_LAYOUT=1）：整数 Load + 4-tap ClampWrap 双线性
    if ((g_flags.x & FLAG_TEX_MIRROR_LAYOUT) != 0u)
    {
        if (!useLinear)
        {
            uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
            return FetchNonIndexedTexel(tc, psm);
        }
        float fx = uCoord - 0.5f;
        float fy = vCoord - 0.5f;
        int x0 = int(floor(fx));
        int y0 = int(floor(fy));
        float ax = frac(fx);
        float ay = frac(fy);
        float4 c00 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0, y0), dim), psm));
        float4 c10 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0 + 1, y0), dim), psm));
        float4 c01 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0, y0 + 1), dim), psm));
        float4 c11 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0 + 1, y0 + 1), dim), psm));
        float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
        return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
    }

    // 现状路径（PS2X_DX11_TEX_MIRROR_LAYOUT=0 默认零改动）
    uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
    float2 uvNorm = (float2(tc) + 0.5f) / float2(dim);
    float4 sampled = useLinear
                         ? g_texTex.SampleLevel(g_sampLinear, uvNorm, 0.0f)
                         : g_texTex.SampleLevel(g_sampPoint, uvNorm, 0.0f);
    uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
    return ApplyNonIndexedTexAlpha(outCol, psm);
}

void psMain(GsvIn pin)
{
    // 1. Scissor 裁剪
    uint px = uint(pin.position.x);
    uint py = uint(pin.position.y);
    if (px < g_scissor.x || px > g_scissor.z || py < g_scissor.y || py > g_scissor.w) discard;

    // 像素中心重心坐标
    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = g_vPos[0].xy;
    float2 v1 = g_vPos[1].xy;
    float2 v2 = g_vPos[2].xy;

    float w0 = 0.0f;
    float w1 = 0.0f;
    float w2 = 0.0f;
    if ((g_flags.x & FLAG_EDGE_COVERAGE) != 0u)
    {
        // R6-D1：逐行对齐 gs_cpu_backend.cpp DrawTriangle ——
        // 1) 以 v2 为基准顶点求 denom，退化阈值 abs(denom) < 0.001f；
        // 2) winding * invAbsDenom 乘法顺序求 w0/w1，w2 = 1 - w0 - w1；
        // 3) kEdgeEpsilon = 1.0e-4f 内扩容差，消除贴边/接缝漏像素。
        float denom = (v1.y - v2.y) * (v0.x - v2.x) + (v2.x - v1.x) * (v0.y - v2.y);
        if (abs(denom) < 0.001f) discard;

        float winding = (denom < 0.0f) ? -1.0f : 1.0f;
        float invAbsDenom = 1.0f / abs(denom);
        w0 = (((v1.y - v2.y) * (p.x - v2.x) + (v2.x - v1.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w1 = (((v2.y - v0.y) * (p.x - v2.x) + (v0.x - v2.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w2 = 1.0f - w0 - w1;
        if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f) discard;
    }
    else
    {
        // 现状路径（PS2X_DX11_EDGE_COVERAGE=0 默认零改动）
        float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
        if (area == 0.0f) discard;

        w1 = ((v2.x - v0.x) * (p.y - v0.y) - (v2.y - v0.y) * (p.x - v0.x)) / (-area);
        w2 = ((v1.x - v0.x) * (p.y - v0.y) - (v1.y - v0.y) * (p.x - v0.x)) / area;
        w0 = 1.0f - w1 - w2;
        if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) discard;
    }

    // 双单精度 Z 重心插值 + 整数 Z 测试：边容差负权重钳回 [0,1]，防止边界外推偏差
    float wz1 = saturate(w1);
    float wz2 = saturate(w2);
    float2 z0 = dsFromDoubles(g_vZBits[0].x, g_vZBits[0].y);
    float2 z1 = dsFromDoubles(g_vZBits[1].x, g_vZBits[1].y);
    float2 z2 = dsFromDoubles(g_vZBits[2].x, g_vZBits[2].y);
    float2 zd = dsAdd(z0, dsAdd(dsMul(dsSub(z1, z0), float2(wz1, 0.0f)),
                                dsMul(dsSub(z2, z0), float2(wz2, 0.0f))));
    uint zv = DsToUint32(zd);

    uint zPsm = g_zInfo.y;
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    // R6-D3：按 FLAG_SWIZZLE_Z32 分派 Z32/Z24 swizzle 或旧线性地址
    uint zAddr = AddrZBufferBytes(g_zInfo.x, g_fbInfo.y, px, py, zPsm, g_flags.x);
    uint zWord = g_vram[zAddr >> 2u];
    uint zOld = (zBpp == 2u) ? ReadVram16(zAddr)
                             : ((zPsm == PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    zv &= zMaskVal;

    uint ztst = g_zInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;

    // 2-3. 顶点颜色插值 + 纹理取样与合成
    float4 cVert = ((g_flags.x & FLAG_IIP) != 0u)
                       ? (g_vCol[0] * w0 + g_vCol[1] * w1 + g_vCol[2] * w2)
                       : g_vCol[2];
    uint4 src = uint4(clamp(cVert + 0.5f, 0.0f, 255.0f));

    if ((g_flags.x & FLAG_TME) != 0u)
    {
        float uC = 0.0f;
        float vC = 0.0f;
        if ((g_flags.x & FLAG_FST) != 0u)
        {
            float2 uv = g_vTex[0].zw * w0 + g_vTex[1].zw * w1 + g_vTex[2].zw * w2;
            uC = uv.x / 16.0f;
            vC = uv.y / 16.0f;
        }
        else
        {
            float2 st = g_vTex[0].xy * w0 + g_vTex[1].xy * w1 + g_vTex[2].xy * w2;
            float qVal = max(g_vPos[0].z * w0 + g_vPos[1].z * w1 + g_vPos[2].z * w2, 1e-6f);
            uC = (st.x / qVal) * float(g_texSize.x);
            vC = (st.y / qVal) * float(g_texSize.y);
        }
        uint4 texel = SampleTex(uC, vC);
        bool tcc = (g_alphaState.w != 0u);
        if (g_texInfo.w == 0u) // MODULATE
        {
            src.rgb = min((src.rgb * texel.rgb) >> 7u, uint3(255u, 255u, 255u));
            if (tcc) src.a = min((src.a * texel.a) >> 7u, 255u);
        }
        else // DECAL（tfx>=2 HIGHLIGHT 已由 C++ 侧回退）
        {
            src.rgb = texel.rgb;
            if (tcc) src.a = texel.a;
        }
    }

    // 【待实测】FGE 雾化一期由 C++ 准入层回退；pin.fog 仅保留透传占位

    // 4. 混合（Cs/Cd/0/FIX；不支持组合已在准入层回退，此处保守默认）
    uint fbPsm = g_fbInfo.z;
    uint fbBpp = IsPsm16(fbPsm) ? 2u : 4u;
    // R6-D3：按 FLAG_SWIZZLE_C16 分派 CT16/CT16S swizzle 或旧线性地址
    uint fbAddr = AddrColorBufferBytes(g_fbInfo.x, g_fbInfo.y, px, py, fbPsm, g_flags.x);
    uint fbWord = g_vram[fbAddr >> 2u];
    uint rawDst = (fbBpp == 2u) ? ReadVram16(fbAddr) : fbWord;
    uint4 dst = UnpackPsmColor(rawDst, fbPsm);

    uint4 outCol = src;
    if ((g_flags.x & FLAG_ABE) != 0u)
    {
        uint aSel = g_alphaState.x & 3u;
        uint bSel = (g_alphaState.x >> 2u) & 3u;
        uint cSel = (g_alphaState.x >> 4u) & 3u;
        uint dSel = (g_alphaState.x >> 6u) & 3u;
        int3 ca = (aSel == 0u) ? int3(src.rgb) : ((aSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cb = (bSel == 0u) ? int3(src.rgb) : ((bSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cd = (dSel == 0u) ? int3(src.rgb) : ((dSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int cf = (cSel == 0u) ? int(src.a) : int(g_alphaState.y);
        outCol.rgb = uint3(clamp(((ca - cb) * cf) / 128 + cd, 0, 255));
    }

    // 5. 写回 VRAM（FBMSK 已在准入层拦截；32-bit 单图元无竞争直写，16-bit 原子 RMW）
    uint packed = PackPsmColor(outCol, fbPsm);
    if (fbBpp == 2u)
    {
        WriteVram16Atomic(fbAddr, packed);
    }
    else
    {
        g_vram[fbAddr >> 2u] = (fbPsm == PSM_CT24)
                                   ? ((fbWord & 0xFF000000u) | (packed & 0x00FFFFFFu))
                                   : packed;
    }

    // 写回深度（g_zInfo.w == 0 即 zmask==false 时写入）
    if (g_zInfo.w == 0u)
    {
        if (zBpp == 2u) WriteVram16Atomic(zAddr, zv);
        else g_vram[zAddr >> 2u] = (zPsm == PSM_Z24) ? ((zWord & 0xFF000000u) | (zv & 0x00FFFFFFu)) : zv;
    }
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
// 来源：reply_14（r_5cb8f14a4dfdf1f6/rc_20850cfdd5fa1644，4 Neon，COMPLETED 整文件）
// SM5.0 M1 UAV 公共头：禁用 fp64、禁用 fragment interlock、cbuffer 严格 16B 对齐

static const uint PSM_CT32  = 0u;
static const uint PSM_CT24  = 1u;
static const uint PSM_CT16  = 2u;
static const uint PSM_CT16S = 10u;
static const uint PSM_T8    = 19u;
static const uint PSM_T4    = 20u;
static const uint PSM_T8H   = 27u;
static const uint PSM_T4HL  = 36u;
static const uint PSM_T4HH  = 44u;
static const uint PSM_Z32   = 48u;
static const uint PSM_Z24   = 49u;
static const uint PSM_Z16   = 50u;
static const uint PSM_Z16S  = 58u;

static const uint FLAG_ABE       = 1u << 0u;
static const uint FLAG_IIP       = 1u << 1u;
static const uint FLAG_TME       = 1u << 2u;
static const uint FLAG_FGE       = 1u << 3u;
static const uint FLAG_AEM       = 1u << 4u;
static const uint FLAG_LINEAR    = 1u << 5u;
static const uint FLAG_FST       = 1u << 6u;
// R6-D1：边覆盖/重心对齐门控位（由 PS2X_DX11_EDGE_COVERAGE 控制，默认 0）
static const uint FLAG_EDGE_COVERAGE = 1u << 7u;
// R6-D2：非索引纹理经 C++ GSMem 解 swizzle 上传 + Load 采样门控位（PS2X_DX11_TEX_MIRROR_LAYOUT，默认 0）
static const uint FLAG_TEX_MIRROR_LAYOUT = 1u << 8u;
// R6-D3：CT16/CT16S 与 Z32/Z24 swizzle 地址门控位（PS2X_DX11_SWIZZLE_C16 / PS2X_DX11_SWIZZLE_Z32，默认 0）
static const uint FLAG_SWIZZLE_C16       = 1u << 9u;
static const uint FLAG_SWIZZLE_Z32      = 1u << 10u;

// g_flags.z 子标志
static const uint CLUT_FLAG_CSM2       = 1u << 0u;
static const uint CLUT_FLAG_USE_IDXTEX = 1u << 1u;

cbuffer GsDrawCB : register(b0)
{
    uint4  g_fbInfo;      // x=fbp(块号), y=fbw(64px单位), z=fbPsm, w=fbmsk
    uint4  g_zInfo;       // x=zbp(块号), y=zPsm, z=ztst(0..3), w=zmask(0写/1禁写)
    uint4  g_scissor;     // x=x0, y=y0, z=x1, w=y1
    uint4  g_texInfo;     // x=tbp0(字节), y=tex0.tbw, z=tex0.psm, w=tex0.tfx
    uint4  g_texSize;     // x=textureWidth, y=textureHeight, z=tex0.tw, w=tex0.th
    uint4  g_texClut;     // x=cbp, y=cpsm, z=cou, w=csa
    uint4  g_texClamp;    // x=wms|(wmt<<2), y=minu|(maxu<<16), z=minv|(maxv<<16), w=tex1.mmin
    uint4  g_alphaState;  // x=a|(b<<2)|(c<<4)|(d<<6), y=fix, z=ta0|(ta1<<8), w=tcc
    uint4  g_flags;       // x=FLAG_* 打包位, y=clutRow, z=CLUT_FLAG_*, w=0
    uint4  g_bbox;        // x=minX, y=minY, z=maxX, w=maxY
    uint4  g_mask[4];     // 16B 步长对齐掩码数组（禁止 uint[16]）
    float4 g_vPos[3];     // xy=屏幕坐标, z=q, w=fog
    float4 g_vCol[3];     // rgba (0..255)
    float4 g_vTex[3];     // xy=st, zw=uv
    uint4  g_vZBits[3];   // x=double lo32, y=double hi32, zw=0
};

RWStructuredBuffer<uint> g_vram : register(u0);
Texture2D<uint>          g_clutTex : register(t0); // 512 x clutSlots R32_UINT 环形 CLUT
Texture2D                g_texTex  : register(t1); // 非索引纹理 SRV
Texture2D<uint>          g_idxTex  : register(t2); // 索引纹理 R8_UINT（C++ 经 GSMem 解 swizzle）
SamplerState             g_sampPoint  : register(s0);
SamplerState             g_sampLinear : register(s1);

struct VsInput
{
    float2 pos   : POSITION;
    float4 color : COLOR;
    float2 tex   : TEXCOORD0;
    float  q     : TEXCOORD1;
    uint2  uv    : TEXCOORD2;
    float  fog   : TEXCOORD3;
    float2 zDs   : TEXCOORD4; // 双单精度 Z (hi, lo)
};

struct GsvIn
{
    float4 position : SV_Position;
    float4 color    : COLOR;
    float2 tex      : TEXCOORD0;
    float  q        : TEXCOORD1;
    float2 uv       : TEXCOORD2;
    float  fog      : TEXCOORD3;
    float2 zDs      : TEXCOORD4;
};

// --- Double-Single (48-bit 有效尾数，替代 Haswell 缺失的 fp64 shader ops) ---
// 【待实测】整数 Z 比较口径、深度管线缺口（VS z=0.0 / PS 不写 SV_Depth）
float2 dsTwoSum(float a, float b)
{
    precise float s = a + b;
    precise float v = s - a;
    precise float e = (a - (s - v)) + (b - v);
    return float2(s, e);
}

float2 dsAdd(float2 a, float2 b)
{
    float2 s = dsTwoSum(a.x, b.x);
    float2 t = dsTwoSum(a.y, b.y);
    precise float sy = s.y + t.x;
    s = dsTwoSum(s.x, sy);
    precise float sy2 = s.y + t.y;
    return dsTwoSum(s.x, sy2);
}

float2 dsSub(float2 a, float2 b)
{
    return dsAdd(a, float2(-b.x, -b.y));
}

float2 dsTwoProd(float a, float b)
{
    precise float p = a * b;
    float split = 4097.0f;
    precise float ca = split * a;
    precise float ah = ca - (ca - a);
    precise float al = a - ah;
    precise float cb = split * b;
    precise float bh = cb - (cb - b);
    precise float bl = b - bh;
    precise float err = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
    return float2(p, err);
}

float2 dsMul(float2 a, float2 b)
{
    float2 p = dsTwoProd(a.x, b.x);
    precise float py = p.y + a.x * b.y + a.y * b.x;
    return dsTwoSum(p.x, py);
}

// IEEE-754 fp64 (loBits, hiBits) -> double-single float2(hi, lo)
float2 dsFromDoubles(uint loBits, uint hiBits)
{
    int exp64 = int((hiBits >> 20u) & 0x7FFu) - 1023;
    if (exp64 < -120 || exp64 > 120) return float2(0.0f, 0.0f);
    float sgn = ((hiBits & 0x80000000u) != 0u) ? -1.0f : 1.0f;
    uint mantHi = (hiBits & 0x000FFFFFu) | 0x00100000u;
    uint top24 = (mantHi << 3u) | (loBits >> 29u);
    uint bot24 = (loBits >> 5u) & 0x00FFFFFFu;
    precise float hiVal = sgn * float(top24) * ldexp(1.0f, exp64 - 23);
    precise float loVal = sgn * float(bot24) * ldexp(1.0f, exp64 - 47);
    return dsAdd(float2(hiVal, 0.0f), float2(loVal, 0.0f));
}

// --- 纹理寻址：0=REPEAT, 1=CLAMP, 2=REGION_CLAMP, 3=REGION_REPEAT ---
uint ClampWrapAxis(int coord, uint dim, uint mode, uint minVal, uint maxVal)
{
    if (dim == 0u) return 0u;
    if (mode == 1u) return uint(clamp(coord, 0, int(dim) - 1));
    if (mode == 2u) return uint(clamp(coord, int(minVal), int(maxVal))) % dim;
    if (mode == 3u) return ((uint(coord) & minVal) | maxVal) % dim;
    return uint(coord) % dim;
}

uint2 ClampWrap(int2 coord, uint2 dim)
{
    uint wms = g_texClamp.x & 3u;
    uint wmt = (g_texClamp.x >> 2u) & 3u;
    uint minu = g_texClamp.y & 0xFFFFu;
    uint maxu = (g_texClamp.y >> 16u) & 0xFFFFu;
    uint minv = g_texClamp.z & 0xFFFFu;
    uint maxv = (g_texClamp.z >> 16u) & 0xFFFFu;
    return uint2(ClampWrapAxis(coord.x, dim.x, wms, minu, maxu),
                 ClampWrapAxis(coord.y, dim.y, wmt, minv, maxv));
}

// --- PSM 通道布局与 VRAM 地址辅助 ---
bool IsPsm16(uint psm)
{
    return psm == PSM_CT16 || psm == PSM_CT16S || psm == PSM_Z16 || psm == PSM_Z16S;
}

uint4 PsmChannelMask(uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S) return uint4(0x1Fu, 0x1Fu, 0x1Fu, 0x1u);
    if (psm == PSM_CT24) return uint4(0xFFu, 0xFFu, 0xFFu, 0x0u);
    return uint4(0xFFu, 0xFFu, 0xFFu, 0xFFu);
}

uint PackPsmColor(uint4 rgba, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint r5 = (rgba.r >> 3u) & 0x1Fu;
        uint g5 = (rgba.g >> 3u) & 0x1Fu;
        uint b5 = (rgba.b >> 3u) & 0x1Fu;
        uint a1 = (rgba.a >= 0x80u) ? 1u : 0u;
        return r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
    }
    return (rgba.r & 0xFFu) | ((rgba.g & 0xFFu) << 8u) |
           ((rgba.b & 0xFFu) << 16u) | ((rgba.a & 0xFFu) << 24u);
}

uint4 UnpackPsmColor(uint raw, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint a = ((raw >> 15u) & 1u) != 0u ? ((g_alphaState.z >> 8u) & 0xFFu) : (g_alphaState.z & 0xFFu);
        return uint4((raw & 0x1Fu) << 3u, ((raw >> 5u) & 0x1Fu) << 3u, ((raw >> 10u) & 0x1Fu) << 3u, a);
    }
    uint a = (psm == PSM_CT24) ? (g_alphaState.z & 0xFFu) : ((raw >> 24u) & 0xFFu);
    return uint4(raw & 0xFFu, (raw >> 8u) & 0xFFu, (raw >> 16u) & 0xFFu, a);
}

uint AddrLinearBytes(uint baseBlocks, uint bw64, uint x, uint y, uint bpp)
{
    // 【实现待定】线性地址占位；完整 PS2 页/块 swizzle 映射待与 GSCpuBackend 对齐
    uint stride = max(bw64, 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

// R7-4：CT32/CT24 PS2 页/块/列 swizzle 地址，与 PixelStorageTraits<C32>::Address 对齐。
// 表值取自 GSMem::BlockTableC32 / ColumnTable32（ps2_gs_memory.cpp）。
static const uint kC32BlockTable[4][8] =
{
    {  0u,  1u,  4u,  5u, 16u, 17u, 20u, 21u },
    {  2u,  3u,  6u,  7u, 18u, 19u, 22u, 23u },
    {  8u,  9u, 12u, 13u, 24u, 25u, 28u, 29u },
    { 10u, 11u, 14u, 15u, 26u, 27u, 30u, 31u }
};
static const uint kC32ColTable[8][8] =
{
    {  0u,  1u,  4u,  5u,  8u,  9u, 12u, 13u },
    {  2u,  3u,  6u,  7u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u, 24u, 25u, 28u, 29u },
    { 18u, 19u, 22u, 23u, 26u, 27u, 30u, 31u },
    { 32u, 33u, 36u, 37u, 40u, 41u, 44u, 45u },
    { 34u, 35u, 38u, 39u, 42u, 43u, 46u, 47u },
    { 48u, 49u, 52u, 53u, 56u, 57u, 60u, 61u },
    { 50u, 51u, 54u, 55u, 58u, 59u, 62u, 63u }
};

uint AddrC32Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks / 32u;
    uint row = (y / 32u) * max(bw64, 1u);
    uint col = x / 64u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks % 32u;
    uint px = x % 64u;
    uint py = y % 32u;
    uint yBlock = (py / 8u) % 4u;
    uint xBlock = px / 8u;
    uint blockId = kC32BlockTable[yBlock][xBlock];
    uint colId = kC32ColTable[py % 8u][px % 8u];

    uint slot = (block0 + blockId) * 64u + colId;
    uint pixelAddr = page * 2048u + slot;
    return (pixelAddr * 4u) & 0x3FFFFFu;
}

// Z32/Z24 块表（ps2_gs_memory.cpp BlockTableZ32，与 C32 共享 kC32ColTable）
static const uint kZ32BlockTable[4][8] =
{
    { 24u, 25u, 28u, 29u,  8u,  9u, 12u, 13u },
    { 26u, 27u, 30u, 31u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u,  0u,  1u,  4u,  5u },
    { 18u, 19u, 22u, 23u,  2u,  3u,  6u,  7u }
};

// CT16 块表（ps2_gs_memory.cpp BlockTableC16，64x64 页内 8 行 x 4 列共 32 块，每块 16x8 像素）
static const uint kC16BlockTable[8][4] =
{
    {  0u,  2u,  8u, 10u },
    {  1u,  3u,  9u, 11u },
    {  4u,  6u, 12u, 14u },
    {  5u,  7u, 13u, 15u },
    { 16u, 18u, 24u, 26u },
    { 17u, 19u, 25u, 27u },
    { 20u, 22u, 28u, 30u },
    { 21u, 23u, 29u, 31u }
};

// CT16S 块表（ps2_gs_memory.cpp BlockTableC16S）
static const uint kC16SBlockTable[8][4] =
{
    {  0u,  2u, 16u, 18u },
    {  1u,  3u, 17u, 19u },
    {  8u, 10u, 24u, 26u },
    {  9u, 11u, 25u, 27u },
    {  4u,  6u, 20u, 22u },
    {  5u,  7u, 21u, 23u },
    { 12u, 14u, 28u, 30u },
    { 13u, 15u, 29u, 31u }
};

// 16 位列序折叠表（与 ps2_gs_psmct16.h columnTable16 一致；((py>>1)&3)*32 叠加即等价 8x16 ColumnTable16）
static const uint kC16ColTable[2][16] =
{
    { 0u, 2u, 8u, 10u, 16u, 18u, 24u, 26u, 1u, 3u, 9u, 11u, 17u, 19u, 25u, 27u },
    { 4u, 6u, 12u, 14u, 20u, 22u, 28u, 30u, 5u, 7u, 13u, 15u, 21u, 23u, 29u, 31u }
};

// Z32/Z24 swizzle 字节地址（64x32 页、8x8 块、4B/像素，掩码 0x3FFFFF）
uint AddrZ32Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks >> 5u;
    uint row = (y >> 5u) * max(bw64, 1u);
    uint col = x >> 6u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks & 0x1Fu;
    uint px = x & 0x3Fu;
    uint py = y & 0x1Fu;
    uint blockId = kZ32BlockTable[py >> 3u][px >> 3u];
    uint colId = kC32ColTable[py & 7u][px & 7u];

    // (block0 + blockId) 跨 32 块时自动进位到下一页（32*64*4 = 8192B）
    uint slot = (block0 + blockId) * 64u + colId;
    uint pixelAddr = page * 2048u + slot;
    return (pixelAddr * 4u) & 0x3FFFFFu;
}

// CT16 swizzle 字节地址（64x64 页、16x8 块、2B/像素，返回 2 字节对齐地址，掩码 0x3FFFFF）
uint AddrC16Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks >> 5u;
    // 16 位页高为 64 像素（y >> 6），页宽为 64 像素（x >> 6）
    uint row = (y >> 6u) * max(bw64, 1u);
    uint col = x >> 6u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks & 0x1Fu;
    uint px = x & 0x3Fu;
    uint py = y & 0x3Fu;
    uint blockId = kC16BlockTable[(py >> 3u) & 7u][(px >> 4u) & 3u];
    uint colPx = ((py >> 1u) & 3u) * 32u + kC16ColTable[py & 1u][px & 0xFu];

    // 1 页 = 4096 像素，1 块 = 128 像素；bit1 决定 32 位字内低/高半字
    uint slot = (block0 + blockId) * 128u + colPx;
    uint pixelAddr = page * 4096u + slot;
    return (pixelAddr * 2u) & 0x3FFFFFu;
}

// CT16S swizzle 字节地址（64x64 页、16x8 块、BlockTableC16S 块序，掩码 0x3FFFFF）
uint AddrC16SSwizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks >> 5u;
    uint row = (y >> 6u) * max(bw64, 1u);
    uint col = x >> 6u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks & 0x1Fu;
    uint px = x & 0x3Fu;
    uint py = y & 0x3Fu;
    uint blockId = kC16SBlockTable[(py >> 3u) & 7u][(px >> 4u) & 3u];
    uint colPx = ((py >> 1u) & 3u) * 32u + kC16ColTable[py & 1u][px & 0xFu];

    uint slot = (block0 + blockId) * 128u + colPx;
    uint pixelAddr = page * 4096u + slot;
    return (pixelAddr * 2u) & 0x3FFFFFu;
}

// 16 位半字读取辅助（与 WriteVram16Atomic 高低半字 shift 完全对称）
uint ReadVram16(uint byteAddr)
{
    uint wordVal = g_vram[byteAddr >> 2u];
    uint shift = (byteAddr & 2u) * 8u;
    return (wordVal >> shift) & 0xFFFFu;
}

// 颜色目标地址分派（FLAG_SWIZZLE_C16 对应 C++ cfg.enableSwizzleC16，关时沿用 AddrLinearBytes）
uint AddrColorBufferBytes(uint baseBlocks, uint bw64, uint x, uint y, uint fbPsm, uint flags)
{
    if (fbPsm == PSM_CT16)
    {
        return ((flags & FLAG_SWIZZLE_C16) != 0u)
                   ? AddrC16Swizzle(baseBlocks, bw64, x, y)
                   : AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    }
    if (fbPsm == PSM_CT16S)
    {
        return ((flags & FLAG_SWIZZLE_C16) != 0u)
                   ? AddrC16SSwizzle(baseBlocks, bw64, x, y)
                   : AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    }
    return AddrC32Swizzle(baseBlocks, bw64, x, y);
}

// 深度目标地址分派（FLAG_SWIZZLE_Z32 对应 C++ cfg.enableSwizzleZ32，关时沿用 AddrLinearBytes）
uint AddrZBufferBytes(uint baseBlocks, uint bw64, uint x, uint y, uint zPsm, uint flags)
{
    if ((zPsm == PSM_Z32 || zPsm == PSM_Z24) && ((flags & FLAG_SWIZZLE_Z32) != 0u))
    {
        return AddrZ32Swizzle(baseBlocks, bw64, x, y);
    }
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    return AddrLinearBytes(baseBlocks, bw64, x, y, zBpp);
}

// 16-bit 原子半字 RMW（带 out 原值参数）
void WriteVram16Atomic(uint byteAddr, uint val16)
{
    uint wordIdx = byteAddr >> 2u;
    uint shift = (byteAddr & 2u) * 8u;
    uint clearMask = ~(0xFFFFu << shift);
    uint prevVal = 0u;
    InterlockedAnd(g_vram[wordIdx], clearMask, prevVal);
    InterlockedOr(g_vram[wordIdx], (val16 & 0xFFFFu) << shift, prevVal);
}

----- END FILE -----


----- FILE: dx11_work/02_agx/round10/code_q1/ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp -----
// File: ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp
// Q5-④：无窗口离屏 compare 夹具（不依赖 raylib 窗口；支持真机 HD4400 或 PS2X_GS_DX11_WARP=1）。
// 覆盖：DepthTarget::RunSelfCheck、I_Z32_WriteTest、F_ZWrite（开/默认关）、Z24 1:1 映射、
// Z32 float 有损事实、ZMSK 极性、GEQUAL/GREATER 禁用、非索引 CT32/CT16 与 T8 多 CLUT 回归。
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/ps2_gs_memory.h"

// 按 HEAD PRIVATE include 目录适配（include/ + src/lib/gs/dx11）
#if __has_include("runtime/gs/dx11/gs_dx11_depth_target.h")
#include "runtime/gs/dx11/gs_dx11_depth_target.h"
#else
#include "gs_dx11_depth_target.h"
#endif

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
                             float x2, float y2, double z2,
                             uint8_t ztst = 1u) noexcept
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
    gs.test = PackTestReg(/*zte=*/true, ztst);
    gs.alpha = PackAlphaReg(0u, 2u, 2u, 1u, 0x40u); // (Cs - 0)*FIX/128 + Cd

    b.vertices[0] = GSVertex{x0, y0, z0, 220u, 60u, 40u, 0x80u, 0.0f, 0.0f, 1.0f, 0u, 0u, 0u};
    b.vertices[1] = GSVertex{x1, y1, z1, 40u, 200u, 80u, 0x80u, 1.0f, 0.0f, 1.0f, 1024u, 0u, 0u};
    b.vertices[2] = GSVertex{x2, y2, z2, 50u, 90u, 230u, 0x80u, 0.0f, 1.0f, 1.0f, 0u, 1024u, 0u};
    return b;
}

// 预填合成纹理与两套 CLUT 至后端 VRAM（统一通过 WriteVram 走 swizzle）
void SeedSyntheticTextures(GSRasterBackend &be)
{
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

    // 预填非零深度底值：验证 Z24 高 8 位 0xA5 保留与未覆盖像素不被污染
    if (checkDepth)
    {
        const uint32_t zbBlocks = checkZbpPages << 5u;
        const uint32_t initZ = (checkZPsm == GS_PSM_Z24) ? 0xA5112233u : 0x00001234u;
        for (uint32_t y = 0u; y < kHeight; ++y)
        {
            for (uint32_t x = 0u; x < kWidth; ++x)
            {
                cpu.WriteVram(GS_PSM_Z32, zbBlocks, 4u, x, y, initZ);
                dx.WriteVram(GS_PSM_Z32, zbBlocks, 4u, x, y, initZ);
            }
        }
    }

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
                // Z24 同样按 Z32 整字读出以核验高 8 位未被破坏
                const uint32_t readPsm = (checkZPsm == GS_PSM_Z24) ? GS_PSM_Z32 : checkZPsm;
                const uint32_t rz = cpu.ReadVram(readPsm, zbBlocks, 4u, x, y);
                const uint32_t tz = dx.ReadVram(readPsm, zbBlocks, 4u, x, y);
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
    std::printf("[%s] %-32s colorDiff=%u/%u depthDiff=%u/%u accepted=%llu fallback=%llu "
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
    // 0. 静态自检断言：Z24 1:1 映射、Z32 float 有损事实、ZMSK 极性、GEQUAL/GREATER 禁用、默认关行为
    char errBuf[160]{};
    if (!GSDx11DepthTarget::RunSelfCheck(errBuf, sizeof(errBuf)))
    {
        std::printf("[FAIL] DepthTarget::RunSelfCheck: %s\n", errBuf);
        return 1;
    }
    std::printf("[PASS] DepthTarget::RunSelfCheck (Z24 1:1 / Z32 lossy / ZMSK / GEQUAL&GREATER / default-off)\n");

    const GSDx11Config envCfg = LoadGSDx11ConfigFromEnv();

    // 默认关基线配置（模拟不设 PS2X_DX11_Z32_DEPTH 与 PS2X_DX11_EDGE_COVERAGE）
    GSDx11Config defaultOffCfg = envCfg;
    defaultOffCfg.backend = GSDx11BackendChoice::Dx11;
    defaultOffCfg.enableCompare = true;
    defaultOffCfg.enableEdgeCoverage = false;
    defaultOffCfg.enableTexMirrorLayout = false;
    defaultOffCfg.enableZ32Depth = false;

    // 仅开 Z32_DEPTH（刻意保持 enableEdgeCoverage=false，验证联动修复 F_ZWrite edgeDiff=506）
    GSDx11Config z32OnlyCfg = defaultOffCfg;
    z32OnlyCfg.enableZ32Depth = true;
    z32OnlyCfg.enableSwizzleZ32 = true;

    // 全新路径配置（TEX_MIRROR_LAYOUT + Z32_DEPTH + CLUT + HW_BLEND）
    GSDx11Config newCfg = defaultOffCfg;
    newCfg.enableEdgeCoverage = true;
    newCfg.enableTexMirrorLayout = true;
    newCfg.enableSwizzleC16 = true;
    newCfg.enableSwizzleZ32 = true;
    newCfg.enableZ32Depth = true;
    newCfg.enableClutSample = true;
    newCfg.hwBlendOpen = true;
    newCfg.sameStateBatching = true;

    bool allPass = true;

    // 1. 纯色 + ABE 混合（多 FBP）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t0 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                  16.0f, 16.0f, 1000.0, 220.0f, 32.0f, 1000.0, 48.0f, 224.0f, 1000.0);
            be.Submit(t0);
            auto t1 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, true,
                                  40.0f, 40.0f, 2000.0, 240.0f, 120.0f, 2000.0, 60.0f, 240.0f, 2000.0);
            t1.state.prim.abe = true;
            be.Submit(t1);
            auto tOtherFb = MakeBaseTri(kFbp1Pages, kZbpPages, GS_PSM_Z32, true,
                                        10.0f, 10.0f, 500.0, 120.0f, 20.0f, 500.0, 20.0f, 120.0f, 500.0);
            be.Submit(tOtherFb);
        };
        const auto res = RunCompareCase("A_Solid_ABE_MultiFBP", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass;
    }

    // 2. B_Textured_CT32（R6-D2 回归）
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
            t.state.context.tex0.tfx = 1u;
            t.state.context.tex0.tcc = 1u;
            be.Submit(t);
        };
        const auto res = RunCompareCase("B_Textured_CT32", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, false, emit);
        PrintResult(res);
        allPass = allPass && res.pass && (res.accepted > 0ull);
    }

    // 3. CT16 + TEXA 切换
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

    // 4. T8 索引纹理多 CLUT 回归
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

    // 5. E_DepthWrite_Z24（验证 Z24 写回 + 高 8 位 0xA5 保留；预期：colorDiff==0, depthDiff==0, accepted==1, fallback==0）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z24, /*zmask=*/false,
                                 24.0f, 24.0f, 0x00123456, 224.0f, 24.0f, 0x00654321, 24.0f, 224.0f, 0x00ABCDEF);
            be.Submit(t);
        };
        const auto res = RunCompareCase("E_DepthWrite_Z24_Enabled", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z24, true, emit);
        PrintResult(res);
        allPass = allPass && res.pass && (res.accepted == 1ull) && (res.fallback == 0ull);
    }

    // 6. F_ZWrite（开启态仅开 Z32_DEPTH 验证 edgeDiff==0；默认关必须 fallback==1 && diff==0）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                 18.0f, 22.0f, 0x00400000, 238.0f, 54.0f, 0x00400000, 42.0f, 234.0f, 0x00400000);
            be.Submit(t);
        };
        const auto resOn = RunCompareCase("F_ZWrite_Enabled_NoEdgeFlag", z32OnlyCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOn);
        const auto resOff = RunCompareCase("F_ZWrite_DefaultOff", defaultOffCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOff);
        // 达标口径：开态 colorDiff(edgeDiff)==0 && depthDiff==0 && accepted==1 && fallback==0；
        // 默认关：accepted==0 && fallback==1 && colorDiff==0 && depthDiff==0
        allPass = allPass && resOn.pass && (resOn.accepted == 1ull) && (resOn.fallback == 0ull) &&
                  resOff.pass && (resOff.accepted == 0ull) && (resOff.fallback == 1ull);
    }

    // 7. I_Z32_WriteTest（>2^24 精确整数 Z32 + 接近 0xFFFFFFFF 边界；验证 precise Double-Single 与 DsToUint32）
    {
        auto emit = [](GSRasterBackend &be) {
            auto t1 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                  20.0f, 20.0f, 0x01234567, 160.0f, 28.0f, 0x01234567, 28.0f, 160.0f, 0x01234567);
            be.Submit(t1);
            auto t2 = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                  120.0f, 120.0f, 4294967280.0, 240.0f, 124.0f, 4294967280.0, 124.0f, 240.0f, 4294967280.0);
            be.Submit(t2);
        };
        const auto resOn = RunCompareCase("I_Z32_WriteTest_Enabled", z32OnlyCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOn);
        const auto resOff = RunCompareCase("I_Z32_WriteTest_DefaultOff", defaultOffCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(resOff);
        // 达标口径：开态 zDiff==0, colorDiff==0, accepted==2, fallback==0；默认关 accepted==0, fallback==2, diff==0
        allPass = allPass && resOn.pass && (resOn.accepted == 2ull) && (resOn.fallback == 0ull) &&
                  resOff.pass && (resOff.accepted == 0ull) && (resOff.fallback == 2ull);
    }

    // 8. GEQUAL(2) 与 GREATER(3) 禁用运行时回退验证（反深度归一化未完成前必须拒收走 CPU）
    {
        auto emit = [](GSRasterBackend &be) {
            auto tGe = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                   24.0f, 24.0f, 0x00800000, 140.0f, 24.0f, 0x00800000, 24.0f, 140.0f, 0x00800000,
                                   /*ztst=*/2u);
            be.Submit(tGe);
            auto tGt = MakeBaseTri(kFbp0Pages, kZbpPages, GS_PSM_Z32, /*zmask=*/false,
                                   100.0f, 100.0f, 0x00900000, 220.0f, 100.0f, 0x00900000, 100.0f, 220.0f, 0x00900000,
                                   /*ztst=*/3u);
            be.Submit(tGt);
        };
        const auto res = RunCompareCase("J_ZTest_GEQUAL_GREATER_Reject", newCfg, kFbp0Pages, kZbpPages, GS_PSM_Z32, true, emit);
        PrintResult(res);
        // 达标口径：accepted==0 && fallback==2 && colorDiff==0 && depthDiff==0
        allPass = allPass && res.pass && (res.accepted == 0ull) && (res.fallback == 2ull);
    }

    std::printf("Q5_COMPARE_OVERALL: %s\n", allPass ? "PASS" : "FAIL");
    return allPass ? 0 : 1;
}
----- END FILE -----


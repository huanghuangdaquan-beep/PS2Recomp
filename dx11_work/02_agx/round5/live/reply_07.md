生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 设计你的 C++20 渲染级回放框架模块
模型输出:
## 裁决要点

- **Harness 边界**：`smoke/dx11_compare_selfcheck.cpp` 独立于 runtime/raylib 构建，直连 `GSCpuBackend` 与 `GSDx11Backend`；只测渲染级 VRAM 语义一致性与准入/回退可观测性，不测前端窗口/交换链，也不做任何游戏名、VRAM 地址或图元序列特化。
- **双后端严格隔离**：每个用例分配两份独立 4MiB VRAM（`cpuVram` / `dxVram`），先通过参考 `GSCpuBackend::WriteVram` 生成完全一致的初始字节镜像（含纹理/CLUT/底色），再分别执行 `Initialize → [LoadClut / TextureFlush] → Submit(序列) → Flush → Sync(GSSyncReason::Finish) → Present`；强制 `enableCompare = true`、`asyncPull = false`，避免异步回读干扰逐像素判定。
- **计数与一致率口径**：
  - 按 `AcceptedCount()` / `FallbackCount()` / `RejectCount(0..31)` 将用例严格分级为 `GPU_PASS`、`GPU_DIFF`、`PARTIAL_GPU`、`FALLBACK`、`FALLBACK_DIFF`、`DEVICE_FAIL`。
  - `accepted == 0 && fallback > 0` 的用例只标 `FALLBACK`（验证回退通路不破环 CPU 语义），**绝不计入 GPU 像素一致率**；整轮运行若 `totalGpuAccepted == 0` 返回退出码 `3`，杜绝“全回退伪装 PASS”。
  - 同时比对 `dxBackend.ReadVram(...)` 与 `dxBackend.SnapshotVram(...)` 经 `GSMem` 读回的结果，捕获漏回拷/脏页遗漏。
- **默认开关翻 1 门槛分级**：`PS2X_DX11_SAME_STATE_BATCH` 与 `PS2X_DX11_HW_BLEND` 分开验收、不捆绑，均要求在 WARP 与目标核显 **Intel HD Graphics 4400（驱动 `20.19.15.4531`）** 双端达标后才允许将 `gs_dx11_config.h` 默认值从 `false` 改为 `true`。

---

=== FILE: smoke/dx11_compare_selfcheck.cpp ===
```cpp
// DX11 渲染级逐像素对比自检（独立于 runtime/raylib 构建，直构 CPU 参考与 DX11 后端）。
// 流程：两份独立 4MiB VRAM 写入相同初态 -> 分别 Initialize -> [TextureFlush/LoadClut] ->
//       Submit(序列) -> Flush -> Sync(Finish) -> Present -> 按 PSM 经 GSMem 逐像素比对。
// 口径：回退 CPU 的用例单独标注 FALLBACK，不计入 GPU 像素一致率；设备初始化失败或掉驱动单独退出码。

#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;

// 帧缓冲布局：页 0..31（256x256 CT32 = 256KiB = 1024 blocks），与 Z 缓冲/纹理/CLUT 严格不重叠。
constexpr uint32_t kFbp = 0u;
constexpr uint32_t kFbpBlocks = kFbp << 5u;
constexpr uint32_t kFbw = 4u; // 4 * 64 = 256 px
constexpr uint32_t kWidth = kFbw * 64u;
constexpr uint32_t kHeight = 256u;

// Z 缓冲布局：页 32..63（256KiB..512KiB）。
constexpr uint32_t kZbp = 32u;

// 纹理与 CLUT 布局（block 单位，1 block = 256B）：
// 512KiB = 2048 blocks；640KiB = 2560 blocks；768KiB = 3072 blocks。
constexpr uint32_t kTexCt32Tbp0 = 2048u;
constexpr uint32_t kTexT8Tbp0 = 2560u;
constexpr uint32_t kClutCbp = 3072u;

// 退出码口径（与 gs_compare_selfcheck.cpp 保持兼容并细分失败类别）：
// 0: 全部 GPU 准入用例 0 差异且回退用例 CPU 一致，且至少 1 个图元真实走 GPU
// 1: 命令行参数错误
// 2: DX11 设备初始化失败或运行期 DeviceLost
// 3: 整轮零 GPU 准入（防止全回退伪造通过）
// 4: GPU 准入用例存在像素差异，或 ReadVram 与 SnapshotVram 不一致
// 5: 仅回退 CPU 的用例存在像素差异（说明回退同步/VRAM 镜像通路有缺陷）
constexpr int kExitOk = 0;
constexpr int kExitBadArgs = 1;
constexpr int kExitDeviceFail = 2;
constexpr int kExitNoGpuWork = 3;
constexpr int kExitGpuDiff = 4;
constexpr int kExitFallbackDiff = 5;

enum class CaseVerdict : uint8_t
{
    GpuPass = 0,
    GpuDiff = 1,
    PartialGpuPass = 2,
    PartialGpuDiff = 3,
    FallbackParity = 4,
    FallbackDiff = 5,
    DeviceFail = 6,
};

const char *VerdictName(CaseVerdict v) noexcept
{
    switch (v)
    {
    case CaseVerdict::GpuPass: return "GPU_PASS";
    case CaseVerdict::GpuDiff: return "GPU_DIFF";
    case CaseVerdict::PartialGpuPass: return "PARTIAL_GPU_PASS";
    case CaseVerdict::PartialGpuDiff: return "PARTIAL_GPU_DIFF";
    case CaseVerdict::FallbackParity: return "FALLBACK";
    case CaseVerdict::FallbackDiff: return "FALLBACK_DIFF";
    case CaseVerdict::DeviceFail:
    default: return "DEVICE_FAIL";
    }
}

struct CaseSpec
{
    const char *name = "";
    const char *note = "";
    uint8_t framePsm = GS_PSM_CT32;
    bool needLoadClut = false;
    bool needTextureFlush = false;
    bool seedBackground = false;
    uint32_t backgroundRgba = 0xFF305080u; // ABGR: R=0x80, G=0x50, B=0x30, A=0xFF
    bool seedCt32Tex = false;
    bool seedT8ClutTex = false;
    GSTex0Reg clutTex0{};
    GSTexClutReg clutReg{};
    std::vector<GSPrimitiveBatch> batches;
};

struct CompareResult
{
    const char *name = "";
    const char *note = "";
    CaseVerdict verdict = CaseVerdict::DeviceFail;
    uint64_t totalPixels = 0u;
    uint64_t exactDiffPixels = 0u;
    uint64_t tolDiffPixels = 0u;
    uint64_t snapMismatchPixels = 0u;
    uint32_t firstX = UINT32_MAX;
    uint32_t firstY = UINT32_MAX;
    uint32_t firstCpuPx = 0u;
    uint32_t firstDxPx = 0u;
    uint32_t maxChannelDelta = 0u;
    uint64_t dxAccepted = 0u;
    uint64_t dxFallback = 0u;
    uint64_t dxClutSkip = 0u;
    uint64_t rejectCounts[32]{};
    bool dxReady = false;
    bool deviceLost = false;
    std::string lastError;
};

// 构造通用基线三角：CT32，zmask=true 且 ZTE=1/ZTST=1(ALWAYS)，匹配 DX11 准入位口径。
GSPrimitiveBatch MakeBaseTriangle(uint8_t framePsm = GS_PSM_CT32) noexcept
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
    batch.state.textureWidth = 1u;
    batch.state.textureHeight = 1u;
    batch.state.linearFilter = false;

    GSContext &gs = batch.state.context;
    gs.frame.fbp = kFbp;
    gs.frame.fbw = kFbw;
    gs.frame.psm = framePsm;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kWidth - 1u;
    gs.scissor.y1 = kHeight - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.fba = 0u;
    gs.zbuf.zbp = kZbp;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true; // 位口径：zmask=true 表示禁止 Z 写入，满足 DX11 eval 准入条件
    // TEST 寄存器：bit16=ZTE(1)，bits17..18=ZTST(1=ALWAYS)。
    gs.test = (1ull << 16u) | (1ull << 17u);

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{156.0f, 100.0f, 0.0, 255, 60, 60, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{128.0f, 156.0f, 0.0, 255, 60, 60, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    return batch;
}

GSPresentationRequest MakePresentRequest(uint8_t framePsm) noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull;
    req.display1 = (static_cast<uint64_t>(kWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(framePsm) & 0x1Full) << 15u);
    GSFrameReg src{};
    src.fbp = kFbp;
    src.fbw = kFbw;
    src.psm = framePsm;
    src.fbmsk = 0u;
    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = kFbp;
    req.contextFrames[0] = src;
    return req;
}

// 打包 RGBA8 -> CT16 (RGBA5551) 用于 CT16 底色初始化。
uint16_t PackRgba8ToCt16(uint32_t rgba) noexcept
{
    const uint32_t r = (rgba & 0xFFu) >> 3u;
    const uint32_t g = ((rgba >> 8u) & 0xFFu) >> 3u;
    const uint32_t b = ((rgba >> 16u) & 0xFFu) >> 3u;
    const uint32_t a = ((rgba >> 24u) & 0xFFu) >= 0x80u ? 1u : 0u;
    return static_cast<uint16_t>(r | (g << 5u) | (b << 10u) | (a << 15u));
}

// 使用参考 GSCpuBackend::WriteVram 预填初始 4MiB VRAM，避免手工重复 swizzle 公式。
void SeedInitialVram(const CaseSpec &spec, std::vector<uint8_t> &vram)
{
    std::fill(vram.begin(), vram.end(), static_cast<uint8_t>(0u));
    if (!spec.seedBackground && !spec.seedCt32Tex && !spec.seedT8ClutTex)
    {
        return;
    }

    GSCpuBackend seeder;
    seeder.Initialize(vram.data(), static_cast<uint32_t>(vram.size()));

    if (spec.seedBackground)
    {
        const uint32_t bgVal = (spec.framePsm == GS_PSM_CT16)
                                   ? static_cast<uint32_t>(PackRgba8ToCt16(spec.backgroundRgba))
                                   : spec.backgroundRgba;
        for (uint32_t y = 0u; y < kHeight; ++y)
        {
            for (uint32_t x = 0u; x < kWidth; ++x)
            {
                seeder.WriteVram(spec.framePsm, kFbpBlocks, kFbw, x, y, bgVal);
            }
        }
    }

    if (spec.seedCt32Tex)
    {
        // 16x16 非零棋盘+渐变 CT32 纹理（含变化 alpha，同时服务 Case B 与 Case D2）。
        for (uint32_t y = 0u; y < 16u; ++y)
        {
            for (uint32_t x = 0u; x < 16u; ++x)
            {
                const bool checker = ((x >> 2u) ^ (y >> 2u)) & 1u;
                const uint32_t r = checker ? (40u + x * 12u) : (220u - x * 8u);
                const uint32_t g = 48u + y * 11u;
                const uint32_t b = checker ? 210u : 70u;
                const uint32_t a = checker ? 0x60u : 0x30u; // PS2 alpha 刻度（0x80=1.0）
                const uint32_t px = (r & 0xFFu) | ((g & 0xFFu) << 8u) |
                                    ((b & 0xFFu) << 16u) | ((a & 0xFFu) << 24u);
                seeder.WriteVram(GS_PSM_CT32, kTexCt32Tbp0, 1u, x, y, px);
            }
        }
    }

    if (spec.seedT8ClutTex)
    {
        // 256 色 CSM1 CLUT（16x16 CT32 布局，存于 kClutCbp）。
        for (uint32_t idx = 0u; idx < 256u; ++idx)
        {
            const uint32_t cx = idx & 15u;
            const uint32_t cy = idx >> 4u;
            const uint32_t r = (idx * 5u + 17u) & 0xFFu;
            const uint32_t g = (idx * 9u + 43u) & 0xFFu;
            const uint32_t b = (255u - idx) & 0xFFu;
            const uint32_t a = 0x80u;
            const uint32_t color = r | (g << 8u) | (b << 16u) | (a << 24u);
            seeder.WriteVram(GS_PSM_CT32, kClutCbp, 1u, cx, cy, color);
        }

        // 16x16 T8 索引纹理（存于 kTexT8Tbp0）。
        for (uint32_t y = 0u; y < 16u; ++y)
        {
            for (uint32_t x = 0u; x < 16u; ++x)
            {
                const uint32_t index = ((y * 16u) + x) & 0xFFu;
                seeder.WriteVram(GS_PSM_T8, kTexT8Tbp0, 1u, x, y, index);
            }
        }
    }
}

uint32_t ReadFramePixelFromVram(const uint8_t *vram, uint8_t psm, uint32_t x, uint32_t y) noexcept
{
    if (psm == GS_PSM_CT16)
    {
        return static_cast<uint32_t>(GSMem::ReadCT16(vram, kFbpBlocks, kFbw, x, y));
    }
    return GSMem::ReadCT32(vram, kFbpBlocks, kFbw, x, y);
}

uint32_t ChannelMaxDelta(uint8_t psm, uint32_t a, uint32_t b) noexcept
{
    if (psm == GS_PSM_CT16)
    {
        const auto absDiff = [](uint32_t u, uint32_t v) noexcept -> uint32_t {
            return u > v ? (u - v) : (v - u);
        };
        const uint32_t dr = absDiff(a & 0x1Fu, b & 0x1Fu);
        const uint32_t dg = absDiff((a >> 5u) & 0x1Fu, (b >> 5u) & 0x1Fu);
        const uint32_t db = absDiff((a >> 10u) & 0x1Fu, (b >> 10u) & 0x1Fu);
        const uint32_t da = absDiff((a >> 15u) & 0x1u, (b >> 15u) & 0x1u);
        return std::max(std::max(dr, dg), std::max(db, da));
    }

    uint32_t maxD = 0u;
    for (uint32_t shift = 0u; shift < 32u; shift += 8u)
    {
        const uint32_t ca = (a >> shift) & 0xFFu;
        const uint32_t cb = (b >> shift) & 0xFFu;
        const uint32_t d = ca > cb ? (ca - cb) : (cb - ca);
        if (d > maxD)
        {
            maxD = d;
        }
    }
    return maxD;
}

// ---- 用例矩阵构造 ----

// Case A：纯色三角（CT32，zmask=1，ztst=Always）。
CaseSpec BuildCaseA_Solid()
{
    CaseSpec spec{};
    spec.name = "A_Solid_CT32";
    spec.note = "solid tri, CT32, zmask=1, ztst=ALWAYS";
    spec.framePsm = GS_PSM_CT32;
    spec.batches.push_back(MakeBaseTriangle(GS_PSM_CT32));
    return spec;
}

// Case A2：同态多三角/多 bbox 连续批（验证 PS2X_DX11_SAME_STATE_BATCH 与 preciseDirtyPages）。
CaseSpec BuildCaseA2_SameStateMultiBbox(uint32_t repeatFrames)
{
    CaseSpec spec{};
    spec.name = "A2_SameStateBatch_CT32";
    spec.note = "multi-bbox same-state tris (gate for SAME_STATE_BATCH)";
    spec.framePsm = GS_PSM_CT32;

    const uint32_t loops = std::max<uint32_t>(1u, repeatFrames);
    for (uint32_t f = 0u; f < loops; ++f)
    {
        const float dx = static_cast<float>((f % 4u) * 8u);
        for (uint32_t i = 0u; i < 6u; ++i)
        {
            GSPrimitiveBatch b = MakeBaseTriangle(GS_PSM_CT32);
            const float ox = 16.0f + static_cast<float>((i % 3u) * 72u) + dx;
            const float oy = 20.0f + static_cast<float>((i / 3u) * 96u);
            const uint8_t r = static_cast<uint8_t>(60u + i * 30u);
            const uint8_t g = static_cast<uint8_t>(220u - i * 25u);
            const uint8_t bl = static_cast<uint8_t>(80u + (f * 13u) % 140u);
            b.vertices[0] = GSVertex{ox, oy, 0.0, r, g, bl, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
            b.vertices[1] = GSVertex{ox + 52.0f, oy + 6.0f, 0.0, r, g, bl, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
            b.vertices[2] = GSVertex{ox + 24.0f, oy + 58.0f, 0.0, r, g, bl, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
            spec.batches.push_back(b);
        }
    }
    return spec;
}

// Case A3：CT16 帧缓冲口径校验（验证 GSMem::ReadCT16 比较通路）。
CaseSpec BuildCaseA3_SolidCt16()
{
    CaseSpec spec{};
    spec.name = "A3_Solid_CT16";
    spec.note = "solid tri, CT16 readback parity";
    spec.framePsm = GS_PSM_CT16;
    spec.batches.push_back(MakeBaseTriangle(GS_PSM_CT16));
    return spec;
}

// Case B：CT32 纹理（tme=1，tcc=0，简单 UV，REPEAT）。
CaseSpec BuildCaseB_TexCt32()
{
    CaseSpec spec{};
    spec.name = "B_TexCT32";
    spec.note = "tme=1, CT32 16x16, tcc=0, REPEAT";
    spec.framePsm = GS_PSM_CT32;
    spec.seedCt32Tex = true;
    spec.needTextureFlush = true;

    GSPrimitiveBatch b = MakeBaseTriangle(GS_PSM_CT32);
    b.state.prim.tme = true;
    b.state.prim.fst = false; // STQ 归一化坐标
    b.state.textureWidth = 16u;
    b.state.textureHeight = 16u;

    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = kTexCt32Tbp0;
    gs.tex0.tbw = 1u;
    gs.tex0.psm = GS_PSM_CT32;
    gs.tex0.tw = 4u; // 1<<4 = 16
    gs.tex0.th = 4u; // 1<<4 = 16
    gs.tex0.tcc = 0u;
    gs.tex0.tfx = 0u; // MODULATE
    gs.clamp = 0ull;  // WMS=0(REPEAT), WMT=0(REPEAT)

    // 顶点色置 0x80（PS2 MODULATE 单位值 1.0），UV 跨 [0, 2] 同步覆盖 REPEAT 环绕。
    b.vertices[0] = GSVertex{64.0f, 64.0f, 0.0, 128, 128, 128, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    b.vertices[1] = GSVertex{192.0f, 64.0f, 0.0, 128, 128, 128, 128, 1.0f, 2.0f, 0.0f, 512, 0, 0};
    b.vertices[2] = GSVertex{128.0f, 192.0f, 0.0, 128, 128, 128, 128, 1.0f, 1.0f, 2.0f, 256, 512, 0};
    spec.batches.push_back(b);
    return spec;
}

// Case C：T8 + CLUT（索引纹理，256 色 CSM1；前置 Q2 PS2X_DX11_CLUT_SAMPLE=1 开关）。
CaseSpec BuildCaseC_TexT8Clut()
{
    CaseSpec spec{};
    spec.name = "C_TexT8_CLUT";
    spec.note = "T8 + 256-entry CSM1 CLUT (requires PS2X_DX11_CLUT_SAMPLE=1)";
    spec.framePsm = GS_PSM_CT32;
    spec.seedT8ClutTex = true;
    spec.needTextureFlush = true;
    spec.needLoadClut = true;

    GSPrimitiveBatch b = MakeBaseTriangle(GS_PSM_CT32);
    b.state.prim.tme = true;
    b.state.prim.fst = false;
    b.state.textureWidth = 16u;
    b.state.textureHeight = 16u;

    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = kTexT8Tbp0;
    gs.tex0.tbw = 1u;
    gs.tex0.psm = GS_PSM_T8;
    gs.tex0.tw = 4u;
    gs.tex0.th = 4u;
    gs.tex0.tcc = 1u; // RGBA
    gs.tex0.tfx = 1u; // DECAL
    gs.tex0.cbp = kClutCbp;
    gs.tex0.cpsm = GS_PSM_CT32;
    gs.tex0.csm = 0u; // CSM1
    gs.tex0.csa = 0u;
    gs.tex0.cld = 1u; // 触发 LoadClut
    gs.clamp = 0ull;

    b.state.texclut.cbw = 1u;
    b.state.texclut.cou = 0u;
    b.state.texclut.cov = 0u;

    b.vertices[0] = GSVertex{72.0f, 72.0f, 0.0, 128, 128, 128, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    b.vertices[1] = GSVertex{184.0f, 72.0f, 0.0, 128, 128, 128, 128, 1.0f, 1.0f, 0.0f, 256, 0, 0};
    b.vertices[2] = GSVertex{128.0f, 184.0f, 0.0, 128, 128, 128, 128, 1.0f, 0.5f, 1.0f, 128, 256, 0};

    spec.clutTex0 = gs.tex0;
    spec.clutReg = b.state.texclut;
    spec.batches.push_back(b);
    return spec;
}

// Case D1：ABE 混合（顶点 alpha；固定 ALPHA=(Cs-Cd)*As + Cd，预填非零底色）。
CaseSpec BuildCaseD1_AbeVertexAlpha()
{
    CaseSpec spec{};
    spec.name = "D1_ABE_VertexAlpha";
    spec.note = "abe=1, src-over (A=0,B=1,C=0,D=1), vertex alpha=0x40 (gate for HW_BLEND)";
    spec.framePsm = GS_PSM_CT32;
    spec.seedBackground = true;
    spec.backgroundRgba = 0x802060A0u;

    GSPrimitiveBatch b = MakeBaseTriangle(GS_PSM_CT32);
    b.state.prim.abe = true;
    // ALPHA 位域：A=0(Cs), B=1(Cd), C=0(As), D=1(Cd) -> (Cs - Cd) * As + Cd。
    b.state.context.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u);
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].r = 220u;
        b.vertices[i].g = 80u;
        b.vertices[i].b = 40u;
        b.vertices[i].a = 0x40u; // PS2 0.5 alpha
    }
    spec.batches.push_back(b);
    return spec;
}

// Case D2：ABE 混合（纹理 alpha；tme=1, tcc=1, tfx=1 DECAL，固定 src-over）。
CaseSpec BuildCaseD2_AbeTexAlpha()
{
    CaseSpec spec{};
    spec.name = "D2_ABE_TexAlpha";
    spec.note = "abe=1 + tme=1, tcc=1, texture alpha (gate for HW_BLEND)";
    spec.framePsm = GS_PSM_CT32;
    spec.seedBackground = true;
    spec.backgroundRgba = 0x80307040u;
    spec.seedCt32Tex = true;
    spec.needTextureFlush = true;

    GSPrimitiveBatch b = MakeBaseTriangle(GS_PSM_CT32);
    b.state.prim.abe = true;
    b.state.prim.tme = true;
    b.state.prim.fst = false;
    b.state.textureWidth = 16u;
    b.state.textureHeight = 16u;

    GSContext &gs = b.state.context;
    gs.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u);
    gs.tex0.tbp0 = kTexCt32Tbp0;
    gs.tex0.tbw = 1u;
    gs.tex0.psm = GS_PSM_CT32;
    gs.tex0.tw = 4u;
    gs.tex0.th = 4u;
    gs.tex0.tcc = 1u; // RGBA：纹理 alpha 参与混合
    gs.tex0.tfx = 1u; // DECAL：直接使用纹理 RGBA
    gs.clamp = 0ull;

    b.vertices[0] = GSVertex{80.0f, 80.0f, 0.0, 128, 128, 128, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    b.vertices[1] = GSVertex{176.0f, 80.0f, 0.0, 128, 128, 128, 128, 1.0f, 1.0f, 0.0f, 256, 0, 0};
    b.vertices[2] = GSVertex{128.0f, 176.0f, 0.0, 128, 128, 128, 128, 1.0f, 0.5f, 1.0f, 128, 256, 0};
    spec.batches.push_back(b);
    return spec;
}

// Case E：非零 xyoffset（12.4 定点，16 = 1.0 像素；当前 DX11 准入回退 CPU，标注 FALLBACK）。
CaseSpec BuildCaseE_XyOffset()
{
    CaseSpec spec{};
    spec.name = "E_XYOffset";
    spec.note = "xyoffset=(16,16) [12.4=1.0px], expected FALLBACK until unlocked";
    spec.framePsm = GS_PSM_CT32;

    GSPrimitiveBatch b = MakeBaseTriangle(GS_PSM_CT32);
    b.state.context.xyoffset.ofx = 16u;
    b.state.context.xyoffset.ofy = 16u;
    spec.batches.push_back(b);
    return spec;
}

// Case F1：Z32，zmask=true，ztst=Always（对比两层重叠三角的颜色帧；不验收 Z-buffer 像素）。
CaseSpec BuildCaseF1_ZAlwaysColor()
{
    CaseSpec spec{};
    spec.name = "F1_Z32_Always_ColorOnly";
    spec.note = "Z32 zmask=1 ztst=ALWAYS; color-frame parity only (Z-buf not asserted)";
    spec.framePsm = GS_PSM_CT32;

    GSPrimitiveBatch backTri = MakeBaseTriangle(GS_PSM_CT32);
    backTri.vertices[0] = GSVertex{80.0f, 80.0f, 1000.0, 40, 180, 220, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    backTri.vertices[1] = GSVertex{176.0f, 80.0f, 1000.0, 40, 180, 220, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    backTri.vertices[2] = GSVertex{128.0f, 176.0f, 1000.0, 40, 180, 220, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};

    GSPrimitiveBatch frontTri = MakeBaseTriangle(GS_PSM_CT32);
    frontTri.vertices[0] = GSVertex{104.0f, 96.0f, 2000.0, 230, 160, 40, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    frontTri.vertices[1] = GSVertex{152.0f, 96.0f, 2000.0, 230, 160, 40, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    frontTri.vertices[2] = GSVertex{128.0f, 160.0f, 2000.0, 230, 160, 40, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};

    spec.batches.push_back(backTri);
    spec.batches.push_back(frontTri);
    return spec;
}

// Case F2：Z32 写/测（zmask=false，ztst=GEQUAL；反深度归一化未完成前必回退，标注 LOCKED）。
CaseSpec BuildCaseF2_ZTestGequalLocked()
{
    CaseSpec spec{};
    spec.name = "F2_Z32_Gequal_Locked";
    spec.note = "LOCKED_REVERSE_DEPTH: zmask=0 ztst=GEQUAL, expected FALLBACK";
    spec.framePsm = GS_PSM_CT32;

    GSPrimitiveBatch nearTri = MakeBaseTriangle(GS_PSM_CT32);
    nearTri.state.context.zbuf.zmask = false; // 允许写 Z
    nearTri.state.context.test = (1ull << 16u) | (2ull << 17u); // ZTE=1, ZTST=2(GEQUAL)
    nearTri.vertices[0] = GSVertex{90.0f, 90.0f, 4000.0, 240, 50, 50, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    nearTri.vertices[1] = GSVertex{166.0f, 90.0f, 4000.0, 240, 50, 50, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    nearTri.vertices[2] = GSVertex{128.0f, 166.0f, 4000.0, 240, 50, 50, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};

    GSPrimitiveBatch farTri = nearTri;
    farTri.vertices[0] = GSVertex{80.0f, 80.0f, 1000.0, 40, 220, 80, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    farTri.vertices[1] = GSVertex{176.0f, 80.0f, 1000.0, 40, 220, 80, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    farTri.vertices[2] = GSVertex{128.0f, 176.0f, 1000.0, 40, 220, 80, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};

    spec.batches.push_back(nearTri);
    spec.batches.push_back(farTri);
    return spec;
}

CompareResult RunCompareCase(const CaseSpec &spec, const GSDx11Config &dxCfg)
{
    CompareResult res{};
    res.name = spec.name;
    res.note = spec.note;

    // 1. 构造两份完全同构且物理隔离的 4MiB VRAM。
    std::vector<uint8_t> initVram(kVramBytes, 0u);
    SeedInitialVram(spec, initVram);
    std::vector<uint8_t> cpuVram = initVram;
    std::vector<uint8_t> dxVram = initVram;

    const GSPresentationRequest req = MakePresentRequest(spec.framePsm);

    // 2. 运行参考 CPU 后端。
    GSCpuBackend cpuBackend;
    cpuBackend.Initialize(cpuVram.data(), static_cast<uint32_t>(cpuVram.size()));
    if (spec.needTextureFlush)
    {
        cpuBackend.TextureFlush();
    }
    if (spec.needLoadClut)
    {
        cpuBackend.LoadClut(spec.clutTex0, spec.clutReg);
    }
    for (const GSPrimitiveBatch &b : spec.batches)
    {
        cpuBackend.Submit(b);
    }
    cpuBackend.Flush();
    cpuBackend.Sync(GSSyncReason::Finish);
    (void)cpuBackend.Present(req);

    // 3. 运行被测 DX11 后端。
    GSDx11Backend dxBackend(dxCfg);
    dxBackend.Initialize(dxVram.data(), static_cast<uint32_t>(dxVram.size()));
    if (!dxBackend.IsDxReady())
    {
        res.dxReady = false;
        res.deviceLost = dxBackend.IsDeviceLost();
        res.lastError = dxBackend.LastError() ? dxBackend.LastError() : "dx11 init failed";
        res.verdict = CaseVerdict::DeviceFail;
        return res;
    }

    if (spec.needTextureFlush)
    {
        dxBackend.TextureFlush();
    }
    if (spec.needLoadClut)
    {
        dxBackend.LoadClut(spec.clutTex0, spec.clutReg);
    }
    for (const GSPrimitiveBatch &b : spec.batches)
    {
        dxBackend.Submit(b);
    }
    dxBackend.Flush();
    dxBackend.Sync(GSSyncReason::Finish);
    (void)dxBackend.Present(req);

    res.dxReady = dxBackend.IsDxReady();
    res.deviceLost = dxBackend.IsDeviceLost();
    if (dxBackend.LastError() != nullptr && dxBackend.LastError()[0] != '\0')
    {
        res.lastError = dxBackend.LastError();
    }
    res.dxAccepted = dxBackend.AcceptedCount();
    res.dxFallback = dxBackend.FallbackCount();
    res.dxClutSkip = dxBackend.ClutSkipCount();
    for (uint32_t r = 0u; r < 32u; ++r)
    {
        res.rejectCounts[r] = dxBackend.RejectCount(r);
    }

    if (!res.dxReady || res.deviceLost)
    {
        res.verdict = CaseVerdict::DeviceFail;
        return res;
    }

    // 4. 拉取 DX11 VRAM 快照，并与 ReadVram 双重校验（防止仅一方同步）。
    std::vector<uint8_t> dxSnap;
    dxBackend.SnapshotVram(dxSnap);
    const bool hasValidSnap = (dxSnap.size() >= kVramBytes);

    for (uint32_t y = 0u; y < kHeight; ++y)
    {
        for (uint32_t x = 0u; x < kWidth; ++x)
        {
            ++res.totalPixels;
            const uint32_t cpuPx = ReadFramePixelFromVram(cpuVram.data(), spec.framePsm, x, y);
            const uint32_t dxReadPx = dxBackend.ReadVram(spec.framePsm, kFbpBlocks, kFbw, x, y);
            if (hasValidSnap)
            {
                const uint32_t dxSnapPx = ReadFramePixelFromVram(dxSnap.data(), spec.framePsm, x, y);
                if (dxSnapPx != dxReadPx)
                {
                    ++res.snapMismatchPixels;
                }
            }

            if (cpuPx != dxReadPx)
            {
                ++res.exactDiffPixels;
                const uint32_t delta = ChannelMaxDelta(spec.framePsm, cpuPx, dxReadPx);
                if (delta > res.maxChannelDelta)
                {
                    res.maxChannelDelta = delta;
                }
                if (delta > dxCfg.compareTolerance)
                {
                    ++res.tolDiffPixels;
                }
                if (res.exactDiffPixels == 1u)
                {
                    res.firstX = x;
                    res.firstY = y;
                    res.firstCpuPx = cpuPx;
                    res.firstDxPx = dxReadPx;
                }
            }
        }
    }

    // 5. 裁决分级：严格区分 GPU 准入与 CPU 回退，不混淆一致率。
    const bool pixelOk = (res.tolDiffPixels == 0u) && (res.snapMismatchPixels == 0u);
    if (res.dxAccepted == 0u && res.dxFallback > 0u)
    {
        res.verdict = pixelOk ? CaseVerdict::FallbackParity : CaseVerdict::FallbackDiff;
    }
    else if (res.dxAccepted > 0u && res.dxFallback > 0u)
    {
        res.verdict = pixelOk ? CaseVerdict::PartialGpuPass : CaseVerdict::PartialGpuDiff;
    }
    else if (res.dxAccepted > 0u)
    {
        res.verdict = pixelOk ? CaseVerdict::GpuPass : CaseVerdict::GpuDiff;
    }
    else
    {
        // 无任何图元统计（异常空跑），按失败处理。
        res.verdict = CaseVerdict::GpuDiff;
    }
    return res;
}

void PrintCaseResult(const CompareResult &r)
{
    std::printf("[dx11_compare] %-24s verdict=%-16s accepted=%llu fallback=%llu clutSkip=%llu "
                "diff=%llu/%llu tolDiff=%llu maxDelta=%u snapMismatch=%llu",
                r.name, VerdictName(r.verdict),
                static_cast<unsigned long long>(r.dxAccepted),
                static_cast<unsigned long long>(r.dxFallback),
                static_cast<unsigned long long>(r.dxClutSkip),
                static_cast<unsigned long long>(r.exactDiffPixels),
                static_cast<unsigned long long>(r.totalPixels),
                static_cast<unsigned long long>(r.tolDiffPixels),
                r.maxChannelDelta,
                static_cast<unsigned long long>(r.snapMismatchPixels));

    if (r.exactDiffPixels > 0u)
    {
        std::printf(" firstDiff=(%u,%u) cpu=0x%08X dx=0x%08X",
                    r.firstX, r.firstY, r.firstCpuPx, r.firstDxPx);
    }

    bool printedRejectHeader = false;
    for (uint32_t i = 0u; i < 32u; ++i)
    {
        if (r.rejectCounts[i] > 0u)
        {
            if (!printedRejectHeader)
            {
                std::printf(" rejects={");
                printedRejectHeader = true;
            }
            else
            {
                std::printf(",");
            }
            std::printf("%u:%llu", i, static_cast<unsigned long long>(r.rejectCounts[i]));
        }
    }
    if (printedRejectHeader)
    {
        std::printf("}");
    }

    if (!r.lastError.empty())
    {
        std::printf(" err=\"%s\"", r.lastError.c_str());
    }
    std::printf(" | %s\n", r.note);
    std::fflush(stdout);
}

void PrintUsage()
{
    std::printf("Usage: dx11_compare_selfcheck [--warp] [--frames N] [--case PREFIX]\n");
}
} // namespace

int main(int argc, char **argv)
{
    bool forceWarp = false;
    uint32_t batchRepeatFrames = 1u;
    std::string caseFilter;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--warp")
        {
            forceWarp = true;
        }
        else if (arg == "--frames" && (i + 1) < argc)
        {
            const long v = std::strtol(argv[++i], nullptr, 10);
            if (v < 1 || v > 1000)
            {
                std::fprintf(stderr, "[dx11_compare] invalid --frames value\n");
                return kExitBadArgs;
            }
            batchRepeatFrames = static_cast<uint32_t>(v);
        }
        else if (arg == "--case" && (i + 1) < argc)
        {
            caseFilter = argv[++i];
        }
        else if (arg == "--help" || arg == "-h")
        {
            PrintUsage();
            return kExitOk;
        }
        else
        {
            std::fprintf(stderr, "[dx11_compare] unknown arg: %s\n", arg.c_str());
            PrintUsage();
            return kExitBadArgs;
        }
    }

    // 继承全部 env 开关，仅锁定自检必需的对比/同步口径。
    GSDx11Config cfg = LoadGSDx11ConfigFromEnv();
    cfg.backend = GSDx11BackendChoice::Dx11;
    cfg.enableCompare = true;
    cfg.asyncPull = false; // 自检强制同步回读，避免双 staging 时序干扰
    cfg.failTest = GSDx11FailTestMode::None;
    if (forceWarp)
    {
        cfg.useWarpAdapter = true;
    }

    std::printf("[dx11_compare] config: warp=%d tol=%u batchDrain=%d precisePages=%d "
                "sameStateBatch=%d texSample=%d clutSample=%d clutCsm2=%d hwBlend=%d "
                "regionPull=%d frames=%u\n",
                cfg.useWarpAdapter ? 1 : 0, cfg.compareTolerance,
                cfg.batchFlushDrain ? 1 : 0, cfg.preciseDirtyPages ? 1 : 0,
                cfg.sameStateBatching ? 1 : 0, cfg.enableTextureSampling ? 1 : 0,
                cfg.enableClutSample ? 1 : 0, cfg.enableCsm2Clut ? 1 : 0,
                cfg.hwBlendOpen ? 1 : 0, cfg.regionPresentPull ? 1 : 0,
                batchRepeatFrames);

    std::vector<CaseSpec> cases;
    cases.push_back(BuildCaseA_Solid());
    cases.push_back(BuildCaseA2_SameStateMultiBbox(batchRepeatFrames));
    cases.push_back(BuildCaseA3_SolidCt16());
    cases.push_back(BuildCaseB_TexCt32());
    cases.push_back(BuildCaseC_TexT8Clut());
    cases.push_back(BuildCaseD1_AbeVertexAlpha());
    cases.push_back(BuildCaseD2_AbeTexAlpha());
    cases.push_back(BuildCaseE_XyOffset());
    cases.push_back(BuildCaseF1_ZAlwaysColor());
    cases.push_back(BuildCaseF2_ZTestGequalLocked());

    uint64_t gpuCaseCount = 0u;
    uint64_t gpuPassCases = 0u;
    uint64_t gpuTotalPixels = 0u;
    uint64_t gpuDiffPixels = 0u;
    uint64_t totalGpuAcceptedPrims = 0u;
    uint64_t fallbackCaseCount = 0u;
    uint64_t fallbackDiffCases = 0u;
    uint64_t deviceFailCases = 0u;

    for (const CaseSpec &spec : cases)
    {
        if (!caseFilter.empty() && std::strncmp(spec.name, caseFilter.c_str(), caseFilter.size()) != 0)
        {
            continue;
        }

        const CompareResult r = RunCompareCase(spec, cfg);
        PrintCaseResult(r);

        totalGpuAcceptedPrims += r.dxAccepted;
        switch (r.verdict)
        {
        case CaseVerdict::DeviceFail:
            ++deviceFailCases;
            break;
        case CaseVerdict::GpuPass:
            ++gpuCaseCount;
            ++gpuPassCases;
            gpuTotalPixels += r.totalPixels;
            gpuDiffPixels += r.tolDiffPixels;
            break;
        case CaseVerdict::GpuDiff:
        case CaseVerdict::PartialGpuPass:
        case CaseVerdict::PartialGpuDiff:
            ++gpuCaseCount;
            if (r.verdict == CaseVerdict::PartialGpuPass)
            {
                ++gpuPassCases;
            }
            gpuTotalPixels += r.totalPixels;
            gpuDiffPixels += r.tolDiffPixels;
            break;
        case CaseVerdict::FallbackParity:
            ++fallbackCaseCount;
            break;
        case CaseVerdict::FallbackDiff:
            ++fallbackCaseCount;
            ++fallbackDiffCases;
            break;
        }
    }

    const double gpuMatchPct = (gpuTotalPixels > 0u)
                                   ? (100.0 * static_cast<double>(gpuTotalPixels - gpuDiffPixels) /
                                      static_cast<double>(gpuTotalPixels))
                                   : 0.0;

    std::printf("[dx11_compare] SUMMARY: gpuCases=%llu/%llu gpuPrims=%llu "
                "gpuPixelMatch=%.6f%% (diff=%llu/%llu) fallbackCases=%llu (fallbackDiff=%llu) "
                "deviceFail=%llu\n",
                static_cast<unsigned long long>(gpuPassCases),
                static_cast<unsigned long long>(gpuCaseCount),
                static_cast<unsigned long long>(totalGpuAcceptedPrims),
                gpuMatchPct,
                static_cast<unsigned long long>(gpuDiffPixels),
                static_cast<unsigned long long>(gpuTotalPixels),
                static_cast<unsigned long long>(fallbackCaseCount),
                static_cast<unsigned long long>(fallbackDiffCases),
                static_cast<unsigned long long>(deviceFailCases));
    std::fflush(stdout);

    if (deviceFailCases > 0u)
    {
        return kExitDeviceFail;
    }
    if (totalGpuAcceptedPrims == 0u)
    {
        return kExitNoGpuWork;
    }
    if (gpuPassCases != gpuCaseCount || gpuDiffPixels > 0u)
    {
        return kExitGpuDiff;
    }
    if (fallbackDiffCases > 0u)
    {
        return kExitFallbackDiff;
    }
    return kExitOk;
}
```

---

## 默认开关从 0 翻 1 的量化判定门槛（分开关独立验收，不捆绑）

| 开关（env / `GSDx11Config`） | 必过用例与 GPU 准入率 | 逐像素一致率门槛 | 连续帧 / 多 bbox 与稳定性要求 | 硬件真机门槛 |
| :--- | :--- | :--- | :--- | :--- |
| **`PS2X_DX11_SAME_STATE_BATCH`** (`sameStateBatching`) | `A_Solid_CT32`、`A2_SameStateBatch_CT32`、`B_TexCT32`、`F1_Z32_Always_ColorOnly` 全部 `GPU_PASS`，准入率 **100%**（`fallback == 0`） | `compareTolerance=0` 下 **100.000%（`diff == 0`）**，`snapMismatch == 0` | `--frames 30` 以上连续多 bbox + 同态连续批无回退、无跨 CLUT 误合批；`preciseDirtyPages=1` 与 `0` 两次结果完全一致 | WARP + **Intel HD Graphics 4400（驱动 `20.19.15.4531`）** 双端退出码 `0`，无 TDR / DeviceLost |
| **`PS2X_DX11_HW_BLEND`** (`hwBlendOpen`) | `D1_ABE_VertexAlpha`、`D2_ABE_TexAlpha` 均 `GPU_PASS`，准入率 **100%**；不支持的混合因子/`PABE`/`FBA` 保持 `FALLBACK` 且 `fallbackDiff == 0` | 2 的幂次 alpha（如 `0x00`/`0x80`）要求 **100.000%（`diff == 0`）**；非 2 的幂次 alpha（如 `0x40`/`0x60`）在核实仅源于 D3D11 UNORM8 舍入 vs PS2 `>> 7` 定点移位时，允许 `maxChannelDelta <= 1` 且差异像素占比 **< 0.1%**，超过 1 LSB 的像素必须为 **0** | 分别在 `PS2X_DX11_SAME_STATE_BATCH=0` 与 `=1` 下通过；`abe=0/1` 交替多帧无脏页遗漏、无目的 alpha 通道污染 | WARP + **Intel HD Graphics 4400（驱动 `20.19.15.4531`）** 双端实测通过，确认混合舍入与 WARP 一致且无回读异常 |

---

## 构建与运行口径

### 独立编译脚本（对照 `compile_dx11.bat`）
不链接 raylib 或 EE runtime，仅编译 GS CPU 参考后端、DX11 后端与 GSMem，宏定义 `PS2X_ENABLE_DX11=1`：

```bat
@echo off
setlocal
set ROOT=%~dp0..
set INC=/I"%ROOT%\ps2xRuntime\include" /I"%ROOT%\ps2xRuntime\src"

cl /nologo /std:c++20 /EHsc /O2 /W4 /DPS2X_ENABLE_DX11=1 %INC% ^
  "%ROOT%\smoke\dx11_compare_selfcheck.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\ps2_gs_memory.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\gs_cpu_backend.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\dx11\gs_dx11_config.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\dx11\gs_dx11_eval.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\dx11\gs_dx11_pages.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\dx11\gs_dx11_device.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\dx11\gs_dx11_vram.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\dx11\gs_dx11_shaders.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\dx11\gs_dx11_ring.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\dx11\gs_dx11_clut.cpp" ^
  "%ROOT%\ps2xRuntime\src\lib\gs\dx11\gs_dx11_backend.cpp" ^
  /Fe:"%ROOT%\build\dx11_compare_selfcheck.exe" ^
  d3d11.lib dxgi.lib d3dcompiler.lib
```
（注：若 `ps2xRuntime/src/lib/gs/dx11/` 下存在额外拆分 `.cpp`，按 `compile_dx11.bat` 中的 DX11 源文件列表原样补齐；CMake 侧在 `PS2X_ENABLE_DX11=ON` 分支下用 `add_executable(dx11_compare_selfcheck ...)` 复用同一组 GS 源与 `d3d11 dxgi d3dcompiler`。）

### 环境变量开关清单（与 `gs_dx11_config.h` 一致）
- **Harness 锁定项**：`PS2X_GS_BACKEND=dx11`、`PS2X_GS_COMPARE=1`、`PS2X_DX11_ASYNC_PULL=0`、`PS2X_GS_FAIL_TEST=""`（代码内强制覆盖，防止误关比对或误开异步回读）。
- **门控与对比项**：
  - `PS2X_GS_DX11_WARP=0|1`（或命令行 `--warp`）：无硬件/CI 环境切 WARP，真机验收必须为 `0`。
  - `PS2X_GS_COMPARE_TOLERANCE=0..255`：默认 `0`（严格逐位一致）。
  - `PS2X_DX11_SAME_STATE_BATCH=0|1`：默认 `0`，验收同态合批时置 `1` 并配 `--frames 30`。
  - `PS2X_DX11_HW_BLEND=0|1`：默认 `0`，验收 GPU 混合时置 `1`。
  - `PS2X_DX11_TEXTURE_SAMPLE=0|1`：默认 `1`（置 `0` 可回归测试纹理回退）。
  - `PS2X_DX11_CLUT_SAMPLE=0|1`：默认 `0`（Q2 验收 `C_TexT8_CLUT` 时置 `1`）。
  - `PS2X_DX11_CLUT_CSM2=0|1`：默认 `0`（CSM2 保守回退）。
  - `PS2X_DX11_BATCH_DRAIN=0|1`、`PS2X_DX11_PRECISE_PAGES=0|1`、`PS2X_DX11_REGION_PULL=0|1`：默认 `1`，用于回归对比旧路径。
  - `PS2X_DX11_STATS=0|1`：默认 `0`，置 `1` 打印后端周期统计。

### 退出码口径
- `0`：全部 GPU 准入用例 `diff == 0`（或容差内），`snapMismatch == 0`，所有 `FALLBACK` 用例与 CPU 一致，且至少 1 个图元真实走 GPU。
- `1`：命令行参数非法。
- `2`：DX11 硬件/WARP 初始化失败或运行中 `IsDeviceLost()`。
- `3`：整轮 `totalGpuAcceptedPrims == 0`（全回退空跑，禁止判 PASS）。
- `4`：GPU 准入用例出现像素差异或 `ReadVram` 与 `SnapshotVram` 不一致。
- `5`：仅回退 CPU 的用例出现像素差异（定位到回退同步/VRAM 镜像 bug）。

---

## 未验证风险

- **回退 CPU 一致性不代表 GPU 验收**：`E_XYOffset`、`F2_Z32_Gequal_Locked` 及默认关闭时的 `C_TexT8_CLUT`/`D1`/`D2` 输出 `FALLBACK` 仅证明“拒收后回退 CPU 不破坏帧内容”，绝不计入 `gpuPixelMatch`。
- **CLUT 与索引纹理覆盖缺口**：`PS2X_DX11_CLUT_SAMPLE=0` 时 Case C 只能记 `FALLBACK`；即便翻 `1`，本矩阵仅覆盖 `T8 + CSM1 + CT32`，尚未覆盖 `T4`/`T8H`/`T4HL`/`T4HH`、CSM2（`PS2X_DX11_CLUT_CSM2=0`）以及连续 `LoadClut` 替换但未发 `TEXFLUSH` 的边界。
- **反深度 / 未归一化口径限制**：当前 DX11 eval 仅放行 `zmask=true && ztst==1(ALWAYS)`；`F1_Z32_Always_ColorOnly` **仅比较颜色帧**，不构成 Z-buffer 逐像素验收；`F2_Z32_Gequal_Locked` 已显式标注 `LOCKED_REVERSE_DEPTH`，在反深度归一化未落地前严禁将 `GEQUAL/GREATER` 套用于 GPU 路径。
- **WARP 与 HD4400 真机行为差异**：WARP 仅验证参考光栅器逻辑，无法替代 Intel HD Graphics 4400（驱动 `20.19.15.4531`）在边缘光栅化 tie-breaking、纹理滤波精度及 UMA 同步回读上的真机表现。
WebChannel 会话已建立并关闭 (SID=DdCGoR...Juwg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_161f7b1c197bfe80 requestId=r_d80b5e446e08debc responseId=rc_27ba6290cbba1d2d
生成遥测: 出 12.1K tok · 解码 132.9 t/s (峰值 193) · 端到端 69.8 t/s · 首字 75.4s · 总 173.4s

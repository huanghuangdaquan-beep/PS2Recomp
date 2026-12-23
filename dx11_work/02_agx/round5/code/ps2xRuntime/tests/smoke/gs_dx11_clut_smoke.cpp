// 独立自检：同一 4MiB VRAM 初态 + 同一组 batch（CT32 纯色、CT16、T8+CLUT、T4+CLUT），
// 分别喂给 GSCpuBackend 与 GSDx11Backend，逐像素比对并打印差异统计。
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/gs_types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{
constexpr uint32_t kVramSize = 4u * 1024u * 1024u;
constexpr uint32_t kFbFbp = 0u;
constexpr uint32_t kFbFbw = 1u; // 64px 宽
constexpr uint32_t kTestW = 64u;
constexpr uint32_t kTestH = 64u;

struct DiffStats
{
    uint32_t totalPx = 0;
    uint32_t diffPx = 0;
    uint32_t maxChannelDiff = 0;
    uint32_t firstX = 0;
    uint32_t firstY = 0;
    uint32_t firstCpu = 0;
    uint32_t firstDx11 = 0;
};

GSPrimitiveBatch MakeBaseTri(uint8_t fbPsm, float x0, float y0, float x1, float y1, float x2, float y2)
{
    GSPrimitiveBatch b{};
    b.vertexCount = 3u;
    b.state.prim.type = GS_PRIM_TRIANGLE;
    b.state.prim.iip = false;
    b.state.prim.tme = false;
    b.state.prim.abe = false;
    b.state.prim.fst = true;

    auto &gs = b.state.context;
    gs.frame.fbp = kFbFbp;
    gs.frame.fbw = kFbFbw;
    gs.frame.psm = fbPsm;
    gs.frame.fbmsk = 0u;
    gs.zbuf.zbp = 32u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;    // 仓库口径：ZMSK=1 且 ZTST==1(Always) 才放行
    gs.test = (1ull << 17u); // ZTST=1 (Always), ATE=0, DATE=0
    gs.scissor = {0u, static_cast<uint16_t>(kTestW - 1u), 0u, static_cast<uint16_t>(kTestH - 1u)};
    gs.xyoffset = {0u, 0u};
    b.state.colclamp = 1ull;

    b.vertices[0] = {x0, y0, 0.0, 0x80, 0x80, 0x80, 0x80, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    b.vertices[1] = {x1, y1, 0.0, 0x80, 0x80, 0x80, 0x80, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    b.vertices[2] = {x2, y2, 0.0, 0x80, 0x80, 0x80, 0x80, 1.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    return b;
}

DiffStats CompareFb(GSRasterBackend &cpu, GSRasterBackend &dx11, uint8_t fbPsm)
{
    cpu.Flush();
    cpu.Sync(GSSyncReason::Finish);
    dx11.Flush();
    dx11.Sync(GSSyncReason::Finish);

    DiffStats s{};
    for (uint32_t y = 0u; y < kTestH; ++y)
    {
        for (uint32_t x = 0u; x < kTestW; ++x)
        {
            ++s.totalPx;
            const uint32_t c = cpu.ReadVram(fbPsm, kFbFbp, kFbFbw, x, y);
            const uint32_t d = dx11.ReadVram(fbPsm, kFbFbp, kFbFbw, x, y);
            if (c != d)
            {
                if (s.diffPx == 0u)
                {
                    s.firstX = x;
                    s.firstY = y;
                    s.firstCpu = c;
                    s.firstDx11 = d;
                }
                ++s.diffPx;
                for (uint32_t ch = 0u; ch < 4u; ++ch)
                {
                    const int vc = static_cast<int>((c >> (ch * 8u)) & 0xFFu);
                    const int vd = static_cast<int>((d >> (ch * 8u)) & 0xFFu);
                    s.maxChannelDiff = std::max<uint32_t>(s.maxChannelDiff, static_cast<uint32_t>(std::abs(vc - vd)));
                }
            }
        }
    }
    return s;
}

bool RunCase(const char *name, uint8_t fbPsm,
             GSRasterBackend &cpu, GSRasterBackend &dx11,
             const GSPrimitiveBatch &batch,
             const GSTex0Reg *clutTex0 = nullptr,
             const GSTexClutReg *clutReg = nullptr)
{
    GSContext clearCtx{};
    clearCtx.frame = {kFbFbp, kFbFbw, fbPsm, 0u};
    clearCtx.scissor = {0u, static_cast<uint16_t>(kTestW - 1u), 0u, static_cast<uint16_t>(kTestH - 1u)};
    cpu.ClearFramebuffer(clearCtx, 0x00102030u);
    dx11.ClearFramebuffer(clearCtx, 0x00102030u);

    if (clutTex0 != nullptr && clutReg != nullptr)
    {
        cpu.LoadClut(*clutTex0, *clutReg);
        dx11.LoadClut(*clutTex0, *clutReg);
    }
    cpu.Submit(batch);
    dx11.Submit(batch);

    const DiffStats st = CompareFb(cpu, dx11, fbPsm);
    std::printf("[smoke:%s] total=%u diff=%u maxChDiff=%u", name, st.totalPx, st.diffPx, st.maxChannelDiff);
    if (st.diffPx != 0u)
    {
        std::printf(" first=(%u,%u) cpu=0x%08X dx11=0x%08X", st.firstX, st.firstY, st.firstCpu, st.firstDx11);
    }
    std::printf("\n");
    return st.diffPx == 0u;
}
} // namespace

int main()
{
    std::vector<uint8_t> vramCpu(kVramSize, 0u);
    std::vector<uint8_t> vramDx11(kVramSize, 0u);

    GSCpuBackend cpu;
    GSDx11Config cfg{};
    cfg.backend = GSDx11BackendChoice::Dx11;
    cfg.enableTextureSampling = true;
    cfg.enableClutSample = true;
    cfg.enableCsm2Clut = false;
    cfg.sameStateBatching = true;
    GSDx11Backend dx11(cfg);

    cpu.Initialize(vramCpu.data(), kVramSize);
    dx11.Initialize(vramDx11.data(), kVramSize);

    // 预填充 T8 纹理（tbp0=256 块，16x16）与 CT32 CLUT（cbp=512 块，256 项 CSM1）
    const uint32_t t8Base = 256u;
    const uint32_t t8ClutBase = 512u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t idx = (y * 16u + x) & 0xFFu;
            cpu.WriteVram(GS_PSM_T8, t8Base, 1u, x, y, idx);
            dx11.WriteVram(GS_PSM_T8, t8Base, 1u, x, y, idx);

            const uint32_t swiz = (idx & 0xE7u) | ((idx & 0x08u) << 1u) | ((idx & 0x10u) >> 1u);
            const uint32_t rgba = 0x80000000u | (idx << 16u) | (((255u - idx) & 0xFFu) << 8u) | ((idx * 3u) & 0xFFu);
            cpu.WriteVram(GS_PSM_CT32, t8ClutBase, 1u, swiz & 0xFu, swiz >> 4u, rgba);
            dx11.WriteVram(GS_PSM_CT32, t8ClutBase, 1u, swiz & 0xFu, swiz >> 4u, rgba);
        }
    }

    // 预填充 T4 纹理（tbp0=640 块，16x16）与 CT16 CLUT（cbp=768 块，csa=17 验证 >256 项槽位）
    const uint32_t t4Base = 640u;
    const uint32_t t4ClutBase = 768u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t idx = (x + y) & 0xFu;
            cpu.WriteVram(GS_PSM_T4, t4Base, 1u, x, y, idx);
            dx11.WriteVram(GS_PSM_T4, t4Base, 1u, x, y, idx);
        }
    }
    for (uint32_t i = 0u; i < 16u; ++i)
    {
        // i==0 置全黑且 A=0，配合 aem=1 验证透明展开；其余置可辨识 RGB5551
        const uint32_t c16 = (i == 0u) ? 0x0000u
                                       : (0x8000u | ((i * 2u) & 0x1Fu) | (((31u - i) & 0x1Fu) << 5u) | ((i & 0x1Fu) << 10u));
        cpu.WriteVram(GS_PSM_CT16, t4ClutBase, 1u, i & 7u, i >> 3u, c16);
        dx11.WriteVram(GS_PSM_CT16, t4ClutBase, 1u, i & 7u, i >> 3u, c16);
    }

    bool allPass = true;

    // 用例 1：CT32 纯色基准
    {
        GSPrimitiveBatch b = MakeBaseTri(GS_PSM_CT32, 4.0f, 4.0f, 60.0f, 4.0f, 4.0f, 60.0f);
        b.vertices[2].r = 0x44; b.vertices[2].g = 0x88; b.vertices[2].b = 0xCC; b.vertices[2].a = 0x80;
        allPass &= RunCase("CT32_SOLID", GS_PSM_CT32, cpu, dx11, b);
    }

    // 用例 2：CT16 目标
    {
        GSPrimitiveBatch b = MakeBaseTri(GS_PSM_CT16, 4.0f, 4.0f, 60.0f, 4.0f, 4.0f, 60.0f);
        b.vertices[2].r = 0xF8; b.vertices[2].g = 0x40; b.vertices[2].b = 0x20; b.vertices[2].a = 0x80;
        allPass &= RunCase("CT16_SOLID", GS_PSM_CT16, cpu, dx11, b);
    }

    // 用例 3：T8 + CT32 CLUT（CSM1）
    {
        GSPrimitiveBatch b = MakeBaseTri(GS_PSM_CT32, 4.0f, 4.0f, 52.0f, 4.0f, 4.0f, 52.0f);
        b.state.prim.tme = true;
        b.state.textureWidth = 16u;
        b.state.textureHeight = 16u;
        b.vertices[0].u = 0u;   b.vertices[0].v = 0u;
        b.vertices[1].u = 256u; b.vertices[1].v = 0u;
        b.vertices[2].u = 0u;   b.vertices[2].v = 256u;
        GSTex0Reg &t0 = b.state.context.tex0;
        t0.tbp0 = t8Base; t0.tbw = 1u; t0.psm = GS_PSM_T8; t0.tw = 4u; t0.th = 4u;
        t0.tcc = 1u; t0.tfx = 1u;
        t0.cbp = t8ClutBase; t0.cpsm = GS_PSM_CT32; t0.csm = 0u; t0.csa = 0u; t0.cld = 1u;
        GSTexClutReg tc{1u, 0u, 0u};
        b.state.texclut = tc;
        allPass &= RunCase("T8_CLUT_CT32", GS_PSM_CT32, cpu, dx11, b, &t0, &tc);
    }

    // 用例 4：T4 + CT16 CLUT（CSM1 + csa=17 + TEXA aem=1）
    {
        GSPrimitiveBatch b = MakeBaseTri(GS_PSM_CT32, 4.0f, 4.0f, 52.0f, 4.0f, 4.0f, 52.0f);
        b.state.prim.tme = true;
        b.state.textureWidth = 16u;
        b.state.textureHeight = 16u;
        b.state.texa = {0x40u, true, 0x80u};
        b.vertices[0].u = 0u;   b.vertices[0].v = 0u;
        b.vertices[1].u = 256u; b.vertices[1].v = 0u;
        b.vertices[2].u = 0u;   b.vertices[2].v = 256u;
        GSTex0Reg &t0 = b.state.context.tex0;
        t0.tbp0 = t4Base; t0.tbw = 1u; t0.psm = GS_PSM_T4; t0.tw = 4u; t0.th = 4u;
        t0.tcc = 1u; t0.tfx = 1u;
        t0.cbp = t4ClutBase; t0.cpsm = GS_PSM_CT16; t0.csm = 0u; t0.csa = 17u; t0.cld = 1u;
        GSTexClutReg tc{1u, 0u, 0u};
        b.state.texclut = tc;
        allPass &= RunCase("T4_CLUT_CT16_CSA17", GS_PSM_CT32, cpu, dx11, b, &t0, &tc);
    }

    return allPass ? EXIT_SUCCESS : EXIT_FAILURE;
}
```

---

### 6. 验证方式、前置条件与未验证风险

- **验证步骤与通过门槛**
  1. 在 `ps2xRuntime/CMakeLists.txt` 的 `PS2X_ENABLE_DX11` 源文件列表中加入 `src/lib/gs/dx11/gs_dx11_clut_state.cpp`，编译 `PS2X_ENABLE_DX11=ON` 与 `OFF` 两个配置确认零告警。
  2. 不设 `PS2X_DX11_CLUT_SAMPLE` 跑一次基线回归，确认 `enableClutSample=0` 时所有索引纹理仍回退 CPU，行为与原仓库一致。
  3. 设 `PS2X_GS_BACKEND=dx11 PS2X_DX11_CLUT_SAMPLE=1 PS2X_DX11_STATS=1` 运行 `gs_dx11_clut_smoke`。
  4. **前置条件**：纹理采样开关已开（`enableTextureSampling=true`）、`vram_->PushGpu()/PullGpu()` 同步正常，且 **`gs_uav_common.hlsl` 中 `AddrLinearBytes` 须已完成与 `GSMem` 对齐的 swizzle 写回**（若仍为线性占位，用例 1 `CT32_SOLID` 会最先报差异，可直接把 VRAM 写回问题与 CLUT 采样问题隔离）。
  5. **通过门槛**：4 个用例均满足 `diffPx == 0 && maxChannelDiff == 0`，且统计日志中 `T8/T4` 进入 `accepted` 而非 `reject[TEXTURE_ENABLED]`。

- **未验证风险**
  1. **16-bit CLUT（`CT16/CT16S`）与 `TEXA`**：HLSL 实时按 `ta0/ta1/aem` 展开，需在实机核对 `GSCpuBackend` 对 `CT16S` 的 1-bit Alpha 展开与 `aem=1` 判定条件是否完全一致。
  2. **CSM2（`tex0.csm == 1`）**：默认由 `PS2X_DX11_CLUT_CSM2=0` 拦截回退 CPU；开启后需实测当 `cou*16 + i >= cbw*64` 跨行时，仓库 `GSMem` 与 `GSCpuBackend` 的换行/截断口径是否一致。
  3. **T4 半字节对齐**：`ReadIndexedTexel` 中假设 `GSMem::TargetPixelOffset(GS_PSM_T4)` 返回字节偏移、由 `x & 1` 区分低/高 4 位；落地时需对照 `ps2_gs_memory.cpp` 确认返回单位，若头文件已提供 `GSMem::ReadT4`，直接替换为 `GSMem::ReadT4`。
  4. **FMV / 过场高频调色板切换**：若单帧内 `LoadClut` 超过 `clutSlots`（默认 64）次，环形槽回绕依赖 D3D11 驱动对 `UpdateSubresource` 做隐式栅栏/重命名；在 Haswell HD 4400 驱动 `20.19.15.4531` 上若偶发闪烁，可通过 `PS2X_GS_DX11_CLUT_SLOTS=256` 扩槽或在槽环回绕点插一次 `FlushPending()` 规避。
WebChannel 会话已建立并关闭 (SID=9lA2gT...JBuA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_399d0cc15672fa19 requestId=r_39023101cf3d2d05 responseId=rc_c1ea6713e11d16a2
生成遥测: 出 20.0K tok · 解码 157.0 t/s (峰值 264) · 端到端 136.0 t/s · 首字 12.4s · 总 147.2s
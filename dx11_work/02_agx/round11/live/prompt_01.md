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


# Round11 Q1 · GL B1_B2 + B3：Host 读回/CLUT/CSA 与帧几何修复（增量）

## 任务事实（最新实测，勿改断言强度）

当前 `dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp`：
- **B1_B2**：`diff=65536`；ReadVram `0xFFE04020` vs 期望 `0xFF112233`（改写纹理/CLUT 后 host 回拷或 swizzle 未生效）。
- **B3**：`diff=65536`；中心红像素 `redPx=0x802828FF`（R/A 对，G/B 被错误折叠/混合）。
- 开关：`PS2X_GL_DUAL_SRC_BLEND` 等新路径默认 0；本轮目标是在默认关与显式开启两种口径下都给增量修复/归因，**不得放宽 compare 阈值或把期望值改成实测值**。

## 必须回答

1. 结合 HEAD `gs_gl_vram.cpp` 的 `ResolveRenderTargetToHost`（或同名 RT→host 解析/读回契约）、CLUT swizzle（CBP/CPSM/CSA/CSM）、CSA 偏移、host dirty 与 GPU 回读顺序，定位 B1_B2 根因（区分：未 flush/sync、ReadVram 选错槽/页、CLUT 未上传或 swizzle 错、颜色格式/通道偏移、帧尺寸不一致的 65536 哨兵）。给精确 file:line、调用时序和最小修复。
2. B3 定位：`COLCLAMP`/整数 clamp、色彩空间/alpha、blend 或 host 写覆盖顺序；说明 `0x802828FF` 中 R=255、G=B=40、A=255 的语义，是 CLAMP 折叠、错误 blend、还是 RT 未 resolve。
3. 只做**增量**：优先函数级完整替换块/精确 diff；若必须动头文件成员，给完整成员声明与初始化/重置落点；不重构无关模块，不删 round6–10 已落地逻辑。
4. 新开关/字段默认 0 时，必须与现有 CPU/旧 GL 路径逐项等价；失败回退 CPU，不触发设备丢失。若某修复属于严格修正（不依赖开关），说明为何可默认开及风险。
5. 给可直接落盘的 `tests/gl_b1_b8_selfcheck.cpp` 增量（只改调用顺序/期望相关的**真实缺陷**，不能为了 PASS 改期望值）、编译/运行命令、预期输出字段与判定；无法在当前静态材料确认的数值标「待真机实测」，不得编造 PASS 日志。

## 前情（round10 已给过的结论，需按当前工作区源码复核；若 HEAD 已变化以源码为准）

round10 曾判定：B1_B2/B3/B6 主要为 Present 显示矩形/帧尺寸不一致（`ResolvePresentationRect`、`MakePresentReq` dispfb1 口径），B1_B2 另缺 `TextureFlush()`，B3 曾怀疑 `COLCLAMP=0` 的 WRAP 折叠；B7 为跨源 PBO 弃槽/Path B fence 清理。本轮新实测仍为 65536，说明上述修复可能未合入、未生效或另有根因；请明确区分「补丁未落地/编译目标未更新」与「代码仍错」，并给落地验证步骤。

## 子代理1 审计补充（最新）

- **CPU Present 强制 alpha=255**：`gs_cpu_backend.cpp:4669-4673`（片段见嵌入 `ref_cpu_present_alpha_4640_4700.txt`）在 Present 输出前做 alpha 归一化；GL 直读 PBO/读回路径若缺少等价归一化，会产生大量像素差。请核对 GL 输出帧的 alpha 契约：是应在 Present 合成/拷贝时统一强制 255，还是按 PS2 显示模式保留 alpha；不得只在自检里把 alpha 阈值放宽。
- **B1_B2 额外嫌疑**：除 CLUT/CSA/纹理 epoch 与读回同步外，检查非零 FBP（framebuffer base page）/显示矩形/行 stride 与纹理 UV 偏移；确认测试构造的 TEX0/FBP/FBW/PSM 与 CPU 基准一致，且改写后的纹理 epoch/CLUT 上传确实失效旧缓存。
- **B3 像素语义**：`0x802828FF` 的 R=255、A=255 是正确通道值，G/B=40 是待查颜色/混合结果，**不是 R 与 B 通道错位的直接证据**；修复归因应围绕 blend/CLAMP/format 转换/host 覆盖，而非交换 RGBA 字节序。

## 嵌入源码


----- FILE: dx11_work/02_agx/round11/ref_cpu_present_alpha_4640_4700.txt -----
// gs_cpu_backend.cpp lines 4640-4700 (round11 audit supplement)
            if (!pmode.slbg)
                for (uint32_t y = 0; y < height2; ++y)
                    std::memcpy(result.pixels.data() + y * kHostFrameWidth * 4u, crt2.data() + y * kHostFrameWidth * 4u, width2 * 4u);
            for (uint32_t y = 0; y < height1; ++y)
                for (uint32_t x = 0; x < width1; ++x)
                {
                    const uint8_t *src = crt1.data() + (y * kHostFrameWidth + x) * 4u;
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    const uint32_t factor = pmode.mmod ? pmode.alp : std::min<uint32_t>(255u, static_cast<uint32_t>(src[3]) * 2u);
                    dst[0] = blendPresentationChannel(src[0], dst[0], factor);
                    dst[1] = blendPresentationChannel(src[1], dst[1], factor);
                    dst[2] = blendPresentationChannel(src[2], dst[2], factor);
                    dst[3] = pmode.amod ? dst[3] : src[3];
                }
            normalizePresentationAlpha(result.pixels, result.width, result.height);
            result.displayFbp = displayFrame1.fbp;
            result.sourceFbp = selected1.fbp;
            const uint64_t elapsedNs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
            recordDirtyPresentStats(true, result.height, decodedRowsTotal, elapsedNs);
            return result;
        }
    }

    const GSFrameReg &displayFrame = valid1 ? displayFrame1 : displayFrame2;
    const GSDisplayReadOrigin &origin = valid1 ? origin1 : origin2;
    result.width = valid1 ? width1 : width2;
    result.height = valid1 ? height1 : height2;
    GSFrameReg selected = displayFrame;
    if (!copySource(displayFrame, origin, result.width, result.height, true, false, true, selected, result.pixels, result.usedPreferred))
        return {};
    // 单 CRT 路径 preserveAlpha=false 已在 CopyFrameToHostRgba 中把解码行 alpha 置 255，干净行沿用上帧 255。
    if (decodedFullFrame)
        normalizePresentationAlpha(result.pixels, result.width, result.height);
    result.displayFbp = displayFrame.fbp;
    result.sourceFbp = selected.fbp;
    const uint64_t elapsedNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    recordDirtyPresentStats(decodedFullFrame, result.height, decodedRowsTotal, elapsedNs);
    return result;
}

----- END FILE -----



----- FILE: dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp -----
#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cstdio>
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
    uint32_t diff = 0u;
    bool printed = false;
    for (uint32_t y = 0u; y < h; ++y)
    {
        const uint8_t *rowA = a.pixels.data() + static_cast<size_t>(y) * strideA * 4u;
        const uint8_t *rowB = b.pixels.data() + static_cast<size_t>(y) * strideB * 4u;
        for (uint32_t x = 0u; x < w; ++x)
        {
            if (std::memcmp(rowA + x * 4u, rowB + x * 4u, 4u) != 0)
            {
                if (!printed)
                {
                    printed = true;
                    const uint8_t *pa = rowA + x * 4u;
                    const uint8_t *pb = rowB + x * 4u;
                    std::fprintf(stderr, "[selfcheck_b1_b8] FIRSTDIFF @(%u,%u) CPU=(%02X,%02X,%02X,%02X) GL=(%02X,%02X,%02X,%02X)\n",
                                 x, y, pa[0], pa[1], pa[2], pa[3], pb[0], pb[1], pb[2], pb[3]);
                }
                ++diff;
            }
        }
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
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp -----
#include "gs_gl_vram.h"

#include <algorithm>
#include <cstring>
#include "runtime/gs/ps2_gs_memory.h"

namespace
{
constexpr GSGlEnum kGlRed = 0x1903u;
constexpr GSGlEnum kGlR8 = 0x8229u;
constexpr GSGlEnum kGlDepthComponent = 0x1902u;
constexpr GSGlEnum kGlDepthComponent32F = 0x8CACu;
constexpr GSGlEnum kGlDepthAttachment = 0x8D00u;
constexpr GSGlEnum kGlTextureMinFilter = 0x2801u;
constexpr GSGlEnum kGlTextureMagFilter = 0x2800u;
constexpr GSGlEnum kGlTextureWrapS = 0x2802u;
constexpr GSGlEnum kGlTextureWrapT = 0x2803u;
constexpr GSGlInt kGlNearest = 0x2600;
constexpr GSGlInt kGlLinear = 0x2601;
constexpr GSGlInt kGlClampToEdge = 0x812F;
constexpr GSGlEnum kGlUnpackAlignment = 0x0CF5u;
constexpr GSGlEnum kGlPackAlignment = 0x0D05u;
constexpr GSGlEnum kGlWriteOnly = 0x88B9u;
constexpr GSGlEnum kGlTexture1 = 0x84C1u;
constexpr GSGlEnum kGlTexture2 = 0x84C2u;
constexpr GSGlUint64 kSyncWaitTimeoutNs = 500000000ull; // 500ms 防永久挂死上限

bool IsPalettedPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H ||
           psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

uint32_t ClampedTexDim(uint8_t shift) noexcept
{
    const uint32_t s = std::min<uint32_t>(shift, 10u);
    return 1u << s;
}

uint32_t AlignUp(uint32_t v, uint32_t align) noexcept
{
    return (v + align - 1u) & ~(align - 1u);
}

// 16-bit PS2 RGBA5551 -> RGBA8888（依据 GSTexaReg ta0/ta1/aem 计算 Alpha）
void ExpandCt16ToRgba8(uint16_t raw, const GSTexaReg &texa, uint8_t out[4]) noexcept
{
    const uint8_t r = static_cast<uint8_t>((raw & 0x1Fu) << 3u);
    const uint8_t g = static_cast<uint8_t>(((raw >> 5u) & 0x1Fu) << 3u);
    const uint8_t b = static_cast<uint8_t>(((raw >> 10u) & 0x1Fu) << 3u);
    const bool aBit = ((raw >> 15u) & 0x1u) != 0u;

    uint8_t a = aBit ? texa.ta1 : texa.ta0;
    if (texa.aem && r == 0u && g == 0u && b == 0u)
    {
        a = 0u;
    }

    out[0] = r;
    out[1] = g;
    out[2] = b;
    out[3] = a;
}

uint16_t PackRgba8ToCt16(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    const uint16_t r5 = static_cast<uint16_t>((r >> 3u) & 0x1Fu);
    const uint16_t g5 = static_cast<uint16_t>((g >> 3u) & 0x1Fu);
    const uint16_t b5 = static_cast<uint16_t>((b >> 3u) & 0x1Fu);
    const uint16_t a1 = (a >= 0x80u) ? 1u : 0u;
    return static_cast<uint16_t>(r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u));
}

// 基础块线性字节偏移（注意：完整 PS2 块内列/像素 swizzle LUT 需与仓库 GSCpuBackend 逐位核对，见风险节）
uint32_t LinearWordAddr32(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    const uint32_t byteOff = (baseBytes + (y * stridePx + x) * 4u) & (kGsVramSizeBytes - 1u);
    return byteOff;
}

uint32_t LinearWordAddr16(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    const uint32_t byteOff = (baseBytes + (y * stridePx + x) * 2u) & (kGsVramSizeBytes - 1u);
    return byteOff;
}

uint32_t LinearByteAddr8(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    return (baseBytes + y * stridePx + x) & (kGsVramSizeBytes - 1u);
}
} // namespace

GSGlVram::~GSGlVram()
{
    Shutdown();
}

bool GSGlVram::Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize)
{
    Shutdown();

    if (!device.IsReady() || hostVram == nullptr || vramSize < kGsVramSizeBytes)
    {
        return false;
    }

    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = kGsVramSizeBytes;
    enablePboReadback_ = config.enablePboReadback;
    enableFullRtHostSync_ = config.enableFullRtHostSync;

    // 写回路径分级：ImageStore 仅在显式请求 Image43 且设备支持 GL 4.2+ imageLoadStore 时启用
    if (config.requestedPath == GSGlPathMode::Image43 && device_->Caps().hasImageLoadStore)
    {
        writeMode_ = GSGlWriteMode::ImageStore;
    }
    else
    {
        writeMode_ = GSGlWriteMode::FboBlit;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 1) 创建 4 MiB VRAM GL_TEXTURE_BUFFER（GL_R32UI）
    gl.GenBuffers(1, &vramBuf_);
    gl.GenTextures(1, &vramTbo_);
    if (vramBuf_ == 0u || vramTbo_ == 0u)
    {
        Shutdown();
        return false;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);
    gl.BufferData(gs_gl_const::kTextureBuffer, static_cast<GSGlSizeiptr>(vramSize_), hostVram_, gs_gl_const::kDynamicDraw);
    gl.BindTexture(gs_gl_const::kTextureBuffer, vramTbo_);
    gl.TexBuffer(gs_gl_const::kTextureBuffer, gs_gl_const::kR32Ui, vramBuf_);
    gl.BindTexture(gs_gl_const::kTextureBuffer, 0u);
    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);

    // 2) 创建 256x1 RGBA8 CLUT 纹理槽
    gl.GenTextures(1, &clutTex_);
    if (clutTex_ == 0u)
    {
        Shutdown();
        return false;
    }
    clutShadow_.fill(0u);
    gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
    gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                  256, 1, 0, gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);

    // 3) 创建同步 staging PBO 与双 PBO 异步 Present 槽
    gl.GenBuffers(1, &stagingReadbackPbo_);
    for (PresentPboSlot &slot : presentPbos_)
    {
        gl.GenBuffers(1, &slot.pbo);
        slot.capacityBytes = 0u;
        slot.width = 0u;
        slot.height = 0u;
        slot.fence = nullptr;
        slot.inFlight = false;
    }

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    clutDirty_ = true;
    clutEpoch_ = 1u;
    hostWriteEpoch_ = 1u;
    pageWriteEpoch_.fill(1u);
    texFlushEpoch_ = 0u;
    presentWriteSlot_ = 0u;

    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlVram::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            UnbindTextureAndImageSlots();

            for (auto &kv : rtCache_)
            {
                DestroyRenderTarget(kv.second);
            }
            for (auto &kv : directTexCache_)
            {
                if (kv.second.tex != 0u)
                {
                    gl.DeleteTextures(1, &kv.second.tex);
                }
            }
            for (auto &kv : paletteTexCache_)
            {
                if (kv.second.indexTex != 0u)
                {
                    gl.DeleteTextures(1, &kv.second.indexTex);
                }
            }
            for (PresentPboSlot &slot : presentPbos_)
            {
                if (slot.fence != nullptr && gl.DeleteSync != nullptr)
                {
                    gl.DeleteSync(slot.fence);
                    slot.fence = nullptr;
                }
                if (slot.pbo != 0u)
                {
                    gl.DeleteBuffers(1, &slot.pbo);
                    slot.pbo = 0u;
                }
                slot.inFlight = false;
                slot.capacityBytes = 0u;
            }
            if (stagingReadbackPbo_ != 0u)
            {
                gl.DeleteBuffers(1, &stagingReadbackPbo_);
                stagingReadbackPbo_ = 0u;
            }
            if (clutTex_ != 0u)
            {
                gl.DeleteTextures(1, &clutTex_);
                clutTex_ = 0u;
            }
            if (vramTbo_ != 0u)
            {
                gl.DeleteTextures(1, &vramTbo_);
                vramTbo_ = 0u;
            }
            if (vramBuf_ != 0u)
            {
                gl.DeleteBuffers(1, &vramBuf_);
                vramBuf_ = 0u;
            }
        }
    }

    rtCache_.clear();
    directTexCache_.clear();
    paletteTexCache_.clear();
    hostNewer_.Clear();
    gpuNewer_.Clear();
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    stagingReadbackCapacity_ = 0u;
}

void GSGlVram::Reset()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    UnbindTextureAndImageSlots();

    for (auto &kv : rtCache_)
    {
        DestroyRenderTarget(kv.second);
    }
    rtCache_.clear();

    for (PresentPboSlot &slot : presentPbos_)
    {
        if (slot.fence != nullptr)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
        }
        slot.inFlight = false;
        slot.width = 0u;
        slot.height = 0u;
    }

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
    pageWriteEpoch_.fill(hostWriteEpoch_);
    texFlushEpoch_ = hostWriteEpoch_;
    ++clutEpoch_;
    clutDirty_ = true;
    presentWriteSlot_ = 0u;
}

void GSGlVram::StampPageWriteEpochs(const GSGlPageSet &pages, uint64_t epoch) noexcept
{
    for (uint32_t w = 0u; w < pages.words.size(); ++w)
    {
        uint64_t bits = pages.words[w];
        while (bits != 0ull)
        {
#ifdef _MSC_VER
            unsigned long bit = 0;
            _BitScanForward64(&bit, bits);
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(bit);
#else
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(__builtin_ctzll(bits));
#endif
            pageWriteEpoch_[p] = epoch;
            bits &= (bits - 1ull);
        }
    }
}

uint64_t GSGlVram::MaxPageWriteEpoch(const GSGlPageSet &pages) const noexcept
{
    uint64_t maxEp = texFlushEpoch_;
    for (uint32_t w = 0u; w < pages.words.size(); ++w)
    {
        uint64_t bits = pages.words[w];
        while (bits != 0ull)
        {
#ifdef _MSC_VER
            unsigned long bit = 0;
            _BitScanForward64(&bit, bits);
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(bit);
#else
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(__builtin_ctzll(bits));
#endif
            if (pageWriteEpoch_[p] > maxEp)
            {
                maxEp = pageWriteEpoch_[p];
            }
            bits &= (bits - 1ull);
        }
    }
    return maxEp;
}

void GSGlVram::MarkHostDirtyPages(const GSGlPageSet &pages) noexcept
{
    if (!pages.Any())
    {
        return;
    }
    hostNewer_.UnionWith(pages);
    gpuNewer_.Subtract(pages);
    ++hostWriteEpoch_;
    StampPageWriteEpochs(pages, hostWriteEpoch_); // 独立记录每页写序号，不受 hostNewer_ 清理影响
}

void GSGlVram::MarkHostDirtyAll() noexcept
{
    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
    pageWriteEpoch_.fill(hostWriteEpoch_);
}

void GSGlVram::MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept
{
    if (x1 <= x0 || y1 <= y0)
    {
        return;
    }
    const uint32_t cx0 = std::min(x0, rt.width);
    const uint32_t cy0 = std::min(y0, rt.height);
    const uint32_t cx1 = std::min(x1, rt.width);
    const uint32_t cy1 = std::min(y1, rt.height);
    if (cx1 <= cx0 || cy1 <= cy0)
    {
        return;
    }

    const GSGlPageSet rectPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm, cx0, cy0, cx1, cy1);
    if (!rt.rtDirtyPages.Any())
    {
        rt.dirtyMinX = cx0;
        rt.dirtyMinY = cy0;
        rt.dirtyMaxX = cx1;
        rt.dirtyMaxY = cy1;
    }
    else
    {
        rt.dirtyMinX = std::min(rt.dirtyMinX, cx0);
        rt.dirtyMinY = std::min(rt.dirtyMinY, cy0);
        rt.dirtyMaxX = std::max(rt.dirtyMaxX, cx1);
        rt.dirtyMaxY = std::max(rt.dirtyMaxY, cy1);
    }

    rt.rtDirtyPages.UnionWith(rectPages);
    gpuNewer_.UnionWith(rectPages);
    hostNewer_.Subtract(rectPages);
}

void GSGlVram::OnTextureFlush() noexcept
{
    // TEXFLUSH 绝不当 no-op：推进 epoch，强迫下次纹理采样重新检查 RT 写后读与直接/调色板缓存有效性
    ++hostWriteEpoch_;
    texFlushEpoch_ = hostWriteEpoch_;
}

void GSGlVram::UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256)
{
    (void)texclut;
    activeClutSlot_ = tex0.csa;
    if (rgba256 != nullptr)
    {
        std::memcpy(clutShadow_.data(), rgba256, clutShadow_.size() * sizeof(uint32_t));
    }
    clutDirty_ = true;
    ++clutEpoch_;
}

GSGlRenderTarget *GSGlVram::AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return nullptr;
    }

    const uint32_t rtWidth = std::max(64u, std::max(1u, frame.fbw) * 64u);
    const uint32_t rtHeight = std::clamp(AlignUp(std::max(32u, minHeight), 32u), 32u, 1024u);
    const GSGlRtKey key{frame.fbp, std::max(1u, frame.fbw), frame.psm};

    auto it = rtCache_.find(key);
    if (it != rtCache_.end())
    {
        GSGlRenderTarget &existing = it->second;
        existing.lastUsedTick = ++useTick_;
        if (existing.height >= rtHeight)
        {
            return &existing;
        }
        // 高度扩容前先将已有脏页同步回 host，避免丢失内容
        ResolveRenderTargetToHost(existing);
        DestroyRenderTarget(existing);
        rtCache_.erase(it);
    }

    EvictOldestRenderTargetIfNeeded();

    const GSGlProcs &gl = device_->Procs();
    GSGlRenderTarget rt{};
    rt.key = key;
    rt.width = rtWidth;
    rt.height = rtHeight;
    rt.lastUsedTick = ++useTick_;

    gl.GenFramebuffers(1, &rt.fbo);
    gl.GenTextures(1, &rt.colorTex);
    if (rt.fbo == 0u || rt.colorTex == 0u)
    {
        DestroyRenderTarget(rt);
        return nullptr;
    }

    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
    gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                  static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);

    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, gs_gl_const::kColorAttachment0,
                            gs_gl_const::kTexture2D, rt.colorTex, 0);
    const GSGlEnum status = gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer);
    gl.BindFramebuffer(gs_gl_const::kFramebuffer, 0u);

    if (status != gs_gl_const::kFramebufferComplete)
    {
        DestroyRenderTarget(rt);
        return nullptr;
    }

    auto [insertedIt, ok] = rtCache_.emplace(key, rt);
    return ok ? &insertedIt->second : nullptr;
}

bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();

    // 1) 已知 ZBP：直接重新 FramebufferTexture2D，零新分配
    for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        GSGlDepthSlot &slot = rt.depthSlots[i];
        if (slot.valid && slot.zbp == zbp && slot.zpsm == zpsm && slot.depthTex != 0u &&
            slot.width == rt.width && slot.height == rt.height)
        {
            slot.lastUsedTick = ++useTick_;
            if (rt.activeDepthSlot != i)
            {
                gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                                        gs_gl_const::kTexture2D, slot.depthTex, 0);
                rt.activeDepthSlot = i;
            }
            return true;
        }
    }

    // 2) 空闲槽分配新深度纹理
    uint32_t targetSlot = GSGlRenderTarget::kMaxDepthSlots;
    for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        if (!rt.depthSlots[i].valid)
        {
            targetSlot = i;
            break;
        }
    }

    // 3) 超过 4 份深度纹理：复用最久未用槽并累加复用计数（对照 R2-17）
    if (targetSlot == GSGlRenderTarget::kMaxDepthSlots)
    {
        uint64_t oldestTick = ~0ull;
        targetSlot = 0u;
        for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
        {
            if (rt.depthSlots[i].lastUsedTick < oldestTick)
            {
                oldestTick = rt.depthSlots[i].lastUsedTick;
                targetSlot = i;
            }
        }
        ++rt.depthSlotReuseCount;
        ++stats_.depthSlotReuses;
    }

    GSGlDepthSlot &slot = rt.depthSlots[targetSlot];
    const bool sizeMismatch = (slot.depthTex != 0u) &&
                              (slot.width != rt.width || slot.height != rt.height);
    if (sizeMismatch)
    {
        // 复用槽尺寸与当前 RT 不符：先删除旧深度纹理，重建后避免旧尺寸深度残留
        gl.DeleteTextures(1, &slot.depthTex);
        slot.depthTex = 0u;
    }
    if (slot.depthTex == 0u)
    {
        gl.GenTextures(1, &slot.depthTex);
        if (slot.depthTex == 0u)
        {
            return false;
        }
        gl.BindTexture(gs_gl_const::kTexture2D, slot.depthTex);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlDepthComponent32F),
                      static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);
        gl.BindTexture(gs_gl_const::kTexture2D, 0u);
        slot.width = rt.width;
        slot.height = rt.height;
    }

    slot.zbp = zbp;
    slot.zpsm = zpsm;
    slot.valid = true;
    slot.lastUsedTick = ++useTick_;

    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    rt.activeDepthSlot = targetSlot;
    return true;
}

bool GSGlVram::BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    // 禁止同一资源同时绑 SRV 与 UAV/RTV：先解绑纹理与 image 槽
    UnbindTextureAndImageSlots();

    SyncHostDirtyToRenderTarget(rt);

    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
    if (optionalZbuf != nullptr)
    {
        if (!AttachDepthForZbp(rt, optionalZbuf->zbp, optionalZbuf->psm))
        {
            return false;
        }
    }
    else if (rt.activeDepthSlot != 0xFFFFFFFFu)
    {
        gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, 0u, 0);
        rt.activeDepthSlot = 0xFFFFFFFFu;
    }

    return gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer) == gs_gl_const::kFramebufferComplete;
}

bool GSGlVram::ResolveAndBindTexture(const GSTex0Reg &tex0,
                                     const GSTexaReg &texa,
                                     bool linearFilter,
                                     const GSGlRenderTarget *currentlyBoundDrawRt,
                                     GSGlResolvedTexture &outResolved)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t texW = ClampedTexDim(tex0.tw);
    const uint32_t texH = ClampedTexDim(tex0.th);
    const GSGlPageSet texPages = ComputeGsPagesForRect(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw),
                                                       tex0.psm, 0u, 0u, texW, texH);

    outResolved = GSGlResolvedTexture{};
    outResolved.clutEpoch = clutEpoch_;
    outResolved.clutSlot = activeClutSlot_;
    outResolved.width = texW;
    outResolved.height = texH;

    // 路径 3 & 4：检查是否命中活跃 RT 的脏页（同格式为渲染目标采样，跨格式为重解释）
    GSGlRenderTarget *overlappingRt = nullptr;
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(texPages))
        {
            overlappingRt = &kv.second;
            break;
        }
    }

    if (overlappingRt != nullptr)
    {
        const bool exactRtMatch = (tex0.tbp0 == overlappingRt->key.fbp * 32u) &&
                                  (tex0.psm == overlappingRt->key.psm) &&
                                  (std::max<uint32_t>(1u, tex0.tbw) == overlappingRt->key.fbw);
        if (exactRtMatch)
        {
            // B3：先把 host 脏页同步回 RT 纹理，避免自采时读到未回写的旧像素
            SyncHostDirtyToRenderTarget(*overlappingRt);
            // 路径 3：直接采样 RT 纹理；若正在写入同一 RT，有 TextureBarrier 则插屏障，否则 blit 到隔离副本
            GSGlUint sampleTex = overlappingRt->colorTex;
            if (overlappingRt == currentlyBoundDrawRt)
            {
                if (device_->Caps().hasTextureBarrier && gl.TextureBarrier != nullptr)
                {
                    gl.TextureBarrier();
                    outResolved.needsTextureBarrier = true;
                }
                else
                {
                    if (overlappingRt->selfSampleCopyTex == 0u)
                    {
                        gl.GenTextures(1, &overlappingRt->selfSampleCopyTex);
                        gl.BindTexture(gs_gl_const::kTexture2D, overlappingRt->selfSampleCopyTex);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
                        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                                      static_cast<GSGlSizei>(overlappingRt->width),
                                      static_cast<GSGlSizei>(overlappingRt->height), 0,
                                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
                    }
                    GSGlUint copyFbo = 0u;
                    gl.GenFramebuffers(1, &copyFbo);
                    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, overlappingRt->fbo);
                    gl.BindFramebuffer(gs_gl_const::kDrawFramebuffer, copyFbo);
                    gl.FramebufferTexture2D(gs_gl_const::kDrawFramebuffer, gs_gl_const::kColorAttachment0,
                                            gs_gl_const::kTexture2D, overlappingRt->selfSampleCopyTex, 0);
                    gl.BlitFramebuffer(0, 0, static_cast<GSGlInt>(overlappingRt->width),
                                       static_cast<GSGlInt>(overlappingRt->height),
                                       0, 0, static_cast<GSGlInt>(overlappingRt->width),
                                       static_cast<GSGlInt>(overlappingRt->height),
                                       gs_gl_const::kColorBufferBit, kGlNearest);
                    gl.BindFramebuffer(gs_gl_const::kFramebuffer, currentlyBoundDrawRt->fbo);
                    gl.DeleteFramebuffers(1, &copyFbo);
                    sampleTex = overlappingRt->selfSampleCopyTex;
                }
            }

            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, sampleTex);
            const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);

            outResolved.pathKind = GSGlTexPathKind::RenderTargetSample;
            outResolved.unit0Tex = sampleTex;
            ++stats_.rtSampleBinds;
            return true;
        }

        // 路径 4：重解释（地址映射 + 位重组）——先经 fence 将重叠 RT 脏页 resolve 回 hostVram_
        ResolveRenderTargetToHost(*overlappingRt);
        ++stats_.reinterpretResolves;
        outResolved.pathKind = GSGlTexPathKind::Reinterpret;
    }

    // 路径 2：调色板纹理（索引存 R8，CLUT 存 256x1 RGBA8 挂 t1；CLUT 变化不重解码 R8）
    if (IsPalettedPsm(tex0.psm))
    {
        const GSGlPaletteTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th};
        PaletteTexEntry &entry = paletteTexCache_[key];
        const uint64_t requiredEpoch = MaxPageWriteEpoch(texPages);
        const bool needUpload = (entry.indexTex == 0u) || (entry.uploadedEpoch < requiredEpoch);
        if (entry.indexTex == 0u)
        {
            gl.GenTextures(1, &entry.indexTex);
            entry.width = texW;
            entry.height = texH;
            entry.coveredPages = texPages;
        }

        if (needUpload)
        {
            DecodePalettedRectToR8(tex0, texW, texH, scratchR8_);
            gl.PixelStorei(kGlUnpackAlignment, 1);
            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
            gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlR8),
                          static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                          kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
            entry.uploadedEpoch = requiredEpoch;
            ++stats_.paletteTexUploads;
            stats_.hostToGpuBytes += scratchR8_.size();
        }
        else
        {
            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);
        }

        // 同步 CLUT 纹理槽到 t1
        gl.ActiveTexture(kGlTexture1);
        gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
        if (clutDirty_)
        {
            gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0, 256, 1,
                             gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
            clutDirty_ = false;
            ++stats_.clutUploads;
            stats_.hostToGpuBytes += 256u * 4u;
        }

        if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
        {
            outResolved.pathKind = GSGlTexPathKind::Paletted;
        }
        outResolved.unit0Tex = entry.indexTex;
        outResolved.unit1ClutTex = clutTex_;
        return true;
    }

    // 路径 1：直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    const GSGlDirectTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th,
                               texa.ta0, texa.ta1, static_cast<uint8_t>(texa.aem ? 1u : 0u)};
    DirectTexEntry &entry = directTexCache_[key];
    const uint64_t requiredEpoch = MaxPageWriteEpoch(texPages);
    const bool needUpload = (entry.tex == 0u) || (entry.uploadedEpoch < requiredEpoch);
    if (entry.tex == 0u)
    {
        gl.GenTextures(1, &entry.tex);
        entry.width = texW;
        entry.height = texH;
        entry.coveredPages = texPages;
    }

    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, entry.tex);
    const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);

    if (needUpload)
    {
        DecodeDirectRectToRgba8(tex0, texa, texW, texH, scratchRgba_);
        gl.PixelStorei(kGlUnpackAlignment, 4);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                      static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        entry.uploadedEpoch = requiredEpoch;
        ++stats_.directTexUploads;
        stats_.hostToGpuBytes += scratchRgba_.size();
    }

    if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
    {
        outResolved.pathKind = GSGlTexPathKind::DirectColor;
    }
    outResolved.unit0Tex = entry.tex;
    return true;
}

void GSGlVram::PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlPageSet toUpload = hostNewer_.Intersection(neededPages);
    if (!toUpload.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    UnbindTextureAndImageSlots();
    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);

    // 按连续脏页区间合并上传，避免空转 512 页
    uint32_t page = 0u;
    while (page < kGsTotalPages)
    {
        if (!toUpload.Test(page))
        {
            ++page;
            continue;
        }
        const uint32_t runStart = page;
        while (page < kGsTotalPages && toUpload.Test(page))
        {
            ++page;
        }
        const uint32_t byteOffset = runStart * kGsPageSizeBytes;
        const uint32_t byteCount = (page - runStart) * kGsPageSizeBytes;
        gl.BufferSubData(gs_gl_const::kTextureBuffer,
                         static_cast<GSGlIntptr>(byteOffset),
                         static_cast<GSGlSizeiptr>(byteCount),
                         hostVram_ + byteOffset);
        stats_.hostToGpuBytes += byteCount;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);
    hostNewer_.Subtract(toUpload);
}

bool GSGlVram::BindVramForImageStore(GSGlUint imageUnit)
{
    if (device_ == nullptr || !device_->IsReady() || writeMode_ != GSGlWriteMode::ImageStore)
    {
        return false;
    }
    const GSGlProcs &gl = device_->Procs();
    if (gl.BindImageTexture == nullptr || gl.MemoryBarrier == nullptr)
    {
        return false;
    }
    // 严禁同时作为只读 TBO 采样器与可写 image 绑定
    UnbindTextureAndImageSlots();
    gl.BindImageTexture(imageUnit, vramTbo_, 0, 0u, 0, kGlWriteOnly, gs_gl_const::kR32Ui);
    vramImageBoundWrite_ = true;
    return true;
}

void GSGlVram::UnbindTextureAndImageSlots() noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    if (vramImageBoundWrite_ && gl.BindImageTexture != nullptr)
    {
        gl.BindImageTexture(0u, 0u, 0, 0u, 0, kGlWriteOnly, gs_gl_const::kR32Ui);
        if (gl.MemoryBarrier != nullptr)
        {
            gl.MemoryBarrier(gs_gl_const::kShaderImageAccessBarrierBit | gs_gl_const::kTextureFetchBarrierBit);
        }
        vramImageBoundWrite_ = false;
    }
    if (vramTboBoundRead_)
    {
        gl.ActiveTexture(kGlTexture2);
        gl.BindTexture(gs_gl_const::kTextureBuffer, 0u);
        vramTboBoundRead_ = false;
    }
    gl.ActiveTexture(kGlTexture1);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
}

void GSGlVram::PullGpuPagesToHost(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || !neededPages.Any())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(neededPages))
        {
            ResolveRenderTargetToHost(kv.second);
        }
    }
}

void GSGlVram::PullAllGpuDirtyToHost()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Any())
        {
            ResolveRenderTargetToHost(kv.second);
        }
    }
}

bool GSGlVram::SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height)
{
    if (device_ == nullptr || !device_->IsReady() || width == 0u || height == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t clampedW = std::min(width, rt.width);
    const uint32_t clampedH = std::min(height, rt.height);
    const uint32_t neededBytes = clampedW * clampedH * 4u;

    PresentPboSlot &slot = presentPbos_[presentWriteSlot_];
    if (slot.fence != nullptr)
    {
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
    }

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    if (slot.capacityBytes < neededBytes)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(neededBytes),
                      nullptr, gs_gl_const::kStreamRead);
        slot.capacityBytes = neededBytes;
    }

    gl.ReadPixels(0, 0, static_cast<GSGlSizei>(clampedW), static_cast<GSGlSizei>(clampedH),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    slot.width = clampedW;
    slot.height = clampedH;
    slot.sourceFbp = rt.key.fbp;
    slot.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    slot.inFlight = (slot.fence != nullptr);
    gl.Flush();

    presentWriteSlot_ ^= 1u;
    ++stats_.pboReadbacks;
    return slot.inFlight;
}

void GSGlVram::DiscardPendingPresentReadbacks() noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        for (PresentPboSlot &slot : presentPbos_)
        {
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.sourceFbp = 0xFFFFFFFFu;
        }
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    for (PresentPboSlot &slot : presentPbos_)
    {
        if (slot.fence != nullptr && gl.DeleteSync != nullptr)
        {
            gl.DeleteSync(slot.fence);
        }
        slot.fence = nullptr;
        slot.inFlight = false;
        slot.width = 0u;
        slot.height = 0u;
        slot.sourceFbp = 0xFFFFFFFFu;
    }
}

bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t sourceFbp,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels,
                                         bool *outCrossSourceDiscarded)
{
    if (outCrossSourceDiscarded != nullptr)
    {
        *outCrossSourceDiscarded = false;
    }
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // round6 R6-2：按阻塞/非阻塞分流收割双 PBO 槽。
    // 提交侧：写入 presentWriteSlot_ 后翻转 -> presentWriteSlot_ 是上一帧旧槽（流水 1 帧后最可能就绪），
    //         presentWriteSlot_^1u 是本帧刚提交槽（GPU 尚未完成）。
    // 收割单个槽：非阻塞探 fence；就绪则映射拷贝并清 fence/inFlight。
    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        if (!slot.inFlight || slot.fence == nullptr)
        {
            return false;
        }
        // B7 + G3：跨源（fbp 已切换）的旧帧读回槽立即销毁 fence 并清槽，防止 fence 泄漏与后续回灌
        if (slot.sourceFbp != sourceFbp)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.width = 0u;
            slot.height = 0u;
            slot.sourceFbp = 0xFFFFFFFFu;
            if (outCrossSourceDiscarded != nullptr)
            {
                *outCrossSourceDiscarded = true;
            }
            return false;
        }
        GSGlEnum waitRes = gl.ClientWaitSync(slot.fence, 0u, 0ull);
        if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            waitRes = gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
            device_->CheckAndHandleContextLoss();
            return false;
        }

        outRgbaPixels.resize(byteCount);
        std::memcpy(outRgbaPixels.data(), mapped, byteCount);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;

        outWidth = slot.width;
        outHeight = slot.height;
        stats_.gpuToHostBytes += byteCount;
        return true;
    };

    if (allowBlockingWait)
    {
        // 阻塞：收割本帧刚提交槽 ^1u；旧槽若仍在途，释放 fence 清零防泄漏。
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
            staleSlot.width = 0u;
            staleSlot.height = 0u;
            staleSlot.sourceFbp = 0xFFFFFFFFu;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞：先收割上一帧旧槽（已完成读回优先回收）；旧槽为空再非阻塞探本帧新槽。
    PresentPboSlot &oldSlot = presentPbos_[presentWriteSlot_];
    if (harvestSlot(oldSlot, false))
    {
        return true;
    }
    PresentPboSlot &newSlot = presentPbos_[presentWriteSlot_ ^ 1u];
    return harvestSlot(newSlot, false);
}

bool GSGlVram::HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return gpuNewer_.Intersects(pages);
}

bool GSGlVram::HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return hostNewer_.Intersects(pages);
}

void GSGlVram::SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt)
{
    const GSGlPageSet rtPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                                      0u, 0u, rt.width, rt.height);
    const GSGlPageSet dirty = hostNewer_.Intersection(rtPages);
    if (!dirty.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    gl.PixelStorei(kGlUnpackAlignment, 4);
    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);

    // 排障开关：仅在显式开启且 RT 无 GPU 脏页时允许整张 RT 上传，避免覆盖前一次 GPU 像素
    if (enableFullRtHostSync_ && !rt.rtDirtyPages.Any())
    {
        DecodeHostVramRectToRgba8(rt, 0u, 0u, rt.width, rt.height, scratchRgba_);
        gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0,
                         static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height),
                         gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        stats_.hostToGpuBytes += scratchRgba_.size();
    }
    else
    {
        // B3：仅按命中的 8KB 页子矩形上传，严格保护同 RT 上其他页的 GPU 绘制像素
        const GSGlPageGeom geom = GetGsPageGeom(rt.key.psm);
        const uint32_t stridePx = std::max(1u, rt.key.fbw) * 64u;
        const uint32_t pagesPerRow = std::max(1u, (stridePx + geom.pageWidthPx - 1u) / geom.pageWidthPx);
        const uint32_t basePage = rt.key.fbp & (kGsTotalPages - 1u);
        const uint32_t numPx = (rt.width + geom.pageWidthPx - 1u) / geom.pageWidthPx;
        const uint32_t numPy = (rt.height + geom.pageHeightPx - 1u) / geom.pageHeightPx;

        for (uint32_t py = 0u; py < numPy; ++py)
        {
            const uint32_t y0 = py * geom.pageHeightPx;
            const uint32_t y1 = std::min(rt.height, y0 + geom.pageHeightPx);
            const uint32_t rowBase = basePage + py * pagesPerRow;
            for (uint32_t px = 0u; px < numPx; ++px)
            {
                const uint32_t pageIdx = (rowBase + px) & (kGsTotalPages - 1u);
                if (!dirty.Test(pageIdx))
                {
                    continue;
                }
                const uint32_t x0 = px * geom.pageWidthPx;
                const uint32_t x1 = std::min(rt.width, x0 + geom.pageWidthPx);
                const uint32_t pw = x1 - x0;
                const uint32_t ph = y1 - y0;
                DecodeHostVramRectToRgba8(rt, x0, y0, pw, ph, scratchRgba_);
                gl.TexSubImage2D(gs_gl_const::kTexture2D, 0,
                                 static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                                 static_cast<GSGlSizei>(pw), static_cast<GSGlSizei>(ph),
                                 gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
                stats_.hostToGpuBytes += scratchRgba_.size();
            }
        }
    }

    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    hostNewer_.Subtract(dirty);
}

void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    // 经 RT -> staging PBO -> GLsync fence -> host resolve（不调用 glFinish）
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    GSGlPageSet writtenPages;
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        // G1：RT→host 写回后，host 页已被 GPU 像素覆盖；标 hostNewer_，强制后续纹理采样按最新 host
        // 内容重新上传，避免旧缓存 GPU 纹理倒灌；gpuNewer_ 已在下方剔除这些页。
        writtenPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                                                x0, y0, x0 + w, y0 + h);
        hostNewer_.UnionWith(writtenPages);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    gpuNewer_.Subtract(rt.rtDirtyPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    ++hostWriteEpoch_;
    StampPageWriteEpochs(writtenPages, hostWriteEpoch_);
}

void GSGlVram::DestroyRenderTarget(GSGlRenderTarget &rt) noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    if (rt.lastWriteFence != nullptr && gl.DeleteSync != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }
    for (GSGlDepthSlot &slot : rt.depthSlots)
    {
        if (slot.depthTex != 0u)
        {
            gl.DeleteTextures(1, &slot.depthTex);
            slot.depthTex = 0u;
        }
        slot.valid = false;
    }
    if (rt.selfSampleCopyTex != 0u)
    {
        gl.DeleteTextures(1, &rt.selfSampleCopyTex);
        rt.selfSampleCopyTex = 0u;
    }
    if (rt.colorTex != 0u)
    {
        gl.DeleteTextures(1, &rt.colorTex);
        rt.colorTex = 0u;
    }
    if (rt.fbo != 0u)
    {
        gl.DeleteFramebuffers(1, &rt.fbo);
        rt.fbo = 0u;
    }
}

void GSGlVram::EvictOldestRenderTargetIfNeeded()
{
    if (rtCache_.size() < kMaxCachedRts)
    {
        return;
    }
    auto oldestIt = rtCache_.begin();
    for (auto it = rtCache_.begin(); it != rtCache_.end(); ++it)
    {
        if (it->second.lastUsedTick < oldestIt->second.lastUsedTick)
        {
            oldestIt = it;
        }
    }
    ResolveRenderTargetToHost(oldestIt->second);
    DestroyRenderTarget(oldestIt->second);
    rtCache_.erase(oldestIt);
}

void GSGlVram::DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                       const GSTexaReg &texa,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(width) * height * 4u);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);
    using namespace GSMem;

    // 统一走 GSMem 块内 swizzle 解码，tbp0 单位为 256B 块，与 GSCpuBackend 完全同口径
    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(y) * width + x) * 4u];
            switch (tex0.psm)
            {
            case GS_PSM_CT32:
            {
                const uint32_t v = ReadCT32(hostVram_, tex0.tbp0, bw, x, y);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
                break;
            }
            case GS_PSM_CT24:
            {
                const uint32_t v = ReadCT24(hostVram_, tex0.tbp0, bw, x, y);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = (texa.aem && dst[0] == 0u && dst[1] == 0u && dst[2] == 0u) ? 0u : texa.ta0;
                break;
            }
            case GS_PSM_CT16:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram_, tex0.tbp0, bw, x, y));
                ExpandCt16ToRgba8(raw, texa, dst);
                break;
            }
            case GS_PSM_CT16S:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram_, tex0.tbp0, bw, x, y));
                ExpandCt16ToRgba8(raw, texa, dst);
                break;
            }
            default:
                dst[0] = dst[1] = dst[2] = 0u;
                dst[3] = 0x80u;
                break;
            }
        }
    }
}

void GSGlVram::DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                      uint32_t width,
                                      uint32_t height,
                                      std::vector<uint8_t> &outIndices) const
{
    outIndices.resize(static_cast<size_t>(width) * height);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);
    using namespace GSMem;

    // 调色板索引全部走 GSMem swizzle 读取，避免 T8/T4/T8H/T4HL/T4HH 与 CPU 错位
    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t idx = 0u;
            switch (tex0.psm)
            {
            case GS_PSM_T8:
                idx = static_cast<uint8_t>(ReadP8(hostVram_, tex0.tbp0, bw, x, y) & 0xFFu);
                break;
            case GS_PSM_T4:
                idx = static_cast<uint8_t>(ReadP4(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            case GS_PSM_T8H:
                idx = static_cast<uint8_t>(ReadP8H(hostVram_, tex0.tbp0, bw, x, y) & 0xFFu);
                break;
            case GS_PSM_T4HL:
                idx = static_cast<uint8_t>(ReadP4HL(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            case GS_PSM_T4HH:
                idx = static_cast<uint8_t>(ReadP4HH(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            default:
                idx = 0u;
                break;
            }
            outIndices[static_cast<size_t>(y) * width + x] = idx;
        }
    }
}

void GSGlVram::EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         const uint8_t *rgbaPixels)
{
    // B1：rt.key.fbp 为页号（8KB），GSMem 接受块号（256B），必须乘 32u 对齐非零 FBP
    using namespace GSMem;
    const uint32_t baseBlocks = rt.key.fbp * 32u;
    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const uint8_t *src = &rgbaPixels[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            const uint32_t r = src[0];
            const uint32_t g = src[1];
            const uint32_t b = src[2];
            const uint32_t a = src[3];
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
                WriteCT32(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u) | (a << 24u));
                break;
            case GS_PSM_CT24:
                WriteCT24(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u));
                break;
            case GS_PSM_CT16:
                WriteCT16(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                          static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            case GS_PSM_CT16S:
                WriteCT16S(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                           PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                            static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            default:
                break;
            }
        }
    }
}

void GSGlVram::DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(w) * h * 4u);
    using namespace GSMem;
    const uint32_t baseBlocks = rt.key.fbp * 32u; // B1：页号转块号
    const GSTexaReg defaultTexa{0x80u, false, 0x80u};

    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
            {
                const uint32_t v = ReadCT32(hostVram_, baseBlocks, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
                break;
            }
            case GS_PSM_CT24:
            {
                const uint32_t v = ReadCT24(hostVram_, baseBlocks, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = 0x80u;
                break;
            }
            case GS_PSM_CT16:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram_, baseBlocks, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            case GS_PSM_CT16S:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram_, baseBlocks, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            default:
                dst[0] = dst[1] = dst[2] = 0u;
                dst[3] = 0x80u;
                break;
            }
        }
    }
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h -----
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

enum class GSGlTexPathKind : uint8_t
{
    DirectColor = 0,        // 直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    Paletted = 1,           // 调色板纹理（T8/T4/T8H/T4HL/T4HH）：索引存 R8 + 256x1 RGBA CLUT
    RenderTargetSample = 2, // 采样活跃 RT 的 color/depth 纹理（配合 TextureBarrier 或副本隔离）
    Reinterpret = 3,        // 重解释（地址映射 + 位重组，跨 PSM 别名）
};

enum class GSGlWriteMode : uint8_t
{
    FboBlit = 0,    // GL 3.3 Core 基线：离屏 FBO 光栅化 + 按需 resolve/blit
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store
    ImageStore = 1,
};

struct GSGlDirectTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;

    bool operator==(const GSGlDirectTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th &&
               ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem;
    }
};

struct GSGlDirectTexKeyHash
{
    size_t operator()(const GSGlDirectTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.ta0) | (static_cast<uint64_t>(k.ta1) << 8u) |
                                   (static_cast<uint64_t>(k.aem) << 16u));
        return static_cast<size_t>(h);
    }
};

struct GSGlPaletteTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;

    bool operator==(const GSGlPaletteTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th;
    }
};

struct GSGlPaletteTexKeyHash
{
    size_t operator()(const GSGlPaletteTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        return static_cast<size_t>(h);
    }
};

struct GSGlRtKey
{
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t psm = 0u;

    bool operator==(const GSGlRtKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm;
    }
};

struct GSGlRtKeyHash
{
    size_t operator()(const GSGlRtKey &k) const noexcept
    {
        return static_cast<size_t>((static_cast<uint64_t>(k.fbp) << 24u) ^
                                   (static_cast<uint64_t>(k.fbw) << 8u) ^ k.psm);
    }
};

// 深度缓冲按 ZBP 归属（对照 R2-17：单 RT 最多保留 4 份深度纹理，切已知 ZBP 仅重绑，超 4 份复用并计数）
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;
    // 记录深度纹理实际尺寸：复用/扩容后尺寸变化时必须重建纹理，避免旧深度残留到新 RT 尺寸
    uint32_t width = 0u;
    uint32_t height = 0u;
};

struct GSGlRenderTarget
{
    static constexpr size_t kMaxDepthSlots = 4u;

    GSGlRtKey key{};
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSGlUint fbo = 0u;
    GSGlUint colorTex = 0u;
    GSGlUint selfSampleCopyTex = 0u; // 无 TextureBarrier 时的自采样隔离副本

    std::array<GSGlDepthSlot, kMaxDepthSlots> depthSlots{};
    uint32_t activeDepthSlot = 0xFFFFFFFFu;
    uint64_t depthSlotReuseCount = 0u;

    // RT 独立脏页集与 GPU 写围栏（严禁只靠 hostNewer_ 推断 RT 脏页）
    GSGlPageSet rtDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
    GSGlSync lastWriteFence = nullptr;
    uint64_t lastUsedTick = 0u;
};

struct GSGlResolvedTexture
{
    GSGlTexPathKind pathKind = GSGlTexPathKind::DirectColor;
    GSGlUint unit0Tex = 0u;       // t0: RGBA8 / R8 索引 / RT Color / TBO
    GSGlUint unit1ClutTex = 0u;   // t1: 256x1 RGBA8 CLUT（仅 Paletted 使用）
    uint64_t clutEpoch = 0u;      // 并入上层 texCacheKey，防止跨 CLUT 错误合批
    uint8_t clutSlot = 0u;
    bool usesTextureBuffer = false;
    bool needsTextureBarrier = false;
    uint32_t width = 1u;
    uint32_t height = 1u;
};

struct GSGlVramStats
{
    uint64_t hostToGpuBytes = 0u;
    uint64_t gpuToHostBytes = 0u;
    uint64_t directTexUploads = 0u;
    uint64_t paletteTexUploads = 0u;
    uint64_t clutUploads = 0u;
    uint64_t rtSampleBinds = 0u;
    uint64_t reinterpretResolves = 0u;
    uint64_t depthSlotReuses = 0u;
    uint64_t pboReadbacks = 0u;
    uint64_t pboSyncWaits = 0u;
};

class GSGlVram
{
public:
    GSGlVram() = default;
    ~GSGlVram();

    GSGlVram(const GSGlVram &) = delete;
    GSGlVram &operator=(const GSGlVram &) = delete;

    bool Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize);
    void Shutdown() noexcept;
    void Reset();

    GSGlWriteMode ActiveWriteMode() const noexcept { return writeMode_; }
    uint64_t ClutEpoch() const noexcept { return clutEpoch_; }
    uint8_t ActiveClutSlot() const noexcept { return activeClutSlot_; }
    const GSGlVramStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSGlVramStats{}; }

    // 脏页标记（严格按真实 bbox/页交集）
    void MarkHostDirtyPages(const GSGlPageSet &pages) noexcept;
    void MarkHostDirtyAll() noexcept;
    void MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;
    void OnTextureFlush() noexcept;

    // CLUT 更新：仅刷新 256x1 RGBA8 纹理槽与 clutEpoch_，不重解码 R8 索引纹理
    void UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256);

    // 渲染目标获取与按 ZBP 绑定深度附着
    GSGlRenderTarget *AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight);
    bool BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf);

    // 纹理四条路径解析与 t0/t1 绑定（禁止同一资源同时绑只读与可写）
    bool ResolveAndBindTexture(const GSTex0Reg &tex0,
                               const GSTexaReg &texa,
                               bool linearFilter,
                               const GSGlRenderTarget *currentlyBoundDrawRt,
                               GSGlResolvedTexture &outResolved);

    // 4 MiB TBO 增量页上传与 imageStore 绑定（Image43 路径专用）
    void PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages);
    bool BindVramForImageStore(GSGlUint imageUnit);
    void UnbindTextureAndImageSlots() noexcept;

    // GPU -> Host 读回边界（插 fence 做 RT -> staging/PBO -> host resolve）
    void PullGpuPagesToHost(const GSGlPageSet &neededPages);
    void PullAllGpuDirtyToHost();

    // 双 PBO + GLsync 异步显示矩形读回（Present 专用，避免每帧 4 MiB 回拷）
    bool SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height);
    bool TryHarvestPresentReadback(bool allowBlockingWait,
                                   uint32_t sourceFbp,
                                   uint32_t &outWidth,
                                   uint32_t &outHeight,
                                   std::vector<uint8_t> &outRgbaPixels,
                                   bool *outCrossSourceDiscarded = nullptr);

    // 切换至 Path A / Path B 时销毁全部在途 PBO fence，防止跨路径 fence 泄漏与旧槽回灌
    void DiscardPendingPresentReadbacks() noexcept;

    bool HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept;
    bool HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept;

private:
    struct DirectTexEntry
    {
        GSGlUint tex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PaletteTexEntry
    {
        GSGlUint indexTex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PresentPboSlot
    {
        GSGlUint pbo = 0u;
        uint32_t capacityBytes = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlSync fence = nullptr;
        bool inFlight = false;
        // 记录本槽读回的源帧 fbp；跨源（fbp 变化）收割时拒绝复用旧帧像素
        uint32_t sourceFbp = 0xFFFFFFFFu;
    };

    bool AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm);
    void SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt);
    void ResolveRenderTargetToHost(GSGlRenderTarget &rt);
    void DestroyRenderTarget(GSGlRenderTarget &rt) noexcept;
    void EvictOldestRenderTargetIfNeeded();

    // B2：按页写序号独立簿记，不受 hostNewer_ 被 SyncHostDirty 清空的影响
    void StampPageWriteEpochs(const GSGlPageSet &pages, uint64_t epoch) noexcept;
    uint64_t MaxPageWriteEpoch(const GSGlPageSet &pages) const noexcept;

    void DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                 const GSTexaReg &texa,
                                 uint32_t width,
                                 uint32_t height,
                                 std::vector<uint8_t> &outRgba) const;
    void DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                uint32_t width,
                                uint32_t height,
                                std::vector<uint8_t> &outIndices) const;
    void EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   const uint8_t *rgbaPixels);
    void DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   std::vector<uint8_t> &outRgba) const;

    GSGlDevice *device_ = nullptr;
    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSGlWriteMode writeMode_ = GSGlWriteMode::FboBlit;
    bool enablePboReadback_ = true;

    // 4 MiB VRAM TBO 承载
    GSGlUint vramBuf_ = 0u;
    GSGlUint vramTbo_ = 0u;
    bool vramTboBoundRead_ = false;
    bool vramImageBoundWrite_ = false;

    // CLUT 256x1 RGBA8 纹理槽
    GSGlUint clutTex_ = 0u;
    std::array<uint32_t, 256u> clutShadow_{};
    bool clutDirty_ = true;
    uint64_t clutEpoch_ = 1u;
    uint8_t activeClutSlot_ = 0u;

    // 脏页簿记与缓存失效序号
    GSGlPageSet hostNewer_{};
    GSGlPageSet gpuNewer_{};
    uint64_t hostWriteEpoch_ = 1u;
    uint64_t useTick_ = 0u;
    // B2：每页写序号 + TEXFLUSH 全局序号（与 hostNewer_ 解耦）
    std::array<uint64_t, kGsTotalPages> pageWriteEpoch_{};
    uint64_t texFlushEpoch_ = 0u;
    // B3：排障开关，默认走逐页局部上传，不整张覆盖 RT
    bool enableFullRtHostSync_ = false;

    // 纹理与 RT 缓存
    std::unordered_map<GSGlDirectTexKey, DirectTexEntry, GSGlDirectTexKeyHash> directTexCache_;
    std::unordered_map<GSGlPaletteTexKey, PaletteTexEntry, GSGlPaletteTexKeyHash> paletteTexCache_;
    std::unordered_map<GSGlRtKey, GSGlRenderTarget, GSGlRtKeyHash> rtCache_;
    static constexpr size_t kMaxCachedRts = 8u;

    // 同步读回用复写缓冲与双 PBO 异步 Present 读回槽
    GSGlUint stagingReadbackPbo_ = 0u;
    uint32_t stagingReadbackCapacity_ = 0u;
    std::array<PresentPboSlot, 2u> presentPbos_{};
    uint32_t presentWriteSlot_ = 0u;

    // 临时 CPU 编解码复用缓冲（避免热路径反复分配）
    mutable std::vector<uint8_t> scratchRgba_;
    mutable std::vector<uint8_t> scratchR8_;
    GSGlVramStats stats_{};
};
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp -----
#include "runtime/gs/glhw/gs_gl_hw_backend.h"

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "gs_gl_ring.h"
#include "gs_gl_shaders.h"
#include "gs_gl_state.h"
#include "gs_gl_vram.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/gs_capture_hook.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

// -----------------------------------------------------------------------------
// 内部 CLUT 缓存与运行期辅助状态（gs_gl_hw_backend.h 中前向声明的 GSGlClutCache 完整定义）
// -----------------------------------------------------------------------------
struct GSGlClutCache
{
    std::array<uint32_t, 256u> rgba256{};
    GSTransferCommand activeTransfer{};
    GSGlPageSet activeTransferDstPages{};
    bool transferActive = false;
    GSGlStateTracker stateTracker{};
    bool runtimeLossTriggered = false;

    void Reset() noexcept
    {
        rgba256.fill(0u);
        activeTransfer = GSTransferCommand{};
        activeTransferDstPages.Clear();
        transferActive = false;
        stateTracker.InvalidateAll();
        runtimeLossTriggered = false;
    }

    // 直接从 hostVram_ 解码 256 项 RGBA8 CLUT（不假设 GSCpuBackend 暴露私有 m_clut）
    void DecodeFromHostVram(const uint8_t *hostVram,
                            uint32_t vramSize,
                            const GSTex0Reg &tex0,
                            const GSTexClutReg &texclut) noexcept
    {
        if (hostVram == nullptr || vramSize < kGsVramSizeBytes)
        {
            return;
        }
        const uint32_t entryCount = (tex0.psm == GS_PSM_T4 || tex0.psm == GS_PSM_T4HL || tex0.psm == GS_PSM_T4HH)
                                        ? 16u
                                        : 256u;
        const uint32_t baseBytes = (tex0.cbp * 256u) & (kGsVramSizeBytes - 1u);
        const uint32_t csaOffset = static_cast<uint32_t>(tex0.csa) * 16u;
        const uint32_t stridePx = std::max<uint32_t>(1u, texclut.cbw) * 64u;

        for (uint32_t i = 0u; i < entryCount; ++i)
        {
            const uint32_t dstIdx = (csaOffset + i) & 0xFFu;
            uint32_t x = 0u;
            uint32_t y = 0u;
            if (tex0.csm == 0u)
            {
                // CSM1: 16x16（T8）或 8x2（T4）布局
                x = (entryCount == 16u) ? (i & 7u) : (i & 15u);
                y = (entryCount == 16u) ? (i >> 3u) : (i >> 4u);
            }
            else
            {
                // CSM2: 线性偏移 (cou*16 + i, cov)
                x = static_cast<uint32_t>(texclut.cou) * 16u + i;
                y = static_cast<uint32_t>(texclut.cov);
            }

            if (tex0.cpsm == GS_PSM_CT32)
            {
                const uint32_t off = (baseBytes + (y * stridePx + x) * 4u) & (kGsVramSizeBytes - 1u);
                uint32_t val = 0u;
                std::memcpy(&val, hostVram + off, 4u);
                rgba256[dstIdx] = val;
            }
            else
            {
                // CT16 / CT16S
                const uint32_t off = (baseBytes + (y * stridePx + x) * 2u) & (kGsVramSizeBytes - 1u);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram + off, 2u);
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
        }
    }
};

namespace
{
GSGlPageSet ComputeFallbackTargetPages(const GSPrimitiveBatch &batch) noexcept
{
    const GSContext &ctx = batch.state.context;
    const uint32_t x0 = ctx.scissor.x0;
    const uint32_t y0 = ctx.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(ctx.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(ctx.scissor.y1) + 1u;
    return ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                 std::max(1u, ctx.frame.fbw),
                                 ctx.frame.psm,
                                 x0,
                                 y0,
                                 x1,
                                 y1);
}

GSGlPageSet ComputeClutSourcePages(const GSTex0Reg &tex0) noexcept
{
    GSGlPageSet pages;
    const uint32_t basePage = (tex0.cbp >> 5u) & (kGsTotalPages - 1u);
    pages.Set(basePage);
    if (tex0.csm != 0u)
    {
        pages.Set((basePage + 1u) & (kGsTotalPages - 1u));
    }
    return pages;
}

float ComputeZScaleForPsm(uint8_t zpsm) noexcept
{
    switch (zpsm)
    {
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return 1.0f / 65535.0f;
    case GS_PSM_Z24:
        return 1.0f / 16777215.0f;
    case GS_PSM_Z32:
    default:
        return 1.0f / 4294967295.0f;
    }
}
} // namespace

// -----------------------------------------------------------------------------
// 构造 / 析构
// -----------------------------------------------------------------------------
GSGlHwBackend::GSGlHwBackend()
    : GSGlHwBackend(LoadGSGlConfigFromEnv())
{
}

GSGlHwBackend::GSGlHwBackend(const GSGlConfig &config)
    : cpu_(std::make_unique<GSCpuBackend>()),
      cfg_(config)
{
}

GSGlHwBackend::~GSGlHwBackend()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 销毁顺序：先标记停止硬件并排空队列，再按反向依赖依次释放 GL 子系统，绝不在持锁时 join 外部线程
    glReady_ = false;
    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
    pending_.reset();
}

// -----------------------------------------------------------------------------
// 1. Initialize
// -----------------------------------------------------------------------------
void GSGlHwBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    hostVram_ = vram;
    vramSize_ = vramSize;
    glReady_ = false;
    deviceLost_ = false;
    activeGlVersionPacked_ = 0u;
    activePathMode_ = GSGlPathMode::CpuFallback;
    texCacheEpoch_ = 1u;
    vramWriteEpoch_ = 1u;
    presentFrameCounter_ = 0u;
    diag_ = GSGlDiagnosticsSnapshot{};

    if (!cpu_)
    {
        cpu_ = std::make_unique<GSCpuBackend>();
    }
    cpu_->Initialize(vram, vramSize);

    // 清理可能存在的旧 GL 子系统实例，不留半初始化对象
    if (shaders_) { shaders_->Shutdown(); shaders_.reset(); }
    if (ring_) { ring_->Shutdown(); ring_.reset(); }
    if (vram_) { vram_->Shutdown(); vram_.reset(); }
    if (ctx_) { ctx_->Shutdown(); ctx_.reset(); }
    clut_.reset();
    pending_.reset();

    if (hostVram_ == nullptr || vramSize_ < kGsVramSizeBytes)
    {
        OnDeviceLostLocked("invalid host VRAM buffer");
        return;
    }

    ctx_ = std::make_unique<GSGlDevice>();
    if (!ctx_->Initialize(cfg_))
    {
        OnDeviceLostLocked("GSGlDevice::Initialize failed");
        return;
    }

    vram_ = std::make_unique<GSGlVram>();
    if (!vram_->Initialize(*ctx_, cfg_, hostVram_, vramSize_))
    {
        OnDeviceLostLocked("GSGlVram::Initialize failed");
        return;
    }

    ring_ = std::make_unique<GSGlRingBuffer>();
    if (!ring_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlRingBuffer::Initialize failed");
        return;
    }

    shaders_ = std::make_unique<GSGlShaders>();
    if (!shaders_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlShaders::Initialize failed");
        return;
    }

    clut_ = std::make_unique<GSGlClutCache>();
    clut_->Reset();

    pending_ = std::make_unique<GSGlBatchQueue>();
    pending_->maxVertices = cfg_.maxBatchVertices;
    pending_->vertices.reserve(std::min<uint32_t>(cfg_.maxBatchVertices, 4096u));

    glReady_ = true;
    deviceLost_ = false;
    activeGlVersionPacked_ = ctx_->Caps().PackedVersion();
    activePathMode_ = (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore && shaders_->HasImageStoreProgram())
                          ? GSGlPathMode::Image43
                          : GSGlPathMode::Fbo33;
}

// -----------------------------------------------------------------------------
// 2. Reset
// -----------------------------------------------------------------------------
void GSGlHwBackend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        pending_->ResetQueue();
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->Reset();
            ring_->Reset();
            shaders_->InvalidateUniformCache();
            clut_->Reset();
        }
        else
        {
            OnDeviceLostLocked("Reset MakeCurrent failed");
        }
    }

    // 粘性 deviceLost_ 不因 Reset() 复活；始终同步重置 CPU 回退后端
    ++texCacheEpoch_;
    ++vramWriteEpoch_;
    presentFrameCounter_ = 0u;
    cpu_->Reset();
}

// -----------------------------------------------------------------------------
// 3. Submit
// -----------------------------------------------------------------------------
void GSGlHwBackend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 回退委托规则：未就绪或设备已粘性丢失 -> 直接透传 cpu_
    if (IsFallbackOnlyLocked())
    {
        cpu_->Submit(batch);
        return;
    }

    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_);
    if (!eval.accepted)
    {
        if (eval.rejectReason == GSGlRejectReason::CulledByScissor)
        {
            if (cfg_.enableDiagnostics)
            {
                ++pending_->stats.culledPrims;
                ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
            }
            return;
        }

        // 不支持的图元/状态：先冲刷已累积的 GL 批次，仅拉回受影响目标页，再保序回退 cpu_
        if (cfg_.enableDiagnostics)
        {
            ++diag_.cpuFallbackPrims;
            ++pending_->stats.fallbackBatches;
            ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
        }

        if (pending_->active)
        {
            FlushPendingLocked();
            if (IsFallbackOnlyLocked())
            {
                cpu_->Submit(batch);
                return;
            }
        }

        const GSGlPageSet fallbackPages = ComputeFallbackTargetPages(batch);
        if (vram_->HasGpuDirtyOverlap(fallbackPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(fallbackPages);
            }
            else
            {
                OnDeviceLostLocked("Submit fallback PullGpuPagesToHost MakeCurrent failed");
            }
        }

        cpu_->Submit(batch);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(fallbackPages);
            ++vramWriteEpoch_;
        }
        return;
    }

    // 准入放行：检查是否可并入当前同态批次（硬件 FBO 路径不因 bbox 重叠拆批）
    if (!pending_->CanAppend(eval, vram_->ActiveWriteMode()))
    {
        if (cfg_.enableDiagnostics && pending_->active)
        {
            if (pending_->key != eval.key)
            {
                ++pending_->stats.stateChangeFlushes;
            }
            else if (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore)
            {
                ++pending_->stats.softConflictSplits;
            }
        }
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->Submit(batch);
            return;
        }
    }

    pending_->Append(eval);
    if (cfg_.enableDiagnostics)
    {
        ++diag_.gpuAcceptedPrims;
    }
}

// -----------------------------------------------------------------------------
// 4. LoadClut
// -----------------------------------------------------------------------------
void GSGlHwBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->LoadClut(tex0, texclut);
        return;
    }

    const GSGlPageSet clutSrcPages = ComputeClutSourcePages(tex0);
    // 若当前待提交批启用了纹理采样，或 CLUT 源页存在 GPU 未回写脏页，先排空批次
    if (pending_->active && (pending_->key.tme != 0u || pending_->touchedPages.Intersects(clutSrcPages)))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(clutSrcPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(clutSrcPages);
        }
        else
        {
            OnDeviceLostLocked("LoadClut PullGpuPagesToHost MakeCurrent failed");
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    // 更新 CPU 权威 CLUT 并解码至 GL 256x1 RGBA8 槽（递增 clutEpoch_，不重解码 R8 索引纹理）
    cpu_->LoadClut(tex0, texclut);
    clut_->DecodeFromHostVram(hostVram_, vramSize_, tex0, texclut);
    vram_->UpdateClut(tex0, texclut, clut_->rgba256.data());
}

// -----------------------------------------------------------------------------
// 5. BeginTransfer
// -----------------------------------------------------------------------------
void GSGlHwBackend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->BeginTransfer(command);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->BeginTransfer(command);
            return;
        }
    }

    const uint32_t w = command.trxreg.rrw;
    const uint32_t h = command.trxreg.rrh;

    // 方向 1=Local->Host, 2=Local->Local 需要先确保源页已从 GPU 同步回 hostVram_
    if ((command.direction == 1u || command.direction == 2u) && w > 0u && h > 0u)
    {
        const GSGlPageSet srcPages = ComputeGsPagesForRect(
            command.bitbltbuf.sbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.sbw),
            command.bitbltbuf.spsm,
            command.trxpos.ssax,
            command.trxpos.ssay,
            static_cast<uint32_t>(command.trxpos.ssax) + w,
            static_cast<uint32_t>(command.trxpos.ssay) + h);

        if (vram_->HasGpuDirtyOverlap(srcPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(srcPages);
            }
            else
            {
                OnDeviceLostLocked("BeginTransfer PullGpuPagesToHost MakeCurrent failed");
                cpu_->BeginTransfer(command);
                return;
            }
        }
    }

    // 方向 0=Host->Local, 2=Local->Local 登记目标页区间
    GSGlPageSet dstPages{};
    if ((command.direction == 0u || command.direction == 2u) && w > 0u && h > 0u)
    {
        dstPages = ComputeGsPagesForRect(
            command.bitbltbuf.dbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.dbw),
            command.bitbltbuf.dpsm,
            command.trxpos.dsax,
            command.trxpos.dsay,
            static_cast<uint32_t>(command.trxpos.dsax) + w,
            static_cast<uint32_t>(command.trxpos.dsay) + h);
    }

    clut_->activeTransfer = command;
    clut_->activeTransferDstPages = dstPages;
    clut_->transferActive = (command.direction == 0u);

    // 委托 CPU 后端执行精确传输簿记与 Local->Local/Local->Host 队列维护
    cpu_->BeginTransfer(command);

    if (command.direction == 2u && dstPages.Any())
    {
        vram_->MarkHostDirtyPages(dstPages);
        ++vramWriteEpoch_;
    }
}

// -----------------------------------------------------------------------------
// 6. UploadImage
// -----------------------------------------------------------------------------
void GSGlHwBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->UploadImage(data, sizeBytes);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->UploadImage(data, sizeBytes);
            return;
        }
    }

    // 由 cpu_->UploadImage 按 PS2 格式精确写入 hostVram_，避免整块 4 MiB 冗余拷贝
    cpu_->UploadImage(data, sizeBytes);

    if (clut_->transferActive && clut_->activeTransferDstPages.Any())
    {
        vram_->MarkHostDirtyPages(clut_->activeTransferDstPages);
    }
    else
    {
        vram_->MarkHostDirtyAll();
    }
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 7. Flush
// -----------------------------------------------------------------------------
void GSGlHwBackend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
            {
                // 仅推进命令队列，严禁在 Flush() 热路径调用 glFinish()
                ctx_->Procs().Flush();
            }
            else if (!guard.IsBound())
            {
                OnDeviceLostLocked("Flush MakeCurrent failed");
            }
        }
    }

    cpu_->Flush();
}

// -----------------------------------------------------------------------------
// 8. TextureFlush
// -----------------------------------------------------------------------------
void GSGlHwBackend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // TEXFLUSH 绝不当 no-op：先排空待批，再推进纹理 epoch 强制后续采样同步写后读
        if (pending_->active)
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked())
        {
            ++texCacheEpoch_;
            vram_->OnTextureFlush();
        }
    }

    cpu_->TextureFlush();
}

// -----------------------------------------------------------------------------
// 9. Sync
// -----------------------------------------------------------------------------
void GSGlHwBackend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    // 按 GSSyncReason 分级等待/排空：Presentation 不触发整块 4 MiB 回拷；
    // LocalToHost / DebugReadback / Finish / Reset 通过 per-RT fence resolve 脏页，不引入忙等自旋。
    if (reason == GSSyncReason::Presentation)
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
        {
            ctx_->Procs().Flush();
        }
    }
    else
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullAllGpuDirtyToHost();
        }
        else
        {
            OnDeviceLostLocked("Sync PullAllGpuDirtyToHost MakeCurrent failed");
        }
    }

    cpu_->Sync(reason);
}

// -----------------------------------------------------------------------------
// 私有辅助：粘性状态判断、批提交冲刷、设备丢失清理、诊断输出
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsFallbackOnlyLocked() const noexcept
{
    return !glReady_ || deviceLost_ || !ctx_ || !ctx_->IsReady() || !vram_ || !ring_ || !shaders_ || !pending_;
}

void GSGlHwBackend::OnDeviceLostLocked(const char *reason) noexcept
{
    deviceLost_ = true;
    glReady_ = false;
    activePathMode_ = GSGlPathMode::CpuFallback;
    activeGlVersionPacked_ = 0u;

    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (ctx_)
    {
        ctx_->MarkDeviceLost(reason);
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
}

void GSGlHwBackend::FlushPendingLocked() const
{
    if (IsFallbackOnlyLocked() || !pending_->active || pending_->vertices.empty())
    {
        return;
    }

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=runtime_loss
    if (cfg_.failTest == GSGlFailTest::RuntimeLoss && clut_ && !clut_->runtimeLossTriggered)
    {
        clut_->runtimeLossTriggered = true;
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("PS2X_GL_FAIL_TEST=runtime_loss");
        return;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("FlushPending MakeCurrent failed");
        return;
    }

    // B8：复用外部上下文时，外部随时会改写 Program/VAO/VBO/Viewport/Scissor/Blend/ColorMask/纹理绑定
    if (ctx_->Caps().adoptedExistingContext)
    {
        clut_->stateTracker.InvalidateAll();
        shaders_->InvalidateUniformCache();
        vram_->UnbindTextureAndImageSlots();
    }

    const GSGlBatchKey &k = pending_->key;
    const GSFrameReg frameReg{k.fbp, k.fbw, k.fpsm, k.fbmsk};
    const uint32_t minHeight = std::max<uint32_t>(static_cast<uint32_t>(k.scissorY1) + 1u, pending_->batchBbox.y1);

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(frameReg, minHeight);
    if (rt == nullptr)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("AcquireRenderTarget failed");
        return;
    }

    const GSZbufReg zbufReg{k.zbp, k.zpsm, k.zmask != 0u};
    const GSZbufReg *zbufPtr = (cfg_.enableDepthTest && k.zte != 0u) ? &zbufReg : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindRenderTargetForDraw failed");
        return;
    }

    GSGlResolvedTexture resolvedTex{};
    if (k.tme != 0u)
    {
        GSTex0Reg tex0{};
        tex0.tbp0 = k.tbp0;
        tex0.tbw = k.tbw;
        tex0.psm = k.tpsm;
        tex0.tw = k.tw;
        tex0.th = k.th;
        tex0.tcc = k.tcc;
        tex0.tfx = k.tfx;
        tex0.cbp = k.cbp;
        tex0.cpsm = k.cpsm;
        tex0.csm = k.csm;
        tex0.csa = k.csa;

        const GSTexaReg texa{k.ta0, k.aem != 0u, k.ta1};
        if (!vram_->ResolveAndBindTexture(tex0, texa, k.linearFilter != 0u, rt, resolvedTex))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ResolveAndBindTexture failed");
            return;
        }
    }

    // 1) 上传批顶点至环形 VBO（溢出时显式转入独立 drawSpillVbo_，绝不越界回绕）
    const uint32_t vertCount = static_cast<uint32_t>(pending_->vertices.size());
    GSGlRingSlice slice{};
    GSGlRingAllocStatus allocStatus =
        ring_->UploadVertices(pending_->vertices.data(), vertCount, GSGlRingBuffer::kMinAlignment, slice);
    if (allocStatus == GSGlRingAllocStatus::Overflow)
    {
        if (cfg_.enableDiagnostics)
        {
            ++pending_->stats.ringOverflows;
        }
        allocStatus = ring_->UploadSpill(GSGlRingPurpose::Draw,
                                         pending_->vertices.data(),
                                         vertCount * static_cast<uint32_t>(sizeof(GSGlVertex)),
                                         slice);
    }
    if (allocStatus != GSGlRingAllocStatus::Ok)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("RingBuffer upload failed");
        return;
    }

    // 2) 设置批级 uniform（参数级去重）
    const GSGlDecodedClamp clampDec = DecodeGsClampReg(k.clamp);
    GSGlBatchUniformParams u{};
    u.rtWidth = static_cast<float>(rt->width);
    u.rtHeight = static_cast<float>(rt->height);
    // A2：xyoffset 12.4 定点 -> 像素（/16），由 VS 对顶点做减号扣减；与 CPU 后端同口径。
    u.xyOffsetX = static_cast<float>(k.xyOffX) * (1.0f / 16.0f);
    u.xyOffsetY = static_cast<float>(k.xyOffY) * (1.0f / 16.0f);
    u.fst = k.fst;
    u.tme = k.tme;
    u.texPathKind = static_cast<uint32_t>(resolvedTex.pathKind);
    u.filterLinear = k.linearFilter;
    u.tfx = k.tfx;
    u.tcc = k.tcc;
    u.wms = clampDec.wms;
    u.wmt = clampDec.wmt;
    u.ate = k.ate;
    u.atst = k.atst;
    u.aref = k.aref;
    u.afail = k.afail;
    u.fge = k.fge;
    u.colclamp = (k.colclamp != 0ull) ? 1u : 0u;
    u.enableDepth = (cfg_.enableDepthTest && k.zte != 0u) ? 1u : 0u;
    u.alphaScale2x = (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha)
                         ? 1u
                         : 0u;
    u.fogR = static_cast<float>(k.fogR) * (1.0f / 255.0f);
    u.fogG = static_cast<float>(k.fogG) * (1.0f / 255.0f);
    u.fogB = static_cast<float>(k.fogB) * (1.0f / 255.0f);
    u.zScale = ComputeZScaleForPsm(k.zpsm);
    u.fbpBlocks = k.fbp * 32u;
    u.fbwUnits = k.fbw;
    u.fpsm = k.fpsm;
    u.clutCsaOffset = (static_cast<uint32_t>(k.csa) * 16u) & 0xFFu;

    const GSGlWriteMode writeMode = vram_->ActiveWriteMode();
    if (writeMode == GSGlWriteMode::ImageStore)
    {
        if (!vram_->BindVramForImageStore(0u))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindVramForImageStore failed");
            return;
        }
    }

    if (!shaders_->BindAndApplyUniforms(clut_->stateTracker, writeMode, u))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindAndApplyUniforms failed");
        return;
    }

    // 3) 参数级去重应用固定管线状态并提交单次 DrawArrays
    const GSGlProcs &gl = ctx_->Procs();
    const GSGlInt scX = static_cast<GSGlInt>(k.scissorX0);
    const GSGlInt scY = static_cast<GSGlInt>(k.scissorY0);
    const GSGlSizei scW = static_cast<GSGlSizei>(k.scissorX1 >= k.scissorX0 ? (k.scissorX1 - k.scissorX0 + 1u) : 0u);
    const GSGlSizei scH = static_cast<GSGlSizei>(k.scissorY1 >= k.scissorY0 ? (k.scissorY1 - k.scissorY0 + 1u) : 0u);

    clut_->stateTracker.SetViewport(gl, 0, 0, static_cast<GSGlSizei>(rt->width), static_cast<GSGlSizei>(rt->height));
    clut_->stateTracker.SetScissor(gl, true, scX, scY, scW, scH);
    clut_->stateTracker.SetCullDisabled(gl);
    clut_->stateTracker.SetColorMask(gl, pending_->colorMaskBits);
    clut_->stateTracker.SetBlend(gl, pending_->blend);
    if (!cfg_.enableDepthTest || k.zte == 0u)
    {
        clut_->stateTracker.SetDepthDisabled(gl);
    }

    ring_->BindForVertexDraw(slice.vbo, slice.byteOffset);
    gl.DrawArrays(gs_gl_const::kTriangles, 0, static_cast<GSGlSizei>(vertCount));

    ring_->FenceCurrentSegment();
    vram_->MarkRtDirtyRect(*rt,
                           pending_->batchBbox.x0,
                           pending_->batchBbox.y0,
                           pending_->batchBbox.x1,
                           pending_->batchBbox.y1);

    if (cfg_.enableDiagnostics)
    {
        ++diag_.batchesSubmitted;
        diag_.totalVerticesSubmitted += vertCount;
        ++pending_->stats.batchesFlushed;
        pending_->stats.primsMerged += pending_->primCount;
    }

    // B8：离开作用域前，adopted 外部上下文归零绑定防反污染
    if (ctx_->Caps().adoptedExistingContext)
    {
        vram_->UnbindTextureAndImageSlots();
        gl.BindFramebuffer(gs_gl_const::kFramebuffer, 0u);
        gl.BindVertexArray(0u);
        gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
        gl.UseProgram(0u);
        clut_->stateTracker.InvalidateAll();
    }

    pending_->ResetQueue();
}

void GSGlHwBackend::MaybeEmitDiagnosticsLocked() const
{
    if (!cfg_.enableDiagnostics || cfg_.diagnosticsIntervalFrames == 0u)
    {
        return;
    }
    if ((presentFrameCounter_ % cfg_.diagnosticsIntervalFrames) != 0u)
    {
        return;
    }
    const double avgBatch = (diag_.batchesSubmitted > 0u)
                                ? (static_cast<double>(pending_->stats.primsMerged) /
                                   static_cast<double>(diag_.batchesSubmitted))
                                : 0.0;
    std::fprintf(stderr,
                 "[GS-GL] Frame=%llu | GL=%u | GPUPrims=%llu | FallbackPrims=%llu | Batches=%llu | AvgBatch=%.2f | "
                 "RingOverflows=%llu | PboReadbacks=%llu | PboWaits=%llu\n",
                 static_cast<unsigned long long>(presentFrameCounter_),
                 activeGlVersionPacked_,
                 static_cast<unsigned long long>(diag_.gpuAcceptedPrims),
                 static_cast<unsigned long long>(diag_.cpuFallbackPrims),
                 static_cast<unsigned long long>(diag_.batchesSubmitted),
                 avgBatch,
                 static_cast<unsigned long long>(pending_->stats.ringOverflows),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboReadbacks : 0u),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboSyncWaits : 0u));
}

#include <chrono>

namespace
{
struct GSGlDisplayRect
{
    GSFrameReg source{};
    uint32_t displayFbp = 0u;
    uint32_t width = 640u;
    uint32_t height = 448u;
    bool usedPreferred = false;
};

void DecodeDisplayRegDims(uint64_t displayReg, uint32_t fallbackW, uint32_t &outW, uint32_t &outH) noexcept
{
    const uint32_t magh = static_cast<uint32_t>((displayReg >> 23u) & 0xFull) + 1u;
    const uint32_t magv = static_cast<uint32_t>((displayReg >> 27u) & 0x3ull) + 1u;
    const uint32_t dw = static_cast<uint32_t>((displayReg >> 32u) & 0xFFFull) + 1u;
    const uint32_t dh = static_cast<uint32_t>((displayReg >> 44u) & 0x7FFull) + 1u;

    uint32_t w = (magh > 0u) ? (dw / magh) : 0u;
    uint32_t h = (magv > 0u) ? (dh / magv) : 0u;
    if (w < 64u || w > 1280u)
    {
        w = std::clamp(fallbackW, 64u, 1280u);
    }
    if (h < 64u || h > 1024u)
    {
        h = 448u;
    }
    outW = w;
    outH = h;
}

GSFrameReg DecodeDispfbReg(uint64_t dispfb) noexcept
{
    GSFrameReg f{};
    f.fbp = static_cast<uint32_t>(dispfb & 0x1FFull);
    f.fbw = static_cast<uint32_t>((dispfb >> 9u) & 0x3Full);
    f.psm = static_cast<uint8_t>((dispfb >> 15u) & 0x1Full);
    f.fbmsk = 0u;
    if (f.fbw == 0u)
    {
        f.fbw = 10u; // 640px 保底步长
    }
    return f;
}

GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

std::string ReadEnvLower(const char *name)
{
    std::string raw;
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
    {
        raw.assign(buf);
        std::free(buf);
    }
#else
    if (const char *v = std::getenv(name); v != nullptr)
    {
        raw.assign(v);
    }
#endif
    for (char &c : raw)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return raw;
}
} // namespace

// -----------------------------------------------------------------------------
// 10. Present
// -----------------------------------------------------------------------------
PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame result = [&]() -> PresentationFrame
    {
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区完全在 CPU 侧（无 GPU 脏页）-> 释放全部在途 PBO fence 防泄漏，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->DiscardPendingPresentReadbacks();
            }
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：显示区同时存在 GPU 渲染与 CPU 回退图元，或关闭了 PBO 读回 ->
    // 仅拉回显示矩形相交页到 hostVram_（不拉整块 4 MiB），再由 cpu_ 产出混合后完整画面
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 仅异步读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    bool crossSourceDiscarded = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        // RT 不可用或尺寸小于显示矩形：退回 Path B 避免静默裁剪导致与 CPU 帧几何失配
        if (rt == nullptr || rt->width < disp.width || rt->height < disp.height)
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割同源旧槽（同时检测跨源弃槽），再按当前请求 fbp 提交本帧异步 PBO ReadPixels
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH,
                                                     frame.pixels, &crossSourceDiscarded);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 阻塞模式（默认）：未收割时阻塞等待本帧槽；非阻塞 + 跨源切换按开关决定是否阻塞收割新源首帧
        const bool needBlockingHarvest =
            !harvested && submitted &&
            (!cfg_.pboNonBlocking || (crossSourceDiscarded && cfg_.pboCrossSourceBlockingHarvest));
        if (needBlockingHarvest)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
        }

        if (harvested && outW == disp.width && outH == disp.height)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
        else
        {
            harvested = false;
        }
    }

    // frameWall 时间戳严格打在 pull/收割完成之后（对照 R2-27）
    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 阻塞模式失败、跨源切帧未收割或非阻塞首帧落空：拉回显示区脏页并由 cpu_->Present 产出，
    // 同时回填权威 sourceFbp/displayFbp/usedPreferred，彻底杜绝 B7 f2_fbp=0 错源。
    if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    PresentationFrame cpuFrame = cpu_->Present(request);
    cpuFrame.sourceFbp = disp.source.fbp;
    cpuFrame.displayFbp = disp.displayFbp;
    cpuFrame.usedPreferred = disp.usedPreferred;
    return cpuFrame;
    }(); // 释放 mtx_ 后再触发录像/截图，且收敛全部出口

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}

// -----------------------------------------------------------------------------
// 11. ClearFramebuffer
// -----------------------------------------------------------------------------
bool GSGlHwBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    // 先排空待批，严格保持 Clear 与前后图元的顺序语义
    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const uint32_t x0 = context.scissor.x0;
    const uint32_t y0 = context.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(context.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(context.scissor.y1) + 1u;
    if (x1 <= x0 || y1 <= y0)
    {
        return true;
    }

    const GSGlPageSet clearPages = ComputeGsPagesForRect(context.frame.fbp * 32u,
                                                         std::max(1u, context.frame.fbw),
                                                         context.frame.psm,
                                                         x0,
                                                         y0,
                                                         x1,
                                                         y1);

    const bool hwClearSupported =
        (context.frame.psm == GS_PSM_CT32 || context.frame.psm == GS_PSM_CT24) &&
        (context.frame.fbmsk == 0u);

    if (!hwClearSupported)
    {
        if (vram_->HasGpuDirtyOverlap(clearPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(clearPages);
            }
            else
            {
                OnDeviceLostLocked("ClearFramebuffer fallback MakeCurrent failed");
            }
        }
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(clearPages);
            ++vramWriteEpoch_;
        }
        return ok;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        OnDeviceLostLocked("ClearFramebuffer MakeCurrent failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(context.frame, y1);
    if (rt == nullptr)
    {
        vram_->PullGpuPagesToHost(clearPages);
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        vram_->MarkHostDirtyPages(clearPages);
        ++vramWriteEpoch_;
        return ok;
    }

    // 深度清理由 ZBP 拥有：若启用了硬件深度，则按 context.zbuf.zbp 绑定对应深度纹理一并清零
    const GSZbufReg *zbufPtr = cfg_.enableDepthTest ? &context.zbuf : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        OnDeviceLostLocked("ClearFramebuffer BindRenderTargetForDraw failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const GSGlProcs &gl = ctx_->Procs();
    const float r = static_cast<float>(rgba & 0xFFu) * (1.0f / 255.0f);
    const float g = static_cast<float>((rgba >> 8u) & 0xFFu) * (1.0f / 255.0f);
    const float b = static_cast<float>((rgba >> 16u) & 0xFFu) * (1.0f / 255.0f);
    const float a = static_cast<float>((rgba >> 24u) & 0xFFu) * (1.0f / 255.0f);

    gl.Enable(gs_gl_const::kScissorTest);
    gl.Scissor(static_cast<GSGlInt>(x0),
               static_cast<GSGlInt>(y0),
               static_cast<GSGlSizei>(x1 - x0),
               static_cast<GSGlSizei>(y1 - y0));
    gl.ColorMask(1u, 1u, 1u, (context.frame.psm == GS_PSM_CT32) ? 1u : 0u);
    gl.ClearColor(r, g, b, a);

    GSGlBitfield clearMask = gs_gl_const::kColorBufferBit;
    if (zbufPtr != nullptr)
    {
        gl.DepthMask(1u);
        clearMask |= gs_gl_const::kDepthBufferBit;
    }
    gl.Clear(clearMask);

    // 失效参数级状态跟踪器，避免后续 Draw 沿用 Clear 的 scissor/colorMask
    clut_->stateTracker.InvalidateAll();
    vram_->MarkRtDirtyRect(*rt, x0, y0, x1, y1);
    return true;
}

// -----------------------------------------------------------------------------
// 12. ConsumeLocalToHostBytes
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked() && pending_->active)
    {
        FlushPendingLocked();
    }
    // BeginTransfer(direction==1) 已按精确源页集拉回 hostVram_，此处由 cpu_ 消费字节队列
    return cpu_->ConsumeLocalToHostBytes(dst, maxBytes);
}

// -----------------------------------------------------------------------------
// 13. ReadVram (const)
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // round6 R6-1：ReadVram/WriteVram 的 base 契约与 CPU 一致 = GSMem 块单位（256B/块），
        // 直传 ComputeGsPagesForRect（其第一参数即 block 基址，basePage=base>>5）；不再 ×32u。
        // fbp/zbp 属页单位，进入本函数前已由调用侧按帧缓冲寄存器换算。
        const GSGlPageSet pixelPage = ComputeGsPagesForRect(
            base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

        if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(pixelPage))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                // 经 per-RT fence + staging PBO 仅 resolve 命中页至 hostVram_
                vram_->PullGpuPagesToHost(pixelPage);
            }
            else
            {
                const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ReadVram PullGpuPagesToHost MakeCurrent failed");
            }
        }
    }

    return cpu_->ReadVram(psm, base, bw, x, y);
}

// -----------------------------------------------------------------------------
// 14. WriteVram
// -----------------------------------------------------------------------------
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    // round6 R6-1：base 为 GSMem 块单位（与 CPU WriteVramUnlocked 直传一致），直传页集计算；
    // 不再 ×32u（fbp/zbp 页单位换算只在帧缓冲/深度寄存器进页集路径做）。
    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(pixelPage))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(pixelPage);
        }
        else
        {
            OnDeviceLostLocked("WriteVram PullGpuPagesToHost MakeCurrent failed");
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    cpu_->WriteVram(psm, base, bw, x, y, value);
    // 严格按精确单页标脏，绝不整行/整帧标脏
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 15. SnapshotVram (const)
// -----------------------------------------------------------------------------
void GSGlHwBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 与 Present 仅局部读回显示矩形不同，SnapshotVram 要求完整 4 MiB VRAM 一致：
    // 先冲刷待批，再将所有含 GPU 脏页的 RT 经 fence resolve 回 hostVram_。
    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullAllGpuDirtyToHost();
            }
        }
    }

    cpu_->SnapshotVram(out);
}

// -----------------------------------------------------------------------------
// 16. GetTransferSnapshot (const)
// -----------------------------------------------------------------------------
GSTransferSnapshot GSGlHwBackend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_->GetTransferSnapshot();
}

// -----------------------------------------------------------------------------
// 非虚公有辅助方法
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsHardwareActive() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return !IsFallbackOnlyLocked();
}

bool GSGlHwBackend::IsDeviceLost() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return deviceLost_;
}

uint32_t GSGlHwBackend::GetActiveGlVersionPacked() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activeGlVersionPacked_;
}

GSGlPathMode GSGlHwBackend::GetActivePathMode() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activePathMode_;
}

const GSGlConfig &GSGlHwBackend::GetConfig() const noexcept
{
    return cfg_;
}

GSGlDiagnosticsSnapshot GSGlHwBackend::GetDiagnosticsSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    GSGlDiagnosticsSnapshot snap = diag_;
    if (vram_)
    {
        const GSGlVramStats &vs = vram_->Stats();
        snap.pboReadbackCount = vs.pboReadbacks;
        snap.pboSyncWaitCount = vs.pboSyncWaits;
        snap.vramUploadBytes = vs.hostToGpuBytes;
        snap.vramReadbackBytes = vs.gpuToHostBytes;
    }
    return snap;
}

void GSGlHwBackend::ResetDiagnostics()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    diag_ = GSGlDiagnosticsSnapshot{};
    if (vram_)
    {
        vram_->ResetStats();
    }
    if (ring_)
    {
        ring_->ResetStats();
    }
    if (pending_)
    {
        pending_->stats = GSGlBatchStats{};
    }
}

void GSGlHwBackend::SetCpuRasterThreads(uint32_t threads)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 若仓库 GSCpuBackend 暴露线程数设置接口，在此透传；默认保持无副作用安全调用
    (void)threads;
}

void GSGlHwBackend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    // 本后端经 GSPresentationRequest 取得显示源帧，不持有 GSRegisters 指针；
    // 保留与 CPU/DX11 后端一致的前端绑定入口，当前无额外副作用。
    (void)regs;
}

// -----------------------------------------------------------------------------
// 工厂入口：env PS2X_GS_BACKEND=cpu|dx11|gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）
// 默认 OFF（未设置时返回 GSCpuBackend）；GL 初始化失败时 GSGlHwBackend 内部粘性回退 cpu_
// -----------------------------------------------------------------------------
bool ShouldSelectGSGlHwBackendFromEnv()
{
    const std::string backend = ReadEnvLower("PS2X_GS_BACKEND");
    if (!backend.empty())
    {
        return (backend == "gl" || backend == "opengl");
    }
    const std::string alias1 = ReadEnvLower("PS2X_GS_GL");
    if (alias1 == "1" || alias1 == "true" || alias1 == "on")
    {
        return true;
    }
    const std::string alias2 = ReadEnvLower("PS2X_GL");
    if (alias2 == "1" || alias2 == "true" || alias2 == "on")
    {
        return true;
    }
    return false;
}

std::unique_ptr<GSRasterBackend> CreateGSGlHwBackendFromEnv()
{
    if (!ShouldSelectGSGlHwBackendFromEnv())
    {
        return std::make_unique<GSCpuBackend>();
    }
    return std::make_unique<GSGlHwBackend>(LoadGSGlConfigFromEnv());
}
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h -----
#pragma once

#include "runtime/gs/gs_backend.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/glhw/gs_gl_config.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

class GSCpuBackend;
class GSGlDevice;
struct GSGlVram;
struct GSRegisters;
class GSGlRingBuffer;
class GSGlShaders;
struct GSGlBatchQueue;
struct GSGlClutCache;

enum class GSGlRejectReason : uint8_t
{
    None = 0,
    BackendFallbackOnly,
    InvalidVertexCount,
    UnsupportedPrimType,
    UnsupportedFramePsm,
    UnsupportedFrameMask,
    UnsupportedDepthConfig,
    UnsupportedAlphaTest,
    UnsupportedDestAlphaTest,
    UnsupportedAlphaBlend,
    UnsupportedTexturePsm,
    UnsupportedTextureClampOrFilter,
    UnsupportedFogOrDitherOrScanmsk,
    CulledByScissor,
    Count
};

struct GSGlDiagnosticsSnapshot
{
    uint64_t gpuAcceptedPrims = 0u;
    uint64_t cpuFallbackPrims = 0u;
    uint64_t batchesSubmitted = 0u;
    uint64_t totalVerticesSubmitted = 0u;
    uint64_t pboReadbackCount = 0u;
    uint64_t pboSyncWaitCount = 0u;
    uint64_t vramUploadBytes = 0u;
    uint64_t vramReadbackBytes = 0u;
    std::array<uint64_t, static_cast<size_t>(GSGlRejectReason::Count)> rejectCounts{};
};

// 能力分级：GL 4.6→4.3 逐级尝试（向下兼容至 GL 3.3 Core 基线）；GLSL 430（可选）/ GLSL 330（基线）；无硬件渲染器回退 CPU
// 本头文件不暴露 <Windows.h>、<GL/gl.h>、wglCreateContextAttribsARB 或任何 glad/GLEW 外部符号。
class GSGlHwBackend final : public GSRasterBackend
{
public:
    GSGlHwBackend();
    explicit GSGlHwBackend(const GSGlConfig &config);
    ~GSGlHwBackend() override;

    GSGlHwBackend(const GSGlHwBackend &) = delete;
    GSGlHwBackend &operator=(const GSGlHwBackend &) = delete;
    GSGlHwBackend(GSGlHwBackend &&) = delete;
    GSGlHwBackend &operator=(GSGlHwBackend &&) = delete;

    // -------------------------------------------------------------------------
    // GSRasterBackend 16 个纯虚方法完整覆盖（签名与 gs_backend.h 逐字一致）
    // -------------------------------------------------------------------------
    void Initialize(uint8_t *vram, uint32_t vramSize) override;
    void Reset() override;

    void Submit(const GSPrimitiveBatch &batch) override;
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override;

    void BeginTransfer(const GSTransferCommand &command) override;
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override;

    void Flush() override;
    void TextureFlush() override;
    void Sync(GSSyncReason reason) override;
    PresentationFrame Present(const GSPresentationRequest &request) override;

    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override;
    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;
    void SnapshotVram(std::vector<uint8_t> &out) const override;
    GSTransferSnapshot GetTransferSnapshot() const override;

    // -------------------------------------------------------------------------
    // 非虚公有辅助方法（状态探测 / 诊断查询 / CPU 兜底线程配置）
    // -------------------------------------------------------------------------
    bool IsHardwareActive() const noexcept;
    bool IsDeviceLost() const noexcept;
    uint32_t GetActiveGlVersionPacked() const noexcept;
    GSGlPathMode GetActivePathMode() const noexcept;
    const GSGlConfig &GetConfig() const noexcept;
    GSGlDiagnosticsSnapshot GetDiagnosticsSnapshot() const;
    void ResetDiagnostics();
    void SetCpuRasterThreads(uint32_t threads);
    // 前端非虚绑定入口：本后端经 GSPresentationRequest 取显示源帧，不持有 GSRegisters 指针，
    // 此处保留与 CPU/DX11 后端一致的调用入口以满足前端 dynamic_cast 绑定，当前无额外副作用。
    void SetDisplayRegisters(const GSRegisters *regs) noexcept;

private:
    bool IsFallbackOnlyLocked() const noexcept;
    void FlushPendingLocked() const;
    void OnDeviceLostLocked(const char *reason) noexcept;
    void MaybeEmitDiagnosticsLocked() const;

    // 互斥锁（锁序约定：GS 外部锁 → GSGlHwBackend::mtx_ → cpu_）
    mutable std::recursive_mutex mtx_;

    // -------------------------------------------------------------------------
    // 被包裹的 CPU 软件回退后端（初始化失败 / 设备丢失 / 不支持状态时全部委托它）
    // -------------------------------------------------------------------------
    std::unique_ptr<GSCpuBackend> cpu_;

    // -------------------------------------------------------------------------
    // GL 子系统组件（不透明前向声明，隔离 WGL/GL 函数指针与平台头）
    // -------------------------------------------------------------------------
    std::unique_ptr<GSGlDevice> ctx_;              // 离屏 WGL 上下文、版本降级探测与线程绑定
    mutable std::unique_ptr<GSGlVram> vram_;        // 4 MiB TBO、FBO 池、8KB 脏页簿记、双 PBO 异步读回
    std::unique_ptr<GSGlRingBuffer> ring_;          // 16B 对齐顶点环形 VBO（GLsync 围栏保护；持久映射路径待实测默认 OFF）
    std::unique_ptr<GSGlShaders> shaders_;          // GLSL 330/430 着色器与参数级 uniform/状态去重缓存
    std::unique_ptr<GSGlClutCache> clut_;           // 256×1 RGBA8 CLUT 纹理槽与脏标
    mutable std::unique_ptr<GSGlBatchQueue> pending_; // 当前同态合批队列（完整 GSGlBatchKey + 展开顶点）

    // -------------------------------------------------------------------------
    // 粘性运行状态、VRAM 宿主指针与一次性解析配置
    // -------------------------------------------------------------------------
    GSGlConfig cfg_{};
    bool glReady_ = false;                          // 上下文 + 必需扩展 + 基线着色器全部就绪后置 true
    bool deviceLost_ = false;                       // 粘性设备丢失/失败标记，Reset() 不复活，强制留在 cpu_
    uint32_t activeGlVersionPacked_ = 0u;           // 例如 460 / 430 / 330；回退 CPU 时为 0
    GSGlPathMode activePathMode_ = GSGlPathMode::CpuFallback; // Image43 分支属未验证路径，默认 OFF

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    uint64_t texCacheEpoch_ = 0u;                   // TextureFlush() 递增，驱动 render-to-texture 写后读同步
    uint64_t vramWriteEpoch_ = 0u;
    uint64_t presentFrameCounter_ = 0u;

    // -------------------------------------------------------------------------
    // 诊断计数器（仅在 cfg_.enableDiagnostics == true 时周期输出）
    // -------------------------------------------------------------------------
    mutable GSGlDiagnosticsSnapshot diag_{};
};

// 工厂入口：env PS2X_GS_BACKEND=gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）选中本后端；
// 初始化失败时后端内部粘性回退 GSCpuBackend。
std::unique_ptr<GSRasterBackend> CreateGSGlHwBackendFromEnv();
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp -----
#include "gs_gl_shaders.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

namespace
{
constexpr GSGlEnum kGlMaxDualSourceDrawBuffers = 0x88FCu;

// -----------------------------------------------------------------------------
// 内嵌顶点着色器（GLSL 430 / 330 共用主体，由前缀决定 #version）
// 约定：
// 1) FBO 坐标系不翻转 Y，行 0 直接对应 PS2 顶行，避免 ReadPixels 逐行翻转开销。
// 2) 透视校正（FST=0）：令 wClip = 1 / q，gl_Position = vec4(ndc * wClip, wClip)，
//    平滑插值 v_uv = s/q, t/q 时由硬件自动还原 (sum(lambda*s) / sum(lambda*q))，
//    彻底避免丢弃 invW(Q) 导致的透视畸变。
// 3) 深度插值采用 double-single 拆分为 (zHi, zLo) 适配无 fp64 的 Gen7.5 管线（对照 R2-75），
//    禁止在 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
// -----------------------------------------------------------------------------
const char *kVertexShaderBody = R"GLSL(
layout(location = 0) in vec4 a_pos;      // x, y, z, q
layout(location = 1) in vec2 a_st;       // s, t (FST=0) 或 pixel u, v (FST=1)
layout(location = 2) in uvec2 a_colFog;  // x=packed RGBA8, y=fog(0..255)
layout(location = 3) in vec2 a_uvScale;  // textureWidth, textureHeight

uniform vec2 u_rtSize;
uniform vec2 u_xyOffset;
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind, w=filterLinear
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

out vec2 v_uv;
out vec4 v_color;
out float v_fog;
out vec2 v_zDS; // double-single: x=high, y=low

void main()
{
    vec2 pxPos = a_pos.xy - u_xyOffset;
    vec2 safeRt = max(u_rtSize, vec2(1.0, 1.0));
    vec2 ndcXY = (pxPos / safeRt) * 2.0 - 1.0;

    // Double-single 拆分深度，保留高位与低位残差
    float zHi = floor(a_pos.z * (1.0 / 256.0)) * 256.0;
    float zLo = a_pos.z - zHi;
    v_zDS = vec2(zHi, zLo);

    float zNorm = clamp((zHi + zLo) * u_fogAndZ.w, 0.0, 1.0);
    float ndcZ = zNorm * 2.0 - 1.0;

    float wClip = 1.0;
    if (u_texFlags.x == 0u)
    {
        // FST=0: STQ 透视校正
        float qVal = a_pos.w;
        if (abs(qVal) > 1.0e-6)
        {
            wClip = 1.0 / qVal;
            v_uv = a_st / qVal;
        }
        else
        {
            wClip = 1.0;
            v_uv = a_st;
        }
    }
    else
    {
        // FST=1: 像素 UV 坐标归一化到 [0, 1]
        vec2 safeTex = max(a_uvScale, vec2(1.0, 1.0));
        v_uv = a_st / safeTex;
    }

    gl_Position = vec4(ndcXY * wClip, ndcZ * wClip, wClip);

    uint cPacked = a_colFog.x;
    v_color = vec4(
        float(cPacked & 0xFFu),
        float((cPacked >> 8u) & 0xFFu),
        float((cPacked >> 16u) & 0xFFu),
        float((cPacked >> 24u) & 0xFFu)
    ) * (1.0 / 255.0);

    v_fog = float(a_colFog.y & 0xFFu) * (1.0 / 255.0);
}
)GLSL";

// -----------------------------------------------------------------------------
// 内嵌片元着色器公共采样/测试/TFX 函数（避免使用 linear/pass/sample/filter 等保留字）
// -----------------------------------------------------------------------------
const char *kFragmentCommonHelpers = R"GLSL(
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind(0=Direct,1=Paletted,2=Rt,3=Reinterpret), w=filterLinear
uniform uvec4 u_texFunc;  // x=tfx, y=tcc, z=wms, w=wmt
uniform uvec4 u_alphaTest;// x=ate, y=atst, z=aref, w=afail
uniform uvec4 u_miscFlags;// x=fge, y=colclamp, z=enableDepth, w=alphaScale2x
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

uniform sampler2D u_tex0;
uniform sampler2D u_clutTex;
uniform uint u_clutOffset;

in vec2 v_uv;
in vec4 v_color;
in float v_fog;
in vec2 v_zDS;

vec2 ApplyWrapMode(vec2 uvCoord, uint wmsMode, uint wmtMode)
{
    float uWrapped = (wmsMode == 0u) ? fract(uvCoord.x) : clamp(uvCoord.x, 0.0, 1.0);
    float vWrapped = (wmtMode == 0u) ? fract(uvCoord.y) : clamp(uvCoord.y, 0.0, 1.0);
    return vec2(uWrapped, vWrapped);
}

vec4 FetchPalettedTexel(ivec2 texDim, ivec2 coord)
{
    ivec2 clampedCoord = clamp(coord, ivec2(0, 0), texDim - ivec2(1, 1));
    float idxNorm = texelFetch(u_tex0, clampedCoord, 0).r;
    int rawIdx = int(clamp(floor(idxNorm * 255.0 + 0.5), 0.0, 255.0));
    // B2：按 (rawIdx + csa * 16) & 0xFF 环绕，兼容 T4/T8 多段 CLUT 与 CLD=0 仅切 CSA
    int clutIdx = (rawIdx + int(u_clutOffset)) & 255;
    return texelFetch(u_clutTex, ivec2(clutIdx, 0), 0);
}

vec4 SampleGsTexture(vec2 rawUv)
{
    vec2 wrappedUv = ApplyWrapMode(rawUv, u_texFunc.z, u_texFunc.w);
    ivec2 texDim = max(textureSize(u_tex0, 0), ivec2(1, 1));

    if (u_texFlags.z == 1u)
    {
        // 调色板路径：t0 存 R8 索引，t1 存 256x1 RGBA8 CLUT
        vec2 texelPos = wrappedUv * vec2(texDim) - vec2(0.5, 0.5);
        if (u_texFlags.w == 0u)
        {
            ivec2 nearestCoord = ivec2(floor(wrappedUv * vec2(texDim)));
            return FetchPalettedTexel(texDim, nearestCoord);
        }
        ivec2 p0 = ivec2(floor(texelPos));
        vec2 fracPart = fract(texelPos);
        vec4 c00 = FetchPalettedTexel(texDim, p0);
        vec4 c10 = FetchPalettedTexel(texDim, p0 + ivec2(1, 0));
        vec4 c01 = FetchPalettedTexel(texDim, p0 + ivec2(0, 1));
        vec4 c11 = FetchPalettedTexel(texDim, p0 + ivec2(1, 1));
        vec4 topRow = mix(c00, c10, fracPart.x);
        vec4 botRow = mix(c01, c11, fracPart.x);
        return mix(topRow, botRow, fracPart.y);
    }

    // DirectColor(0) / RenderTargetSample(2) / Reinterpret(3)
    if (u_texFlags.w == 0u)
    {
        ivec2 nearestCoord = clamp(ivec2(floor(wrappedUv * vec2(texDim))), ivec2(0, 0), texDim - ivec2(1, 1));
        return texelFetch(u_tex0, nearestCoord, 0);
    }
    return texture(u_tex0, wrappedUv);
}

vec4 ApplyTextureFunction(vec4 vertCol, vec4 texCol)
{
    uint tfxMode = u_texFunc.x;
    uint tccMode = u_texFunc.y;
    vec3 outRgb = vertCol.rgb;
    float outA = vertCol.a;

    if (tfxMode == 0u)
    {
        // MODULATE (PS2 2x 调制: 0x80 == 1.0)
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0);
        outA = (tccMode != 0u) ? (vertCol.a * texCol.a * (255.0 / 128.0)) : vertCol.a;
    }
    else if (tfxMode == 1u)
    {
        // DECAL
        outRgb = texCol.rgb;
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    else if (tfxMode == 2u)
    {
        // HIGHLIGHT
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? (vertCol.a + texCol.a) : vertCol.a;
    }
    else
    {
        // HIGHLIGHT2
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    return vec4(outRgb, clamp(outA, 0.0, 1.0));
}

bool EvaluateAlphaTest(float alphaNorm)
{
    if (u_alphaTest.x == 0u)
    {
        return true;
    }
    uint aByte = uint(clamp(floor(alphaNorm * 255.0 + 0.5), 0.0, 255.0));
    uint atstMode = u_alphaTest.y;
    uint arefVal = u_alphaTest.z;

    if (atstMode == 0u) return false;
    if (atstMode == 1u) return true;
    if (atstMode == 2u) return aByte < arefVal;
    if (atstMode == 3u) return aByte <= arefVal;
    if (atstMode == 4u) return aByte == arefVal;
    if (atstMode == 5u) return aByte >= arefVal;
    if (atstMode == 6u) return aByte > arefVal;
    return aByte != arefVal;
}

vec4 ShadeGsFragment(out bool shouldDiscard)
{
    shouldDiscard = false;
    vec4 shaded = v_color;

    if (u_texFlags.y != 0u)
    {
        vec4 texCol = SampleGsTexture(v_uv);
        shaded = ApplyTextureFunction(v_color, texCol);
    }

    if (u_miscFlags.x != 0u)
    {
        // FOG: mix(fogColor, rgb, fogFactor)
        shaded.rgb = mix(u_fogAndZ.xyz, shaded.rgb, v_fog);
    }

    if (u_miscFlags.y != 0u)
    {
        shaded.rgb = clamp(shaded.rgb, 0.0, 1.0);
    }
    else
    {
        // PS2 COLCLAMP=0 为 8 位无符号掩码 (val & 0xFF)：255 保持 255，256 才回绕为 0；
        // 原 fract(color.rgb) 在 fract(1.0)==0.0 会把 R=255 错折为 0。
        vec3 c255 = floor(shaded.rgb * 255.0 + 0.5);
        shaded.rgb = mod(c255, 256.0) / 255.0;
    }

    bool alphaOk = EvaluateAlphaTest(shaded.a);
    if (!alphaOk)
    {
        // AFAIL=0 (KEEP): 丢弃片元；ATE=1, ATST=0, AFAIL=1 (FB_ONLY) 由宿主设深度写掩码 ZERO 并放行颜色
        if (u_alphaTest.w == 0u)
        {
            shouldDiscard = true;
            return vec4(0.0);
        }
    }

    // B5：不再就地翻倍 Alpha；index=0 写未缩放 Alpha，index=1 单独提供 2x 缩放 Alpha（双源时）
    return shaded;
}
)GLSL";

// -----------------------------------------------------------------------------
// FBO+blit 路径片元着色器主体（GLSL 430 / 330 均有效）
// -----------------------------------------------------------------------------
const char *kFragmentFboMain = R"GLSL(
layout(location = 0) out vec4 o_color;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    o_color = outCol;
}
)GLSL";

// -----------------------------------------------------------------------------
// 双源混合 FBO 路径片元主体（index=0 未缩放 Alpha，index=1 2x 缩放 Alpha 供 GL_SRC1_ALPHA）
// -----------------------------------------------------------------------------
const char *kFragmentFboDualSrcMain = R"GLSL(
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blendFactor;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    // B5：index=0 保留未缩放 Alpha 写入帧缓冲；index=1 单独提供 2x 缩放 Alpha 给 GL_SRC1_ALPHA
    o_color = outCol;
    float blendA = (u_miscFlags.w != 0u) ? clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0) : outCol.a;
    o_blendFactor = vec4(outCol.rgb, blendA);
}
)GLSL";

// -----------------------------------------------------------------------------
// ImageStore 路径片元着色器主体（仅 GLSL 430 + imageLoadStore 启用，默认 OFF）
// -----------------------------------------------------------------------------
const char *kFragmentImage43Main = R"GLSL(
layout(binding = 0, r32ui) uniform writeonly uimageBuffer u_vramImg;
uniform uvec4 u_frameInfo; // x=fbpBlocks, y=fbwUnits, z=fpsm, w=0

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }

    uint px = uint(max(floor(gl_FragCoord.x), 0.0));
    uint py = uint(max(floor(gl_FragCoord.y), 0.0));
    uint stridePx = max(u_frameInfo.y, 1u) * 64u;
    uint baseWords = (u_frameInfo.x * 64u) & 0xFFFFFu;
    uint wordIdx = (baseWords + py * stridePx + px) & 0xFFFFFu;

    uint r8 = uint(clamp(floor(outCol.r * 255.0 + 0.5), 0.0, 255.0));
    uint g8 = uint(clamp(floor(outCol.g * 255.0 + 0.5), 0.0, 255.0));
    uint b8 = uint(clamp(floor(outCol.b * 255.0 + 0.5), 0.0, 255.0));
    uint a8 = uint(clamp(floor(outCol.a * 255.0 + 0.5), 0.0, 255.0));
    uint packed = r8 | (g8 << 8u) | (b8 << 16u) | (a8 << 24u);

    imageStore(u_vramImg, int(wordIdx), uvec4(packed, 0u, 0u, 0u));
}
)GLSL";
} // namespace

GSGlShaders::~GSGlShaders()
{
    Shutdown();
}

bool GSGlShaders::Initialize(GSGlDevice &device, const GSGlConfig &config)
{
    Shutdown();

    if (!device.IsReady())
    {
        return false;
    }
    device_ = &device;

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=shaders
    if (device_->ShouldFailShadersTest())
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_FAIL_TEST=shaders triggered; falling back to CPU backend.\n");
        }
        Shutdown();
        return false;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 探测双源混合能力（不可用时由上层回退安全路径）
    GSGlInt maxDualSrc = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDualSrc);
    supportsDualSourceBlend_ = (maxDualSrc >= 1);
    std::fprintf(stderr, "[GS-GL] probe MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=%d dualSource=%d\n",
                 maxDualSrc, supportsDualSourceBlend_ ? 1 : 0);

    // round3 Q2(c)：GLSL 分级 —— 支持 430 时默认走 430，否则降级 330；env PS2X_GL_FORCE_GLSL330=1
    // 可强制压回 330 core（kill-switch，便于在 430 编译/驱动异常时回退）。
    usesGlsl430_ = device_->Caps().SupportsGlsl430();
    {
        const char *force330 = std::getenv("PS2X_GL_FORCE_GLSL330");
        if (force330 != nullptr &&
            (std::strcmp(force330, "1") == 0 || std::strcmp(force330, "true") == 0 ||
             std::strcmp(force330, "TRUE") == 0 || std::strcmp(force330, "on") == 0))
        {
            usesGlsl430_ = false;
        }
    }
    const std::string versionHeader = usesGlsl430_ ? "#version 430 core\n" : "#version 330 core\n";

    std::string vsSrc;
    std::string fsFboSrc;
    if (!config.shaderOverrideDir.empty() &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_vs.glsl", vsSrc) &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_fbo_fs.glsl", fsFboSrc))
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] Loaded override GLSL shaders from '%s'.\n",
                         config.shaderOverrideDir.c_str());
        }
    }
    else
    {
        vsSrc = versionHeader + kVertexShaderBody;
        const bool useDualSrcFs = config.enableDualSourceBlend && supportsDualSourceBlend_;
        fsFboSrc = versionHeader + kFragmentCommonHelpers +
                   (useDualSrcFs ? kFragmentFboDualSrcMain : kFragmentFboMain);
    }

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    const GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc, "GSGlFboFS");
    if (vs == 0u || fsFbo == 0u)
    {
        if (vs != 0u)
        {
            gl.DeleteShader(vs);
        }
        if (fsFbo != 0u)
        {
            gl.DeleteShader(fsFbo);
        }
        Shutdown();
        return false;
    }

    fboProgram_ = LinkProgram(vs, fsFbo, "GSGlFboProgram");
    gl.DeleteShader(fsFbo);
    if (fboProgram_ == 0u)
    {
        gl.DeleteShader(vs);
        Shutdown();
        return false;
    }
    QueryUniformLocs(fboProgram_, fboLocs_);

    // 绑定固定采样器单元：u_tex0 -> t0, u_clutTex -> t1
    gl.UseProgram(fboProgram_);
    if (fboLocs_.uTex0 >= 0)
    {
        gl.Uniform1i(fboLocs_.uTex0, 0);
    }
    if (fboLocs_.uClutTex >= 0)
    {
        gl.Uniform1i(fboLocs_.uClutTex, 1);
    }

    // 可选 ImageStore 路径（仅 GLSL 430 + imageLoadStore 且显式请求 Image43 时编译）
    if (config.requestedPath == GSGlPathMode::Image43 &&
        usesGlsl430_ &&
        device_->Caps().hasImageLoadStore)
    {
        std::string fsImgSrc;
        if (config.shaderOverrideDir.empty() ||
            !LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_image43_fs.glsl", fsImgSrc))
        {
            fsImgSrc = std::string("#version 430 core\n") + kFragmentCommonHelpers + kFragmentImage43Main;
        }

        const GSGlUint fsImg = CompileShader(gs_gl_const::kFragmentShader, fsImgSrc, "GSGlImage43FS");
        if (fsImg != 0u)
        {
            imageProgram_ = LinkProgram(vs, fsImg, "GSGlImage43Program");
            gl.DeleteShader(fsImg);
            if (imageProgram_ != 0u)
            {
                QueryUniformLocs(imageProgram_, imageLocs_);
                gl.UseProgram(imageProgram_);
                if (imageLocs_.uTex0 >= 0)
                {
                    gl.Uniform1i(imageLocs_.uTex0, 0);
                }
                if (imageLocs_.uClutTex >= 0)
                {
                    gl.Uniform1i(imageLocs_.uClutTex, 1);
                }
            }
        }
    }

    gl.UseProgram(0u);
    gl.DeleteShader(vs);

    InvalidateUniformCache();
    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlShaders::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            if (imageProgram_ != 0u)
            {
                gl.DeleteProgram(imageProgram_);
                imageProgram_ = 0u;
            }
            if (fboProgram_ != 0u)
            {
                gl.DeleteProgram(fboProgram_);
                fboProgram_ = 0u;
            }
        }
    }
    fboProgram_ = 0u;
    imageProgram_ = 0u;
    fboLocs_ = GSGlUniformLocs{};
    imageLocs_ = GSGlUniformLocs{};
    usesGlsl430_ = false;
    supportsDualSourceBlend_ = false;
    InvalidateUniformCache();
    device_ = nullptr;
}

GSGlUint GSGlShaders::ProgramForMode(GSGlWriteMode mode) const noexcept
{
    if (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u)
    {
        return imageProgram_;
    }
    return fboProgram_;
}

bool GSGlShaders::BindAndApplyUniforms(GSGlStateTracker &tracker,
                                       GSGlWriteMode mode,
                                       const GSGlBatchUniformParams &p) noexcept
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const bool useImage = (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u);
    const GSGlUint prog = useImage ? imageProgram_ : fboProgram_;
    const GSGlUniformLocs &loc = useImage ? imageLocs_ : fboLocs_;
    if (prog == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    tracker.UseProgram(gl, prog);

    const bool forceAll = (!uniformShadowValid_ || lastUniformProgram_ != prog);
    const GSGlBatchUniformParams &s = uniformShadow_;

    if (loc.uRtSize >= 0 && (forceAll || s.rtWidth != p.rtWidth || s.rtHeight != p.rtHeight))
    {
        gl.Uniform2f(loc.uRtSize, p.rtWidth, p.rtHeight);
    }
    if (loc.uXyOffset >= 0 && (forceAll || s.xyOffsetX != p.xyOffsetX || s.xyOffsetY != p.xyOffsetY))
    {
        gl.Uniform2f(loc.uXyOffset, p.xyOffsetX, p.xyOffsetY);
    }
    if (loc.uTexFlags >= 0 &&
        (forceAll || s.fst != p.fst || s.tme != p.tme || s.texPathKind != p.texPathKind || s.filterLinear != p.filterLinear))
    {
        gl.Uniform4ui(loc.uTexFlags, p.fst, p.tme, p.texPathKind, p.filterLinear);
    }
    if (loc.uTexFunc >= 0 &&
        (forceAll || s.tfx != p.tfx || s.tcc != p.tcc || s.wms != p.wms || s.wmt != p.wmt))
    {
        gl.Uniform4ui(loc.uTexFunc, p.tfx, p.tcc, p.wms, p.wmt);
    }
    if (loc.uAlphaTest >= 0 &&
        (forceAll || s.ate != p.ate || s.atst != p.atst || s.aref != p.aref || s.afail != p.afail))
    {
        gl.Uniform4ui(loc.uAlphaTest, p.ate, p.atst, p.aref, p.afail);
    }
    if (loc.uMiscFlags >= 0 &&
        (forceAll || s.fge != p.fge || s.colclamp != p.colclamp ||
         s.enableDepth != p.enableDepth || s.alphaScale2x != p.alphaScale2x))
    {
        gl.Uniform4ui(loc.uMiscFlags, p.fge, p.colclamp, p.enableDepth, p.alphaScale2x);
    }
    if (loc.uFogAndZ >= 0 &&
        (forceAll || s.fogR != p.fogR || s.fogG != p.fogG || s.fogB != p.fogB || s.zScale != p.zScale))
    {
        gl.Uniform4f(loc.uFogAndZ, p.fogR, p.fogG, p.fogB, p.zScale);
    }
    if (useImage && loc.uFrameInfo >= 0 &&
        (forceAll || s.fbpBlocks != p.fbpBlocks || s.fbwUnits != p.fbwUnits || s.fpsm != p.fpsm))
    {
        gl.Uniform4ui(loc.uFrameInfo, p.fbpBlocks, p.fbwUnits, p.fpsm, 0u);
    }
    if (loc.uClutOffset >= 0 && (forceAll || s.clutCsaOffset != p.clutCsaOffset))
    {
        gl.Uniform1ui(loc.uClutOffset, p.clutCsaOffset);
    }

    lastUniformProgram_ = prog;
    uniformShadow_ = p;
    uniformShadowValid_ = true;
    return true;
}

void GSGlShaders::InvalidateUniformCache() noexcept
{
    lastUniformProgram_ = 0u;
    uniformShadowValid_ = false;
    uniformShadow_ = GSGlBatchUniformParams{};
}

GSGlUint GSGlShaders::CompileShader(GSGlEnum stage, const std::string &source, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint shader = gl.CreateShader(stage);
    if (shader == 0u)
    {
        return 0u;
    }

    const GSGlChar *srcPtr = source.c_str();
    const GSGlInt srcLen = static_cast<GSGlInt>(source.size());
    gl.ShaderSource(shader, 1, &srcPtr, &srcLen);
    gl.CompileShader(shader);

    GSGlInt compiled = 0;
    gl.GetShaderiv(shader, gs_gl_const::kCompileStatus, &compiled);
    if (compiled == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetShaderiv(shader, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetShaderInfoLog(shader, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Shader compile failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteShader(shader);
        return 0u;
    }
    return shader;
}

GSGlUint GSGlShaders::LinkProgram(GSGlUint vs, GSGlUint fs, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint prog = gl.CreateProgram();
    if (prog == 0u)
    {
        return 0u;
    }

    gl.AttachShader(prog, vs);
    gl.AttachShader(prog, fs);
    gl.LinkProgram(prog);

    GSGlInt linked = 0;
    gl.GetProgramiv(prog, gs_gl_const::kLinkStatus, &linked);
    if (linked == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetProgramiv(prog, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetProgramInfoLog(prog, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Program link failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteProgram(prog);
        return 0u;
    }
    return prog;
}

void GSGlShaders::QueryUniformLocs(GSGlUint program, GSGlUniformLocs &outLocs) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    outLocs.uRtSize = gl.GetUniformLocation(program, "u_rtSize");
    outLocs.uXyOffset = gl.GetUniformLocation(program, "u_xyOffset");
    outLocs.uTexFlags = gl.GetUniformLocation(program, "u_texFlags");
    outLocs.uTexFunc = gl.GetUniformLocation(program, "u_texFunc");
    outLocs.uAlphaTest = gl.GetUniformLocation(program, "u_alphaTest");
    outLocs.uMiscFlags = gl.GetUniformLocation(program, "u_miscFlags");
    outLocs.uFogAndZ = gl.GetUniformLocation(program, "u_fogAndZ");
    outLocs.uFrameInfo = gl.GetUniformLocation(program, "u_frameInfo");
    outLocs.uTex0 = gl.GetUniformLocation(program, "u_tex0");
    outLocs.uClutTex = gl.GetUniformLocation(program, "u_clutTex");
    outLocs.uClutOffset = gl.GetUniformLocation(program, "u_clutOffset");
}

bool GSGlShaders::LoadOptionalOverrideFile(const std::string &dir,
                                           const char *filename,
                                           std::string &outText) const
{
    const std::string fullPath = dir + "/" + filename;
    std::ifstream ifs(fullPath, std::ios::in | std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    outText = oss.str();
    return !outText.empty();
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp -----
#include "gs_gl_state.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace
{
constexpr GSGlEnum kGlCullFace = 0x0B44u;
constexpr GSGlEnum kGlFuncAdd = 0x8006u;
constexpr GSGlEnum kGlFuncReverseSubtract = 0x800Bu;
constexpr GSGlEnum kGlZero = 0u;
constexpr GSGlEnum kGlOne = 1u;
constexpr GSGlEnum kGlSrcAlpha = 0x0302u;
constexpr GSGlEnum kGlOneMinusSrcAlpha = 0x0303u;
constexpr GSGlEnum kGlConstantAlpha = 0x8003u;
constexpr GSGlEnum kGlOneMinusConstantAlpha = 0x8004u;
constexpr GSGlEnum kGlSrc1Alpha = 0x8589u;
constexpr GSGlEnum kGlOneMinusSrc1Alpha = 0x88FAu;

uint32_t PackRgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) |
           (static_cast<uint32_t>(a) << 24u);
}

bool MapFrameMaskToColorMask(uint32_t fbmsk, uint8_t psm, uint8_t &outMaskBits) noexcept
{
    if (fbmsk == 0u)
    {
        outMaskBits = (psm == GS_PSM_CT24) ? 0x07u : 0x0Fu;
        return true;
    }
    if (psm == GS_PSM_CT32 || psm == GS_PSM_CT24)
    {
        const uint32_t rMask = fbmsk & 0x000000FFu;
        const uint32_t gMask = (fbmsk >> 8u) & 0x000000FFu;
        const uint32_t bMask = (fbmsk >> 16u) & 0x000000FFu;
        const uint32_t aMask = (fbmsk >> 24u) & 0x000000FFu;

        // 仅允许按整通道全开(0x00)或全禁(0xFF)映射到 glColorMask；部分位掩码回退 CPU
        const bool rClean = (rMask == 0x00u || rMask == 0xFFu);
        const bool gClean = (gMask == 0x00u || gMask == 0xFFu);
        const bool bClean = (bMask == 0x00u || bMask == 0xFFu);
        const bool aClean = (psm == GS_PSM_CT24) || (aMask == 0x00u || aMask == 0xFFu);
        if (!rClean || !gClean || !bClean || !aClean)
        {
            return false;
        }
        outMaskBits = 0u;
        if (rMask == 0x00u)
        {
            outMaskBits |= 0x01u;
        }
        if (gMask == 0x00u)
        {
            outMaskBits |= 0x02u;
        }
        if (bMask == 0x00u)
        {
            outMaskBits |= 0x04u;
        }
        if (psm == GS_PSM_CT32 && aMask == 0x00u)
        {
            outMaskBits |= 0x08u;
        }
        return true;
    }
    return false;
}

GSGlVertex BuildVertex(const GSVertex &src, const GSDrawState &state, const GSVertex &flatColorSrc) noexcept
{
    GSGlVertex v{};
    v.x = src.x;
    v.y = src.y;
    v.z = static_cast<float>(src.z);
    v.q = state.prim.fst ? 1.0f : src.q;

    if (state.prim.fst)
    {
        // FST=1: 12.4 定点 UV 像素坐标
        v.s = static_cast<float>(src.u) * (1.0f / 16.0f);
        v.t = static_cast<float>(src.v) * (1.0f / 16.0f);
    }
    else
    {
        v.s = src.s;
        v.t = src.t;
    }

    const GSVertex &c = state.prim.iip ? src : flatColorSrc;
    v.rgba = PackRgba8(c.r, c.g, c.b, c.a);
    v.fogAndFlags = static_cast<uint32_t>(src.fog);
    v.uvScaleX = static_cast<float>(std::max<uint16_t>(1u, state.textureWidth));
    v.uvScaleY = static_cast<float>(std::max<uint16_t>(1u, state.textureHeight));
    return v;
}
} // namespace

GSGlDecodedTest DecodeGsTestReg(uint64_t test) noexcept
{
    GSGlDecodedTest d{};
    d.ate = (test & 0x1ull) != 0ull;
    d.atst = static_cast<uint8_t>((test >> 1u) & 0x7ull);
    d.aref = static_cast<uint8_t>((test >> 4u) & 0xFFull);
    d.afail = static_cast<uint8_t>((test >> 12u) & 0x3ull);
    d.date = ((test >> 14u) & 0x1ull) != 0ull;
    d.datm = ((test >> 15u) & 0x1ull) != 0ull;
    d.zte = ((test >> 16u) & 0x1ull) != 0ull;
    d.ztst = static_cast<uint8_t>((test >> 17u) & 0x3ull);
    return d;
}

GSGlDecodedAlpha DecodeGsAlphaReg(uint64_t alpha) noexcept
{
    GSGlDecodedAlpha d{};
    d.a = static_cast<uint8_t>(alpha & 0x3ull);
    d.b = static_cast<uint8_t>((alpha >> 2u) & 0x3ull);
    d.c = static_cast<uint8_t>((alpha >> 4u) & 0x3ull);
    d.d = static_cast<uint8_t>((alpha >> 6u) & 0x3ull);
    d.fix = static_cast<uint8_t>((alpha >> 32u) & 0xFFull);
    return d;
}

GSGlDecodedClamp DecodeGsClampReg(uint64_t clamp) noexcept
{
    GSGlDecodedClamp d{};
    d.wms = static_cast<uint8_t>(clamp & 0x3ull);
    d.wmt = static_cast<uint8_t>((clamp >> 2u) & 0x3ull);
    d.minu = static_cast<uint16_t>((clamp >> 4u) & 0x3FFull);
    d.maxu = static_cast<uint16_t>((clamp >> 14u) & 0x3FFull);
    d.minv = static_cast<uint16_t>((clamp >> 24u) & 0x3FFull);
    d.maxv = static_cast<uint16_t>((clamp >> 34u) & 0x3FFull);
    return d;
}

GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha,
                                 bool useDualSource) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // B5：FIX > 128 在 PS2 上对应 >1.0 倍率，GL GL_CONSTANT_ALPHA 无法精确表达，必须回退 CPU
    if (alpha.c == 2u && alpha.fix > 128u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    const float fixNorm = static_cast<float>(alpha.fix) / 128.0f;
    const GSGlEnum srcA = useDualSource ? kGlSrc1Alpha : kGlSrcAlpha;
    const GSGlEnum invSrcA = useDualSource ? kGlOneMinusSrc1Alpha : kGlOneMinusSrcAlpha;

    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = srcA;
        m.dstRgb = invSrcA;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = srcA;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::FixAlphaBlend;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOneMinusConstantAlpha;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::AdditiveFixAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
    {
        m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
        m.eqRgb = kGlFuncReverseSubtract;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = srcA;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }

    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

bool GSGlBatchKey::operator==(const GSGlBatchKey &o) const noexcept
{
    return fbp == o.fbp && fbw == o.fbw && fpsm == o.fpsm && fbmsk == o.fbmsk &&
           scissorX0 == o.scissorX0 && scissorY0 == o.scissorY0 &&
           scissorX1 == o.scissorX1 && scissorY1 == o.scissorY1 &&
           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
           fba == o.fba && scanmsk == o.scanmsk &&
           zbp == o.zbp && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe &&
           abe == o.abe && alphaKind == o.alphaKind &&
           csel == o.csel && bsel == o.bsel && asel == o.asel && dsel == o.dsel && alphaFix == o.alphaFix &&
           fge == o.fge && fogR == o.fogR && fogG == o.fogG && fogB == o.fogB &&
           colclamp == o.colclamp && dthe == o.dthe && dimx == o.dimx &&
           iip == o.iip && tme == o.tme && fst == o.fst && aa1 == o.aa1 && linearFilter == o.linearFilter &&
           tbp0 == o.tbp0 && tbw == o.tbw && tpsm == o.tpsm && tw == o.tw && th == o.th &&
           tcc == o.tcc && tfx == o.tfx && cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
           clamp == o.clamp && ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
           clutSlot == o.clutSlot && clutEpoch == o.clutEpoch && texCacheEpoch == o.texCacheEpoch;
}

bool GSGlBatchQueue::CanAppend(const GSGlEvalResult &eval, GSGlWriteMode writeMode) const noexcept
{
    if (!active)
    {
        return true;
    }
    if (key != eval.key)
    {
        return false;
    }
    if (vertices.size() + eval.expandedVertCount > maxVertices)
    {
        return false;
    }
    // 第 E.3：FboBlit 硬件光栅路径由 ROP/Early-Z 保序，不因 bbox 重叠拆批；
    // 仅 ImageStore 软路径保留页冲突拆批。
    if (writeMode == GSGlWriteMode::ImageStore && touchedPages.Intersects(eval.targetPages))
    {
        return false;
    }
    return true;
}

void GSGlBatchQueue::Append(const GSGlEvalResult &eval)
{
    if (!active)
    {
        active = true;
        key = eval.key;
        blend = eval.blend;
        colorMaskBits = eval.colorMaskBits;
        batchBbox = eval.clippedBbox;
        touchedPages = eval.targetPages;
        primCount = 0u;
    }
    else
    {
        batchBbox.Expand(eval.clippedBbox);
        touchedPages.UnionWith(eval.targetPages);
    }

    for (uint32_t i = 0u; i < eval.expandedVertCount; ++i)
    {
        vertices.push_back(eval.expandedVerts[i]);
    }
    ++primCount;
}

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch) noexcept
{
    GSGlEvalResult res{};
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    const bool isSprite = (st.prim.type == GS_PRIM_SPRITE);

    // round4 拓扑展开（PS2X_GL_TOPO_EXPAND=0 可回退到只放行 TRIANGLE）：
    // strip/fan/SPRITE 在准入侧展开为 GL_TRIANGLES 顶点流；展开后顶点数受 expandedVerts[6] 上限约束，
    // 超出即保序回退 CPU。GL 侧 cull 已禁用（SetCullDisabled），绕序不影响可见性。
    static const bool topoExpand = []() noexcept
    {
        const char *raw = std::getenv("PS2X_GL_TOPO_EXPAND");
        if (raw != nullptr && (std::strcmp(raw, "0") == 0 || std::strcmp(raw, "false") == 0))
            return false;
        return true;
    }();

    // 1) 图元类型与顶点数校验
    const bool isTri = (st.prim.type == GS_PRIM_TRIANGLE);
    const bool isStrip = (st.prim.type == GS_PRIM_TRISTRIP);
    const bool isFan = (st.prim.type == GS_PRIM_TRIFAN);
    if (!isTri && !(topoExpand && (isStrip || isFan || isSprite)))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
        return res;
    }
    if (isSprite)
    {
        if (batch.vertexCount != 2u)
        {
            res.rejectReason = GSGlRejectReason::InvalidVertexCount;
            return res;
        }
    }
    else if (isStrip || isFan)
    {
        if (batch.vertexCount < 3u || batch.vertexCount > 4u)
        {
            res.rejectReason = GSGlRejectReason::InvalidVertexCount;
            return res;
        }
    }
    else if (batch.vertexCount != 3u)
    {
        res.rejectReason = GSGlRejectReason::InvalidVertexCount;
        return res;
    }
    // round3 A2：xyoffset 在变换层扣减（减号，12.4 定点 -> 像素 = 原始位域/16），
    // 与 GSCpuBackend::DrawTriangle 同一口径；不再因非零 xyoffset 一律回退 CPU。
    // round6 R6-3：与 VS uniform 同口径用精确 float(ofx)*(1/16.0f)，不用 >>4 截断丢低 4 位小数；
    // bbox 转整数像素时下方统一用 floor/ceil 夹紧 scissor。
    const float ofxPx = static_cast<float>(ctx.xyoffset.ofx) * (1.0f / 16.0f);
    const float ofyPx = static_cast<float>(ctx.xyoffset.ofy) * (1.0f / 16.0f);

    // 2) 帧缓冲格式与 fbmsk 校验
    if (ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFramePsm;
        return res;
    }
    if (!MapFrameMaskToColorMask(ctx.frame.fbmsk, ctx.frame.psm, res.colorMaskBits))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFrameMask;
        return res;
    }

    // 3) 特殊光栅特性保守检查（未证明安全一律保序回退 CPU）
    if (st.scanmsk != 0ull || st.dthe != 0ull || st.pabe || ctx.fba != 0ull || st.prim.aa1)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFogOrDitherOrScanmsk;
        return res;
    }

    // 4) TEST 寄存器（ATE / DATE / ZTE / ZTST / ZMSK）检查
    const GSGlDecodedTest test = DecodeGsTestReg(ctx.test);
    if (test.date)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDestAlphaTest;
        return res;
    }
    // ATE 仅放行 afail==0（KEEP，等价片元 discard）；FB_ONLY/ZB_ONLY/RGB_ONLY 保序回退
    if (test.ate && test.afail != 0u)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaTest;
        return res;
    }
    // 遵守 E.13 / E.14：未核实 GSCpuBackend 的 GSZbufReg::zmask 位极性前，enableDepthTest 默认 OFF；
    // 禁止 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
    // round3 Q1：反深度归一化与深度状态绑定完成前，即使开启 enableDepthTest 也绝不放行
    // GEQUAL(2)/GREATER(3)/NEVER(0)，仅放行 zmask==true 且 (zte==0 || ztst==1(Always))。
    if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
        return res;
    }

    // 5) Alpha 混合检查
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    const bool writesAlpha = (res.colorMaskBits & 0x08u) != 0u;
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, config.enableDualSourceBlend);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    const bool isSrcAlphaBlend = (res.blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha);
    // B5：CT32 写 Alpha 的 SrcAlpha* 混合在未开启双源混合时必须保序回退 CPU，防目的 Alpha 被翻倍破坏
    if (isSrcAlphaBlend && writesAlpha && !config.enableDualSourceBlend)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }

    // 6) 纹理配置检查
    if (st.prim.tme)
    {
        const uint8_t psm = ctx.tex0.psm;
        const bool psmOk = (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 ||
                            psm == GS_PSM_CT16 || psm == GS_PSM_CT16S ||
                            psm == GS_PSM_T8 || psm == GS_PSM_T4 ||
                            psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH);
        if (!psmOk)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTexturePsm;
            return res;
        }
        const GSGlDecodedClamp clamp = DecodeGsClampReg(ctx.clamp);
        // 一期放行 REPEAT(0) / CLAMP(1)，REGION_CLAMP(2) / REGION_REPEAT(3) 保序回退
        if (clamp.wms > 1u || clamp.wmt > 1u)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTextureClampOrFilter;
            return res;
        }
    }

    // 7) 计算屏幕 bbox 并按 GSScissorReg 掩码精确裁剪/剔除
    const uint32_t vCount = batch.vertexCount;
    // A2：bbox 在 xyoffset 扣减后的屏幕坐标系中计算（与 CPU 后端一致），再按 scissor 掩码。
    float minX = batch.vertices[0].x - ofxPx;
    float maxX = batch.vertices[0].x - ofxPx;
    float minY = batch.vertices[0].y - ofyPx;
    float maxY = batch.vertices[0].y - ofyPx;
    for (uint32_t i = 1u; i < vCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x - ofxPx);
        maxX = std::max(maxX, batch.vertices[i].x - ofxPx);
        minY = std::min(minY, batch.vertices[i].y - ofyPx);
        maxY = std::max(maxY, batch.vertices[i].y - ofyPx);
    }

    const int32_t scX0 = static_cast<int32_t>(ctx.scissor.x0);
    const int32_t scY0 = static_cast<int32_t>(ctx.scissor.y0);
    const int32_t scX1 = static_cast<int32_t>(ctx.scissor.x1) + 1;
    const int32_t scY1 = static_cast<int32_t>(ctx.scissor.y1) + 1;

    const int32_t bx0 = std::max(scX0, static_cast<int32_t>(std::floor(minX)));
    const int32_t by0 = std::max(scY0, static_cast<int32_t>(std::floor(minY)));
    const int32_t bx1 = std::min(scX1, static_cast<int32_t>(std::ceil(maxX)));
    const int32_t by1 = std::min(scY1, static_cast<int32_t>(std::ceil(maxY)));

    if (bx1 <= bx0 || by1 <= by0 || bx1 <= 0 || by1 <= 0)
    {
        res.rejectReason = GSGlRejectReason::CulledByScissor;
        return res;
    }

    res.clippedBbox.x0 = static_cast<uint32_t>(std::max(0, bx0));
    res.clippedBbox.y0 = static_cast<uint32_t>(std::max(0, by0));
    res.clippedBbox.x1 = static_cast<uint32_t>(bx1);
    res.clippedBbox.y1 = static_cast<uint32_t>(by1);

    res.targetPages = ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                            std::max(1u, ctx.frame.fbw),
                                            ctx.frame.psm,
                                            res.clippedBbox.x0,
                                            res.clippedBbox.y0,
                                            res.clippedBbox.x1,
                                            res.clippedBbox.y1);

    // 8) 填充完整状态键
    GSGlBatchKey &k = res.key;
    k.fbp = ctx.frame.fbp;
    k.fbw = std::max(1u, ctx.frame.fbw);
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
    k.xyOffX = ctx.xyoffset.ofx;
    k.xyOffY = ctx.xyoffset.ofy;
    k.fba = ctx.fba;
    k.scanmsk = st.scanmsk;

    k.zbp = ctx.zbuf.zbp;
    k.zpsm = ctx.zbuf.psm;
    k.zte = test.zte ? 1u : 0u;
    k.ztst = test.ztst;
    k.zmask = ctx.zbuf.zmask ? 1u : 0u;

    k.ate = test.ate ? 1u : 0u;
    k.atst = test.atst;
    k.aref = test.aref;
    k.afail = test.afail;
    k.date = test.date ? 1u : 0u;
    k.datm = test.datm ? 1u : 0u;
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = res.blend.kind;
    k.csel = alpha.a;
    k.bsel = alpha.b;
    k.asel = alpha.c;
    k.dsel = alpha.d;
    k.alphaFix = alpha.fix;
    k.fge = st.prim.fge ? 1u : 0u;
    k.fogR = st.fogR;
    k.fogG = st.fogG;
    k.fogB = st.fogB;
    k.colclamp = st.colclamp;
    k.dthe = st.dthe;
    k.dimx = st.dimx;

    k.iip = st.prim.iip ? 1u : 0u;
    k.tme = st.prim.tme ? 1u : 0u;
    k.fst = st.prim.fst ? 1u : 0u;
    k.aa1 = st.prim.aa1 ? 1u : 0u;
    k.linearFilter = st.linearFilter ? 1u : 0u;

    if (st.prim.tme)
    {
        k.tbp0 = ctx.tex0.tbp0;
        k.tbw = ctx.tex0.tbw;
        k.tpsm = ctx.tex0.psm;
        k.tw = ctx.tex0.tw;
        k.th = ctx.tex0.th;
        k.tcc = ctx.tex0.tcc;
        k.tfx = ctx.tex0.tfx;
        k.cbp = ctx.tex0.cbp;
        k.cpsm = ctx.tex0.cpsm;
        k.csm = ctx.tex0.csm;
        k.csa = ctx.tex0.csa;
        k.clamp = ctx.clamp;
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutSlot = activeClutSlot;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }

    // 9) 展开为三角形顶点（SPRITE 2 顶点 -> 2 三角形 6 顶点；STRIP/FAN 3-4 顶点 -> 1-2 三角形；三角形 -> 3 顶点）
    uint32_t expIdx = 0u;
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const GSVertex &prov = v1; // PS2 Sprite 颜色与 Z 取末顶点

        GSGlVertex tl = BuildVertex(v0, st, prov);
        GSGlVertex br = BuildVertex(v1, st, prov);
        // B6：FST=0 的 2D Sprite 先按各自 q 归一化到线性 UV，避免 v0.q != v1.q 时 tr/bl 透视错位
        if (!st.prim.fst)
        {
            if (std::abs(tl.q) > 1.0e-6f) { tl.s /= tl.q; tl.t /= tl.q; }
            if (std::abs(br.q) > 1.0e-6f) { br.s /= br.q; br.t /= br.q; }
            tl.q = 1.0f;
            br.q = 1.0f;
        }
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSGlVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSGlVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = tr;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = bl;
    }
    else if (isStrip)
    {
        // B6：每片独立取自身末顶点作 provoking vertex（片 0 取 v2，片 1 取 v3）
        const GSVertex &prov0 = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov0);
        if (batch.vertexCount == 4u)
        {
            const GSVertex &prov1 = batch.vertices[3];
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov1);
        }
    }
    else if (isFan)
    {
        // B6：片 0 取 v2，片 1 取 v3
        const GSVertex &prov0 = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov0);
        if (batch.vertexCount == 4u)
        {
            const GSVertex &prov1 = batch.vertices[3];
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov1);
        }
    }
    else
    {
        const GSVertex &prov = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov);
    }
    res.expandedVertCount = expIdx;

    res.accepted = true;
    res.rejectReason = GSGlRejectReason::None;
    return res;
}

// -----------------------------------------------------------------------------
// GSGlStateTracker（仅参数级去重）
// -----------------------------------------------------------------------------
void GSGlStateTracker::InvalidateAll() noexcept
{
    programValid_ = false;
    vaoValid_ = false;
    arrayBufValid_ = false;
    viewportValid_ = false;
    scissorValid_ = false;
    cullDisabledKnown_ = false;
    colorMaskValid_ = false;
    blendEnableValid_ = false;
    blendParamsValid_ = false;
    depthDisabledKnown_ = false;
    constAlpha_ = -1.0f;
}

void GSGlStateTracker::UseProgram(const GSGlProcs &gl, GSGlUint program) noexcept
{
    if (!programValid_ || program_ != program)
    {
        gl.UseProgram(program);
        program_ = program;
        programValid_ = true;
    }
}

void GSGlStateTracker::BindVao(const GSGlProcs &gl, GSGlUint vao) noexcept
{
    if (!vaoValid_ || vao_ != vao)
    {
        gl.BindVertexArray(vao);
        vao_ = vao;
        vaoValid_ = true;
    }
}

void GSGlStateTracker::BindArrayBuffer(const GSGlProcs &gl, GSGlUint vbo) noexcept
{
    if (!arrayBufValid_ || arrayBuf_ != vbo)
    {
        gl.BindBuffer(gs_gl_const::kArrayBuffer, vbo);
        arrayBuf_ = vbo;
        arrayBufValid_ = true;
    }
}

void GSGlStateTracker::SetViewport(const GSGlProcs &gl, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept
{
    if (!viewportValid_ || vpX_ != x || vpY_ != y || vpW_ != w || vpH_ != h)
    {
        gl.Viewport(x, y, w, h);
        vpX_ = x;
        vpY_ = y;
        vpW_ = w;
        vpH_ = h;
        viewportValid_ = true;
    }
}

void GSGlStateTracker::SetScissor(const GSGlProcs &gl,
                                  bool enable,
                                  GSGlInt x,
                                  GSGlInt y,
                                  GSGlSizei w,
                                  GSGlSizei h) noexcept
{
    if (!scissorValid_ || scissorEnabled_ != enable)
    {
        if (enable)
        {
            gl.Enable(gs_gl_const::kScissorTest);
        }
        else
        {
            gl.Disable(gs_gl_const::kScissorTest);
        }
        scissorEnabled_ = enable;
    }
    if (enable && (!scissorValid_ || scX_ != x || scY_ != y || scW_ != w || scH_ != h))
    {
        gl.Scissor(x, y, w, h);
        scX_ = x;
        scY_ = y;
        scW_ = w;
        scH_ = h;
    }
    scissorValid_ = true;
}

void GSGlStateTracker::SetCullDisabled(const GSGlProcs &gl) noexcept
{
    if (!cullDisabledKnown_)
    {
        gl.Disable(kGlCullFace);
        cullDisabledKnown_ = true;
    }
}

void GSGlStateTracker::SetColorMask(const GSGlProcs &gl, uint8_t maskBits) noexcept
{
    if (!colorMaskValid_ || colorMaskBits_ != maskBits)
    {
        gl.ColorMask((maskBits & 0x01u) ? 1u : 0u,
                     (maskBits & 0x02u) ? 1u : 0u,
                     (maskBits & 0x04u) ? 1u : 0u,
                     (maskBits & 0x08u) ? 1u : 0u);
        colorMaskBits_ = maskBits;
        colorMaskValid_ = true;
    }
}

void GSGlStateTracker::SetBlend(const GSGlProcs &gl, const GSGlBlendMapping &blend) noexcept
{
    const bool wantEnable = (blend.kind != GSGlAlphaKind::Disabled &&
                             blend.kind != GSGlAlphaKind::Unsupported);

    // 仅更新 GL_BLEND 开关，ABE=0 绝不置 blendParamsValid_=true
    if (!blendEnableValid_ || blendEnabled_ != wantEnable)
    {
        if (wantEnable)
        {
            gl.Enable(gs_gl_const::kBlend);
        }
        else
        {
            gl.Disable(gs_gl_const::kBlend);
        }
        blendEnabled_ = wantEnable;
        blendEnableValid_ = true;
    }

    if (wantEnable)
    {
        // 首次开启混合或参数变化时强制下发方程、因子与 BlendColor
        if (!blendParamsValid_ || eqRgb_ != blend.eqRgb || eqAlpha_ != blend.eqAlpha)
        {
            gl.BlendEquationSeparate(blend.eqRgb, blend.eqAlpha);
            eqRgb_ = blend.eqRgb;
            eqAlpha_ = blend.eqAlpha;
        }
        if (!blendParamsValid_ || srcRgb_ != blend.srcRgb || dstRgb_ != blend.dstRgb ||
            srcAlpha_ != blend.srcAlpha || dstAlpha_ != blend.dstAlpha)
        {
            gl.BlendFuncSeparate(blend.srcRgb, blend.dstRgb, blend.srcAlpha, blend.dstAlpha);
            srcRgb_ = blend.srcRgb;
            dstRgb_ = blend.dstRgb;
            srcAlpha_ = blend.srcAlpha;
            dstAlpha_ = blend.dstAlpha;
        }
        if (!blendParamsValid_ || constAlpha_ != blend.constAlpha)
        {
            gl.BlendColor(0.0f, 0.0f, 0.0f, blend.constAlpha);
            constAlpha_ = blend.constAlpha;
        }
        blendParamsValid_ = true;
    }
}

void GSGlStateTracker::SetDepthDisabled(const GSGlProcs &gl) noexcept
{
    if (!depthDisabledKnown_)
    {
        gl.Disable(gs_gl_const::kDepthTest);
        gl.DepthMask(0u);
        depthDisabledKnown_ = true;
    }
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round10/live/reply_04_04r.md -----
生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 检查输出文件截断情况以恢复代码完整性
模型输出:
### 1. 续完 `gl_b1_b8_selfcheck.cpp`（接截断点 CLUT 改写段至文件末尾）

```cpp
    // 改写 CLUT 项 0 + LoadClut + TextureFlush，验证 CLUT 失效生效（接截断点 gl.WriteVram 处）
    gl.WriteVram(GS_PSM_CT32, clutBp, 1u, 0u, 0u, 0x8033AAEEu);
    cpu.LoadClut(palTex0, texclut);
    gl.LoadClut(palTex0, texclut);
    cpu.TextureFlush();
    gl.TextureFlush();
    cpu.Submit(bp);
    gl.Submit(bp);
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(fbp, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames("B1_B2", fCpu, fGl);

    // ReadVram 前按后端既有同步口径确保 GPU 脏页已回拷至 hostVram_
    cpu.Sync(GSSyncReason::DebugReadback);
    gl.Sync(GSSyncReason::DebugReadback);
    const uint32_t pCpu = cpu.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const uint32_t pGl = gl.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const bool ok = (diff == 0u) && (pCpu == pGl) && (pGl == 0xFF112233u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2_SwizzleNonZeroFbp: diff=%u readvram=(0x%08X vs 0x%08X) -> %s\n",
                 diff, pCpu, pGl, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 2 (B3): 同一 RT 混合 GPU 画 -> Host 局部写 -> GPU 再画，前一次 GPU 像素不被覆盖
// 断言口径：diff == 0；红三角中心像素 (160,155) R==255 且与 CPU 侧完全一致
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
    cpu.Flush();
    gl.Flush();

    // 2) Host 在 (10,10) 写蓝点（不同 8KB 页）
    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0x80FF2020u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0x80FF2020u);

    // 3) GPU 在 (180,180) 再画绿三角（触发 SyncHostDirtyToRenderTarget）
    const auto triGreen = makeTri(180.0f, 180.0f, 40u, 255u, 40u);
    cpu.Submit(triGreen);
    gl.Submit(triGreen);
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const uint32_t diff = CompareFrames("B3", cpu.Present(req), gl.Present(req));

    cpu.Sync(GSSyncReason::DebugReadback);
    gl.Sync(GSSyncReason::DebugReadback);
    const uint32_t redCpu = cpu.ReadVram(GS_PSM_CT32, 0u, 4u, 160u, 155u);
    const uint32_t redGl = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 160u, 155u);
    const bool ok = (diff == 0u) && (redCpu == redGl) && ((redGl & 0xFFu) == 255u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B3_MixedRtPartialHostSync: diff=%u redPx=(0x%08X vs 0x%08X) -> %s\n",
                 diff, redCpu, redGl, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 3 (B6): 4 顶点 Flat Strip Provoking Vertex + 按实际 bbox 扩容 RT + 非零 xyoffset
// 断言口径：diff == 0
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
    cpu.Flush();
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
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTallH);
    const uint32_t diff = CompareFrames("B6", cpu.Present(req), gl.Present(req));
    const bool ok = (diff == 0u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B6_FlatStrip4: diff=%u -> %s\n", diff, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 4 (B5 + B8): StateTracker BlendColor 顺序 + FIX>128 回退 + Alpha 保真
// 断言口径：diff == 0；dstAlpha == 0x40u；fixR == 200u；
//          默认保守配置 (enableDualSourceBlend=false) fallback >= 2u，
//          显式 PS2X_GL_DUAL_SRC_BLEND=1 时 fallback >= 1u
// -----------------------------------------------------------------------------
bool Test_B5_B8_BlendColorAndAlphaPreservation()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv(); // 尊重环境变量（默认 enableDualSourceBlend=false）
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

    // 批 3：SrcAlphaInvSrcAlpha As=0x40，验证目的 Alpha 保持 0x40 且与 CPU 逐像素一致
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
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames("B5_B8", fCpu, fGl);

    gl.Sync(GSSyncReason::DebugReadback);
    const auto diag = gl.GetDiagnosticsSnapshot();
    const uint32_t alphaCheck = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 90u, 30u) >> 24u;
    const uint32_t fixPx = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 30u, 30u);
    const uint64_t minFallback = cfg.enableDualSourceBlend ? 1u : 2u;
    const bool ok = (diff == 0u) && (alphaCheck == 0x40u) && ((fixPx & 0xFFu) == 200u) &&
                    (diag.cpuFallbackPrims >= minFallback);
    std::fprintf(stderr,
                 "[selfcheck_b1_b8] B5_B8_BlendAlpha: diff=%u dstAlpha=0x%02X fixR=%u fallback=%llu (min=%llu dualSrc=%d) -> %s\n",
                 diff, alphaCheck, fixPx & 0xFFu,
                 static_cast<unsigned long long>(diag.cpuFallbackPrims),
                 static_cast<unsigned long long>(minFallback),
                 cfg.enableDualSourceBlend ? 1 : 0,
                 ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 5 (B7): 双 PBO 跨 FBP 切换 + 中间穿插 Path B 无错帧无 fence 泄漏
// 断言口径：f2.sourceFbp == 16u；f4.sourceFbp == 0u；f2/f4 宽高等于 kTestW x kTestH；hwActive == true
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
        cpu.Flush();
        gl.Flush();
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

    const bool dimsOk = (f2.width == kTestW && f2.height == kTestH &&
                         f4.width == kTestW && f4.height == kTestH);
    const bool ok = dimsOk && (f2.sourceFbp == 16u) && (f4.sourceFbp == 0u) && gl.IsHardwareActive();
    std::fprintf(stderr,
                 "[selfcheck_b1_b8] B7_PboFbpSwitch: f2=(fbp=%u %ux%u) f4=(fbp=%u %ux%u) hwActive=%d -> %s\n",
                 f2.sourceFbp, f2.width, f2.height,
                 f4.sourceFbp, f4.width, f4.height,
                 gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 6 (B4): RuntimeLoss 故障注入零 UAF + 粘性回退（HEAD 实跑已 PASS，保留回归）
// 断言口径：IsDeviceLost() == true && !IsHardwareActive()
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
```
=== END FILE ===

---

### 2. 后端局部补丁（逐条 B1/B2/B3/B6/B7，完整函数体）

#### 2.1 新增默认 0 开关（配置字段 + env 解析）
- **落点 1**：`ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h` — `struct GSGlConfig` 中 `enableFullRtHostSync` 下方插入。
- **落点 2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp` — `LoadGSGlConfigFromEnv()` 中解析环境变量。

```cpp
// === PATCH: ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h (struct GSGlConfig 内插入) ===
    // [默认 OFF] env: PS2X_GL_PBO_CROSS_SOURCE_SYNC=1
    // pboNonBlocking=true 且发生跨源 FBP 切换时，是否对新源首帧强制阻塞收割本帧 PBO；
    // 默认 0 走保守回退：跨源切帧先拉回显示区脏页再由 CPU 产出并回填权威 sourceFbp，零错帧零漏绘。
    bool pboCrossSourceBlockingHarvest = false;
```

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp (LoadGSGlConfigFromEnv 内插入) ===
    if (const auto v = ReadEnvBool("PS2X_GL_PBO_CROSS_SOURCE_SYNC"); v.has_value())
    {
        cfg.pboCrossSourceBlockingHarvest = *v;
    }
```

#### 2.2 `gs_gl_vram.h` — 公开 `DiscardPendingPresentReadbacks()` 与跨源弃槽标记
- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h` — `public:` 替换 `TryHarvestPresentReadback` 并移入 `DiscardPendingPresentReadbacks()`，从 `private:` 移除原声明。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h (public 区域替换) ===
    // 双 PBO + GLsync 异步显示矩形读回（Present 专用，避免每帧 4 MiB 回拷）
    bool SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height);
    bool TryHarvestPresentReadback(bool allowBlockingWait,
                                   uint32_t sourceFbp,
                                   uint32_t &outWidth,
                                   uint32_t &outHeight,
                                   std::vector<uint8_t> &outRgbaPixels,
                                   bool *outCrossSourceDiscarded = nullptr);
    // 切换至 Path A / Path B 时销毁全部在途 PBO fence，防止跨路径 fence 泄漏与旧槽回灌
    void DiscardPendingPresentReadbacks() noexcept;
```

#### 2.3 `gs_gl_vram.cpp` — B7 跨源弃槽与选槽 + B1/B3 双向同步顺序
- **落点 1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` — 完整替换 `GSGlVram::TryHarvestPresentReadback`。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp (完整替换 TryHarvestPresentReadback) ===
bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t sourceFbp,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels,
                                         bool *outCrossSourceDiscarded)
{
    if (outCrossSourceDiscarded != nullptr)
    {
        *outCrossSourceDiscarded = false;
    }
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        if (!slot.inFlight || slot.fence == nullptr)
        {
            return false;
        }
        // B7：跨源（fbp 已切换）旧槽立即销毁 fence 并清槽，同时通知 Present 本帧发生跨源切换
        if (slot.sourceFbp != sourceFbp)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.width = 0u;
            slot.height = 0u;
            slot.sourceFbp = 0xFFFFFFFFu;
            if (outCrossSourceDiscarded != nullptr)
            {
                *outCrossSourceDiscarded = true;
            }
            return false;
        }

        GSGlEnum waitRes = gl.ClientWaitSync(slot.fence, 0u, 0ull);
        if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            waitRes = gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
            device_->CheckAndHandleContextLoss();
            return false;
        }

        outRgbaPixels.resize(byteCount);
        std::memcpy(outRgbaPixels.data(), mapped, byteCount);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;

        outWidth = slot.width;
        outHeight = slot.height;
        stats_.gpuToHostBytes += byteCount;
        return true;
    };

    if (allowBlockingWait)
    {
        // 阻塞模式：收割本帧刚提交槽 ^1u；同步清理旧槽残留 fence 防泄漏
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
            staleSlot.width = 0u;
            staleSlot.height = 0u;
            staleSlot.sourceFbp = 0xFFFFFFFFu;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞模式：先尝试上一帧旧槽；旧槽未命中再探另一槽（同时清掉跨源残留 fence）
    PresentPboSlot &oldSlot = presentPbos_[presentWriteSlot_];
    if (harvestSlot(oldSlot, false))
    {
        return true;
    }
    PresentPboSlot &newSlot = presentPbos_[presentWriteSlot_ ^ 1u];
    return harvestSlot(newSlot, false);
}
```

- **落点 2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` — 完整替换 `GSGlVram::ResolveRenderTargetToHost`（GPU→Host 回拷后保持 `hostNewer_` 与 `gpuNewer_` 双向干净，仅靠 `pageWriteEpoch_` 驱动纹理缓存失效，避免下次同 RT 绘制无谓重传）。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp (完整替换 ResolveRenderTargetToHost) ===
void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    // RT -> staging PBO -> GLsync fence -> host resolve（不调用 glFinish）
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    GSGlPageSet writtenPages{};
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        writtenPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                             x0, y0, x0 + w, y0 + h);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    // RT 与 hostVram_ 此刻双向一致：清 gpuNewer_ 与 writtenPages 的 hostNewer_，
    // 仅通过递增 pageWriteEpoch_ 通知纹理缓存（Direct/Paletted）重采样。
    gpuNewer_.Subtract(rt.rtDirtyPages);
    hostNewer_.Subtract(writtenPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    if (writtenPages.Any())
    {
        ++hostWriteEpoch_;
        StampPageWriteEpochs(writtenPages, hostWriteEpoch_);
    }
}
```

#### 2.4 `gs_gl_hw_backend.cpp` — `ResolvePresentationRect` 与 `Present`（B1/B2/B3/B6 几何对齐 + B7 跨源与 Path B 清 fence）
- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` — 完整替换 `ResolvePresentationRect` 与 `GSGlHwBackend::Present`。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 ResolvePresentationRect 与 Present) ===
GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    // 与 GSCpuBackend::Present 同口径：优先尊重显式 preferredSource，其次按 EN1/EN2 解码 DISPFB
    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame result = [&]() -> PresentationFrame
    {
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区完全在 CPU 侧 -> 释放全部在途 PBO fence 防泄漏，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->DiscardPendingPresentReadbacks();
            }
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：混合脏页 / 关闭 PBO / 非 CT32|CT24 -> 释放全部在途 PBO fence，仅拉回显示矩形相交页到 hostVram_
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    bool crossSourceDiscarded = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        // RT 不可用或尺寸小于显示矩形：退回 Path B 避免静默裁剪导致与 CPU 帧几何失配
        if (rt == nullptr || rt->width < disp.width || rt->height < disp.height)
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割同源旧槽（同时检测跨源弃槽），再按当前请求 fbp 提交本帧异步 PBO ReadPixels
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH,
                                                     frame.pixels, &crossSourceDiscarded);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 1) 阻塞模式（默认）：未收割时阻塞等待本帧槽；
        // 2) 非阻塞模式 + 跨源切换：若开启 PS2X_GL_PBO_CROSS_SOURCE_SYNC=1 则阻塞收割本帧新槽，
        //    否则走下方保守拉回分支，绝不返回旧源或未同步黑帧。
        const bool needBlockingHarvest =
            !harvested && submitted &&
            (!cfg_.pboNonBlocking || (crossSourceDiscarded && cfg_.pboCrossSourceBlockingHarvest));
        if (needBlockingHarvest)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
        }

        if (harvested && outW == disp.width && outH == disp.height)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
        else
        {
            harvested = false;
        }
    }

    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 阻塞模式失败、跨源切帧未收割或非阻塞首帧落空：拉回显示区脏页并由 cpu_->Present 产出，
    // 同时回填权威 sourceFbp/displayFbp，彻底杜绝 B7 f2_fbp=0 错源。
    if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    PresentationFrame cpuFrame = cpu_->Present(request);
    cpuFrame.sourceFbp = disp.source.fbp;
    cpuFrame.displayFbp = disp.displayFbp;
    cpuFrame.usedPreferred = disp.usedPreferred;
    return cpuFrame;
    }();

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}
```

#### 2.5 `gs_gl_shaders.cpp` — B3 `COLCLAMP=0`（WRAP）修正（255 不折叠）
- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp` — 片元着色器 `uColClamp` 处理段替换。

```glsl
// 替换原 fract(color.rgb)（fract(1.0)==0.0 会把 R=255 错折为 0）；
// PS2 GS COLCLAMP=0 为 8 位无符号掩码 (val & 0xFF)：255 保持 255，256 才回绕为 0。
if (uColClamp == 0u) {
    vec3 c255 = floor(color.rgb * 255.0 + 0.5);
    color.rgb = mod(c255, 256.0) / 255.0;
} else {
    color.rgb = clamp(color.rgb, 0.0, 1.0);
}
```

---

### 3. 双源混合在 HD4400 的支持判定与运行时探针

#### 3.1 HD4400（GL 4.3，驱动 `20.19.15.4531`）支持情况与着色器约束
- **硬件/驱动判定**：Intel HD Graphics 4400（Haswell Gen7.5，GL 4.3 Core，驱动 `20.19.15.4531`）**支持** `GL_ARB_blend_func_extended`（GL 3.3+ Core 已纳入核心），`GL_MAX_DUAL_SOURCE_DRAW_BUFFERS (0x88FC)` 预期 `>= 1`。
- **Core Profile 探针与着色器约束**：
  1. Core Profile 下 `glGetString(GL_EXTENSIONS)` 返回 `NULL` 且报 `GL_INVALID_ENUM`，必须先用 `glGetIntegerv(GL_NUM_EXTENSIONS)` + `glGetStringi(GL_EXTENSIONS, i)` 检索 `"GL_ARB_blend_func_extended"`，仅在 `GetStringi == nullptr` 时回退 `glGetString(GL_EXTENSIONS)`。
  2. GLSL 330/430 双源输出须显式绑定 `layout(location = 0, index = 0) out vec4 oColor0;`（存未缩放 Alpha `As`）与 `layout(location = 0, index = 1) out vec4 oColor1;`（存缩放后混合因子），或链接前调用 `glBindFragDataLocationIndexed(prog, 0, 0, "oColor0")` / `(prog, 0, 1, "oColor1")`；且同一 FBO 只能启用 1 个颜色附件（`GL_COLOR_ATTACHMENT0`）。

#### 3.2 运行时探针代码（落点：`gs_gl_device.cpp`）

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp (能力探测区插入完整函数) ===
namespace
{
constexpr GSGlEnum kGlExtensions = 0x1F03u;
constexpr GSGlEnum kGlNumExtensions = 0x821Du;
constexpr GSGlEnum kGlMaxDualSourceDrawBuffers = 0x88FCu;

bool HasGlExtension(const GSGlProcs &gl, const char *targetExt) noexcept
{
    if (targetExt == nullptr)
    {
        return false;
    }
    if (gl.GetIntegerv != nullptr && gl.GetStringi != nullptr)
    {
        GSGlInt numExts = 0;
        gl.GetIntegerv(kGlNumExtensions, &numExts);
        for (GSGlInt i = 0; i < numExts; ++i)
        {
            const char *ext = reinterpret_cast<const char *>(gl.GetStringi(kGlExtensions, static_cast<GSGlUint>(i)));
            if (ext != nullptr && std::strcmp(ext, targetExt) == 0)
            {
                return true;
            }
        }
        return false;
    }
    if (gl.GetString != nullptr)
    {
        const char *exts = reinterpret_cast<const char *>(gl.GetString(kGlExtensions));
        return (exts != nullptr) && (std::strstr(exts, targetExt) != nullptr);
    }
    return false;
}
} // namespace

bool ProbeDualSourceBlendSupport(const GSGlProcs &gl, uint32_t majorVer, uint32_t minorVer) noexcept
{
    const bool hasCoreOrExt =
        (majorVer > 3u || (majorVer == 3u && minorVer >= 3u)) ||
        HasGlExtension(gl, "GL_ARB_blend_func_extended");
    if (!hasCoreOrExt || gl.GetIntegerv == nullptr)
    {
        return false;
    }
    GSGlInt maxDual = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDual);
    return maxDual >= 1;
}
```

#### 3.3 不支持/编译失败回退 CPU 与 B5_B8 残余 2500 像素差裁决
- **回退路径与断言**：当 `!cfg_.enableDualSourceBlend || !ctx_->Caps().hasDualSourceBlend || !shaders_->HasDualSourceProgram()` 时（双源着色器编译/链接失败仅置 `hasDualSourceProgram_ = false`，不触发 `OnDeviceLostLocked`），`EvaluateGlBatch` 对 CT32 写 Alpha 的 `SrcAlpha*` 混合返回 `eval.accepted = false`，保序拉回脏页并委托 `cpu_->Submit(batch)`；selfcheck 在默认配置下断言 `diag.cpuFallbackPrims >= 2u`（`srcAlpha` + `fixOver`），在 `PS2X_GL_DUAL_SRC_BLEND=1` 下断言 `diag.cpuFallbackPrims >= 1u`（`fixOver`）。
- **B5_B8 残余 2500 像素差能否在双源开关下消除**：**在严格 `diff == 0` 零容差口径下不能保证消除。** `GL_RGBA8` 固定管线混合单元的 8-bit UNORM 分母 255 为奇数，无法精确表达 `64/128 = 0.5`（只能量化为 `128/255 = 0.50196` 或 `127/255 = 0.49804`），叠加 Intel Gen7.5 硬件舍入与 PS2 整数 `((Cs - Cd) * As) >> 7 + Cd` 负差截断的差异，会在 `50×50` 纯色精灵上产生整片 ±1 LSB 偏差（2500 像素）。因此**必须保留默认 `PS2X_GL_DUAL_SRC_BLEND=0` 走 CPU 回退的保守口径**，`PS2X_GL_DUAL_SRC_BLEND=1` 仅作 opt-in 开关。

---

### 4. 逐项默认开条件判定

| 能力 / 修复项 | 配置字段 / 环境变量 | 默认值 | 判定与依据 |
| :--- | :--- | :---: | :--- |
| Present 几何对齐、Path A/B 清理在途 PBO fence、跨源回填 `sourceFbp` | 正确性修复（无开关） | **始终生效** | 根除 `diff=0xFFFFFFFF`、B7 `f2_fbp=0` 与 fence 泄漏，不引入新风险路径。 |
| `COLCLAMP=0` 片元着色器 `mod(c255, 256.0)` 修正 | 正确性修复（无开关） | **始终生效** | 修复 B3 `R=255 -> 0` 明确着色器缺陷。 |
| 双 PBO 同步显示矩形读回 | `GSGlConfig::enablePboReadback` / `PS2X_GL_PBO_READBACK` | **保持默认 1** | 沿用既有阻塞收割口径，保留置 0 退回 Path B 同步读回的 kill-switch。 |
| 跨源 FBP 切换阻塞收割新槽 | `GSGlConfig::pboCrossSourceBlockingHarvest` / `PS2X_GL_PBO_CROSS_SOURCE_SYNC` | **必须默认 0** | 新路径默认关；默认 0 时跨源切帧走保守 `PullGpuPagesToHost + cpu_->Present`，待真机复核延迟收益后再议。 |
| 非阻塞双 PBO 复帧 | `GSGlConfig::pboNonBlocking` / `PS2X_GL_PBO_NON_BLOCKING` | **必须默认 0** | 需真机实测连续多帧与跨源切换无旧帧/撕裂后再评估。 |
| 双源混合（`GL_ARB_blend_func_extended`） | `GSGlConfig::enableDualSourceBlend` / `PS2X_GL_DUAL_SRC_BLEND` | **必须默认 0** | UNORM8 ±1 LSB 无法保证 `diff == 0`，默认保留 CPU 回退。 |
| GL 4.3 `ImageStore` / `PersistentRing` / `DepthTest` | `PS2X_GL_PATH=image43` / `PS2X_GL_PERSISTENT_RING` / `PS2X_GL_DEPTH_TEST` | **必须默认 0** | 保持 FBO33 保守基线，未通过真机全套回归前不翻默认。 |

---

### 5. 编译/运行命令与预期判定口径（待真机复测，不臆造 PASS）

```powershell
# 1) 配置与编译自检目标（按仓库现有 CMake 构建目录）
cmake --build build --config Release --target gl_b1_b8_selfcheck

# 2) 默认保守口径运行（PS2X_GL_DUAL_SRC_BLEND=0, PS2X_GL_PBO_CROSS_SOURCE_SYNC=0）
$env:PS2X_GS_BACKEND = "gl"
$env:PS2X_GL_DUAL_SRC_BLEND = "0"
$env:PS2X_GL_PBO_CROSS_SOURCE_SYNC = "0"
.\build\Release\gl_b1_b8_selfcheck.exe

# 3) opt-in 复测组（验证跨源阻塞收割与双源探针行为）
$env:PS2X_GL_PBO_CROSS_SOURCE_SYNC = "1"
.\build\Release\gl_b1_b8_selfcheck.exe
```

- **真机复测通过标准（当前均标为待真机复测）**：
  - `B1_B2_SwizzleNonZeroFbp`：期望 `diff=0`、`readvram=(0xFF112233 vs 0xFF112233)` — **待真机复测**。
  - `B3_MixedRtPartialHostSync`：期望 `diff=0`、`redPx=(0x802828FF vs 0x802828FF)` — **待真机复测**。
  - `B6_FlatStrip4`：期望 `diff=0` — **待真机复测**。
  - `B5_B8_BlendAlpha`（默认 `dualSrc=0`）：期望 `diff=0`、`dstAlpha=0x40`、`fixR=200`、`fallback>=2` — **待真机复测**；`PS2X_GL_DUAL_SRC_BLEND=1` 下若硬件 UNORM8 仍产生 ±1 LSB 差则预期 `diff=2500`（证实需维持默认 0）。
  - `B7_PboFbpSwitch`：期望 `f2=(fbp=16 256x256)`、`f4=(fbp=0 256x256)`、`hwActive=1` — **待真机复测**。
  - `B4_RuntimeLossNoUaf`：round9 已实测 `deviceLost=1 hwActive=0 -> PASS`，补丁后继续回归复核。
WebChannel 会话已建立并关闭 (SID=Vr7KYO...-ZRw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_8c846d93965d6782 requestId=r_52f5fd86bb6b0d49 responseId=rc_29d8c54bebf2eb6a
生成遥测: 出 11.9K tok · 解码 156.9 t/s (峰值 636) · 端到端 121.5 t/s · 首字 14.4s · 总 97.7s

----- END FILE -----


----- FILE: dx11_work/02_agx/round10/code_q4/patches/q_05_2_3_gs_gl_vram_cpp_B7_跨源弃槽与选槽_B1_B3_.cpp -----
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp (完整替换 TryHarvestPresentReadback) ===
bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t sourceFbp,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels,
                                         bool *outCrossSourceDiscarded)
{
    if (outCrossSourceDiscarded != nullptr)
    {
        *outCrossSourceDiscarded = false;
    }
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        if (!slot.inFlight || slot.fence == nullptr)
        {
            return false;
        }
        // B7：跨源（fbp 已切换）旧槽立即销毁 fence 并清槽，同时通知 Present 本帧发生跨源切换
        if (slot.sourceFbp != sourceFbp)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.width = 0u;
            slot.height = 0u;
            slot.sourceFbp = 0xFFFFFFFFu;
            if (outCrossSourceDiscarded != nullptr)
            {
                *outCrossSourceDiscarded = true;
            }
            return false;
        }

        GSGlEnum waitRes = gl.ClientWaitSync(slot.fence, 0u, 0ull);
        if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            waitRes = gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
            device_->CheckAndHandleContextLoss();
            return false;
        }

        outRgbaPixels.resize(byteCount);
        std::memcpy(outRgbaPixels.data(), mapped, byteCount);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;

        outWidth = slot.width;
        outHeight = slot.height;
        stats_.gpuToHostBytes += byteCount;
        return true;
    };

    if (allowBlockingWait)
    {
        // 阻塞模式：收割本帧刚提交槽 ^1u；同步清理旧槽残留 fence 防泄漏
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
            staleSlot.width = 0u;
            staleSlot.height = 0u;
            staleSlot.sourceFbp = 0xFFFFFFFFu;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞模式：先尝试上一帧旧槽；旧槽未命中再探另一槽（同时清掉跨源残留 fence）
    PresentPboSlot &oldSlot = presentPbos_[presentWriteSlot_];
    if (harvestSlot(oldSlot, false))
    {
        return true;
    }
    PresentPboSlot &newSlot = presentPbos_[presentWriteSlot_ ^ 1u];
    return harvestSlot(newSlot, false);
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round10/code_q4/patches/q_06_2_3_gs_gl_vram_cpp_B7_跨源弃槽与选槽_B1_B3_.cpp -----
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp (完整替换 ResolveRenderTargetToHost) ===
void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    // RT -> staging PBO -> GLsync fence -> host resolve（不调用 glFinish）
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    GSGlPageSet writtenPages{};
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        writtenPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                             x0, y0, x0 + w, y0 + h);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    // RT 与 hostVram_ 此刻双向一致：清 gpuNewer_ 与 writtenPages 的 hostNewer_，
    // 仅通过递增 pageWriteEpoch_ 通知纹理缓存（Direct/Paletted）重采样。
    gpuNewer_.Subtract(rt.rtDirtyPages);
    hostNewer_.Subtract(writtenPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    if (writtenPages.Any())
    {
        ++hostWriteEpoch_;
        StampPageWriteEpochs(writtenPages, hostWriteEpoch_);
    }
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round10/code_q4/patches/q_07_2_4_gs_gl_hw_backend_cpp_ResolvePres.cpp -----
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 ResolvePresentationRect 与 Present) ===
GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    // 与 GSCpuBackend::Present 同口径：优先尊重显式 preferredSource，其次按 EN1/EN2 解码 DISPFB
    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame result = [&]() -> PresentationFrame
    {
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区完全在 CPU 侧 -> 释放全部在途 PBO fence 防泄漏，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->DiscardPendingPresentReadbacks();
            }
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：混合脏页 / 关闭 PBO / 非 CT32|CT24 -> 释放全部在途 PBO fence，仅拉回显示矩形相交页到 hostVram_
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    bool crossSourceDiscarded = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        // RT 不可用或尺寸小于显示矩形：退回 Path B 避免静默裁剪导致与 CPU 帧几何失配
        if (rt == nullptr || rt->width < disp.width || rt->height < disp.height)
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割同源旧槽（同时检测跨源弃槽），再按当前请求 fbp 提交本帧异步 PBO ReadPixels
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH,
                                                     frame.pixels, &crossSourceDiscarded);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 1) 阻塞模式（默认）：未收割时阻塞等待本帧槽；
        // 2) 非阻塞模式 + 跨源切换：若开启 PS2X_GL_PBO_CROSS_SOURCE_SYNC=1 则阻塞收割本帧新槽，
        //    否则走下方保守拉回分支，绝不返回旧源或未同步黑帧。
        const bool needBlockingHarvest =
            !harvested && submitted &&
            (!cfg_.pboNonBlocking || (crossSourceDiscarded && cfg_.pboCrossSourceBlockingHarvest));
        if (needBlockingHarvest)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
        }

        if (harvested && outW == disp.width && outH == disp.height)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
        else
        {
            harvested = false;
        }
    }

    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 阻塞模式失败、跨源切帧未收割或非阻塞首帧落空：拉回显示区脏页并由 cpu_->Present 产出，
    // 同时回填权威 sourceFbp/displayFbp，彻底杜绝 B7 f2_fbp=0 错源。
    if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    PresentationFrame cpuFrame = cpu_->Present(request);
    cpuFrame.sourceFbp = disp.source.fbp;
    cpuFrame.displayFbp = disp.displayFbp;
    cpuFrame.usedPreferred = disp.usedPreferred;
    return cpuFrame;
    }();

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round10/code_q4/patches/q_08_2_5_gs_gl_shaders_cpp_B3_COLCLAMP_0_.glsl -----
// 替换原 fract(color.rgb)（fract(1.0)==0.0 会把 R=255 错折为 0）；
// PS2 GS COLCLAMP=0 为 8 位无符号掩码 (val & 0xFF)：255 保持 255，256 才回绕为 0。
if (uColClamp == 0u) {
    vec3 c255 = floor(color.rgb * 255.0 + 0.5);
    color.rgb = mod(c255, 256.0) / 255.0;
} else {
    color.rgb = clamp(color.rgb, 0.0, 1.0);
}
----- END FILE -----


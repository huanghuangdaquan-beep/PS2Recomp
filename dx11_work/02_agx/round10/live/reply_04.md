生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 修复 GL 后端帧同步、PBO 溯源及混合状态
[Agent 状态] 更新自测用例逻辑以同步帧缓冲区
[Agent 状态] 修正后端帧同步与 FBP 映射逻辑
[Agent 状态] 验证 HD4400 对双源混合的支持
[Agent 状态] 落实修复后的默认开关判定策略
[思考] 分析渲染管线日志修复图形流水线故障
模型输出:
### 诊断结论（先给结论与根因落点）

| 用例 | round9 现象 | 根因分类 | 精确落点（`file:line`）与机理 |
| :--- | :--- | :--- | :--- |
| **B1_B2** | `diff=0xFFFFFFFF`，`readvram=(0xFFE04020 vs 0xFF112233)` | **(d) Present 帧尺寸与 CPU 侧不一致** + **selfcheck 缺 `TextureFlush()`** | 1. `gl_b1_b8_selfcheck.cpp:36-46` 的 `MakePresentReq` 置 `pmode=1` 但未填 `dispfb1`（保持 0），而 `GSGlHwBackend::ResolvePresentationRect`（`gs_gl_hw_backend.cpp:651-675`）优先取 `preferredSource`（256×256），与 `GSCpuBackend::Present` 按 `pmode=1/dispfb1` 解析出的帧尺寸不一致；B1_B2 走 Path C（`gs_gl_hw_backend.cpp:719-755`）直接返回 PBO 帧，触发 `CompareFrames` 返回哨兵 `0xFFFFFFFF`。<br>2. `gl_b1_b8_selfcheck.cpp:124-128` 改写 `texBp` 后未调用 `TextureFlush()`：GL 侧靠 `pageWriteEpoch_` 自动失效读到新值 `0xFF112233`，CPU 侧仍命中旧值 `0xFFE04020`。 |
| **B3** | `diff=0xFFFFFFFF`，`redPx=0x80282800`（期望 `0x802828FF`） | **(d) Present 帧尺寸不一致** + **`COLCLAMP=0` 着色器 WRAP 折叠** | 1. `diff=0xFFFFFFFF` 同 B1_B2，B3 经 `SyncHostDirtyToRenderTarget` 清掉 `hostNewer_` 后落入 Path C，与 `cpu.Present` 宽高不一致。<br>2. `redPx=0x80282800` 中仅 `R=255` 变 `0`、`G=40/B=40/A=128` 完好：`MakeBaseContext`（`gl_b1_b8_selfcheck.cpp:48-63`）未设 `ctx.colclamp = 1ull`（默认 0=WRAP），`gs_gl_hw_backend.cpp:552` 传入 `u.colclamp=0`，片元着色器用 `fract(1.0)` 把 `255/255.0` 折叠成 `0.0`（PS2 `COLCLAMP=0` 是 `val & 0xFF`，255 仍为 255）。 |
| **B6** | `diff=0xFFFFFFFF` | **(d) Present 帧尺寸不一致** | B6 同样走 Path C（`kTallH=384`），`ResolvePresentationRect` + `SubmitAsyncPresentReadback`（`gs_gl_vram.cpp:662-663`）产出的帧宽高与 `cpu.Present` 不一致。 |
| **B5_B8** | `diff=2500 dstAlpha=0x40 fixR=200 fallback=1` | **GL_RGBA8 双源混合 UNORM8 量化/截断偏差（非尺寸哨兵）** | 第 4 批 `fixOver`（FIX=0xC0>128）回退 CPU 并置 `hostNewer_`，使 `gl.Present` 走 **Path B**（`gs_gl_hw_backend.cpp:703-717`）委托 `cpu_->Present`，故未出 `0xFFFFFFFF`。残余 `2500 = 50×50` 恰好是 `srcAlpha` 精灵 `(70,10)-(120,60)` 的整块面积：`dstAlpha=0x40` 证明 `index=0` 已保住未翻倍 Alpha，但 GL 8-bit UNORM 无法精确表示 `64/128 = 0.5`（量化为 `128/255 = 0.50196`），且与 PS2 整数 `((Cs - Cd) * As) >> 7 + Cd` 负差截断存在 ±1 LSB 偏差。 |
| **B7** | `f2_fbp=0 期望16`，`f4_fbp=0`，`hwActive=1` | **非未记录 `sourceFbp`，而是跨源弃槽后非阻塞回退 CPU + Path B 未清在途 PBO** | 1. `gs_gl_vram.cpp:685` 已正确写入 `slot.sourceFbp = rt.key.fbp`。<br>2. 帧 2（`fbp=16`）在 `pboNonBlocking=true` 下：`TryHarvestPresentReadback(false, 16, ...)`（`gs_gl_vram.cpp:735-742`）检测到槽 0 `sourceFbp=0 != 16` 正确弃槽返回 `false`；随后 `SubmitAsyncPresentReadback` 提交槽 1（`sourceFbp=16`），但 `gs_gl_hw_backend.cpp:735` 因 `pboNonBlocking==true` 跳过阻塞收割，直接落入 `gs_gl_hw_backend.cpp:767` 的 `cpu_->Present(request)`（既未拉回 `fbp=16` 脏页，又因 `dispfb1=0` 返回 `sourceFbp=0`）。<br>3. `GSGlVram::DiscardPendingPresentReadbacks()`（`gs_gl_vram.cpp:696`）目前是 `private` 且在 `gs_gl_hw_backend.cpp` 中零调用，导致帧 3 穿插 Path B 时帧 2 在途 PBO fence 未被及时清理。 |

---

### ① `gl_b1_b8_selfcheck.cpp` 修正版（不降断言强度）

每条用例的严格断言口径：
- **B1_B2**：`diff == 0`、`pCpu == pGl`、`pGl == 0xFF112233u`（改写 `texBp` 后按 PS2 规范补齐 `TextureFlush()`，并在 `Present` 前调用 `Flush()`）。
- **B3**：`diff == 0`、`(redCenter & 0xFFu) == 255u`（`redCenter == 0x802828FFu`），验证局部 Host 写不覆盖同 RT 先前 GPU 像素。
- **B6**：`diff == 0`，验证 4 顶点 Flat Strip provoking vertex、动态高度扩容 RT 与非零 `xyoffset`。
- **B5_B8**：`diff == 0`、`alphaCheck == 0x40u`、`fixR == 200u`、`diag.cpuFallbackPrims >= 1u`（按环境变量读取 `enableDualSourceBlend`：默认保守 0 时 `srcAlpha` 与 `fixOver` 均走 CPU 回退，`cpuFallbackPrims >= 2u`；显式 `PS2X_GL_DUAL_SRC_BLEND=1` 时至少 `fixOver` 走回退，`cpuFallbackPrims >= 1u`）。
- **B7**：`f2.sourceFbp == 16u`、`f4.sourceFbp == 0u`、`gl.IsHardwareActive() == true`，且核对 `f2`/`f4` 宽高与中心像素颜色有效。
- **B4**：`gl.IsDeviceLost() == true` 且 `!gl.IsHardwareActive()`。

=== FILE: ps2xRuntime/tests/gl_b1_b8_selfcheck.cpp ===
```cpp
#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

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
    req.pmode = 1ull; // EN1=1
    // 同步编码 DISPFB1（fbp[8:0], fbw[14:9], psm[19:15]），保证 CPU 与 GL 路径对显示源与步长完全同口径
    req.dispfb1 = (static_cast<uint64_t>(fbp & 0x1FFu)) |
                  (static_cast<uint64_t>(fbw & 0x3Fu) << 9u) |
                  (static_cast<uint64_t>(psm & 0x1Fu) << 15u);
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
    ctx.colclamp = 1ull; // COLCLAMP=1（标准饱和钳制，避免误触发 WRAP 路径）
    return ctx;
}

// 严格零容差逐像素对比；宽高或像素缓冲长度不一致时打印诊断并返回 0xFFFFFFFF 哨兵
uint32_t CompareFrames(const char *tag, const PresentationFrame &a, const PresentationFrame &b)
{
    const size_t expectedBytesA = static_cast<size_t>(a.width) * a.height * 4u;
    const size_t expectedBytesB = static_cast<size_t>(b.width) * b.height * 4u;
    if (a.width == 0u || a.height == 0u || b.width == 0u || b.height == 0u ||
        a.width != b.width || a.height != b.height ||
        a.pixels.size() != expectedBytesA || b.pixels.size() != expectedBytesB ||
        a.pixels.size() != b.pixels.size())
    {
        std::fprintf(stderr,
                     "[selfcheck_b1_b8] %s FRAME_GEOM_MISMATCH: cpu=(%ux%u bytes=%zu) gl=(%ux%u bytes=%zu)\n",
                     tag, a.width, a.height, a.pixels.size(), b.width, b.height, b.pixels.size());
        return 0xFFFFFFFFu;
    }

    uint32_t diff = 0u;
    const size_t n = static_cast<size_t>(a.width) * a.height;
    for (size_t i = 0u; i < n; ++i)
    {
        if (std::memcmp(&a.pixels[i * 4u], &b.pixels[i * 4u], 4u) != 0)
        {
            ++diff;
        }
    }
    return diff;
}

// -----------------------------------------------------------------------------
// Case 1 (B1 + B2): 非零 FBP (fbp*32u) 回拷 + CT32 Swizzle 纹理 + T4/CSA=15 环绕与写后失效
// 断言口径：diff == 0；ReadVram 双向等于 0xFF112233u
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
    cpu.Flush();
    gl.Flush();

    // 改写纹理页 (0,0) 并按 PS2 GS 契约发出 TextureFlush，确保 CPU/GL 双方失效旧缓存后重采样
    cpu.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    gl.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    cpu.TextureFlush();
    gl.TextureFlush();
    cpu.Submit(b);
    gl.Submit(b);
    cpu.Flush();
    gl.Flush();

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
    cpu.Flush();
    gl.Flush();

    // 改写 CLUT 项 0 + LoadClut + TextureFlush，验证 CLUT 失效生效
    cpu.WriteVram(GS_PSM_CT32, clutBp, 1u, 0u, 0u, 0x8033AAEEu);
    gl.Write
WebChannel 会话已建立并关闭 (SID=-p62k5...tjig)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_8c846d93965d6782 requestId=r_3303f598d0d5fee1 responseId=rc_aff6b3c7510fd0c7
生成遥测: 出 4.2K tok · 解码 40.6 t/s (峰值 262) · 端到端 12.8 t/s · 首字 168.7s · 总 324.1s

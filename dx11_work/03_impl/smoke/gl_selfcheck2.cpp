// Standalone GL closed-loop self-check (not part of the runtime build).
// P0-1 闭环验证：经 GSGlBackend 提交一个纯色三角 → FBO 离屏渲染 → 脏区读回 →
// 按 CT32 swizzle 写回 host VRAM → ReadVram 反读验证颜色。
// GL 上下文不可用（GDI Generic / <3.3）时报告 FALLBACK 并以 0 退出（与 gl_selfcheck 同口径）。
#include "runtime/gs/gl/gs_gl_backend.h"

#include <cstdio>
#include <cstdint>
#include <vector>

int main()
{
    std::vector<uint8_t> vram(static_cast<size_t>(4u) * 1024u * 1024u, 0u);

    GSGlBackend backend;
    backend.Initialize(vram.data(), static_cast<uint32_t>(vram.size()));

    if (!backend.IsGlReady())
    {
        std::printf("[selfcheck2] STATUS: FALLBACK (GL context unavailable) - delegate CPU\n");
        return 0;
    }
    std::printf("[selfcheck2] STATUS: GL backend ready renderer=%s version=%s\n",
                backend.GlRenderer(), backend.GlVersion());

    GSPrimitiveBatch batch{};
    batch.vertexCount = 3u;
    batch.state.prim.type = GS_PRIM_TRIANGLE;
    batch.state.prim.tme = false;
    batch.state.prim.abe = false;
    batch.state.prim.fge = false;
    batch.state.prim.aa1 = false;
    batch.state.prim.fst = false;

    GSContext &gs = batch.state.context;
    gs.frame.fbp = 0u;
    gs.frame.fbw = 1u;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = 255u;
    gs.scissor.y1 = 255u;
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    // ztst=1 (Always)：test bits 17..18 = 1
    gs.test = (1ull << 17);
    batch.state.colclamp = 1u;

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};

    backend.Submit(batch);
    backend.Flush();
    GSPresentationRequest req{};
    backend.Present(req);

    const uint32_t px = 120u, py = 120u;
    const uint32_t value = backend.ReadVram(GS_PSM_CT32, 0u, 1u, px, py);
    const uint32_t r = value & 0xFFu;
    const uint32_t g = (value >> 8) & 0xFFu;
    const uint32_t b = (value >> 16) & 0xFFu;
    const uint32_t a = (value >> 24) & 0xFFu;
    std::printf("[selfcheck2] STATUS: readback CT32@(%u,%u) RGBA=(%u,%u,%u,%u) raw=0x%08X\n",
                px, py, r, g, b, a, value);

    const bool pass = r >= 200u && g >= 30u && g <= 110u && b >= 30u && b <= 110u && a == 255u;
    std::printf("[selfcheck2] STATUS: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 3;
}

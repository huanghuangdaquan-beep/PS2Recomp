// Standalone glhw closed-loop self-check (not part of the runtime build).
// round3 A1: end-to-end exercise of GSGlHwBackend (the env-selected GL backend):
//   1) Initialize a 4 MiB host VRAM
//   2) Solid triangle, CT32, fbp=0, fbw=1, scissor 0..255, ztst=Always, ofx=ofy=0
//      -> Flush -> Sync(Readback) -> ReadVram center pixel == expected color
//   3) Non-zero XYOFFSET (12.4 fixed): raw triangle shifted by (60,60) must land
//      at (120,120) after the transform-layer subtract; the raw (180,180) area
//      stays background.
//   4) Textured T8 case and blend case are best-effort: readback is reported,
//      not strict-compared, because CLUT upload / dual-source blend are still
//      marked unverified.
// If the GL context cannot be created (GDI Generic / <3.3), the backend reports
// CPU fallback; this harness then exits 0 with FALLBACK (does not count as PASS).
#include "runtime/gs/glhw/gs_gl_hw_backend.h"

#include <cstdio>
#include <cstdint>
#include <vector>

namespace
{
struct Rgba
{
    uint32_t r = 0, g = 0, b = 0, a = 0;
};

Rgba DecodeCt32(uint32_t value)
{
    Rgba c;
    c.r = value & 0xFFu;
    c.g = (value >> 8) & 0xFFu;
    c.b = (value >> 16) & 0xFFu;
    c.a = (value >> 24) & 0xFFu;
    return c;
}

void FillSolidState(GSPrimitiveBatch &batch, uint32_t fbp, uint32_t psm)
{
    batch.vertexCount = 3u;
    batch.state.prim.type = GS_PRIM_TRIANGLE;
    batch.state.prim.tme = false;
    batch.state.prim.abe = false;
    batch.state.prim.fge = false;
    batch.state.prim.aa1 = false;
    batch.state.prim.fst = false;

    GSContext &gs = batch.state.context;
    gs.frame.fbp = fbp;
    gs.frame.fbw = 1u;
    gs.frame.psm = static_cast<uint8_t>(psm);
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = 255u;
    gs.scissor.y1 = 255u;
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    // ztst=1 (Always): test bits 17..18 = 1
    gs.test = (1ull << 17);
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    batch.state.colclamp = 1u;
}

bool Near(const Rgba &c, uint32_t r, uint32_t g, uint32_t b, uint32_t a, uint32_t tol = 12u)
{
    const auto dr = c.r > r ? c.r - r : r - c.r;
    const auto dg = c.g > g ? c.g - g : g - c.g;
    const auto db = c.b > b ? c.b - b : b - c.b;
    const auto da = c.a > a ? c.a - a : a - c.a;
    return dr <= tol && dg <= tol && db <= tol && da <= tol;
}
} // namespace

int main()
{
    std::vector<uint8_t> vram(static_cast<size_t>(4u) * 1024u * 1024u, 0u);

    GSGlHwBackend backend;
    backend.Initialize(vram.data(), static_cast<uint32_t>(vram.size()));

    if (!backend.IsHardwareActive())
    {
        std::printf("[selfcheck3] STATUS: FALLBACK (glhw inactive, delegated CPU) - GL not exercised\n");
        return 0;
    }
    std::printf("[selfcheck3] STATUS: glhw active, GL version packed=%u\n",
                backend.GetActiveGlVersionPacked());

    bool passSolid = false;
    bool passOffset = false;
    int failures = 0;

    // ---- Case 1: solid triangle at (120,120), color (51,102,204,255) ----
    {
        GSPrimitiveBatch batch{};
        FillSolidState(batch, 0u, GS_PSM_CT32);
        const Rgba expect{51u, 102u, 204u, 255u};
        batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, static_cast<uint8_t>(expect.r),
                                     static_cast<uint8_t>(expect.g), static_cast<uint8_t>(expect.b),
                                     static_cast<uint8_t>(expect.a), 1.0f, 0.0f, 0.0f, 0, 0, 0};
        batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, static_cast<uint8_t>(expect.r),
                                     static_cast<uint8_t>(expect.g), static_cast<uint8_t>(expect.b),
                                     static_cast<uint8_t>(expect.a), 1.0f, 0.0f, 0.0f, 0, 0, 0};
        batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, static_cast<uint8_t>(expect.r),
                                     static_cast<uint8_t>(expect.g), static_cast<uint8_t>(expect.b),
                                     static_cast<uint8_t>(expect.a), 1.0f, 0.0f, 0.0f, 0, 0, 0};
        backend.Submit(batch);
        backend.Flush();
        backend.Sync(GSSyncReason::DebugReadback);

        const uint32_t px = 120u, py = 120u;
        const uint32_t value = backend.ReadVram(GS_PSM_CT32, 0u, 1u, px, py);
        const Rgba got = DecodeCt32(value);
        passSolid = Near(got, expect.r, expect.g, expect.b, expect.a);
        std::printf("[selfcheck3] solid CT32@(%u,%u) RGBA=(%u,%u,%u,%u) raw=0x%08X -> %s\n",
                    px, py, got.r, got.g, got.b, got.a, value, passSolid ? "PASS" : "FAIL");
        if (!passSolid) ++failures;
    }

    // ---- Case 2: XYOFFSET subtract. Raw (180,180) lands at (120,120). ----
    {
        GSPrimitiveBatch batch{};
        FillSolidState(batch, 0u, GS_PSM_CT32);
        // 60 pixels in 12.4 fixed = 60 << 4
        batch.state.context.xyoffset.ofx = 60u << 4u;
        batch.state.context.xyoffset.ofy = 60u << 4u;
        const Rgba expect{204u, 102u, 51u, 255u};
        batch.vertices[0] = GSVertex{160.0f, 160.0f, 0.0, static_cast<uint8_t>(expect.r),
                                     static_cast<uint8_t>(expect.g), static_cast<uint8_t>(expect.b),
                                     static_cast<uint8_t>(expect.a), 1.0f, 0.0f, 0.0f, 0, 0, 0};
        batch.vertices[1] = GSVertex{200.0f, 160.0f, 0.0, static_cast<uint8_t>(expect.r),
                                     static_cast<uint8_t>(expect.g), static_cast<uint8_t>(expect.b),
                                     static_cast<uint8_t>(expect.a), 1.0f, 0.0f, 0.0f, 0, 0, 0};
        batch.vertices[2] = GSVertex{180.0f, 200.0f, 0.0, static_cast<uint8_t>(expect.r),
                                     static_cast<uint8_t>(expect.g), static_cast<uint8_t>(expect.b),
                                     static_cast<uint8_t>(expect.a), 1.0f, 0.0f, 0.0f, 0, 0, 0};
        backend.Submit(batch);
        backend.Flush();
        backend.Sync(GSSyncReason::DebugReadback);

        const Rgba landed = DecodeCt32(backend.ReadVram(GS_PSM_CT32, 0u, 1u, 120u, 120u));
        const Rgba origin = DecodeCt32(backend.ReadVram(GS_PSM_CT32, 0u, 1u, 180u, 180u));
        passOffset = Near(landed, expect.r, expect.g, expect.b, expect.a) &&
                     Near(origin, 0u, 0u, 0u, 0u);
        std::printf("[selfcheck3] xyoffset landed@(120,120) RGBA=(%u,%u,%u,%u) "
                    "raw-raw@(180,180) RGBA=(%u,%u,%u,%u) -> %s\n",
                    landed.r, landed.g, landed.b, landed.a,
                    origin.r, origin.g, origin.b, origin.a,
                    passOffset ? "PASS" : "FAIL");
        if (!passOffset) ++failures;
    }

    // ---- Case 3: textured T8 (best effort, readback only) ----
    {
        GSPrimitiveBatch batch{};
        FillSolidState(batch, 0u, GS_PSM_CT32);
        batch.state.prim.tme = true;
        GSContext &gs = batch.state.context;
        gs.tex0.tbp0 = 0u;
        gs.tex0.tbw = 1u;
        gs.tex0.psm = GS_PSM_T8;
        gs.tex0.tw = 32u;
        gs.tex0.th = 32u;
        batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 255, 255, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
        batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 255, 255, 255, 1.0f, 1.0f, 0.0f, 31, 0, 0};
        batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 255, 255, 255, 1.0f, 0.0f, 1.0f, 0, 31, 0};
        backend.Submit(batch);
        backend.Flush();
        backend.Sync(GSSyncReason::DebugReadback);
        const Rgba got = DecodeCt32(backend.ReadVram(GS_PSM_CT32, 0u, 1u, 120u, 120u));
        std::printf("[selfcheck3] textured T8@(120,120) RGBA=(%u,%u,%u,%u) [best-effort, CLUT unverified]\n",
                    got.r, got.g, got.b, got.a);
    }

    // ---- Case 4: blend over background (best effort, readback only) ----
    {
        GSPrimitiveBatch batch{};
        FillSolidState(batch, 0u, GS_PSM_CT32);
        batch.state.prim.abe = true;
        batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 128, 0, 0, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
        batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 128, 0, 0, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
        batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 128, 0, 0, 128, 1.0f, 0.0f, 0.0f, 0, 0, 0};
        backend.Submit(batch);
        backend.Flush();
        backend.Sync(GSSyncReason::DebugReadback);
        const Rgba got = DecodeCt32(backend.ReadVram(GS_PSM_CT32, 0u, 1u, 120u, 120u));
        std::printf("[selfcheck3] blend@(120,120) RGBA=(%u,%u,%u,%u) [best-effort, dual-source unverified]\n",
                    got.r, got.g, got.b, got.a);
    }

    const bool overall = passSolid && passOffset;
    std::printf("[selfcheck3] STATUS: %s (solid=%s xyoffset=%s, failures=%d)\n",
                overall ? "PASS" : "FAIL", passSolid ? "PASS" : "FAIL",
                passOffset ? "PASS" : "FAIL", failures);
    return overall ? 0 : 3;
}

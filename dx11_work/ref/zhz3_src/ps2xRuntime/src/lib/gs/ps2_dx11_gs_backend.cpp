// PS2X DX11 GS raster backend (PS2X_GS_DX11=1).
//
// Port of ps2_vk_gs_backend.cpp (GSVulkanBackend) to Direct3D 11 for GPUs without
// Vulkan drivers (e.g. Intel HD 4400 / Haswell Gen7.5: DX11.1 full, no Vulkan ICD).
//
// Architecture (same wrapper pattern as the Vulkan backend):
//   - Wraps GSCpuBackend; triangles + sprites rasterize on the GPU through an HLSL
//     port of vk/gs_draw.vert + vk/gs_draw.frag; transfers, CLUT loads, lines,
//     points and unsupported formats fall through to the wrapped CPU backend.
//   - VRAM = 4 MB GS local memory in a structured UAV buffer, exact PS2 swizzle
//     via the shared page tables (GSMem::ExportPageTable, same order as the
//     GLSL T_* offsets).
//   - Two VRAM copies (host_ pointer + GPU buffer) synchronized conservatively
//     at 8 KB page granularity: gpuColor_/gpuZ_ (GPU wrote, pending download),
//     hostNewer_ (CPU wrote, pending upload). Same PageSet design as the VK file.
//
// Differences vs the Vulkan backend (deliberate):
//   1. GL_ARB_fragment_shader_interlock has no D3D11 equivalent. Ordering is
//      obtained by drawing ONE primitive per Draw() call (a single primitive
//      rasterizes each pixel at most once, so a plain per-word RMW is race-free
//      within a draw) plus the existing atomic half-word writes for 16-bit PSMs.
//      D3D11 has a single graphics timeline: UAV writes of draw N are visible to
//      draw N+1, so cross-primitive ordering is preserved without barriers.
//   2. SM5 has no shader doubles on pre-Gen9 Intel hardware: the GLSL Z
//      interpolation (double) is reimplemented as double-single (two-float)
//      arithmetic, exact for all PS2 Z magnitudes (< 2^32).
//   3. The prim block is a multi-slot StructuredBuffer (kMaxBatchPrims slots):      consecutive primitives whose clamped screen bboxes are pairwise disjoint
//      are accumulated into one DrawInstanced(4, N), each instance selecting
//      its slot through SV_InstanceID. Every slot carries the complete state
//      (incl. CLUT slot), so state switches do not split a batch. Disjoint
//      bboxes guarantee every pixel/VRAM word is touched by at most one
//      primitive in the draw, so the plain per-word RMW stays race-free without
//      a fragment interlock (16-bit PSMs additionally keep their masked atomic
//      half-word RMW). Any bbox overlap, batch-full or VRAM-affecting call
//      flushes the pending batch first. PS2X_DX11_BATCH=0 restores the old
//      one-Draw()-per-primitive path.
//
// Env: PS2X_GS_DX11=1 enables this backend (wins over PS2X_GS_VULKAN).
//      PS2X_GS_COMPARE=1 also runs a reference CPU backend and diffs VRAM per
//      present ([dx11cmp], same semantics as [vkcmp]).
//      PS2X_DX11_BATCH=0 disables prim batching (old per-prim path).
//      PS2X_DX11_BATCH_MAX=N clamps the batch size (1..kMaxBatchPrims, default 256).
//      PS2X_DX11_STAT_EVERY=N prints the [dx11] stats line every N presents
//      (default 10; 0/1 = every present). A final line is printed at destruction.
//      PS2X_DX11_SKIP_EMPTY=1 skips the CPU readback fallback for fillPrimFields
//      false branches that are provably zero-pixel on both GPU and CPU (see
//      r7_b1_report.md). A bitmask 1..15 selects individual branches:
//      bit0=sprite-outside, bit1=sprite-empty, bit2=tri-degenerate, bit3=tri-bbox-empty.
//      Default 0 = old behavior (cpuDraw + pullGpu for every fb9).
//      PS2X_DX11_DYNAMIC_RING=1 creates primsBuf as DYNAMIC and uploads with
//      Map(WRITE_DISCARD) instead of UpdateSubresource. Default 0.
//      PS2X_DX11_RUNBATCH=1 overrides SubmitRun: one lock for the whole run,
//      one run-level slot upload, per-batch DrawInstanced with a slot-base
//      cbuffer. Default 0 = base SubmitRun loop (per-prim lock + Submit).
//      All experimental paths are default-off pending PS2X_GS_COMPARE A/B.
//
// R8-1 diagnostics (all default-off; unset/0 keeps the exact baseline path):
//      PS2X_DX11_PERF_PROBE=0|1|2 (alias PS2X_DX11_NULL_PS=1 == probe=1):
//        0 = normal render; 1 = keep all CPU submission/bind/Draw/upload but
//        VS/PS early-return through the b0 g_probeMode cbuffer branch (no
//        texture sample, no Interlocked UAV); 2 = keep unpack/bbox/slot fill/
//        stats but skip the actual DrawInstanced/Draw calls. Emits
//        [dx11:probe] mode=... avgFrameMs=... at the stats cadence.
//      PS2X_DX11_FRAME_DIAG=1: per-present [dx11:present] deltas (prims/draws/
//        coveredPx/area/kicks), last-10-frame first-64-prim hash repeat rate,
//        and >500ms frame spike snapshots [dx11:spike].
//      PS2X_DX11_PRIM_DIAG=1: every 60 presents [dx11:primdiag] with frame
//        prims, vfuncCalls (N/A from this TU), Top-3 (type,fb,zb,tex) and
//        adjacent-frame vertex-hash multiset repeat rate.
//      PS2X_DX11_COVERED_PX=1: CPU top-left geometric coverage estimate
//        (pixel centers, scissor-clamped; ignores Z/alpha/ATST/FBMSK) summed
//        into coveredPx_ and appended to the [dx11] stats line.
//
// R8-3 (default-off A/B):
//      PS2X_DX11_INST_SLOT=0|1 (default 0): replaces the per-subbatch
//        slotCb Map(WRITE_DISCARD)/Unmap with a static per-instance identity
//        VB (SLOTID) + DrawInstanced StartInstanceLocation. The VS selects
//        absolute run slots via g_instMode; unsupported devices (feature
//        check) safely fall back to the slotCb path with a one-shot log.
//        The slotCb Map is also skipped when {first,probe,inst} is unchanged.
//      Critic fixes: fill-fail abortAt now uses runFailFirst_; legacy
//        flush resets g_slotBase to 0; frameWall is stamped after pullGpu;
//        [dx11:present] adds first64PrimOverlap (true per-prim multiset match)
//        while hash10Repeat keeps its aggregate-checksum-equality meaning.
//
// R9-1 G1 observation-only switches (all default-off; unset => exact baseline):
//      PS2X_DX11_HW_RT_SURVEY=1: pure counting survey of every submitted prim
//        (no rejection, no render change). Emits one or more
//        [dx11:hwrt_survey] lines per PS2X_DX11_SURVEY_EVERY presents
//        (default 60). Covers ZTST/zmask/ABE/ALPHA/ATST/AFAIL/fbpsm/zpsm
//        (incl. Z32 high-byte sampling)/TEX0+PSM/FB-Z-TEX page overlap/prim
//        type/independent reject counters, cumulative coverage funnel, and
//        commit-order predicted HW<->UAV resolve switches for 3 candidate
//        whitelists. See _diag/r9_b1_report.md for the field contract.
//      PS2X_DX11_SURVEY_EVERY=N: survey window cadence in presents (default 60).
//      R12 state-segment census (observation-only, rides the SAME
//      PS2X_DX11_HW_RT_SURVEY=1 switch and window, no new env var):
//        section=segA_strict        StrictState segments: W2 label + FBP/FBW/
//          FBPSM/ZBP/ZPSM + scissor + blend(ABE/ALPHA/FBA/PABE/FBMSK) + depth/
//          ATST/COLCLAMP/DTHE + TME/TEX0/CLUT/TEXA/size/filter + TEX1/CLAMP/
//          MIPTBP + FGE/FOGCOL + prim-other. Models a traditional Texture2D-
//          bound RT backend (GoW/VCS HwState style) draw ceiling.
//        section=segB_pipelineOnly  PipelineOnly segments: only W2 label +
//          FBP/FBW/FBPSM/ZBP/ZPSM + scissor + blend + depth/ATST/PS-variant +
//          TEX-FB/TEX-Z page overlap split; per-prim tex0/clut/clamp/fog/aref
//          stay in primsBuf slot data and do NOT split.
//        section=earlyz             W2 prims: ATE=0 || ATST=ALWAYS || (GEQUAL
//          && AREF==0) share (no discard -> Early-Z eligible) vs real discard.
//        Each seg line: segs/hwSegs/uavSegs/hwPrims/uavPrims/estDraws
//        (=hwSegs+uavPrims; UAV prims cost 1 Draw each), hwAvgLen/hwMaxLen,
//        hist=<HW segment length buckets>, attr=<first differing field that
//        closed each segment: uav/blend/depthAtst/scissor/tex0Clut/tex1Clamp/
//        fog/target/texFb/primType/iip/mode/xyoff/scan/frame> (primType..scan
//        are segA-only; segB never splits on them).
//      PS2X_DX11_UPD_DIAG=1: QPC decomposition of uploadRunSlots / slotCb /
//        legacy prim upload / other, plus bytes and runs. Emits
//        [dx11:upd_diag] every PS2X_DX11_UPD_EVERY presents (default 60).
//        Zero QPC calls when off.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "runtime/gs/gs_backend.h"

// Hack Ledger: PERF-VK-1 (same pattern as ps2_vk_gs_backend.cpp) -- need
// GSCpuBackend::m_clut to feed the CLUT slots; layout is unchanged.
#define private public
#include "runtime/gs/gs_cpu_backend.h"
#undef private

namespace GSMem
{
    const uint16_t *ExportPageTable(int idx, size_t *entries);
}

extern bool ps2xRdTakeoverOn(); // FEAT-RD12
extern bool g_rdCurDrawIsGeom;  // FEAT-RD18
extern void ps2xRdNoteClut(uint32_t tbp0, uint32_t tbw, uint32_t psm, uint32_t tw, uint32_t th, uint32_t cpsm, uint32_t csa, const uint16_t *clut512); // FEAT-RD3c

// W1 implements this in platform/ps2_sdl_platform.cpp (player-visible renderer
// failure message). Declared here so the DX11 GS backend can report a permanent
// init failure or a runtime device removal without touching the platform layer.
extern "C" void ps2xRendererFailureNotice(const char *stage, const char *detail);

// stderr is routed to NUL unless PS2X_VERBOSE_LOG=1 (ps2_runtime.cpp initStderrRedirection),
// so route the DX11 GS backend diagnostics through ps2xSafeLog (saved real stderr).
extern void ps2xSafeLog(const char *fmt, ...);

// Defined in ps2_memory.cpp (GS kick counter, incremented on each GS kick).
// Declared extern here for the R8-1 per-present kicks/presents ratio.
extern std::atomic<uint64_t> g_gsFrameKicks;

namespace
{
    constexpr uint32_t kVramSize = 4u * 1024u * 1024u;
    constexpr uint32_t kPrimStride = 80u; // uints per primitive, shared with the shaders
    // R9-2: kPrimStride counts uint32 words, so one prim slot is 320 bytes.
    // (The earlier "80 bytes" note in the G2a design was a unit error.)
    constexpr uint32_t kPrimBytes = kPrimStride * 4u;
    // Prim slots in the batched prim buffer: one DrawInstanced(4, N) covers N
    // primitives whose screen bboxes are pairwise disjoint (SV_InstanceID picks
    // the slot in both VS and PS).
    constexpr uint32_t kMaxBatchPrims = 256u;
    constexpr uint32_t kRunMaxPrims = 512u;  // max prims in one frontend SubmitRun
    constexpr uint32_t kSlotCbBytes = 16u;   // one uint slot-base cbuffer (HLSL packs to 16B)
    constexpr uint32_t kDefaultMaxClutSlots = 2048u; // 1 KB each (512 x u16)

    // fillPrimFields failure reasons (also the PS2X_DX11_SKIP_EMPTY bit index).
    enum FillFail : uint32_t
    {
        FILL_OK = 0,
        FILL_SPRITE_OUTSIDE = 1,
        FILL_SPRITE_EMPTY = 2,
        FILL_TRI_DEGEN = 3,
        FILL_TRI_BBOX_EMPTY = 4,
    };

    // Per-prim result of the run-level phase-1 fill (PS2X_DX11_RUNBATCH).
    struct RunSlotInfo
    {
        uint32_t fail = FILL_OK;
        int bx0 = 0, bx1 = 0, by0 = 0, by1 = 0;
    };

    // prim field indices (mirror of gs_draw.frag / gs_draw.vert)
    enum : uint32_t
    {
        X0 = 0, Y0 = 3, Z0 = 6, Q0 = 12, S0 = 15, T0 = 18, RGBA0 = 21, UV0 = 24, FOG0 = 27,
        FLAGS = 30, OFX = 31, OFY = 32, SCX0 = 33, SCX1 = 34, SCY0 = 35, SCY1 = 36,
        FBP = 37, FBW = 38, FPSM = 39, FBMSK = 40, ZBP = 41, ZPSM = 42,
        TEST = 43, ALPHA = 44, ALPHAFIX = 45,
        TBP0 = 46, TBW = 47, TPSM = 48, TCC = 49, TFX = 50, CPSM = 51, CSM = 52, CSA = 53,
        TEXW = 54, TEXH = 55, CLAMP_LO = 56, CLAMP_HI = 57, TA0 = 58, AEM = 59, TA1 = 60, FOGRGB = 61,
        BBOX = 62, SPR_UX0 = 66, SPR_UY0 = 67, SPR_SPANX = 68, SPR_SPANY = 69,
        SPR_U0F = 70, SPR_V0F = 71, SPR_U1F = 72, SPR_V1F = 73, SPR_W = 74, SPR_H = 75, SPR_Z = 76, FBA = 77, CLUTSLOT = 78
    };
    enum : uint32_t
    {
        F_SPRITE = 1, F_IIP = 2, F_TME = 4, F_FST = 8, F_FGE = 16, F_ABE = 32, F_PABE = 64, F_LINEAR = 128, F_ZMASK = 256
    };

    uint32_t fbits(float f)
    {
        uint32_t u;
        std::memcpy(&u, &f, 4);
        return u;
    }

    inline int clampInt(int v, int lo, int hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    float fabsQ(float q) { return (std::fabs(q) > 1.0e-8f) ? q : 1.0f; }

    // PERF-HW: page-granular (8 KB GS page, 512 pages in 4 MB) dirty sets (same as VK backend)
    struct PageSet
    {
        uint64_t w[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        bool any() const
        {
            for (uint64_t x : w)
                if (x)
                    return true;
            return false;
        }
        void clear()
        {
            for (uint64_t &x : w)
                x = 0;
        }
        void setAll()
        {
            for (uint64_t &x : w)
                x = ~0ull;
        }
        void set(uint32_t p) { w[(p >> 6) & 7u] |= 1ull << (p & 63u); }
        bool test(uint32_t p) const { return ((w[(p >> 6) & 7u] >> (p & 63u)) & 1ull) != 0ull; }
        void orWith(const PageSet &o)
        {
            for (int i = 0; i < 8; ++i)
                w[i] |= o.w[i];
        }
        void andNot(const PageSet &o)
        {
            for (int i = 0; i < 8; ++i)
                w[i] &= ~o.w[i];
        }
        bool intersects(const PageSet &o) const
        {
            for (int i = 0; i < 8; ++i)
                if ((w[i] & o.w[i]) != 0ull)
                    return true;
            return false;
        }
    };

    void pageDims(uint32_t psm, uint32_t &pw, uint32_t &ph)
    {
        switch (psm)
        {
        case 2: case 10: case 50: case 58: pw = 64; ph = 64; break;
        case 19: pw = 128; ph = 64; break;
        case 20: pw = 128; ph = 128; break;
        default: pw = 64; ph = 32; break;
        }
    }

    void rowsRange(uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t y0, uint32_t y1, uint32_t &lo, uint32_t &hi)
    {
        uint32_t pw, ph;
        pageDims(psm, pw, ph);
        const uint32_t pagesPerRow = std::max(1u, (std::max(bw, 1u) * 64u) / pw);
        const uint64_t base = static_cast<uint64_t>(baseBlock) * 256u;
        const uint64_t l = base + static_cast<uint64_t>(y0 / ph) * pagesPerRow * 8192u;
        const uint64_t h = base + static_cast<uint64_t>(y1 / ph + 1u) * pagesPerRow * 8192u;
        if (h > kVramSize || l >= kVramSize)
        {
            lo = 0;
            hi = kVramSize;
            return;
        }
        lo = static_cast<uint32_t>(l);
        hi = static_cast<uint32_t>(h);
    }

    void pagesForRect(PageSet &out, uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1)
    {
        uint32_t pw, ph;
        pageDims(psm, pw, ph);
        const uint32_t pagesPerRow = std::max(1u, (std::max(bw, 1u) * 64u) / pw);
        const uint32_t basePage = baseBlock / 32u;
        const uint32_t r0 = y0 / ph, r1 = y1 / ph, c0 = x0 / pw, c1 = x1 / pw;
        if (r1 < r0 || c1 < c0 || static_cast<uint64_t>(r1 - r0 + 1u) * (c1 - c0 + 1u) > 4096u)
        {
            out.setAll();
            return;
        }
        for (uint32_t rr = r0; rr <= r1; ++rr)
            for (uint32_t cc = c0; cc <= c1; ++cc)
                out.set((basePage + rr * pagesPerRow + cc) & 511u);
    }

    bool isFramePsm(uint32_t p) { return p == 0 || p == 1 || p == 2 || p == 10; }
    bool isZPsm(uint32_t p) { return p == 48 || p == 49 || p == 50 || p == 58; }
    bool isTexPsm(uint32_t p)
    {
        return p == 0 || p == 1 || p == 2 || p == 10 || p == 19 || p == 20 || p == 27 || p == 36 || p == 44 || isZPsm(p);
    }
    bool isIndexedPsm(uint32_t p) { return p == 19 || p == 20 || p == 27 || p == 36 || p == 44; }

    // R9-1 G1: per-prim feature snapshot for the HW_RT_SURVEY pure counting
    // pass. All fields are raw GS register values / derived booleans; this
    // function never mutates state and never rejects a prim. Geometry mirrors
    // fillPrimFields() (same ofx/ofy, scissor clamp, degenerate threshold) so
    // page-overlap sampling matches the real draw path.
    struct SurveyFeat
    {
        uint8_t type = 0;
        uint8_t ztst = 0, zte = 0, zmask = 0;
        uint8_t abe = 0, ate = 0, atst = 0, afail = 0;
        uint8_t fbpsm = 0, zpsm = 0, tme = 0, texpsm = 0;
        uint16_t fbp = 0, fbw = 0, zbp = 0; // raw FRAME/ZBUF bases/widths for target-switch detection
        uint64_t targetKey = 0; // fbp|fbw<<16|zbp<<32|fbpsm<<48|zpsm<<56
        uint8_t z32hi = 0, z32hiByte = 0;
        uint8_t alphaA = 0, alphaB = 0, alphaC = 0, alphaD = 0;
        uint8_t alphaKind = 0, fixNz = 0, srcAgt128 = 0;
        uint8_t texFbOvl = 0, texZOvl = 0, fbzPageOvl = 0, fbzSameBase = 0;
        uint8_t date = 0, pabe = 0, fba = 0, fge = 0, dthe = 0, colclamp = 0;
        uint8_t fbmsk = 0, scissorBad = 0, texCfgBad = 0;
        uint8_t geomFail = 0; // 0 ok, 1 sprite-outside, 2 sprite-empty, 3 tri-degen, 4 bbox-empty
        uint8_t tri = 0;
    };

    // R12: state-segment census (survey-only; rides hwSurvey_, no render
    // change). Two keys answer the two architecture questions in one run:
    //   segA (StrictState)  = a traditional Texture2D-bound RT backend's draw
    //                         state (GoW/VCS HwState style): every texture /
    //                         CLUT / clamp / fog / prim-mode change splits.
    //   segB (PipelineOnly) = primsBuf-driven HW_RT: only OM/RS pipeline
    //                         state, the W2 (HW<->UAV) label and TEX-FB/TEX-Z
    //                         page overlap split; per-prim tex0/clut/clamp/
    //                         fog/aref stay in slot data and do NOT split.
    enum SegAttr : uint8_t
    {
        SEG_ATTR_UAV = 0,        // W2 (HW_RT) label flip (HW<->UAV)
        SEG_ATTR_BLEND = 1,      // ABE / ALPHA / FBA / PABE / FBMSK
        SEG_ATTR_DEPTH_ATST = 2, // ZTE/ZTST/ZMASK / ATE/ATST/AREF/AFAIL/DATE / COLCLAMP / DTHE
        SEG_ATTR_SCISSOR = 3,
        SEG_ATTR_TEX0_CLUT = 4,  // segA only: TME / TEX0 / CLUT / TEXA / tex size+filter
        SEG_ATTR_TEX1_CLAMP = 5, // segA only: TEX1 / CLAMP / MIPTBP1/2
        SEG_ATTR_FOG = 6,        // segA only: FGE / FOGCOL rgb
        SEG_ATTR_TARGET = 7,     // FBP/FBW/FBPSM / ZBP/ZPSM
        SEG_ATTR_TEXFB = 8,      // TEX-FB / TEX-Z page overlap flags
        // segA only: the old "other" bucket, split so the attribution names the
        // actual culprit (prim topology bits vs flat-shading vs mode bits).
        SEG_ATTR_PRIMTYPE = 9,   // prim.type (tri list/strip/fan/sprite/...)
        SEG_ATTR_IIP = 10,       // prim.iip (flat vs gouraud)
        SEG_ATTR_MODE = 11,      // prim.aa1 / fst / ctxt / fix
        SEG_ATTR_XYOFF = 12,     // xyoffset.ofx / ofy
        SEG_ATTR_SCAN = 13,      // scanmsk / dimx
        SEG_ATTR_FRAME = 14,     // frame boundary (surveyEndFrame closes the tail)
        SEG_ATTR_COUNT = 15
    };
    static constexpr uint32_t kSegBuckets = 12u;

    struct SegSnap
    {
        uint32_t uav = 0; // 1 = W2 HW_RT eligible, 0 = UAV path
        // target
        uint32_t fbp = 0, fbw = 0, fbpsm = 0;
        uint32_t zbp = 0, zpsm = 0, zmask = 0;
        // rasterizer
        uint32_t sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
        // blend group (OM)
        uint32_t abe = 0, fba = 0, pabe = 0, fbmsk = 0;
        uint64_t alpha = 0;
        // depth / ATST / PS-variant group (DSS + PS)
        uint32_t zte = 0, ztst = 0;
        uint32_t ate = 0, atst = 0, aref = 0, afail = 0, date = 0;
        uint32_t colclamp = 0, dthe = 0;
        // TEX-FB / TEX-Z page overlap
        uint32_t texFbOvl = 0, texZOvl = 0;
        // ---- segA (StrictState) only ----
        uint32_t tme = 0;
        uint32_t tbp0 = 0, cbp = 0;
        uint32_t tbw = 0, texpsm = 0, tw = 0, th = 0, tcc = 0, tfx = 0;
        uint32_t cpsm = 0, csm = 0, csa = 0, cld = 0;
        uint32_t texclut = 0; // cbw | cou<<8 | cov<<16
        uint32_t texaT0 = 0, texaAem = 0, texaT1 = 0;
        uint32_t texW = 0, texH = 0, linearFilter = 0;
        uint64_t tex1 = 0, clamp = 0, miptbp1 = 0, miptbp2 = 0;
        uint32_t fge = 0, fogR = 0, fogG = 0, fogB = 0;
        uint32_t primType = 0, iip = 0, aa1 = 0, fst = 0, ctxt = 0, fix = 0;
        uint32_t ofx = 0, ofy = 0;
        uint64_t scanmsk = 0, dimx = 0;
    };

    static SegSnap surveyMakeSegSnap(const GSDrawState &st, const SurveyFeat &f,
                                     uint32_t w2)
    {
        SegSnap s;
        const GSContext &ctx = st.context;
        s.uav = w2;
        s.fbp = ctx.frame.fbp;
        s.fbw = ctx.frame.fbw;
        s.fbpsm = ctx.frame.psm;
        s.zbp = ctx.zbuf.zbp;
        s.zpsm = ctx.zbuf.psm;
        s.zmask = ctx.zbuf.zmask ? 1u : 0u;
        s.sx0 = ctx.scissor.x0;
        s.sy0 = ctx.scissor.y0;
        s.sx1 = ctx.scissor.x1;
        s.sy1 = ctx.scissor.y1;
        s.abe = st.prim.abe ? 1u : 0u;
        s.fba = static_cast<uint32_t>(ctx.fba & 1u);
        s.pabe = f.pabe;
        s.fbmsk = ctx.frame.fbmsk;
        s.alpha = ctx.alpha;
        s.zte = static_cast<uint32_t>((ctx.test >> 16) & 1u);
        s.ztst = static_cast<uint32_t>((ctx.test >> 17) & 3u);
        s.ate = f.ate;
        s.atst = f.atst;
        s.aref = static_cast<uint32_t>((ctx.test >> 4) & 0xFFu);
        s.afail = f.afail;
        s.date = f.date;
        s.colclamp = f.colclamp;
        s.dthe = f.dthe;
        s.texFbOvl = f.texFbOvl;
        s.texZOvl = f.texZOvl;
        s.tme = st.prim.tme ? 1u : 0u;
        s.tbp0 = ctx.tex0.tbp0;
        s.cbp = ctx.tex0.cbp;
        s.tbw = ctx.tex0.tbw;
        s.texpsm = ctx.tex0.psm;
        s.tw = ctx.tex0.tw;
        s.th = ctx.tex0.th;
        s.tcc = ctx.tex0.tcc;
        s.tfx = ctx.tex0.tfx;
        s.cpsm = ctx.tex0.cpsm;
        s.csm = ctx.tex0.csm;
        s.csa = ctx.tex0.csa;
        s.cld = ctx.tex0.cld;
        s.texclut = static_cast<uint32_t>(st.texclut.cbw) |
                    (static_cast<uint32_t>(st.texclut.cou) << 8) |
                    (static_cast<uint32_t>(st.texclut.cov) << 16);
        s.texaT0 = st.texa.ta0;
        s.texaAem = st.texa.aem ? 1u : 0u;
        s.texaT1 = st.texa.ta1;
        s.texW = st.textureWidth;
        s.texH = st.textureHeight;
        s.linearFilter = st.linearFilter ? 1u : 0u;
        s.tex1 = ctx.tex1;
        s.clamp = ctx.clamp;
        s.miptbp1 = ctx.miptbp1;
        s.miptbp2 = ctx.miptbp2;
        s.fge = st.prim.fge ? 1u : 0u;
        s.fogR = st.fogR;
        s.fogG = st.fogG;
        s.fogB = st.fogB;
        s.primType = static_cast<uint32_t>(st.prim.type);
        s.iip = st.prim.iip ? 1u : 0u;
        s.aa1 = st.prim.aa1 ? 1u : 0u;
        s.fst = st.prim.fst ? 1u : 0u;
        s.ctxt = st.prim.ctxt ? 1u : 0u;
        s.fix = st.prim.fix ? 1u : 0u;
        s.ofx = ctx.xyoffset.ofx;
        s.ofy = ctx.xyoffset.ofy;
        s.scanmsk = st.scanmsk;
        s.dimx = st.dimx;
        return s;
    }

    // First differing field in the report's attribution order; returns
    // SEG_ATTR_COUNT when the two snapshots are equal for this key.
    static uint8_t surveySegDiffB(const SegSnap &p, const SegSnap &c)
    {
        if (p.uav != c.uav) return SEG_ATTR_UAV;
        if (p.abe != c.abe || p.alpha != c.alpha || p.fba != c.fba ||
            p.pabe != c.pabe || p.fbmsk != c.fbmsk) return SEG_ATTR_BLEND;
        if (p.zte != c.zte || p.ztst != c.ztst || p.zmask != c.zmask ||
            p.ate != c.ate || p.atst != c.atst || p.aref != c.aref ||
            p.afail != c.afail || p.date != c.date ||
            p.colclamp != c.colclamp || p.dthe != c.dthe) return SEG_ATTR_DEPTH_ATST;
        if (p.sx0 != c.sx0 || p.sy0 != c.sy0 || p.sx1 != c.sx1 ||
            p.sy1 != c.sy1) return SEG_ATTR_SCISSOR;
        if (p.texFbOvl != c.texFbOvl || p.texZOvl != c.texZOvl) return SEG_ATTR_TEXFB;
        if (p.fbp != c.fbp || p.fbw != c.fbw || p.fbpsm != c.fbpsm ||
            p.zbp != c.zbp || p.zpsm != c.zpsm) return SEG_ATTR_TARGET;
        return SEG_ATTR_COUNT;
    }

    static uint8_t surveySegDiffA(const SegSnap &p, const SegSnap &c)
    {
        if (p.uav != c.uav) return SEG_ATTR_UAV;
        if (p.abe != c.abe || p.alpha != c.alpha || p.fba != c.fba ||
            p.pabe != c.pabe || p.fbmsk != c.fbmsk) return SEG_ATTR_BLEND;
        if (p.zte != c.zte || p.ztst != c.ztst || p.zmask != c.zmask ||
            p.ate != c.ate || p.atst != c.atst || p.aref != c.aref ||
            p.afail != c.afail || p.date != c.date ||
            p.colclamp != c.colclamp || p.dthe != c.dthe) return SEG_ATTR_DEPTH_ATST;
        if (p.sx0 != c.sx0 || p.sy0 != c.sy0 || p.sx1 != c.sx1 ||
            p.sy1 != c.sy1) return SEG_ATTR_SCISSOR;
        if (p.tme != c.tme || p.tbp0 != c.tbp0 || p.cbp != c.cbp ||
            p.tbw != c.tbw || p.texpsm != c.texpsm || p.tw != c.tw ||
            p.th != c.th || p.tcc != c.tcc || p.tfx != c.tfx ||
            p.cpsm != c.cpsm || p.csm != c.csm || p.csa != c.csa ||
            p.cld != c.cld || p.texclut != c.texclut ||
            p.texaT0 != c.texaT0 || p.texaAem != c.texaAem ||
            p.texaT1 != c.texaT1 || p.texW != c.texW || p.texH != c.texH ||
            p.linearFilter != c.linearFilter) return SEG_ATTR_TEX0_CLUT;
        if (p.tex1 != c.tex1 || p.clamp != c.clamp ||
            p.miptbp1 != c.miptbp1 || p.miptbp2 != c.miptbp2) return SEG_ATTR_TEX1_CLAMP;
        if (p.fge != c.fge || p.fogR != c.fogR || p.fogG != c.fogG ||
            p.fogB != c.fogB) return SEG_ATTR_FOG;
        if (p.fbp != c.fbp || p.fbw != c.fbw || p.fbpsm != c.fbpsm ||
            p.zbp != c.zbp || p.zpsm != c.zpsm) return SEG_ATTR_TARGET;
        if (p.texFbOvl != c.texFbOvl || p.texZOvl != c.texZOvl) return SEG_ATTR_TEXFB;
        if (p.primType != c.primType) return SEG_ATTR_PRIMTYPE;
        if (p.iip != c.iip) return SEG_ATTR_IIP;
        if (p.aa1 != c.aa1 || p.fst != c.fst || p.ctxt != c.ctxt ||
            p.fix != c.fix) return SEG_ATTR_MODE;
        if (p.ofx != c.ofx || p.ofy != c.ofy) return SEG_ATTR_XYOFF;
        if (p.scanmsk != c.scanmsk || p.dimx != c.dimx) return SEG_ATTR_SCAN;
        return SEG_ATTR_COUNT;
    }

    // alphaKind: 0=ABE off, 1=standard src-over, 2=additive, 3=anything else
    // (fixed/dest alpha, inverted, subtract, ...). The project's rmw()
    // implements out = (A-B)*C/128 + D with A/B/D selectors 0=Cs,1=Cd,else=0
    // (HLSL L1060-1063; CPU twin gs_cpu_backend.cpp L2105-2107). Under that
    // formula src-over Cs*As+Cd*(1-As) is (A=Cs,B=Cd,C=As,D=Cd) = (0,1,0,1)
    // i.e. ALPHA=0x44 (CPU shortcut comment gs_cpu_backend.cpp L3240-3243);
    // additive Cs*As+Cd is (0,2,0,1). Raw selectors are still recorded
    // separately because the code maps selector 2/3 both to constant 0.
    void surveyComputeFeat(const GSDrawState &st, const GSVertex *verts, uint32_t vc,
                           SurveyFeat &f)
    {
        const GSContext &ctx = st.context;
        f.type = static_cast<uint8_t>(st.prim.type);
        f.tri = (st.prim.type == GS_PRIM_TRIANGLE ||
                 st.prim.type == GS_PRIM_TRISTRIP ||
                 st.prim.type == GS_PRIM_TRIFAN) ? 1u : 0u;
        f.ztst = static_cast<uint8_t>((ctx.test >> 17) & 3u);
        f.zte = static_cast<uint8_t>((ctx.test >> 16) & 1u);
        f.zmask = ctx.zbuf.zmask ? 1u : 0u;
        f.abe = st.prim.abe ? 1u : 0u;
        f.ate = static_cast<uint8_t>(ctx.test & 1u);
        f.atst = static_cast<uint8_t>((ctx.test >> 1) & 7u);
        f.afail = static_cast<uint8_t>((ctx.test >> 12) & 3u);
        f.fbpsm = static_cast<uint8_t>(ctx.frame.psm);
        f.zpsm = static_cast<uint8_t>(ctx.zbuf.psm);
        f.fbp = static_cast<uint16_t>(ctx.frame.fbp);
        f.fbw = static_cast<uint16_t>(ctx.frame.fbw);
        f.zbp = static_cast<uint16_t>(ctx.zbuf.zbp);
        f.targetKey = static_cast<uint64_t>(f.fbp) |
                      (static_cast<uint64_t>(f.fbw) << 16) |
                      (static_cast<uint64_t>(f.zbp) << 32) |
                      (static_cast<uint64_t>(f.fbpsm) << 48) |
                      (static_cast<uint64_t>(f.zpsm) << 56);
        f.tme = st.prim.tme ? 1u : 0u;
        f.texpsm = static_cast<uint8_t>(ctx.tex0.psm);
        f.date = static_cast<uint8_t>((ctx.test >> 14) & 1u);
        f.pabe = st.pabe ? 1u : 0u;
        f.fba = static_cast<uint8_t>(ctx.fba & 1u);
        f.fge = st.prim.fge ? 1u : 0u;
        f.dthe = st.dthe ? 1u : 0u;
        f.colclamp = st.colclamp ? 1u : 0u;
        f.fbmsk = ctx.frame.fbmsk ? 1u : 0u;
        f.scissorBad = (ctx.scissor.x1 > 2047u || ctx.scissor.y1 > 2047u ||
                        ctx.scissor.x0 > ctx.scissor.x1 ||
                        ctx.scissor.y0 > ctx.scissor.y1) ? 1u : 0u;

        const uint64_t alpha = ctx.alpha;
        f.alphaA = static_cast<uint8_t>(alpha & 3u);
        f.alphaB = static_cast<uint8_t>((alpha >> 2) & 3u);
        f.alphaC = static_cast<uint8_t>((alpha >> 4) & 3u);
        f.alphaD = static_cast<uint8_t>((alpha >> 6) & 3u);
        f.fixNz = ((alpha >> 32) & 0xFFu) ? 1u : 0u;
        if (f.abe)
        {
            if (f.alphaA == 0u && f.alphaB == 1u && f.alphaC == 0u && f.alphaD == 1u)
                f.alphaKind = 1; // src-over Cs*As + Cd*(1-As), ALPHA=0x44
            else if (f.alphaA == 0u && f.alphaB == 2u && f.alphaC == 0u && f.alphaD == 1u)
                f.alphaKind = 2; // additive Cs*As + Cd
            else
                f.alphaKind = 3;
        }

        const bool texPsmOk = isTexPsm(ctx.tex0.psm);
        const bool indexedClutOk =
            !isIndexedPsm(ctx.tex0.psm) ||
            ctx.tex0.cpsm == 0u || ctx.tex0.cpsm == 1u ||
            ctx.tex0.cpsm == 2u || ctx.tex0.cpsm == 10u;
        f.texCfgBad = (st.prim.tme &&
                       (!texPsmOk || !indexedClutOk ||
                        st.textureWidth == 0u || st.textureHeight == 0u)) ? 1u : 0u;

        // Vertex-level source alpha and Z high-byte sampling. GSVertex.z is a
        // double holding the integer PS2 Z (exact for <2^53); the high 8 bits
        // of a Z32 value are what D32F would truncate.
        const uint32_t nV = std::min<uint32_t>(vc, 3u);
        uint8_t aMax = 0;
        for (uint32_t i = 0; i < nV; ++i)
        {
            if (verts[i].a > aMax)
                aMax = verts[i].a;
            if (f.zpsm == 48u)
            {
                const double zd = verts[i].z;
                const uint32_t zi = zd > 0.0 ? static_cast<uint32_t>(zd) : 0u;
                const uint8_t hi = static_cast<uint8_t>((zi >> 24) & 0xFFu);
                if (hi != 0u)
                {
                    f.z32hi = 1;
                    if (hi > f.z32hiByte)
                        f.z32hiByte = hi;
                }
            }
        }
        f.srcAgt128 = (aMax > 128u) ? 1u : 0u;

        // Clamped bbox (same math as fillPrimFields).
        const int ofx = static_cast<int>(ctx.xyoffset.ofx >> 4);
        const int ofy = static_cast<int>(ctx.xyoffset.ofy >> 4);
        int bx0 = 0, bx1 = 0, by0 = 0, by1 = 0;
        bool geomValid = false;
        if (st.prim.type == GS_PRIM_SPRITE)
        {
            if (vc >= 2u)
            {
                const GSVertex &v0 = verts[0];
                const GSVertex &v1 = verts[1];
                int x0 = static_cast<int>(v0.x) - ofx;
                int y0 = static_cast<int>(v0.y) - ofy;
                int x1 = static_cast<int>(v1.x) - ofx;
                int y1 = static_cast<int>(v1.y) - ofy;
                if (x0 > x1) std::swap(x0, x1);
                if (y0 > y1) std::swap(y0, y1);
                const int spanX = std::max(1, x1 - x0);
                const int spanY = std::max(1, y1 - y0);
                const int ux1 = x0 + spanX - 1;
                const int uy1 = y0 + spanY - 1;
                if (ux1 < ctx.scissor.x0 || x0 > ctx.scissor.x1 ||
                    uy1 < ctx.scissor.y0 || y0 > ctx.scissor.y1)
                {
                    f.geomFail = 1;
                }
                else
                {
                    bx0 = clampInt(x0, ctx.scissor.x0, ctx.scissor.x1);
                    bx1 = clampInt(ux1, ctx.scissor.x0, ctx.scissor.x1);
                    by0 = clampInt(y0, ctx.scissor.y0, ctx.scissor.y1);
                    by1 = clampInt(uy1, ctx.scissor.y0, ctx.scissor.y1);
                    if (bx0 > bx1 || by0 > by1)
                        f.geomFail = 2;
                    else
                        geomValid = true;
                }
            }
        }
        else if (vc >= 3u)
        {
            const GSVertex &v0 = verts[0];
            const GSVertex &v1 = verts[1];
            const GSVertex &v2 = verts[2];
            const float fx0 = v0.x - static_cast<float>(ofx);
            const float fy0 = v0.y - static_cast<float>(ofy);
            const float fx1 = v1.x - static_cast<float>(ofx);
            const float fy1 = v1.y - static_cast<float>(ofy);
            const float fx2 = v2.x - static_cast<float>(ofx);
            const float fy2 = v2.y - static_cast<float>(ofy);
            float mnX = fx0, mxX = fx0, mnY = fy0, mxY = fy0;
            if (fx1 < mnX) mnX = fx1;
            if (fx2 < mnX) mnX = fx2;
            if (mxX < fx1) mxX = fx1;
            if (mxX < fx2) mxX = fx2;
            if (fy1 < mnY) mnY = fy1;
            if (fy2 < mnY) mnY = fy2;
            if (mxY < fy1) mxY = fy1;
            if (mxY < fy2) mxY = fy2;
            int minX = static_cast<int>(std::floor(mnX));
            int maxX = static_cast<int>(std::ceil(mxX));
            int minY = static_cast<int>(std::floor(mnY));
            int maxY = static_cast<int>(std::ceil(mxY));
            minX = clampInt(minX, ctx.scissor.x0, ctx.scissor.x1);
            maxX = clampInt(maxX, ctx.scissor.x0, ctx.scissor.x1);
            minY = clampInt(minY, ctx.scissor.y0, ctx.scissor.y1);
            maxY = clampInt(maxY, ctx.scissor.y0, ctx.scissor.y1);
            const float denom = (fy1 - fy2) * (fx0 - fx2) + (fx2 - fx1) * (fy0 - fy2);
            if (std::fabs(denom) < 0.001f)
                f.geomFail = 3;
            else
            {
                bx0 = minX; bx1 = maxX; by0 = minY; by1 = maxY;
                if (bx0 > bx1 || by0 > by1)
                    f.geomFail = 4;
                else
                    geomValid = true;
            }
        }

        if (geomValid)
        {
            PageSet fbPages, zPages, texPages;
            pagesForRect(fbPages, ctx.frame.fbp << 5u, ctx.frame.fbw, ctx.frame.psm,
                         bx0, bx1, by0, by1);
            // Mirror gpuDraw/accumulateRunSlot: Z pages are tracked only when
            // depth is writable (zmask=0).
            if (!ctx.zbuf.zmask)
                pagesForRect(zPages, ctx.zbuf.zbp << 5u, ctx.frame.fbw, ctx.zbuf.psm,
                             bx0, bx1, by0, by1);
            if (st.prim.tme && st.textureWidth > 0u && st.textureHeight > 0u)
                pagesForRect(texPages, ctx.tex0.tbp0 << 5u, ctx.tex0.tbw, ctx.tex0.psm,
                             0u, st.textureWidth - 1u, 0u, st.textureHeight - 1u);
            for (uint32_t pg = 0; pg < 512u; ++pg)
            {
                if (texPages.test(pg) && fbPages.test(pg))
                    f.texFbOvl = 1;
                if (texPages.test(pg) && zPages.test(pg))
                    f.texZOvl = 1;
                if (fbPages.test(pg) && zPages.test(pg))
                    f.fbzPageOvl = 1;
            }
            if (ctx.frame.fbp == ctx.zbuf.zbp)
                f.fbzSameBase = 1;
        }
    }

    // Candidate whitelist predicates (survey-only; never used to reject).
    //
    // G1.5 commander ruling (agx_reply_r9_step1.md section 1.2, 2026-12-17):
    //   w2_alpha = 总指挥 G1.5 批准的首版 M2 白名单（含 FGE/COLCLAMP/ABE kind1/ATST 规则）
    // COLCLAMP=1 is safe (D3D11 UNORM saturates), FGE is safe (the PS adds 2
    // fog instructions), ABE kind1 (standard src-over ALPHA=0x44) is the
    // only allowed blend, and the ATST/AFAIL rule is the OR implemented by
    // surveyAtstRule(). AFAIL=KEEP is only a pass condition when ATST is not
    // ALWAYS: ATST=ALWAYS must pass unconditionally so an ALWAYS prim whose
    // afail is FB_ONLY/ZB_ONLY/RGB_ONLY is never wrongly killed.
    bool surveyAtstRule(const SurveyFeat &f, bool allowZbOnly)
    {
        if (!f.ate)
            return true; // ATE=0: alpha test disabled
        if (f.atst == 1u) // ATST=ALWAYS: pass regardless of AFAIL (G1.5)
            return true;
        if (f.afail == 0u) // AFAIL=KEEP (hardware discard equivalent)
            return true;
        if (allowZbOnly && f.afail == 2u) // AFAIL=ZB_ONLY (experimental W3 only)
            return true;
        return false;
    }
    // G1.5: FGE and COLCLAMP=1 are released from the safety exclusion.
    // Still forbidden: DATE / PABE / FBA / DTHE / FBMSK / scissorBad /
    // texCfgBad. TEX-FB/TEX-Z overlap is NOT checked here: W1/W2/W3 check
    // !texFbOvl/!texZOvl explicitly in their own predicates.
    bool surveySafety(const SurveyFeat &f)
    {
        return !f.date && !f.pabe && !f.fba && !f.dthe &&
               !f.fbmsk && !f.scissorBad && !f.texCfgBad;
    }
    // W1 baseline (M2 candidate, NOT M1 approved): strict ABE=0 alpha subset.
    // G1.5: FGE/COLCLAMP are now allowed through surveySafety; the ABE=0
    // rule itself is unchanged. CT32 + Z24/Z32 clean + no tex overlap +
    // ATST/AFAIL OR rule.
    bool surveyW1(const SurveyFeat &f)
    {
        return f.tri && f.fbpsm == 0u &&
               (f.zpsm == 48u || f.zpsm == 49u) && !f.z32hi &&
               !f.texFbOvl && !f.texZOvl &&
               surveyAtstRule(f, false) && f.abe == 0u && surveySafety(f);
    }
    // w2_alpha = 总指挥 G1.5 批准的首版 M2 白名单（含 FGE/COLCLAMP/ABE kind1/ATST 规则）
    // Exact predicate (all terms ANDed):
    //   tri && fbpsm==0(CT32) && zpsm in {48,49} && !z32hi &&
    //   !texFbOvl && !texZOvl && !texCfgBad &&
    //   (ate==0 || atst==1(ALWAYS) || afail==0(KEEP)) &&
    //   (abe==0 || alphaKind==1) && surveySafety(f)
    // surveySafety already releases fge/colclamp and keeps date/pabe/fba/
    // dthe/fbmsk/scissorBad/texCfgBad forbidden. The explicit !texCfgBad is
    // redundant with surveySafety but kept literal for the G1.5 audit.
    // G1.5 tightened alpha from the G1 kind1+kind2 set to kind1 ONLY:
    // additive kind2 stays out of the approved first M2 whitelist.
    bool surveyW2(const SurveyFeat &f)
    {
        const bool alphaOk = f.abe == 0u || f.alphaKind == 1u;
        return f.tri && f.fbpsm == 0u &&
               (f.zpsm == 48u || f.zpsm == 49u) && !f.z32hi &&
               !f.texFbOvl && !f.texZOvl && !f.texCfgBad &&
               surveyAtstRule(f, false) && alphaOk && surveySafety(f);
    }
    // W3 experimental candidate (NOT approved by G1.5; the first M2 does not
    // implement AFAIL=ZB_ONLY). It keeps the pre-G1.5 G1 alpha base
    // (kind1+kind2) and adds the ZB_ONLY AFAIL extension; its coverage is
    // informational only and must not be read as the approved W2 number.
    bool surveyW3(const SurveyFeat &f) // G1 W2 base + experimental AFAIL=ZB_ONLY
    {
        const bool alphaOk = f.abe == 0u || f.alphaKind == 1u || f.alphaKind == 2u;
        return f.tri && f.fbpsm == 0u &&
               (f.zpsm == 48u || f.zpsm == 49u) && !f.z32hi &&
               !f.texFbOvl && !f.texZOvl &&
               surveyAtstRule(f, true) && alphaOk && surveySafety(f);
    }

    // w0_m1: PURE PREDICTION that mirrors the CURRENT M1 hwEvaluate()
    // acceptance (ps2_dx11_gs_backend.cpp, symbol hwEvaluate). It is NOT a
    // new M2 whitelist and must not be read as "M1 already accepts these".
    // Differences from the live code (documented in r9_b1_report.md §4):
    //  - hwEvaluate runs only on fill-success prims inside gpuDraw/
    //    accumulateRunSlot; this predictor runs on every Submit-entry prim
    //    (denominator includes fill failures / RD takeover / replay attempts).
    //  - M1 TEX overlap is against the dynamic hwOwned_/batchColor_/batchZ_
    //    union of the active batch; here we only have the current prim's own
    //    bbox page sets (texFbOvl/texZOvl), so the overlap term is an
    //    approximation and may under-count batch-level collisions.
    //  - M1 does NOT check zpsm/texCfg(CLUT/size); those are run-level rejects
    //    (runBegin) and are intentionally absent here.
    bool surveyW0M1(const SurveyFeat &f)
    {
        if (!f.tri)
            return false;
        if (f.fbpsm != 0u) // HW_R_FBP_PSM: CT32 only
            return false;
        if (!f.zmask || f.ztst != 1u) // HW_R_Z_WRITE: no Z write + ALWAYS test
            return false;
        if (f.date) // HW_R_DATE
            return false;
        if (f.abe) // HW_R_ABE
            return false;
        if (f.pabe) // HW_R_PABE
            return false;
        if (f.fba) // HW_R_FBA
            return false;
        if (f.ate) // HW_R_ATE (AFAIL half-update excluded by M1)
            return false;
        if (f.fge) // HW_R_FOG
            return false;
        if (f.dthe) // HW_R_DTHE
            return false;
        if (f.colclamp) // HW_R_COLCLAMP
            return false;
        if (f.fbmsk) // HW_R_FBMSK
            return false;
        if (f.scissorBad) // HW_R_SCISSOR
            return false;
        if (f.tme)
        {
            if (!isTexPsm(f.texpsm)) // HW_R_TEX_PSM
                return false;
            // Approximation of HW_R_TEX_OVERLAP (see comment above). Under
            // zmask=1 texZOvl is always 0 by construction; kept for symmetry.
            if (f.texFbOvl || f.texZOvl)
                return false;
        }
        return true;
    }

    void surveyAppendFmt(std::string &s, const char *fmt, ...)
    {
        va_list ap;
        va_start(ap, fmt);
        char buf[2048];
        const int n = std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        if (n > 0)
            s.append(buf, static_cast<size_t>(n));
    }

    // ---------------------------------------------------------------- shaders
    // HLSL SM5.0 port of vk/gs_draw.vert + vk/gs_draw.frag. Prim block is a
    // single-primitive StructuredBuffer (vPrim == 0); VRAM writes use one Draw
    // per primitive, so the plain 32-bit RMW stays race-free (16-bit PSMs keep
    // the atomic half-word RMW of the GLSL). Z interpolation is double-single.
    static const char kVsSrc[] = R"hlsl(
StructuredBuffer<uint> prims : register(t2);
// Run-batch slot base. SV_InstanceID restarts at 0 for every Draw call and
// does NOT include StartInstanceLocation, so the host passes the first slot
// index of the flushed contiguous batch here. Default 0 = legacy packed batch.
// g_probeMode: R8-1 PERF_PROBE; 1 = early-out (no vertex expansion), 2 unused
// in shaders (Draw is skipped on the CPU side). 0 = baseline behavior.
// g_instMode: R8-3 INST_SLOT; 1 = use the per-instance SLOTID identity VB
// (absolute run slot) instead of iid+g_slotBase.
cbuffer Cb : register(b0) { uint g_slotBase; uint g_probeMode; uint g_instMode; };

static const uint STRIDE = 80u;
static const uint BBOX = 62u;

struct VSOut
{
    float4 pos : SV_Position;
};

VSOut main(uint vid : SV_VertexID, uint iid : SV_InstanceID, uint slotIdx : SLOTID)
{
    VSOut o;
    if (g_probeMode != 0u)
    {
        // R8-1 probe=1: keep the Draw call / constant upload / state bind on
        // the CPU side, but produce no geometry and no PS invocation.
        o.pos = float4(0.0, 0.0, 0.0, 0.0);
        return o;
    }
    // One instance per primitive slot in the batched prim buffer.
    // R8-3: g_instMode=1 -> slotIdx is the absolute run-slot index (the
    // identity VB is offset by StartInstanceLocation); otherwise the
    // legacy local-iid + per-subbatch g_slotBase path.
    const uint base = (g_instMode != 0u)
        ? (slotIdx * STRIDE + BBOX)
        : ((iid + g_slotBase) * STRIDE + BBOX);
    const float minX = float(int(prims[base + 0u]));
    const float maxX = float(int(prims[base + 1u])) + 1.0;
    const float minY = float(int(prims[base + 2u]));
    const float maxY = float(int(prims[base + 3u])) + 1.0;
    const float2 corner[4] = { float2(minX, minY), float2(maxX, minY), float2(minX, maxY), float2(maxX, maxY) };
    const float2 p = corner[vid];
    // 2048x2048 viewport, D3D11 maps NDC y=+1 to the top row: ndc = p / 1024 - 1 (x),
    // ndc.y = 1 - p.y / 1024 (GS pixel y grows downward)
    o.pos = float4(p.x / 1024.0 - 1.0, 1.0 - p.y / 1024.0, 0.0, 1.0);
    return o;
}
)hlsl";

    // R14 Phase 1 (HW_RT W2 -> RT-first): real-geometry HW vertex shader.
    // DrawInstanced(6, count) with TRIANGLELIST. Each instance is one prim slot:
    //   TRIANGLE: verts 0..2 = the triangle; verts 3..5 collapse to vertex 0
    //             (zero-area degenerate triangle, no PS invocations).
    //   SPRITE:   quad = (x0,y0) + (w,h); verts 0..5 = two triangles.
    // SV_Position.z = PS2 Z * 2^-32 (Z < 2^24 enforced by hwEvaluate), w = 1
    // (screen-linear interpolation, matching the PS2 GS).
    static const char kHwVsSrc[] = R"hlsl(
StructuredBuffer<uint> prims : register(t2);
cbuffer Cb : register(b0) { uint g_slotBase; uint g_probeMode; uint g_instMode; };
static const uint STRIDE = 80u;
struct VSOut
{
    float4 pos : SV_Position;
    uint slot : TEXCOORD0;
};
float hwZFromDoubleBits(uint lo, uint hi)
{
    const uint sign = hi >> 31;
    const int e = int((hi >> 20) & 0x7FFu);
    if (e == 0)
        return 0.0;
    const uint top = 0x800000u | ((hi & 0xFFFFFu) << 3) | (lo >> 29);
    const int ex = (e - 1023) - 55; // z * 2^-32 = top * 2^(exp10 - 23 - 32)
    float f = float(top) * exp2(float(ex));
    return (sign != 0u) ? -f : f;
}
VSOut main(uint vid : SV_VertexID, uint iid : SV_InstanceID, uint slotIdx : SLOTID)
{
    VSOut o;
    o.slot = 0u;
    if (g_probeMode != 0u)
    {
        o.pos = float4(0.0, 0.0, 0.0, 0.0);
        return o;
    }
    const uint si = (g_instMode != 0u) ? slotIdx : (iid + g_slotBase);
    o.slot = si;
    const uint b = si * STRIDE;
    const uint flags = prims[b + 30u];
    const float ofx = float(int(prims[b + 31u]));
    const float ofy = float(int(prims[b + 32u]));
    float2 p;
    float z;
    if ((flags & 1u) != 0u)
    {
        const float x0 = float(int(prims[b + 66u]));
        const float y0 = float(int(prims[b + 67u]));
        const float w = asfloat(prims[b + 74u]);
        const float h = asfloat(prims[b + 75u]);
        const float2 corners[6] = {
            float2(0.0, 0.0), float2(1.0, 0.0), float2(0.0, 1.0),
            float2(1.0, 0.0), float2(1.0, 1.0), float2(0.0, 1.0)
        };
        const float2 c = corners[min(vid, 5u)];
        p = float2(x0 + c.x * w, y0 + c.y * h);
        z = float(prims[b + 76u]) * 2.3283064365386963e-10;
    }
    else
    {
        const uint vi = (vid < 3u) ? vid : 0u;
        p = float2(asfloat(prims[b + 0u + vi]) - ofx, asfloat(prims[b + 3u + vi]) - ofy);
        z = hwZFromDoubleBits(prims[b + 6u + vi * 2u], prims[b + 7u + vi * 2u]);
    }
    o.pos = float4(p.x / 1024.0 - 1.0, 1.0 - p.y / 1024.0, z, 1.0);
    return o;
}
)hlsl";

    // R15 ARCH-FIX: GPU-side page init (vram SRV t1 -> RTV color + DSV depth).
    // 1) HwAux uses uint4[4] (64 B each) + uint4 g_pages[128] (2048 B) to comply
    //    strictly with HLSL 16-byte cbuffer array-stride rules (fixes the R14
    //    uint[16] packing bug where g_fbp/g_fbw/g_zbp/g_zmask all read 0!).
    // 2) DrawInstanced(4, activePages, 0, 0) only launches actual dirty pages.
    // 3) kHwInitPsSrc reads vram via read-only SRV (t1), eliminating RTV+DSV+UAV stall.
    static const char kHwInitVsSrc[] = R"hlsl(
cbuffer HwAux : register(b0)
{
    uint4 g_mask[4];
    uint4 g_zmask[4];
    uint g_fbp;       // FBP << 5 (bytes)
    uint g_fbw;
    uint g_zbp;       // ZBP << 5 (bytes)
    uint g_pageCount; // active compact page count in g_pages[]
    uint4 g_pages[128];
};
struct VSOut
{
    float4 pos : SV_Position;
};
VSOut main(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    VSOut o;
    if (iid >= g_pageCount)
    {
        o.pos = float4(2.0, 2.0, 2.0, 1.0);
        return o;
    }
    const uint pg = g_pages[iid >> 2][iid & 3u] & 511u;
    const uint fbw = max(g_fbw, 1u);
    const uint fbpRaw = g_fbp >> 5;
    const uint lin = (pg - fbpRaw) & 511u;
    const uint rr = lin / fbw;
    const uint cc = lin % fbw;
    const float x0 = float(cc * 64u);
    const float y0 = float(rr * 32u);
    const float2 corner[4] = {
        float2(x0, y0), float2(x0 + 64.0, y0),
        float2(x0, y0 + 32.0), float2(x0 + 64.0, y0 + 32.0)
    };
    const float2 p = corner[min(vid, 3u)];
    o.pos = float4(p.x / 1024.0 - 1.0, 1.0 - p.y / 1024.0, 0.0, 1.0);
    return o;
}
)hlsl";

    static const char kHwInitPsSrc[] = R"hlsl(
cbuffer HwAux : register(b0)
{
    uint4 g_mask[4];
    uint4 g_zmask[4];
    uint g_fbp;
    uint g_fbw;
    uint g_zbp;
    uint g_pageCount;
    uint4 g_pages[128];
};
StructuredBuffer<uint> tbl : register(t0);
StructuredBuffer<uint> vram : register(t1);
static const uint T_Z32 = 65536u;
uint pixelAddr(uint tableOff, uint pageW, uint pageH, uint pixPerPage, uint base, uint bw, uint x, uint y)
{
    const uint basePage = base / 32u;
    const uint row = (y / pageH) * ((bw * 64u) / pageW);
    const uint col = x / pageW;
    const uint page = basePage + row + col;
    const uint idx = tableOff + (((base % 32u) * pageH + (y % pageH)) * pageW + (x % pageW));
    uint e = tbl[idx >> 1];
    e = ((idx & 1u) != 0u) ? (e >> 16) : (e & 0xFFFFu);
    return page * pixPerPage + e;
}
struct InitOut
{
    float4 color : SV_Target0;
    float depth : SV_Depth;
};
InitOut main(float4 pos : SV_Position)
{
    InitOut o;
    const uint x = uint(pos.x), y = uint(pos.y);
    const uint c = vram[pixelAddr(0u, 64u, 32u, 2048u, g_fbp, g_fbw, x, y) & 0xFFFFFu];
    o.color = float4(float(c & 0xFFu), float((c >> 8) & 0xFFu), float((c >> 16) & 0xFFu), float((c >> 24) & 0xFFu)) / 255.0;
    const uint zv = vram[pixelAddr(T_Z32, 64u, 32u, 2048u, g_zbp, g_fbw, x, y) & 0xFFFFFu];
    o.depth = float(zv) * 2.3283064365386963e-10;
    return o;
}
)hlsl";

    // R15 ARCH-FIX: Compact GPU-side resolve (RTV color + DSV depth -> page-swizzled
    // vram UAV). Dispatches only activePages threadgroups (1..512) from g_pages[]
    // instead of unconditionally launching 512 groups. Uses uint4[4] bitmasks so
    // HLSL cbuffer packing matches C++ 1:1.
    static const char kHwResolveCsSrc[] = R"hlsl(
cbuffer HwAux : register(b0)
{
    uint4 g_mask[4];
    uint4 g_zmask[4];
    uint g_fbp;
    uint g_fbw;
    uint g_zbp;
    uint g_pageCount;
    uint4 g_pages[128];
};
Texture2D<float4> hwColor : register(t0);
Texture2D<float> hwDepth : register(t1);
StructuredBuffer<uint> tbl : register(t2);
RWStructuredBuffer<uint> vram : register(u0);
static const uint T_Z32 = 65536u;
bool testPageBit(uint4 m[4], uint pg)
{
    const uint w = m[pg >> 7][(pg >> 5) & 3u];
    return ((w >> (pg & 31u)) & 1u) != 0u;
}
uint pixelAddr(uint tableOff, uint pageW, uint pageH, uint pixPerPage, uint base, uint bw, uint x, uint y)
{
    const uint basePage = base / 32u;
    const uint row = (y / pageH) * ((bw * 64u) / pageW);
    const uint col = x / pageW;
    const uint page = basePage + row + col;
    const uint idx = tableOff + (((base % 32u) * pageH + (y % pageH)) * pageW + (x % pageW));
    uint e = tbl[idx >> 1];
    e = ((idx & 1u) != 0u) ? (e >> 16) : (e & 0xFFFFu);
    return page * pixPerPage + e;
}
[numthreads(64, 1, 1)]
void main(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID)
{
    if (gid.x >= g_pageCount)
        return;
    const uint pg = g_pages[gid.x >> 2][gid.x & 3u] & 511u;
    const bool doColor = testPageBit(g_mask, pg);
    const uint fbw = max(g_fbw, 1u);
    const uint fbpRaw = g_fbp >> 5;
    const uint lin = (pg - fbpRaw) & 511u;
    const uint zpg = ((g_zbp >> 5) + lin) & 511u;
    const bool doZ = testPageBit(g_zmask, zpg);
    if (!doColor && !doZ)
        return;
    const uint rr = lin / fbw;
    const uint cc = lin % fbw;
    const uint x0 = cc * 64u;
    const uint y0 = rr * 32u;
    const uint lx = tid.x;
    for (uint ly = 0u; ly < 32u; ++ly)
    {
        const uint x = x0 + lx;
        const uint y = y0 + ly;
        if (doColor)
        {
            const float4 c = hwColor.Load(int3(int(x), int(y), 0));
            uint4 u = uint4(round(saturate(c) * 255.0));
            u = min(u, uint4(255u, 255u, 255u, 255u));
            const uint packed = u.r | (u.g << 8) | (u.b << 16) | (u.a << 24);
            vram[pixelAddr(0u, 64u, 32u, 2048u, g_fbp, g_fbw, x, y) & 0xFFFFFu] = packed;
        }
        if (doZ)
        {
            const float d = hwDepth.Load(int3(int(x), int(y), 0));
            const uint zv = (d >= 1.0) ? 0xFFFFFFFFu : uint(min(4294967040.0, floor(d * 4294967296.0 + 0.5)));
            vram[pixelAddr(T_Z32, 64u, 32u, 2048u, g_zbp, g_fbw, x, y) & 0xFFFFFu] = zv;
        }
    }
}
)hlsl";

    static const char kPsSrcA[] = R"hlsl(
RWStructuredBuffer<uint> vram : register(u0);
StructuredBuffer<uint> tbl : register(t0);
StructuredBuffer<uint> clut : register(t1);
StructuredBuffer<uint> prims : register(t2);
// Batch 0: optional pixel census UAV (u2). Only written by the PS when the
// pixel probe was injected at compile time (PS2X_DX11_PS_STATS=1); unused =>
// optimized out, u2 binding is ignored.
RWStructuredBuffer<uint> probePix : register(u2);
// g_probeMode: R8-1 PERF_PROBE=1 early-outs before any texture sample or
// Interlocked UAV RMW. 0 = baseline shading.
cbuffer Cb : register(b0) { uint g_slotBase; uint g_probeMode; };

static const uint STRIDE = 80u;
static const uint X0 = 0u, Y0 = 3u, Z0 = 6u, Q0 = 12u, S0 = 15u, T0 = 18u, RGBA0 = 21u, UV0 = 24u, FOG0 = 27u;
static const uint FLAGS = 30u, OFX = 31u, OFY = 32u, SCX0 = 33u, SCX1 = 34u, SCY0 = 35u, SCY1 = 36u;
static const uint FBP = 37u, FBW = 38u, FPSM = 39u, FBMSK = 40u, ZBP = 41u, ZPSM = 42u;
static const uint TEST = 43u, ALPHA = 44u, ALPHAFIX = 45u;
static const uint TBP0 = 46u, TBW = 47u, TPSM = 48u, TCC = 49u, TFX = 50u, CPSM = 51u, CSM = 52u, CSA = 53u;
static const uint TEXW = 54u, TEXH = 55u, CLAMP_LO = 56u, CLAMP_HI = 57u, TA0 = 58u, AEM = 59u, TA1 = 60u, FOGRGB = 61u;
static const uint SPR_UX0 = 66u, SPR_UY0 = 67u, SPR_U0F = 70u, SPR_V0F = 71u, SPR_U1F = 72u, SPR_V1F = 73u;
static const uint SPR_W = 74u, SPR_H = 75u, SPR_Z = 76u, FBA = 77u, CLUTSLOT = 78u;

static const uint F_SPRITE = 1u, F_IIP = 2u, F_TME = 4u, F_FST = 8u, F_FGE = 16u, F_ABE = 32u, F_PABE = 64u, F_LINEAR = 128u;
static const uint F_ZMASK = 256u;

// page-table offsets (in u16 entries) inside the Tables buffer
static const uint T_C32 = 0u, T_Z32 = 65536u, T_C16 = 131072u, T_C16S = 262144u, T_Z16 = 393216u, T_Z16S = 524288u;
static const uint T_P8 = 655360u, T_P4 = 917504u;

uint P(uint b, uint i) { return prims[b + i]; }
float PF(uint b, uint i) { return asfloat(prims[b + i]); }
int PI(uint b, uint i) { return int(prims[b + i]); }

int clampU8(int v) { return clamp(v, 0, 255); }

// ---- double-single (two-float) arithmetic: SM5 target has no fp64 ----
struct ds { float hi; float lo; };
ds dsMake(float hi, float lo) { ds d; d.hi = hi; d.lo = lo; return d; }
ds dsNeg(ds a) { return dsMake(-a.hi, -a.lo); }
ds dsAdd(ds a, ds b)
{
    float s = a.hi + b.hi;
    float v = s - a.hi;
    float e = (a.hi - (s - v)) + (b.hi - v);
    float w = a.lo + b.lo;
    e += w;
    float hi = s + e;
    return dsMake(hi, e - (hi - s));
}
void twoProd(float a, float b, out float p, out float e)
{
    p = a * b;
    const float C = 134217729.0;
    float ca = C * a;
    float ah = ca - (ca - a);
    float al = a - ah;
    float cb = C * b;
    float bh = cb - (cb - b);
    float bl = b - bh;
    e = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
}
ds dsMulF(ds a, float f)
{
    float p, e;
    twoProd(a.hi, f, p, e);
    e += a.lo * f;
    float hi = p + e;
    return dsMake(hi, e - (hi - p));
}
// IEEE754 double bits (lo32, hi32) -> double-single value. Exact for the
// 48-bit mantissa we keep; PS2 Z magnitudes (< 2^32) are covered exactly.
ds dsFromDoubleBits(uint lo, uint hi)
{
    uint sign = (hi >> 31) != 0u ? 1u : 0u;
    int e = int((hi >> 20) & 0x7FFu);
    if (e == 0)
        return dsMake(0.0, 0.0);
    int exp10 = e - 1023;
    uint mHi = (hi & 0xFFFFFu) << 3;
    uint top = 0x800000u | (mHi | (lo >> 29)); // 24-bit significand (implicit 1 + 23 bits)
    uint low24 = (lo >> 5) & 0xFFFFFFu;
    float fHi = float(top);
    float fLo = float(low24);
    if (exp10 > 60)
        exp10 = 60; // garbage guard: clamp absurd exponents
    if (exp10 < -60)
        return dsMake(0.0, 0.0);
    float sHi = exp2(float(exp10 - 23));
    float sLo = exp2(float(exp10 - 47));
    float h = fHi * sHi;
    float l = fLo * sLo;
    if (sign != 0u) { h = -h; l = -l; }
    return dsMake(h, l);
}
float dsToF(ds a) { return a.hi + a.lo; }

uint pixelAddr(uint tableOff, uint pageW, uint pageH, uint pixPerPage, uint base, uint bw, uint x, uint y)
{
    const uint basePage = base / 32u;
    const uint row = (y / pageH) * ((bw * 64u) / pageW);
    const uint col = x / pageW;
    const uint page = basePage + row + col;
    const uint idx = tableOff + (((base % 32u) * pageH + (y % pageH)) * pageW + (x % pageW));
    uint e = tbl[idx >> 1];
    e = ((idx & 1u) != 0u) ? (e >> 16) : (e & 0xFFFFu);
    return page * pixPerPage + e;
}

uint readPsm(uint psm, uint base, uint bw, uint x, uint y)
{
    uint a;
    switch (psm)
    {
    case 0u: // CT32
        a = pixelAddr(T_C32, 64u, 32u, 2048u, base, bw, x, y);
        return vram[a & 0xFFFFFu];
    case 1u: // CT24
        a = pixelAddr(T_C32, 64u, 32u, 2048u, base, bw, x, y);
        return vram[a & 0xFFFFFu] & 0x00FFFFFFu;
    case 48u: // Z32
        a = pixelAddr(T_Z32, 64u, 32u, 2048u, base, bw, x, y);
        return vram[a & 0xFFFFFu];
    case 49u: // Z24
        a = pixelAddr(T_Z32, 64u, 32u, 2048u, base, bw, x, y);
        return vram[a & 0xFFFFFu] & 0x00FFFFFFu;
    case 2u: case 10u: case 50u: case 58u:
    {
        uint off = (psm == 2u) ? T_C16 : (psm == 10u) ? T_C16S : (psm == 50u) ? T_Z16 : T_Z16S;
        a = pixelAddr(off, 64u, 64u, 4096u, base, bw, x, y);
        const uint byteAddr = (a * 2u) & 0x3FFFFEu;
        return (vram[byteAddr >> 2] >> ((byteAddr & 2u) * 8u)) & 0xFFFFu;
    }
    case 19u: // T8
    {
        a = pixelAddr(T_P8, 128u, 64u, 8192u, base, bw, x, y);
        const uint byteAddr = a & 0x3FFFFFu;
        return (vram[byteAddr >> 2] >> ((byteAddr & 3u) * 8u)) & 0xFFu;
    }
    case 20u: // T4
    {
        a = pixelAddr(T_P4, 128u, 128u, 16384u, base, bw, x, y);
        const uint bits = a * 4u;
        const uint byteAddr = (bits >> 3) & 0x3FFFFFu;
        return (vram[byteAddr >> 2] >> ((byteAddr & 3u) * 8u + (bits & 7u))) & 0xFu;
    }
    case 27u: // T8H
        a = pixelAddr(T_C32, 64u, 32u, 2048u, base, bw, x, y);
        return (vram[a & 0xFFFFFu] >> 24) & 0xFFu;
    case 36u: // T4HL
        a = pixelAddr(T_C32, 64u, 32u, 2048u, base, bw, x, y);
        return (vram[a & 0xFFFFFu] >> 24) & 0xFu;
    case 44u: // T4HH
        a = pixelAddr(T_C32, 64u, 32u, 2048u, base, bw, x, y);
        return (vram[a & 0xFFFFFu] >> 28) & 0xFu;
    }
    return 0xFFFF00FFu;
}

void writePsm(uint psm, uint base, uint bw, uint x, uint y, uint value)
{
    uint a;
    switch (psm)
    {
    case 0u:
        a = pixelAddr(T_C32, 64u, 32u, 2048u, base, bw, x, y);
        vram[a & 0xFFFFFu] = value;
        return;
    case 48u:
        a = pixelAddr(T_Z32, 64u, 32u, 2048u, base, bw, x, y);
        vram[a & 0xFFFFFu] = value;
        return;
    case 1u:
    {
        a = pixelAddr(T_C32, 64u, 32u, 2048u, base, bw, x, y);
        const uint w = a & 0xFFFFFu;
        vram[w] = (vram[w] & 0xFF000000u) | (value & 0x00FFFFFFu);
        return;
    }
    case 49u:
    {
        a = pixelAddr(T_Z32, 64u, 32u, 2048u, base, bw, x, y);
        const uint w = a & 0xFFFFFu;
        vram[w] = (vram[w] & 0xFF000000u) | (value & 0x00FFFFFFu);
        return;
    }
    case 2u: case 10u: case 50u: case 58u:
    {
        uint off = (psm == 2u) ? T_C16 : (psm == 10u) ? T_C16S : (psm == 50u) ? T_Z16 : T_Z16S;
        a = pixelAddr(off, 64u, 64u, 4096u, base, bw, x, y);
        const uint byteAddr = (a * 2u) & 0x3FFFFEu;
        const uint sh = (byteAddr & 2u) * 8u;
        uint old;
        InterlockedAnd(vram[byteAddr >> 2], ~(0xFFFFu << sh), old);
        InterlockedOr(vram[byteAddr >> 2], (value & 0xFFFFu) << sh, old);
        return;
    }
    }
}

uint rgba5551To8888(uint c)
{
    const uint r = ((c >> 0) & 0x1Fu) << 3;
    const uint g = ((c >> 5) & 0x1Fu) << 3;
    const uint b = ((c >> 10) & 0x1Fu) << 3;
    const uint a = ((c >> 15) & 1u) << 7;
    return r | (g << 8) | (b << 16) | (a << 24);
}

uint rgba8888To5551(uint c)
{
    const uint r = ((c >> 0) & 0xFFu) >> 3;
    const uint g = ((c >> 8) & 0xFFu) >> 3;
    const uint b = ((c >> 16) & 0xFFu) >> 3;
    const uint a = ((c >> 24) & 0xFFu) >> 7;
    return r | (g << 5) | (b << 10) | (a << 15);
}

uint applyTexa(uint b, uint psm, uint texel)
{
    if (psm == 0u)
        return texel;
    const uint r = texel & 0xFFu, g = (texel >> 8) & 0xFFu, bch = (texel >> 16) & 0xFFu;
    const bool rgbZero = (r == 0u && g == 0u && bch == 0u);
    uint a = (texel >> 24) & 0xFFu;
    const bool aem = P(b, AEM) != 0u;
    if (psm == 1u)
        a = (aem && rgbZero) ? 0u : P(b, TA0);
    else if (psm == 2u || psm == 10u)
    {
        if ((a & 0x80u) != 0u)
            a = P(b, TA1);
        else
            a = (aem && rgbZero) ? 0u : P(b, TA0);
    }
    return (texel & 0x00FFFFFFu) | (a << 24);
}

uint clutRead(uint b, uint i) { return (clut[P(b, CLUTSLOT) * 256u + (i >> 1)] >> ((i & 1u) * 16u)) & 0xFFFFu; }

uint lookupClut(uint b, uint index, uint cpsm, uint csa, uint sourcePsm)
{
    const bool sixteen = (cpsm == 2u || cpsm == 10u);
    const uint csaMask = sixteen ? 0x1Fu : 0x0Fu;
    const uint clutBase = (csa & csaMask) << 4;
    const bool four = (sourcePsm == 20u || sourcePsm == 36u || sourcePsm == 44u);
    const uint srcIndex = four ? (index & 0x0Fu) : index;
    const uint ci = (clutBase + srcIndex) & (sixteen ? 0x1FFu : 0x0FFu);
    if (cpsm == 0u)
        return applyTexa(b, cpsm, clutRead(b, ci) | (clutRead(b, ci + 256u) << 16));
    if (cpsm == 1u)
        return applyTexa(b, cpsm, (clutRead(b, ci) | (clutRead(b, ci + 256u) << 16)) & 0x00FFFFFFu);
    if (cpsm == 2u || cpsm == 10u)
        return applyTexa(b, cpsm, rgba5551To8888(clutRead(b, ci)));
    return 0xFFFF00FFu;
}

int wrapCoord(int coord, int size, uint mode, uint regMin, uint regMax)
{
    switch (mode & 3u)
    {
    case 0u: return int(uint(coord) & uint(size - 1));
    case 1u: return clamp(coord, 0, size - 1);
    case 2u: return min(max(coord, int(regMin)), int(regMax));
    default: return int((uint(coord) & regMin) | regMax);
    }
}

uint samplePoint(uint b, int su, int sv)
{
    const int texW = PI(b, TEXW), texH = PI(b, TEXH);
    const uint clampLo = P(b, CLAMP_LO), clampHi = P(b, CLAMP_HI);
    const uint wrapU = clampLo & 3u, wrapV = (clampLo >> 2) & 3u;
    const uint minU = (clampLo >> 4) & 0x3FFu;
    const uint maxU = ((clampLo >> 14) & 0x3FFu);
    const uint minV = ((clampLo >> 24) | (clampHi << 8)) & 0x3FFu;
    const uint maxV = (clampHi >> 2) & 0x3FFu;
    su = wrapCoord(su, texW, wrapU, minU, maxU);
    sv = wrapCoord(sv, texH, wrapV, minV, maxV);
    const uint psm = P(b, TPSM);
    const uint raw = readPsm(psm, P(b, TBP0), P(b, TBW), uint(su), uint(sv));
    switch (psm)
    {
    case 0u: case 1u:
        return applyTexa(b, psm, raw);
    case 48u: case 49u:
        return raw;
    case 2u: case 10u:
        return applyTexa(b, psm, rgba5551To8888(raw));
    case 50u: case 58u:
        return rgba5551To8888(raw);
    case 19u: case 27u: case 20u: case 36u: case 44u:
        return lookupClut(b, raw & 0xFFu, P(b, CPSM), P(b, CSA), psm);
    }
    return 0xFFFF00FFu;
}

int roundClamped(float x)
{
    const int i = int(x);
    return i + (((x - float(i)) >= 0.5) ? 1 : 0);
}

int lerpChannel(int c00, int c10, int c01, int c11, float fx, float fy)
{
    const float top = float(c00) + (float(c10) - float(c00)) * fx;
    const float bottom = float(c01) + (float(c11) - float(c01)) * fx;
    return clampU8(roundClamped(top + (bottom - top) * fy));
}

float fabsQ(float q) { return (abs(q) > 1.0e-8) ? q : 1.0; }

uint sampleTexture(uint b, float s, float t, float q, uint u, uint v, bool fst, bool linF)
{
    const int texW = PI(b, TEXW), texH = PI(b, TEXH);
    float texUf, texVf;
    if (fst)
    {
        texUf = float(u) / 16.0;
        texVf = float(v) / 16.0;
    }
    else
    {
        const float invQ = 1.0 / fabsQ(q);
        texUf = s * invQ * float(texW);
        texVf = t * invQ * float(texH);
    }
    if (!linF)
        return samplePoint(b, int(texUf), int(texVf));
    const float sU = texUf - 0.5, sV = texVf - 0.5;
    const int u0 = int(floor(sU)), v0 = int(floor(sV));
    const float fx = sU - float(u0), fy = sV - float(v0);
    const uint c00 = samplePoint(b, u0, v0), c10 = samplePoint(b, u0 + 1, v0);
    const uint c01 = samplePoint(b, u0, v0 + 1), c11 = samplePoint(b, u0 + 1, v0 + 1);
    uint outc = 0u;
    for (uint ch = 0u; ch < 4u; ++ch)
    {
        const uint sh = ch * 8u;
        const int c = lerpChannel(int((c00 >> sh) & 0xFFu), int((c10 >> sh) & 0xFFu),
                                  int((c01 >> sh) & 0xFFu), int((c11 >> sh) & 0xFFu), fx, fy);
        outc |= uint(c) << sh;
    }
    return outc;
}

)hlsl";

    static const char kPsSrcB[] = R"hlsl(
int4 combineTexture(uint b, int4 vtx, int4 tex)
{
    const bool hasA = P(b, TCC) != 0u;
    int4 o = int4(tex.rgb, hasA ? tex.a : vtx.a);
    switch (P(b, TFX))
    {
    case 0u:
        o.rgb = int3(clampU8((tex.r * vtx.r) >> 7), clampU8((tex.g * vtx.g) >> 7), clampU8((tex.b * vtx.b) >> 7));
        o.a = hasA ? clampU8((tex.a * vtx.a) >> 7) : vtx.a;
        break;
    case 1u:
        break;
    case 2u:
        o.rgb = int3(clampU8(((tex.r * vtx.r) >> 7) + vtx.a), clampU8(((tex.g * vtx.g) >> 7) + vtx.a),
                     clampU8(((tex.b * vtx.b) >> 7) + vtx.a));
        o.a = hasA ? clampU8(tex.a + vtx.a) : vtx.a;
        break;
    case 3u:
        o.rgb = int3(clampU8(((tex.r * vtx.r) >> 7) + vtx.a), clampU8(((tex.g * vtx.g) >> 7) + vtx.a),
                     clampU8(((tex.b * vtx.b) >> 7) + vtx.a));
        o.a = hasA ? tex.a : vtx.a;
        break;
    default:
        break;
    }
    return o;
}

void rmw(uint b, int x, int y, int r, int g, int bch, int a, uint zv, uint flags, uint test, uint fpsm, uint fbp, uint fbw, uint zbp, uint zpsm,
         bool writeRgb, bool writeAlpha, bool writeDepth, bool writesFb, uint zmethod, bool preserveDestAlpha, bool is16)
{
    uint rawFb = 0u;
    uint fbrgba = 0u;
    if (writesFb || (((test >> 14) & 1u) != 0u))
    {
        rawFb = readPsm(fpsm, fbp, fbw, uint(x), uint(y));
        fbrgba = rawFb;
        if (is16)
            fbrgba = rgba5551To8888(fbrgba);
        else if (fpsm == 1u)
            fbrgba |= 0x80000000u;
    }

    // destination alpha test
    if (((test >> 14) & 1u) != 0u)
    {
        const bool datm = ((test >> 15) & 1u) != 0u;
        bool dpass = true;
        if (fpsm == 0u)
            dpass = (((rawFb >> 31) & 1u) != 0u) == datm;
        else if (is16)
            dpass = (((rawFb >> 15) & 1u) != 0u) == datm;
        if (!dpass)
        {
            return;
        }
    }

    bool zpass = false;
    uint storedZ = 0u;
    if (zmethod == 1u)
        zpass = true;
    else if (zmethod >= 2u)
    {
        storedZ = readPsm(zpsm, zbp, fbw, uint(x), uint(y));
        zpass = (zmethod == 2u) ? (zv >= storedZ) : (zv > storedZ);
    }
    if (!zpass)
    {
        return;
    }

    if (writesFb)
    {
        const int srcR = r, srcG = g, srcB = bch;
        if ((flags & F_ABE) != 0u)
        {
            const int dr = int(fbrgba & 0xFFu), dg = int((fbrgba >> 8) & 0xFFu), db = int((fbrgba >> 16) & 0xFFu), da = int((fbrgba >> 24) & 0xFFu);
            if (!((flags & F_PABE) != 0u && (a & 0x80) == 0))
            {
                const uint alphaReg = P(b, ALPHA);
                const uint asel = alphaReg & 3u, bsel = (alphaReg >> 2) & 3u, csel = (alphaReg >> 4) & 3u, dsel = (alphaReg >> 6) & 3u;
                const int fix = int(P(b, ALPHAFIX) & 0xFFu);
                const int cAlpha = (csel == 0u) ? a : (csel == 1u) ? da : fix;
                int cs[3];
                cs[0] = r; cs[1] = g; cs[2] = bch;
                int cd[3];
                cd[0] = dr; cd[1] = dg; cd[2] = db;
                int o[3];
                for (int i = 0; i < 3; ++i)
                {
                    const int A = (asel == 0u) ? cs[i] : (asel == 1u) ? cd[i] : 0;
                    const int B = (bsel == 0u) ? cs[i] : (bsel == 1u) ? cd[i] : 0;
                    const int D = (dsel == 0u) ? cs[i] : (dsel == 1u) ? cd[i] : 0;
                    o[i] = clampU8((((A - B) * cAlpha) >> 7) + D);
                }
                r = o[0]; g = o[1]; bch = o[2];
            }
            else
            {
                r = srcR; g = srcG; bch = srcB;
            }
        }
        if (writeAlpha && ((P(b, FBA) & 1u) != 0u) && fpsm != 1u)
            a = a | 0x80;

        uint pixel = uint(r) | (uint(g) << 8) | (uint(bch) << 16) | (uint(a) << 24);
        const uint fbmsk = P(b, FBMSK);
        if (fbmsk != 0u)
            pixel = (pixel & ~fbmsk) | (fbrgba & fbmsk);
        if (preserveDestAlpha)
            pixel = (pixel & 0x00FFFFFFu) | (fbrgba & 0xFF000000u);
        if (is16)
            pixel = rgba8888To5551(pixel);
        writePsm(fpsm, fbp, fbw, uint(x), uint(y), pixel);
    }

    if (writeDepth && (flags & F_ZMASK) == 0u)
        writePsm(zpsm, zbp, fbw, uint(x), uint(y), zv);
}

)hlsl";

    static const char kPsSrcC[] = R"hlsl(
struct PixelIn
{
    int x, y, r, g, b, a;
    uint zv, flags, test, fpsm, fbp, fbw, zbp, zpsm;
    bool writeRgb, writeAlpha, writeDepth, writesFb;
    uint zmethod;
    bool preserveDestAlpha, is16;
};

bool shade(uint b, float4 fragPos, out PixelIn pin)
{
    const int x = int(fragPos.x);
    const int y = int(fragPos.y);
    const uint flags = P(b, FLAGS);
    const bool sprite = (flags & F_SPRITE) != 0u;
    const bool tme = (flags & F_TME) != 0u;
    const bool fst = (flags & F_FST) != 0u;
    const bool linF = (flags & F_LINEAR) != 0u;

    int4 col;
    uint zv;
    int fogv;

    if (sprite)
    {
        const uint rgba = prims[b + RGBA0 + 1u];
        col = int4(int(rgba & 0xFFu), int((rgba >> 8) & 0xFFu), int((rgba >> 16) & 0xFFu), int((rgba >> 24) & 0xFFu));
        zv = P(b, SPR_Z);
        fogv = int(prims[b + FOG0 + 1u]);
        if (tme)
        {
            const float spriteW = PF(b, SPR_W), spriteH = PF(b, SPR_H);
            const float u0f = PF(b, SPR_U0F), v0f = PF(b, SPR_V0F), u1f = PF(b, SPR_U1F), v1f = PF(b, SPR_V1F);
            const float ty = (float(y - PI(b, SPR_UY0)) + 0.5) / spriteH;
            const float tx = (float(x - PI(b, SPR_UX0)) + 0.5) / spriteW;
            const float texVf = v0f + (v1f - v0f) * ty;
            const float texUf = u0f + (u1f - u0f) * tx;
            uint texel;
            if (fst)
            {
                const int fixedU = int((texUf * 16.0) + 0.5);
                const int fixedV = int((texVf * 16.0) + 0.5);
                texel = sampleTexture(b, 0.0, 0.0, 1.0, uint(clamp(fixedU, 0, 0xFFFF)), uint(clamp(fixedV, 0, 0xFFFF)), true, linF);
            }
            else
            {
                texel = sampleTexture(b, texUf / float(PI(b, TEXW)), texVf / float(PI(b, TEXH)), 1.0, 0u, 0u, false, linF);
            }
            const int4 tx4 = int4(int(texel & 0xFFu), int((texel >> 8) & 0xFFu), int((texel >> 16) & 0xFFu), int((texel >> 24) & 0xFFu));
            col = combineTexture(b, col, tx4);
        }
    }
    else
    {
        const float ofx = float(PI(b, OFX)), ofy = float(PI(b, OFY));
        const float fx0 = PF(b, X0 + 0u) - ofx, fx1 = PF(b, X0 + 1u) - ofx, fx2 = PF(b, X0 + 2u) - ofx;
        const float fy0 = PF(b, Y0 + 0u) - ofy, fy1 = PF(b, Y0 + 1u) - ofy, fy2 = PF(b, Y0 + 2u) - ofy;
        const float denom = (fy1 - fy2) * (fx0 - fx2) + (fx2 - fx1) * (fy0 - fy2);
        const float winding = (denom < 0.0) ? -1.0 : 1.0;
        const float invAbsDenom = 1.0 / abs(denom);
        const float px = float(x) + 0.5, py = float(y) + 0.5;
        const float w0 = (((fy1 - fy2) * (px - fx2) + (fx2 - fx1) * (py - fy2)) * winding) * invAbsDenom;
        const float w1 = (((fy2 - fy0) * (px - fx2) + (fx0 - fx2) * (py - fy2)) * winding) * invAbsDenom;
        const float w2 = 1.0 - w0 - w1;
        const float eps = 1.0e-4;
        if (w0 < -eps || w1 < -eps || w2 < -eps)
            return false;

        const ds z0 = dsFromDoubleBits(P(b, Z0 + 0u), P(b, Z0 + 1u));
        const ds z1 = dsFromDoubleBits(P(b, Z0 + 2u), P(b, Z0 + 3u));
        const ds z2 = dsFromDoubleBits(P(b, Z0 + 4u), P(b, Z0 + 5u));
        const ds zd = dsAdd(dsAdd(z0, dsMulF(dsAdd(z1, dsNeg(z0)), w1)), dsMulF(dsAdd(z2, dsNeg(z0)), w2));
        const float zrf = dsToF(dsAdd(zd, dsMake(0.5, 0.0)));
        zv = (zrf <= 0.0) ? 0u : uint(zrf);

        uint rgbaV[3];
        rgbaV[0] = P(b, RGBA0 + 0u); rgbaV[1] = P(b, RGBA0 + 1u); rgbaV[2] = P(b, RGBA0 + 2u);
        if ((flags & F_IIP) != 0u)
        {
            for (uint c = 0u; c < 4u; ++c)
            {
                const uint sh = c * 8u;
                const float f = float((rgbaV[0] >> sh) & 0xFFu) * w0 + float((rgbaV[1] >> sh) & 0xFFu) * w1 + float((rgbaV[2] >> sh) & 0xFFu) * w2;
                col[c] = clampU8(int(f));
            }
        }
        else
        {
            const uint r2 = rgbaV[2];
            col = int4(int(r2 & 0xFFu), int((r2 >> 8) & 0xFFu), int((r2 >> 16) & 0xFFu), int((r2 >> 24) & 0xFFu));
        }

        if (tme)
        {
            float is = 0.0, it = 0.0, iq = 1.0;
            uint iu = 0u, iv = 0u;
            if (fst)
            {
                const uint uv0 = P(b, UV0 + 0u), uv1 = P(b, UV0 + 1u), uv2 = P(b, UV0 + 2u);
                const float fu = float(uv0 & 0xFFFFu) * w0 + float(uv1 & 0xFFFFu) * w1 + float(uv2 & 0xFFFFu) * w2;
                const float fv = float(uv0 >> 16) * w0 + float(uv1 >> 16) * w1 + float(uv2 >> 16) * w2;
                iu = uint(int(fu)) & 0xFFFFu;
                iv = uint(int(fv)) & 0xFFFFu;
            }
            else
            {
                is = PF(b, S0 + 0u) * w0 + PF(b, S0 + 1u) * w1 + PF(b, S0 + 2u) * w2;
                it = PF(b, T0 + 0u) * w0 + PF(b, T0 + 1u) * w1 + PF(b, T0 + 2u) * w2;
                iq = PF(b, Q0 + 0u) * w0 + PF(b, Q0 + 1u) * w1 + PF(b, Q0 + 2u) * w2;
            }
            const uint texel = sampleTexture(b, is, it, iq, iu, iv, fst, linF);
            const int4 tx4 = int4(int(texel & 0xFFu), int((texel >> 8) & 0xFFu), int((texel >> 16) & 0xFFu), int((texel >> 24) & 0xFFu));
            col = combineTexture(b, col, tx4);
        }
        const float ff = float(P(b, FOG0 + 0u)) * w0 + float(P(b, FOG0 + 1u)) * w1 + float(P(b, FOG0 + 2u)) * w2;
        fogv = clampU8(int(ff));
    }

    // ---- WritePixel ----
    const uint fpsm = P(b, FPSM);
    const uint fbp = P(b, FBP), fbw = max(P(b, FBW), 1u);
    const uint zbp = P(b, ZBP), zpsm = P(b, ZPSM);
    const uint test = P(b, TEST);
    int r = col.r, g = col.g, bch = col.b, a = col.a;

    if ((flags & F_FGE) != 0u)
    {
        const uint fogRgb = P(b, FOGRGB);
        const uint inv = 255u - uint(fogv);
        const uint fr = uint(fogv);
        // Batch 1 (P0-A): project split fog formula, explicitly clamped to 8-bit
        // (sum is <= 254 for any fr in 0..255, clamp is defensive and identical).
        r = int(min(255u, ((fr * uint(r)) >> 8) + ((inv * (fogRgb & 0xFFu)) >> 8)));
        g = int(min(255u, ((fr * uint(g)) >> 8) + ((inv * ((fogRgb >> 8) & 0xFFu)) >> 8)));
        bch = int(min(255u, ((fr * uint(bch)) >> 8) + ((inv * ((fogRgb >> 16) & 0xFFu)) >> 8)));
    }

    // alpha test classification
    bool writeRgb = true, writeAlpha = true, writeDepth = true;
    if ((test & 1u) != 0u)
    {
        const uint atst = (test >> 1) & 7u;
        const int aref = int((test >> 4) & 0xFFu);
        bool okPass;
        switch (atst)
        {
        case 0u: okPass = false; break;
        case 1u: okPass = true; break;
        case 2u: okPass = a < aref; break;
        case 3u: okPass = a <= aref; break;
        case 4u: okPass = a == aref; break;
        case 5u: okPass = a >= aref; break;
        case 6u: okPass = a > aref; break;
        default: okPass = a != aref; break;
        }
        if (!okPass)
        {
            switch ((test >> 12) & 3u)
            {
            case 1u: writeRgb = true; writeAlpha = true; writeDepth = false; break;
            case 2u: writeRgb = false; writeAlpha = false; writeDepth = true; break;
            case 3u:
                if (fpsm == 0u) { writeRgb = true; writeAlpha = false; writeDepth = false; }
                else { writeRgb = true; writeAlpha = true; writeDepth = false; }
                break;
            default: writeRgb = false; writeAlpha = false; writeDepth = false; break;
            }
        }
    }
    const bool writesFb = writeRgb || writeAlpha;
    if (!writesFb && !writeDepth)
        return false;

    const uint zmethod = (test >> 17) & 3u;
    const bool preserveDestAlpha = writeRgb && !writeAlpha && fpsm == 0u;
    const bool is16 = (fpsm == 2u || fpsm == 10u);

    pin.x = x; pin.y = y; pin.r = r; pin.g = g; pin.b = bch; pin.a = a;
    pin.zv = zv; pin.flags = flags; pin.test = test; pin.fpsm = fpsm;
    pin.fbp = fbp; pin.fbw = fbw; pin.zbp = zbp; pin.zpsm = zpsm;
    pin.writeRgb = writeRgb; pin.writeAlpha = writeAlpha; pin.writeDepth = writeDepth; pin.writesFb = writesFb;
    pin.zmethod = zmethod; pin.preserveDestAlpha = preserveDestAlpha; pin.is16 = is16;
    return true;
}

// One instance per primitive in the batch: SV_InstanceID selects the prim slot.
void main(float4 pos : SV_Position, uint iid : SV_InstanceID)
{
    // R8-1 PERF_PROBE=1: skip all texture sampling, shading and Interlocked
    // UAV writes. The CPU still issues the Draw and uploads constants.
    if (g_probeMode != 0u)
        return;
    const uint b = (iid + g_slotBase) * STRIDE;
    PixelIn p;
    const bool ok = shade(b, pos, p);
    if (ok)
    {
        rmw(b, p.x, p.y, p.r, p.g, p.b, p.a, p.zv, p.flags, p.test, p.fpsm, p.fbp, p.fbw, p.zbp, p.zpsm, p.writeRgb, p.writeAlpha, p.writeDepth, p.writesFb, p.zmethod, p.preserveDestAlpha, p.is16);
    }
}
)hlsl";

    // Batch 1 (P0-B): W2 dual-source blend key. srcBlend/dstBlend are D3D11_BLEND
    // numeric values (fit uint8). factorKind: 0 = none (opaque / degenerate),
    // 1 = SRC1_ALPHA / INV_SRC1_ALPHA (dual-source: PS passes As/128 in
    // SV_Target1.a), 2 = BLEND_FACTOR / INV_BLEND_FACTOR (constant fix/128
    // passed at OMSetBlendState). fix holds the raw PS2 FIX (0..0x80).
    struct HwBlendKey
    {
        uint8_t enable = 0;
        uint8_t srcBlend = 0;
        uint8_t dstBlend = 0;
        uint8_t blendOp = 0;
        uint8_t factorKind = 0;
        uint8_t fix = 0;
        uint8_t pad0 = 0, pad1 = 0;
        bool operator==(const HwBlendKey &o) const
        {
            return enable == o.enable && srcBlend == o.srcBlend && dstBlend == o.dstBlend &&
                   blendOp == o.blendOp && factorKind == o.factorKind && fix == o.fix;
        }
    };

    // R14 Phase-1 (口径 B PipelineOnly): the fixed-function HW pipeline key of
    // one prim. Only state that changes the OM/RS/PS binding or the HW<->UAV
    // target sync is part of the key; per-prim TEX0/CLUT/CLAMP/FOG/AREF stay
    // in the prim slot (primsBuf SRV) and do NOT split a batch.
    //   depthFunc = PS2 ZTST (0 NEVER, 1 ALWAYS, 2 GEQUAL, 3 GREATER)
    //   depthWrite = 1 -> DepthWriteMask ALL, 0 -> ZERO
    //   variant = 0 early-depth PS ([earlydepthstencil], no discard)
    //             1 cutout PS (discard, AFAIL=KEEP)
    struct HwPipeKey
    {
        uint32_t fbp = 0, fbw = 0, fpsm = 0, zbp = 0, zpsm = 0;
        int32_t scissor[4] = {0, 0, 0, 0};
        HwBlendKey blend{};
        uint8_t depthFunc = 0;
        uint8_t depthWrite = 0;
        uint8_t variant = 0;
        uint8_t pad0 = 0;
        bool operator==(const HwPipeKey &o) const
        {
            return fbp == o.fbp && fbw == o.fbw && fpsm == o.fpsm && zbp == o.zbp && zpsm == o.zpsm &&
                   scissor[0] == o.scissor[0] && scissor[1] == o.scissor[1] &&
                   scissor[2] == o.scissor[2] && scissor[3] == o.scissor[3] &&
                   blend == o.blend && depthFunc == o.depthFunc && depthWrite == o.depthWrite &&
                   variant == o.variant;
        }
    };

    void strReplaceOnce(std::string &s, const std::string &from, const std::string &to)
    {
        if (from.empty())
            return;
        const size_t p = s.find(from);
        if (p != std::string::npos)
            s.replace(p, from.size(), to);
    }

    // -------------------------------------------------------- DX11 device (process singleton)
    struct Dx11Ctx
    {
        bool tried = false;
        bool ok = false;
        ID3D11Device *dev = nullptr;
        ID3D11DeviceContext *ctx = nullptr;
        ID3D11Buffer *vramBuf = nullptr;
        ID3D11UnorderedAccessView *vramUav = nullptr;
        ID3D11ShaderResourceView *vramSrv = nullptr; // R15 ARCH-FIX: read-only SRV for HW_RT texture fetches
        ID3D11Buffer *tablesBuf = nullptr;
        ID3D11ShaderResourceView *tablesSrv = nullptr;
        ID3D11Buffer *clutBuf = nullptr;
        ID3D11ShaderResourceView *clutSrv = nullptr;
        ID3D11Buffer *primsBuf = nullptr;
        ID3D11ShaderResourceView *primsSrv = nullptr;
        ID3D11Buffer *slotCb = nullptr; // run-batch slot-base cbuffer (b0)
        ID3D11Buffer *slotInstBuf = nullptr; // R8-3 per-instance identity (SLOTID)
        ID3D11InputLayout *slotInputLayout = nullptr; // R8-3 SLOTID input layout
        // R8-2 HW_RT M1: optional hardware color/depth targets + HW shaders.
        // All stay null when PS2X_DX11_HW_RT is unset (zero new objects).
        ID3D11Texture2D *hwColorTex = nullptr;   // 2048^2 R8G8B8A8_UNORM (RTV | SRV)
        ID3D11RenderTargetView *hwRtv = nullptr;
        ID3D11ShaderResourceView *hwColorSrv = nullptr; // compute resolve source
        ID3D11Texture2D *hwDepthTex = nullptr;  // 2048^2 R32_TYPELESS (DSV D32_FLOAT | SRV R32_FLOAT)
        ID3D11DepthStencilView *hwDsv = nullptr;
        ID3D11ShaderResourceView *hwDepthSrv = nullptr;
        ID3D11VertexShader *hwVs = nullptr;      // R14 real-triangle VS (DrawInstanced(6))
        ID3D11PixelShader *hwPs = nullptr;       // R14 early-depth PS (no discard)
        ID3D11PixelShader *hwPsDiscard = nullptr; // R14 cutout PS (discard, AFAIL=KEEP)
        ID3D11VertexShader *hwInitVs = nullptr;  // R14 GPU page init (DrawInstanced(4,512))
        ID3D11PixelShader *hwInitPs = nullptr;   // R14 GPU page init: vram -> RTV + SV_Depth
        ID3D11ComputeShader *hwResolveCs = nullptr; // R14 GPU resolve: RTV/DSV -> vram UAV
        ID3D11Buffer *hwAuxCb = nullptr;         // b0 HwAux (mask[16], zmask[16], fbp, fbw, zbp, pad)
        ID3D11BlendState *hwBlendOpaque = nullptr;
        ID3D11DepthStencilState *hwDsCache[8] = {}; // [ztst*2 + writeAll]
        ID3D11DepthStencilState *hwDsInit = nullptr; // depth ALWAYS + write ALL (init pass)
        ID3D11RasterizerState *hwRaster = nullptr;      // scissor on, cull none
        ID3D11RasterizerState *hwRasterInit = nullptr;  // scissor off, cull none (init pass)
        // Batch 0: D3D11 capability probe results (logged at init).
        bool mapNoOverwriteOnDynamicBufferSRV = false;
        // Batch 0/1: As>0x80 pixel census (only created with PS2X_DX11_PS_STATS=1).
        ID3D11Buffer *probePixBuf = nullptr;      // 4-uint structured UAV (u2)
        ID3D11UnorderedAccessView *probePixUav = nullptr;
        ID3D11Buffer *probePixStaging = nullptr;  // CPU_READ staging
        bool probePixOn = false;
        // Batch 2 (G2-2 RING): D3D11_QUERY_EVENT frame fence (ringActive only).
        ID3D11Query *ringFenceQuery = nullptr;
        // Batch 1 (P0-B): W2 dual-source blend state cache (key stored by value).
        void *hwBlendKeys[24] = {};               // HwBlendKey slots (see HwBlendKey)
        ID3D11BlendState *hwBlendCache[24] = {};
        int hwBlendCount = 0;
        ID3D11Buffer *vramStaging = nullptr; // readback
        ID3D11VertexShader *vs = nullptr;
        ID3D11PixelShader *ps = nullptr;
        D3D11_VIEWPORT vp{};
    };
    Dx11Ctx g_dx;

    // Release every COM object owned by the process singleton after a failed
    // init (device / shader / resource / page-table). On success the objects
    // stay alive for the whole session; init is one-shot (g_dx.tried), so a
    // failed init never retries and must not leak the device or blobs.
    void releaseDx11Ctx()
    {
        auto rel = [](auto *&p) {
            if (p)
            {
                p->Release();
                p = nullptr;
            }
        };
        rel(g_dx.vramStaging);
        rel(g_dx.primsSrv);
        rel(g_dx.primsBuf);
        rel(g_dx.slotCb);
        rel(g_dx.slotInstBuf);
        rel(g_dx.slotInputLayout);
        for (int i = 0; i < g_dx.hwBlendCount && i < 24; ++i)
            rel(g_dx.hwBlendCache[i]);
        g_dx.hwBlendCount = 0;
        rel(g_dx.hwRasterInit);
        rel(g_dx.hwRaster);
        rel(g_dx.hwDsInit);
        for (int i = 0; i < 8; ++i)
            rel(g_dx.hwDsCache[i]);
        rel(g_dx.hwBlendOpaque);
        rel(g_dx.hwAuxCb);
        rel(g_dx.hwResolveCs);
        rel(g_dx.hwInitPs);
        rel(g_dx.hwInitVs);
        rel(g_dx.hwPsDiscard);
        rel(g_dx.hwPs);
        rel(g_dx.hwVs);
        rel(g_dx.hwDepthSrv);
        rel(g_dx.hwDsv);
        rel(g_dx.hwDepthTex);
        rel(g_dx.hwColorSrv);
        rel(g_dx.hwRtv);
        rel(g_dx.hwColorTex);
        rel(g_dx.probePixStaging);
        rel(g_dx.probePixUav);
        rel(g_dx.probePixBuf);
        rel(g_dx.ringFenceQuery);
        rel(g_dx.clutSrv);
        rel(g_dx.clutBuf);
        rel(g_dx.tablesSrv);
        rel(g_dx.tablesBuf);
        rel(g_dx.vramSrv);
        rel(g_dx.vramUav);
        rel(g_dx.vramBuf);
        rel(g_dx.ps);
        rel(g_dx.vs);
        rel(g_dx.ctx);
        rel(g_dx.dev);
    }

    // ID3DBlob owner for D3DCompile output/error blobs.
    struct DxBlob
    {
        ID3DBlob *p = nullptr;
        ~DxBlob() { reset(); }
        ID3DBlob **out() { return &p; }
        void reset()
        {
            if (p)
            {
                p->Release();
                p = nullptr;
            }
        }
    };

    // R15 batch-2: HwAux cbuffer layout, shared by the three HLSL cbuffer
    // declarations (kHwInitVsSrc / kHwInitPsSrc / kHwResolveCsSrc) and the C++
    // upload in uploadHwAux().
    //   g_mask[4]    uint4[4]   = 16 uint32
    //   g_zmask[4]   uint4[4]   = 16 uint32
    //   g_fbp/g_fbw/g_zbp/g_pageCount = 4 uint32
    //   g_pages[128] uint4[128]  = 128 * 4 = 512 uint32  (NOT 128 uint32!)
    static constexpr uint32_t kHwAuxMaskWords = 16u;
    static constexpr uint32_t kHwAuxZmaskWords = 16u;
    static constexpr uint32_t kHwAuxHeaderWords = 4u;
    static constexpr uint32_t kHwAuxPageWords = 512u; // g_pages[128] uint4 capacity
    static constexpr uint32_t kHwAuxWords =
        kHwAuxMaskWords + kHwAuxZmaskWords + kHwAuxHeaderWords + kHwAuxPageWords;
    static constexpr uint32_t kHwAuxBytes = kHwAuxWords * 4u;
    static_assert(kHwAuxWords == 548u, "HwAux cbuffer must hold 548 uint32");
    static_assert(kHwAuxBytes == 2192u, "HwAux cbuffer must be 2192 bytes (137 x 16)");
    static_assert(kHwAuxBytes % 16u == 0u, "HwAux ByteWidth must be a multiple of 16");

    // R15 ARCH-FIX: FNV-1a 64-bit disk cache for compiled DXBC shader blobs.
    // Cuts cold startup from ~120s (3x giant D3DCompile on i3-4170) to <0.5s.
    // Opt-out with PS2X_DX11_SHADER_CACHE=0.
    static bool dx11ShaderCacheEnabled()
    {
        static const bool en = []() {
            const char *e = std::getenv("PS2X_DX11_SHADER_CACHE");
            return !(e && e[0] == '0');
        }();
        return en;
    }

    static uint64_t fnv1a64Update(uint64_t h, const void *data, size_t len)
    {
        const uint8_t *p = static_cast<const uint8_t *>(data);
        for (size_t i = 0; i < len; ++i)
        {
            h ^= static_cast<uint64_t>(p[i]);
            h *= 1099511628211ull;
        }
        return h;
    }

    static std::string dx11ShaderCachePath(const char *name, const char *profile, UINT flags, const char *src, size_t len)
    {
        uint64_t h = 14695981039346656037ull;
        h = fnv1a64Update(h, profile, std::strlen(profile));
        h = fnv1a64Update(h, &flags, sizeof(flags));
        h = fnv1a64Update(h, src, len);
        char tmpDir[MAX_PATH] = {};
        DWORD n = GetTempPathA(MAX_PATH, tmpDir);
        std::string dir = (n > 0 && n < MAX_PATH) ? std::string(tmpDir) : std::string(".\\");
        dir += "zhz3_dx11_cache";
        CreateDirectoryA(dir.c_str(), nullptr);
        char buf[512];
        std::snprintf(buf, sizeof(buf), "%s\\%s_%016llx.dxbc", dir.c_str(), name ? name : "shader",
                      static_cast<unsigned long long>(h));
        return std::string(buf);
    }

    // R15-REJECT-A2: remove a software-UAV-only write function from the HW PS copy.
    // HW_RT writes color/depth through RTV/DSV; writePsm/rmw write vram via UAV
    // assignments / Interlocked, which is illegal against the read-only SRV t3.
    // startSig is the function signature line; endSig is the next retained
    // declaration (kept verbatim). Returns false (and logs) if either marker is
    // missing, so the caller disables HW_RT instead of silently keeping a bad
    // shader source.
    static bool stripHwWriteFunction(std::string &src, const char *startSig, const char *endSig,
                                     const char *fnName)
    {
        const size_t start = src.find(startSig);
        if (start == std::string::npos)
        {
            ps2xSafeLog("[dx11] HW_RT PS strip: start marker for %s not found; HW_RT disabled\n", fnName);
            return false;
        }
        const size_t end = src.find(endSig, start);
        if (end == std::string::npos)
        {
            ps2xSafeLog("[dx11] HW_RT PS strip: end marker for %s not found; HW_RT disabled\n", fnName);
            return false;
        }
        src.erase(start, end - start);
        return true;
    }

    // R15-REJECT-A2: validate the HW PS copy has no write to the vram SRV.
    // Detects direct `vram[expr] = ...` assignments and Interlocked RMW on vram.
    // probePix UAV writes (InterlockedAdd(probePix[...])) are not vram and are allowed.
    static bool hwPsHasVramWrite(const std::string &src)
    {
        size_t pos = 0;
        while ((pos = src.find("vram[", pos)) != std::string::npos)
        {
            const size_t br = src.find(']', pos);
            if (br != std::string::npos)
            {
                size_t i = br + 1;
                while (i < src.size() && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' || src[i] == '\n'))
                    ++i;
                if (i < src.size() && src[i] == '=')
                    return true;
            }
            pos += 5;
        }
        return src.find("InterlockedAnd(vram") != std::string::npos ||
               src.find("InterlockedOr(vram") != std::string::npos ||
               src.find("InterlockedAdd(vram") != std::string::npos;
    }

    static HRESULT compileHlslCached(const char *src, size_t len, const char *name, const char *profile,
                                     UINT flags, ID3DBlob **outBlob, ID3DBlob **outErr)
    {
        if (!outBlob)
            return E_INVALIDARG;
        *outBlob = nullptr;
        if (outErr)
            *outErr = nullptr;
        const bool useCache = dx11ShaderCacheEnabled();
        std::string cachePath;
        if (useCache)
        {
            cachePath = dx11ShaderCachePath(name, profile, flags, src, len);
            if (FILE *fp = std::fopen(cachePath.c_str(), "rb"))
            {
                std::fseek(fp, 0, SEEK_END);
                const long sz = std::ftell(fp);
                std::fseek(fp, 0, SEEK_SET);
                if (sz > 32 && sz < 32 * 1024 * 1024)
                {
                    ID3DBlob *b = nullptr;
                    if (SUCCEEDED(D3DCreateBlob(static_cast<SIZE_T>(sz), &b)) && b)
                    {
                        if (std::fread(b->GetBufferPointer(), 1, static_cast<size_t>(sz), fp) == static_cast<size_t>(sz))
                        {
                            std::fclose(fp);
                            *outBlob = b;
                            return S_OK;
                        }
                        b->Release();
                    }
                }
                std::fclose(fp);
            }
        }
        HRESULT hr = D3DCompile(src, len, name, nullptr, nullptr, "main", profile, flags, 0, outBlob, outErr);
        if (SUCCEEDED(hr) && *outBlob && useCache && !cachePath.empty())
        {
            const std::string tmpPath = cachePath + ".tmp";
            if (FILE *fp = std::fopen(tmpPath.c_str(), "wb"))
            {
                const size_t n = (*outBlob)->GetBufferSize();
                const bool wrote = std::fwrite((*outBlob)->GetBufferPointer(), 1, n, fp) == n;
                std::fclose(fp);
                if (wrote)
                    MoveFileExA(tmpPath.c_str(), cachePath.c_str(), MOVEFILE_REPLACE_EXISTING);
                else
                    DeleteFileA(tmpPath.c_str());
            }
        }
        return hr;
    }

    // On any early return before commit, release the partially built context.
    struct DxInitGuard
    {
        bool committed = false;
        ~DxInitGuard()
        {
            if (!committed)
                releaseDx11Ctx();
        }
    };

    bool makeStructured(ID3D11Device *dev, uint32_t bytes, uint32_t bind, const void *init, ID3D11Buffer **buf, ID3D11ShaderResourceView **srv,
                        D3D11_USAGE usage = D3D11_USAGE_DEFAULT, UINT cpuAccess = 0u)
    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = bytes;
        // An init payload forces IMMUTABLE; otherwise honor the caller's usage
        // (DYNAMIC + CPU_ACCESS_WRITE for the Map(WRITE_DISCARD) ring path).
        bd.Usage = init ? D3D11_USAGE_IMMUTABLE : usage;
        bd.BindFlags = bind;
        bd.CPUAccessFlags = init ? 0u : cpuAccess;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = 4;
        D3D11_SUBRESOURCE_DATA sd{};
        sd.pSysMem = init;
        if (dev->CreateBuffer(&bd, init ? &sd : nullptr, buf) != S_OK)
            return false;
        if (srv)
        {
            D3D11_SHADER_RESOURCE_VIEW_DESC srd{};
            srd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            srd.Buffer.NumElements = bytes / 4;
            if (dev->CreateShaderResourceView(*buf, &srd, srv) != S_OK)
                return false;
        }
        return true;
    }

    bool initDx11Ctx(std::string &failReason, bool dynamicPrims, uint32_t probeMode,
                     bool instSlotWanted, bool &instSlotSupported,
                     bool hwRtWanted, bool &hwRtReady,
                     bool ringActive, uint32_t ringCapacityBytes,
                     bool pixProbeWanted)
    {
        if (g_dx.tried)
            return g_dx.ok;
        g_dx.tried = true;
        failReason.clear();
        hwRtReady = false;

        // PS2X_GS_FAIL_TEST=context|shaders forces the matching failure path so
        // the player-visible notice and CPU fallback can be exercised (mirrors
        // GOW_GS_FAIL_TEST in the GOW design doc §8.11). Single value only.
        static const std::string s_failTest = [] {
            const char *e = std::getenv("PS2X_GS_FAIL_TEST");
            return e ? std::string(e) : std::string();
        }();
        const bool forceContext = (s_failTest == "context");
        const bool forceShaders = (s_failTest == "shaders");

        DxInitGuard initGuard;

        UINT flags = 0;
#ifdef _DEBUG
        flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
        D3D_FEATURE_LEVEL fls[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_10_0;
        HRESULT hr = E_FAIL;
        if (!forceContext)
        {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, fls, 4, D3D11_SDK_VERSION, &g_dx.dev, &got, &g_dx.ctx);
            if (hr == E_INVALIDARG) // runtime without 11_1 enum support
                hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, fls + 1, 3, D3D11_SDK_VERSION, &g_dx.dev, &got, &g_dx.ctx);
        }
        else
        {
            ps2xSafeLog( "[xtest] PS2X_GS_FAIL_TEST=context -> forced device failure\n");
        }
        if (FAILED(hr))
        {
            std::printf("[dx11] D3D11CreateDevice failed: 0x%08lx, trying WARP\n", static_cast<unsigned long>(hr));
            if (!forceContext)
                hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, fls + 1, 3, D3D11_SDK_VERSION, &g_dx.dev, &got, &g_dx.ctx);
            else
                hr = E_FAIL; // forced: WARP is skipped and also reported as failed
        }
        if (FAILED(hr))
        {
            std::printf("[dx11] device creation failed\n");
            failReason = "device create failed (HW+WARP)";
            return false; // initGuard releases any partial device/context
        }
        std::printf("[dx11] GS backend device ready (feature level %u.%u)\n", (unsigned)(got >> 12), (unsigned)((got >> 8) & 0xF));

        // ---- Batch 0: capability probe + dual-source self-test (always logged;
        // no render-path change, no per-frame cost) ----
        {
            D3D11_FEATURE_DATA_D3D11_OPTIONS opt0{};
            const HRESULT hrOpt0 = g_dx.dev->CheckFeatureSupport(
                D3D11_FEATURE_D3D11_OPTIONS, &opt0, sizeof(opt0));
            g_dx.mapNoOverwriteOnDynamicBufferSRV =
                SUCCEEDED(hrOpt0) && opt0.MapNoOverwriteOnDynamicBufferSRV != FALSE;
            ps2xSafeLog(
                "[dx11] caps: optionsHr=0x%08lX mapNoOverwriteOnDynamicBufferSRV=%d "
                "mapNoOverwriteOnDynamicConstantBuffer=%d constantBufferOffsetting=%d "
                "constantBufferPartialUpdate=%d outputMergerLogicOp=%d discardSeenByDriver=%d\n",
                static_cast<unsigned long>(hrOpt0),
                opt0.MapNoOverwriteOnDynamicBufferSRV ? 1 : 0,
                opt0.MapNoOverwriteOnDynamicConstantBuffer ? 1 : 0,
                opt0.ConstantBufferOffsetting ? 1 : 0,
                opt0.ConstantBufferPartialUpdate ? 1 : 0,
                opt0.OutputMergerLogicOp ? 1 : 0,
                opt0.DiscardAPIsSeenByDriver ? 1 : 0);
            // HD 4400 Dual-Source minimal self-test: only CreateBlendState
            // (no draw). SRC1_ALPHA / INV_SRC1_ALPHA must return S_OK on any
            // D3D11.0 device; logged for the record.
            D3D11_BLEND_DESC dsbd{};
            dsbd.RenderTarget[0].BlendEnable = TRUE;
            dsbd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC1_ALPHA;
            dsbd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC1_ALPHA;
            dsbd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
            dsbd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
            dsbd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
            dsbd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            dsbd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            ID3D11BlendState *dsProbe = nullptr;
            const HRESULT hrDs = g_dx.dev->CreateBlendState(&dsbd, &dsProbe);
            if (dsProbe)
                dsProbe->Release();
            ps2xSafeLog("[dx11] caps: dualSourceBlend(SRC1_ALPHA/INV_SRC1_ALPHA) CreateBlendState hr=0x%08lX -> %s\n",
                        static_cast<unsigned long>(hrDs), SUCCEEDED(hrDs) ? "OK" : "UNSUPPORTED");
        }

        // R8-3: per-instance slot identity + StartInstanceLocation. The
        // identity VB is a plain FL10+ instancing feature; the D3D11_OPTIONS
        // query additionally confirms the D3D11.1 runtime (the task brief
        // asked for it). ConstantBufferOffsetting is NOT required for this
        // path (we do not use VSSetConstantBuffers1). On any failure the
        // caller keeps the legacy per-subbatch slotCb Map/Unmap path.
        instSlotSupported = false;
        if (instSlotWanted)
        {
            D3D11_FEATURE_DATA_D3D11_OPTIONS opt{};
            const HRESULT hrOpt = g_dx.dev->CheckFeatureSupport(
                D3D11_FEATURE_D3D11_OPTIONS, &opt, sizeof(opt));
            const D3D_FEATURE_LEVEL fl = g_dx.dev->GetFeatureLevel();
            const bool flOk = fl >= D3D_FEATURE_LEVEL_10_0;
            instSlotSupported = flOk && SUCCEEDED(hrOpt);
            ps2xSafeLog(
                "[dx11] INST_SLOT requested: featureLevel=%u.%u optionsHr=0x%08lX "
                "constantBufferOffsetting=%d -> %s\n",
                static_cast<unsigned>(fl >> 12),
                static_cast<unsigned>((fl >> 8) & 0xF),
                static_cast<unsigned long>(hrOpt),
                opt.ConstantBufferOffsetting ? 1 : 0,
                instSlotSupported ? "enabled (identity VB + StartInstanceLocation)"
                                  : "UNSUPPORTED, falling back to slotCb Map path");
        }

        if (forceShaders)
        {
            ps2xSafeLog( "[xtest] PS2X_GS_FAIL_TEST=shaders -> forced shader compile failure\n");
            failReason = "shader compile failed";
            return false; // initGuard releases device/context
        }

        // shaders
        DxBlob vsBlob, psBlob, errBlob;
        hr = compileHlslCached(kVsSrc, sizeof(kVsSrc) - 1, "gs_draw_vs.hlsl", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, vsBlob.out(), errBlob.out());
        if (FAILED(hr))
        {
            std::printf("[dx11] VS compile failed: %s\n", errBlob.p ? (const char *)errBlob.p->GetBufferPointer() : "?");
            failReason = "shader compile failed";
            return false; // blobs and device are released by the guards
        }
        errBlob.reset(); // VS warnings must not be leaked/overwritten by the PS compile
        std::string psSrc = std::string(kPsSrcA) + kPsSrcB + kPsSrcC;
        if (pixProbeWanted)
        {
            // Batch 0: As>0x80 pixel census (only with PS2X_DX11_PS_STATS=1;
            // default path compiles without the atomics).
            strReplaceOnce(psSrc,
                           "const bool ok = shade(b, pos, p);",
                           "const bool ok = shade(b, pos, p);\n    if (ok) { InterlockedAdd(probePix[0], 1u); if (p.a > 128) InterlockedAdd(probePix[1], 1u); }");
        }
        hr = compileHlslCached(psSrc.c_str(), psSrc.size(), "gs_draw_ps.hlsl", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, psBlob.out(), errBlob.out());
        if (FAILED(hr))
        {
            std::printf("[dx11] PS compile failed: %s\n", errBlob.p ? (const char *)errBlob.p->GetBufferPointer() : "?");
            failReason = "shader compile failed";
            return false;
        }
        if (g_dx.dev->CreateVertexShader(vsBlob.p->GetBufferPointer(), vsBlob.p->GetBufferSize(), nullptr, &g_dx.vs) != S_OK ||
            g_dx.dev->CreatePixelShader(psBlob.p->GetBufferPointer(), psBlob.p->GetBufferSize(), nullptr, &g_dx.ps) != S_OK)
        {
            std::printf("[dx11] shader creation failed\n");
            failReason = "shader creation failed";
            return false;
        }
        // R8-3: input layout for the per-instance SLOTID identity. Created
        // unconditionally (cheap); bound only when INST_SLOT is active. The
        // VS also declares SV_VertexID/SV_InstanceID, which are system-value
        // semantics and must NOT appear in the input layout.
        {
            D3D11_INPUT_ELEMENT_DESC ie{};
            ie.SemanticName = "SLOTID";
            ie.SemanticIndex = 0;
            ie.Format = DXGI_FORMAT_R32_UINT;
            ie.InputSlot = 0;
            ie.AlignedByteOffset = 0;
            ie.InputSlotClass = D3D11_INPUT_PER_INSTANCE_DATA;
            ie.InstanceDataStepRate = 1;
            hr = g_dx.dev->CreateInputLayout(&ie, 1u,
                                             vsBlob.p->GetBufferPointer(),
                                             vsBlob.p->GetBufferSize(),
                                             &g_dx.slotInputLayout);
            if (FAILED(hr))
            {
                std::printf("[dx11] CreateInputLayout(SLOTID) failed: 0x%08lX\n",
                            static_cast<unsigned long>(hr));
                failReason = "input layout creation failed";
                return false;
            }
        }
        // vsBlob/psBlob/errBlob are released by their DxBlob destructors.

        // R14 Phase 1 HW_RT shaders. Unlike R8-2 (bbox quad + software edge
        // clip inside shade()), the HW VS now pulls the real triangle/sprite
        // vertices from primsBuf and emits SV_Position.z = Z * 2^-32, so the
        // hardware rasterizer/DSV does clipping, coverage and the depth test.
        // The HW PS has two variants derived from the same A+B+C shade():
        //   hwPs        : [earlydepthstencil], NO discard (ATE irrelevant /
        //                 always pass / neverFbOnly) -> early Z, no PS kill.
        //   hwPsDiscard : cutout variant with the software edge-return + shade
        //                 discard (ATE + AFAIL=KEEP genuine alpha cutout).
        // Init VS/PS + resolve CS replace the CPU UpdateSubresource loop and
        // the staging Map(READ) with GPU-side page init / compute resolve.
        // Any failure is non-fatal: hwRtReady_ stays false and the UAV path is used.
        if (hwRtWanted)
        {
            auto replaceAll = [](std::string &s, const std::string &from, const std::string &to) {
                if (from.empty())
                    return;
                size_t p = 0;
                while ((p = s.find(from, p)) != std::string::npos)
                {
                    s.replace(p, from.size(), to);
                    p += to.size();
                }
            };
            auto compileAndLog = [](const char *src, size_t len, const char *name, const char *profile,
                                    const char *what, ID3DBlob **outBlob) -> bool {
                ID3DBlob *blob = nullptr, *err = nullptr;
                HRESULT hr2 = compileHlslCached(src, len, name, profile,
                                                D3DCOMPILE_OPTIMIZATION_LEVEL3, &blob, &err);
                if (FAILED(hr2) || !blob)
                {
                    std::printf("[dx11] HW_RT %s compile failed: %s\n", what,
                                err ? (const char *)err->GetBufferPointer() : "?");
                    if (err) err->Release();
                    if (blob) blob->Release();
                    return false;
                }
                if (err) err->Release();
                *outBlob = blob;
                return true;
            };
            // ---- HW VS: real-geometry vertex pulling (TRIANGLELIST, 6 verts/prim) ----
            ID3DBlob *hwVsBlob0 = nullptr;
            if (compileAndLog(kHwVsSrc, std::strlen(kHwVsSrc), "gs_hw_vs.hlsl", "vs_5_0", "VS",
                              &hwVsBlob0))
            {
                if (g_dx.dev->CreateVertexShader(hwVsBlob0->GetBufferPointer(), hwVsBlob0->GetBufferSize(),
                                                 nullptr, &g_dx.hwVs) != S_OK)
                {
                    std::printf("[dx11] HW_RT VS creation failed; HW_RT disabled (UAV fallback)\n");
                    g_dx.hwVs = nullptr;
                }
                hwVsBlob0->Release();
            }
            // ---- init VS / init PS / resolve CS ----
            {
                ID3DBlob *b = nullptr;
                if (compileAndLog(kHwInitVsSrc, std::strlen(kHwInitVsSrc), "gs_hw_init_vs.hlsl", "vs_5_0", "init VS", &b))
                {
                    if (g_dx.dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_dx.hwInitVs) != S_OK)
                        g_dx.hwInitVs = nullptr;
                    b->Release();
                }
                b = nullptr;
                if (compileAndLog(kHwInitPsSrc, std::strlen(kHwInitPsSrc), "gs_hw_init_ps.hlsl", "ps_5_0", "init PS", &b))
                {
                    if (g_dx.dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_dx.hwInitPs) != S_OK)
                        g_dx.hwInitPs = nullptr;
                    b->Release();
                }
                b = nullptr;
                if (compileAndLog(kHwResolveCsSrc, std::strlen(kHwResolveCsSrc), "gs_hw_resolve_cs.hlsl", "cs_5_0", "resolve CS", &b))
                {
                    if (g_dx.dev->CreateComputeShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_dx.hwResolveCs) != S_OK)
                        g_dx.hwResolveCs = nullptr;
                    b->Release();
                }
            }
            // ---- HW PS: reuse A+B+C source, add g_instMode, replace main ----
            std::string hwPsSrc = psSrc;
            replaceAll(hwPsSrc,
                       "cbuffer Cb : register(b0) { uint g_slotBase; uint g_probeMode; };",
                       "cbuffer Cb : register(b0) { uint g_slotBase; uint g_probeMode; uint g_instMode; };");
            // R15 ARCH-FIX: HW_RT PS only READS vram (texture/CLUT fetches) and
            // writes color/depth through hardware RTV/DSV. Binding vram as a
            // read-only SRV (t3) instead of RWStructuredBuffer UAV (u2) lets
            // Intel HD 4400 use the L1/L2 texture cache and avoids the severe
            // Haswell RTV+DSV+DualSource+UAV driver slow-path!
            // probePix stays at u2 (only bound when PS2X_DX11_PS_STATS=1).
            replaceAll(hwPsSrc,
                       "RWStructuredBuffer<uint> vram : register(u0);",
                       "StructuredBuffer<uint> vram : register(t3);");
            replaceAll(hwPsSrc,
                       "RWStructuredBuffer<uint> probePix : register(u2);",
                       "RWStructuredBuffer<uint> probePix : register(u2);");
            // R15-REJECT-A2: strip the software-UAV-only write functions from the
            // HW PS copy. writePsm/rmw assign vram / call Interlocked RMW; against
            // the read-only SRV t3 that is an HLSL semantic error and makes both
            // early/discard variants fail to compile. readPsm and the shade helpers
            // are retained (texture decode still reads vram).
            bool hwPsStripOk = true;
            hwPsStripOk = stripHwWriteFunction(hwPsSrc,
                       "void writePsm(uint psm, uint base, uint bw, uint x, uint y, uint value)",
                       "uint rgba5551To8888(uint c)", "writePsm") && hwPsStripOk;
            hwPsStripOk = stripHwWriteFunction(hwPsSrc,
                       "void rmw(uint b, int x, int y, int r, int g, int bch, int a, uint zv, uint flags, uint test, uint fpsm, uint fbp, uint fbw, uint zbp, uint zpsm,",
                       "struct PixelIn", "rmw") && hwPsStripOk;
            if (hwPsStripOk && hwPsHasVramWrite(hwPsSrc))
            {
                ps2xSafeLog("[dx11] HW_RT PS: residual vram write after strip; HW_RT disabled (UAV fallback)\n");
                hwPsStripOk = false;
            }
            const std::string mainMarker = "void main(float4 pos : SV_Position, uint iid : SV_InstanceID)";
            const size_t mainPos = hwPsSrc.find(mainMarker);
            if (!hwPsStripOk)
            {
                // strip/validation already logged a clear reason; do not build HW PS.
            }
            else if (mainPos == std::string::npos)
            {
                std::printf("[dx11] HW_RT PS main marker not found; HW_RT disabled (UAV fallback)\n");
            }
            else
            {
                hwPsSrc.erase(mainPos);
                const char *hwPsMainTail = R"hlsl(
// R14 Phase-1 HW_RT entry: shade() does texture sampling, fog, alpha
// classification (ATE), FBA source alpha; the HW rasterizer/DSV does coverage
// and the Z test/write from SV_Position.z. SV_Target1.a = pre-FBA As/128.
struct HwPsOut
{
    float4 color : SV_Target0;
    float4 fac : SV_Target1;
};
__MAIN_ATTR__
HwPsOut main(float4 pos : SV_Position, uint slot : TEXCOORD0)
{
    const uint b = slot * STRIDE;
    PixelIn p;
__SHADE_CALL__
    uint aout = p.a;
    if (p.writeAlpha && ((P(b, FBA) & 1u) != 0u) && p.fpsm != 1u)
        aout = aout | 0x80u;
    HwPsOut o;
    o.color = float4(float(p.r) / 255.0, float(p.g) / 255.0,
                     float(p.b) / 255.0, float(aout) / 255.0);
    o.fac = float4(0.0, 0.0, 0.0, saturate(float(p.a) / 128.0));
__PROBE__
    return o;
}
)hlsl";
                auto buildMain = [&](const std::string &attr, const std::string &shadeCall, const std::string &probe, std::string &out) {
                    out = hwPsSrc;
                    out += hwPsMainTail;
                    replaceAll(out, "__MAIN_ATTR__", attr);
                    replaceAll(out, "__SHADE_CALL__", shadeCall);
                    replaceAll(out, "__PROBE__", pixProbeWanted ? probe : "");
                };
                // early-depth variant: remove the software triangle edge return
                // (hardware rasterizer clips) and never discard. No SV_Depth
                // output: depth comes from SV_Position.z interpolation.
                std::string earlyBase = hwPsSrc;
                replaceAll(earlyBase,
                           "if (w0 < -eps || w1 < -eps || w2 < -eps)\n            return false;\n",
                           "");
                std::string earlySrc;
                {
                    const char *tail = R"hlsl(
// R14 Phase-1 early-depth entry: [earlydepthstencil], NO discard. Used for
// ATE=0, ATE always-pass and ATE never+FBA_ONLY(DepthWriteMask=ZERO). The
// hardware rasterizer already clipped the triangle edges.
struct HwPsOut
{
    float4 color : SV_Target0;
    float4 fac : SV_Target1;
};
[earlydepthstencil]
HwPsOut main(float4 pos : SV_Position, uint slot : TEXCOORD0)
{
    const uint b = slot * STRIDE;
    PixelIn p;
    shade(b, pos, p);
    uint aout = p.a;
    if (p.writeAlpha && ((P(b, FBA) & 1u) != 0u) && p.fpsm != 1u)
        aout = aout | 0x80u;
    HwPsOut o;
    o.color = float4(float(p.r) / 255.0, float(p.g) / 255.0,
                     float(p.b) / 255.0, float(aout) / 255.0);
    o.fac = float4(0.0, 0.0, 0.0, saturate(float(p.a) / 128.0));
__PROBE__
    return o;
}
)hlsl";
                    earlySrc = earlyBase + tail;
                    replaceAll(earlySrc, "__PROBE__",
                               pixProbeWanted ? "    InterlockedAdd(probePix[0], 1u); if (p.a > 128) InterlockedAdd(probePix[1], 1u);" : "");
                }
                // discard variant: genuine cutout (ATE + AFAIL=KEEP) keeps the
                // software edge return + shade/writesFb discard.
                std::string discSrc;
                buildMain("", "    if (!shade(b, pos, p))\n        discard;\n    if (!p.writesFb)\n        discard;"
                          + std::string(pixProbeWanted ? "\n    InterlockedAdd(probePix[0], 1u); if (p.a > 128) InterlockedAdd(probePix[1], 1u);" : ""),
                          "",
                          discSrc);
                {
                    // R14b: compile the two heavy HW PS variants on parallel
                    // threads. Each one is a full copy of A+B+C shade() and
                    // takes ~1 min with the D3DCompile optimizer; serial that
                    // added ~2 min to startup on top of the base PS.
                    struct HwPsJob
                    {
                        const char *src;
                        size_t len;
                        const char *name;
                        const char *what;
                        ID3DBlob *blob;
                        ID3DBlob *err;
                        HRESULT hr;
                    };
                    auto hwCompileThread = [](LPVOID arg) -> DWORD {
                        HwPsJob *j = (HwPsJob *)arg;
                        j->blob = nullptr;
                        j->err = nullptr;
                        // R15-REJECT-A2: keep the D3DCompile error blob in the job; the
                        // main thread prints it after join. No printf in the worker,
                        // avoiding concurrent stderr races.
                        j->hr = compileHlslCached(j->src, j->len, j->name, "ps_5_0",
                                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, &j->blob, &j->err);
                        return 0;
                    };
                    HwPsJob jobE{earlySrc.c_str(), earlySrc.size(), "gs_hw_ps_early.hlsl", "PS(early)", nullptr, nullptr, E_FAIL};
                    HwPsJob jobD{discSrc.c_str(), discSrc.size(), "gs_hw_ps_discard.hlsl", "PS(discard)", nullptr, nullptr, E_FAIL};
                    HANDLE thE = CreateThread(nullptr, 0, hwCompileThread, &jobE, 0, nullptr);
                    HANDLE thD = CreateThread(nullptr, 0, hwCompileThread, &jobD, 0, nullptr);
                    if (!thE) hwCompileThread(&jobE);
                    if (!thD) hwCompileThread(&jobD);
                    if (thE) { WaitForSingleObject(thE, INFINITE); CloseHandle(thE); }
                    if (thD) { WaitForSingleObject(thD, INFINITE); CloseHandle(thD); }
                    if (SUCCEEDED(jobE.hr) && jobE.blob)
                    {
                        if (g_dx.dev->CreatePixelShader(jobE.blob->GetBufferPointer(), jobE.blob->GetBufferSize(), nullptr, &g_dx.hwPs) != S_OK)
                        {
                            std::printf("[dx11] HW_RT PS(early) creation failed; HW_RT disabled (UAV fallback)\n");
                            g_dx.hwPs = nullptr;
                        }
                        jobE.blob->Release();
                        jobE.blob = nullptr;
                    }
                    else
                    {
                        ps2xSafeLog("[dx11] HW_RT PS(early) compile failed hr=0x%08lX\n", (unsigned long)jobE.hr);
                        if (jobE.err)
                        {
                            ps2xSafeLog("[dx11] HW_RT PS(early) D3DCompile: %.*s\n",
                                        (int)jobE.err->GetBufferSize(),
                                        static_cast<const char *>(jobE.err->GetBufferPointer()));
                            jobE.err->Release();
                            jobE.err = nullptr;
                        }
                        if (jobE.blob) { jobE.blob->Release(); jobE.blob = nullptr; }
                    }
                    if (SUCCEEDED(jobD.hr) && jobD.blob)
                    {
                        if (g_dx.dev->CreatePixelShader(jobD.blob->GetBufferPointer(), jobD.blob->GetBufferSize(), nullptr, &g_dx.hwPsDiscard) != S_OK)
                            g_dx.hwPsDiscard = nullptr;
                        jobD.blob->Release();
                        jobD.blob = nullptr;
                    }
                    else
                    {
                        ps2xSafeLog("[dx11] HW_RT PS(discard) compile failed hr=0x%08lX\n", (unsigned long)jobD.hr);
                        if (jobD.err)
                        {
                            ps2xSafeLog("[dx11] HW_RT PS(discard) D3DCompile: %.*s\n",
                                        (int)jobD.err->GetBufferSize(),
                                        static_cast<const char *>(jobD.err->GetBufferPointer()));
                            jobD.err->Release();
                            jobD.err = nullptr;
                        }
                        if (jobD.blob) { jobD.blob->Release(); jobD.blob = nullptr; }
                    }
                }
            }
        }

        // R15 ARCH-FIX: VRAM buffer + read-only SRV (g_dx.vramSrv for HW_RT PS
        // & hwInitPs) + UAV (g_dx.vramUav for legacy UAV PS & hwResolveCs) + staging.
        if (!makeStructured(g_dx.dev, kVramSize, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, nullptr, &g_dx.vramBuf, &g_dx.vramSrv))
            return false;
        {
            D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
            ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            ud.Buffer.NumElements = kVramSize / 4;
            if (g_dx.dev->CreateUnorderedAccessView(g_dx.vramBuf, &ud, &g_dx.vramUav) != S_OK)
                return false;
            D3D11_BUFFER_DESC sd{};
            sd.ByteWidth = kVramSize;
            sd.Usage = D3D11_USAGE_STAGING;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (g_dx.dev->CreateBuffer(&sd, nullptr, &g_dx.vramStaging) != S_OK)
                return false;
        }

        // page tables (order must match gs_draw T_* offsets)
        std::vector<uint8_t> tabBytes;
        tabBytes.reserve(1441792u * 2u);
        size_t total = 0;
        for (int i = 0; i < 8; ++i)
        {
            size_t e = 0;
            const uint16_t *p = GSMem::ExportPageTable(i, &e);
            if (!p || e == 0)
            {
                std::printf("[dx11] page table %d missing\n", i);
                return false;
            }
            tabBytes.resize(tabBytes.size() + e * 2u);
            std::memcpy(tabBytes.data() + total * 2u, p, e * 2u);
            total += e;
        }
        if (total != 1441792u)
        {
            std::printf("[dx11] page table total %zu != 1441792\n", total);
            return false;
        }
        if (!makeStructured(g_dx.dev, static_cast<uint32_t>(total * 2u), D3D11_BIND_SHADER_RESOURCE, tabBytes.data(), &g_dx.tablesBuf, &g_dx.tablesSrv))
            return false;

        // CLUT ring + prim slots. Sized for a full frontend SubmitRun
        // (kRunMaxPrims); the legacy per-flush path only touches the first
        // kMaxBatchPrims slots. PS2X_DX11_DYNAMIC_RING=1 makes it a DYNAMIC
        // buffer (Map WRITE_DISCARD); otherwise DEFAULT + UpdateSubresource.
        if (!makeStructured(g_dx.dev, kDefaultMaxClutSlots * 1024u, D3D11_BIND_SHADER_RESOURCE, nullptr, &g_dx.clutBuf, &g_dx.clutSrv))
            return false;
        {
            // R9-2: an active frame ring needs a DYNAMIC buffer (Map only) and
            // the full ring capacity; otherwise keep the exact legacy sizing
            // (one run, kRunMaxPrims*kPrimBytes) and usage.
            const bool primDynamic = dynamicPrims || ringActive;
            const D3D11_USAGE primUsage = primDynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
            const UINT primCpu = primDynamic ? D3D11_CPU_ACCESS_WRITE : 0u;
            const UINT primBufBytes = ringActive
                ? ringCapacityBytes
                : static_cast<UINT>(kRunMaxPrims * kPrimBytes);
            if (!makeStructured(g_dx.dev, primBufBytes, D3D11_BIND_SHADER_RESOURCE, nullptr,
                                &g_dx.primsBuf, &g_dx.primsSrv, primUsage, primCpu))
                return false;
        }

        // Batch 2 (G2-2 RING): D3D11_QUERY_EVENT frame-boundary fence. Created
        // only when the ring is active; a failed CreateQuery degrades to the
        // unfenced DISCARD-per-frame ring (still correct, no query poll).
        if (ringActive && g_dx.dev)
        {
            D3D11_QUERY_DESC qd{};
            qd.Query = D3D11_QUERY_EVENT;
            const HRESULT hrQ = g_dx.dev->CreateQuery(&qd, &g_dx.ringFenceQuery);
            const bool qOk = SUCCEEDED(hrQ) && g_dx.ringFenceQuery != nullptr;
            ps2xSafeLog("[dx11] Batch2 ring fence query hr=0x%08lX -> %s\n",
                        static_cast<unsigned long>(hrQ), qOk ? "OK" : "UNAVAILABLE");
            if (!g_dx.mapNoOverwriteOnDynamicBufferSRV)
                ps2xSafeLog("[dx11] Batch2 ring: MapNoOverwriteOnDynamicBufferSRV=0 -> "
                            "conservative DISCARD-per-run fallback\n");
        }

        // Batch 0: As>0x80 pixel census buffer (16 bytes: [0]=shaded px,
        // [1]=px with final alpha > 128, [2..3]=reserved). Only created when
        // pixProbeWanted (PS2X_DX11_PS_STATS=1); default path creates nothing.
        g_dx.probePixOn = false;
        if (pixProbeWanted)
        {
            D3D11_BUFFER_DESC pbd{};
            pbd.ByteWidth = 16;
            pbd.Usage = D3D11_USAGE_DEFAULT;
            pbd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
            pbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            pbd.StructureByteStride = 4;
            const uint32_t zero4[4] = {0u, 0u, 0u, 0u};
            D3D11_SUBRESOURCE_DATA pinit{};
            pinit.pSysMem = zero4;
            if (SUCCEEDED(g_dx.dev->CreateBuffer(&pbd, &pinit, &g_dx.probePixBuf)))
            {
                D3D11_UNORDERED_ACCESS_VIEW_DESC pud{};
                pud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
                pud.Buffer.NumElements = 4;
                if (SUCCEEDED(g_dx.dev->CreateUnorderedAccessView(g_dx.probePixBuf, &pud, &g_dx.probePixUav)))
                {
                    D3D11_BUFFER_DESC psb{};
                    psb.ByteWidth = 16;
                    psb.Usage = D3D11_USAGE_STAGING;
                    psb.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    if (SUCCEEDED(g_dx.dev->CreateBuffer(&psb, nullptr, &g_dx.probePixStaging)))
                        g_dx.probePixOn = true;
                }
            }
            if (!g_dx.probePixOn)
                ps2xSafeLog("[dx11] Batch0 pixel census unavailable (buffer creation failed)\n");
        }

        // Slot-base constant buffer (register b0 in VS+PS). Default 0 keeps
        // the legacy iid*STRIDE indexing; the run-batch path writes the first
        // slot index of each flushed batch. The second uint is the R8-1
        // PERF_PROBE mode (0 = baseline); the 16-byte initial payload keeps
        // the D3D11 constant-buffer read within the buffer.
        // D3D11 rule: a buffer updated with Map(WRITE_DISCARD) MUST be
        // D3D11_USAGE_DYNAMIC + D3D11_CPU_ACCESS_WRITE; USAGE_DEFAULT cannot
        // be Map()'d (Map returns E_INVALIDARG). ByteWidth 16 is a multiple of
        // D3D11_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT (16); the HLSL cbuffer
        // holds two uints and is padded to 16 bytes. Initial data is legal for
        // a DYNAMIC buffer at creation.
        {
            D3D11_BUFFER_DESC cbd{};
            cbd.ByteWidth = kSlotCbBytes;
            cbd.Usage = D3D11_USAGE_DYNAMIC;
            cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            // b0 = { g_slotBase, g_probeMode, g_instMode, pad }. g_instMode
            // is 1 only when the identity-VB path was capability-verified.
            const uint32_t initCb[4] = {0u, probeMode, instSlotSupported ? 1u : 0u, 0u};
            D3D11_SUBRESOURCE_DATA cd{};
            cd.pSysMem = initCb;
            if (g_dx.dev->CreateBuffer(&cbd, &cd, &g_dx.slotCb) != S_OK)
                return false;
        }

        // R8-3: static per-instance identity buffer. Instance i carries the
        // absolute run-slot index i (the GPU offsets instance fetching by
        // StartInstanceLocation, so the VS receives the absolute slot via
        // SLOTID and never needs the per-subbatch slotCb Map). Sized for a
        // full SubmitRun (kRunMaxPrims); the legacy path never binds it.
        if (instSlotSupported)
        {
            std::vector<uint32_t> identity(kRunMaxPrims);
            for (uint32_t i = 0; i < kRunMaxPrims; ++i)
                identity[i] = i;
            D3D11_BUFFER_DESC ibd{};
            ibd.ByteWidth = kRunMaxPrims * sizeof(uint32_t);
            ibd.Usage = D3D11_USAGE_DEFAULT;
            ibd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA idd{};
            idd.pSysMem = identity.data();
            if (g_dx.dev->CreateBuffer(&ibd, &idd, &g_dx.slotInstBuf) != S_OK)
            {
                std::printf("[dx11] slot identity VB creation failed\n");
                failReason = "slot instance buffer creation failed";
                return false;
            }
        }

        // R14 Phase 1 HW_RT: color RTV + SRV (R8G8B8A8_UNORM), depth DSV (D32_FLOAT)
        // + SRV (R32_FLOAT, from R32_TYPELESS) for compute resolve, DS state
        // cache for the 4 ZTST funcs x {ZERO, ALL} write masks, init depth state,
        // rasterizer states, HwAux cbuffer. No staging texture (resolve is GPU).
        if (hwRtWanted && g_dx.hwVs && g_dx.hwPs && g_dx.hwPsDiscard &&
            g_dx.hwInitVs && g_dx.hwInitPs && g_dx.hwResolveCs)
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = 2048;
            td.Height = 2048;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            if (SUCCEEDED(g_dx.dev->CreateTexture2D(&td, nullptr, &g_dx.hwColorTex)) &&
                SUCCEEDED(g_dx.dev->CreateRenderTargetView(g_dx.hwColorTex, nullptr, &g_dx.hwRtv)) &&
                SUCCEEDED(g_dx.dev->CreateShaderResourceView(g_dx.hwColorTex, nullptr, &g_dx.hwColorSrv)))
            {
            }
            else
            {
                std::printf("[dx11] HW_RT color RTV/SRV creation failed\n");
            }

            D3D11_TEXTURE2D_DESC zd{};
            zd.Width = 2048;
            zd.Height = 2048;
            zd.MipLevels = 1;
            zd.ArraySize = 1;
            zd.Format = DXGI_FORMAT_R32_TYPELESS;
            zd.SampleDesc.Count = 1;
            zd.Usage = D3D11_USAGE_DEFAULT;
            zd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
            if (SUCCEEDED(g_dx.dev->CreateTexture2D(&zd, nullptr, &g_dx.hwDepthTex)))
            {
                D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
                dsvd.Format = DXGI_FORMAT_D32_FLOAT;
                dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
                if (FAILED(g_dx.dev->CreateDepthStencilView(g_dx.hwDepthTex, &dsvd, &g_dx.hwDsv)))
                    std::printf("[dx11] HW_RT DSV creation failed\n");
                D3D11_SHADER_RESOURCE_VIEW_DESC srd{};
                srd.Format = DXGI_FORMAT_R32_FLOAT;
                srd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                srd.Texture2D.MipLevels = 1;
                if (FAILED(g_dx.dev->CreateShaderResourceView(g_dx.hwDepthTex, &srd, &g_dx.hwDepthSrv)))
                    std::printf("[dx11] HW_RT depth SRV creation failed\n");
            }
            else
            {
                std::printf("[dx11] HW_RT depth texture creation failed\n");
            }

            D3D11_BLEND_DESC bd{};
            bd.RenderTarget[0].BlendEnable = FALSE;
            bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            g_dx.dev->CreateBlendState(&bd, &g_dx.hwBlendOpaque);

            // R14: hardware DSV states indexed by [PS2 ZTST*2 + (writeAll?1:0)].
            // ZTST: 0 NEVER, 1 ALWAYS, 2 GEQUAL, 3 GREATER.
            static const D3D11_COMPARISON_FUNC kCmp[4] = {
                D3D11_COMPARISON_NEVER, D3D11_COMPARISON_ALWAYS,
                D3D11_COMPARISON_GREATER_EQUAL, D3D11_COMPARISON_GREATER};
            for (uint32_t f = 0; f < 4; ++f)
            {
                for (uint32_t wm = 0; wm < 2; ++wm)
                {
                    D3D11_DEPTH_STENCIL_DESC dsd{};
                    dsd.DepthEnable = TRUE;
                    dsd.DepthWriteMask = wm ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
                    dsd.DepthFunc = kCmp[f];
                    dsd.StencilEnable = FALSE;
                    g_dx.dev->CreateDepthStencilState(&dsd, &g_dx.hwDsCache[f * 2u + wm]);
                }
            }
            {
                D3D11_DEPTH_STENCIL_DESC dsd{};
                dsd.DepthEnable = TRUE;
                dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
                dsd.DepthFunc = D3D11_COMPARISON_ALWAYS;
                dsd.StencilEnable = FALSE;
                g_dx.dev->CreateDepthStencilState(&dsd, &g_dx.hwDsInit);
            }

            D3D11_RASTERIZER_DESC rd{};
            rd.FillMode = D3D11_FILL_SOLID;
            rd.CullMode = D3D11_CULL_NONE;
            rd.FrontCounterClockwise = FALSE;
            rd.DepthClipEnable = TRUE;
            rd.ScissorEnable = TRUE;
            g_dx.dev->CreateRasterizerState(&rd, &g_dx.hwRaster);
            rd.ScissorEnable = FALSE;
            g_dx.dev->CreateRasterizerState(&rd, &g_dx.hwRasterInit);

            {
                D3D11_BUFFER_DESC cbd{};
                cbd.ByteWidth = kHwAuxBytes; // 548 uint32 = 2192 B = 137 x 16 (see kHwAuxWords static_asserts)
                cbd.Usage = D3D11_USAGE_DYNAMIC;
                cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                g_dx.dev->CreateBuffer(&cbd, nullptr, &g_dx.hwAuxCb);
            }

            bool dsAll = true;
            for (int di = 0; di < 8; ++di)
            {
                if (!g_dx.hwDsCache[di])
                    dsAll = false;
            }
            if (g_dx.hwRtv && g_dx.hwColorSrv && g_dx.hwDepthSrv && g_dx.hwDsv &&
                g_dx.hwBlendOpaque && dsAll && g_dx.hwDsInit && g_dx.hwRaster &&
                g_dx.hwRasterInit && g_dx.hwAuxCb)
            {
                hwRtReady = true;
                ps2xSafeLog("[dx11] HW_RT Phase1 enabled: real-triangle VS + D32F DSV + "
                            "early-depth PS/discard PS + GPU init/resolve\n");
            }
            else
            {
                ps2xSafeLog("[dx11] HW_RT requested but resource/state creation incomplete; "
                            "using UAV path\n");
            }
        }

        g_dx.vp.TopLeftX = 0.0f;
        g_dx.vp.TopLeftY = 0.0f;
        g_dx.vp.Width = 2048.0f;
        g_dx.vp.Height = 2048.0f;
        g_dx.vp.MinDepth = 0.0f;
        g_dx.vp.MaxDepth = 1.0f;
        g_dx.ok = true;
        initGuard.committed = true;
        return true;
    }

    // Calibrate the invariant TSC against QPC with a short sleep. Used only to
    // convert the __rdtsc() cycle counters to milliseconds in the stats line.
    uint64_t calibrateTscHz()
    {
        LARGE_INTEGER qf{};
        if (!QueryPerformanceFrequency(&qf) || qf.QuadPart <= 0)
            return 0;
        LARGE_INTEGER q0{}, q1{};
        QueryPerformanceCounter(&q0);
        const uint64_t t0 = __rdtsc();
        Sleep(15);
        QueryPerformanceCounter(&q1);
        const uint64_t t1 = __rdtsc();
        const double sec = static_cast<double>(q1.QuadPart - q0.QuadPart) / static_cast<double>(qf.QuadPart);
        if (sec <= 0.0)
            return 0;
        return static_cast<uint64_t>(static_cast<double>(t1 - t0) / sec + 0.5);
    }

    // --------------------------------------------------------------- backend
    class GSDx11Backend final : public GSRasterBackend
    {
    public:
        GSDx11Backend()
            : cpu_(std::make_unique<GSCpuBackend>())
        {
            const char *c = std::getenv("PS2X_GS_COMPARE");
            compare_ = c && c[0] == '1';
            if (compare_)
                ref_ = std::make_unique<GSCpuBackend>();
            const char *mc = std::getenv("PS2X_DX11_MAXCLUT");
            maxClutSlots_ = mc ? std::clamp<uint32_t>(static_cast<uint32_t>(std::strtoul(mc, nullptr, 10)), 64u, kDefaultMaxClutSlots) : kDefaultMaxClutSlots;
            // Prim batching is on by default; PS2X_DX11_BATCH=0 restores the
            // original one-Draw()/one-UpdateSubresource-per-primitive path.
            const char *be = std::getenv("PS2X_DX11_BATCH");
            batchEnabled_ = !(be && be[0] == '0');
            uint32_t bmax = kMaxBatchPrims;
            const char *bm = std::getenv("PS2X_DX11_BATCH_MAX");
            if (bm && bm[0])
                bmax = std::clamp<uint32_t>(static_cast<uint32_t>(std::strtoul(bm, nullptr, 10)), 1u, kMaxBatchPrims);
            maxBatch_ = batchEnabled_ ? bmax : 1u;

            // G2-1 (D1+D2): conservative disjointness proof before a prim may
            // join an unflushed batch. Default OFF: unset or "0" restores the
            // legacy bbox-overlap path byte-for-byte. MODE 1 = tile occupancy
            // proof (this implementation); MODE 2 is reserved for the optional
            // 2D SAT tier (see design doc, not wired in this patch).
            const char *d1 = std::getenv("PS2X_DX11_D1D2");
            d1d2Wanted_ = !!(d1 && d1[0] != '0');
            const char *d1m = std::getenv("PS2X_DX11_D1D2_MODE");
            d1d2Mode_ = d1m ? std::clamp<uint32_t>(static_cast<uint32_t>(std::strtoul(d1m, nullptr, 10)), 1u, 2u) : 1u;

            // Stats cadence (presents). Default 10; 0/1 => every present.
            statEvery_ = 10u;
            if (const char *se = std::getenv("PS2X_DX11_STAT_EVERY"); se && se[0])
                statEvery_ = std::clamp<uint32_t>(static_cast<uint32_t>(std::strtoul(se, nullptr, 10)), 1u, 100000u);

            // fb9 zero-pixel skip. Default 0 = exact legacy behavior. "1"
            // enables all four proven branches; a 1..15 bitmask selects them.
            skipEmptyMask_ = 0u;
            if (const char *sk = std::getenv("PS2X_DX11_SKIP_EMPTY"); sk && sk[0])
            {
                const unsigned long v = std::strtoul(sk, nullptr, 0);
                skipEmptyMask_ = (v == 1u) ? 0xFu : static_cast<uint32_t>(v & 0xFu);
            }

            // Dynamic ring upload (Map WRITE_DISCARD). Default off.
            dynamicRing_ = false;
            if (const char *dr = std::getenv("PS2X_DX11_DYNAMIC_RING"); dr && dr[0] == '1')
                dynamicRing_ = true;

            // SubmitRun run-level upload + slot-offset draws. Default off.
            runBatch_ = false;
            if (const char *rb = std::getenv("PS2X_DX11_RUNBATCH"); rb && rb[0] == '1')
                runBatch_ = true;

            // R9-2 G2a: frame-append DYNAMIC ring for run uploads. Default off.
            // When off the primsBuf size and every upload path are unchanged.
            // RING only takes effect together with RUNBATCH (otherwise inert).
            ringUploadWanted_ = false;
            if (const char *rr = std::getenv("PS2X_DX11_RING"); rr && rr[0] == '1')
                ringUploadWanted_ = true;
            constexpr uint64_t kRingDefaultBytes = 32ull * 1024ull * 1024ull;
            uint64_t ringBytes = kRingDefaultBytes; // 32 MiB default
            if (const char *rbs = std::getenv("PS2X_DX11_RING_BYTES"); rbs && rbs[0])
            {
                char *endp = nullptr;
                const unsigned long long parsed = std::strtoull(rbs, &endp, 10);
                while (endp && *endp == ' ')
                    ++endp; // tolerate trailing spaces
                // Malformed (no digits / trailing junk) or zero keeps the 32 MiB
                // default instead of being clamped down to the 16 MiB floor.
                if (endp == rbs || *endp != '\0' || parsed == 0ull)
                {
                    ps2xSafeLog("[dx11] invalid PS2X_DX11_RING_BYTES='%s'; "
                                "using default 32 MiB\n",
                                rbs);
                    ringBytes = kRingDefaultBytes;
                }
                else
                {
                    ringBytes = static_cast<uint64_t>(parsed);
                }
            }
            ringBytes = std::clamp<uint64_t>(ringBytes,
                                             16ull * 1024ull * 1024ull,
                                             64ull * 1024ull * 1024ull);
            ringBytes = (ringBytes / kPrimBytes) * kPrimBytes; // 320B aligned
            ringCapacityBytes_ = static_cast<uint32_t>(ringBytes);
            ringActive_ = ringUploadWanted_ && runBatch_;

            // R9-2: COMPARE decouple. When on, ref_ receives every prim in
            // submission order independently while the GPU keeps the
            // RUNBATCH / future HW_RT fast path. Default off keeps the old
            // "ref_ forces per-prim" behaviour byte-for-byte.
            cmpDecouple_ = false;
            if (const char *cd = std::getenv("PS2X_DX11_CMP_DECOUPLE"); cd && cd[0] == '1')
                cmpDecouple_ = true;

            // R9-2: detailed compare diagnostics (frame seq, refPrims,
            // display-area bytes, first-diff / first->10% frame dumps).
            // Default off: compareFrames keeps its exact original log format.
            cmpDetail_ = false;
            if (const char *cdt = std::getenv("PS2X_DX11_CMP_DETAIL"); cdt && cdt[0] == '1')
                cmpDetail_ = true;

            // R8-3: per-instance slot identity VB + StartInstanceLocation,
            // eliminating the per-subbatch slotCb Map/Unmap. Default 0; the
            // feature-level/options capability check happens in initDx11Ctx
            // and an unsupported device safely falls back to slotCb.
            instSlotWanted_ = false;
            if (const char *is = std::getenv("PS2X_DX11_INST_SLOT"); is && is[0] == '1')
                instSlotWanted_ = true;

            // R15 ARCH-FIX: Hardware RTV+DSV + W2 fast path (SRV vram + state
            // cache + compact dirty-page init/resolve) is now DEFAULT ON.
            // Set PS2X_DX11_HW_RT=0 or PS2X_DX11_HW_RT_W2=0 to fall back for A/B.
            hwRtWanted_ = true;
            if (const char *hr = std::getenv("PS2X_DX11_HW_RT"); hr && hr[0] == '0')
                hwRtWanted_ = false;
            hwW2_ = hwRtWanted_;
            if (const char *w2 = std::getenv("PS2X_DX11_HW_RT_W2"); w2 && w2[0] == '0')
                hwW2_ = false;

            // ---- R8-1 diagnostics (all default off; unset => baseline) ----
            // PERF_PROBE: 0 normal, 1 strip PS/VS work (NULL_PS alias), 2 skip
            // driver Draw calls. Explicit PERF_PROBE wins over the alias.
            probeMode_ = 0;
            probeEnvSet_ = false;
            if (const char *pp = std::getenv("PS2X_DX11_PERF_PROBE"); pp && pp[0])
            {
                probeEnvSet_ = true;
                probeMode_ = std::clamp<uint32_t>(static_cast<uint32_t>(std::strtoul(pp, nullptr, 10)), 0u, 2u);
            }
            else if (const char *np = std::getenv("PS2X_DX11_NULL_PS"); np && np[0] == '1')
            {
                probeMode_ = 1;
            }
            probeTimingOn_ = probeEnvSet_ || probeMode_ != 0u;
            frameDiag_ = false;
            if (const char *fd = std::getenv("PS2X_DX11_FRAME_DIAG"); fd && fd[0] == '1')
                frameDiag_ = true;
            primDiag_ = false;
            if (const char *pd = std::getenv("PS2X_DX11_PRIM_DIAG"); pd && pd[0] == '1')
                primDiag_ = true;
            coverPx_ = false;
            if (const char *cp = std::getenv("PS2X_DX11_COVERED_PX"); cp && cp[0] == '1')
                coverPx_ = true;

            // R9-1 G1: HW_RT_SURVEY pure observation (default off). The env is
            // read once at construction ("first-use cache"); no prim is ever
            // rejected and no render state changes.
            hwSurvey_ = false;
            if (const char *sv = std::getenv("PS2X_DX11_HW_RT_SURVEY"); sv && sv[0] == '1')
                hwSurvey_ = true;
            surveyEvery_ = 60u;
            if (const char *se = std::getenv("PS2X_DX11_SURVEY_EVERY"); se && se[0])
                surveyEvery_ = std::clamp<uint32_t>(
                    static_cast<uint32_t>(std::strtoul(se, nullptr, 10)), 1u, 100000u);

            // R9-2 G1: upload decomposition QPC diagnostics (default off).
            updDiag_ = false;
            if (const char *ud = std::getenv("PS2X_DX11_UPD_DIAG"); ud && ud[0] == '1')
                updDiag_ = true;
            updEvery_ = 60u;
            if (const char *ue = std::getenv("PS2X_DX11_UPD_EVERY"); ue && ue[0])
                updEvery_ = std::clamp<uint32_t>(
                    static_cast<uint32_t>(std::strtoul(ue, nullptr, 10)), 1u, 100000u);

            // G2-2: PS/UAV cheap attribute census (default off). Unset or "0"
            // leaves the existing path untouched; no GPU query/device object.
            psStats_ = false;
            if (const char *ps = std::getenv("PS2X_DX11_PS_STATS"); ps && ps[0] == '1')
                psStats_ = true;
            if (updDiag_)
            {
                LARGE_INTEGER qf{};
                QueryPerformanceFrequency(&qf);
                qpcFreq_ = qf.QuadPart > 0 ? qf.QuadPart : 0;
            }
            frameTimingOn_ = frameDiag_ || probeTimingOn_;

            tscHz_ = calibrateTscHz();
            // Keep the baseline init line byte-identical when every R8-1
            // switch is unset; append a suffix only when one is enabled.
            std::string r8Suffix;
            if (probeEnvSet_ || frameDiag_ || primDiag_ || coverPx_ || instSlotWanted_ ||
                hwRtWanted_ || hwSurvey_ || updDiag_)
            {
                char buf[320];
                std::snprintf(buf, sizeof(buf),
                              " probe=%u(frameDiag=%d primDiag=%d covPx=%d instSlot=%d hwRt=%d "
                              "hwSurvey=%d surveyEvery=%u updDiag=%d updEvery=%u)",
                              probeMode_, frameDiag_ ? 1 : 0, primDiag_ ? 1 : 0,
                              coverPx_ ? 1 : 0, instSlotWanted_ ? 1 : 0,
                              hwRtWanted_ ? 1 : 0,
                              hwSurvey_ ? 1 : 0, surveyEvery_,
                              updDiag_ ? 1 : 0, updEvery_);
                r8Suffix = buf;
            }
            // R9-2: append the new switches only when at least one is enabled,
            // so the default startup line stays byte-identical.
            if (ringUploadWanted_ || cmpDecouple_ || cmpDetail_)
            {
                char r9buf[256];
                std::snprintf(r9buf, sizeof(r9buf),
                              " ring=%d ringBytes=%llu cmpDecouple=%d cmpDetail=%d",
                              ringActive_ ? 1 : 0,
                              static_cast<unsigned long long>(ringCapacityBytes_),
                              cmpDecouple_ ? 1 : 0, cmpDetail_ ? 1 : 0);
                r8Suffix += r9buf;
            }
            std::printf("[dx11] GS raster backend created (batch=%s max=%u statEvery=%u skipEmptyMask=0x%x dynRing=%d runBatch=%d tscHz=%llu)%s\n",
                        batchEnabled_ ? "on" : "off", maxBatch_, statEvery_, skipEmptyMask_,
                        dynamicRing_ ? 1 : 0, runBatch_ ? 1 : 0,
                        static_cast<unsigned long long>(tscHz_), r8Suffix.c_str());
        }

        ~GSDx11Backend() override
        {
            // Best-effort final stats line (exit-forced). ps2xSafeLog is a
            // process-global logger that re-opens stderr redirection.
            try { diagExitFlush(); } catch (...) {}
            try { dumpStats("exit", lastCallNo_, lastEmpty_); } catch (...) {}
        }

        void Initialize(uint8_t *vram, uint32_t vramSize) override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            host_ = vram;
            hostSize_ = vramSize;
            cpu_->Initialize(vram, vramSize);
            if (ref_)
            {
                refVram_.assign(vramSize, 0);
                ref_->Initialize(refVram_.data(), vramSize);
            }
            if (!dxReady_ && !dxFailed_)
            {
                initFailDetail_.clear();
                bool instSlotSupported = false;
                dxReady_ = initDx11Ctx(initFailDetail_, dynamicRing_, probeMode_,
                                       instSlotWanted_, instSlotSupported,
                                       hwRtWanted_, hwRtReady_,
                                       ringActive_, ringCapacityBytes_, psStats_);
                // R8-3: active only when requested AND the device supports it.
                // Otherwise every draw keeps the legacy slotCb path.
                instSlotActive_ = dxReady_ && instSlotSupported;
                if (dxReady_)
                {
                    // Mirror the init cbuffer payload so the first
                    // updateSlotBase() is a cache hit (zero extra Map).
                    lastSlotBaseWritten_ = 0u;
                    lastProbeWritten_ = probeMode_;
                    lastInstWritten_ = instSlotActive_ ? 1u : 0u;
                    if (instSlotWanted_ && !instSlotActive_)
                        ps2xSafeLog("[dx11] INST_SLOT requested but unavailable; "
                                    "using legacy slotCb per-subbatch upload\n");
                    pushAll();
                }
                else
                {
                    // Permanent init failure: latch CPU fallback and tell the
                    // player (W1 platform implementation). Fires once because
                    // dxFailed_ is set and later Initialize calls skip this block.
                    dxFailed_ = true;
                    if (initFailDetail_.empty())
                        initFailDetail_ = "DX11 initialization failed";
                    ps2xRendererFailureNotice("dx11-gs", initFailDetail_.c_str());
                }
            }
            gpuColor_.clear();
            gpuZ_.clear();
            hostNewer_.clear();
            clutChanged_ = true;
        }

        void Reset() override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            cpu_->Reset();
            if (ref_)
                ref_->Reset();
            hostNewer_.setAll();
            clutChanged_ = true;
        }

        void Submit(const GSPrimitiveBatch &batch) override
        {
            std::lock_guard<std::mutex> lk(m_);
            ++frameSubmitPrims_; // R8-1: per-present frontend prim count
            // R9-1 G1: pure survey pass (default off). Counted once at the
            // Submit entry; replay paths call submitOneLocked directly and
            // therefore never double-count.
            if (hwSurvey_)
            {
                surveyAddSubmit(1);
                surveyRecord(batch.state, batch.vertices.data(),
                             batch.vertexCount, false);
            }
            submitOneLocked(batch);
        }

        // Per-prim body of Submit(), called with m_ held. Extracted so the
        // run-level path can take one lock for the whole run and still reuse
        // the exact fallback / RD / compare logic.
        void submitOneLocked(const GSPrimitiveBatch &batch, bool feedRef = true)
        {
            // R9-2: when the run path pre-feeds ref_ in one ordered pass
            // (CMP_DECOUPLE), its internal replay loops pass feedRef=false to
            // avoid a second ref submission.
            if (ref_ && feedRef)
            {
                ref_->Submit(batch);
                ++cmpRefPrimsFrame_;
            }
            if (ps2xRdTakeoverOn() && g_rdCurDrawIsGeom) // FEAT-RD12/18: RD takeover rasterizes elsewhere
            {
                flushPending();
                if (clutChanged_ || curClutSlot_ < 0)
                {
                    curClutSlot_ = (curClutSlot_ + 1) & 0x7FFFFFFF;
                    clutChanged_ = false;
                }
                noteRdClut(batch.state);
                return;
            }
            if (!dxReady_ || batch.vertexCount == 0u)
            {
                cpuDraw(batch);
                return;
            }
            const int reason = gpuDraw(batch);
            if (reason > 0)
            {
                ++fallback_[std::min(reason, 15)];
                // PS2X_DX11_SKIP_EMPTY: only for the four fillPrimFields
                // zero-pixel branches (reason 9) and only when the matching
                // bit is enabled. Default mask 0 keeps cpuDraw()/pullGpu().
                // R14 Phase 1: FILL_TRI_DEGEN (zero-area triangle -> zero pixels
                // in both rasterizers) is always skipped, independent of
                // skipEmptyMask_, so a missing env flag cannot re-trigger a
                // cpuDraw avalanche. Other fill-fail branches still follow the mask.
                if (reason == 9 &&
                    (lastFillWhy_ == FILL_TRI_DEGEN ||
                     (skipEmptyMask_ != 0u && (skipEmptyMask_ & (1u << (lastFillWhy_ - 1u))))))
                {
                    ++skipEmpty_;
                }
                else
                {
                    cpuDraw(batch);
                }
            }
        }

        // Run-level entry (frontend gs_frontend.cpp calls SubmitRun with the
        // whole same-state run). Default (PS2X_DX11_RUNBATCH unset/0) forwards
        // to the base implementation, which loops Submit() with a lock per
        // primitive: exact legacy semantics. When enabled, one lock, one
        // run-wide slot upload, and per-batch draws addressed through the
        // slot-base cbuffer. This path is experimental and must be validated
        // with PS2X_GS_COMPARE=1 before defaulting on.
        void SubmitRun(const GSDrawState &state, const GSRunPrim *prims, size_t count) override
        {
            if (!runBatch_ || count == 0u || count > kRunMaxPrims || slotCbBroken_)
            {
                // slotCbBroken_: a prior slot-base Map failed (device removal);
                // never use the run-offset fast path again this session.
                GSRasterBackend::SubmitRun(state, prims, count);
                return;
            }
            std::lock_guard<std::mutex> lk(m_);
            // R8-1: this is the runBatch fast path; the base SubmitRun (when
            // runBatch_ is off / slotCb broken) counts via Submit() instead.
            frameSubmitPrims_ += static_cast<uint64_t>(count);
            // R9-1 G1: survey the whole run in true submission order once at
            // entry. Later abort/replay uses submitOneLocked directly and is
            // not counted again. runBoundary=true only for the first prim.
            if (hwSurvey_)
            {
                surveyAddSubmit(static_cast<uint64_t>(count));
                surveyNoteRun(state, prims, count);
            }

            const bool sprite = (state.prim.type == GS_PRIM_SPRITE);
            const uint32_t minVerts = sprite ? 2u : 3u;
            // R9-2 COMPARE decouple: when enabled, ref_ is fed once here in
            // submission order and the GPU keeps the run fast path. Every
            // internal replay loop below passes feedRef=false to avoid a
            // second ref submission. When disabled, decoupleRef is false and
            // the old per-prim ref feed inside submitOneLocked is unchanged.
            const bool decoupleRef = cmpDecouple_ && ref_ != nullptr;
            if (decoupleRef)
            {
                for (size_t i = 0; i < count; ++i)
                {
                    GSPrimitiveBatch rb;
                    rb.state = state;
                    rb.vertices = prims[i].vertices;
                    rb.vertexCount = prims[i].vertexCount;
                    ref_->Submit(rb);
                    ++cmpRefPrimsFrame_;
                }
            }
            bool needPerPrim = (ref_ != nullptr && !cmpDecouple_) || !dxReady_ ||
                               (ps2xRdTakeoverOn() && g_rdCurDrawIsGeom);
            if (!needPerPrim)
            {
                for (size_t i = 0; i < count; ++i)
                {
                    if (prims[i].vertexCount < minVerts)
                    {
                        needPerPrim = true;
                        break;
                    }
                }
            }
            if (needPerPrim)
            {
                for (size_t i = 0; i < count; ++i)
                {
                    GSPrimitiveBatch b;
                    b.state = state;
                    b.vertices = prims[i].vertices;
                    b.vertexCount = prims[i].vertexCount;
                    submitOneLocked(b, !decoupleRef);
                }
                return;
            }

            alignas(64) uint32_t tmpl[kPrimStride];
            const int rb = runBegin(state, tmpl);
            if (rb != 0)
            {
                // runBegin already performed its CLUT upload/flush side
                // effects; the per-prim loop re-enters it (CLUT upload is a
                // no-op after the first prim) and preserves fallback order.
                for (size_t i = 0; i < count; ++i)
                {
                    GSPrimitiveBatch b;
                    b.state = state;
                    b.vertices = prims[i].vertices;
                    b.vertexCount = prims[i].vertexCount;
                    submitOneLocked(b, !decoupleRef);
                }
                return;
            }

            // Phase 1: pure fill into the run staging array. No draws and no
            // VRAM writes happen here; failed slots stay zero and are never
            // drawn.
            uint32_t okCount = 0;
            for (size_t i = 0; i < count; ++i)
            {
                RunSlotInfo &info = runInfo_[i];
                info.fail = FILL_OK;
                int bx0 = 0, bx1 = 0, by0 = 0, by1 = 0;
                if (fillPrimFields(state, prims[i].vertices.data(), prims[i].vertexCount,
                                   sprite, tmpl,
                                   &runSlots_[static_cast<size_t>(i) * kPrimStride],
                                   bx0, bx1, by0, by1, info.fail))
                {
                    info.bx0 = bx0;
                    info.bx1 = bx1;
                    info.by0 = by0;
                    info.by1 = by1;
                    ++okCount;
                }
            }
            if (okCount == 0u)
            {
                // Every prim is a fill failure: keep the exact per-prim CPU
                // path (including pullGpu) instead of bulk-skipping.
                for (size_t i = 0; i < count; ++i)
                {
                    GSPrimitiveBatch b;
                    b.state = state;
                    b.vertices = prims[i].vertices;
                    b.vertexCount = prims[i].vertexCount;
                    submitOneLocked(b, !decoupleRef);
                }
                return;
            }

            // One run-wide upload of all N slots (failed slots are zero).
            const uint32_t uploadBytes = static_cast<uint32_t>(count) * kPrimBytes;
            const uint64_t upT0 = __rdtsc();
            const int32_t runBaseSlot = uploadRunSlots(uploadBytes);
            const uint64_t upT1 = __rdtsc();
            dCycUpd_ += upT1 - upT0;
            if (runBaseSlot < 0)
            {
                // No GPU draw has happened yet; re-submit the whole run with
                // the legacy per-prim path (which uploads each slot itself).
                for (size_t i = 0; i < count; ++i)
                {
                    GSPrimitiveBatch b;
                    b.state = state;
                    b.vertices = prims[i].vertices;
                    b.vertexCount = prims[i].vertexCount;
                    submitOneLocked(b, !decoupleRef);
                }
                return;
            }
            ++dRunCalls_;
            dRunPrims_ += static_cast<uint64_t>(count);

            // Phase 2: program-order accumulation. Overlap/full flushes draw
            // the contiguous batch with a slot-base offset; a fill failure
            // flushes first and then either skips (proven zero-pixel) or
            // cpuDraw()s, exactly like the per-prim path.
            runMode_ = true;
            batchPending_ = 0;
            batchFirst_ = 0;
            runSlotFail_ = false;
            runFailFirst_ = 0;
            uint32_t abortAt = 0xFFFFFFFFu; // first undrawn run index on slot failure
            for (size_t i = 0; i < count; ++i)
            {
                GSPrimitiveBatch b;
                b.state = state;
                b.vertices = prims[i].vertices;
                b.vertexCount = prims[i].vertexCount;

                const RunSlotInfo &info = runInfo_[i];
                if (info.fail != FILL_OK)
                {
                    flushPending(2u);
                    if (runSlotFail_)
                    {
                        // The preceding GPU batch was not drawn; this fill-fail
                        // prim has not been cpuDraw()n yet. Legacy-resubmit from
                        // runFailFirst_ (the first slot of the undrawn batch),
                        // NOT from i: slots [runFailFirst_, i) were accumulated
                        // into the failed batch and would otherwise be skipped.
                        // Critic/R7 fix: abortAt=i was an off-by-batch bug.
                        abortAt = runFailFirst_;
                        break;
                    }
                    ++fallback_[9];
                    noteFillFail(info.fail);
                    if (info.fail == FILL_TRI_DEGEN || (skipEmptyMask_ != 0u &&
                        (skipEmptyMask_ & (1u << (info.fail - 1u)))))
                    {
                        ++skipEmpty_;
                    }
                    else
                    {
                        cpuDraw(b);
                    }
                    continue;
                }
                accumulateRunSlot(static_cast<uint32_t>(i), info, state, sprite);
                if (runSlotFail_)
                {
                    // The flush inside accumulation failed; runFailFirst_ is
                    // the first slot of the undrawn batch. The current prim
                    // may already be parked in a fresh pending batch, which
                    // is discarded below and re-submitted by the legacy loop.
                    abortAt = runFailFirst_;
                    break;
                }
            }
            if (abortAt == 0xFFFFFFFFu)
            {
                flushPending(2u);
                if (runSlotFail_)
                    abortAt = runFailFirst_;
            }
            runMode_ = false;
            if (abortAt != 0xFFFFFFFFu)
            {
                // Discard any half-accumulated GPU batch (its pages were never
                // drawn) and re-submit the undrawn suffix with the exact
                // legacy per-prim path. Earlier batches were already drawn.
                batchPending_ = 0;
                batchColor_.clear();
                batchZ_.clear();
                for (size_t i = abortAt; i < count; ++i)
                {
                    GSPrimitiveBatch b;
                    b.state = state;
                    b.vertices = prims[i].vertices;
                    b.vertexCount = prims[i].vertexCount;
                    submitOneLocked(b, !decoupleRef);
                }
            }
        }

        void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            cpu_->LoadClut(tex0, texclut);
            // R9-2 cmpfix: keep the independent COMPARE reference in sync with
            // CLUT loads so its texture state matches the GPU/CPU feed.
            if (ref_)
                ref_->LoadClut(tex0, texclut);
            clutChanged_ = true;
        }

        void BeginTransfer(const GSTransferCommand &command) override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            // R8-2 barrier③: TRX transfer writes host VRAM; resolve RTV first.
            if (hwRtActive_)
                resolveHwRt();
            // remember the destination rect so UploadImage can dirty just those pages
            const GSBitBltBuf &bb = command.bitbltbuf;
            xferBase_ = bb.dbp;
            xferBw_ = bb.dbw;
            xferPsm_ = bb.dpsm;
            xferX_ = command.trxpos.dsax;
            xferY_ = command.trxpos.dsay;
            xferW_ = command.trxreg.rrw;
            xferH_ = command.trxreg.rrh;
            hasXfer_ = true;
            cpu_->BeginTransfer(command);
            // R9-2 cmpfix: forward the transfer setup to the COMPARE reference
            // so its destination rect / transfer state matches the real feed.
            if (ref_)
                ref_->BeginTransfer(command);
        }

        void UploadImage(const uint8_t *data, uint32_t sizeBytes) override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            // R8-2 barrier③: host image upload; resolve RTV before CPU write.
            if (hwRtActive_)
                resolveHwRt();
            cpu_->UploadImage(data, sizeBytes);
            // R9-2 cmpfix: forward the host image upload to the COMPARE
            // reference before its own VRAM dirty tracking runs.
            if (ref_)
                ref_->UploadImage(data, sizeBytes);
            if (hasXfer_)
            {
                PageSet pg;
                pagesForRect(pg, xferBase_, xferBw_, xferPsm_, xferX_, xferX_ + std::max(xferW_, 1u) - 1u, xferY_, xferY_ + std::max(xferH_, 1u) - 1u);
                hostNewer_.orWith(pg);
            }
            else
                hostNewer_.setAll();
        }

        void Flush() override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            cpu_->Flush();
            // R9-2 cmpfix: forward the explicit flush to the COMPARE reference
            // so queued writes/transfers are committed at the same boundary.
            if (ref_)
                ref_->Flush();
        }

        void TextureFlush() override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            cpu_->TextureFlush();
        }

        void Sync(GSSyncReason reason) override
        {
            std::lock_guard<std::mutex> lk(m_);
            // pulls GPU writes into host memory; D3D11 orders the copy after prior draws
            flushPending();
            if (dxReady_)
                pullGpu();
            cpu_->Sync(reason);
        }

        PresentationFrame Present(const GSPresentationRequest &request) override
        {
            std::lock_guard<std::mutex> lk(m_);
            static uint32_t s_calls = 0;
            static uint32_t s_empty = 0;
            static const LARGE_INTEGER s_qf = [] {
                LARGE_INTEGER f{};
                QueryPerformanceFrequency(&f);
                return f;
            }();
            const uint32_t callNo = ++s_calls;
            // R8-3/Critic fix: the frame-wall interval is stamped AFTER
            // flushPending + pullGpu. The old code stamped qNow before the
            // GPU readback, so pullGpu's blocking wait for frame N was
            // attributed to the interval ending at present N+1 (a one-frame
            // lag that inflated/shifted avgFrameMs and spike timing).
            flushPending();
            // Batch 2 (G2-2 RING): mark the end of this frame's submitted
            // draws with a D3D11_QUERY_EVENT fence. The next frame's first
            // ring upload polls it before the DISCARD rename.
            if (ringActive_ && g_dx.ringFenceQuery && g_dx.ctx)
            {
                g_dx.ctx->End(g_dx.ringFenceQuery);
                ringFenceHasPending_ = true;
                ++ringFenceEnds_;
            }
            double pullMs = 0.0;
            if (dxReady_)
            {
                LARGE_INTEGER qPull0{}, qPull1{};
                QueryPerformanceCounter(&qPull0);
                latchDeviceRemoved();
                pullGpu();
                QueryPerformanceCounter(&qPull1);
                if (s_qf.QuadPart > 0)
                    pullMs = static_cast<double>(qPull1.QuadPart - qPull0.QuadPart) *
                             1000.0 / static_cast<double>(s_qf.QuadPart);
            }
            LARGE_INTEGER qAfterPull{};
            QueryPerformanceCounter(&qAfterPull);
            double frameWallMs = 0.0;
            if (frameTimingOn_ && hasLastPresentQpc_ && s_qf.QuadPart > 0)
                frameWallMs = static_cast<double>(qAfterPull.QuadPart - lastPresentQpc_.QuadPart) *
                              1000.0 / static_cast<double>(s_qf.QuadPart);
            lastPresentQpc_ = qAfterPull;
            hasLastPresentQpc_ = true;
            LARGE_INTEGER qp0{}, qp1{};
            QueryPerformanceCounter(&qp0);
            PresentationFrame frame = cpu_->Present(request);
            QueryPerformanceCounter(&qp1);
            const double presentMs = s_qf.QuadPart > 0
                ? static_cast<double>(qp1.QuadPart - qp0.QuadPart) * 1000.0 /
                      static_cast<double>(s_qf.QuadPart)
                : 0.0;
            // An empty frame means the frontend has nothing to latch; the
            // runtime then fills the host buffer with the magenta fallback
            // (ps2_runtime.cpp copyLatchedHostPresentationFrame failure). Log
            // the display registers so a "display not configured yet" boot
            // stall is distinguishable from a VRAM/PSM conversion failure.
            if (!frame)
            {
                ++s_empty;
                if (s_empty <= 3u || (s_empty % 300u) == 0u)
                {
                    ps2xSafeLog(
                        "[dx11] empty present #%u (total=%u) pmode=0x%llx dispfb1=0x%llx dispfb2=0x%llx "
                        "display1=0x%llx display2=0x%llx gpuPrims=%llu cpuPrims=%llu\n",
                        callNo, s_empty,
                        static_cast<unsigned long long>(request.pmode),
                        static_cast<unsigned long long>(request.dispfb1),
                        static_cast<unsigned long long>(request.dispfb2),
                        static_cast<unsigned long long>(request.display1),
                        static_cast<unsigned long long>(request.display2),
                        static_cast<unsigned long long>(gpuPrims_),
                        static_cast<unsigned long long>(cpuPrims_));
                }
            }
            lastCallNo_ = callNo;
            lastEmpty_ = s_empty;
            // R8-1 per-frame accounting / hash / spike / PRIM_DIAG. No-op
            // unless one of the diagnostic switches is enabled.
            finalizeFrame(callNo, frameWallMs, presentMs, pullMs);
            // R9-1/R9-2: survey window rollover + upd_diag window rollover.
            // Independent of finalizeFrame()'s frameTiming/primDiag early-out.
            diagPresentTick(callNo);
            if ((callNo % statEvery_) == 0u)
            {
                // fallback_[r] counts gpuDraw() returning reason r and falling
                // back to cpuDraw(): 1=non-tri/sprite, 2=frame PSM, 3=Z PSM,
                // 4=texture PSM, 5=indexed-CLUT/tex-size, 6=scissor, 8=DX not
                // ready, 9=bbox/vertex fill failed (7 and 10..15 unused).
                // fb9out/empty/degen/bbox split reason 9 by fillPrimFields site.
                dumpStats("periodic", callNo, s_empty);
            }
            if (ref_)
            {
                PresentationFrame rf = ref_->Present(request);
                if (frame)
                    compareFrames(static_cast<uint64_t>(callNo), request, frame, rf);
            }
            // R9-2: per-frame ref prim count is consumed by compareFrames.
            cmpRefPrimsFrame_ = 0;
            return frame;
        }

        bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            if (dxReady_)
                pullGpu();
            const bool r = cpu_->ClearFramebuffer(context, rgba);
            hostNewer_.setAll();
            return r;
        }

        uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            if (dxReady_)
                pullGpu();
            return cpu_->ConsumeLocalToHostBytes(dst, maxBytes);
        }

        uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            if (dxReady_)
                pullGpu();
            return cpu_->ReadVram(psm, base, bw, x, y);
        }

        void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            if (dxReady_)
                pullGpu();
            cpu_->WriteVram(psm, base, bw, x, y, value);
            PageSet pg;
            pagesForRect(pg, base, bw, psm, x, x, y, y);
            hostNewer_.orWith(pg);
        }

        void SnapshotVram(std::vector<uint8_t> &out) const override
        {
            std::lock_guard<std::mutex> lk(m_);
            flushPending();
            if (dxReady_)
                pullGpu();
            cpu_->SnapshotVram(out);
        }

        GSTransferSnapshot GetTransferSnapshot() const override
        {
            std::lock_guard<std::mutex> lk(m_);
            return cpu_->GetTransferSnapshot();
        }

    private:
        void noteRdClut(const GSDrawState &st) // FEAT-RD3c
        {
            static const bool s_on = []() { const char *e = std::getenv("PS2X_RD_VIEW"); return e && e[0] == '1'; }();
            if (!s_on || !st.prim.tme || !isIndexedPsm(st.context.tex0.psm))
                return;
            const GSTex0Reg &t = st.context.tex0;
            ps2xRdNoteClut(t.tbp0, t.tbw, t.psm, t.tw, t.th, t.cpsm, t.csa, cpu_->m_clut.data());
        }

        // ------------------------------------------------------ VRAM sync
        void pushAll()
        {
            if (!dxReady_)
                return;
            hostNewer_.setAll();
            pushGpu();
        }

        void pushGpu() const // upload host-written pages to the GPU buffer
        {
            if (!hostNewer_.any())
            {
                ++dPushSkip_; // flush with no host writes: no unbind/upload
                return;
            }
            // R8-2 barrier①: a host upload touching VRAM must first resolve
            // any RTV-owned color pages so the stale host copy cannot be
            // pushed over the GPU result (and host_ stays authoritative).
            if (hwRtActive_)
                resolveHwRt();
            ++dPushCalls_;
            // vramBuf must not be bound as a UAV while UpdateSubresource touches
            // it; drop the persistent draw bindings once and re-bind lazily.
            unbindGpuState();
            ID3D11DeviceContext *c = g_dx.ctx;
            for (uint32_t pg = 0; pg < 512u; ++pg)
            {
                if (!hostNewer_.test(pg))
                    continue;
                ++dPushPages_;
                D3D11_BOX box{pg * 8192u, 0, 0, pg * 8192u + 8192u, 1, 1};
                c->UpdateSubresource(g_dx.vramBuf, 0, &box, host_ + pg * 8192u, 0, 0);
            }
            hostNewer_.clear();
        }

        // D3D11 device removal/reset is sticky: after it, Draw/UpdateSubresource
        // are no-ops and the staging Map fails. The VK backend latches the same
        // condition on fence/submit failure (ps2_vk_gs_backend.cpp:1221-1226 and
        // 1319-1320). Latch dxReady_ off so the next Submit() takes the CPU path
        // (Submit:1115-1125) instead of silently dropping every primitive.
        bool latchDeviceRemoved() const
        {
            if (!dxReady_ || !g_dx.dev)
                return false;
            const HRESULT removed = g_dx.dev->GetDeviceRemovedReason();
            if (SUCCEEDED(removed))
                return false;
            if (!deviceLostLogged_)
            {
                deviceLostLogged_ = true;
                ps2xSafeLog(
                    "[dx11] D3D11 device removed/reset (hr=0x%08lx); GPU path disabled, "
                    "falling back to CPU rasterizer for the rest of this session\n",
                    static_cast<unsigned long>(removed));
                ps2xRendererFailureNotice("dx11-gs-device", "device removed");
            }
            dxReady_ = false;
            dxFailed_ = true;
            return true;
        }

        void pullGpu() const // download GPU-written pages into host memory
        {
            if (!dxReady_)
                return;
            // R8-2 barrier③: host readback / Present / Sync must see RTV
            // pixels. Resolve before the UAV CopyResource early-out.
            if (hwRtActive_)
                resolveHwRt();
            if (!gpuColor_.any() && !gpuZ_.any())
                return;
            // CopyResource reads the UAV-bound VRAM buffer: drop the draw bindings.
            unbindGpuState();
            ID3D11DeviceContext *c = g_dx.ctx;
            c->CopyResource(g_dx.vramStaging, g_dx.vramBuf);
            D3D11_MAPPED_SUBRESOURCE mp{};
            const HRESULT mapHr = c->Map(g_dx.vramStaging, 0, D3D11_MAP_READ, 0, &mp);
            if (FAILED(mapHr))
            {
                // A failed readback is the first observable sign of a removed
                // device; latch it so later batches route to the CPU backend.
                if (!latchDeviceRemoved() && !readbackFailLogged_)
                {
                    readbackFailLogged_ = true;
                    ps2xSafeLog(
                        "[dx11] VRAM readback Map failed hr=0x%08lx; GPU-written pages "
                        "were not copied to host VRAM this frame\n",
                        static_cast<unsigned long>(mapHr));
                }
                return;
            }
            for (uint32_t pg = 0; pg < 512u; ++pg)
            {
                if (!gpuColor_.test(pg) && !gpuZ_.test(pg))
                    continue;
                std::memcpy(host_ + pg * 8192u, static_cast<const uint8_t *>(mp.pData) + pg * 8192u, 8192u);
            }
            c->Unmap(g_dx.vramStaging, 0);
            gpuColor_.clear();
            gpuZ_.clear();
        }

        void cpuDraw(const GSPrimitiveBatch &batch)
        {
            if (dxReady_)
            {
                // earlier GPU primitives must land before the CPU draw reads VRAM
                flushPending();
                // the CPU draw reads/writes frame, Z and textures: full sync (same rule as VK)
                pullGpu();
                const GSContext &ctx = batch.state.context;
                const uint32_t sy1 = std::min<uint32_t>(ctx.scissor.y1, 2047u);
                const uint32_t sx1 = std::min<uint32_t>(ctx.scissor.x1, 2047u);
                pagesForRect(hostNewer_, ctx.frame.fbp << 5u, ctx.frame.fbw, ctx.frame.psm, ctx.scissor.x0, sx1, ctx.scissor.y0, sy1);
                pagesForRect(hostNewer_, ctx.zbuf.zbp << 5u, ctx.frame.fbw, ctx.zbuf.psm, ctx.scissor.x0, sx1, ctx.scissor.y0, sy1);
            }
            ++cpuPrims_;
            cpu_->Submit(batch);
        }

        // R9-2: dump one GPU/CPU frame pair for r9_pixdiff.py. Writes raw RGBA
        // plus a small .meta; best-effort (a failed open is logged once).
        void cmpDumpFrame(uint64_t frameNo, const char *tag,
                          const PresentationFrame &gpu, const PresentationFrame &cpu,
                          uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh,
                          size_t dispBad, size_t dispBytes, uint32_t stridePx) const
        {
            const char *dirEnv = std::getenv("PS2X_DX11_CMP_DUMP_DIR");
            std::string dir = (dirEnv && *dirEnv) ? dirEnv : "_diag";
            CreateDirectoryA(dir.c_str(), nullptr); // already exists is fine
            char base[640];
            std::snprintf(base, sizeof(base), "%s/cmp_f%llu_%s",
                          dir.c_str(), static_cast<unsigned long long>(frameNo), tag);
            char path[700];
            auto writeRaw = [&](const char *suffix, const PresentationFrame &f) {
                std::snprintf(path, sizeof(path), "%s%s.rgba", base, suffix);
                FILE *fp = nullptr;
                if (fopen_s(&fp, path, "wb") != 0 || !fp)
                    return;
                if (!f.pixels.empty())
                    std::fwrite(f.pixels.data(), 1, f.pixels.size(), fp);
                std::fclose(fp);
            };
            writeRaw("_gpu", gpu);
            writeRaw("_cpu", cpu);
            std::snprintf(path, sizeof(path), "%s.meta", base);
            FILE *mf = nullptr;
            if (fopen_s(&mf, path, "wb") == 0 && mf)
            {
                std::fprintf(mf,
                    "frame=%llu tag=%s width=%u height=%u pixels=%zu "
                    "rect=%u,%u,%u,%u dispBad=%zu dispBytes=%zu refPrims=%llu stride=%u\n",
                    static_cast<unsigned long long>(frameNo), tag,
                    gpu.width, gpu.height, gpu.pixels.size(),
                    rx, ry, rw, rh, dispBad, dispBytes,
                    static_cast<unsigned long long>(cmpRefPrimsFrame_),
                    stridePx);
                std::fclose(mf);
            }
        }

        void compareFrames(uint64_t frameNo, const GSPresentationRequest &req,
                           const PresentationFrame &a, const PresentationFrame &b) // PS2X_GS_COMPARE
        {
            // R9-2 cmpfix: per-compared-frame GPU primitive / skipped-empty
            // increments. The baseline advances on every compared Present
            // (including size mismatches) so a skipped frame cannot inflate
            // the next delta. No log is emitted here; CMP_DETAIL gates output.
            const uint64_t gpuPrimsDelta = gpuPrims_ - cmpLastGpuPrims_;
            const uint64_t skipEmptyDelta = skipEmpty_ - cmpLastSkipEmpty_;
            cmpLastGpuPrims_ = gpuPrims_;
            cmpLastSkipEmpty_ = skipEmpty_;

            if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size())
            {
                // R9-2 P2: the frame prefix is only emitted in detailed mode so
                // the default CMP_DETAIL=0 log keeps its original format.
                if (cmpDetail_)
                    ps2xSafeLog("[dx11cmp] frame=%llu size mismatch %ux%u vs %ux%u "
                                "gpuPrimsD=%llu skipEmptyD=%llu\n",
                                static_cast<unsigned long long>(frameNo),
                                a.width, a.height, b.width, b.height,
                                static_cast<unsigned long long>(gpuPrimsDelta),
                                static_cast<unsigned long long>(skipEmptyDelta));
                else
                    ps2xSafeLog("[dx11cmp] size mismatch %ux%u vs %ux%u\n",
                                a.width, a.height, b.width, b.height);
                return;
            }

            // Default (CMP_DETAIL=0): exact legacy byte comparison and log
            // format. No frame/refPrims/rect/dump behaviour is added.
            if (!cmpDetail_)
            {
                static bool s_first = true;
                if (s_first)
                {
                    s_first = false;
                    ps2xSafeLog( "[dx11cmp] comparing %ux%u frames (gpuPrims=%llu cpuPrims=%llu)\n", a.width, a.height,
                                static_cast<unsigned long long>(gpuPrims_), static_cast<unsigned long long>(cpuPrims_));
                }
                size_t bad = 0;
                for (size_t i = 0; i < a.pixels.size(); ++i)
                    if (a.pixels[i] != b.pixels[i])
                        ++bad;
                if (bad)
                    ps2xSafeLog( "[dx11cmp] %zu differing bytes of %zu\n", bad, a.pixels.size());
                if (++cmpFrames_ % 300u == 0u)
                    ps2xSafeLog( "[dx11cmp] %u frames compared (gpuPrims=%llu cpuPrims=%llu)\n", cmpFrames_,
                                static_cast<unsigned long long>(gpuPrims_), static_cast<unsigned long long>(cpuPrims_));
                (void)req;
                return;
            }

            // Detailed mode: compare only the active display rectangle. The
            // presented frame is already the converted display output, so the
            // default rect is the whole tight frame; PS2X_DX11_CMP_RECT lets a
            // caller focus on a sub-rectangle (x,y,w,h in output pixels).
            const uint32_t W = a.width, H = a.height;
            uint32_t rx = 0, ry = 0, rw = W, rh = H;
            if (const char *rectEnv = std::getenv("PS2X_DX11_CMP_RECT"); rectEnv && *rectEnv)
            {
                unsigned x = 0, y = 0, w = 0, h = 0;
                if (std::sscanf(rectEnv, "%u,%u,%u,%u", &x, &y, &w, &h) == 4 &&
                    w > 0u && h > 0u &&
                    static_cast<uint64_t>(x) + w <= W &&
                    static_cast<uint64_t>(y) + h <= H)
                {
                    rx = x; ry = y; rw = w; rh = h;
                }
            }

            // R9-2 cmpfix: the CPU presenter always allocates a fixed
            // 640x512x4 host buffer (kHostFrameWidth x kHostFrameHeight) while
            // width/height are the visible rect (e.g. 512x448). The byte pitch
            // is therefore 640*4 even when H=448, so a size/H divisibility test
            // would fail and wrongly fall back to W. Special-case the fixed
            // buffer, then derive the pitch for any other tightly packed size.
            // The same pitch is recorded in the dumped .meta.
            uint32_t stridePx = W;
            if (a.pixels.size() == 640u * 512u * 4u && W <= 640u && H <= 512u)
            {
                stridePx = 640u;
            }
            else if (H > 0u && a.pixels.size() % (static_cast<size_t>(H) * 4u) == 0u)
            {
                const uint32_t derived = static_cast<uint32_t>(
                    a.pixels.size() / (static_cast<size_t>(H) * 4u));
                if (derived >= W)
                    stridePx = derived;
            }

            size_t dispBad = 0, dispBytes = 0;
            for (uint32_t y = ry; y < ry + rh; ++y)
            {
                const size_t rowOff = static_cast<size_t>(y) * stridePx * 4u +
                                      static_cast<size_t>(rx) * 4u;
                const uint8_t *pa = a.pixels.data() + rowOff;
                const uint8_t *pb = b.pixels.data() + rowOff;
                for (uint32_t x = 0; x < rw * 4u; ++x)
                    if (pa[x] != pb[x])
                        ++dispBad;
                dispBytes += static_cast<size_t>(rw) * 4u;
            }
            size_t fullBad = 0;
            for (size_t i = 0; i < a.pixels.size(); ++i)
                if (a.pixels[i] != b.pixels[i])
                    ++fullBad;

            static bool s_firstDetail = true;
            if (s_firstDetail)
            {
                s_firstDetail = false;
                ps2xSafeLog(
                    "[dx11cmp] frame=%llu first compare %ux%u displayRect=%u,%u,%u,%u "
                    "refPrims=%llu gpuPrims=%llu cpuPrims=%llu\n",
                    static_cast<unsigned long long>(frameNo), W, H,
                    rx, ry, rw, rh,
                    static_cast<unsigned long long>(cmpRefPrimsFrame_),
                    static_cast<unsigned long long>(gpuPrims_),
                    static_cast<unsigned long long>(cpuPrims_));
            }

            const double dispPct = dispBytes
                ? 100.0 * static_cast<double>(dispBad) / static_cast<double>(dispBytes)
                : 0.0;
            // R9-2 cmpfix: one compact per-frame record in detailed mode so
            // GPU primitive / skipped-empty increments can be correlated with
            // each compared frame. CMP_DETAIL=0 never reaches this path.
            ps2xSafeLog(
                "[dx11cmp] frame=%llu primsD=%llu skipEmptyD=%llu "
                "dispBad=%zu/%zu (%.2f%%) refPrims=%llu\n",
                static_cast<unsigned long long>(frameNo),
                static_cast<unsigned long long>(gpuPrimsDelta),
                static_cast<unsigned long long>(skipEmptyDelta),
                dispBad, dispBytes, dispPct,
                static_cast<unsigned long long>(cmpRefPrimsFrame_));
            if (dispBad)
            {
                ps2xSafeLog(
                    "[dx11cmp] frame=%llu displayDiff=%zu/%zu (%.2f%%) "
                    "fullDiff=%zu/%zu refPrims=%llu\n",
                    static_cast<unsigned long long>(frameNo),
                    dispBad, dispBytes, dispPct,
                    fullBad, a.pixels.size(),
                    static_cast<unsigned long long>(cmpRefPrimsFrame_));
                if (!cmpDumpedFirst_)
                {
                    cmpDumpedFirst_ = true;
                    cmpDumpFrame(frameNo, "firstdiff", a, b, rx, ry, rw, rh,
                                 dispBad, dispBytes, stridePx);
                }
                if (!cmpDumpedBig_ && dispPct > 10.0)
                {
                    cmpDumpedBig_ = true;
                    cmpDumpFrame(frameNo, "big10", a, b, rx, ry, rw, rh,
                                  dispBad, dispBytes, stridePx);
                }
                // R9-2 cmpfix: first >40% frame is dumped independently. Each
                // threshold is one-shot, so the dump set is capped at three
                // frame pairs (firstdiff/big10/big40) per process run.
                if (!cmpDumpedBig40_ && dispPct > 40.0)
                {
                    cmpDumpedBig40_ = true;
                    cmpDumpFrame(frameNo, "big40", a, b, rx, ry, rw, rh,
                                  dispBad, dispBytes, stridePx);
                }
            }
            if (++cmpFrames_ % 300u == 0u)
                ps2xSafeLog( "[dx11cmp] %u frames compared (gpuPrims=%llu cpuPrims=%llu)\n", cmpFrames_,
                            static_cast<unsigned long long>(gpuPrims_), static_cast<unsigned long long>(cpuPrims_));
            (void)req;
        }

        // ------------------------------------------------------ prim build (port of VK fillStateTemplate/fillPrimFields)
        void fillStateTemplate(const GSDrawState &st, int32_t clutSlot, uint32_t *tmpl)
        {
            const GSContext &ctx = st.context;
            const bool sprite = (st.prim.type == GS_PRIM_SPRITE);
            std::memset(tmpl, 0, kPrimStride * 4u);
            uint32_t flags = 0;
            if (sprite) flags |= F_SPRITE;
            if (st.prim.iip) flags |= F_IIP;
            if (st.prim.tme) flags |= F_TME;
            if (st.prim.fst) flags |= F_FST;
            if (st.prim.fge) flags |= F_FGE;
            if (st.prim.abe) flags |= F_ABE;
            if (st.pabe) flags |= F_PABE;
            if (st.linearFilter) flags |= F_LINEAR;
            if (ctx.zbuf.zmask) flags |= F_ZMASK;
            tmpl[FLAGS] = flags;
            tmpl[OFX] = static_cast<uint32_t>(ctx.xyoffset.ofx >> 4);
            tmpl[OFY] = static_cast<uint32_t>(ctx.xyoffset.ofy >> 4);
            tmpl[SCX0] = ctx.scissor.x0;
            tmpl[SCX1] = ctx.scissor.x1;
            tmpl[SCY0] = ctx.scissor.y0;
            tmpl[SCY1] = ctx.scissor.y1;
            tmpl[FBP] = ctx.frame.fbp << 5u;
            tmpl[FBW] = ctx.frame.fbw;
            tmpl[FPSM] = ctx.frame.psm;
            tmpl[FBMSK] = ctx.frame.fbmsk;
            tmpl[ZBP] = ctx.zbuf.zbp << 5u;
            tmpl[ZPSM] = ctx.zbuf.psm;
            tmpl[TEST] = static_cast<uint32_t>(ctx.test);
            tmpl[ALPHA] = static_cast<uint32_t>(ctx.alpha);
            tmpl[ALPHAFIX] = static_cast<uint32_t>((ctx.alpha >> 32) & 0xFFu);
            tmpl[FBA] = static_cast<uint32_t>(ctx.fba & 1u);
            tmpl[TBP0] = ctx.tex0.tbp0;
            tmpl[TBW] = ctx.tex0.tbw;
            tmpl[TPSM] = ctx.tex0.psm;
            tmpl[TCC] = ctx.tex0.tcc;
            tmpl[TFX] = ctx.tex0.tfx;
            tmpl[CPSM] = ctx.tex0.cpsm;
            tmpl[CSM] = ctx.tex0.csm;
            tmpl[CSA] = ctx.tex0.csa;
            tmpl[TEXW] = st.textureWidth;
            tmpl[TEXH] = st.textureHeight;
            tmpl[CLAMP_LO] = static_cast<uint32_t>(ctx.clamp);
            tmpl[CLAMP_HI] = static_cast<uint32_t>(ctx.clamp >> 32);
            tmpl[TA0] = st.texa.ta0;
            tmpl[AEM] = st.texa.aem ? 1u : 0u;
            tmpl[TA1] = st.texa.ta1;
            tmpl[FOGRGB] = static_cast<uint32_t>(st.fogR) | (static_cast<uint32_t>(st.fogG) << 8) | (static_cast<uint32_t>(st.fogB) << 16);
            tmpl[CLUTSLOT] = static_cast<uint32_t>(clutSlot);
        }

        bool fillPrimFields(const GSDrawState &st, const GSVertex *verts, uint32_t vertexCount, bool sprite,
                            const uint32_t *tmpl, uint32_t *dst, int &bminX, int &bmaxX, int &bminY, int &bmaxY,
                            uint32_t &failWhy)
        {
            failWhy = FILL_OK;
            // R8-1: per-frame prim hash / Top-3 aggregation (no-op unless a
            // frame/prim diagnostic switch is enabled). Called before any
            // early return so failed fills are counted too.
            notePrimFrame(st, verts, vertexCount, sprite);
            const GSContext &ctx = st.context;
            const int ofx = ctx.xyoffset.ofx >> 4;
            const int ofy = ctx.xyoffset.ofy >> 4;
            uint32_t *p = dst;

            if (sprite)
            {
                const GSVertex &v0 = verts[0];
                const GSVertex &v1 = verts[1];
                int x0 = static_cast<int>(v0.x) - ofx, y0 = static_cast<int>(v0.y) - ofy;
                int x1 = static_cast<int>(v1.x) - ofx, y1 = static_cast<int>(v1.y) - ofy;
                const uint32_t z1 = static_cast<uint32_t>(v1.z);
                if (x0 > x1)
                    std::swap(x0, x1);
                if (y0 > y1)
                    std::swap(y0, y1);
                const int spanX = std::max(1, x1 - x0);
                const int spanY = std::max(1, y1 - y0);
                const int ux1 = x0 + spanX - 1, uy1 = y0 + spanY - 1;
                if (ux1 < ctx.scissor.x0 || x0 > ctx.scissor.x1 || uy1 < ctx.scissor.y0 || y0 > ctx.scissor.y1)
                {
                    failWhy = FILL_SPRITE_OUTSIDE;
                    return false;
                }
                bminX = clampInt(x0, ctx.scissor.x0, ctx.scissor.x1);
                bminY = clampInt(y0, ctx.scissor.y0, ctx.scissor.y1);
                bmaxX = clampInt(ux1, ctx.scissor.x0, ctx.scissor.x1);
                bmaxY = clampInt(uy1, ctx.scissor.y0, ctx.scissor.y1);
                if (bminX > bmaxX || bminY > bmaxY)
                {
                    failWhy = FILL_SPRITE_EMPTY;
                    return false;
                }
                // R8-1 coveredPx: sprite is a clamped axis-aligned rect, so
                // its geometric coverage equals the clamped bbox area.
                if (coverPx_)
                {
                    coveredPx_ += static_cast<uint64_t>(bmaxX - bminX + 1) *
                                  static_cast<uint64_t>(bmaxY - bminY + 1);
                }

                std::memcpy(p, tmpl, kPrimStride * 4u);
                p[SPR_UX0] = static_cast<uint32_t>(x0);
                p[SPR_UY0] = static_cast<uint32_t>(y0);
                p[SPR_W] = fbits(static_cast<float>(spanX));
                p[SPR_H] = fbits(static_cast<float>(spanY));
                p[SPR_Z] = z1;
                float u0f, v0f, u1f, v1f;
                if (st.prim.fst)
                {
                    u0f = static_cast<float>(v0.u >> 4);
                    v0f = static_cast<float>(v0.v >> 4);
                    u1f = static_cast<float>(v1.u >> 4);
                    v1f = static_cast<float>(v1.v >> 4);
                }
                else
                {
                    const float q0 = fabsQ(v0.q), q1 = fabsQ(v1.q);
                    u0f = (v0.s / q0) * static_cast<float>(st.textureWidth);
                    v0f = (v0.t / q0) * static_cast<float>(st.textureHeight);
                    u1f = (v1.s / q1) * static_cast<float>(st.textureWidth);
                    v1f = (v1.t / q1) * static_cast<float>(st.textureHeight);
                }
                p[SPR_U0F] = fbits(u0f);
                p[SPR_V0F] = fbits(v0f);
                p[SPR_U1F] = fbits(u1f);
                p[SPR_V1F] = fbits(v1f);
            }
            else
            {
                const GSVertex &v0 = verts[0];
                const GSVertex &v1 = verts[1];
                const GSVertex &v2 = verts[2];
                const float fx0 = v0.x - static_cast<float>(ofx), fy0 = v0.y - static_cast<float>(ofy);
                const float fx1 = v1.x - static_cast<float>(ofx), fy1 = v1.y - static_cast<float>(ofy);
                const float fx2 = v2.x - static_cast<float>(ofx), fy2 = v2.y - static_cast<float>(ofy);
                float mnX = fx0, mxX = fx0, mnY = fy0, mxY = fy0;
                if (fx1 < mnX) mnX = fx1;
                if (fx2 < mnX) mnX = fx2;
                if (mxX < fx1) mxX = fx1;
                if (mxX < fx2) mxX = fx2;
                if (fy1 < mnY) mnY = fy1;
                if (fy2 < mnY) mnY = fy2;
                if (mxY < fy1) mxY = fy1;
                if (mxY < fy2) mxY = fy2;
                int minX = static_cast<int>(std::floor(mnX));
                int maxX = static_cast<int>(std::ceil(mxX));
                int minY = static_cast<int>(std::floor(mnY));
                int maxY = static_cast<int>(std::ceil(mxY));
                minX = clampInt(minX, ctx.scissor.x0, ctx.scissor.x1);
                maxX = clampInt(maxX, ctx.scissor.x0, ctx.scissor.x1);
                minY = clampInt(minY, ctx.scissor.y0, ctx.scissor.y1);
                maxY = clampInt(maxY, ctx.scissor.y0, ctx.scissor.y1);
                const float denom = (fy1 - fy2) * (fx0 - fx2) + (fx2 - fx1) * (fy0 - fy2);
                if (std::fabs(denom) < 0.001f)
                {
                    failWhy = FILL_TRI_DEGEN;
                    return false;
                }
                bminX = minX;
                bmaxX = maxX;
                bminY = minY;
                bmaxY = maxY;
                if (bminX > bmaxX || bminY > bmaxY)
                {
                    failWhy = FILL_TRI_BBOX_EMPTY;
                    return false;
                }
                // R8-1 coveredPx: CPU top-left pixel-center rasterization of
                // the triangle, scissor-clamped via bmin/bmax. Pre-test
                // geometric coverage only (no Z/alpha/ATST/FBMSK).
                if (coverPx_)
                {
                    coveredPx_ += estimateTriCoveredPx(
                        fx0, fy0, fx1, fy1, fx2, fy2, bminX, bmaxX, bminY, bmaxY);
                }

                std::memcpy(p, tmpl, kPrimStride * 4u);
                for (int i = 0; i < 3; ++i)
                {
                    const GSVertex &v = verts[i];
                    uint64_t zb;
                    std::memcpy(&zb, &v.z, 8);
                    p[Z0 + i * 2] = static_cast<uint32_t>(zb);
                    p[Z0 + i * 2 + 1] = static_cast<uint32_t>(zb >> 32);
                }
            }

            for (int i = 0; i < 3; ++i)
            {
                const GSVertex &v = verts[std::min<int>(i, std::max(0, static_cast<int>(vertexCount) - 1))];
                p[X0 + i] = fbits(v.x);
                p[Y0 + i] = fbits(v.y);
                p[Q0 + i] = fbits(v.q);
                p[S0 + i] = fbits(v.s);
                p[T0 + i] = fbits(v.t);
                p[RGBA0 + i] = static_cast<uint32_t>(v.r) | (static_cast<uint32_t>(v.g) << 8) | (static_cast<uint32_t>(v.b) << 16) | (static_cast<uint32_t>(v.a) << 24);
                p[UV0 + i] = static_cast<uint32_t>(v.u) | (static_cast<uint32_t>(v.v) << 16);
                p[FOG0 + i] = v.fog;
            }
            if (sprite)
            {
                const GSVertex &v1 = verts[1];
                p[RGBA0 + 1] = static_cast<uint32_t>(v1.r) | (static_cast<uint32_t>(v1.g) << 8) | (static_cast<uint32_t>(v1.b) << 16) | (static_cast<uint32_t>(v1.a) << 24);
                p[FOG0 + 1] = v1.fog;
            }
            p[BBOX + 0] = static_cast<uint32_t>(bminX);
            p[BBOX + 1] = static_cast<uint32_t>(bmaxX);
            p[BBOX + 2] = static_cast<uint32_t>(bminY);
            p[BBOX + 3] = static_cast<uint32_t>(bmaxY);
            return true;
        }

        int runBegin(const GSDrawState &st, uint32_t *tmpl)
        {
            const GSContext &ctx = st.context;
            const GSPrimType type = st.prim.type;
            const bool sprite = (type == GS_PRIM_SPRITE);
            const bool tri = (type == GS_PRIM_TRIANGLE || type == GS_PRIM_TRISTRIP || type == GS_PRIM_TRIFAN);
            if (!sprite && !tri)
                return 1;
            if (!isFramePsm(ctx.frame.psm))
                return 2;
            if (!isZPsm(ctx.zbuf.psm))
                return 3;
            if (st.prim.tme)
            {
                if (!isTexPsm(ctx.tex0.psm))
                    return 4;
                if (isIndexedPsm(ctx.tex0.psm) && !(ctx.tex0.cpsm == 0 || ctx.tex0.cpsm == 1 || ctx.tex0.cpsm == 2 || ctx.tex0.cpsm == 10))
                    return 5;
                if (st.textureWidth == 0 || st.textureHeight == 0)
                    return 5;
            }
            if (ctx.scissor.x1 > 2047 || ctx.scissor.y1 > 2047 || ctx.scissor.x0 > ctx.scissor.x1 || ctx.scissor.y0 > ctx.scissor.y1)
                return 6;

            if (clutChanged_ || curClutSlot_ < 0)
            {
                // A queued batch may still reference a CLUT slot in the ring;
                // draw it before a wrap could overwrite that slot's contents.
                flushPending();
                if (static_cast<uint32_t>(clutSlots_) >= maxClutSlots_)
                    clutSlots_ = 0;
                D3D11_BOX box{static_cast<uint32_t>(clutSlots_) * 1024u, 0, 0, static_cast<uint32_t>(clutSlots_) * 1024u + 1024u, 1, 1};
                g_dx.ctx->UpdateSubresource(g_dx.clutBuf, 0, &box, cpu_->m_clut.data(), 0, 0);
                curClutSlot_ = clutSlots_++;
                clutChanged_ = false;
            }
            noteRdClut(st); // FEAT-RD3c
            if (ps2xRdTakeoverOn() && g_rdCurDrawIsGeom) // FEAT-RD12/18
                return -1; // skip GPU raster (mirrors VK runBegin 0)
            if (!dxReady_)
                return 8;

            fillStateTemplate(st, curClutSlot_, tmpl);
            return 0;
        }

        // Pipeline state is set once and kept bound across batched draws. It is only
// dropped before an operation that touches the UAV-bound VRAM resource
// (pushGpu UpdateSubresource / pullGpu CopyResource) and re-bound lazily.
        void bindGpuState() const
        {
            if (hwBound_.valid)
                unbindGpuState(); // R15 ARCH-FIX: clear HW_RT SRV/RTV before legacy UAV bind
            if (gpuStateBound_ || !dxReady_)
            {
                ++dBindSkip_; // state already bound: no shader/SRV/UAV re-issue
                return;
            }
            ++dBinds_;
            ID3D11DeviceContext *c = g_dx.ctx;
            ID3D11ShaderResourceView *vsSrv[1] = {g_dx.primsSrv};
            c->VSSetShader(g_dx.vs, nullptr, 0);
            c->VSSetShaderResources(2, 1, vsSrv);
            if (g_dx.slotCb)
            {
                ID3D11Buffer *cbs[1] = {g_dx.slotCb};
                c->VSSetConstantBuffers(0, 1, cbs);
            }
            c->PSSetShader(g_dx.ps, nullptr, 0);
            ID3D11ShaderResourceView *srvs[3] = {g_dx.tablesSrv, g_dx.clutSrv, g_dx.primsSrv};
            c->PSSetShaderResources(0, 3, srvs);
            if (g_dx.slotCb)
            {
                ID3D11Buffer *cbs[1] = {g_dx.slotCb};
                c->PSSetConstantBuffers(0, 1, cbs);
            }
            ID3D11UnorderedAccessView *uavs[3] = {g_dx.vramUav, nullptr,
                                                  g_dx.probePixOn ? g_dx.probePixUav : nullptr};
            c->OMSetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 0, 3, uavs, nullptr);
            // R8-3: bind the per-instance SLOTID identity VB + input layout
            // only in INST_SLOT mode; otherwise keep the original null layout.
            if (instSlotActive_ && g_dx.slotInputLayout && g_dx.slotInstBuf)
            {
                c->IASetInputLayout(g_dx.slotInputLayout);
                const UINT vbStride = sizeof(uint32_t);
                const UINT vbOffset = 0;
                ID3D11Buffer *vbs[1] = {g_dx.slotInstBuf};
                c->IASetVertexBuffers(0, 1, vbs, &vbStride, &vbOffset);
            }
            else
            {
                c->IASetInputLayout(nullptr);
            }
            c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            c->RSSetViewports(1, &g_dx.vp);
            gpuStateBound_ = true;
        }

        // Update the run-batch slot-base cbuffer (b0). WRITE_DISCARD rename is
        // safe while the cbuffer is bound; the next Draw picks up the new data.
        // Returns false if the Map failed. On failure the caller MUST NOT draw
        // with the stale base; we count it, log the first occurrence, and set a
        // sticky flag that disables the run-offset fast path for later runs.
        bool updateSlotBase(uint32_t first, bool forceLegacyInst = false) const
        {
            if (!g_dx.ctx || !g_dx.slotCb)
                return false;
            // R9-2: a ring run forces the legacy slotCb path (the identity VB
            // only holds kRunMaxPrims entries and cannot address ring offsets).
            const uint32_t instWord =
                (forceLegacyInst || !instSlotActive_) ? 0u : 1u;
            // R8-3: skip the Map/Unmap when first/probe/inst are unchanged.
            // The init payload is {0, probeMode, instWord, 0} and the cache
            // starts at {0,0,0}; the default (probe=0, inst=0, base=0) path
            // therefore performs zero Maps. On Map failure the cache is not
            // advanced, so the next flush retries.
            if (first == lastSlotBaseWritten_ &&
                probeMode_ == lastProbeWritten_ &&
                instWord == lastInstWritten_)
            {
                if (updDiag_)
                    ++updWinSlotHits_;
                return true;
            }
            const uint64_t qSlot0 = updDiag_ ? updQpcUs() : 0;
            D3D11_MAPPED_SUBRESOURCE mp{};
            const HRESULT hr = g_dx.ctx->Map(g_dx.slotCb, 0, D3D11_MAP_WRITE_DISCARD, 0u, &mp);
            if (FAILED(hr))
            {
                ++slotFail_;
                slotCbBroken_ = true;
                if (!slotFailLogged_)
                {
                    slotFailLogged_ = true;
                    ps2xSafeLog(
                        "[dx11] slotCb Map(WRITE_DISCARD) failed hr=0x%08lX; "
                        "run slot offset disabled, falling back to per-prim upload\n",
                        static_cast<unsigned long>(hr));
                }
                return false;
            }
            // b0 = { g_slotBase, g_probeMode, g_instMode, pad }. The probe
            // and inst words are rewritten on every actual Map so the
            // legacy (non-run) path keeps the init value and the run path
            // stays in sync.
            const uint32_t slotData[4] = {first, probeMode_, instWord, 0u};
            std::memcpy(mp.pData, slotData, sizeof(slotData));
            g_dx.ctx->Unmap(g_dx.slotCb, 0);
            if (updDiag_)
            {
                updWinSlotUs_ += updQpcUs() - qSlot0;
                ++updWinSlotMaps_;
            }
            lastSlotBaseWritten_ = first;
            lastProbeWritten_ = probeMode_;
            lastInstWritten_ = instWord;
            return true;
        }

        void unbindGpuState() const
        {
            hwBound_.valid = false;
            if (!gpuStateBound_)
                return;
            ++dUnbinds_;
            ID3D11DeviceContext *c = g_dx.ctx;
            ID3D11ShaderResourceView *nullVsSrv[1] = {nullptr};
            c->VSSetShaderResources(2, 1, nullVsSrv);
            // R15 ARCH-FIX: clear t0..t3 (incl. vramSrv at t3 / hwInitPs t1)
            // and u0..u3 (incl. vramUav / probePixUav) so subsequent
            // UpdateSubresource(vramBuf) or CS resolve never hits a D3D11 hazard.
            ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
            c->PSSetShaderResources(0, 4, nullSrvs);
            ID3D11UnorderedAccessView *nullUav[4] = {nullptr, nullptr, nullptr, nullptr};
            c->OMSetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 0, 4, nullUav, nullptr);
            gpuStateBound_ = false;
        }

        // ------------------------------------------------ R8-2 HW_RT M1
        // Strict per-prim whitelist. M1 intentionally covers only the safe
        // color-only subset: triangle family, PSMCT32, depth write masked and
        // ZTST=ALWAYS, no DATE/ATE/ABE/PABE/FBA/FOG/DTHE/COLCLAMP/FBMSK, and
        // no texture page overlapping the dirty RTV. Every miss increments
        // hwReject_[reason] and the batch is drawn by the proven UAV path.
        // Batch 1 (P0-B): map the PS2 ALPHA register (A,B,C,D,FIX) to a D3D11
        // blend key. Returns false when the equation is not exactly
        // representable by ONE D3D11 blend op with dual-source / constant
        // factors (C=Ad, FIX>0x80, reserved selectors, negative or >1 terms).
        static bool mapW2Blend(const GSDrawState &st, HwBlendKey &k)
        {
            k = HwBlendKey{};
            if (!st.prim.abe)
                return true; // opaque: blend disabled (copy)
            if (st.pabe)
                return false;
            const uint64_t alpha = st.context.alpha;
            const uint32_t A = static_cast<uint32_t>(alpha & 3u);
            const uint32_t B = static_cast<uint32_t>((alpha >> 2) & 3u);
            const uint32_t C = static_cast<uint32_t>((alpha >> 4) & 3u);
            const uint32_t D = static_cast<uint32_t>((alpha >> 6) & 3u);
            const uint32_t fix = static_cast<uint32_t>((alpha >> 32) & 0xFFu);
            if (A == 3u || B == 3u || C == 3u || D == 3u)
                return false;
            if (C == 1u) // C = Ad: destination alpha is not a D3D11 blend factor
                return false;
            if (C == 2u && fix > 0x80u) // FIX > 1.0
                return false;
            const bool useFix = (C == 2u);
            const uint32_t fpos = useFix ? static_cast<uint32_t>(D3D11_BLEND_BLEND_FACTOR)
                                         : static_cast<uint32_t>(D3D11_BLEND_SRC1_ALPHA);
            const uint32_t finv = useFix ? static_cast<uint32_t>(D3D11_BLEND_INV_BLEND_FACTOR)
                                         : static_cast<uint32_t>(D3D11_BLEND_INV_SRC1_ALPHA);
            k.enable = 1u;
            k.factorKind = useFix ? 2u : 1u;
            k.fix = static_cast<uint8_t>(useFix ? fix : 0u);
            if (A == B)
            {
                // (A-B)==0: out = D only (no factor needed).
                k.factorKind = 0u;
                k.fix = 0u;
                if (D == 0u) { k.srcBlend = D3D11_BLEND_ONE; k.dstBlend = D3D11_BLEND_ZERO; }
                else if (D == 1u) { k.srcBlend = D3D11_BLEND_ZERO; k.dstBlend = D3D11_BLEND_ONE; }
                else { k.srcBlend = D3D11_BLEND_ZERO; k.dstBlend = D3D11_BLEND_ZERO; }
                k.blendOp = D3D11_BLEND_OP_ADD;
                return true;
            }
            const uint32_t abd = (A << 4) | (B << 2) | D;
            switch (abd)
            {
            case (0u << 4) | (1u << 2) | 1u: // Cs*C + Cd*(1-C): src-over
                k.srcBlend = fpos; k.dstBlend = finv; k.blendOp = D3D11_BLEND_OP_ADD; break;
            case (1u << 4) | (0u << 2) | 0u: // Cs*(1-C) + Cd*C
                k.srcBlend = finv; k.dstBlend = fpos; k.blendOp = D3D11_BLEND_OP_ADD; break;
            case (0u << 4) | (2u << 2) | 1u: // Cs*C + Cd (additive)
                k.srcBlend = fpos; k.dstBlend = D3D11_BLEND_ONE; k.blendOp = D3D11_BLEND_OP_ADD; break;
            case (2u << 4) | (0u << 2) | 1u: // Cd - Cs*C
                k.srcBlend = fpos; k.dstBlend = D3D11_BLEND_ONE; k.blendOp = D3D11_BLEND_OP_REV_SUBTRACT; break;
            case (0u << 4) | (1u << 2) | 2u: // (Cs - Cd)*C
                k.srcBlend = fpos; k.dstBlend = fpos; k.blendOp = D3D11_BLEND_OP_SUBTRACT; break;
            case (0u << 4) | (2u << 2) | 2u: // Cs*C
                k.srcBlend = fpos; k.dstBlend = D3D11_BLEND_ZERO; k.blendOp = D3D11_BLEND_OP_ADD; break;
            case (2u << 4) | (0u << 2) | 0u: // Cs - Cs*C
                k.srcBlend = finv; k.dstBlend = D3D11_BLEND_ZERO; k.blendOp = D3D11_BLEND_OP_ADD; break;
            case (2u << 4) | (0u << 2) | 2u: // (0 - Cs)*C + 0 = -Cs*C -> truncated to 0
                k.srcBlend = D3D11_BLEND_ZERO; k.dstBlend = D3D11_BLEND_ZERO; k.blendOp = D3D11_BLEND_OP_ADD; break;
            case (1u << 4) | (0u << 2) | 2u: // Cd*C - Cs*C
                k.srcBlend = fpos; k.dstBlend = fpos; k.blendOp = D3D11_BLEND_OP_REV_SUBTRACT; break;
            case (1u << 4) | (2u << 2) | 0u: // Cd*C + Cs
                k.srcBlend = D3D11_BLEND_ONE; k.dstBlend = fpos; k.blendOp = D3D11_BLEND_OP_ADD; break;
            case (1u << 4) | (2u << 2) | 2u: // Cd*C
                k.srcBlend = D3D11_BLEND_ZERO; k.dstBlend = fpos; k.blendOp = D3D11_BLEND_OP_ADD; break;
            default:
                k = HwBlendKey{};
                return false;
            }
            return true;
        }

        // Batch 1 (P0-B): cached ID3D11BlendState for k (created lazily, under m_).
        ID3D11BlendState *getOrCreateHwBlend(const HwBlendKey &k) const
        {
            if (k.enable == 0u)
                return g_dx.hwBlendOpaque;
            for (int i = 0; i < g_dx.hwBlendCount; ++i)
            {
                const HwBlendKey *e = static_cast<const HwBlendKey *>(g_dx.hwBlendKeys[i]);
                if (e && *e == k)
                    return g_dx.hwBlendCache[i];
            }
            if (g_dx.hwBlendCount >= 24 || !g_dx.dev)
            {
                // R14 fix: never silently fall back to opaque (would draw wrong
                // pixels). nullptr => hwEvaluate rejects HW_R_ABE and the proven
                // UAV path handles the prim.
                return nullptr;
            }
            D3D11_BLEND_DESC bd{};
            bd.RenderTarget[0].BlendEnable = TRUE;
            bd.RenderTarget[0].SrcBlend = static_cast<D3D11_BLEND>(k.srcBlend);
            bd.RenderTarget[0].DestBlend = static_cast<D3D11_BLEND>(k.dstBlend);
            bd.RenderTarget[0].BlendOp = static_cast<D3D11_BLEND_OP>(k.blendOp);
            bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
            bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
            bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            ID3D11BlendState *bs = nullptr;
            const HRESULT hr = g_dx.dev->CreateBlendState(&bd, &bs);
            if (FAILED(hr) || !bs)
            {
                ps2xSafeLog("[dx11:hwrt] W2 CreateBlendState failed hr=0x%08lX src=%u dst=%u op=%u\n",
                            static_cast<unsigned long>(hr), (unsigned)k.srcBlend,
                            (unsigned)k.dstBlend, (unsigned)k.blendOp);
                return nullptr;
            }
            HwBlendKey *slot = static_cast<HwBlendKey *>(g_dx.hwBlendKeys[g_dx.hwBlendCount]);
            if (!slot)
            {
                slot = new HwBlendKey(k);
                g_dx.hwBlendKeys[g_dx.hwBlendCount] = slot;
            }
            else
            {
                *slot = k;
            }
            g_dx.hwBlendCache[g_dx.hwBlendCount] = bs;
            ++g_dx.hwBlendCount;
            return bs;
        }

        // R14 Phase-1 helpers.
        // ATE=1 + ATST=NEVER + AFAIL=FB_ONLY: alpha test never passes, every
        // pixel takes the FB_ONLY half-update (color written, Z not written, no
        // discard) -> single-pass HW draw with DepthWriteMask=ZERO.
        static bool hwNeverFbOnly(const GSContext &ctx)
        {
            const uint32_t test = static_cast<uint32_t>(ctx.test);
            return (test & 1u) != 0u && ((test >> 1) & 7u) == 0u && ((test >> 12) & 3u) == 1u;
        }
        // PS2 ZMSK=0 writes Z, except ATE neverFbOnly (shade() sets writeDepth=false).
        static bool hwDepthWriteOn(const GSContext &ctx)
        {
            return !ctx.zbuf.zmask && !hwNeverFbOnly(ctx);
        }
        // z32hi: vertex Z >= 2^24 cannot be represented exactly as float32
        // z*2^-32 (or negative) -> stay on the UAV path.
        static bool hwPrimZ32Hi(const uint32_t *p)
        {
            if (p == nullptr)
                return false;
            if ((p[FLAGS] & F_SPRITE) != 0u)
                return (p[SPR_Z] >> 24) != 0u;
            for (int i = 0; i < 3; ++i)
            {
                const uint32_t hi = p[Z0 + 2 * i + 1];
                if ((hi >> 31) != 0u)
                    return true;
                if (((hi >> 20) & 0x7FFu) >= (1023u + 24u))
                    return true;
            }
            return false;
        }

        // R14 Phase-1 hwEvaluate. M1 (!hwW2_) keeps the strict opaque/depth-
        // masked-only rule. W2 does the full 口径 B PipelineOnly evaluation:
        //   - PSMZ32 (zpsm==48) hardware depth test/write via DSV + SV_Position.z;
        //   - ATE: early PS (no discard) for ATE=0 / always-pass /
        //     neverFbOnly(ATST=NEVER + AFAIL=FB_ONLY, DepthWriteMask=ZERO);
        //     discard PS for AFAIL=KEEP genuine cutouts; others reject;
        //   - ABE via mapW2Blend + validated blend state (nullptr => reject);
        //   - sprite prims accepted (HW VS builds the 6-vertex quad);
        //   - tex-vs-target page overlap checked against hwOwned_, the pending
        //     batch (batchColor_/batchZ_) and the current prim's own pages
        //     (extraColor/extraZ, supplied by the gpuDraw merge pre-check).
        bool hwEvaluate(const GSDrawState &st, uint32_t &reason, HwPipeKey *outKey = nullptr,
                        const uint32_t *prim = nullptr, const PageSet *extraColor = nullptr,
                        const PageSet *extraZ = nullptr) const
        {
            reason = HW_R_OK;
            const GSContext &ctx = st.context;
            const GSPrimType type = st.prim.type;
            const bool tri = (type == GS_PRIM_TRIANGLE || type == GS_PRIM_TRISTRIP ||
                              type == GS_PRIM_TRIFAN);
            const bool sprite = (type == GS_PRIM_SPRITE);
            if (!tri && !(hwW2_ && sprite))
            {
                reason = HW_R_NOT_TRI;
                return false;
            }
            if (ctx.frame.psm != 0u) // R8G8B8A8 only; C24/C16 conversion queued
            {
                reason = HW_R_FBP_PSM;
                return false;
            }
            const uint32_t ztst = (ctx.test >> 17) & 3u;
            bool depthWriteOn = false;
            uint8_t variant = 0u; // 0 early (no discard), 1 discard cutout
            if (!hwW2_)
            {
                // M1: no hardware depth compare/write.
                if (!ctx.zbuf.zmask || ztst != 1u)
                {
                    reason = HW_R_Z_WRITE;
                    return false;
                }
            }
            else
            {
                // R14: hardware DSV covers PSMZ32 only (survey: 100% of prims).
                if (ctx.zbuf.psm != 48u || hwPrimZ32Hi(prim))
                {
                    reason = HW_R_Z_WRITE;
                    return false;
                }
                depthWriteOn = hwDepthWriteOn(ctx);
            }
            if (((ctx.test >> 14) & 1u) != 0u) // DATE
            {
                reason = HW_R_DATE;
                return false;
            }
            HwBlendKey bk{};
            if (st.prim.abe) // M1: opaque only; W2: Dual-Source blend whitelist
            {
                if (!hwW2_ || !mapW2Blend(st, bk) || getOrCreateHwBlend(bk) == nullptr)
                {
                    reason = HW_R_ABE;
                    return false;
                }
            }
            if (st.pabe)
            {
                reason = HW_R_PABE;
                return false;
            }
            if (ctx.fba != 0u)
            {
                // W2 accepts FBA=1. The HW PS applies a |= 0x80 under the same
                // (writeAlpha && fpsm != CT24) rule as rmw().
                if (!hwW2_)
                {
                    reason = HW_R_FBA;
                    return false;
                }
            }
            if ((ctx.test & 1u) != 0u) // ATE
            {
                const uint32_t test = static_cast<uint32_t>(ctx.test);
                const uint32_t atst = (test >> 1) & 7u;
                const uint32_t aref = (test >> 4) & 0xFFu;
                const uint32_t afail = (test >> 12) & 3u;
                const bool alwaysPass = (atst == 1u) || (atst == 5u && aref == 0u);
                if (!hwW2_)
                {
                    reason = HW_R_ATE;
                    return false;
                }
                if (alwaysPass || hwNeverFbOnly(ctx))
                    variant = 0u; // early-depth PS, no discard
                else if (afail == 0u)
                    variant = 1u; // genuine cutout: discard PS (AFAIL=KEEP)
                else
                {
                    reason = HW_R_ATE;
                    return false;
                }
            }
            if (st.prim.fge)
            {
                // W2 accepts FGE (shade() computes the exact split fog formula).
                if (!hwW2_)
                {
                    reason = HW_R_FOG;
                    return false;
                }
            }
            if (st.dthe != 0u)
            {
                reason = HW_R_DTHE;
                return false;
            }
            if (hwW2_)
            {
                // R14 fix: raw colclamp must be exactly 0x1 (CLAMP, survey 100%).
                // The old outer-if let raw==0 (MASK) slip through.
                if (st.colclamp != 1ull)
                {
                    reason = HW_R_COLCLAMP;
                    return false;
                }
            }
            else if (st.colclamp != 0ull)
            {
                reason = HW_R_COLCLAMP;
                return false;
            }
            if (ctx.frame.fbmsk != 0u)
            {
                reason = HW_R_FBMSK;
                return false;
            }
            if (ctx.scissor.x1 > 2047u || ctx.scissor.y1 > 2047u ||
                ctx.scissor.x0 > ctx.scissor.x1 || ctx.scissor.y0 > ctx.scissor.y1)
            {
                reason = HW_R_SCISSOR;
                return false;
            }
            if (st.prim.tme)
            {
                if (!isTexPsm(ctx.tex0.psm))
                {
                    reason = HW_R_TEX_PSM;
                    return false;
                }
                // Texture-vs-target page overlap: a texture page that intersects
                // pages this activation has already drawn (hwOwned_), the
                // current unflushed batch (batchColor_/batchZ_) or the current
                // prim's own output pages cannot be sampled from the stale vram
                // UAV during an HW draw -> reject to the proven UAV path.
                PageSet texPages;
                const uint32_t tw = st.textureWidth ? st.textureWidth : 1u;
                const uint32_t th = st.textureHeight ? st.textureHeight : 1u;
                pagesForRect(texPages, ctx.tex0.tbp0 << 5u, ctx.tex0.tbw, ctx.tex0.psm,
                             0u, tw - 1u, 0u, th - 1u);
                for (uint32_t pg = 0; pg < 512u; ++pg)
                {
                    if (texPages.test(pg) &&
                        (hwOwned_.test(pg) || batchColor_.test(pg) || batchZ_.test(pg) ||
                         (extraColor && extraColor->test(pg)) || (extraZ && extraZ->test(pg))))
                    {
                        reason = HW_R_TEX_OVERLAP;
                        return false;
                    }
                }
            }
            if (outKey)
            {
                HwPipeKey k{};
                k.fbp = ctx.frame.fbp;
                k.fbw = ctx.frame.fbw;
                k.fpsm = ctx.frame.psm;
                k.zbp = ctx.zbuf.zbp;
                k.zpsm = ctx.zbuf.psm;
                k.scissor[0] = static_cast<int32_t>(ctx.scissor.x0);
                k.scissor[1] = static_cast<int32_t>(ctx.scissor.y0);
                k.scissor[2] = static_cast<int32_t>(ctx.scissor.x1);
                k.scissor[3] = static_cast<int32_t>(ctx.scissor.y1);
                if (hwW2_)
                {
                    k.blend = bk;
                    k.depthFunc = static_cast<uint8_t>(ztst & 3u);
                    k.depthWrite = depthWriteOn ? 1u : 0u;
                    k.variant = variant;
                }
                else
                {
                    // M1: opaque, depth masked, ZTST=ALWAYS.
                    k.depthFunc = 1u;
                    k.depthWrite = 0u;
                    k.variant = 0u;
                }
                *outKey = k;
            }
            return true;
        }

        // Called for every successfully filled prim in a batch. Default-off
        // is a single bool return; only HW_RT=1 does the work.
        void noteHwEligibility(const GSDrawState &st, const uint32_t *prim = nullptr) const
        {
            if (!hwRtWanted_)
                return;
            if (!hwRtReady_)
            {
                if (hwBatchOk_)
                {
                    hwBatchOk_ = false;
                    hwBatchReason_ = HW_R_DISABLED;
                }
                return;
            }
            uint32_t reason = HW_R_OK;
            HwPipeKey pk{};
            if (hwEvaluate(st, reason, &pk, prim))
            {
                if (!hwBatchHasTarget_)
                {
                    hwBatchHasTarget_ = true;
                    hwBatchKey_ = pk;
                    hwBatchFbp_ = pk.fbp;
                    hwBatchFbw_ = pk.fbw;
                    hwBatchFpsm_ = pk.fpsm;
                    hwBatchZbp_ = pk.zbp;
                    hwBatchZpsm_ = pk.zpsm;
                    hwBatchBlend_ = pk.blend;
                    hwBatchDepthFunc_ = pk.depthFunc;
                    hwBatchDepthWrite_ = pk.depthWrite;
                    hwBatchVariant_ = pk.variant;
                    for (int k = 0; k < 4; ++k)
                        hwBatchScissor_[k] = pk.scissor[k];
                }
                else if (!(pk == hwBatchKey_))
                {
                    // R14 口径 B: one HW Draw has one RTV/DSV/scissor/blend/
                    // depth state/PS variant; a merged batch with differing
                    // fixed-function state falls back to the UAV shader.
                    reason = HW_R_MIXED_STATE;
                    if (hwBatchOk_)
                    {
                        hwBatchOk_ = false;
                        hwBatchReason_ = reason;
                        ++hwReject_[reason];
                    }
                    return;
                }
                hwFbp_ = pk.fbp;
                hwFbw_ = pk.fbw;
                hwFpsm_ = pk.fpsm;
                hwZbp_ = pk.zbp;
                hwZpsm_ = pk.zpsm;
                hwScissor_[0] = pk.scissor[0];
                hwScissor_[1] = pk.scissor[1];
                hwScissor_[2] = pk.scissor[2];
                hwScissor_[3] = pk.scissor[3];
                if (st.prim.tme)
                {
                    // R14: texture-read pages of pending HW prims (blocks WAR
                    // when a later prim to be merged writes these pages).
                    const GSContext &c = st.context;
                    const uint32_t tw = st.textureWidth ? st.textureWidth : 1u;
                    const uint32_t th = st.textureHeight ? st.textureHeight : 1u;
                    PageSet rc;
                    pagesForRect(rc, c.tex0.tbp0 << 5u, c.tex0.tbw, c.tex0.psm, 0u, tw - 1u, 0u, th - 1u);
                    hwBatchTexReads_.orWith(rc);
                }
            }
            else if (hwBatchOk_)
            {
                hwBatchOk_ = false;
                hwBatchReason_ = reason;
                if (reason < HW_R_REASON_COUNT)
                    ++hwReject_[reason];
            }
        }

        // C32 framebuffer is page-table swizzled (see HLSL pixelAddr). Activation
        // records the target; pages are de-swizzled lazily by the GPU init pass
        // (initHwPagesForBatch) right before the first HW draw that touches them.
        // R14: the bound-target key covers FBP/FBW/FPSM AND ZBP/ZPSM because the
        // DSV is screen-space; a ZBP switch must resolve + re-activate.
        bool activateHwTarget() const
        {
            if (!hwRtReady_ || !g_dx.hwRtv || !g_dx.hwColorTex || !g_dx.hwDsv || !g_dx.hwDepthSrv)
                return false;
            if (hwRtActive_ && hwBoundFbp_ == hwFbp_ && hwBoundFbw_ == hwFbw_ &&
                hwBoundFpsm_ == hwFpsm_ && hwBoundZbp_ == hwZbp_ && hwBoundZpsm_ == hwZpsm_)
                return true; // same target already bound
            if (hwRtActive_)
            {
                // FBP/ZBP switch: GPU-resolve the old target straight into vram
                // (gpuColor_/gpuZ_ carry it to host_ via pullGpu); pushGpu then
                // uploads any host-newer pages so the vram UAV is current.
                resolveHwRt();
                pushGpu();
            }
            if (hwFpsm_ != 0u || hwFbw_ == 0u || host_ == nullptr)
                return false;
            hwRtActive_ = true;
            hwDirty_ = false;
            hwOwned_.clear();
            hwInitPages_.clear();
            hwZWrote_.clear();
            hwBoundFbp_ = hwFbp_;
            hwBoundFbw_ = hwFbw_;
            hwBoundFpsm_ = hwFpsm_;
            hwBoundZbp_ = hwZbp_;
            hwBoundZpsm_ = hwZpsm_;
            return true;
        }

        // R15 ARCH-FIX: upload the HwAux cbuffer (2192 B = 137 x 16B):
        //   g_mask[4]   uint4[4] (64 B) color/screen pages
        //   g_zmask[4]  uint4[4] (64 B) Z pages (Z-page numbering)
        //   g_fbp, g_fbw, g_zbp, g_pageCount (16 B)
        //   g_pages[128] uint4[128] (2048 B = 512 uint32) compact list of active screen pages
        // Returns the number of active pages packed into g_pages[] (clamped to capacity).
        uint32_t uploadHwAux(const PageSet &mask, const PageSet &zmask) const
        {
            if (!g_dx.hwAuxCb || !g_dx.ctx)
                return 0u;
            uint32_t activePages[kHwAuxPageWords];
            uint32_t pageCount = 0u;
            const uint32_t fbpRaw = hwFbp_;
            const uint32_t zbpRaw = hwZbp_;
            for (uint32_t pg = 0u; pg < 512u; ++pg)
            {
                const bool doColor = ((mask.w[pg >> 6] >> (pg & 63u)) & 1ull) != 0ull;
                const uint32_t lin = (pg - fbpRaw) & 511u;
                const uint32_t zpg = (zbpRaw + lin) & 511u;
                const bool doZ = ((zmask.w[zpg >> 6] >> (zpg & 63u)) & 1ull) != 0ull;
                if (doColor || doZ)
                    activePages[pageCount++] = pg;
            }
            if (pageCount == 0u)
                return 0u;
            // Defensive clamp: never exceed the HLSL g_pages[128] uint4 capacity
            // (512 uint32) and the 2192 B constant buffer. Normal path cannot
            // reach this bound; guard only against future layout changes.
            if (pageCount > kHwAuxPageWords)
                pageCount = kHwAuxPageWords;
            D3D11_MAPPED_SUBRESOURCE mp{};
            if (SUCCEEDED(g_dx.ctx->Map(g_dx.hwAuxCb, 0, D3D11_MAP_WRITE_DISCARD, 0u, &mp)))
            {
                uint32_t *d = static_cast<uint32_t *>(mp.pData);
                for (int i = 0; i < 8; ++i)
                {
                    d[i * 2] = static_cast<uint32_t>(mask.w[i] & 0xFFFFFFFFull);
                    d[i * 2 + 1] = static_cast<uint32_t>(mask.w[i] >> 32);
                    d[16 + i * 2] = static_cast<uint32_t>(zmask.w[i] & 0xFFFFFFFFull);
                    d[16 + i * 2 + 1] = static_cast<uint32_t>(zmask.w[i] >> 32);
                }
                d[32] = hwFbp_ << 5u;
                d[33] = hwFbw_;
                d[34] = hwZbp_ << 5u;
                d[35] = pageCount;
                std::memcpy(d + 36, activePages, pageCount * sizeof(uint32_t));
                g_dx.ctx->Unmap(g_dx.hwAuxCb, 0);
            }
            return pageCount;
        }

        // R15 ARCH-FIX: Compact GPU-side page init.
        // 1) Reads vram via read-only SRV (t1) + OMSetRenderTargets (NO UAV hazard).
        // 2) Launches DrawInstanced(4, activePages, 0, 0) instead of always 512.
        void initHwPagesForBatch() const
        {
            if (!hwRtActive_ || !g_dx.hwColorTex || !g_dx.hwDsv || !g_dx.hwInitVs ||
                !g_dx.hwInitPs || !g_dx.hwAuxCb || !g_dx.vramSrv)
                return;
            PageSet need;
            for (int i = 0; i < 8; ++i)
                need.w[i] = batchColor_.w[i] & ~hwInitPages_.w[i];
            if (!need.any())
                return;
            const uint32_t activePages = uploadHwAux(need, PageSet{});
            if (activePages == 0u)
                return;
            ID3D11DeviceContext *c = g_dx.ctx;
            // Clear any prior UAV bindings (e.g. legacy UAV batch) before binding vramSrv at t1.
            ID3D11UnorderedAccessView *nullUav[4] = {nullptr, nullptr, nullptr, nullptr};
            c->OMSetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 0, 4, nullUav, nullptr);
            c->VSSetShader(g_dx.hwInitVs, nullptr, 0);
            c->PSSetShader(g_dx.hwInitPs, nullptr, 0);
            ID3D11Buffer *cbs[1] = {g_dx.hwAuxCb};
            c->VSSetConstantBuffers(0, 1, cbs);
            c->PSSetConstantBuffers(0, 1, cbs);
            ID3D11ShaderResourceView *srvs[4] = {g_dx.tablesSrv, g_dx.vramSrv, nullptr, nullptr};
            c->PSSetShaderResources(0, 4, srvs);
            ID3D11RenderTargetView *rtvs[1] = {g_dx.hwRtv};
            c->OMSetRenderTargets(1, rtvs, g_dx.hwDsv);
            c->IASetInputLayout(nullptr);
            c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            c->RSSetViewports(1, &g_dx.vp);
            if (g_dx.hwRasterInit)
                c->RSSetState(g_dx.hwRasterInit);
            c->OMSetBlendState(g_dx.hwBlendOpaque, nullptr, 0xFFFFFFFFu);
            if (g_dx.hwDsInit)
                c->OMSetDepthStencilState(g_dx.hwDsInit, 0u);
            c->DrawInstanced(4, activePages, 0, 0);
            hwInitPages_.orWith(need);
            ++hwInitDraws_;
            hwBound_.valid = false; // init pass replaced VS/PS/RS/DS/Blend
            gpuStateBound_ = true;  // OM/SRV active: must be unbound before CS resolve
        }

        // R15 ARCH-FIX: Compact GPU-side resolve (compute).
        // Dispatches only activePages threadgroups (1..512) instead of always 512.
        void resolveHwRt() const
        {
            if (!hwRtActive_)
            {
                hwOwned_.clear();
                hwInitPages_.clear();
                hwZWrote_.clear();
                hwDirty_ = false;
                return;
            }
            if (hwDirty_ && (hwOwned_.any() || hwZWrote_.any()) && g_dx.hwResolveCs && g_dx.hwColorSrv &&
                g_dx.hwDepthSrv && g_dx.hwAuxCb && g_dx.vramUav)
            {
                ID3D11DeviceContext *c = g_dx.ctx;
                if (gpuStateBound_)
                    unbindGpuState();
                // Clear OM targets/UAVs and VS/PS/CS SRVs (all 4 slots) so hwColor/hwDepth
                // can be bound as CS SRVs and vramBuf as CS UAV with zero D3D11 hazards.
                ID3D11UnorderedAccessView *nullUav[4] = {nullptr, nullptr, nullptr, nullptr};
                c->OMSetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 0, 4, nullUav, nullptr);
                ID3D11ShaderResourceView *nullSrv[4] = {nullptr, nullptr, nullptr, nullptr};
                c->PSSetShaderResources(0, 4, nullSrv);
                c->VSSetShaderResources(2, 1, nullSrv);
                c->CSSetShaderResources(0, 3, nullSrv);
                c->CSSetUnorderedAccessViews(0, 1, nullUav, nullptr);
                const uint32_t activePages = uploadHwAux(hwOwned_, hwZWrote_);
                if (activePages > 0u)
                {
                    c->CSSetShader(g_dx.hwResolveCs, nullptr, 0);
                    ID3D11Buffer *cbs[1] = {g_dx.hwAuxCb};
                    c->CSSetConstantBuffers(0, 1, cbs);
                    ID3D11ShaderResourceView *csSrvs[3] = {g_dx.hwColorSrv, g_dx.hwDepthSrv, g_dx.tablesSrv};
                    c->CSSetShaderResources(0, 3, csSrvs);
                    ID3D11UnorderedAccessView *csUav[1] = {g_dx.vramUav};
                    c->CSSetUnorderedAccessViews(0, 1, csUav, nullptr);
                    c->Dispatch(activePages, 1, 1);
                    // Unbind CS so later UpdateSubresource(vramBuf)/CopyResource/vramSrv is legal.
                    c->CSSetShaderResources(0, 3, nullSrv);
                    c->CSSetUnorderedAccessViews(0, 1, nullUav, nullptr);
                    c->CSSetShader(nullptr, nullptr, 0);
                    ++hwResolve_;
                    ++hwResolveDispatches_;
                    gpuColor_.orWith(hwOwned_);
                    gpuZ_.orWith(hwZWrote_);
                }
            }
            hwBound_.valid = false;
            hwRtActive_ = false;
            hwDirty_ = false;
            hwOwned_.clear();
            hwInitPages_.clear();
            hwZWrote_.clear();
            hwBoundFbp_ = hwBoundFbw_ = hwBoundFpsm_ = 0u;
            hwBoundZbp_ = hwBoundZpsm_ = 0u;
        }

        // R15 ARCH-FIX: Bind RTV/DSV + HW shaders/state with HwBoundCache delta
        // tracking AND read-only vramSrv at t3 (no RTV+DSV+DualSource+UAV stall!).
        void bindHwState() const
        {
            if (!g_dx.ctx || !g_dx.hwPs || !g_dx.hwRtv || !g_dx.vramSrv)
                return;
            ID3D11DeviceContext *c = g_dx.ctx;
            ID3D11PixelShader *ps = (hwW2_ && hwBatchVariant_ == 1u && g_dx.hwPsDiscard)
                                        ? g_dx.hwPsDiscard
                                        : g_dx.hwPs;
            ID3D11BlendState *bs = g_dx.hwBlendOpaque;
            uint32_t blendFixKey = 0xFFFFFFFFu;
            float bf[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            if (hwW2_ && hwBatchBlend_.enable != 0u)
            {
                bs = getOrCreateHwBlend(hwBatchBlend_);
                if (hwBatchBlend_.factorKind == 2u)
                {
                    blendFixKey = hwBatchBlend_.fix;
                    const float ff = static_cast<float>(hwBatchBlend_.fix) / 128.0f;
                    bf[0] = bf[1] = bf[2] = bf[3] = ff;
                }
            }
            ID3D11DepthStencilState *ds = g_dx.hwDsInit;
            if (hwW2_)
            {
                const uint32_t idx = (static_cast<uint32_t>(hwBatchDepthFunc_) & 3u) * 2u +
                                     (hwBatchDepthWrite_ ? 1u : 0u);
                if (g_dx.hwDsCache[idx])
                    ds = g_dx.hwDsCache[idx];
            }
            else if (g_dx.hwDsCache[2]) // M1: ALWAYS + ZERO
            {
                ds = g_dx.hwDsCache[2];
            }

            const bool needFullBind = !hwBound_.valid ||
                                      hwBound_.instSlot != instSlotActive_ ||
                                      hwBound_.probePixOn != g_dx.probePixOn;
            if (needFullBind)
            {
                ++dBinds_;
                // Clear any stale legacy UAVs (u0) before binding vramSrv at t3.
                if (!g_dx.probePixOn)
                {
                    ID3D11UnorderedAccessView *nullUav[4] = {nullptr, nullptr, nullptr, nullptr};
                    c->OMSetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 0, 4, nullUav, nullptr);
                }
                ID3D11ShaderResourceView *vsSrv[1] = {g_dx.primsSrv};
                c->VSSetShader(g_dx.hwVs, nullptr, 0);
                c->VSSetShaderResources(2, 1, vsSrv);
                if (g_dx.slotCb)
                {
                    ID3D11Buffer *cbs[1] = {g_dx.slotCb};
                    c->VSSetConstantBuffers(0, 1, cbs);
                    c->PSSetConstantBuffers(0, 1, cbs);
                }
                c->PSSetShader(ps, nullptr, 0);
                ID3D11ShaderResourceView *srvs[4] = {g_dx.tablesSrv, g_dx.clutSrv, g_dx.primsSrv, g_dx.vramSrv};
                c->PSSetShaderResources(0, 4, srvs);
                ID3D11RenderTargetView *rtvs[1] = {g_dx.hwRtv};
                if (g_dx.probePixOn && g_dx.probePixUav)
                {
                    ID3D11UnorderedAccessView *uavs[3] = {nullptr, nullptr, g_dx.probePixUav};
                    c->OMSetRenderTargetsAndUnorderedAccessViews(1, rtvs, g_dx.hwDsv, 0, 3, uavs, nullptr);
                }
                else
                {
                    // Zero UAVs bound! Standard RTV+DSV path unlocks full Haswell Hi-Z & RCC speed.
                    c->OMSetRenderTargets(1, rtvs, g_dx.hwDsv);
                }
                if (instSlotActive_ && g_dx.slotInputLayout && g_dx.slotInstBuf)
                {
                    c->IASetInputLayout(g_dx.slotInputLayout);
                    const UINT vbStride = sizeof(uint32_t);
                    const UINT vbOffset = 0;
                    ID3D11Buffer *vbs[1] = {g_dx.slotInstBuf};
                    c->IASetVertexBuffers(0, 1, vbs, &vbStride, &vbOffset);
                }
                else
                {
                    c->IASetInputLayout(nullptr);
                }
                c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                c->RSSetViewports(1, &g_dx.vp);
                if (g_dx.hwRaster)
                    c->RSSetState(g_dx.hwRaster);
                D3D11_RECT rc{static_cast<LONG>(hwScissor_[0]), static_cast<LONG>(hwScissor_[1]),
                              static_cast<LONG>(hwScissor_[2]) + 1,
                              static_cast<LONG>(hwScissor_[3]) + 1};
                c->RSSetScissorRects(1, &rc);
                if (bs)
                    c->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
                if (ds)
                    c->OMSetDepthStencilState(ds, 0u);

                hwBound_.valid = true;
                hwBound_.ps = ps;
                hwBound_.bs = bs;
                hwBound_.ds = ds;
                hwBound_.blendFixKey = blendFixKey;
                for (int i = 0; i < 4; ++i)
                    hwBound_.scissor[i] = hwScissor_[i];
                hwBound_.instSlot = instSlotActive_;
                hwBound_.probePixOn = g_dx.probePixOn;
            }
            else
            {
                if (hwBound_.ps != ps)
                {
                    c->PSSetShader(ps, nullptr, 0);
                    hwBound_.ps = ps;
                }
                if (hwBound_.scissor[0] != hwScissor_[0] || hwBound_.scissor[1] != hwScissor_[1] ||
                    hwBound_.scissor[2] != hwScissor_[2] || hwBound_.scissor[3] != hwScissor_[3])
                {
                    D3D11_RECT rc{static_cast<LONG>(hwScissor_[0]), static_cast<LONG>(hwScissor_[1]),
                                  static_cast<LONG>(hwScissor_[2]) + 1,
                                  static_cast<LONG>(hwScissor_[3]) + 1};
                    c->RSSetScissorRects(1, &rc);
                    for (int i = 0; i < 4; ++i)
                        hwBound_.scissor[i] = hwScissor_[i];
                }
                if (hwBound_.bs != bs || hwBound_.blendFixKey != blendFixKey)
                {
                    if (bs)
                        c->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
                    hwBound_.bs = bs;
                    hwBound_.blendFixKey = blendFixKey;
                }
                if (hwBound_.ds != ds)
                {
                    if (ds)
                        c->OMSetDepthStencilState(ds, 0u);
                    hwBound_.ds = ds;
                }
            }
            gpuStateBound_ = true;
        }

        bool bboxOverlapsBatch(int bx0, int bx1, int by0, int by1) const
        {
            for (uint32_t i = 0; i < batchPending_; ++i)
            {
                const int ox0 = batchBBox_[i][0], ox1 = batchBBox_[i][1];
                const int oy0 = batchBBox_[i][2], oy1 = batchBBox_[i][3];
                // inclusive integer pixel boxes intersect?
                if (bx0 <= ox1 && ox0 <= bx1 && by0 <= oy1 && oy0 <= by1)
                    return true;
            }
            return false;
        }

        // G2-1: decide whether the next prim must flush the pending batch
        // before it can be submitted. True => flush (submit order preserved);
        // false => the prim may join the batch. Conservative: any uncertainty
        // flushes. Tile tier only in this patch; SAT tier reserved (MODE 2).
        // Pure test (no recording): d1d2Record() is called after the prim is
        // actually appended, so the FIRST prim of a batch is registered too.
        bool d1d2Test(int bx0, int bx1, int by0, int by1, const GSDrawState &st) const
        {
            const GSContext &ctx = st.context;

            // --- D2: texture feedback / page-set conflicts ---
            PageSet rc; // current prim texture read set (empty when tme=0)
            if (st.prim.tme)
            {
                const uint32_t tw = st.textureWidth ? st.textureWidth : 1u;
                const uint32_t th = st.textureHeight ? st.textureHeight : 1u;
                pagesForRect(rc, ctx.tex0.tbp0 << 5u, ctx.tex0.tbw, ctx.tex0.psm,
                             0u, tw - 1u, 0u, th - 1u);
            }
            // Rc ∩ Wp: current reads pages an earlier batch prim already wrote.
            if (rc.any() && (rc.intersects(batchColor_) || rc.intersects(batchZ_)))
            {
                ++d1d2FlushPage_;
                return true;
            }
            // Wc: current prim write pages (color; depth only when zmask=0).
            PageSet wc, wz;
            pagesForRect(wc, ctx.frame.fbp << 5u, ctx.frame.fbw, ctx.frame.psm, bx0, bx1, by0, by1);
            if (!ctx.zbuf.zmask)
                pagesForRect(wz, ctx.zbuf.zbp << 5u, ctx.frame.fbw, ctx.zbuf.psm, bx0, bx1, by0, by1);
            // Rp ∩ Wc: earlier batch prim sampled pages the current prim writes.
            if ((wc.any() && wc.intersects(batchTexReads_)) ||
                (wz.any() && wz.intersects(batchTexReads_)))
            {
                ++d1d2FlushPage_;
                return true;
            }

            // --- D1: tile occupancy disjoint proof ---
            const int cx0 = std::max(0, std::min(2047, bx0));
            const int cx1 = std::max(0, std::min(2047, bx1));
            const int cy0 = std::max(0, std::min(2047, by0));
            const int cy1 = std::max(0, std::min(2047, by1));
            const int tx0 = cx0 >> kTileShift, tx1 = cx1 >> kTileShift;
            const int ty0 = cy0 >> kTileShift, ty1 = cy1 >> kTileShift;
            for (int ty = ty0; ty <= ty1; ++ty)
                for (int tx = tx0; tx <= tx1; ++tx)
                    if (d1d2Stamp_[ty * kTileDim + tx] == d1d2Gen_)
                    {
                        ++d1d2FlushTile_;
                        return true;
                    }
            ++d1d2Compat_;
            return false;
        }

        // G2-1: register a prim that has just been appended to the pending
        // batch (conservative superset: every tile its bbox touches + its
        // texture read pages). MUST be called for every appended prim,
        // including the FIRST prim of a batch; flushPending() bumps d1d2Gen_
        // which clears the whole occupancy set in O(1).
        void d1d2Record(int bx0, int bx1, int by0, int by1, const GSDrawState &st) const
        {
            const GSContext &ctx = st.context;
            if (st.prim.tme)
            {
                PageSet rc;
                const uint32_t tw = st.textureWidth ? st.textureWidth : 1u;
                const uint32_t th = st.textureHeight ? st.textureHeight : 1u;
                pagesForRect(rc, ctx.tex0.tbp0 << 5u, ctx.tex0.tbw, ctx.tex0.psm,
                             0u, tw - 1u, 0u, th - 1u);
                batchTexReads_.orWith(rc);
            }
            const int cx0 = std::max(0, std::min(2047, bx0));
            const int cx1 = std::max(0, std::min(2047, bx1));
            const int cy0 = std::max(0, std::min(2047, by0));
            const int cy1 = std::max(0, std::min(2047, by1));
            const int tx0 = cx0 >> kTileShift, tx1 = cx1 >> kTileShift;
            const int ty0 = cy0 >> kTileShift, ty1 = cy1 >> kTileShift;
            for (int ty = ty0; ty <= ty1; ++ty)
                for (int tx = tx0; tx <= tx1; ++tx)
                    d1d2Stamp_[ty * kTileDim + tx] = d1d2Gen_;
        }

        // G2-2: PS/UAV attribute census. CPU-side primitive counts / bbox-area
        // estimate only — NOT a GPU hardware counter. Gated by PS2X_DX11_PS_STATS;
        // off => zero extra work on the existing path.
        void psStatsAccumulate(const GSDrawState &st, int bx0, int bx1, int by0, int by1) const
        {
            if (!psStats_) return;
            const GSContext &ctx = st.context;
            ++psPrims_;
            if (st.prim.tme) ++psTme_;
            if (ctx.frame.psm == 2u || ctx.frame.psm == 10u) ++psFb16_;
            if (st.prim.abe) ++psAbe_;
            if ((ctx.test & 1u) != 0u) ++psAte_;
            const uint32_t ztst = (ctx.test >> 17) & 3u;
            if (ztst != 1u) ++psZna_; // 1 = ALWAYS
            uint32_t hwReason = HW_R_OK;
            if (hwEvaluate(st, hwReason)) ++psHwOk_;
            psAreaPx_ += static_cast<uint64_t>(static_cast<int64_t>(bx1) - bx0 + 1) *
                         static_cast<uint64_t>(static_cast<int64_t>(by1) - by0 + 1);
        }

        // Draw the accumulated primitives. With batching on, one
        // UpdateSubresource (only the used byte range) + one DrawInstanced(4,
        // count) submits the whole batch; the page-set union is merged once
        // into gpuColor_/gpuZ_. cause: 0=bbox overlap, 1=batch full, 2=other.
        void flushPending(uint32_t cause = 2u) const
        {
            if (batchPending_ == 0)
                return;
            if (cause == 0u) ++fOverlap_;
            else if (cause == 1u) ++fFull_;
            else ++fExt_;
            const uint32_t count = batchPending_;
            batchPending_ = 0;
            // G2-1: the pending batch is over (drawn or dropped on any early
            // return below). Clear the D1 tile occupancy + D2 texture-read
            // set O(1) by bumping the generation stamped into d1d2Stamp_.
            if (d1d2Wanted_)
            {
                batchTexReads_.clear();
                if (++d1d2Gen_ == 0u)
                {
                    std::memset(d1d2Stamp_, 0, sizeof(d1d2Stamp_));
                    d1d2Gen_ = 1u;
                }
            }
            if (!dxReady_ || !g_dx.ctx || !g_dx.primsBuf)
            {
                batchColor_.clear();
                batchZ_.clear();
                return;
            }
            // One push per batch: all host-written pages go up before the draw.
            static const bool s_noDraw = []() {
                const char *e = std::getenv("PS2X_DX11_NODRAW");
                return e && e[0] == '1';
            }();
            const uint64_t t0 = __rdtsc();
            pushGpu();
            const uint64_t t1 = __rdtsc();
            const uint64_t qUpdFlush0 = updDiag_ ? updQpcUs() : 0;
            ID3D11DeviceContext *c = g_dx.ctx;
            // R8-3: in INST_SLOT mode the run path passes the batch's first
            // slot as StartInstanceLocation (the identity VB is offset by
            // the runtime and VS SLOTID is absolute); otherwise 0 and the
            // legacy cbuffer g_slotBase is used.
            UINT startInstanceLocation = 0;
            if (runMode_)
            {
                // Run path: every slot of the whole run was uploaded once at
                // SubmitRun entry. Point the slot-base cbuffer at this batch's
                // first run index; the shader adds it to SV_InstanceID.
                if (ringActive_)
                {
                    // R9-2: the run was appended at ringRunBaseSlot_; the
                    // identity VB only has kRunMaxPrims entries, so force the
                    // slotCb path and add the ring base.
                    const uint32_t ringFirst = ringRunBaseSlot_ + batchFirst_;
                    if (!updateSlotBase(ringFirst, /*forceLegacyInst=*/true))
                    {
                        runSlotFail_ = true;
                        runFailFirst_ = batchFirst_;
                        batchColor_.clear();
                        batchZ_.clear();
                        return;
                    }
                }
                else if (instSlotActive_)
                {
                    // No per-subbatch Map/Unmap: g_instMode=1 was written at
                    // init and the VS indexes via SLOTID + StartInstanceLocation.
                    startInstanceLocation = static_cast<UINT>(batchFirst_);
                }
                else if (!updateSlotBase(batchFirst_))
                {
                    // Never Draw with a stale/zero slot base (would render the
                    // wrong slots). The batch's dirty-page union is discarded
                    // because no GPU write occurred; SubmitRun re-submits the
                    // undrawn suffix from runFailFirst_ via the legacy path.
                    runSlotFail_ = true;
                    runFailFirst_ = batchFirst_;
                    batchColor_.clear();
                    batchZ_.clear();
                    return;
                }
            }
            else
            {
                // Critic fix (legacy g_slotBase reset): a previous run may
                // have left a nonzero batchFirst_ in the cbuffer. The legacy
                // packed upload always places this batch at slot 0, so reset
                // the base. In INST_SLOT mode the VS ignores g_slotBase and
                // the init-time g_instMode=1 is already resident, so no Map.
                // R9-2: a ring run forced inst=0; restore the resident word.
                if (ringActive_)
                {
                    if (!updateSlotBase(0u))
                    {
                        batchColor_.clear();
                        batchZ_.clear();
                        return;
                    }
                }
                else if (!instSlotActive_ && !updateSlotBase(0u))
                {
                    batchColor_.clear();
                    batchZ_.clear();
                    return;
                }
                const uint32_t bytes = count * kPrimStride * 4u;
                const uint64_t qLegacy0 = updDiag_ ? updQpcUs() : 0;
                if (dynamicRing_ || ringActive_)
                {
                    // DYNAMIC buffers must be updated via Map, not
                    // UpdateSubresource (D3D11 rule). DISCARD renames so the
                    // GPU can still be reading the previous allocation.
                    D3D11_MAPPED_SUBRESOURCE mp{};
                    const HRESULT mapHr = c->Map(g_dx.primsBuf, 0, D3D11_MAP_WRITE_DISCARD, 0u, &mp);
                    if (FAILED(mapHr))
                    {
                        // Do not Draw the previous buffer contents (wrong
                        // prims). Device removal is latched at the next
                        // Present; the CPU path takes over then.
                        ++dDynMapFail_;
                        if (!dynMapFailLogged_)
                        {
                            dynMapFailLogged_ = true;
                            ps2xSafeLog(
                                "[dx11] primsBuf Map(WRITE_DISCARD) failed hr=0x%08lX; "
                                "skipping this batch draw\n",
                                static_cast<unsigned long>(mapHr));
                        }
                        batchColor_.clear();
                        batchZ_.clear();
                        return;
                    }
                    std::memcpy(mp.pData, batchPrims_, bytes);
                    c->Unmap(g_dx.primsBuf, 0);
                    ++dDynMap_;
                    if (ringActive_)
                    {
                        // This legacy fallback DISCARD-renamed the ring buffer.
                        // Force the next run upload to DISCARD as well: a
                        // NO_OVERWRITE append must not overwrite slots the GPU
                        // may still be reading from the legacy draw.
                        ringWriteBytes_ = 0;
                        ringDiscardPending_ = true;
                        ++ringLegacyDiscard_;
                    }
                }
                else
                {
                    // DEFAULT usage (RING/DYNAMIC are both Map-only).
                    D3D11_BOX box{0u, 0u, 0u, bytes, 1u, 1u};
                    c->UpdateSubresource(g_dx.primsBuf, 0, &box, batchPrims_, 0, 0);
                }
                if (updDiag_)
                {
                    updWinLegacyUs_ += updQpcUs() - qLegacy0;
                    updWinBytes_ += static_cast<uint64_t>(bytes);
                    ++updWinLegacyUploads_;
                }
            }
            if (updDiag_)
                updWinFlushUs_ += updQpcUs() - qUpdFlush0;
            const uint64_t t2 = __rdtsc();
            // R8-2 HW_RT M1: the per-prim whitelist was accumulated into
            // hwBatchOk_/hwBatchReason_. A candidate batch either activates
            // the RTV and draws through the HW PS, or resolves any active RTV
            // and falls back to the proven UAV path.
            const bool hwCandidate =
                hwRtWanted_ && hwRtReady_ && hwBatchOk_ &&
                !s_noDraw && probeMode_ == 0u &&
                (!hwW2_ || hwBatchBlend_.enable == 0u ||
                 getOrCreateHwBlend(hwBatchBlend_) != nullptr);
            bool usedHw = false;
            if (hwCandidate && activateHwTarget())
            {
                initHwPagesForBatch(); // de-swizzle touched host pages into RTV
                bindHwState();
                usedHw = true;
            }
            else
            {
                if (hwCandidate)
                {
                    // Activation failed (e.g. unsupported PSM/host bounds):
                    // resolve and count the target failure, then UAV draw.
                    resolveHwRt();
                    ++hwReject_[HW_R_TARGET];
                    ++hwFlushUav_;
                }
                else if (hwRtActive_)
                {
                    // A previously HW batch is followed by a UAV batch (state
                    // switch / barrier / whitelist miss): write RTV back.
                    resolveHwRt();
                    if (hwRtWanted_ && hwRtReady_)
                        ++hwFlushUav_;
                }
                // resolveHwRt() marked the written pages host-newer; upload
                // them to the vram UAV before the UAV RMW draw so the UAV
                // sees the HW result. No-op when nothing was resolved.
                pushGpu();
                bindGpuState();
            }
            const uint64_t t3 = __rdtsc();
            // R8-1 PERF_PROBE=2: keep all CPU submission (push/upload/bind)
            // but skip the actual driver Draw call. gpuBatches_ still counts
            // the flushed batch; probeDrawsSkipped_ counts the skipped draws.
            if (!s_noDraw && probeMode_ != 2u)
            {
                // C1 fix (R8-3 red team): in run mode with BATCH=0
                // (maxBatch_=1) + INST_SLOT=1 the old condition fell through to
                // c->Draw(4,count), which ignores StartInstanceLocation and
                // leaves SV_InstanceID/SLOTID at 0 for every prim, so the 2nd
                // and later prims read slot 0. Use the instanced draw whenever
                // the run path has a nonzero StartInstanceLocation (INST_SLOT
                // active). Default (INST_SLOT=0) keeps the exact legacy branch.
                const bool useInstancedDraw =
                    batchEnabled_ || (instSlotActive_ && runMode_);
                if (usedHw)
                {
                    // R14 Phase-1: real triangles/sprite quads, 6 verts per instance.
                    c->DrawInstanced(6, count, 0, startInstanceLocation);
                }
                else if (useInstancedDraw)
                    c->DrawInstanced(4, count, 0, startInstanceLocation);
                else
                    c->Draw(4, 0); // SV_VertexID indexes corner[0..3]; the second argument is not an instance count.
            }
            else if (probeMode_ == 2u)
            {
                ++probeDrawsSkipped_;
            }
            const uint64_t t4 = __rdtsc();
            dCycPush_ += t1 - t0;
            dCycUpd_ += t2 - t1;
            dCycBind_ += t3 - t2;
            dCycDraw_ += t4 - t3;
            if (usedHw)
            {
                // Color pages now live in the RTV (not the UAV vram); mark
                // them owned/dirty and do NOT merge into gpuColor_ (pullGpu
                // copies vram, which was not written).
                hwDirty_ = true;
                hwOwned_.orWith(batchColor_);
                // R14: Z pages whose depth-writing prims ran through the DSV.
                // batchZ_ is only populated when !zmask && !neverFbOnly.
                hwZWrote_.orWith(batchZ_);
                ++hwBatches_;
                hwPrims_ += count;
                ++hwDraws_;
            }
            else
            {
                gpuColor_.orWith(batchColor_);
                gpuZ_.orWith(batchZ_);
            }
            batchColor_.clear();
            batchZ_.clear();
            ++gpuBatches_;
        }

        // Consecutive primitives are accumulated into one DrawInstanced(4, N)
        // only while their clamped screen bboxes are pairwise disjoint. Every
        // slot carries the complete state (fillPrimFields merges state+vertex
        // data, CLUT slot included), so a state switch needs no flush: the
        // shader reads all per-prim state through its own slot base. Disjoint
        // boxes mean every pixel (and every 32-bit VRAM word / atomic 16-bit
        // half-word) is touched by at most one primitive in the draw, so the
        // per-word RMW stays race-free exactly like the single-primitive path.
        // A bbox overlap, a full batch or any VRAM-affecting backend call
        // flushes the pending prims first.
        int gpuDraw(const GSPrimitiveBatch &batch)
        {
            const GSPrimitiveBatch &b = batch;
            const bool sprite = (b.state.prim.type == GS_PRIM_SPRITE);
            alignas(64) uint32_t tmpl[kPrimStride];
            const int rb = runBegin(b.state, tmpl);
            if (rb != 0)
            {
                // Keep program order: earlier queued GPU prims draw/fall back first.
                flushPending();
                return rb < 0 ? 0 : rb;
            }

            alignas(64) uint32_t prim[kPrimStride];
            int bx0, bx1, by0, by1;
            uint32_t failWhy = FILL_OK;
            if (!fillPrimFields(b.state, b.vertices.data(), b.vertexCount, sprite, tmpl, prim, bx0, bx1, by0, by1, failWhy))
            {
                flushPending();
                noteFillFail(failWhy);
                return 9;
            }
            // Diagnostic only: how often consecutive prims change state.
            if (hasPrevTmpl_ && std::memcmp(prevTmpl_, tmpl, sizeof(tmpl)) != 0)
                ++stDiff_;
            std::memcpy(prevTmpl_, tmpl, sizeof(tmpl));
            hasPrevTmpl_ = true;

            // R14 Phase-1: dirty-page union of this prim (used both for the
            // merge pre-check and for the batch page accounting). Z pages are
            // only dirtied when the prim can actually write depth (PS2 ZMSK=0,
            // excluding neverFbOnly which classifies writeDepth=false).
            const GSContext &ctx = b.state.context;
            PageSet curColor, curZ;
            pagesForRect(curColor, ctx.frame.fbp << 5u, ctx.frame.fbw, ctx.frame.psm, bx0, bx1, by0, by1);
            if (!ctx.zbuf.zmask && !hwNeverFbOnly(ctx))
                pagesForRect(curZ, ctx.zbuf.zbp << 5u, ctx.frame.fbw, ctx.zbuf.psm, bx0, bx1, by0, by1);

            // 口径 B merge pre-check: evaluate this prim against the pending
            // batch's page sets (including its own pages) so an all-HW batch
            // with an identical pipeline key skips the bbox-overlap split.
            HwPipeKey preKey{};
            uint32_t preReason = HW_R_OK;
            const bool preHw = hwRtWanted_ && hwRtReady_ && probeMode_ == 0u && hwW2_ &&
                               hwEvaluate(b.state, preReason, &preKey, prim, &curColor, &curZ);
            if (batchPending_ > 0)
            {
                if (hwBatchOk_ && hwW2_)
                {
                    // Pending batch is pure HW: overlapping bboxes are legal
                    // (hardware ROP orders primitives in submission order). Only
                    // a non-HW prim, a pipeline-key change, or a WAR hazard on
                    // a page sampled by a pending prim forces a flush.
                    if (!preHw || !(preKey == hwBatchKey_) ||
                        curColor.intersects(hwBatchTexReads_) || curZ.intersects(hwBatchTexReads_))
                        flushPending(0u);
                    else if (batchPending_ >= maxBatch_)
                        flushPending(1u);
                }
                else
                {
                    const bool mustFlush = d1d2Wanted_
                        ? d1d2Test(bx0, bx1, by0, by1, b.state)
                        : bboxOverlapsBatch(bx0, bx1, by0, by1);
                    if (mustFlush)
                        flushPending(0u);
                    else if (batchPending_ >= maxBatch_)
                        flushPending(1u);
                }
            }
            if (batchPending_ == 0u)
            {
                batchFirst_ = 0u; // legacy packed slots always start at 0
                hwBatchOk_ = true;
                hwBatchReason_ = HW_R_OK;
                hwBatchHasTarget_ = false;
                hwBatchTexReads_.clear();
            }

            uint32_t *slot = batchPrims_ + static_cast<size_t>(batchPending_) * kPrimStride;
            std::memcpy(slot, prim, kPrimStride * 4u);
            batchBBox_[batchPending_][0] = bx0;
            batchBBox_[batchPending_][1] = bx1;
            batchBBox_[batchPending_][2] = by0;
            batchBBox_[batchPending_][3] = by1;
            ++batchPending_;
            if (d1d2Wanted_)
                d1d2Record(bx0, bx1, by0, by1, b.state);

            if (sprite) ++dSprite_; else ++dTri_;
            dArea_ += static_cast<uint64_t>(static_cast<int64_t>(bx1) - bx0 + 1) * static_cast<uint64_t>(static_cast<int64_t>(by1) - by0 + 1);
            psStatsAccumulate(b.state, bx0, bx1, by0, by1);
            batchColor_.orWith(curColor);
            batchZ_.orWith(curZ);
            ++gpuPrims_;
            noteHwEligibility(b.state, slot);

            // Legacy mode (maxBatch_ == 1) and full batches draw immediately.
            if (batchPending_ >= maxBatch_)
                flushPending(1u);
            return 0;
        }

        // Record a fillPrimFields failure reason (fb9 sub-counters + the last
        // reason used by the skip mask in submitOneLocked).
        void noteFillFail(uint32_t why)
        {
            lastFillWhy_ = why;
            // R9-1 G1: observation-only fill-attempt counter. Replayed prims
            // can increment this more than once per Submit-entry prim; it is
            // NOT subtractable from svWinPrims_ (see report §3.1/§10).
            if (hwSurvey_)
                ++svWinFillFail_;
            switch (why)
            {
            case FILL_SPRITE_OUTSIDE: ++fb9Out_; break;
            case FILL_SPRITE_EMPTY:   ++fb9Empty_; break;
            case FILL_TRI_DEGEN:      ++fb9Degen_; break;
            case FILL_TRI_BBOX_EMPTY: ++fb9Bbox_; break;
            default: break;
            }
        }

        // One run-wide upload of the pre-filled runSlots_ array. Returns the
        // absolute ring slot base (>=0) on success, or -1 if the upload could
        // not be performed (caller must not draw and must fall back to the
        // legacy per-prim path for the whole run). When RING is off the
        // buffer is the legacy single-run slot 0 and this returns 0.
        int32_t uploadRunSlots(uint32_t bytes) const
        {
            if (!g_dx.ctx || !g_dx.primsBuf || bytes == 0u)
                return -1;
            const uint64_t qRun0 = updDiag_ ? updQpcUs() : 0;
            if (ringActive_)
            {
                // Frame boundary: the first run after a Present renames the
                // buffer with DISCARD (one DISCARD per frame). Present() has
                // already flushed+pulled the previous frame, so the GPU is
                // done with the old allocation. Later runs append with
                // NO_OVERWRITE. A legacy fallback Map also requests a fresh
                // DISCARD via ringDiscardPending_.
                const uint32_t frameId = lastCallNo_;
                const bool newFrame = (ringFrameId_ != frameId);
                const bool overflow =
                    (ringWriteBytes_ + bytes > ringCapacityBytes_);
                // Batch 2 (G2-2 RING): without MapNoOverwriteOnDynamicBufferSRV
                // (Batch 0 measured =1 on HD 4400) never append with
                // NO_OVERWRITE: DISCARD (full rename) every run instead.
                const bool ringNoOverwrite = g_dx.mapNoOverwriteOnDynamicBufferSRV;
                const bool doDiscard =
                    newFrame || ringDiscardPending_ || overflow || !ringNoOverwrite;
                if (bytes > ringCapacityBytes_)
                {
                    // A single run cannot fit even a fresh ring (max 512
                    // slots * 320B = 160KB vs 16MiB minimum); fail safe.
                    ++ringAllocFail_;
                    return -1;
                }
                // Batch 2: frame-boundary fence poll BEFORE the DISCARD rename.
                // The EVENT query was ended at Present() after flushPending().
                // S_OK => GPU finished the previous frame. Still busy => spin
                // a bounded number of polls (YieldProcessor), then proceed:
                // DISCARD renames the allocation, so in-flight draws keep the
                // old one and no data can be overwritten.
                if (newFrame && ringFenceHasPending_ && g_dx.ringFenceQuery)
                {
                    BOOL fdone = FALSE;
                    HRESULT hrq = g_dx.ctx->GetData(g_dx.ringFenceQuery, &fdone, sizeof(fdone), 0u);
                    if (hrq == S_OK)
                    {
                        ringFenceHasPending_ = false;
                        ++ringFenceReady_;
                    }
                    else
                    {
                        for (int spin = 0; spin < 200 && hrq != S_OK; ++spin)
                        {
                            ++ringFenceSpinPolls_;
                            YieldProcessor();
                            hrq = g_dx.ctx->GetData(g_dx.ringFenceQuery, &fdone, sizeof(fdone), 0u);
                        }
                        if (hrq == S_OK)
                        {
                            ringFenceHasPending_ = false;
                            ++ringFenceReady_;
                        }
                        else
                        {
                            ++ringFenceTimeout_;
                        }
                    }
                }
                if (overflow && !newFrame && !ringDiscardPending_)
                {
                    // Exceptional mid-frame reset (32MiB should hold ~2x the
                    // observed peak). Already-submitted draws keep their old
                    // allocation through the DISCARD rename.
                    ++ringMidFrameDiscard_;
                }
                if (doDiscard)
                {
                    ringWriteBytes_ = 0;
                    ringFrameId_ = frameId;
                    // R9-2 P3: ringDiscardPending_ is cleared only after the
                    // Map/Unmap succeeds below; a failed Map must keep the
                    // pending DISCARD so the next attempt renames again.
                }
                D3D11_MAPPED_SUBRESOURCE mp{};
                const D3D11_MAP mapType =
                    doDiscard ? D3D11_MAP_WRITE_DISCARD
                              : D3D11_MAP_WRITE_NO_OVERWRITE;
                const HRESULT hr = g_dx.ctx->Map(g_dx.primsBuf, 0, mapType, 0u, &mp);
                if (FAILED(hr))
                {
                    ++ringMapFail_;
                    ++dDynMapFail_;
                    if (!dynMapFailLogged_)
                    {
                        dynMapFailLogged_ = true;
                        ps2xSafeLog(
                            "[dx11] ring primsBuf Map failed hr=0x%08lX; "
                            "run batch upload aborted\n",
                            static_cast<unsigned long>(hr));
                    }
                    return -1;
                }
                const uint32_t baseBytes = ringWriteBytes_;
                std::memcpy(static_cast<uint8_t *>(mp.pData) + baseBytes,
                            runSlots_, bytes);
                g_dx.ctx->Unmap(g_dx.primsBuf, 0);
                // Map/Unmap succeeded: the DISCARD rename is now committed.
                ringDiscardPending_ = false;
                ringWriteBytes_ += bytes;
                ++ringRuns_;
                ringBytesUsed_ += bytes;
                ringRunBaseSlot_ = baseBytes / kPrimBytes;
                if (updDiag_)
                {
                    updWinRunUs_ += updQpcUs() - qRun0;
                    updWinBytes_ += static_cast<uint64_t>(bytes);
                }
                return static_cast<int32_t>(ringRunBaseSlot_);
            }
            if (dynamicRing_)
            {
                D3D11_MAPPED_SUBRESOURCE mp{};
                const HRESULT hr = g_dx.ctx->Map(g_dx.primsBuf, 0, D3D11_MAP_WRITE_DISCARD, 0u, &mp);
                if (FAILED(hr))
                {
                    ++dDynMapFail_;
                    if (!dynMapFailLogged_)
                    {
                        dynMapFailLogged_ = true;
                        ps2xSafeLog(
                            "[dx11] run primsBuf Map(WRITE_DISCARD) failed hr=0x%08lX; "
                            "run batch upload aborted\n",
                            static_cast<unsigned long>(hr));
                    }
                    return -1;
                }
                std::memcpy(mp.pData, runSlots_, bytes);
                g_dx.ctx->Unmap(g_dx.primsBuf, 0);
                ++dDynMap_;
                if (updDiag_)
                {
                    updWinRunUs_ += updQpcUs() - qRun0;
                    updWinBytes_ += static_cast<uint64_t>(bytes);
                }
                return 0;
            }
            D3D11_BOX box{0u, 0u, 0u, bytes, 1u, 1u};
            g_dx.ctx->UpdateSubresource(g_dx.primsBuf, 0, &box, runSlots_, 0, 0);
            if (updDiag_)
            {
                updWinRunUs_ += updQpcUs() - qRun0;
                updWinBytes_ += static_cast<uint64_t>(bytes);
            }
            return 0; // UpdateSubresource returns void; removal is latched separately
        }

        // Run-path accumulation: the slot is already resident in the GPU
        // buffer at run index slotIndex; only bbox/pages/counters are updated.
        void accumulateRunSlot(uint32_t slotIndex, const RunSlotInfo &info,
                               const GSDrawState &st, bool sprite)
        {
            const int bx0 = info.bx0, bx1 = info.bx1, by0 = info.by0, by1 = info.by1;
            const GSContext &ctx = st.context;
            PageSet curColor, curZ;
            pagesForRect(curColor, ctx.frame.fbp << 5u, ctx.frame.fbw, ctx.frame.psm, bx0, bx1, by0, by1);
            if (!ctx.zbuf.zmask && !hwNeverFbOnly(ctx))
                pagesForRect(curZ, ctx.zbuf.zbp << 5u, ctx.frame.fbw, ctx.zbuf.psm, bx0, bx1, by0, by1);
            const uint32_t *slotPtr = runSlots_ + static_cast<size_t>(slotIndex) * kPrimStride;
            // 口径 B merge pre-check (same rule as gpuDraw).
            HwPipeKey preKey{};
            uint32_t preReason = HW_R_OK;
            const bool preHw = hwRtWanted_ && hwRtReady_ && probeMode_ == 0u && hwW2_ &&
                               hwEvaluate(st, preReason, &preKey, slotPtr, &curColor, &curZ);
            if (batchPending_ > 0)
            {
                if (hwBatchOk_ && hwW2_)
                {
                    if (!preHw || !(preKey == hwBatchKey_) ||
                        curColor.intersects(hwBatchTexReads_) || curZ.intersects(hwBatchTexReads_))
                        flushPending(0u);
                    else if (batchPending_ >= maxBatch_)
                        flushPending(1u);
                }
                else
                {
                    const bool mustFlush = d1d2Wanted_
                        ? d1d2Test(bx0, bx1, by0, by1, st)
                        : bboxOverlapsBatch(bx0, bx1, by0, by1);
                    if (mustFlush)
                        flushPending(0u);
                    else if (batchPending_ >= maxBatch_)
                        flushPending(1u);
                }
            }
            if (batchPending_ == 0u)
            {
                batchFirst_ = slotIndex;
                hwBatchOk_ = true;
                hwBatchReason_ = HW_R_OK;
                hwBatchHasTarget_ = false;
                hwBatchTexReads_.clear();
            }
            batchBBox_[batchPending_][0] = bx0;
            batchBBox_[batchPending_][1] = bx1;
            batchBBox_[batchPending_][2] = by0;
            batchBBox_[batchPending_][3] = by1;
            ++batchPending_;
            if (d1d2Wanted_)
                d1d2Record(bx0, bx1, by0, by1, st);

            if (sprite) ++dSprite_; else ++dTri_;
            dArea_ += static_cast<uint64_t>(static_cast<int64_t>(bx1) - bx0 + 1) *
                      static_cast<uint64_t>(static_cast<int64_t>(by1) - by0 + 1);
            psStatsAccumulate(st, bx0, bx1, by0, by1);
            batchColor_.orWith(curColor);
            batchZ_.orWith(curZ);
            ++gpuPrims_;
            noteHwEligibility(st, slotPtr);

            if (batchPending_ >= maxBatch_)
                flushPending(1u);
        }

        mutable std::mutex m_;
        mutable std::unique_ptr<GSCpuBackend> cpu_;
        std::unique_ptr<GSCpuBackend> ref_;
        std::vector<uint8_t> refVram_;
        uint8_t *host_ = nullptr;
        uint32_t hostSize_ = 0;
        // mutable: pullGpu() is const but may latch a sticky device-removal
        // failure and flip the GPU path off (see latchDeviceRemoved()).
        mutable bool dxReady_ = false;
        mutable bool dxFailed_ = false;
        mutable bool deviceLostLogged_ = false;
        mutable bool readbackFailLogged_ = false;
        bool compare_ = false;
        std::string initFailDetail_; // last permanent DX init failure reason (for the player notice)

        mutable PageSet gpuColor_, gpuZ_, hostNewer_;

        bool clutChanged_ = true;
        int32_t curClutSlot_ = -1;
        int32_t clutSlots_ = 0;
        uint32_t maxClutSlots_ = kDefaultMaxClutSlots;

        bool hasXfer_ = false;
        uint32_t xferBase_ = 0, xferBw_ = 0, xferPsm_ = 0, xferX_ = 0, xferY_ = 0, xferW_ = 0, xferH_ = 0;

        // Batched GPU submission state (always accessed under m_). mutable because
        // const entry points (ReadVram/SnapshotVram/Present) flush pending prims.
        bool batchEnabled_ = true;
        uint32_t maxBatch_ = kMaxBatchPrims;
        mutable uint32_t batchPending_ = 0;
        alignas(64) mutable uint32_t batchPrims_[kMaxBatchPrims * kPrimStride] = {};
        mutable int batchBBox_[kMaxBatchPrims][4] = {};
        mutable PageSet batchColor_, batchZ_;
        // G2-1 D1+D2 disjointness proof (all mutable under m_).
        bool d1d2Wanted_ = false;
        uint32_t d1d2Mode_ = 1u;
        mutable uint32_t d1d2Gen_ = 1u;
        static constexpr uint32_t kTileShift = 4u;                 // 16 px per tile
        static constexpr uint32_t kTileDim = 2048u >> kTileShift; // 128 tiles per axis
        mutable uint32_t d1d2Stamp_[kTileDim * kTileDim] = {};
        mutable PageSet batchTexReads_; // texture pages sampled by batch prims (Rc union)
        mutable uint64_t d1d2Compat_ = 0, d1d2FlushTile_ = 0, d1d2FlushPage_ = 0;
        // G2-2 PS/UAV census counters (cumulative, under m_).
        bool psStats_ = false;
        mutable uint64_t psPrims_ = 0, psTme_ = 0, psFb16_ = 0, psAbe_ = 0;
        mutable uint64_t psAte_ = 0, psZna_ = 0, psHwOk_ = 0, psAreaPx_ = 0;
        mutable bool gpuStateBound_ = false;
        mutable uint64_t fOverlap_ = 0, fFull_ = 0, fExt_ = 0, stDiff_ = 0;
        mutable uint64_t dPushCalls_ = 0, dPushPages_ = 0, dBinds_ = 0, dUnbinds_ = 0;
        mutable uint64_t dCycPush_ = 0, dCycUpd_ = 0, dCycBind_ = 0, dCycDraw_ = 0;
        mutable uint64_t dSprite_ = 0, dTri_ = 0, dArea_ = 0;
        alignas(64) mutable uint32_t prevTmpl_[kPrimStride] = {};
        mutable bool hasPrevTmpl_ = false;

        uint64_t gpuPrims_ = 0, cpuPrims_ = 0;
        mutable uint64_t gpuBatches_ = 0;
        uint32_t cmpFrames_ = 0;
        uint32_t fallback_[16] = {0};

        // ---- r7 B1: observability + experimental submit paths ----
        uint32_t statEvery_ = 10;
        uint32_t skipEmptyMask_ = 0; // 0=legacy cpuDraw; bits 0..3 select fb9 branches
        bool dynamicRing_ = false;
        bool runBatch_ = false;
        // R9-2 G2a frame-append ring (all mutable under m_).
        bool ringUploadWanted_ = false; // PS2X_DX11_RING
        bool ringActive_ = false;       // wanted && runBatch_
        uint32_t ringCapacityBytes_ = 0;
        mutable uint32_t ringWriteBytes_ = 0;  // append offset in the current frame
        mutable uint32_t ringFrameId_ = 0xFFFFFFFFu; // lastCallNo_ at last DISCARD
        mutable uint32_t ringRunBaseSlot_ = 0; // absolute slot base of last run
        mutable bool ringDiscardPending_ = false; // legacy fallback renamed the buffer
        mutable uint64_t ringAllocFail_ = 0;
        mutable uint64_t ringMapFail_ = 0;
        mutable uint64_t ringMidFrameDiscard_ = 0;
        mutable uint64_t ringLegacyDiscard_ = 0;
        mutable uint64_t ringRuns_ = 0;
        mutable uint64_t ringBytesUsed_ = 0;
        // Batch 2 (G2-2 RING): EVENT-query fence statistics.
        mutable bool ringFenceHasPending_ = false;
        mutable uint64_t ringFenceEnds_ = 0;
        mutable uint64_t ringFenceReady_ = 0;
        mutable uint64_t ringFenceSpinPolls_ = 0;
        mutable uint64_t ringFenceTimeout_ = 0;
        // R9-2 COMPARE decouple + detailed compare.
        bool cmpDecouple_ = false;
        bool cmpDetail_ = false;
        mutable uint64_t cmpRefPrimsFrame_ = 0;
        bool cmpDumpedFirst_ = false;
        bool cmpDumpedBig_ = false;
        bool cmpDumpedBig40_ = false; // R9-2 cmpfix: first >40% frame, one-shot
        // R9-2 cmpfix: per-compared-frame delta baselines (cumulative counters).
        uint64_t cmpLastGpuPrims_ = 0;
        uint64_t cmpLastSkipEmpty_ = 0;
        bool instSlotWanted_ = false;  // PS2X_DX11_INST_SLOT (default 0)
        bool instSlotActive_ = false;  // wanted && device supports identity VB
        uint64_t tscHz_ = 0;

        uint32_t lastFillWhy_ = FILL_OK;
        uint64_t skipEmpty_ = 0;
        uint64_t fb9Out_ = 0, fb9Empty_ = 0, fb9Degen_ = 0, fb9Bbox_ = 0;
        mutable uint64_t dPushSkip_ = 0, dBindSkip_ = 0, dDynMap_ = 0;
        mutable uint64_t dRunCalls_ = 0, dRunPrims_ = 0;

        // Run-level batch state (valid only while runMode_ is true).
        mutable bool runMode_ = false;
        mutable uint32_t batchFirst_ = 0;
        alignas(64) mutable uint32_t runSlots_[kRunMaxPrims * kPrimStride] = {};
        mutable RunSlotInfo runInfo_[kRunMaxPrims] = {};

        // Map-failure diagnostics and sticky/run-local fallback state.
        mutable uint64_t slotFail_ = 0;        // slotCb Map failures (cumulative)
        mutable bool slotFailLogged_ = false; // first-failure one-shot log
        mutable bool slotCbBroken_ = false;   // sticky: disable run offset forever
        mutable uint64_t dDynMapFail_ = 0;    // primsBuf dynamic Map failures
        mutable bool dynMapFailLogged_ = false;
        mutable bool runSlotFail_ = false;    // per-run: a flush's slot Map failed
        mutable uint32_t runFailFirst_ = 0;   // first slot of the undrawn batch

        // R8-3: skip the slotCb Map when first/probe/inst mode are unchanged.
        // Init cbuffer payload is {0,0,0,0}, so the default path never Maps.
        mutable uint32_t lastSlotBaseWritten_ = 0;
        mutable uint32_t lastProbeWritten_ = 0;
        mutable uint32_t lastInstWritten_ = 0;

        // ---- R8-2 HW_RT M1 (default off; all mutable under m_) ----
        // Eligibility reason codes (also index hwReject_). 0 = eligible.
        enum HwRtReason : uint32_t
        {
            HW_R_OK = 0,
            HW_R_NOT_TRI = 1,     // sprite / unsupported prim type
            HW_R_FBP_PSM = 2,     // M1 only PSMCT32 color target
            HW_R_Z_WRITE = 3,     // depth write/test not in the M1 safe subset
            HW_R_DATE = 4,        // destination alpha test
            HW_R_ABE = 5,         // alpha blending enabled (M1 opaque only)
            HW_R_PABE = 6,        // per-pixel alpha blend / preserve dest alpha
            HW_R_FBA = 7,         // framebuffer alpha write
            HW_R_ATE = 8,         // source alpha test (AFAIL half-update)
            HW_R_FOG = 9,         // fog
            HW_R_DTHE = 10,       // dithering
            HW_R_COLCLAMP = 11,   // color clamp
            HW_R_FBMSK = 12,      // partial framebuffer write mask
            HW_R_TEX_OVERLAP = 13,// sampled texture overlaps dirty HW FB pages
            HW_R_TEX_PSM = 14,    // unsupported texture PSM / CLUT
            HW_R_SCISSOR = 15,    // invalid scissor
            HW_R_DISABLED = 16,   // switch off / resources unavailable
            HW_R_TARGET = 17,     // RTV activation / copy failure
            HW_R_MIXED_STATE = 18,// batch merged differing scissor/FBP (one HW target)
            HW_R_REASON_COUNT = 19
        };
        struct HwBoundCache
        {
            bool valid = false;
            ID3D11PixelShader *ps = nullptr;
            ID3D11BlendState *bs = nullptr;
            ID3D11DepthStencilState *ds = nullptr;
            uint32_t blendFixKey = 0xFFFFFFFFu;
            uint32_t scissor[4] = {};
            bool instSlot = false;
            bool probePixOn = false;
        };
        mutable HwBoundCache hwBound_{};
        bool hwRtWanted_ = true;   // R15 ARCH-FIX: default ON (opt-out with =0)
        bool hwW2_ = true;         // R15 ARCH-FIX: W2 default ON (opt-out with =0)
        bool hwRtReady_ = false;   // resources + HW shaders created
        // Batch 1 (P0-B): per-batch blend key (one HW Draw == one blend state).
        mutable HwBlendKey hwBatchBlend_{};
        // R14 Phase-1: full pipeline key of the pending batch (FBP/ZBP/scissor/
        // blend/depth state/PS variant). First accepted prim stores it; every
        // later prim of the batch must match or the batch falls back to UAV.
        mutable HwPipeKey hwBatchKey_{};
        mutable bool hwRtActive_ = false; // an RTV target is currently bound
        mutable bool hwDirty_ = false;     // RTV has pixels not yet in vram
        mutable PageSet hwOwned_;          // 8KB color pages owned by the RTV
        mutable PageSet hwInitPages_;      // pages already copied vram->RTV
        mutable PageSet hwZWrote_;         // Z pages written through the DSV
        mutable uint32_t hwFbp_ = 0, hwFbw_ = 0, hwFpsm_ = 0; // pending target
        mutable uint32_t hwZbp_ = 0, hwZpsm_ = 0;             // pending Z target
        mutable uint32_t hwBoundFbp_ = 0, hwBoundFbw_ = 0, hwBoundFpsm_ = 0; // active RTV
        mutable uint32_t hwBoundZbp_ = 0, hwBoundZpsm_ = 0;
        mutable int hwScissor_[4] = {0, 0, 2047, 2047};
        // Per-flush eligibility, accumulated from every prim in the batch.
        mutable bool hwBatchOk_ = true;
        mutable uint32_t hwBatchReason_ = HW_R_OK;
        // Fixed-function HW state is global per Draw, so a merged batch may
        // only share one pipeline key (FBP/FBW/FPSM/ZBP/ZPSM/scissor/blend/
        // depth state/PS variant).
        mutable bool hwBatchHasTarget_ = false;
        mutable uint32_t hwBatchFbp_ = 0, hwBatchFbw_ = 0, hwBatchFpsm_ = 0;
        mutable uint32_t hwBatchZbp_ = 0, hwBatchZpsm_ = 0;
        mutable int hwBatchScissor_[4] = {0, 0, 2047, 2047};
        mutable uint8_t hwBatchDepthFunc_ = 0, hwBatchDepthWrite_ = 0, hwBatchVariant_ = 0;
        // Texture pages sampled by pending HW prims (blocks WAR on merge).
        mutable PageSet hwBatchTexReads_;
        // Stats.
        mutable uint64_t hwBatches_ = 0, hwPrims_ = 0, hwDraws_ = 0, hwResolve_ = 0;
        mutable uint64_t hwInitDraws_ = 0, hwResolveDispatches_ = 0;
        mutable uint64_t hwFlushUav_ = 0;
        mutable uint64_t hwReject_[HW_R_REASON_COUNT] = {};

        // ---- R9-1 G1: HW_RT_SURVEY (default off; pure counting, no reject) ----
        // All counters are windowed (reset every surveyEvery_ presents) except
        // the per-frame switch state. Accessed only under m_ (Submit/SubmitRun/
        // Present all hold it).
        bool hwSurvey_ = false;
        uint32_t surveyEvery_ = 60u;
        uint64_t svFramePrims_ = 0;
        uint64_t svFrameSubmit_ = 0;
        // Per-frame event counters for the 4 candidates (w0_m1 + W1/W2/W3).
        // label = HW<->UAV eligibility flip; fbp = HW-HW target base change.
        uint64_t svFrameLabel_[4] = {0, 0, 0, 0};
        uint64_t svFrameFbp_[4] = {0, 0, 0, 0};
        uint64_t svLastLabel_[4] = {0, 0, 0, 0};
        uint64_t svLastTargetKey_[4] = {0, 0, 0, 0};
        bool svHasLastLabel_ = false;
        uint64_t svWinPresents_ = 0;
        uint64_t surveyWinIndex_ = 0;
        uint64_t svWinPrims_ = 0;
        uint64_t svWinSubmit_ = 0;
        uint64_t svWinFillFail_ = 0; // fillPrimFields failures (attempts; replay may repeat)
        uint64_t svWinLabelSum_[4] = {0, 0, 0, 0};
        uint64_t svWinFbpSum_[4] = {0, 0, 0, 0};
        uint64_t svWinTotalSum_[4] = {0, 0, 0, 0}; // label+fbp+frame boundary
        uint64_t svWinTotalMin_[4] = {~0ull, ~0ull, ~0ull, ~0ull};
        uint64_t svWinTotalMax_[4] = {0, 0, 0, 0};
        uint64_t svWinSwRunBnd_[4] = {0, 0, 0, 0};
        // Attribute histograms (window).
        uint64_t svType_[7] = {};
        uint64_t svZte_[2] = {0, 0};
        uint64_t svZtst_[4] = {0, 0, 0, 0};
        uint64_t svZmask_[2] = {0, 0};
        uint64_t svFbpsm_[64] = {};
        uint64_t svZpsm_[64] = {};
        uint64_t svTexpsm_[64] = {};
        uint64_t svZ32Prims_ = 0, svZ32HiNz_ = 0, svZ32HiMax_ = 0;
        uint64_t svZ32HiHist_[256] = {};
        uint64_t svTme_[2] = {0, 0};
        uint64_t svAbe_[2] = {0, 0};
        uint64_t svCsel_[4] = {0, 0, 0, 0};
        uint64_t svFixNz_ = 0, svSrcAgt128_ = 0;
        uint64_t svAlphaKind_[4] = {0, 0, 0, 0};
        uint64_t svAlphaCombo_[256] = {}; // index = a + 4*b + 16*c + 64*d (4x2-bit selectors => 4^4)
        uint64_t svAte_[2] = {0, 0};
        uint64_t svAtst_[8] = {};
        uint64_t svAfail_[4] = {};
        // R9-2 F2: dedicated record-side counters. svAtst7Calls_ counts only
        // surveyRecord() entries whose decoded atst==7; svLastTestRaw_ keeps
        // the last raw TEST register for the window-end invariant diagnostic.
        uint64_t svAtst7Calls_ = 0;
        uint64_t svLastTestRaw_ = 0;
        uint64_t svTexFbOvl_ = 0, svTexZOvl_ = 0, svFbzPageOvl_ = 0;
        uint64_t svFbzSameBase_ = 0;
        uint64_t svDate_ = 0, svPabe_ = 0, svFba_ = 0, svFge_ = 0;
        uint64_t svDthe_ = 0, svColclamp_ = 0, svFbmsk_ = 0;
        // Batch 0 (red line ①): raw 64-bit COLCLAMP audit + ATE=1 ATST split.
        uint64_t svColclampRaw_[3] = {}; // [0]=raw0 [1]=raw1 [2]=other
        uint64_t svColclampRawFirst_ = 0; // first observed raw value not in {0,1}
        uint64_t svAteSplit_[6] = {};    // [0]ALWAYS [1]GEQUAL&AREF0 [2]NEVER&KEEP [3]KEEP-other [4]AFAIL!=KEEP [5]ATE=0
        uint64_t svScissorBad_ = 0, svTexCfgBad_ = 0;
        uint64_t svGeomFail_[5] = {}; // 0 ok, 1 outside, 2 empty, 3 degen, 4 bbox
        // Independent (non-exclusive) reject counters, aligned 1:1 with the
        // candidate whitelist conditions.
        enum SurveyRej : uint32_t
        {
            SR_NOT_TRI = 0,
            SR_FBPSM = 1,
            SR_ZPSM = 2,
            SR_Z32_HIBITS = 3,
            SR_TEX_FB_OVL = 4,
            SR_TEX_Z_OVL = 5,
            SR_TEX_CFG = 6,
            SR_ATST_AFAIL = 7,
            SR_ABE = 8,
            SR_DATE = 9,
            SR_PABE = 10,
            SR_FBA = 11,
            SR_FGE = 12,
            SR_DTHE = 13,
            SR_COLCLAMP = 14,
            SR_FBMSK = 15,
            SR_SCISSOR = 16,
            SR_GEOM = 17,
            SR_BLEND_OTHER = 18,
            SR_COUNT = 19
        };
        uint64_t svRej_[SR_COUNT] = {};
        // Cumulative funnel: step k = prims passing steps 0..k.
        uint64_t svFunnel_[10] = {};
        uint64_t svW0Ok_ = 0, svW1Ok_ = 0, svW2Ok_ = 0, svW3Ok_ = 0;

        // ---- R12: state-segment census (windowed; rides hwSurvey_) ----
        // [0] = segA StrictState, [1] = segB PipelineOnly. Segment tails are
        // closed in surveyEndFrame with SEG_ATTR_FRAME (a present flushes).
        SegSnap svSegPrev_{};
        bool svSegHasPrev_ = false;
        uint32_t svSegLen_[2] = {0, 0};
        uint8_t svSegLabel_[2] = {0, 0};
        uint64_t svSegCount_[2] = {0, 0};
        uint64_t svSegHwCount_[2] = {0, 0};
        uint64_t svSegUavCount_[2] = {0, 0};
        uint64_t svSegHwPrims_[2] = {0, 0};
        uint64_t svSegHwMaxLen_[2] = {0, 0};
        uint64_t svSegHwHist_[2][kSegBuckets] = {};
        uint64_t svSegAttr_[2][SEG_ATTR_COUNT] = {};
        // Early-Z availability among W2 prims (window).
        uint64_t svEzW2_ = 0, svEzAte0_ = 0, svEzAlways_ = 0, svEzGeAr0_ = 0;
        uint64_t svEzDiscard_ = 0;

        // ---- R13 Phase-0: non-W2 attribution (windowed; rides hwSurvey_) ----
        // Every prim with label[2]==0 lands in exactly one first-fail bucket,
        // checked in the same term order as surveyW2(). NW_ATST (the ATST/AFAIL
        // rule) additionally fills a (atst==NEVER vs other) x (AFAIL 1..3)
        // crosstab: the "ATST==NEVER + AFAIL write-mask" class (PS2 masked
        // draw: FB_ONLY / ZB_ONLY / RGB_ONLY) is the candidate to absorb into
        // HW_RT because ATST==NEVER needs no per-pixel discard at all.
        enum NonW2Bad : uint32_t
        {
            NW_NOT_TRI = 0, NW_FBPSM, NW_ZPSM, NW_Z32HI, NW_TEXFB, NW_TEXZ,
            NW_TEXCFG, NW_ATST, NW_ALPHA, NW_DATE, NW_PABE, NW_FBA, NW_DTHE,
            NW_FBMSK, NW_SCISSOR, NW_COUNT
        };
        uint64_t svNonW2_[NW_COUNT] = {};
        uint64_t svNonW2Total_ = 0;
        uint64_t svAtstFail_[2][3] = {}; // [0]=atst==NEVER [1]=other; [][0]=FB_ONLY(1) [][1]=ZB_ONLY(2) [][2]=RGB_ONLY(3)

        // ---- R9-2 G1: UPD_DIAG QPC decomposition (default off) ----
        // mutable: uploadRunSlots/updateSlotBase/flushPending are const.
        bool updDiag_ = false;
        uint32_t updEvery_ = 60u;
        LONGLONG qpcFreq_ = 0;
        mutable uint64_t updWinFrames_ = 0;
        mutable uint64_t updWinRunUs_ = 0, updWinSlotUs_ = 0;
        mutable uint64_t updWinLegacyUs_ = 0, updWinFlushUs_ = 0;
        mutable uint64_t updWinBytes_ = 0, updWinLegacyUploads_ = 0;
        mutable uint64_t updWinSlotMaps_ = 0, updWinSlotHits_ = 0;
        mutable uint64_t updLastRunCalls_ = 0, updLastRunPrims_ = 0;
        mutable uint64_t updLastDynMapFail_ = 0, updLastSlotFail_ = 0;

        // Stats interval-rate bookkeeping.
        mutable uint64_t lastDumpTsc_ = 0;
        mutable uint64_t lastCyc_[4] = {0, 0, 0, 0};
        mutable bool hasLastDump_ = false;
        mutable uint32_t lastCallNo_ = 0;
        mutable uint32_t lastEmpty_ = 0;

        // ---- R8-1: PERF_PROBE / frame / prim / covered diagnostics ----
        // All default off; when off the hot path only evaluates the bools in
        // notePrimFrame/finalizeFrame and the cbuffer keeps g_probeMode=0.
        uint32_t probeMode_ = 0;          // 0 normal, 1 strip PS/VS, 2 skip Draw
        bool probeEnvSet_ = false;        // PS2X_DX11_PERF_PROBE explicitly set
        bool probeTimingOn_ = false;      // print [dx11:probe] (explicit 0/1/2)
        bool frameDiag_ = false;          // PS2X_DX11_FRAME_DIAG
        bool primDiag_ = false;           // PS2X_DX11_PRIM_DIAG
        bool coverPx_ = false;            // PS2X_DX11_COVERED_PX
        bool frameTimingOn_ = false;      // frameDiag_ || probeTimingOn_
        uint64_t coveredPx_ = 0;          // CPU top-left geometric coverage
        mutable uint64_t probeDrawsSkipped_ = 0; // mode 2: Draw calls skipped

        // Per-present frame accounting (reset at each Present).
        uint64_t frameSubmitPrims_ = 0;   // prims entering Submit/SubmitRun
        uint64_t frameFillPrims_ = 0;     // prims reaching fillPrimFields
        uint64_t prevFPrims_ = 0, prevFDraws_ = 0, prevFArea_ = 0;
        uint64_t prevFCov_ = 0, prevFUpd_ = 0, prevFDrawCyc_ = 0, prevFKicks_ = 0;
        bool hasPrevFrameSnap_ = false;
        uint64_t winPresents_ = 0, winPrims_ = 0, winDraws_ = 0;
        uint64_t winArea_ = 0, winCov_ = 0, winKicks_ = 0;
        // R8-3: window sum of adjacent-frame first-64 per-prim multiset hits.
        uint64_t winF64PrimHit_ = 0, winF64PrimTot_ = 0;

        // Probe QPC frame-time accumulators.
        uint64_t probeFrames_ = 0;
        double probeFrameMsSum_ = 0.0, probeFrameMsMax_ = 0.0;
        uint64_t probeWinFrames_ = 0;
        double probeWinMsSum_ = 0.0;
        LARGE_INTEGER lastPresentQpc_{};
        bool hasLastPresentQpc_ = false;

        // First-64-prim hash ring (last 10 presents) and PRIM_DIAG data.
        std::deque<uint64_t> first64Ring_;
        uint64_t first64Hash_ = 0;
        uint32_t first64Count_ = 0;
        // R8-3/Critic: per-prim hashes of the first 64 prims, kept for the
        // adjacent-frame multiset overlap (the aggregate first64Hash_ alone
        // only proves the whole checksum is equal, not per-prim repetition).
        std::vector<uint64_t> first64Cur_, first64Prev_;
        std::vector<uint64_t> framePrimHashes_, prevPrimHashes_;
        std::unordered_map<uint64_t, uint64_t> frameTop3_;

        // ------------------------------------------------ R8-1 diagnostics
        // FNV-1a 64-bit over the float/double position bytes (x,y,z) of one
        // prim's vertices. Deterministic; struct padding is never hashed.
        static uint64_t hashPrimVerts(const GSVertex *verts, uint32_t vertexCount)
        {
            uint64_t h = 1469598103934665603ull;
            const auto mix = [&](const void *p, size_t n) {
                const unsigned char *b = static_cast<const unsigned char *>(p);
                for (size_t i = 0; i < n; ++i)
                {
                    h ^= b[i];
                    h *= 1099511628211ull;
                }
            };
            const uint32_t n = std::min<uint32_t>(vertexCount, 3u);
            for (uint32_t i = 0; i < n; ++i)
            {
                mix(&verts[i].x, sizeof(verts[i].x));
                mix(&verts[i].y, sizeof(verts[i].y));
                mix(&verts[i].z, sizeof(verts[i].z));
            }
            return h;
        }

        // Per-prim hook from fillPrimFields (called for every GPU candidate,
        // including fills that later fail). No-op unless a diag switch is on.
        void notePrimFrame(const GSDrawState &st, const GSVertex *verts,
                           uint32_t vertexCount, bool sprite)
        {
            (void)sprite;
            if (!frameDiag_ && !primDiag_)
                return;
            ++frameFillPrims_;
            const uint64_t h = hashPrimVerts(verts, vertexCount);
            if (primDiag_)
            {
                framePrimHashes_.push_back(h);
                const GSContext &ctx = st.context;
                const uint32_t type = static_cast<uint32_t>(st.prim.type);
                // Coarsest feasible key: (primType, fbp, zbp, tbp0). Raw GS
                // block indices (4MB VRAM => <=16383 blocks), packed in 56b.
                const uint64_t key =
                    (static_cast<uint64_t>(type) & 0xFFull) |
                    ((static_cast<uint64_t>(ctx.frame.fbp) & 0xFFFFull) << 8) |
                    ((static_cast<uint64_t>(ctx.zbuf.zbp) & 0xFFFFull) << 24) |
                    ((static_cast<uint64_t>(ctx.tex0.tbp0) & 0xFFFFull) << 40);
                ++frameTop3_[key];
            }
            if (frameDiag_ && first64Count_ < 64u)
            {
                // Order-sensitive running FNV of the first 64 prims.
                const unsigned char *b = reinterpret_cast<const unsigned char *>(&h);
                for (size_t i = 0; i < sizeof(h); ++i)
                {
                    first64Hash_ ^= b[i];
                    first64Hash_ *= 1099511628211ull;
                }
                // R8-3/Critic: keep the per-prim hash too, so the adjacent
                // frame overlap is a real multiset intersection rather than
                // "the whole 64-prim aggregate checksum happened to be equal".
                first64Cur_.push_back(h);
                ++first64Count_;
            }
        }

        // CPU top-left geometric coverage estimate for a triangle. Pixel
        // centers are tested over the scissor-clamped integer bbox; the
        // top/left edge tie-break includes boundary pixels only for top/left
        // edges. This is PRE-TEST coverage: it ignores Z, alpha test, ATST,
        // FBMSK and depth writes, so it is an upper bound on pixels the PS
        // would actually write (and differs from the PS by boundary pixels).
        uint64_t estimateTriCoveredPx(float ax, float ay, float bx, float by,
                                      float cx, float cy, int x0, int x1,
                                      int y0, int y1) const
        {
            const double area2 =
                static_cast<double>(bx - ax) * (cy - ay) -
                static_cast<double>(by - ay) * (cx - ax);
            if (std::fabs(area2) < 1e-9)
                return 0;
            const int sgn = area2 > 0.0 ? 1 : -1;
            const auto isTopLeft = [](float ex0, float ey0, float ex1, float ey1) {
                const float dx = ex1 - ex0;
                const float dy = ey1 - ey0;
                // GS y-down: upward edge, or horizontal edge directed L->R.
                return (dy < 0.0f) || (dy == 0.0f && dx > 0.0f);
            };
            const bool tl0 = isTopLeft(ax, ay, bx, by);
            const bool tl1 = isTopLeft(bx, by, cx, cy);
            const bool tl2 = isTopLeft(cx, cy, ax, ay);
            uint64_t covered = 0;
            for (int y = y0; y <= y1; ++y)
            {
                const double py = static_cast<double>(y) + 0.5;
                for (int x = x0; x <= x1; ++x)
                {
                    const double px = static_cast<double>(x) + 0.5;
                    double e0 = (static_cast<double>(bx) - ax) * (py - ay) -
                                (static_cast<double>(by) - ay) * (px - ax);
                    double e1 = (static_cast<double>(cx) - bx) * (py - by) -
                                (static_cast<double>(cy) - by) * (px - bx);
                    double e2 = (static_cast<double>(ax) - cx) * (py - cy) -
                                (static_cast<double>(ay) - cy) * (px - cx);
                    e0 *= sgn;
                    e1 *= sgn;
                    e2 *= sgn;
                    const bool in0 = (e0 > 0.0) || (e0 == 0.0 && tl0);
                    const bool in1 = (e1 > 0.0) || (e1 == 0.0 && tl1);
                    const bool in2 = (e2 > 0.0) || (e2 == 0.0 && tl2);
                    if (in0 && in1 && in2)
                        ++covered;
                }
            }
            return covered;
        }

        // Per-present finalization: deltas, probe timing, spike snapshot,
        // first-64 hash ring, PRIM_DIAG Top-3 / adjacent-frame hash overlap.
        void finalizeFrame(uint32_t callNo, double frameWallMs, double presentMs,
                           double pullMs)
        {
            if (!frameTimingOn_ && !primDiag_)
                return;

            const uint64_t nowPrims = gpuPrims_;
            const uint64_t nowDraws = gpuBatches_;
            const uint64_t nowArea = dArea_;
            const uint64_t nowCov = coveredPx_;
            const uint64_t nowUpd = dCycUpd_;
            const uint64_t nowDrawCyc = dCycDraw_;
            const uint64_t nowKicks = g_gsFrameKicks.load(std::memory_order_relaxed);

            uint64_t dPrims = 0, dDraws = 0, dArea = 0, dCov = 0;
            uint64_t dUpdCyc = 0, dDrawCyc = 0, dKicks = 0;
            if (hasPrevFrameSnap_)
            {
                dPrims = nowPrims - prevFPrims_;
                dDraws = nowDraws - prevFDraws_;
                dArea = nowArea - prevFArea_;
                dCov = nowCov - prevFCov_;
                dUpdCyc = nowUpd - prevFUpd_;
                dDrawCyc = nowDrawCyc - prevFDrawCyc_;
                dKicks = nowKicks - prevFKicks_;
            }
            prevFPrims_ = nowPrims;
            prevFDraws_ = nowDraws;
            prevFArea_ = nowArea;
            prevFCov_ = nowCov;
            prevFUpd_ = nowUpd;
            prevFDrawCyc_ = nowDrawCyc;
            prevFKicks_ = nowKicks;
            hasPrevFrameSnap_ = true;

            if (probeTimingOn_ && frameWallMs > 0.0)
            {
                ++probeFrames_;
                probeFrameMsSum_ += frameWallMs;
                if (frameWallMs > probeFrameMsMax_)
                    probeFrameMsMax_ = frameWallMs;
                ++probeWinFrames_;
                probeWinMsSum_ += frameWallMs;
            }

            if (frameDiag_ && frameWallMs > 500.0)
            {
                const double updMs = tscHz_ ? static_cast<double>(dUpdCyc) * 1000.0 /
                                                  static_cast<double>(tscHz_)
                                            : 0.0;
                const double drawMs = tscHz_ ? static_cast<double>(dDrawCyc) * 1000.0 /
                                                   static_cast<double>(tscHz_)
                                             : 0.0;
                ps2xSafeLog(
                    "[dx11:spike] present=%u frameMs=%.1f presentMs=%.1f pullMs=%.1f "
                    "submitPrims=%llu fillPrims=%llu prims=%llu draws=%llu "
                    "area=%llu coveredPx=%llu updMs=%.1f drawMs=%.1f kicks=%llu\n",
                    callNo, frameWallMs, presentMs, pullMs,
                    static_cast<unsigned long long>(frameSubmitPrims_),
                    static_cast<unsigned long long>(frameFillPrims_),
                    static_cast<unsigned long long>(dPrims),
                    static_cast<unsigned long long>(dDraws),
                    static_cast<unsigned long long>(dArea),
                    static_cast<unsigned long long>(dCov),
                    updMs, drawMs,
                    static_cast<unsigned long long>(dKicks));
            }

            if (frameDiag_)
            {
                ++winPresents_;
                winPrims_ += dPrims;
                winDraws_ += dDraws;
                winArea_ += dArea;
                winCov_ += dCov;
                winKicks_ += dKicks;
                first64Ring_.push_back(first64Count_ > 0u ? first64Hash_ : 0ull);
                if (first64Ring_.size() > 10u)
                    first64Ring_.pop_front();

                // R8-3/Critic: TRUE per-prim adjacent-frame overlap. Multiset
                // intersection of the current and previous frame's first-64
                // per-prim vertex hashes (order-insensitive). The aggregate
                // first64Hash_ equality below only proves the whole ordered
                // checksum matched, which is a weaker/different signal.
                if (!first64Cur_.empty() && !first64Prev_.empty())
                {
                    std::vector<uint64_t> a = first64Cur_;
                    std::vector<uint64_t> b = first64Prev_;
                    std::sort(a.begin(), a.end());
                    std::sort(b.begin(), b.end());
                    uint64_t hit = 0;
                    size_t ia = 0, ib = 0;
                    while (ia < a.size() && ib < b.size())
                    {
                        if (a[ia] == b[ib]) { ++hit; ++ia; ++ib; }
                        else if (a[ia] < b[ib]) { ++ia; }
                        else { ++ib; }
                    }
                    winF64PrimHit_ += hit;
                    winF64PrimTot_ += static_cast<uint64_t>(first64Cur_.size());
                }
                first64Prev_ = first64Cur_;
                first64Cur_.clear();

                if ((callNo % statEvery_) == 0u)
                {
                    const double n = static_cast<double>(winPresents_);
                    // NOTE: eqPairs counts adjacent frames whose ORDERED
                    // first-64 aggregate FNV checksum is identical; it is NOT
                    // a per-prim duplicate rate. The true per-prim multiset
                    // overlap is first64PrimOverlap below.
                    uint64_t eqPairs = 0, adjPairs = 0;
                    for (size_t i = 1; i < first64Ring_.size(); ++i)
                    {
                        ++adjPairs;
                        if (first64Ring_[i] == first64Ring_[i - 1])
                            ++eqPairs;
                    }
                    const double repeatPct = adjPairs
                        ? 100.0 * static_cast<double>(eqPairs) / static_cast<double>(adjPairs)
                        : 0.0;
                    const double primOverlapPct = winF64PrimTot_
                        ? 100.0 * static_cast<double>(winF64PrimHit_) /
                              static_cast<double>(winF64PrimTot_)
                        : 0.0;
                    ps2xSafeLog(
                        "[dx11:present] present=%u winPresents=%llu "
                        "avgPrims=%.1f avgDraws=%.1f avgCoveredPx=%.1f avgArea=%.1f "
                        "kicksPerPresent=%.2f lastPrims=%llu lastDraws=%llu "
                        "lastCoveredPx=%llu lastArea=%llu lastKicks=%llu "
                        "hash10Repeat=%llu/%llu(%.1f%%) "
                        "first64PrimOverlap=%llu/%llu(%.1f%%) hash10=%016llx\n",
                        callNo,
                        static_cast<unsigned long long>(winPresents_),
                        n ? static_cast<double>(winPrims_) / n : 0.0,
                        n ? static_cast<double>(winDraws_) / n : 0.0,
                        n ? static_cast<double>(winCov_) / n : 0.0,
                        n ? static_cast<double>(winArea_) / n : 0.0,
                        n ? static_cast<double>(winKicks_) / n : 0.0,
                        static_cast<unsigned long long>(dPrims),
                        static_cast<unsigned long long>(dDraws),
                        static_cast<unsigned long long>(dCov),
                        static_cast<unsigned long long>(dArea),
                        static_cast<unsigned long long>(dKicks),
                        static_cast<unsigned long long>(eqPairs),
                        static_cast<unsigned long long>(adjPairs),
                        repeatPct,
                        static_cast<unsigned long long>(winF64PrimHit_),
                        static_cast<unsigned long long>(winF64PrimTot_),
                        primOverlapPct,
                        static_cast<unsigned long long>(
                            first64Ring_.empty() ? 0ull : first64Ring_.back()));
                    winPresents_ = 0;
                    winPrims_ = winDraws_ = winArea_ = winCov_ = winKicks_ = 0;
                    winF64PrimHit_ = 0;
                    winF64PrimTot_ = 0;
                }
            }

            if (probeTimingOn_ && (callNo % statEvery_) == 0u)
            {
                const double avgAll = probeFrames_
                    ? probeFrameMsSum_ / static_cast<double>(probeFrames_)
                    : 0.0;
                const double avgWin = probeWinFrames_
                    ? probeWinMsSum_ / static_cast<double>(probeWinFrames_)
                    : 0.0;
                ps2xSafeLog(
                    "[dx11:probe] mode=%u frames=%llu avgFrameMs=%.3f maxFrameMs=%.3f "
                    "winFrames=%llu winAvgFrameMs=%.3f skippedDraws=%llu\n",
                    probeMode_,
                    static_cast<unsigned long long>(probeFrames_),
                    avgAll, probeFrameMsMax_,
                    static_cast<unsigned long long>(probeWinFrames_),
                    avgWin,
                    static_cast<unsigned long long>(probeDrawsSkipped_));
                probeWinFrames_ = 0;
                probeWinMsSum_ = 0.0;
            }

            if (primDiag_ && (callNo % 60u) == 0u)
            {
                // Adjacent-frame vertex-hash multiset intersection (counts
                // duplicate hashes with multiplicity).
                uint64_t match = 0;
                if (!framePrimHashes_.empty() && !prevPrimHashes_.empty())
                {
                    std::vector<uint64_t> a = framePrimHashes_;
                    std::vector<uint64_t> b = prevPrimHashes_;
                    std::sort(a.begin(), a.end());
                    std::sort(b.begin(), b.end());
                    size_t i = 0, j = 0;
                    while (i < a.size() && j < b.size())
                    {
                        if (a[i] == b[j])
                        {
                            ++match;
                            ++i;
                            ++j;
                        }
                        else if (a[i] < b[j])
                            ++i;
                        else
                            ++j;
                    }
                }
                const uint64_t curN = static_cast<uint64_t>(framePrimHashes_.size());
                const double pct = curN
                    ? 100.0 * static_cast<double>(match) / static_cast<double>(curN)
                    : 0.0;

                std::vector<std::pair<uint64_t, uint64_t>> top;
                top.reserve(frameTop3_.size());
                for (const auto &kv : frameTop3_)
                    top.emplace_back(kv.first, kv.second);
                std::sort(top.begin(), top.end(),
                          [](const auto &x, const auto &y) { return x.second > y.second; });
                char topBuf[512];
                int off = 0;
                off += std::snprintf(topBuf + off, sizeof(topBuf) - static_cast<size_t>(off), "[");
                for (size_t k = 0; k < top.size() && k < 3u &&
                                 off < static_cast<int>(sizeof(topBuf)) - 2;
                     ++k)
                {
                    const uint64_t key = top[k].first;
                    const uint32_t ty = static_cast<uint32_t>(key & 0xFFull);
                    const uint32_t fbp = static_cast<uint32_t>((key >> 8) & 0xFFFFull);
                    const uint32_t zbp = static_cast<uint32_t>((key >> 24) & 0xFFFFull);
                    const uint32_t tbp = static_cast<uint32_t>((key >> 40) & 0xFFFFull);
                    off += std::snprintf(
                        topBuf + off, sizeof(topBuf) - static_cast<size_t>(off),
                        "%st=%u fbp=%u zbp=%u tbp=%u n=%llu",
                        k ? ", " : "", ty, fbp, zbp, tbp,
                        static_cast<unsigned long long>(top[k].second));
                }
                if (off < static_cast<int>(sizeof(topBuf)) - 1)
                    topBuf[off++] = ']';
                topBuf[std::min<int>(off, static_cast<int>(sizeof(topBuf)) - 1)] = '\0';

                ps2xSafeLog(
                    "[dx11:primdiag] present=%u submitPrims=%llu fillPrims=%llu "
                    "gpuDraws=%llu area=%llu coveredPx=%llu vfuncCalls=NA "
                    "top3=%s vertHashMatch=%llu/%llu repeatPct=%.1f\n",
                    callNo,
                    static_cast<unsigned long long>(frameSubmitPrims_),
                    static_cast<unsigned long long>(frameFillPrims_),
                    static_cast<unsigned long long>(dDraws),
                    static_cast<unsigned long long>(dArea),
                    static_cast<unsigned long long>(dCov),
                    topBuf,
                    static_cast<unsigned long long>(match),
                    static_cast<unsigned long long>(curN),
                    pct);
            }

            if (primDiag_)
            {
                prevPrimHashes_.swap(framePrimHashes_);
                framePrimHashes_.clear();
                frameTop3_.clear();
            }
            frameSubmitPrims_ = 0;
            frameFillPrims_ = 0;
            first64Hash_ = 0;
            first64Count_ = 0;
            first64Cur_.clear(); // prev persists for the next adjacent pair
        }

        // ============================================================
        // R9-1 G1: HW_RT_SURVEY (pure observation; default off)
        // ============================================================
        void surveyAddSubmit(uint64_t n)
        {
            if (!hwSurvey_)
                return;
            svFrameSubmit_ += n;
            svWinSubmit_ += n;
        }

        // R12: close one state segment into the [w] stats (w=0 segA
        // StrictState, w=1 segB PipelineOnly).
        void surveySegClose(uint32_t w, uint32_t len, uint8_t label, uint8_t attr)
        {
            ++svSegCount_[w];
            ++svSegAttr_[w][attr];
            if (label)
            {
                ++svSegHwCount_[w];
                svSegHwPrims_[w] += len;
                if (len > svSegHwMaxLen_[w])
                    svSegHwMaxLen_[w] = len;
                ++svSegHwHist_[w][surveySegBucket(len)];
            }
            else
            {
                ++svSegUavCount_[w];
            }
        }

        // len: 1, 2, 3-4, 5-8, 9-16, 17-32, 33-64, 65-128, 129-256, 257-512,
        // 513-1024, 1025+ (12 buckets).
        static uint32_t surveySegBucket(uint32_t len)
        {
            if (len <= 1u) return 0u;
            if (len == 2u) return 1u;
            if (len <= 4u) return 2u;
            if (len <= 8u) return 3u;
            if (len <= 16u) return 4u;
            if (len <= 32u) return 5u;
            if (len <= 64u) return 6u;
            if (len <= 128u) return 7u;
            if (len <= 256u) return 8u;
            if (len <= 512u) return 9u;
            if (len <= 1024u) return 10u;
            return 11u;
        }

        void surveyRecord(const GSDrawState &st, const GSVertex *verts, uint32_t vc,
                          bool runBoundary)
        {
            if (!hwSurvey_)
                return;
            SurveyFeat f;
            surveyComputeFeat(st, verts, vc, f);

            ++svFramePrims_;
            ++svWinPrims_;

            ++svType_[f.type];
            ++svZte_[f.zte];
            ++svZtst_[f.ztst];
            ++svZmask_[f.zmask];
            ++svFbpsm_[f.fbpsm & 63u];
            ++svZpsm_[f.zpsm & 63u];
            if (f.tme)
            {
                ++svTme_[1];
                ++svTexpsm_[f.texpsm & 63u];
            }
            else
            {
                ++svTme_[0];
            }
            if (f.zpsm == 48u)
            {
                ++svZ32Prims_;
                if (f.z32hi)
                {
                    ++svZ32HiNz_;
                    ++svZ32HiHist_[f.z32hiByte];
                    if (f.z32hiByte > svZ32HiMax_)
                        svZ32HiMax_ = f.z32hiByte;
                }
            }
            ++svAbe_[f.abe];
            ++svCsel_[f.alphaC];
            if (f.fixNz)
                ++svFixNz_;
            if (f.srcAgt128)
                ++svSrcAgt128_;
            ++svAlphaKind_[f.alphaKind];
            ++svAlphaCombo_[f.alphaA + 4u * f.alphaB + 16u * f.alphaC + 64u * f.alphaD];
            ++svAte_[f.ate];
            ++svAtst_[f.atst];
            ++svAfail_[f.afail];
            if (f.atst == 7u)
                ++svAtst7Calls_;
            svLastTestRaw_ = st.context.test;
            if (f.texFbOvl)
                ++svTexFbOvl_;
            if (f.texZOvl)
                ++svTexZOvl_;
            if (f.fbzPageOvl)
                ++svFbzPageOvl_;
            if (f.fbzSameBase)
                ++svFbzSameBase_;
            if (f.date) ++svDate_;
            if (f.pabe) ++svPabe_;
            if (f.fba) ++svFba_;
            if (f.fge) ++svFge_;
            if (f.dthe) ++svDthe_;
            if (f.colclamp) ++svColclamp_;
            if (f.fbmsk) ++svFbmsk_;
            if (f.scissorBad) ++svScissorBad_;
            if (f.texCfgBad) ++svTexCfgBad_;
            ++svGeomFail_[f.geomFail];

            // Batch 0 (red line ①): raw 64-bit COLCLAMP audit — is the frontend
            // really writing 0x1 (CLAMP) or stray high bits? (gs_frontend.cpp:7269
            // stores the raw register value into GSDrawState::colclamp.)
            {
                const uint64_t cc = st.colclamp;
                if (cc == 0ull)
                    ++svColclampRaw_[0];
                else if (cc == 1ull)
                    ++svColclampRaw_[1];
                else
                {
                    ++svColclampRaw_[2];
                    if (svColclampRawFirst_ == 0ull)
                        svColclampRawFirst_ = cc;
                }
            }
            // Batch 0: ATE=1 ATST/AFAIL split (which ATE prims are "always pass"
            // and thus safe for the W2 hardware path without alpha discard).
            if (f.ate == 0u)
                ++svAteSplit_[5];
            else if (f.atst == 1u)
                ++svAteSplit_[0]; // ALWAYS
            else if (f.atst == 5u && ((st.context.test >> 4) & 0xFFu) == 0u)
                ++svAteSplit_[1]; // GEQUAL && AREF==0
            else if (f.atst == 0u && f.afail == 0u)
                ++svAteSplit_[2]; // NEVER && AFAIL=KEEP -> CPU discard
            else if (f.afail == 0u)
                ++svAteSplit_[3]; // ATE=1 KEEP ordered compare
            else
                ++svAteSplit_[4]; // ATE=1 AFAIL!=KEEP

            // Independent (non-exclusive) raw dimension counters. G1.5 note:
            // SR_FGE/SR_COLCLAMP still count the legacy M1 exclusion dimensions
            // (w0_m1 still rejects FGE/COLCLAMP), but W1/W2/W3 release them via
            // surveySafety. SR_ABE/SR_BLEND_OTHER are raw alpha dimensions: W2
            // accepts ABE=1 with alphaKind==1, so a nonzero SR_ABE does NOT mean
            // W2 rejects that prim. These counters are diagnostic only and are
            // not the W2 whitelist predicate.
            if (!f.tri) ++svRej_[SR_NOT_TRI];
            if (f.fbpsm != 0u) ++svRej_[SR_FBPSM];
            if (f.zpsm != 48u && f.zpsm != 49u) ++svRej_[SR_ZPSM];
            if (f.z32hi) ++svRej_[SR_Z32_HIBITS];
            if (f.texFbOvl) ++svRej_[SR_TEX_FB_OVL];
            if (f.texZOvl) ++svRej_[SR_TEX_Z_OVL];
            if (f.texCfgBad) ++svRej_[SR_TEX_CFG];
            if (!surveyAtstRule(f, false)) ++svRej_[SR_ATST_AFAIL];
            if (f.abe) ++svRej_[SR_ABE];
            if (f.date) ++svRej_[SR_DATE];
            if (f.pabe) ++svRej_[SR_PABE];
            if (f.fba) ++svRej_[SR_FBA];
            if (f.fge) ++svRej_[SR_FGE];
            if (f.dthe) ++svRej_[SR_DTHE];
            if (f.colclamp) ++svRej_[SR_COLCLAMP];
            if (f.fbmsk) ++svRej_[SR_FBMSK];
            if (f.scissorBad) ++svRej_[SR_SCISSOR];
            if (f.geomFail) ++svRej_[SR_GEOM];
            if (f.abe && f.alphaKind == 3u) ++svRej_[SR_BLEND_OTHER];

            // Cumulative coverage funnel (sequential, order fixed for B5).
            // G1.5: step9 "safety" no longer excludes fge/colclamp (released in
            // surveySafety); it still excludes date/pabe/fba/dthe/fbmsk/
            // scissorBad/texCfgBad. step8 stays ABE=0 (W1 strict subset).
            const bool s1 = f.tri != 0;
            const bool s2 = s1 && f.fbpsm == 0u;
            const bool s3 = s2 && (f.zpsm == 48u || f.zpsm == 49u);
            const bool s4 = s3 && !f.z32hi;
            const bool s5 = s4 && !f.texFbOvl && !f.texZOvl;
            const bool s6 = s5 && !f.texCfgBad;
            const bool s7 = s6 && surveyAtstRule(f, false);
            const bool s8 = s7 && f.abe == 0u;
            const bool s9 = s8 && surveySafety(f);
            const bool pass[10] = {true, s1, s2, s3, s4, s5, s6, s7, s8, s9};
            for (uint32_t k = 0; k < 10u; ++k)
                if (pass[k])
                    ++svFunnel_[k];

            // Candidate whitelist labels + commit-order switch counting.
            // w0_m1 = current M1 hwEvaluate replica (NOT an M2 proposal);
            // W1/W2/W3 = M2 candidate whitelists (do not claim M1 approval).
            const uint8_t label[4] = {
                surveyW0M1(f) ? 1u : 0u,
                surveyW1(f) ? 1u : 0u,
                surveyW2(f) ? 1u : 0u,
                surveyW3(f) ? 1u : 0u};
            if (label[0]) ++svW0Ok_;
            if (label[1]) ++svW1Ok_;
            if (label[2]) ++svW2Ok_;
            if (label[3]) ++svW3Ok_;
            if (svHasLastLabel_)
            {
                for (uint32_t w = 0; w < 4u; ++w)
                {
                    if (label[w] != svLastLabel_[w])
                    {
                        ++svFrameLabel_[w];
                        if (runBoundary)
                            ++svWinSwRunBnd_[w];
                    }
                    // HW->HW target-base switch (FBP/FBW/ZBP/PSM change).
                    // HW<->UAV changes are already counted as label flips, so
                    // this term only covers same-path target changes.
                    if (label[w] && svLastLabel_[w] &&
                        f.targetKey != svLastTargetKey_[w])
                    {
                        ++svFrameFbp_[w];
                    }
                }
            }
            for (uint32_t w = 0; w < 4u; ++w)
            {
                svLastLabel_[w] = label[w];
                svLastTargetKey_[w] = f.targetKey;
            }
            svHasLastLabel_ = true;

            // R13 Phase-0: non-W2 first-fail attribution + (atst,afail)
            // crosstab. Same term order as surveyW2() (else-if chain), so the
            // buckets partition the non-W2 prims exactly.
            if (!label[2])
            {
                ++svNonW2Total_;
                if (!f.tri) ++svNonW2_[NW_NOT_TRI];
                else if (f.fbpsm != 0u) ++svNonW2_[NW_FBPSM];
                else if (f.zpsm != 48u && f.zpsm != 49u) ++svNonW2_[NW_ZPSM];
                else if (f.z32hi) ++svNonW2_[NW_Z32HI];
                else if (f.texFbOvl) ++svNonW2_[NW_TEXFB];
                else if (f.texZOvl) ++svNonW2_[NW_TEXZ];
                else if (f.texCfgBad) ++svNonW2_[NW_TEXCFG];
                else if (!surveyAtstRule(f, false))
                {
                    ++svNonW2_[NW_ATST];
                    const uint32_t ai = (f.afail >= 1u && f.afail <= 3u)
                        ? f.afail - 1u : 0u;
                    ++svAtstFail_[(f.atst == 0u) ? 0 : 1][ai];
                }
                else if (!(f.abe == 0u || f.alphaKind == 1u)) ++svNonW2_[NW_ALPHA];
                else if (f.date) ++svNonW2_[NW_DATE];
                else if (f.pabe) ++svNonW2_[NW_PABE];
                else if (f.fba) ++svNonW2_[NW_FBA];
                else if (f.dthe) ++svNonW2_[NW_DTHE];
                else if (f.fbmsk) ++svNonW2_[NW_FBMSK];
                else if (f.scissorBad) ++svNonW2_[NW_SCISSOR];
            }

            // R12: state-segment census + Early-Z availability (W2 label).
            // Stream order: close/reopen each key on its first differing
            // field; the segment tail is closed in surveyEndFrame.
            {
                const SegSnap cur = surveyMakeSegSnap(st, f, label[2]);
                if (!svSegHasPrev_)
                {
                    svSegLen_[0] = svSegLen_[1] = 0;
                    svSegLabel_[0] = svSegLabel_[1] = 0;
                    svSegHasPrev_ = true;
                }
                else
                {
                    const uint8_t dA = surveySegDiffA(svSegPrev_, cur);
                    if (dA != SEG_ATTR_COUNT)
                    {
                        surveySegClose(0u, svSegLen_[0], svSegLabel_[0], dA);
                        svSegLen_[0] = 0;
                    }
                    const uint8_t dB = surveySegDiffB(svSegPrev_, cur);
                    if (dB != SEG_ATTR_COUNT)
                    {
                        surveySegClose(1u, svSegLen_[1], svSegLabel_[1], dB);
                        svSegLen_[1] = 0;
                    }
                }
                if (svSegLen_[0] == 0)
                    svSegLabel_[0] = static_cast<uint8_t>(cur.uav);
                ++svSegLen_[0];
                if (svSegLen_[1] == 0)
                    svSegLabel_[1] = static_cast<uint8_t>(cur.uav);
                ++svSegLen_[1];
                svSegPrev_ = cur;

                if (label[2])
                {
                    ++svEzW2_;
                    if (f.ate == 0u)
                        ++svEzAte0_;
                    else if (f.atst == 1u)
                        ++svEzAlways_;
                    else if (f.atst == 5u &&
                             ((st.context.test >> 4) & 0xFFu) == 0u)
                        ++svEzGeAr0_;
                    else
                        ++svEzDiscard_;
                }
            }
        }

        void surveyNoteRun(const GSDrawState &st, const GSRunPrim *prims, size_t count)
        {
            if (!hwSurvey_ || !prims)
                return;
            for (size_t i = 0; i < count; ++i)
                surveyRecord(st, prims[i].vertices.data(),
                             prims[i].vertexCount, i == 0);
        }

        void surveyEndFrame()
        {
            if (!hwSurvey_)
                return;
            ++svWinPresents_;
            // Conservative modeled-trigger upper bound per frame:
            //   total = label flips + HW-HW FBP/ZBP switches + 1 frame boundary
            // The +1 assumes a present/frame-end resolve even when no HW
            // prim ran (over-count by design). Dirty-page coalescing and
            // same-page repeated flips can only reduce real resolves.
            for (uint32_t w = 0; w < 4u; ++w)
            {
                const uint64_t frameTotal = svFrameLabel_[w] + svFrameFbp_[w] + 1u;
                svWinLabelSum_[w] += svFrameLabel_[w];
                svWinFbpSum_[w] += svFrameFbp_[w];
                svWinTotalSum_[w] += frameTotal;
                if (frameTotal < svWinTotalMin_[w])
                    svWinTotalMin_[w] = frameTotal;
                if (frameTotal > svWinTotalMax_[w])
                    svWinTotalMax_[w] = frameTotal;
            }
            // R12: close the tail state segments at the frame boundary (a
            // present forces a resolve/draw flush, so the frame end breaks
            // the run; counted as attr=frame).
            if (svSegHasPrev_)
            {
                if (svSegLen_[0] > 0u)
                    surveySegClose(0u, svSegLen_[0], svSegLabel_[0], SEG_ATTR_FRAME);
                if (svSegLen_[1] > 0u)
                    surveySegClose(1u, svSegLen_[1], svSegLabel_[1], SEG_ATTR_FRAME);
                svSegLen_[0] = svSegLen_[1] = 0;
                svSegLabel_[0] = svSegLabel_[1] = 0;
                svSegHasPrev_ = false;
            }
            svFramePrims_ = 0;
            svFrameSubmit_ = 0;
            svFrameLabel_[0] = svFrameLabel_[1] = 0;
            svFrameLabel_[2] = svFrameLabel_[3] = 0;
            svFrameFbp_[0] = svFrameFbp_[1] = 0;
            svFrameFbp_[2] = svFrameFbp_[3] = 0;
            svHasLastLabel_ = false; // no switch counted across frame boundary
        }

        static void surveySparse(std::string &s, const char *name,
                                  const uint64_t *h, uint32_t n)
        {
            surveyAppendFmt(s, " %s=", name);
            bool first = true;
            for (uint32_t i = 0; i < n; ++i)
            {
                if (!h[i])
                    continue;
                surveyAppendFmt(s, "%s%u:%llu", first ? "" : ",", i,
                                static_cast<unsigned long long>(h[i]));
                first = false;
            }
            if (first)
                s += "none";
        }

        void surveyWindowPrint(uint32_t callNo)
        {
            const uint64_t n = svWinPrims_;
            const uint64_t frames = svWinPresents_;
            auto pct = [n](uint64_t x) -> double {
                return n ? 100.0 * static_cast<double>(x) / static_cast<double>(n) : 0.0;
            };
            const char *wName[4] = {"w0_m1", "w1_base", "w2_alpha",
                                    "w3_afailZbOnly"};
            const uint64_t wOk[4] = {svW0Ok_, svW1Ok_, svW2Ok_, svW3Ok_};

            std::string L;
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu present=%u frames=%llu prims=%llu "
                "submitPrims=%llu fillFailAttempts=%llu\n",
                static_cast<unsigned long long>(surveyWinIndex_), callNo,
                static_cast<unsigned long long>(frames),
                static_cast<unsigned long long>(n),
                static_cast<unsigned long long>(svWinSubmit_),
                static_cast<unsigned long long>(svWinFillFail_));
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=type "
                "t0=%llu t1=%llu t2=%llu t3=%llu t4=%llu t5=%llu t6=%llu\n",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svType_[0]),
                static_cast<unsigned long long>(svType_[1]),
                static_cast<unsigned long long>(svType_[2]),
                static_cast<unsigned long long>(svType_[3]),
                static_cast<unsigned long long>(svType_[4]),
                static_cast<unsigned long long>(svType_[5]),
                static_cast<unsigned long long>(svType_[6]));
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=z "
                "zte0=%llu zte1=%llu ztst0=%llu ztst1=%llu ztst2=%llu ztst3=%llu "
                "zmask0=%llu zmask1=%llu\n",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svZte_[0]),
                static_cast<unsigned long long>(svZte_[1]),
                static_cast<unsigned long long>(svZtst_[0]),
                static_cast<unsigned long long>(svZtst_[1]),
                static_cast<unsigned long long>(svZtst_[2]),
                static_cast<unsigned long long>(svZtst_[3]),
                static_cast<unsigned long long>(svZmask_[0]),
                static_cast<unsigned long long>(svZmask_[1]));
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L, "[dx11:hwrt_survey] win=%llu section=fb",
                            static_cast<unsigned long long>(surveyWinIndex_));
            surveySparse(L, "fbpsm", svFbpsm_, 64);
            surveyAppendFmt(L, " fbmsk=%llu\n",
                            static_cast<unsigned long long>(svFbmsk_));
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L, "[dx11:hwrt_survey] win=%llu section=zpsm",
                            static_cast<unsigned long long>(surveyWinIndex_));
            surveySparse(L, "zpsm", svZpsm_, 64);
            ps2xSafeLog("%s\n", L.c_str());

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=z32 z32prims=%llu hiNz=%llu "
                "hiMax=%llu hiHist=",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svZ32Prims_),
                static_cast<unsigned long long>(svZ32HiNz_),
                static_cast<unsigned long long>(svZ32HiMax_));
            {
                bool first = true;
                for (uint32_t i = 1; i < 256u; ++i)
                {
                    if (!svZ32HiHist_[i])
                        continue;
                    surveyAppendFmt(L, "%s%u:%llu", first ? "" : ",", i,
                                    static_cast<unsigned long long>(svZ32HiHist_[i]));
                    first = false;
                }
                if (first)
                    L += "none";
            }
            L += "\n";
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=tex tme0=%llu tme1=%llu",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svTme_[0]),
                static_cast<unsigned long long>(svTme_[1]));
            surveySparse(L, "texpsm", svTexpsm_, 64);
            surveyAppendFmt(L, " texCfgBad=%llu\n",
                            static_cast<unsigned long long>(svTexCfgBad_));
            ps2xSafeLog("%s", L.c_str());

            // Alpha: raw 4-tuple histogram top 12 + category counts.
            std::vector<std::pair<uint32_t, uint64_t>> combos;
            combos.reserve(256);
            for (uint32_t i = 0; i < 256u; ++i)
                if (svAlphaCombo_[i])
                    combos.emplace_back(i, svAlphaCombo_[i]);
            std::sort(combos.begin(), combos.end(),
                      [](const auto &a, const auto &b) { return a.second > b.second; });
            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=alpha "
                "abe0=%llu abe1=%llu csel0=%llu csel1=%llu csel2=%llu csel3=%llu "
                "fixNz=%llu srcAgt128=%llu kind0=%llu kind1=%llu kind2=%llu kind3=%llu "
                "comboTop=",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svAbe_[0]),
                static_cast<unsigned long long>(svAbe_[1]),
                static_cast<unsigned long long>(svCsel_[0]),
                static_cast<unsigned long long>(svCsel_[1]),
                static_cast<unsigned long long>(svCsel_[2]),
                static_cast<unsigned long long>(svCsel_[3]),
                static_cast<unsigned long long>(svFixNz_),
                static_cast<unsigned long long>(svSrcAgt128_),
                static_cast<unsigned long long>(svAlphaKind_[0]),
                static_cast<unsigned long long>(svAlphaKind_[1]),
                static_cast<unsigned long long>(svAlphaKind_[2]),
                static_cast<unsigned long long>(svAlphaKind_[3]));
            for (size_t i = 0; i < combos.size() && i < 12u; ++i)
            {
                const uint32_t key = combos[i].first;
                surveyAppendFmt(L, "%s%u,%u,%u,%u:%llu", i ? ";" : "",
                                key & 3u, (key >> 2) & 3u, (key >> 4) & 3u,
                                (key >> 6) & 3u,
                                static_cast<unsigned long long>(combos[i].second));
            }
            if (combos.empty())
                L += "none";
            L += "\n";
            ps2xSafeLog("%s", L.c_str());

            // R9-2 F2: window-end invariant. Every surveyed prim increments
            // exactly one atst bucket, so atstSum must equal svWinPrims_.
            // On mismatch log the dedicated atst7 record count and the last
            // raw TEST register; do not silently alter the histogram.
            {
                uint64_t atstSum = 0;
                for (uint32_t i = 0; i < 8u; ++i)
                    atstSum += svAtst_[i];
                if (atstSum != n)
                {
                    const uint64_t lt = svLastTestRaw_;
                    ps2xSafeLog(
                        "[dx11:hwrt_survey] win=%llu atstInvariantMismatch "
                        "prims=%llu atstSum=%llu atst7Calls=%llu "
                        "lastTest=0x%llx lastAte=%llu lastAtst=%llu lastAfail=%llu\n",
                        static_cast<unsigned long long>(surveyWinIndex_),
                        static_cast<unsigned long long>(n),
                        static_cast<unsigned long long>(atstSum),
                        static_cast<unsigned long long>(svAtst7Calls_),
                        static_cast<unsigned long long>(lt),
                        static_cast<unsigned long long>(lt & 1ull),
                        static_cast<unsigned long long>((lt >> 1) & 7ull),
                        static_cast<unsigned long long>((lt >> 12) & 3ull));
                }
            }

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=atest "
                "ate0=%llu ate1=%llu atst0=%llu atst1=%llu atst2=%llu atst3=%llu "
                "atst4=%llu atst5=%llu atst6=%llu atst7=%llu "
                "afail0=%llu afail1=%llu afail2=%llu afail3=%llu\n",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svAte_[0]),
                static_cast<unsigned long long>(svAte_[1]),
                static_cast<unsigned long long>(svAtst_[0]),
                static_cast<unsigned long long>(svAtst_[1]),
                static_cast<unsigned long long>(svAtst_[2]),
                static_cast<unsigned long long>(svAtst_[3]),
                static_cast<unsigned long long>(svAtst_[4]),
                static_cast<unsigned long long>(svAtst_[5]),
                static_cast<unsigned long long>(svAtst_[6]),
                static_cast<unsigned long long>(svAtst_[7]),
                static_cast<unsigned long long>(svAfail_[0]),
                static_cast<unsigned long long>(svAfail_[1]),
                static_cast<unsigned long long>(svAfail_[2]),
                static_cast<unsigned long long>(svAfail_[3]));
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=overlap "
                "texFb=%llu texZ=%llu fbzPage=%llu fbzSameBase=%llu\n",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svTexFbOvl_),
                static_cast<unsigned long long>(svTexZOvl_),
                static_cast<unsigned long long>(svFbzPageOvl_),
                static_cast<unsigned long long>(svFbzSameBase_));
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=w2audit "
                "colclampRaw0=%llu colclampRaw1=%llu colclampRawOther=%llu colclampRawFirst=0x%llx "
                "ateSplit{ate0=%llu always=%llu geAr0=%llu neverKeep=%llu keepOther=%llu nonKeep=%llu}\n",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svColclampRaw_[0]),
                static_cast<unsigned long long>(svColclampRaw_[1]),
                static_cast<unsigned long long>(svColclampRaw_[2]),
                static_cast<unsigned long long>(svColclampRawFirst_),
                static_cast<unsigned long long>(svAteSplit_[5]),
                static_cast<unsigned long long>(svAteSplit_[0]),
                static_cast<unsigned long long>(svAteSplit_[1]),
                static_cast<unsigned long long>(svAteSplit_[2]),
                static_cast<unsigned long long>(svAteSplit_[3]),
                static_cast<unsigned long long>(svAteSplit_[4]));
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=other "
                "date=%llu pabe=%llu fba=%llu fge=%llu dthe=%llu colclamp=%llu "
                "scissorBad=%llu geomFail0=%llu geomFail1=%llu geomFail2=%llu "
                "geomFail3=%llu geomFail4=%llu\n",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svDate_),
                static_cast<unsigned long long>(svPabe_),
                static_cast<unsigned long long>(svFba_),
                static_cast<unsigned long long>(svFge_),
                static_cast<unsigned long long>(svDthe_),
                static_cast<unsigned long long>(svColclamp_),
                static_cast<unsigned long long>(svScissorBad_),
                static_cast<unsigned long long>(svGeomFail_[0]),
                static_cast<unsigned long long>(svGeomFail_[1]),
                static_cast<unsigned long long>(svGeomFail_[2]),
                static_cast<unsigned long long>(svGeomFail_[3]),
                static_cast<unsigned long long>(svGeomFail_[4]));
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=reject "
                "r0_notTri=%llu r1_fbpsm=%llu r2_zpsm=%llu r3_z32hi=%llu "
                "r4_texFbOvl=%llu r5_texZOvl=%llu r6_texCfg=%llu r7_atstAfail=%llu "
                "r8_abe=%llu r9_date=%llu r10_pabe=%llu r11_fba=%llu r12_fge=%llu "
                "r13_dthe=%llu r14_colclamp=%llu r15_fbmsk=%llu r16_scissor=%llu "
                "r17_geom=%llu r18_blendOther=%llu\n",
                static_cast<unsigned long long>(surveyWinIndex_),
                static_cast<unsigned long long>(svRej_[SR_NOT_TRI]),
                static_cast<unsigned long long>(svRej_[SR_FBPSM]),
                static_cast<unsigned long long>(svRej_[SR_ZPSM]),
                static_cast<unsigned long long>(svRej_[SR_Z32_HIBITS]),
                static_cast<unsigned long long>(svRej_[SR_TEX_FB_OVL]),
                static_cast<unsigned long long>(svRej_[SR_TEX_Z_OVL]),
                static_cast<unsigned long long>(svRej_[SR_TEX_CFG]),
                static_cast<unsigned long long>(svRej_[SR_ATST_AFAIL]),
                static_cast<unsigned long long>(svRej_[SR_ABE]),
                static_cast<unsigned long long>(svRej_[SR_DATE]),
                static_cast<unsigned long long>(svRej_[SR_PABE]),
                static_cast<unsigned long long>(svRej_[SR_FBA]),
                static_cast<unsigned long long>(svRej_[SR_FGE]),
                static_cast<unsigned long long>(svRej_[SR_DTHE]),
                static_cast<unsigned long long>(svRej_[SR_COLCLAMP]),
                static_cast<unsigned long long>(svRej_[SR_FBMSK]),
                static_cast<unsigned long long>(svRej_[SR_SCISSOR]),
                static_cast<unsigned long long>(svRej_[SR_GEOM]),
                static_cast<unsigned long long>(svRej_[SR_BLEND_OTHER]));
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L, "[dx11:hwrt_survey] win=%llu section=funnel",
                            static_cast<unsigned long long>(surveyWinIndex_));
            const char *stepName[10] = {
                "all", "tri", "fbpsmCT32", "zpsmZ24Z32", "z32clean",
                "noTexOverlap", "texCfg", "atstAfail", "abe0", "safety"};
            for (uint32_t k = 0; k < 10u; ++k)
            {
                surveyAppendFmt(L, " step%u_%s=%llu(%.2f%%)", k, stepName[k],
                                static_cast<unsigned long long>(svFunnel_[k]),
                                pct(svFunnel_[k]));
            }
            L += "\n";
            ps2xSafeLog("%s", L.c_str());

            L.clear();
            surveyAppendFmt(L,
                "[dx11:hwrt_survey] win=%llu section=whitelist "
                "m1Replica=w0_m1 "
                "m2Candidates=w1_base,w2_alpha,w3_afailZbOnly "
                "boundaryModel=label+hwFbpZbp+frame "
                "note=w0_m1_is_current_M1_replica_W1_strict_abe0_W3_experimental_not_approved_W2_is_G1.5_approved_survey_prediction_only_not_M2_implemented "
                "w2Approved=G1.5_first_M2_FGE_COLCLAMP_ABEkind1_ATST_OR_ATE0_OR_ATSTALWAYS_OR_AFAILKEEP",
                static_cast<unsigned long long>(surveyWinIndex_));
            for (uint32_t w = 0; w < 4u; ++w)
            {
                const double avg = frames
                    ? static_cast<double>(svWinTotalSum_[w]) / static_cast<double>(frames)
                    : 0.0;
                const uint64_t mn = frames ? svWinTotalMin_[w] : 0ull;
                surveyAppendFmt(L,
                    " %s cov=%llu pct=%.2f swLabel=%llu swFbp=%llu swFrame=%llu "
                    "swTotal=%llu swAvg=%.2f swMin=%llu swMax=%llu swRunBnd=%llu",
                    wName[w],
                    static_cast<unsigned long long>(wOk[w]),
                    pct(wOk[w]),
                    static_cast<unsigned long long>(svWinLabelSum_[w]),
                    static_cast<unsigned long long>(svWinFbpSum_[w]),
                    static_cast<unsigned long long>(frames),
                    static_cast<unsigned long long>(svWinTotalSum_[w]),
                    avg,
                    static_cast<unsigned long long>(mn),
                    static_cast<unsigned long long>(svWinTotalMax_[w]),
                    static_cast<unsigned long long>(svWinSwRunBnd_[w]));
            }
            L += "\n";
            ps2xSafeLog("%s", L.c_str());

            // R12: state-segment census. segA = StrictState (traditional
            // Texture2D-bound RT backend ceiling), segB = PipelineOnly (keep
            // primsBuf per-prim data; OM/RS pipeline state only). estDraws
            // charges each non-W2 prim 1 Draw (the UAV path cannot batch
            // overlapping bboxes), matching the current W2 boundary model.
            {
                const char *segName[2] = {"segA_strict", "segB_pipelineOnly"};
                const char *histName[kSegBuckets] = {
                    "1", "2", "3-4", "5-8", "9-16", "17-32",
                    "33-64", "65-128", "129-256", "257-512", "513-1024", "1025+"};
                const char *attrName[SEG_ATTR_COUNT] = {
                    "uav", "blend", "depthAtst", "scissor", "tex0Clut",
                    "tex1Clamp", "fog", "target", "texFb", "primType", "iip",
                    "mode", "xyoff", "scan", "frame"};
                const uint64_t uavPrims = n >= svW2Ok_ ? n - svW2Ok_ : 0ull;
                for (uint32_t w = 0; w < 2u; ++w)
                {
                    const uint64_t segs = svSegCount_[w];
                    const uint64_t hwSegs = svSegHwCount_[w];
                    const uint64_t uavSegs = svSegUavCount_[w];
                    const uint64_t hwPrims = svSegHwPrims_[w];
                    const uint64_t estDraws = hwSegs + uavPrims;
                    const double hwAvg = hwSegs
                        ? static_cast<double>(hwPrims) / static_cast<double>(hwSegs)
                        : 0.0;
                    L.clear();
                    surveyAppendFmt(L,
                        "[dx11:hwrt_survey] win=%llu section=%s "
                        "segs=%llu hwSegs=%llu uavSegs=%llu hwPrims=%llu "
                        "uavPrims=%llu estDraws=%llu frames=%llu "
                        "hwSegsPerFrame=%.1f estDrawsPerFrame=%.1f "
                        "hwAvgLen=%.2f hwMaxLen=%llu hist=",
                        static_cast<unsigned long long>(surveyWinIndex_),
                        segName[w],
                        static_cast<unsigned long long>(segs),
                        static_cast<unsigned long long>(hwSegs),
                        static_cast<unsigned long long>(uavSegs),
                        static_cast<unsigned long long>(hwPrims),
                        static_cast<unsigned long long>(uavPrims),
                        static_cast<unsigned long long>(estDraws),
                        static_cast<unsigned long long>(frames),
                        frames ? static_cast<double>(hwSegs) /
                                 static_cast<double>(frames) : 0.0,
                        frames ? static_cast<double>(estDraws) /
                                 static_cast<double>(frames) : 0.0,
                        hwAvg,
                        static_cast<unsigned long long>(svSegHwMaxLen_[w]));
                    for (uint32_t b = 0; b < kSegBuckets; ++b)
                    {
                        surveyAppendFmt(L, "%s%s:%llu", b ? "," : "",
                                        histName[b],
                                        static_cast<unsigned long long>(
                                            svSegHwHist_[w][b]));
                    }
                    L += " attr=";
                    for (uint32_t a = 0; a < SEG_ATTR_COUNT; ++a)
                    {
                        surveyAppendFmt(L, "%s%s:%llu", a ? "," : "",
                                        attrName[a],
                                        static_cast<unsigned long long>(
                                            svSegAttr_[w][a]));
                    }
                    L += "\n";
                    ps2xSafeLog("%s", L.c_str());
                }
                const uint64_t earlyOk = svEzAte0_ + svEzAlways_ + svEzGeAr0_;
                L.clear();
                surveyAppendFmt(L,
                    "[dx11:hwrt_survey] win=%llu section=earlyz "
                    "w2Prims=%llu earlyOk=%llu earlyPct=%.2f "
                    "ate0=%llu always=%llu geAr0=%llu "
                    "discard=%llu discardPct=%.2f\n",
                    static_cast<unsigned long long>(surveyWinIndex_),
                    static_cast<unsigned long long>(svEzW2_),
                    static_cast<unsigned long long>(earlyOk),
                    svEzW2_ ? 100.0 * static_cast<double>(earlyOk) /
                              static_cast<double>(svEzW2_) : 0.0,
                    static_cast<unsigned long long>(svEzAte0_),
                    static_cast<unsigned long long>(svEzAlways_),
                    static_cast<unsigned long long>(svEzGeAr0_),
                    static_cast<unsigned long long>(svEzDiscard_),
                    svEzW2_ ? 100.0 * static_cast<double>(svEzDiscard_) /
                              static_cast<double>(svEzW2_) : 0.0);
                ps2xSafeLog("%s", L.c_str());

                // R13 Phase-0: non-W2 first-fail attribution (partition of the
                // non-W2 prims) + ATST-fail (atst,afail) crosstab.
                {
                    const uint64_t nw2 = svNonW2Total_;
                    const uint64_t nwAtst = svNonW2_[NW_ATST];
                    L.clear();
                    surveyAppendFmt(L,
                        "[dx11:hwrt_survey] win=%llu section=nonw2 total=%llu "
                        "notTri=%llu fbpsm=%llu zpsm=%llu z32hi=%llu "
                        "texFb=%llu texZ=%llu texCfg=%llu atst=%llu "
                        "alpha=%llu date=%llu pabe=%llu fba=%llu dthe=%llu "
                        "fbmsk=%llu scissor=%llu | atstFail neverFbOnly=%llu "
                        "neverZbOnly=%llu neverRgbOnly=%llu otherFbOnly=%llu "
                        "otherZbOnly=%llu otherRgbOnly=%llu | "
                        "neverMaskPct=%.2f",
                        static_cast<unsigned long long>(surveyWinIndex_),
                        static_cast<unsigned long long>(nw2),
                        static_cast<unsigned long long>(svNonW2_[NW_NOT_TRI]),
                        static_cast<unsigned long long>(svNonW2_[NW_FBPSM]),
                        static_cast<unsigned long long>(svNonW2_[NW_ZPSM]),
                        static_cast<unsigned long long>(svNonW2_[NW_Z32HI]),
                        static_cast<unsigned long long>(svNonW2_[NW_TEXFB]),
                        static_cast<unsigned long long>(svNonW2_[NW_TEXZ]),
                        static_cast<unsigned long long>(svNonW2_[NW_TEXCFG]),
                        static_cast<unsigned long long>(nwAtst),
                        static_cast<unsigned long long>(svNonW2_[NW_ALPHA]),
                        static_cast<unsigned long long>(svNonW2_[NW_DATE]),
                        static_cast<unsigned long long>(svNonW2_[NW_PABE]),
                        static_cast<unsigned long long>(svNonW2_[NW_FBA]),
                        static_cast<unsigned long long>(svNonW2_[NW_DTHE]),
                        static_cast<unsigned long long>(svNonW2_[NW_FBMSK]),
                        static_cast<unsigned long long>(svNonW2_[NW_SCISSOR]),
                        static_cast<unsigned long long>(svAtstFail_[0][0]),
                        static_cast<unsigned long long>(svAtstFail_[0][1]),
                        static_cast<unsigned long long>(svAtstFail_[0][2]),
                        static_cast<unsigned long long>(svAtstFail_[1][0]),
                        static_cast<unsigned long long>(svAtstFail_[1][1]),
                        static_cast<unsigned long long>(svAtstFail_[1][2]),
                        nw2 ? 100.0 * static_cast<double>(
                                  svAtstFail_[0][0] + svAtstFail_[0][1] +
                                  svAtstFail_[0][2]) /
                                  static_cast<double>(nw2) : 0.0);
                    // Invariant: atst bucket == the crosstab's sum.
                    const uint64_t atstXtab = svAtstFail_[0][0] + svAtstFail_[0][1] +
                        svAtstFail_[0][2] + svAtstFail_[1][0] + svAtstFail_[1][1] +
                        svAtstFail_[1][2];
                    surveyAppendFmt(L, " atstXtabOk=%d\n",
                                    (atstXtab == nwAtst) ? 1 : 0);
                    ps2xSafeLog("%s", L.c_str());
                }
            }

            // Reset window.
            ++surveyWinIndex_;
            svWinPresents_ = 0;
            svWinPrims_ = 0;
            svWinSubmit_ = 0;
            svWinFillFail_ = 0;
            for (uint32_t w = 0; w < 4u; ++w)
            {
                svWinLabelSum_[w] = 0;
                svWinFbpSum_[w] = 0;
                svWinTotalSum_[w] = 0;
                svWinTotalMin_[w] = ~0ull;
                svWinTotalMax_[w] = 0;
                svWinSwRunBnd_[w] = 0;
            }
            std::memset(svType_, 0, sizeof(svType_));
            std::memset(svZte_, 0, sizeof(svZte_));
            std::memset(svZtst_, 0, sizeof(svZtst_));
            std::memset(svZmask_, 0, sizeof(svZmask_));
            std::memset(svFbpsm_, 0, sizeof(svFbpsm_));
            std::memset(svZpsm_, 0, sizeof(svZpsm_));
            std::memset(svTexpsm_, 0, sizeof(svTexpsm_));
            svZ32Prims_ = svZ32HiNz_ = svZ32HiMax_ = 0;
            std::memset(svZ32HiHist_, 0, sizeof(svZ32HiHist_));
            std::memset(svTme_, 0, sizeof(svTme_));
            std::memset(svAbe_, 0, sizeof(svAbe_));
            std::memset(svCsel_, 0, sizeof(svCsel_));
            svFixNz_ = svSrcAgt128_ = 0;
            std::memset(svAlphaKind_, 0, sizeof(svAlphaKind_));
            std::memset(svAlphaCombo_, 0, sizeof(svAlphaCombo_));
            std::memset(svAte_, 0, sizeof(svAte_));
            std::memset(svAtst_, 0, sizeof(svAtst_));
            std::memset(svAfail_, 0, sizeof(svAfail_));
            svAtst7Calls_ = 0;
            svLastTestRaw_ = 0;
            svTexFbOvl_ = svTexZOvl_ = svFbzPageOvl_ = svFbzSameBase_ = 0;
            svDate_ = svPabe_ = svFba_ = svFge_ = 0;
            svDthe_ = svColclamp_ = svFbmsk_ = 0;
            std::memset(svColclampRaw_, 0, sizeof(svColclampRaw_));
            svColclampRawFirst_ = 0;
            std::memset(svAteSplit_, 0, sizeof(svAteSplit_));
            svScissorBad_ = svTexCfgBad_ = 0;
            std::memset(svGeomFail_, 0, sizeof(svGeomFail_));
            std::memset(svRej_, 0, sizeof(svRej_));
            std::memset(svFunnel_, 0, sizeof(svFunnel_));
            svW0Ok_ = svW1Ok_ = svW2Ok_ = svW3Ok_ = 0;
            // R12: state-segment census + Early-Z window reset. The open
            // segment is already closed by surveyEndFrame at the same present.
            svSegHasPrev_ = false;
            svSegLen_[0] = svSegLen_[1] = 0;
            svSegLabel_[0] = svSegLabel_[1] = 0;
            std::memset(svSegCount_, 0, sizeof(svSegCount_));
            std::memset(svSegHwCount_, 0, sizeof(svSegHwCount_));
            std::memset(svSegUavCount_, 0, sizeof(svSegUavCount_));
            std::memset(svSegHwPrims_, 0, sizeof(svSegHwPrims_));
            std::memset(svSegHwMaxLen_, 0, sizeof(svSegHwMaxLen_));
            std::memset(svSegHwHist_, 0, sizeof(svSegHwHist_));
            std::memset(svSegAttr_, 0, sizeof(svSegAttr_));
            svEzW2_ = svEzAte0_ = svEzAlways_ = svEzGeAr0_ = svEzDiscard_ = 0;
            // R13 Phase-0 non-W2 attribution window reset.
            std::memset(svNonW2_, 0, sizeof(svNonW2_));
            svNonW2Total_ = 0;
            std::memset(svAtstFail_, 0, sizeof(svAtstFail_));
        }

        // ============================================================
        // R9-2 G1: UPD_DIAG QPC decomposition (default off)
        // ============================================================
        uint64_t updQpcUs() const
        {
            if (qpcFreq_ <= 0)
                return 0;
            LARGE_INTEGER q{};
            QueryPerformanceCounter(&q);
            return static_cast<uint64_t>(
                (static_cast<__int64>(q.QuadPart) * 1000000LL) / qpcFreq_);
        }

        void updWindowPrint(uint32_t callNo)
        {
            const uint64_t frames = updWinFrames_;
            const uint64_t runs = dRunCalls_ - updLastRunCalls_;
            const uint64_t runPrims = dRunPrims_ - updLastRunPrims_;
            updLastRunCalls_ = dRunCalls_;
            updLastRunPrims_ = dRunPrims_;
            const double f = frames ? static_cast<double>(frames) : 1.0;
            const double runUs = runs ? static_cast<double>(updWinRunUs_) / runs : 0.0;
            const double slotUs = runs ? static_cast<double>(updWinSlotUs_) / runs : 0.0;
            const double legacyUs = updWinLegacyUploads_
                ? static_cast<double>(updWinLegacyUs_) / updWinLegacyUploads_ : 0.0;
            const double otherUs = std::max(0.0,
                static_cast<double>(updWinFlushUs_) -
                static_cast<double>(updWinSlotUs_) -
                static_cast<double>(updWinLegacyUs_));
            // Window increments for the two failure counters (they are
            // process-lifetime cumulative in the members); first window
            // delta equals the count since process start.
            const uint64_t dynMapFails = dDynMapFail_ - updLastDynMapFail_;
            const uint64_t slotFails = slotFail_ - updLastSlotFail_;
            updLastDynMapFail_ = dDynMapFail_;
            updLastSlotFail_ = slotFail_;
            // R9-2 P1: ring counters are process-lifetime cumulative. Append
            // them only while the ring is active so non-ring runs keep the
            // exact original upd_diag line (empty suffix).
            char ringDiag[256];
            ringDiag[0] = '\0';
            if (ringActive_)
            {
                std::snprintf(ringDiag, sizeof(ringDiag),
                              " ringRuns=%llu ringAllocFail=%llu "
                              "ringMidFrameDiscard=%llu ringLegacyDiscard=%llu "
                              "ringBytesUsed=%llu ringFenceEnds=%llu ringFenceReady=%llu "
                              "ringFenceSpin=%llu ringFenceTimeout=%llu",
                              static_cast<unsigned long long>(ringRuns_),
                              static_cast<unsigned long long>(ringAllocFail_),
                              static_cast<unsigned long long>(ringMidFrameDiscard_),
                              static_cast<unsigned long long>(ringLegacyDiscard_),
                              static_cast<unsigned long long>(ringBytesUsed_),
                              static_cast<unsigned long long>(ringFenceEnds_),
                              static_cast<unsigned long long>(ringFenceReady_),
                              static_cast<unsigned long long>(ringFenceSpinPolls_),
                              static_cast<unsigned long long>(ringFenceTimeout_));
            }
            ps2xSafeLog(
                "[dx11:upd_diag] present=%u frames=%llu runs=%llu runPrims=%llu "
                "bytes=%llu bytesPerFrame=%.1f "
                "runSlotsMsPerFrame=%.3f slotCbMsPerFrame=%.3f legacyMsPerFrame=%.3f "
                "otherMsPerFrame=%.3f runSlotsUsPerRun=%.1f slotCbUsPerRun=%.1f "
                "legacyUsPerUpload=%.1f slotCbMaps=%llu slotCbHits=%llu "
                "legacyUploads=%llu dynMapFails=%llu slotFails=%llu%s\n",
                callNo,
                static_cast<unsigned long long>(frames),
                static_cast<unsigned long long>(runs),
                static_cast<unsigned long long>(runPrims),
                static_cast<unsigned long long>(updWinBytes_),
                static_cast<double>(updWinBytes_) / f,
                static_cast<double>(updWinRunUs_) / f / 1000.0,
                static_cast<double>(updWinSlotUs_) / f / 1000.0,
                static_cast<double>(updWinLegacyUs_) / f / 1000.0,
                otherUs / f / 1000.0,
                runUs, slotUs, legacyUs,
                static_cast<unsigned long long>(updWinSlotMaps_),
                static_cast<unsigned long long>(updWinSlotHits_),
                static_cast<unsigned long long>(updWinLegacyUploads_),
                static_cast<unsigned long long>(dynMapFails),
                static_cast<unsigned long long>(slotFails),
                ringDiag);
            updWinFrames_ = 0;
            updWinRunUs_ = updWinSlotUs_ = updWinLegacyUs_ = updWinFlushUs_ = 0;
            updWinBytes_ = 0;
            updWinLegacyUploads_ = 0;
            updWinSlotMaps_ = updWinSlotHits_ = 0;
        }

        void diagPresentTick(uint32_t callNo)
        {
            if (hwSurvey_)
            {
                surveyEndFrame();
                if (svWinPresents_ >= surveyEvery_)
                    surveyWindowPrint(callNo);
            }
            if (updDiag_)
            {
                ++updWinFrames_;
                if (updWinFrames_ >= updEvery_)
                    updWindowPrint(callNo);
            }
        }

        void diagExitFlush()
        {
            if (hwSurvey_ && svWinPresents_ > 0)
                surveyWindowPrint(lastCallNo_);
            if (updDiag_ && updWinFrames_ > 0)
                updWindowPrint(lastCallNo_);
        }

        // Single [dx11] stats line. Integer counters only on the hot path;
        // formatting happens at most once per statEvery_ presents (and at
        // destruction), so no per-primitive string/I/O cost.
        void dumpStats(const char *why, uint32_t callNo, uint32_t empty) const
        {
            if (gpuPrims_ == 0 && cpuPrims_ == 0 && dRunCalls_ == 0)
                return;
            const uint64_t nowTsc = __rdtsc();
            const uint64_t cyc[4] = {dCycPush_, dCycUpd_, dCycBind_, dCycDraw_};
            double dtSec = 0.0;
            double rateMs[4] = {0.0, 0.0, 0.0, 0.0};
            if (hasLastDump_ && tscHz_ > 0 && nowTsc >= lastDumpTsc_)
            {
                dtSec = static_cast<double>(nowTsc - lastDumpTsc_) / static_cast<double>(tscHz_);
                if (dtSec > 1e-6)
                {
                    for (int i = 0; i < 4; ++i)
                        rateMs[i] = static_cast<double>(cyc[i] - lastCyc_[i]) * 1000.0 /
                                    static_cast<double>(tscHz_) / dtSec;
                }
            }
            const double ms[4] = {
                tscHz_ ? static_cast<double>(dCycPush_) * 1000.0 / static_cast<double>(tscHz_) : 0.0,
                tscHz_ ? static_cast<double>(dCycUpd_) * 1000.0 / static_cast<double>(tscHz_) : 0.0,
                tscHz_ ? static_cast<double>(dCycBind_) * 1000.0 / static_cast<double>(tscHz_) : 0.0,
                tscHz_ ? static_cast<double>(dCycDraw_) * 1000.0 / static_cast<double>(tscHz_) : 0.0};
            const double avgBatch = gpuBatches_ ? static_cast<double>(gpuPrims_) / static_cast<double>(gpuBatches_) : 0.0;
            // R8-1: coveredPx is only accumulated when PS2X_DX11_COVERED_PX=1;
            // when off the suffix is empty so the baseline line is unchanged.
            char coveredSuffix[128];
            coveredSuffix[0] = '\0';
            if (coverPx_)
            {
                std::snprintf(coveredSuffix, sizeof(coveredSuffix),
                              " coveredPx=%llu covOn=1",
                              static_cast<unsigned long long>(coveredPx_));
            }
            // G2-1: D1D2 counters are emitted only when the switch is on; the
            // default-off startup/stats line stays byte-identical.
            char d1d2Suffix[192];
            d1d2Suffix[0] = '\0';
            if (d1d2Wanted_)
            {
                std::snprintf(d1d2Suffix, sizeof(d1d2Suffix),
                              " d1d2Compat=%llu d1d2FlushTile=%llu d1d2FlushPage=%llu",
                              static_cast<unsigned long long>(d1d2Compat_),
                              static_cast<unsigned long long>(d1d2FlushTile_),
                              static_cast<unsigned long long>(d1d2FlushPage_));
            }
            // G2-2: PS census counters emitted only when PS2X_DX11_PS_STATS=1;
            // default-off stats line stays byte-identical.
            char psSuffix[224];
            psSuffix[0] = '\0';
            if (psStats_)
            {
                std::snprintf(psSuffix, sizeof(psSuffix),
                              " psPrims=%llu psTme=%llu psFb16=%llu psAbe=%llu psAte=%llu psZNA=%llu psHwOk=%llu shadePx=%llu",
                              static_cast<unsigned long long>(psPrims_),
                              static_cast<unsigned long long>(psTme_),
                              static_cast<unsigned long long>(psFb16_),
                              static_cast<unsigned long long>(psAbe_),
                              static_cast<unsigned long long>(psAte_),
                              static_cast<unsigned long long>(psZna_),
                              static_cast<unsigned long long>(psHwOk_),
                              static_cast<unsigned long long>(psAreaPx_));
            }
            // Batch 0: As>0x80 pixel census readback (PS_STATS only; default
            // path keeps the stats line byte-identical).
            char pixSuffix[128];
            pixSuffix[0] = '\0';
            if (g_dx.probePixOn && g_dx.ctx && g_dx.probePixBuf && g_dx.probePixStaging)
            {
                if (gpuStateBound_)
                    unbindGpuState();
                g_dx.ctx->CopyResource(g_dx.probePixStaging, g_dx.probePixBuf);
                D3D11_MAPPED_SUBRESOURCE pm{};
                if (SUCCEEDED(g_dx.ctx->Map(g_dx.probePixStaging, 0u, D3D11_MAP_READ, 0u, &pm)))
                {
                    const uint32_t *pv = static_cast<const uint32_t *>(pm.pData);
                    std::snprintf(pixSuffix, sizeof(pixSuffix),
                                  " w2PixShaded=%u w2PixGt128=%u", pv[0], pv[1]);
                    g_dx.ctx->Unmap(g_dx.probePixStaging, 0u);
                }
            }
            ps2xSafeLog(
                "[dx11] presents=%u empty=%u gpuPrims=%llu gpuDraws=%llu avgBatch=%.3f cpuPrims=%llu skipEmpty=%llu "
                "fb1=%u fb2=%u fb3=%u fb4=%u fb5=%u fb6=%u fb8=%u fb9=%u "
                "fb9out=%llu fb9empty=%llu fb9degen=%llu fb9bbox=%llu "
                "ovl=%llu full=%llu ext=%llu stDiff=%llu push=%llu ppages=%llu pushSkip=%llu "
                "binds=%llu bindSkip=%llu unbinds=%llu "
                "cycMs{push=%.1f upd=%.1f bind=%.1f draw=%.1f} "
                "cycRate{push=%.1f upd=%.1f bind=%.1f draw=%.1f}ms/s "
                "sp=%llu tr=%llu area=%llu runCalls=%llu runPrims=%llu dynMap=%llu "
                "slotFail=%llu dynMapFail=%llu slotBroken=%u why=%s%s%s%s%s\n",
                callNo, empty,
                static_cast<unsigned long long>(gpuPrims_),
                static_cast<unsigned long long>(gpuBatches_), avgBatch,
                static_cast<unsigned long long>(cpuPrims_),
                static_cast<unsigned long long>(skipEmpty_),
                fallback_[1], fallback_[2], fallback_[3], fallback_[4],
                fallback_[5], fallback_[6], fallback_[8], fallback_[9],
                static_cast<unsigned long long>(fb9Out_),
                static_cast<unsigned long long>(fb9Empty_),
                static_cast<unsigned long long>(fb9Degen_),
                static_cast<unsigned long long>(fb9Bbox_),
                static_cast<unsigned long long>(fOverlap_),
                static_cast<unsigned long long>(fFull_),
                static_cast<unsigned long long>(fExt_),
                static_cast<unsigned long long>(stDiff_),
                static_cast<unsigned long long>(dPushCalls_),
                static_cast<unsigned long long>(dPushPages_),
                static_cast<unsigned long long>(dPushSkip_),
                static_cast<unsigned long long>(dBinds_),
                static_cast<unsigned long long>(dBindSkip_),
                static_cast<unsigned long long>(dUnbinds_),
                ms[0], ms[1], ms[2], ms[3],
                rateMs[0], rateMs[1], rateMs[2], rateMs[3],
                static_cast<unsigned long long>(dSprite_),
                static_cast<unsigned long long>(dTri_),
                static_cast<unsigned long long>(dArea_),
                static_cast<unsigned long long>(dRunCalls_),
                static_cast<unsigned long long>(dRunPrims_),
                static_cast<unsigned long long>(dDynMap_),
                static_cast<unsigned long long>(slotFail_),
                static_cast<unsigned long long>(dDynMapFail_),
                slotCbBroken_ ? 1u : 0u,
                why ? why : "?",
                coveredSuffix,
                d1d2Suffix,
                psSuffix,
                pixSuffix);
            if (hwRtWanted_)
            {
                std::string rj;
                static const char *kReasonName[HW_R_REASON_COUNT] = {
                    "ok", "notTri", "fbPsm", "zWrite", "date", "abe", "pabe", "fba",
                    "ate", "fog", "dthe", "colclamp", "fbmsk", "texOverlap", "texPsm",
                    "scissor", "disabled", "target", "mixedState"};
                for (uint32_t i = 1; i < HW_R_REASON_COUNT; ++i)
                {
                    if (hwReject_[i] == 0)
                        continue;
                    rj += kReasonName[i];
                    rj += '=';
                    rj += std::to_string(hwReject_[i]);
                    rj += ' ';
                }
                ps2xSafeLog(
                    "[dx11:hwrt] batches=%llu prims=%llu draws=%llu resolve=%llu "
                    "init=%llu resDispatch=%llu flushUav=%llu active=%d reject{%s}\n",
                    static_cast<unsigned long long>(hwBatches_),
                    static_cast<unsigned long long>(hwPrims_),
                    static_cast<unsigned long long>(hwDraws_),
                    static_cast<unsigned long long>(hwResolve_),
                    static_cast<unsigned long long>(hwInitDraws_),
                    static_cast<unsigned long long>(hwResolveDispatches_),
                    static_cast<unsigned long long>(hwFlushUav_),
                    hwRtActive_ ? 1 : 0,
                    rj.empty() ? "none" : rj.c_str());
            }
            lastDumpTsc_ = nowTsc;
            for (int i = 0; i < 4; ++i)
                lastCyc_[i] = cyc[i];
            hasLastDump_ = true;
        }
    };
} // namespace

std::unique_ptr<GSRasterBackend> ps2x_dx11_make_backend()
{
    return std::make_unique<GSDx11Backend>();
}

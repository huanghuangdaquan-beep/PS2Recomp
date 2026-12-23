// File: ps2xRuntime/tests/recomp_feedback_selfcheck.cpp
// 说明：离线 6 链路 + A/B 确定性 profiling 门槛自检（无真机依赖）。
#include "runtime/recomp_feedback.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>

using namespace ps2x::feedback;

namespace
{
struct SynthFrame { uint64_t idx; float ms; uint32_t prims; uint32_t draws; };

std::vector<SynthFrame> BuildTrace(uint32_t n)
{
    std::vector<SynthFrame> out;
    out.reserve(n);
    uint32_t rng = 0x5EED2026u; // 固定种子保证可复现
    for (uint32_t f = 1u; f <= n; ++f)
    {
        rng = rng * 1664525u + 1013904223u;
        const float jitter = static_cast<float>(rng & 0xFFu) / 255.0f * 0.4f - 0.2f;
        out.push_back(SynthFrame{f, 16.0f + jitter, 120u + (rng % 32u), 12u + (rng % 4u)});
    }
    return out;
}
} // namespace

int main()
{
    GSDx11Config gsCfg{};
    gsCfg.enableCompare = false;
    gsCfg.enableBatching = true;
    gsCfg.useBatcherV2 = false;
    const uint64_t kImgHash = 0x123456789ABCDEF0ull;
    const auto trace = BuildTrace(120u);

    // 链路 0（A 组基线）：默认关零热点表分配、零采集
    {
        RecompFeedbackConfig offCfg{};
        RecompFeedbackEngine offEng;
        offEng.Initialize(offCfg, gsCfg, kImgHash, nullptr);
        assert(!offEng.IsEnabled());
        assert(offEng.CaptureProfilingSnapshot().estimatedMemoryBytes < 65536ull);
        for (const auto &sf : trace)
        {
            FrameTelemetrySample s{};
            s.frameIndex = sf.idx; s.frameTimeMs = sf.ms;
            offEng.RecordFrameAndTick(s);
        }
        assert(offEng.CaptureProfilingSnapshot().totalFrames == 0ull);
        offEng.Shutdown();
    }

    // 链路 1~6（B 组自适应）
    RecompFeedbackConfig cfg{};
    cfg.enable = cfg.enableHotPromotion = cfg.enableAdaptiveSwitches = true;
    cfg.windowFrames = cfg.verifyWindowFrames = cfg.switchCooldownFrames = 30u;
    cfg.hotMinHits = 64u;
    cfg.hotMinCycles = 10000ull;

    static int kDummyEntry = 42;
    auto builder = [](const PromotionRequest &req) {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key; art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch; art->tier = req.targetTier;
        art->fastEntryPtr = &kDummyEntry; art->estimatedByteSize = 128u;
        return art;
    };

    RecompFeedbackEngine eng;
    eng.Initialize(cfg, gsCfg, kImgHash, builder);

    const uint32_t kPc = 0x00104000u;
    const uint64_t kHash = 0xCAFEBABE00000001ull;
    for (uint32_t i = 0u; i < 35u; ++i)
    {
        for (int k = 0; k < 4; ++k)
            eng.RecordBlockHit(BlockDomain::EeBasicBlock, kPc, kHash, 1000ull, true, true);
        FrameTelemetrySample s{};
        s.frameIndex = trace[i].idx; s.timestampUs = s.frameIndex * 16667ull;
        s.frameTimeMs = trace[i].ms; s.gsPrims = trace[i].prims; s.gsDraws = trace[i].draws;
        eng.RecordFrameAndTick(s);
        (void)eng.OnEmulationSafepoint();
    }
    for (int r = 0; r < 25; ++r)
    {
        if (eng.OnEmulationSafepoint() > 0u) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(eng.LookupPromoted(BlockDomain::EeBasicBlock, kPc, kHash) != nullptr);
    eng.NotifyCodeInvalidated();
    assert(eng.LookupPromoted(BlockDomain::EeBasicBlock, kPc, kHash) == nullptr);

    HotSwitchableState prop = eng.CurrentHotState();
    assert(eng.ApplyAction(AdaptiveActionId::BackendSwitch, prop, 40u) == SwitchDecisionStatus::RejectedRequiresRestart);
    prop.perfLadderActive = true;
    assert(eng.ApplyAction(AdaptiveActionId::PerfLadderScale, prop, 40u) == SwitchDecisionStatus::RejectedSafetyBoundary);

    prop = eng.CurrentHotState();
    prop.sameStateBatching = true;
    assert(eng.ApplyAction(AdaptiveActionId::SameStateBatching, prop, 40u) == SwitchDecisionStatus::Applied);
    prop.batchMaxPrims = 128u;
    assert(eng.ApplyAction(AdaptiveActionId::BatchMaxPrims, prop, 45u) == SwitchDecisionStatus::RejectedRateLimitOrCooldown);

    for (uint64_t f = 41; f <= 95; ++f)
    {
        FrameTelemetrySample s{};
        s.frameIndex = f; s.timestampUs = f * 22000ull; s.frameTimeMs = 22.0f;
        eng.RecordFrameAndTick(s);
    }
    assert(!eng.CurrentHotState().sameStateBatching && eng.RollbackCount() == 1u);

    const std::string pgo = "recomp_fb_sc.ps2pgo", ord = "recomp_fb_ord.txt", br = "recomp_fb_br.csv";
    assert(eng.SavePgoProfile(pgo) && eng.ExportSymbolOrderFile(ord) && eng.ExportBranchBiasFile(br));

    RecompFeedbackEngine rel;
    rel.Initialize(cfg, gsCfg, kImgHash, builder);
    assert(rel.LoadPgoProfileAndSeed(pgo));
    {
        std::fstream fs(pgo, std::ios::binary | std::ios::in | std::ios::out);
        fs.seekp(-1, std::ios::end);
        char bad = '\x5A'; fs.write(&bad, 1);
    }
    assert(!rel.LoadPgoProfileAndSeed(pgo));

    const ProfilingSnapshot ps = eng.CaptureProfilingSnapshot();
    assert(ps.convergenceFrame > 0ull && ps.convergenceFrame <= 180ull);
    assert(ps.estimatedMemoryBytes <= 2ull * 1024ull * 1024ull);
    assert(ps.workerCpuPercentOneCore <= 10.0);
#ifdef NDEBUG
    assert(ps.maxTickOverheadUs < 200u);
#else
    assert(ps.maxTickOverheadUs < 2000u);
#endif
    eng.NotifyDeviceLost();
    assert(eng.IsFrozenAtBaseline() && !eng.CurrentHotState().asyncPull);

    eng.Shutdown(); rel.Shutdown();
    std::remove(pgo.c_str()); std::remove(ord.c_str()); std::remove(br.c_str());
    std::printf("[PASS] conv=%llu maxUs=%u workerCpu=%.2f%% mem=%lluB\n",
                static_cast<unsigned long long>(ps.convergenceFrame), ps.maxTickOverheadUs,
                ps.workerCpuPercentOneCore, static_cast<unsigned long long>(ps.estimatedMemoryBytes));
    return 0;
}
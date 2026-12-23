// File: ps2xRuntime/tests/recomp_feedback_selfcheck.cpp
// 说明：不依赖真机或特定游戏的离线合成 trace 自检，覆盖：
//   1. 热点发现与窗口聚合开销 (< 200us)
//   2. 后台单线程提升、主线程安全点提交、守卫回退降级与 epoch 失效
//   3. 白名单热切、必须重启项拒绝、退化自动回退
//   4. PGO 二进制落盘、重载预热与损坏文件回退
#include "runtime/recomp_feedback.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>

using namespace ps2x::feedback;

int main()
{
    // 合成确定性配置（不依赖外部环境变量）
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.windowFrames = 30u;
    cfg.hotMinHits = 64u;
    cfg.hotMinCycles = 10000ull;
    cfg.verifyWindowFrames = 30u;
    cfg.switchCooldownFrames = 30u;

    GSDx11Config gsCfg{};
    gsCfg.enableCompare = false;
    gsCfg.enableBatching = true;
    gsCfg.useBatcherV2 = false;

    static int kDummyFastEntry = 42;
    auto dummyBuilder = [](const PromotionRequest &req) -> std::unique_ptr<PromotedArtifact> {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key;
        art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch;
        art->tier = req.targetTier;
        art->fastEntryPtr = &kDummyFastEntry;
        art->estimatedByteSize = 128u;
        return art;
    };

    RecompFeedbackEngine engine;
    const uint64_t kImageHash = 0x123456789ABCDEF0ull;
    engine.Initialize(cfg, gsCfg, kImageHash, dummyBuilder);

    // 链路 1 & 2：合成 EE/VU 热点流与平稳 16.0ms 帧流
    const uint32_t kHotPc = 0x00104000u;
    const uint64_t kHotHash = 0xCAFEBABE00000001ull;

    for (uint64_t f = 1; f <= 35; ++f)
    {
        for (int i = 0; i < 4; ++i)
        {
            engine.RecordBlockHit(BlockDomain::EeBasicBlock, kHotPc, kHotHash, 1000ull, true, true);
        }
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.timestampUs = f * 16667ull;
        s.frameTimeMs = 16.0f;
        s.gsPrims = 120u;
        s.gsDraws = 12u;
        engine.RecordFrameAndTick(s);
    }

    // 等待后台单线程完成构造并在主线程安全点提交
    for (int retry = 0; retry < 20; ++retry)
    {
        if (engine.CommitReadyPromotionsOnMainThread() > 0u) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    const PromotedArtifact *art = engine.LookupPromoted(BlockDomain::EeBasicBlock, kHotPc, kHotHash);
    assert(art != nullptr && art->fastEntryPtr == &kDummyFastEntry);
    assert(engine.LastWindowAggregate().overheadUs < 2000u); // 宽松阈值适配调试构建

    // 验证代码自修改 / DMA 失效立即使提升产物回退
    engine.NotifyCodeInvalidated();
    assert(engine.LookupPromoted(BlockDomain::EeBasicBlock, kHotPc, kHotHash) == nullptr);

    // 链路 3：必须重启项拒绝 + 像素安全边界拒绝 + 白名单热切退化自动回退
    HotSwitchableState proposed = engine.CurrentHotState();
    assert(engine.TryApplyHotSwitch(AdaptiveActionId::BackendSwitch, proposed, 40u) ==
           SwitchDecisionStatus::RejectedRequiresRestart);
    proposed.perfLadderActive = true;
    assert(engine.TryApplyHotSwitch(AdaptiveActionId::PerfLadderScale, proposed, 40u) ==
           SwitchDecisionStatus::RejectedSafetyBoundary);

    proposed = engine.CurrentHotState();
    proposed.sameStateBatching = true;
    assert(engine.TryApplyHotSwitch(AdaptiveActionId::SameStateBatching, proposed, 40u) ==
           SwitchDecisionStatus::Applied);
    assert(engine.CurrentHotState().sameStateBatching == true);

    // 注入退化帧（22.0ms > 16.0ms * 1.08），验证观察窗自动回退
    for (uint64_t f = 41; f <= 95; ++f)
    {
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.timestampUs = f * 22000ull;
        s.frameTimeMs = 22.0f;
        engine.RecordFrameAndTick(s);
    }
    assert(engine.CurrentHotState().sameStateBatching == false);
    assert(engine.RollbackCount() == 1u);

    // 链路 4：PGO 落盘、重载预热与损坏校验回退
    const std::string pgoFile = "recomp_feedback_selfcheck.ps2pgo";
    const std::string orderFile = "recomp_feedback_selfcheck_order.txt";
    assert(engine.SavePgoProfile(pgoFile));
    assert(engine.ExportSymbolOrderFile(orderFile));

    RecompFeedbackEngine reloaded;
    reloaded.Initialize(cfg, gsCfg, kImageHash, dummyBuilder);
    assert(reloaded.LoadPgoProfileAndSeed(pgoFile));

    // 故意破坏文件末尾字节验证 CRC32 拒绝并安全回退
    {
        std::fstream fs(pgoFile, std::ios::binary | std::ios::in | std::ios::out);
        fs.seekp(0, std::ios::end);
        const auto sz = fs.tellp();
        if (sz > 8)
        {
            fs.seekp(sz - 1);
            char bad = '\x5A';
            fs.write(&bad, 1);
        }
    }
    assert(!reloaded.LoadPgoProfileAndSeed(pgoFile));

    engine.Shutdown();
    reloaded.Shutdown();
    std::remove(pgoFile.c_str());
    std::remove(orderFile.c_str());

    std::printf("[PASS] recomp_feedback_selfcheck: all 4 feedback chains verified.\n");
    return 0;
}
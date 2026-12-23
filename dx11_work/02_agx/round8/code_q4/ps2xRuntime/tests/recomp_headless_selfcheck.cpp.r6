#include "runtime/gs/gs_backend.h"
#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"
#include "runtime/ps2_vu1_selfcheck.h"
#include "runtime/recomp_fastpath_proto.h"
#include "runtime/recomp_selfcheck.h"
#include "vu/ps2_vu1_native_blocks.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{

// 最小离线 GS 桩后端：严格实现 ps2xRuntime/include/runtime/gs/gs_backend.h 的全部 16 个纯虚方法
class NullGsBackend final : public GSBackend
{
public:
    void Initialize(uint8_t *vram, uint32_t vramSize) override
    {
        m_vram = vram;
        m_vramSize = vramSize;
    }

    void Reset() override
    {
        if (m_vram && m_vramSize > 0u)
            std::memset(m_vram, 0, m_vramSize);
    }

    void Submit(const GSPrimitiveBatch &batch) override { (void)batch; }
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override { (void)tex0; (void)texclut; }
    void BeginTransfer(const GSTransferCommand &command) override { (void)command; }
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override { (void)data; (void)sizeBytes; }
    void Flush() override {}
    void TextureFlush() override {}
    void Sync(GSSyncReason reason) override { (void)reason; }

    PresentationFrame Present(const GSPresentationRequest &request) override
    {
        (void)request;
        return PresentationFrame{};
    }

    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override
    {
        (void)context;
        (void)rgba;
        return true;
    }

    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override
    {
        (void)dst;
        (void)maxBytes;
        return 0u;
    }

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override
    {
        (void)psm; (void)base; (void)bw; (void)x; (void)y;
        return 0u;
    }

    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override
    {
        (void)psm; (void)base; (void)bw; (void)x; (void)y; (void)value;
    }

    void SnapshotVram(std::vector<uint8_t> &out) const override
    {
        if (m_vram && m_vramSize > 0u)
            out.assign(m_vram, m_vram + m_vramSize);
        else
            out.clear();
    }

    GSTransferSnapshot GetTransferSnapshot() const override
    {
        return GSTransferSnapshot{};
    }

private:
    uint8_t *m_vram = nullptr;
    uint32_t m_vramSize = 0u;
};

// 测试 1：S1 熔断器与安全点传播断言
bool testKillSwitchPropagation()
{
    using namespace ps2x::ee;
    using namespace ps2x::selfcheck;

    EeSafepointControl ctrl{};
    auto &ks = GlobalSelfCheckKillSwitch();
    ks.resetForTests();
    ks.bindEeSafepoint(&ctrl);

    assert(!ks.isTripped());
    assert(!ctrl.hasUrgentEvent());

    // 触发熔断后必须立刻同步抬升 kSafepointForceFallback
    ks.trip(TripReason::EeSnapshotMismatch, /*forcePermanent=*/true);
    assert(ks.isTripped());
    assert(ks.isPermanentlyLocked());
    assert((ctrl.pendingFlags.load(std::memory_order_acquire) & kSafepointForceFallback) != 0u);

    ks.resetForTests();
    ks.bindEeSafepoint(nullptr);
    return true;
}

// 测试 2：S3 下校存储指令（SQ/ISW/SQI/SQD）UndoLog 地址解码与回滚闭环断言
bool testVu1StoreAddressAndUndoClosure()
{
    using namespace ps2x::vu1;

    VU1State st{};
    st.vi[3] = 0x0010u; // it=3

    // SQ: op=0x41, it=3 (bits 20..16), imm11=+2
    const uint32_t instSq = (0x41u << 25u) | (3u << 16u) | 2u;
    assert(ClassifyLowerDataStore(instSq, false) == Vu1LowerStoreKind::SqOrIsw);
    assert(ComputeLowerDataStoreQwordIndex(instSq, Vu1LowerStoreKind::SqOrIsw, st) == 0x12u);

    // SQI: op=0x40, it=3, lo6=0x35
    const uint32_t instSqi = (0x40u << 25u) | (3u << 16u) | 0x35u;
    assert(ClassifyLowerDataStore(instSqi, false) == Vu1LowerStoreKind::Sqi);
    assert(ComputeLowerDataStoreQwordIndex(instSqi, Vu1LowerStoreKind::Sqi, st) == 0x10u);

    // SQD: op=0x40, it=3, lo6=0x37（预递减）
    const uint32_t instSqd = (0x40u << 25u) | (3u << 16u) | 0x37u;
    assert(ClassifyLowerDataStore(instSqd, false) == Vu1LowerStoreKind::Sqd);
    assert(ComputeLowerDataStoreQwordIndex(instSqd, Vu1LowerStoreKind::Sqd, st) == 0x0Fu);

    // I-bit 置位时下校是立即数，绝不可误判为存储
    assert(ClassifyLowerDataStore(instSq, true) == Vu1LowerStoreKind::None);

    // 验证 16KB 数据区写入 -> UndoLog 回滚逐字节还原
    std::array<uint8_t, kVu1DataMemBytes> memBefore{};
    ps2x::selfcheck::DeterministicRng rng(0x123456789ABCDEF0ull);
    for (uint8_t &b : memBefore)
        b = static_cast<uint8_t>(rng.nextU32() & 0xFFu);

    std::array<uint8_t, kVu1DataMemBytes> memWork = memBefore;
    Vu1QwordUndoLog undo{};
    undo.BeginRun(64u);

    const uint32_t qIdx = ComputeLowerDataStoreQwordIndex(instSqd, Vu1LowerStoreKind::Sqd, st);
    assert(undo.RecordBeforeWrite(memWork.data(), qIdx));
    std::memset(memWork.data() + static_cast<size_t>(qIdx) * 16u, 0xA5, 16u);
    assert(std::memcmp(memBefore.data(), memWork.data(), kVu1DataMemBytes) != 0);

    (void)undo.RollbackAndReturnFalse(memWork.data());
    assert(std::memcmp(memBefore.data(), memWork.data(), kVu1DataMemBytes) == 0);
    return true;
}

// 测试 3：EE A/B 快照比对与自动熔断断言
bool testEeAbDiffAndAutoTrip()
{
    using namespace ps2x::selfcheck;

    SelfCheckConfig cfg{};
    cfg.enabled = true;
    cfg.maxFloatUlp = 0u;
    cfg.autoTripKillSwitch = true;

    auto &ks = GlobalSelfCheckKillSwitch();
    ks.resetForTests();

    EeStateSnapshot base{};
    base.pc = 0x00100040u;
    base.gpr[2][0] = 0xDEADBEEFull;

    // 3a) 完全一致 -> ExactMatch，不熔断
    DiffReport okRep = RunAbSelfCheck<EeStateSnapshot>(
        cfg, ks, TripReason::EeSnapshotMismatch,
        [&]() { return base; },
        [&]() { return base; },
        CompareEeSnapshots);
    assert(okRep.severity == DiffSeverity::ExactMatch);
    assert(!ks.isTripped());

    // 3b) 注入单比特 GPR 偏差 -> MustRollbackBug，自动熔断
    EeStateSnapshot broken = base;
    broken.gpr[2][0] ^= 1ull;
    DiffReport badRep = RunAbSelfCheck<EeStateSnapshot>(
        cfg, ks, TripReason::EeSnapshotMismatch,
        [&]() { return base; },
        [&]() { return broken; },
        CompareEeSnapshots);
    assert(badRep.severity == DiffSeverity::MustRollbackBug);
    assert(ks.isTripped());

    ks.resetForTests();
    return true;
}

} // namespace

int main()
{
    NullGsBackend stubGs{};
    std::vector<uint8_t> dummyVram(4u * 1024u * 1024u, 0u);
    stubGs.Initialize(dummyVram.data(), static_cast<uint32_t>(dummyVram.size()));

    assert(testKillSwitchPropagation());
    assert(testVu1StoreAddressAndUndoClosure());
    assert(testEeAbDiffAndAutoTrip());

    std::printf("[PASS] recomp_headless_selfcheck: S1/S2/S3 baseline assertions passed.\n");
    return 0;
}
#include "ps2_vu1_native_blocks.h"
#include "ps2_vu1_detail.h"

#include <algorithm>
#include <cmath>

namespace ps2x::vu1
{

namespace
{

// 检测下校指令是否为 FCSET（与上校 CLIP 同对时必须拒绝，避免标志竞态）
bool isLowerFcset(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    return ((lower >> 25u) & 0x7Fu) == 0x1Cu; // FCSET opcode
}

// 检测下校指令是否为分支/跳转类
bool isLowerBranch(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    // B(0x20), BAL(0x21), JR(0x24), JALR(0x25), IBEQ(0x28), IBNE(0x29), IBLTZ..IBGEZ(0x2C..0x2F)
    return op == 0x20u || op == 0x21u || op == 0x24u || op == 0x25u ||
           op == 0x28u || op == 0x29u || (op >= 0x2Cu && op <= 0x2Fu);
}

// 11-bit 有符号立即数符号扩展（VU1 SQ/ISW 偏移）
int32_t signExtendImm11(uint32_t lower) noexcept
{
    const uint32_t raw = lower & 0x7FFu;
    return (raw & 0x400u) != 0u ? static_cast<int32_t>(raw | 0xFFFFF800u)
                                : static_cast<int32_t>(raw);
}

} // namespace

Vu1LowerStoreKind ClassifyLowerDataStore(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return Vu1LowerStoreKind::None; // I-bit 置位时下校为 32-bit 立即数 I
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    if (op == 0x41u || op == 0x45u) // SQ / ISW
        return Vu1LowerStoreKind::SqOrIsw;
    if (op == 0x40u)
    {
        const uint32_t lo6 = lower & 0x3Fu;
        if (lo6 == 0x35u) // SQI
            return Vu1LowerStoreKind::Sqi;
        if (lo6 == 0x37u) // SQD
            return Vu1LowerStoreKind::Sqd;
    }
    return Vu1LowerStoreKind::None;
}

// 按 PS2 VU1 下校存储指令真实编码计算目标 16KB qword 索引（修复 round7 误用 VIS+IMM11 问题）
uint32_t ComputeLowerDataStoreQwordIndex(uint32_t lower,
                                         Vu1LowerStoreKind kind,
                                         const VU1State &state) noexcept
{
    // SQ / ISW / SQI / SQD 的地址寄存器均位于 IT 字段（bits[20:16]，取低 4 位对应 vi[0..15]）
    const uint8_t itReg = static_cast<uint8_t>((lower >> 16u) & 0x0Fu);
    const int32_t baseVi = static_cast<int32_t>(state.vi[itReg]);

    switch (kind)
    {
    case Vu1LowerStoreKind::SqOrIsw:
        return static_cast<uint32_t>(baseVi + signExtendImm11(lower)) & (kVu1DataMemQwords - 1u);
    case Vu1LowerStoreKind::Sqi:
        // SQI 先写 vi[it]，随后 vi[it] += 1
        return static_cast<uint32_t>(baseVi) & (kVu1DataMemQwords - 1u);
    case Vu1LowerStoreKind::Sqd:
        // SQD 先递减 vi[it] -= 1，再写递减后的地址
        return static_cast<uint32_t>(baseVi - 1) & (kVu1DataMemQwords - 1u);
    case Vu1LowerStoreKind::None:
    default:
        return 0u;
    }
}

Vu1TranslateRejectReason ValidateBlockPairsForTier(
    Vu1CompiledBlock &block,
    const std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> &flags,
    Vu1NativeTier targetTier) noexcept
{
    if (block.pairCount == 0u)
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;

    bool prevWasBranch = false;
    for (uint32_t idx = 0u; idx < block.pairCount; ++idx)
    {
        const Vu1PairFlags &pf = flags[idx];
        // O2 仅允许纯直线段；O4 允许倒数第二对分支 + 合法延迟槽
        if (targetTier == Vu1NativeTier::O2 && pf.isBranch)
            return Vu1TranslateRejectReason::BranchNotPenultimatePair;

        const Vu1TranslateRejectReason reason =
            ValidateVu1PairStructure(pf, idx, block.pairCount, prevWasBranch);
        if (reason != Vu1TranslateRejectReason::Supported)
            return reason;

        prevWasBranch = pf.isBranch;
    }

    if (targetTier == Vu1NativeTier::O4 &&
        !AreSpeculatedLanesSatisfied(block.reqCleanLaneMask, block.knownCleanLaneMask))
    {
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
    }

    return Vu1TranslateRejectReason::Supported;
}

Vu1PairFlags BuildPairFlagsFromRaw(uint32_t upper,
                                   uint32_t lower,
                                   bool iBit,
                                   bool eBit,
                                   bool dBit,
                                   bool tBit,
                                   bool writesClip,
                                   bool hasRwHazard,
                                   Vu1LowerStoreKind &outStoreKind) noexcept
{
    Vu1PairFlags pf{};
    pf.isBranch = isLowerBranch(lower, iBit);
    pf.hasEBit = eBit;
    pf.hasDBit = dBit;
    pf.hasTBit = tBit;
    pf.writesClip = writesClip;
    pf.writesFcset = isLowerFcset(lower, iBit);
    pf.hasRwHazard = hasRwHazard;
    outStoreKind = ClassifyLowerDataStore(lower, iBit);
    (void)upper;
    return pf;
}

} // namespace ps2x::vu1
// round3 D1 VU1 安全守卫谓词自检（不进运行时构建）。
// 直接验证 ps2_vu1_safety_guards.h 中的纯函数：入口守卫、结构拒绝枚举、
// 同 VF 上下位写掩码、lane 推测满足条件、UndoLog 记录/逆序回滚。
// 说明：当前 VU1 core 仍是精确解释器，尚无 native 编译路径；守卫谓词先以
// 独立用例固化，待接入 native entry 时复用。
#include "runtime/gs/gs_types.h"
#include "ps2_vu1_safety_guards.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <array>

namespace
{
int g_failures = 0;

void Check(bool cond, const char *name)
{
    std::printf("[vu1] %-42s %s\n", name, cond ? "OK" : "FAIL");
    if (!cond) ++g_failures;
}
} // namespace

int main()
{
    std::printf("[vu1] main entered\n");
    // 1) 入口守卫：任一活跃条件必须拒绝 native entry。
    ps2x::vu1::Vu1EntryGuardState idle{};
    Check(!ps2x::vu1::ShouldDeclineNativeEntry(idle), "idle entry accepted");

    ps2x::vu1::Vu1EntryGuardState xg{};
    xg.xgkickActive = true;
    Check(ps2x::vu1::ShouldDeclineNativeEntry(xg), "xgkick active declines");

    ps2x::vu1::Vu1EntryGuardState br{};
    br.branchPending = true;
    Check(ps2x::vu1::ShouldDeclineNativeEntry(br), "branch pending declines");

    ps2x::vu1::Vu1EntryGuardState eb{};
    eb.ebit = true;
    Check(ps2x::vu1::ShouldDeclineNativeEntry(eb), "ebit declines");

    // 2) 结构拒绝枚举。
    ps2x::vu1::Vu1PairFlags normal{};
    Check(ps2x::vu1::ValidateVu1PairStructure(normal, 0u, 2u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::Supported,
          "normal pair supported");

    ps2x::vu1::Vu1PairFlags branchEarly{};
    branchEarly.isBranch = true;
    Check(ps2x::vu1::ValidateVu1PairStructure(branchEarly, 0u, 4u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::BranchNotPenultimatePair,
          "branch not penultimate rejected");

    Check(ps2x::vu1::ValidateVu1PairStructure(branchEarly, 1u, 2u, true) ==
              ps2x::vu1::Vu1TranslateRejectReason::BranchInDelaySlot,
          "branch in delay slot rejected");

    ps2x::vu1::Vu1PairFlags branchEbit{};
    branchEbit.isBranch = true;
    branchEbit.hasEBit = true;
    Check(ps2x::vu1::ValidateVu1PairStructure(branchEbit, 0u, 2u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::BranchWithEdtBit,
          "branch with E-bit rejected");

    ps2x::vu1::Vu1PairFlags clipFcset{};
    clipFcset.writesClip = true;
    clipFcset.writesFcset = true;
    Check(ps2x::vu1::ValidateVu1PairStructure(clipFcset, 0u, 2u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::ClipAndFcsetSamePair,
          "CLIP+FCSET same pair rejected");

    ps2x::vu1::Vu1PairFlags rwHazard{};
    rwHazard.hasRwHazard = true;
    Check(ps2x::vu1::ValidateVu1PairStructure(rwHazard, 0u, 2u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::UpperLowerReadWriteHazard,
          "upper/lower RW hazard rejected");

    // 3) 同 VF 上下位写掩码：相同 VF 时下位写被上位覆盖的 lane 抑制。
    const uint8_t maskSame = ps2x::vu1::ComputeLowerVfWriteMaskAfterUpper(5u, 0b1111u, 5u, 0b1111u);
    Check(maskSame == 0u, "same VF lower mask suppressed to 0");
    const uint8_t maskDiff = ps2x::vu1::ComputeLowerVfWriteMaskAfterUpper(4u, 0b1010u, 5u, 0b1100u);
    Check(maskDiff == 0b1100u, "different VF lower mask kept");
    const uint8_t maskVf00 = ps2x::vu1::ComputeLowerVfWriteMaskAfterUpper(5u, 0xFu, 0u, 0xFu);
    Check(maskVf00 == 0u, "VF00 never writable");

    // 4) lane 推测：req 必须全部在 known 内。
    Check(ps2x::vu1::AreSpeculatedLanesSatisfied(0b1010u, 0b1111u), "speculated lanes satisfied");
    Check(!ps2x::vu1::AreSpeculatedLanesSatisfied(0b1100u, 0b0011u), "unsatisfied lanes detected");

    // 5) UndoLog：记录两份 qword，改坏后逆序回滚应恢复原始字节。
    // 注意：UndoLog 索引的是 16KB(1024 qword) VU1 数据内存，mem 必须按此尺寸分配，
    // 否则 RecordBeforeWrite/Rollback 的 qwordIndex*16 寻址会越界栈内存。
    std::array<uint8_t, ps2x::vu1::kVu1DataMemBytes> mem{};
    for (uint32_t i = 0u; i < ps2x::vu1::kVu1DataMemBytes; ++i) mem[i] = static_cast<uint8_t>(i & 0xFFu);
    ps2x::vu1::Vu1QwordUndoLog log;
    log.BeginRun(2u);
    const uint32_t qA = 10u, qB = 20u;
    const size_t offA = static_cast<size_t>(qA) * 16u;
    const size_t offB = static_cast<size_t>(qB) * 16u;
    const uint8_t origA = mem[offA], origB = mem[offB];
    log.RecordBeforeWrite(mem.data(), qA);
    log.RecordBeforeWrite(mem.data(), qB);
    mem[offA] = 0x7Fu; mem[offA + 1] = 0x7Fu; mem[offB] = 0x7Fu;
    const bool rolled = log.RollbackAndReturnFalse(mem.data());
    Check(!rolled && mem[offA] == origA && mem[offB] == origB, "undo log rollback restores bytes");

    const bool pass = g_failures == 0;
    std::printf("[vu1] STATUS: %s (failures=%d)\n", pass ? "PASS" : "FAIL", g_failures);
    return pass ? 0 : 3;
}

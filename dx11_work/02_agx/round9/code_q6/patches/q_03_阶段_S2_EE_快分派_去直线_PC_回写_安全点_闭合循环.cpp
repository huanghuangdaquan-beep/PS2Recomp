// 落点：ps2xRecomp/src/lib/function_emitter.cpp
// 插入位置：指令发射主循环之前（匿名命名空间内）+ 替换原逐指令发射 ctx->pc = addr; 的代码块
#include "runtime/ee_recomp_config.h"

namespace
{
// 判断当前指令是否必须在其执行前精确物化 ctx->pc
// 规则：只有非控制流、非系统调用/异常、非 COP0 特权变更、非块入口标签的直线指令才可省略
bool MustMaterializePcBeforeInst(bool isBlockEntry,
                                 bool isBranchOrJump,
                                 bool isDelaySlot,
                                 bool isSyscallOrBreak,
                                 bool isCop0StateWrite,
                                 bool mayFaultOrMmio) noexcept
{
    if (isBlockEntry || isBranchOrJump || isDelaySlot)
        return true;
    if (isSyscallOrBreak || isCop0StateWrite || mayFaultOrMmio)
        return true;
    return false;
}

// 在回边（targetPc <= currentPc）或函数出口发射安全点轮询代码
// 安全点严格落在基本块边界，绝不插在指令或延迟槽中间
void EmitBackedgeSafepoint(std::ostream &out,
                           uint32_t nextPc,
                           uint32_t blockCycles,
                           const ps2x::ee::EeRecompConfig &cfg)
{
    if (!cfg.safepoints)
        return;
    out << "    // [S2-Safepoint] 基本块回边检查：先累计周期，再无锁探测紧急事件或切片耗尽\n";
    out << "    hotSliceCycles += " << blockCycles << "u;\n";
    out << "    if (hotSliceCycles >= hotSliceLimit || safepointCtrl.hasUrgentEvent()) {\n";
    out << "        ctx->pc = 0x" << std::hex << nextPc << std::dec << "u;\n";
    out << "        if (hotSliceCycles >= hotSliceLimit) {\n";
    out << "            safepointCtrl.raiseFlag(ps2x::ee::kSafepointSliceExpired);\n";
    out << "        }\n";
    out << "        safepointCtrl.safepointHits.fetch_add(1ull, std::memory_order_relaxed);\n";
    out << "        return;\n";
    out << "    }\n";
}
} // namespace

// 替换原指令发射循环中的 PC 写回段：
void EmitInstructionPcUpdate(std::ostream &out,
                             uint32_t instAddr,
                             bool isBlockEntry,
                             bool isBranchOrJump,
                             bool isDelaySlot,
                             bool isSyscallOrBreak,
                             bool isCop0StateWrite,
                             bool mayFaultOrMmio)
{
    const auto &cfg = ps2x::ee::GetEeRecompConfigOnce();
    // 开关关闭时，逐字保持旧版每条指令都写回 ctx->pc，确保与基线 100% 字节一致
    if (!cfg.fastDispatch ||
        MustMaterializePcBeforeInst(isBlockEntry, isBranchOrJump, isDelaySlot,
                                    isSyscallOrBreak, isCop0StateWrite, mayFaultOrMmio))
    {
        out << "    ctx->pc = 0x" << std::hex << instAddr << std::dec << "u;\n";
    }
}
// round8 项1：EE 函数表 / 调度对照自检（headless，不 initialize 建窗口/音频）。
// 固化基线口径：
//  - 未命中地址 hasFunction=false；表外地址 replaceFunction 拒绝；
//  - lookupFunction 返回非空 missing 桩；调用后按策略回写 ctx->pc；
//  - dispatchGuestBranch：DirectJump 未命中 -> pc=targetPc 返回 false；
//    DirectCall 未命中 -> SkipCallDebug 回 fallthroughPc 返回 true；
//    ContinueToTarget 留在 targetPc 返回 false。
// 不接入任何新快路径；本程序只验证既有函数表/调度语义。
#include "ps2_runtime.h"

#include <cstdio>
#include <cstdint>
#include <cstring>

// 基线为空函数表桩：真实生成的重编译表由离线 recomp 工具链在目标游戏源码中产出，
// headless 自检不链接该生成单元；这里提供零槽位定义满足链接，语义上等价于"表外地址"。
const uint32_t g_ps2RecompiledFunctionTableBase = 0u;
const uint32_t g_ps2RecompiledFunctionTableEnd = 0u;
const uint32_t g_ps2RecompiledFunctionTableSlotCount = 0u;
PS2Runtime::RecompiledFunction g_ps2RecompiledFunctionTable[1] = {};

namespace
{
int g_failures = 0;

void Check(bool cond, const char *name)
{
    std::printf("[ee-table] %-44s %s\n", name, cond ? "OK" : "FAIL");
    if (!cond) ++g_failures;
}

void StubTarget(uint8_t *, R5900Context *, PS2Runtime *) {}

} // namespace

int main()
{
    std::printf("[ee-table] main entered (headless, no initialize)\n");

    PS2Runtime rt;
    R5900Context ctx;

    constexpr uint32_t kTarget = 0x00100000u;
    constexpr uint32_t kSource = 0x00100010u;
    constexpr uint32_t kFallthrough = 0x00100014u;

    // 1) 表外地址：hasFunction 必须为 false，replaceFunction 必须拒绝。
    Check(!rt.hasFunction(kTarget), "unknown address hasFunction=false");
    Check(!rt.replaceFunction(kTarget, &StubTarget), "outside-table replaceFunction rejected");

    // 2) lookupFunction 未命中返回非空 missing 桩；直接调用后 ContinueToTarget 留在 targetPc。
    rt.setMissingFunctionPolicy(PS2Runtime::MissingFunctionPolicy::ContinueToTarget);
    const PS2Runtime::RecompiledFunction missing = rt.lookupFunction(kTarget);
    Check(missing != nullptr, "missing lookupFunction returns non-null stub");
    ctx.pc = kTarget;
    missing(nullptr, &ctx, &rt);
    Check(ctx.pc == kTarget, "ContinueToTarget leaves pc on targetPc");

    // 3) dispatchGuestBranch DirectJump 未命中：pc=targetPc，返回 false。
    ctx.pc = kSource;
    const bool jmp = rt.dispatchGuestBranch(nullptr, &ctx, kTarget, kSource, kFallthrough,
                                            PS2Runtime::GuestBranchKind::DirectJump, "selfcheck-jump");
    Check(!jmp && ctx.pc == kTarget, "DirectJump missing -> pc=targetPc return false");

    // 4) DirectCall 未命中 + SkipCallDebug：pc=fallthroughPc，返回 true。
    rt.setMissingFunctionPolicy(PS2Runtime::MissingFunctionPolicy::SkipCallDebug);
    ctx.pc = kSource;
    const bool callSkip = rt.dispatchGuestBranch(nullptr, &ctx, kTarget, kSource, kFallthrough,
                                                 PS2Runtime::GuestBranchKind::DirectCall, "selfcall-skip");
    Check(callSkip && ctx.pc == kFallthrough, "SkipCallDebug call -> pc=fallthroughPc return true");

    // 5) DirectCall 未命中 + ContinueToTarget：留在 targetPc，返回 false。
    rt.setMissingFunctionPolicy(PS2Runtime::MissingFunctionPolicy::ContinueToTarget);
    ctx.pc = kSource;
    const bool callCont = rt.dispatchGuestBranch(nullptr, &ctx, kTarget, kSource, kFallthrough,
                                                 PS2Runtime::GuestBranchKind::DirectCall, "selfcall-cont");
    Check(!callCont && ctx.pc == kTarget, "ContinueToTarget call -> pc=targetPc return false");

    // 6) 策略回读一致；missing 计数可复位。
    Check(rt.missingFunctionPolicy() == PS2Runtime::MissingFunctionPolicy::ContinueToTarget,
          "policy roundtrip readback matches");
    rt.resetMissingFunctionReportOnce();

    const bool pass = g_failures == 0;
    std::printf("[ee-table] STATUS: %s (failures=%d)\n", pass ? "PASS" : "FAIL", g_failures);
    return pass ? 0 : 3;
}

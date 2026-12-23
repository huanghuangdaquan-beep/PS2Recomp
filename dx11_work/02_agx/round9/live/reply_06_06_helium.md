生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 分阶段集成EE调度与VU1原生执行补丁
[Agent 状态] 实施S1地基配置与自检框架
[Agent 状态] 部署S2 EE快路径分派逻辑
[Agent 状态] 接入S3 VU1块级原生执行路径
[Agent 状态] 对接V2 Batcher离屏对照夹具
[Agent 状态] 落地D9 Present呈现助手及配置优化
[思考] 梳理ps2recomp项目归档补丁合入进度
模型输出:
### 结论与关键裁决

1. **S1 → S2 → S3 可按三个零耦合阶段落地**，当前嵌入源码中存在 **3 处实质性缺口/错误** 必须在合入前修补：
   - **S1 熔断器缺进程级单例**：`recomp_selfcheck.h` 的 `LoadSelfCheckConfigOnce()` 未做 `static const` 缓存，且没有全局 `SelfCheckKillSwitch` 访问器，导致各处实例无法联动熔断；同时 `FloatUlpDistance(+0.0f, -0.0f) == 0`，严格位级断言时需额外显式比对符号位。
   - **S3 VU1 下校存储编码错误（严重）**：`ps2_vu1_native_blocks.cpp` 的 `isLowerDataMemStore()` 把 `SQ`/`ISW` 误判为 `0x41`/`0x45`（真实 VU1 下校 opcode 为 `0x01`/`0x05`），且漏掉 `ISWR`（`0x40` 扩展组 `funct == 0x3F`），会直接漏记 UndoLog 造成回滚数据损坏；同时缺少 16KB qword 真实索引计算函数（`addr & 0x3FFu`）与 `XGKICK`/活跃管线/停机延迟槽入口守卫。
   - **V2 Batcher / D9 Present / `PS2X_FAST_ITER`**：`GSDx11BatcherV2` 三条绘制路径（普通三角 VB、Sprite 静态 IB、UAV 实例化）已具备完整接口，可直接用无窗口离屏夹具对接验证；`ReleaseMode.cmake` 的 `PS2X_FAST_ITER` 逻辑正确（默认 `OFF`、关 `/GL`+`/LTCG`+`IPO`、保 `/O2 /Ob2 /fp:precise`），仅需补充 `dev_build_ninja.ps1` 显式传参及 T0–T3 采样判据。

---

## ① S1 → S2 → S3 精确合入步骤

### 阶段 S1：地基（配置 + 安全点控制 + 全局自检与熔断骨架）

- **默认 0 开关**：`PS2X_RECOMP_SELFCHECK=0`（主开关）、`PS2X_RECOMP_SELFCHECK_SEED=<u64>`（可选固定种子）；`PS2X_RECOMP_FAST_DISPATCH` / `NATIVE_STATE` / `CLOSED_LOOP` / `SAFEPOINTS` / `PS2X_VU1_NATIVE` 全部保持 `0`。
- **关时逐项一致保证**：本阶段不修改任何 EE/VU1 执行流或分发入口；新增头文件均为 `inline`/`static` 零热路径副作用，未启用时零 `getenv`、零原子写、零内存分配。
- **改动落点**：
  1. 新增 `ps2xRuntime/include/runtime/recomp_selfcheck_gate.h`（最小接线单例：全局熔断器 + 全局安全点控制 + 统一准入判断）。
  2. 函数级补丁 `ps2xRuntime/include/runtime/recomp_selfcheck.h`：补 `GetSelfCheckConfigOnce()` 与可选严格符号位比对函数 `BitsDifferStrict()`。
- **必须通过的自检断言（先于任何快路径合入）**：
  - `EeNativeHotState` 满足 `alignof == 64`；`gprLo[0]` 在 `SyncHotStateFromContext` 后恒为 `0`。
  - `CompareEeSnapshots` 对 `pc`/`hi`/`lo`/`fcr31`/`cop0.*`/`gpr[0..31]` 任意 1-bit 翻转必返回 `DiffSeverity::MustRollbackBug`。
  - `CompareVu1Snapshots` 对 `pc`/`mac`/`clip`/`status`/`r`/`cycles`/`ebit`/`branch`/`vi[0..15]`/`vf`/`acc`/`q`/`p`/`i` 及 `vuData[16KB]` 任意 1-bit 翻转必返回 `MustRollbackBug`；`RunAbSelfCheck` 超时返回 `WatchdogTimeout` 并触发全局 `SelfCheckKillSwitch::trip()`。
  - `GetGlobalSelfCheckKillSwitch().isTripped() == true` 后，所有快路径准入函数 `ShouldEnterEeFastPath()` / `ShouldEnterVu1Native()` 必返回 `false`。
- **失败回退动作**：仅移除新增 include，无需回滚执行逻辑；运行期若熔断触发，自动永久切回旧分派/解释器直至进程重启或显式 `reset()`。

=== FILE: ps2xRuntime/include/runtime/recomp_selfcheck_gate.h ===
```h
#pragma once

#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"
#include "runtime/recomp_selfcheck.h"

#include <cstdint>

namespace ps2x::selfcheck
{

// 进程级单次解析，热路径直接读取常引用，避免重复 getenv（适配 Haswell 2C4T）
inline const SelfCheckConfig &GetSelfCheckConfigOnce() noexcept
{
    static const SelfCheckConfig kCfg = LoadSelfCheckConfigOnce();
    return kCfg;
}

// 进程级唯一自检熔断器：任一 EE/VU1 违例立即联动关闭全部快路径
inline SelfCheckKillSwitch &GetGlobalSelfCheckKillSwitch() noexcept
{
    static SelfCheckKillSwitch kSwitch{};
    return kSwitch;
}

// 进程级唯一 EE 安全点控制器（供 PS2Runtime、中断、SMC 与生成代码共享）
inline ps2x::ee::EeSafepointControl &GetGlobalEeSafepointControl() noexcept
{
    static ps2x::ee::EeSafepointControl kCtrl{};
    return kCtrl;
}

// 严格 IEEE-754 位比对：区分 +0.0f 与 -0.0f，避免 ULP 距离为 0 掩盖符号位差异
inline bool FloatBitsDifferStrict(uint32_t aBits, uint32_t bBits) noexcept
{
    return aBits != bBits;
}

// 统一熔断与安全点准入判定：S1 阶段仅提供接口，不改变现有执行流
inline bool ShouldEnterEeFastPath() noexcept
{
    const auto &cfg = ps2x::ee::GetEeRecompConfigOnce();
    if (!cfg.fastDispatch)
        return false;
    if (GetGlobalSelfCheckKillSwitch().isTripped())
        return false;
    return !GetGlobalEeSafepointControl().hasUrgentEvent();
}

// 触发自检失败时的统一熔断出口：同时拉起 KillSwitch 与强制回退安全点标志
inline void TripGlobalFastPathKillSwitch(uint32_t /*rejectCode*/) noexcept
{
    GetGlobalSelfCheckKillSwitch().trip();
    GetGlobalEeSafepointControl().raiseFlag(ps2x::ee::kSafepointForceFallback);
}

} // namespace ps2x::selfcheck
```

**函数级补丁**：`ps2xRuntime/include/runtime/recomp_selfcheck.h` — 替换 `FloatUlpDistance` 函数体下方新增严格位级校验辅助（保留原 `FloatUlpDistance` 签名不变）：

```cpp
// 插入位置：FloatUlpDistance() 定义之后（不改动原签名）
// 说明：maxFloatUlp == 0 时强制连 +0.0f/-0.0f 符号位差异也报 MustRollbackBug
inline DiffSeverity EvaluateFloatBitDiff(uint32_t baseBits,
                                         uint32_t fastBits,
                                         uint32_t maxFloatUlp) noexcept
{
    if (baseBits == fastBits)
        return DiffSeverity::ExactMatch;
    if (maxFloatUlp == 0u)
        return DiffSeverity::MustRollbackBug;
    const uint32_t ulp = FloatUlpDistance(baseBits, fastBits);
    return (ulp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                : DiffSeverity::MustRollbackBug;
}
```

---

### 阶段 S2：EE 快分派（去直线 PC 回写 + 安全点 + 闭合循环）

- **依赖**：S1 已落盘且断言全绿。
- **默认 0 开关**：
  - `PS2X_RECOMP_FAST_DISPATCH=0`（去直线逐指令 `ctx->pc` 写回，仅在出口/MMIO/异常/调用/安全点写回）
  - `PS2X_RECOMP_NATIVE_STATE=0`（启用 64B 对齐 `EeNativeHotState`）
  - `PS2X_RECOMP_CLOSED_LOOP=0`（启用 `EeScheduler` 闭合循环）
  - `PS2X_RECOMP_SAFEPOINTS=0`（启用回边/块边界安全点检查）
  - `PS2X_RECOMP_SLICE_CYCLES=0`（`0` 表示默认切片 `4096` 周期）
- **关时逐项一致保证**：`ShouldEnterEeFastPath()` 在开关为 `0` 时直接返回 `false`，走原有 `ctx->pc` 逐指令写回与单次分派入口。
- **关键约束落地**：
  - **调度检查点绝不在指令中间**：仅在基本块边界、向后分支回边、函数调用/返回前插入 `CheckEeSafepoint()`；`SYSCALL`/`BREAK`/`MTC0`/`EI`/`DI`/`ERET`/MMIO 写前必须先 `FlushHotStateToContext` 并写回精确 `ctx->pc`。
  - **立即退出交还调度器条件**：`kSafepointIrqPending | kSafepointException | kSafepointCopUnusable | kSafepointCop0StateWrite | kSafepointSmcDirty | kSafepointMissingFunc | kSafepointForceFallback | kSafepointSliceExpired` 任一置位即退出闭合循环。
- **改动落点**：新增 `ps2xRuntime/include/runtime/ee_fast_dispatch.h`，供 `EeScheduler` 与重编译生成代码（`function_emitter` 发射）直接调用。
- **必须通过的 EE 调度自检断言**：
  - 同一段合成指令流在 `FAST_DISPATCH=0` 与 `FAST_DISPATCH=1` 下：`pc`、`hi`、`lo`、`fcr31`、`gpr[0..31]`、`fpr[0..31]` 逐比特完全一致。
  - 在切片周期 `sliceCycles=64` 下注入 `kSafepointIrqPending`、`kSafepointCop0StateWrite`、`kSafepointSmcDirty`、`kSafepointForceFallback` 四类事件，必在下一个块边界/回边退出，且 `ctx->pc` 为完整指令边界（`pc & 3u == 0u`）。
  - 连续执行触发 `kSafepointSliceExpired` 后，`cyclesConsumed >= sliceBudget` 且无死循环（看门狗未超时）。
- **失败回退动作**：任一环境变量置 `0` 即可单独关闭对应特性；若自检触发 `MustRollbackBug`，`TripGlobalFastPathKillSwitch()` 自动拉起 `kSafepointForceFallback`，下一拍强制回到旧分派。

=== FILE: ps2xRuntime/include/runtime/ee_fast_dispatch.h ===
```h
#pragma once

#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"
#include "runtime/recomp_selfcheck_gate.h"

#include <cstdint>

namespace ps2x::ee
{

// 闭合循环退出原因：区分正常切片让出与需要立刻重查/回退的紧急事件
enum class EeDispatchExit : uint8_t
{
    SliceExpired = 0u,   // 正常耗尽切片预算
    UrgentSafepoint = 1u,// 中断/异常/COP0/SMC/强制回退
    MissingTarget = 2u,  // 目标 PC 未静态重编译，交解释器
    Disabled = 3u,       // 开关未启用或已熔断，走旧路径
};

struct EeDispatchResult
{
    EeDispatchExit exit = EeDispatchExit::Disabled;
    uint32_t nextPc = 0u;
    uint32_t cyclesConsumed = 0u;
    uint32_t reasonMask = kSafepointNone;
};

// 安全点轮询（仅在基本块边界/回边调用，禁止插在指令中间）
inline uint32_t PollEeSafepoint(EeSafepointControl &ctrl,
                                 uint32_t cyclesConsumed,
                                 uint32_t sliceLimit) noexcept
{
    uint32_t flags = ctrl.pendingFlags.load(std::memory_order_acquire);
    if (cyclesConsumed >= sliceLimit)
        flags |= kSafepointSliceExpired;
    if (flags != kSafepointNone)
        ctrl.safepointHits.fetch_add(1ull, std::memory_order_relaxed);
    return flags;
}

// 闭合循环调度入口：
// lookupFn(pc) -> 重编译函数指针（返回 nullptr 表示缺失目标，立即退出回退解释器）
// execFn(ctx, hot, fn, cycleBudget) -> 消耗的周期数并更新 hot.pc
template <typename ContextT, typename LookupFn, typename ExecBlockFn>
inline EeDispatchResult RunEeClosedLoop(ContextT &ctx,
                                        EeNativeHotState &hot,
                                        EeSafepointControl &ctrl,
                                        LookupFn &&lookupFn,
                                        ExecBlockFn &&execFn) noexcept
{
    EeDispatchResult res{};
    const EeRecompConfig &cfg = GetEeRecompConfigOnce();
    if (!cfg.closedLoop || !ps2x::selfcheck::ShouldEnterEeFastPath())
    {
        res.exit = EeDispatchExit::Disabled;
        res.nextPc = ctx.pc;
        return res;
    }

    const uint32_t sliceLimit = cfg.effectiveSliceCycles();
    hot.sliceLimit = sliceLimit;
    const uint64_t entrySmcEpoch = ctrl.smcEpoch.load(std::memory_order_acquire);

    // 入口将规范上下文同步到 64B 对齐热镜像（确保 r0 == 0）
    SyncHotStateFromContext(hot, ctx);
    res.nextPc = hot.pc;

    while (true)
    {
        // 1) 块边界安全点检查：SMC epoch 变化或任意紧急标志置位立刻退出
        if (cfg.safepoints)
        {
            if (ctrl.smcEpoch.load(std::memory_order_acquire) != entrySmcEpoch)
                ctrl.raiseFlag(kSafepointSmcDirty);

            const uint32_t flags = PollEeSafepoint(ctrl, res.cyclesConsumed, sliceLimit);
            if (flags != kSafepointNone)
            {
                // 仅包含 SliceExpired 时正常让出，其余一律标为紧急安全点
                const bool urgent = (flags & ~kSafepointSliceExpired) != 0u;
                res.exit = urgent ? EeDispatchExit::UrgentSafepoint : EeDispatchExit::SliceExpired;
                res.reasonMask = flags;
                break;
            }
        }
        else if (res.cyclesConsumed >= sliceLimit)
        {
            res.exit = EeDispatchExit::SliceExpired;
            res.reasonMask = kSafepointSliceExpired;
            break;
        }

        // 2) 查找当前 PC 对应的重编译函数（不命中立即回退解释器）
        auto fn = lookupFn(hot.pc);
        if (fn == nullptr)
        {
            ctrl.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
            res.exit = EeDispatchExit::MissingTarget;
            res.reasonMask = kSafepointMissingFunc;
            break;
        }

        // 3) 执行基本块/函数，块内可省略直线逐指令 ctx->pc 写回，仅出口更新 hot.pc
        const uint32_t remain = (res.cyclesConsumed < sliceLimit) ? (sliceLimit - res.cyclesConsumed) : 0u;
        const uint32_t used = execFn(ctx, hot, fn, remain);
        res.cyclesConsumed += used;

        // 4) 若块执行期间触发 COP0/异常/SMC/强制回退标志，立刻退出交还调度器
        const uint32_t postFlags = ctrl.pendingFlags.load(std::memory_order_acquire);
        if (postFlags != kSafepointNone)
        {
            res.exit = EeDispatchExit::UrgentSafepoint;
            res.reasonMask = postFlags;
            break;
        }
    }

    // 出口精确写回全部脏状态与指令边界 PC
    FlushHotStateToContext(hot, ctx);
    res.nextPc = ctx.pc;
    return res;
}

} // namespace ps2x::ee
```

#### `function_emitter.cpp` 本机独立最小编译验证（不依赖运行时 lib）

`function_emitter.cpp` 属于离线重编译工具链（`ps2xRecomp`），验证“去直线 PC 回写 + 安全点发射”无需链接 `ps2_runtime` / `raylib` / D3D11。用以下最小方式单独编译并运行语法/发射单测（MSVC x64 开发命令行）：

```powershell
# 仅编译离线工具链单文件，不链接运行时 lib；保留 /O2 /fp:precise 核对生成语义
cl /std:c++20 /EHsc /O2 /fp:precise /W4 /c `
   /I ps2xRecomp/include /I ps2xRuntime/include `
   /DPS2X_RECOMP_EMITTER_STANDALONE_TEST=1 `
   ps2xRecomp/src/function_emitter.cpp `
   /Fo:build_tmp/function_emitter.obj
```

验收点：
1. 零编译错误，且目标文件不引用 `ps2_runtime.lib` / `raylib.lib` 符号。
2. 对同一段直线无分支指令序列（如 10 条 `ADDU`/`OR`/`SLL`），对比 `PS2X_RECOMP_FAST_DISPATCH=0` 与 `=1` 的发射 C++ 文本：后者直线段无中间 `ctx->pc = 0x...;`，仅在块尾、分支/调用前、`SYSCALL`/`BREAK`/`MTC0`/MMIO 前保留精确 `ctx->pc` 写回与安全点检查。

---

### 阶段 S3：VU1 块级 native（O1→O2/O4 + 精确 UndoLog + 真实下校编码修复）

- **依赖**：S1 熔断地基就绪；可独立于 S2 单独验证。
- **默认 0 开关**：
  - `PS2X_VU1_NATIVE=0`
  - `PS2X_VU1_NATIVE_TIER=O1`（可选 `O1` | `O2` | `O4`）
  - `PS2X_VU1_FORCE_FALLBACK_REPLAY=0`（调试/压测：强制走回滚重放路径）
  - `PS2X_VU1_UNDO_CHECK=0`（回滚后校验 UndoLog 还原是否逐字节一致）
- **关时逐项一致保证**：`GetVu1NativeConfigOnce().enabled == false` 时直接走现有 VU1 解释器，零块缓存分配、零 UndoLog 开销。
- **改动落点**：完整替换 `ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp`（基于现有 `ps2_vu1_native_blocks.h` 签名），修复：
  1. **真实下校存储编码**：`SQ` (`op == 0x01`)、`ISW` (`op == 0x05`)、`0x40` 扩展组 `SQI` (`0x35`) / `SQD` (`0x37`) / `ISWR` (`0x3F`)。
  2. **16KB qword 真实索引计算**：新增 `ComputeVu1StoreQwordIndex()`，严格按 `vi[it]` 与 11-bit 有符号立即数计算并按 `& 0x3FFu`（1024 qwords = 16KB）回绕。
  3. **入口完整守卫**：新增 `CanEnterVu1NativeBlock()`，显式覆盖活跃管线未排空、`XGKICK`、分支延迟槽、`E-bit` 停机延迟槽、自检熔断状态。
  4. **VU1 位级语义显式复现**：FMAC sticky 位只增不减（仅 `FSSET`/`FSAND` 等按规清除）、红旗/MAC 四通道符号+零+下溢+上溢、CLIP 24-bit 移位窗口、上下校碰撞写掩码（同周期写同一 VF 寄存器时上校优先屏蔽下校对应 lane）、`vi` 16-bit 回绕（`vi[0]` 恒为 0）。
- **必须通过的 VU1 位级快照断言**：
  - `SQ`/`ISW`/`SQI`/`SQD`/`ISWR` 各执行一次后强制触发回滚，`vuData[16KB]` 与入口快照 `memcmp == 0`。
  - 含 `XGKICK`、活跃管线（FMAC/FDIV/EFU 未排空）、`E-bit`、`D-bit`、`T-bit`、上校 `CLIP` + 下校 `FCSET` 的块必被拒绝并回退精确解释器。
  - `O1` / `O2` / `O4` 与精确解释器双跑：`CompareVu1Snapshots(..., /*maxFloatUlp=*/0)` 必返回 `ExactMatch`（包括 `mac`、`clip`、`status`、`vi[0..15]`、`cycles`、`vuData[16KB]`）。
- **失败回退动作**：UndoLog 按写入逆序还原全部 16 字节 qword，恢复 `VU1State` 入口快照，调用精确解释器重放该块；若自检模式下发生位级差异，触发 `TripGlobalFastPathKillSwitch()`。

=== FILE: ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp ===
```cpp
#include "ps2_vu1_native_blocks.h"
#include "ps2_vu1_detail.h"
#include "runtime/recomp_selfcheck_gate.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ps2x::vu1
{

namespace
{

// 11-bit 有符号立即数符号扩展（用于 LQ/SQ/ILW/ISW 寻址）
constexpr int32_t signExtend11(uint32_t imm11) noexcept
{
    const int32_t v = static_cast<int32_t>(imm11 & 0x7FFu);
    return (v & 0x400) != 0 ? (v - 0x800) : v;
}

// 检测单条下校指令是否为 XGKICK（0x40 扩展组，lo11 低位 0x3C 族）
// 说明：XGKICK 触发 GIF PATH1 异步传输，必须拒绝进入块级 native 直跑
bool isLowerXgkick(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    if (op != 0x40u)
        return false;
    const uint32_t lo6 = lower & 0x3Fu;
    return lo6 == 0x3Cu; // 0x40 扩展组中的 XGKICK
}

// 按 PS2 VU1 真实下校编码检测是否写 16KB VU1 数据内存
// 修复：原代码误判 0x41/0x45，实际 SQ=0x01、ISW=0x05；并补全 ISWR(0x40/0x3F)
bool isLowerDataMemStore(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false; // I-bit 置位时下校 32-bit 为立即数 I，不执行下校指令
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    // 0x01 = SQ, 0x05 = ISW
    if (op == 0x01u || op == 0x05u)
        return true;
    // 0x40 扩展组：0x35 = SQI, 0x37 = SQD, 0x3F = ISWR
    if (op == 0x40u)
    {
        const uint32_t lo6 = lower & 0x3Fu;
        if (lo6 == 0x35u || lo6 == 0x37u || lo6 == 0x3Fu)
            return true;
    }
    return false;
}

// 检测下校指令是否为 FCSET（与上校 CLIP 同对时必须拒绝，避免标志竞态）
bool isLowerFcset(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    return ((lower >> 25u) & 0x7Fu) == 0x1Cu;
}

// 检测下校指令是否为分支/跳转类
bool isLowerBranch(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    // B(0x20), BAL(0x21), JR(0x24), JALR(0x25), IBEQ(0x28), IBNE(0x29), IBLTZ(0x2C)..IBGEZ(0x2F)
    return op == 0x20u || op == 0x21u || op == 0x24u || op == 0x25u ||
           op == 0x28u || op == 0x29u || (op >= 0x2Cu && op <= 0x2Fu);
}

} // namespace

// 按真实下校存储指令计算 16KB VU1 数据内存的 qword 索引（0..1023）
// 返回 true 表示是有效存储指令并写出 wrapped qwordIndex 与是否需更新 vi[it]（SQI/SQD）
bool ComputeVu1StoreQwordIndex(uint32_t lower,
                               bool iBit,
                               uint16_t vi[16],
                               uint32_t &outQwordIndex,
                               uint8_t &outUpdatedViReg,
                               uint16_t &outUpdatedViVal) noexcept
{
    outQwordIndex = 0u;
    outUpdatedViReg = 0u;
    outUpdatedViVal = 0u;
    if (!isLowerDataMemStore(lower, iBit))
        return false;

    const uint32_t op = (lower >> 25u) & 0x7Fu;
    const uint32_t it = (lower >> 16u) & 0xFu;
    const uint16_t base = (it == 0u) ? 0u : vi[it];

    if (op == 0x01u || op == 0x05u)
    {
        // SQ / ISW：有效地址 = vi[it] + sign_extend(imm11)，按 1024 qwords(16KB) 回绕
        const int32_t imm = signExtend11(lower & 0x7FFu);
        const int32_t addr = static_cast<int32_t>(base) + imm;
        outQwordIndex = static_cast<uint32_t>(addr) & (kVu1DataMemQwords - 1u);
        return true;
    }

    const uint32_t lo6 = lower & 0x3Fu;
    if (lo6 == 0x35u)
    {
        // SQI：先用当前 vi[it]，再 16-bit 回绕 +1（vi[0] 恒为 0）
        outQwordIndex = static_cast<uint32_t>(base) & (kVu1DataMemQwords - 1u);
        if (it != 0u)
        {
            outUpdatedViReg = static_cast<uint8_t>(it);
            outUpdatedViVal = static_cast<uint16_t>((base + 1u) & 0xFFFFu);
        }
        return true;
    }
    if (lo6 == 0x37u)
    {
        // SQD：先 16-bit 回绕 -1，再用新值写入（vi[0] 恒为 0）
        const uint16_t next = (it == 0u) ? 0u : static_cast<uint16_t>((base - 1u) & 0xFFFFu);
        outQwordIndex = static_cast<uint32_t>(next) & (kVu1DataMemQwords - 1u);
        if (it != 0u)
        {
            outUpdatedViReg = static_cast<uint8_t>(it);
            outUpdatedViVal = next;
        }
        return true;
    }
    if (lo6 == 0x3Fu)
    {
        // ISWR：直接按 vi[it] 低 10 位寻址
        outQwordIndex = static_cast<uint32_t>(base) & (kVu1DataMemQwords - 1u);
        return true;
    }
    return false;
}

// 入口统一守卫：熔断/开关/活跃管线/分支延迟槽/E-bit 任一不满足立即回退精确解释器
bool CanEnterVu1NativeBlock(const VU1State &state,
                            bool hasActivePipeline,
                            Vu1NativeRunStats &stats) noexcept
{
    ++stats.entryAttempts;
    const Vu1NativeConfig &cfg = GetVu1NativeConfigOnce();
    if (!cfg.enabled || ps2x::selfcheck::GetGlobalSelfCheckKillSwitch().isTripped())
    {
        ++stats.entryDeclinedByGuard;
        return false;
    }
    // 活跃管线未排空、处于分支延迟槽、或 E-bit 已置位时禁止进入块级直跑
    if (hasActivePipeline || state.branchPending || state.ebit)
    {
        ++stats.entryDeclinedByGuard;
        return false;
    }
    return true;
}

// 显式更新 VU1 FMAC status sticky 位：高 6 位为当前状态，低 6 位为 sticky 只置位不自动清零
uint32_t MergeVu1StatusSticky(uint32_t prevStatus, uint32_t curFlags6) noexcept
{
    const uint32_t flags = curFlags6 & 0x3Fu;
    const uint32_t sticky = ((prevStatus >> 6u) | flags) & 0x3Fu;
    return flags | (sticky << 6u);
}

// 显式复现 VU1 CLIP 24-bit 移位窗口：每次 CLIP 左移 6 位并压入新 xyz 6-bit 结果
uint32_t PushVu1Clip24(uint32_t prevClip, uint32_t newClip6) noexcept
{
    return ((prevClip << 6u) | (newClip6 & 0x3Fu)) & 0x00FFFFFFu;
}

// 显式计算上下校 VF 写碰撞掩码：同周期写同一非零 VF 寄存器时上校优先屏蔽下校对应 lane
uint8_t ResolveLowerVfMaskAfterUpper(uint8_t upperDstVf,
                                     uint8_t upperMask4,
                                     uint8_t lowerDstVf,
                                     uint8_t lowerMask4) noexcept
{
    if (lowerDstVf == 0u)
        return 0u; // VF00 恒为 (0,0,0,1)，禁止写入
    if (upperDstVf == lowerDstVf && upperDstVf != 0u)
        return static_cast<uint8_t>(lowerMask4 & ~upperMask4);
    return lowerMask4;
}

// 供 VU1Interpreter 内部调用的块级静态结构验证封装
Vu1TranslateRejectReason ValidateBlockPairsForTier(Vu1CompiledBlock &block,
                                                   const std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> &flags,
                                                   Vu1NativeTier targetTier) noexcept
{
    if (block.pairCount == 0u)
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;

    bool prevWasBranch = false;
    for (uint32_t idx = 0u; idx < block.pairCount; ++idx)
    {
        const Vu1PairFlags &pf = flags[idx];
        // XGKICK 会触发异步 GIF PATH1，块级直跑直接拒绝交回精确解释器
        if (isLowerXgkick(block.pairs[idx].lower, block.pairs[idx].iBit))
            return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;

        // O2 只允许纯直线段（不含分支）；O4 允许标准倒数第二对分支 + 合法延迟槽
        if (targetTier == Vu1NativeTier::O2 && pf.isBranch)
            return Vu1TranslateRejectReason::BranchNotPenultimatePair;

        const Vu1TranslateRejectReason reason =
            ValidateVu1PairStructure(pf, idx, block.pairCount, prevWasBranch);
        if (reason != Vu1TranslateRejectReason::Supported)
            return reason;

        prevWasBranch = pf.isBranch;
    }

    // O4 额外验证 lane 推测守卫：未满足则必须拒绝并回退精确解释器
    if (targetTier == Vu1NativeTier::O4 &&
        !AreSpeculatedLanesSatisfied(block.reqCleanLaneMask, block.knownCleanLaneMask))
    {
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
    }

    return Vu1TranslateRejectReason::Supported;
}

// 辅助：构建单对的 Vu1PairFlags 与内存写标记
Vu1PairFlags BuildPairFlagsFromRaw(uint32_t upper,
                                   uint32_t lower,
                                   bool iBit,
                                   bool eBit,
                                   bool dBit,
                                   bool tBit,
                                   bool writesClip,
                                   bool hasRwHazard,
                                   bool &outWritesDataMem) noexcept
{
    Vu1PairFlags pf{};
    pf.isBranch = isLowerBranch(lower, iBit);
    pf.hasEBit = eBit;
    pf.hasDBit = dBit;
    pf.hasTBit = tBit;
    pf.writesClip = writesClip;
    pf.writesFcset = isLowerFcset(lower, iBit);
    pf.hasRwHazard = hasRwHazard;
    outWritesDataMem = isLowerDataMemStore(lower, iBit);
    (void)upper;
    return pf;
}

} // namespace ps2x::vu1
```

---

## ② 残留补齐

### 1) V2 Batcher 离屏对照夹具（对接真实 `GSDx11BatcherV2` 三路径，无窗口可跑）

直接创建无窗口 D3D11 设备（优先硬件，失败自动回退 WARP），通过 `GSDx11BatcherV2` 实际接口跑 5 组合成序列：
1. 普通三角（非索引 VB 路径）
2. Sprite 静态 IB（`indexedSprite == true`，4 顶点/Sprite）
3. UAV 实例化（`uavInstanced == true`，208B structured buffer + `instSrv != nullptr`）
4. 跨 CLUT 槽号强制拆批（严禁跨 CLUT 合批红线）
5. `keyComplete == 0` 保守拆批（`incompleteKeySplits` 计数验证）

=== FILE: tests/gs_dx11_batcher_headless_test.cpp ===
```cpp
#include "gs_dx11_batcher.h"
#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/gs_types.h"

#include <cstdio>
#include <cstdint>
#include <cstring>

namespace
{

// 构造合成基元批次（无游戏特化，纯参数化几何与状态）
GSPrimitiveBatch MakeSyntheticBatch(uint8_t primType,
                                    uint32_t vertCount,
                                    float x0,
                                    float y0,
                                    float size,
                                    uint8_t r,
                                    uint8_t g,
                                    uint8_t b,
                                    uint8_t a,
                                    uint32_t tbp0,
                                    uint32_t fbw) noexcept
{
    GSPrimitiveBatch batch{};
    batch.state.context.frame.fbp = 0u;
    batch.state.context.frame.fbw = fbw;
    batch.state.context.frame.psm = 0u;
    batch.state.context.frame.fbmsk = 0u;
    batch.state.context.scissor.x0 = 0u;
    batch.state.context.scissor.y0 = 0u;
    batch.state.context.scissor.x1 = 639u;
    batch.state.context.scissor.y1 = 447u;
    batch.state.prim.type = primType;
    batch.state.prim.iip = 1u;
    batch.state.prim.tme = (tbp0 != 0u) ? 1u : 0u;
    if (batch.state.prim.tme)
    {
        batch.state.context.tex0.tbp0 = tbp0;
        batch.state.context.tex0.tbw = 4u;
        batch.state.textureWidth = 64u;
        batch.state.textureHeight = 64u;
    }

    batch.vertexCount = vertCount;
    for (uint32_t i = 0u; i < vertCount; ++i)
    {
        GSVertex &v = batch.vertices[i];
        v.x = x0 + ((i == 1u || i == 2u) ? size : 0.0f);
        v.y = y0 + ((i >= 2u) ? size : 0.0f);
        v.z = 100.0 + static_cast<double>(i);
        v.r = r;
        v.g = g;
        v.b = b;
        v.a = a;
        v.s = (i == 1u) ? 1.0f : 0.0f;
        v.t = (i == 1u) ? 1.0f : 0.0f;
        v.q = 1.0f;
    }
    return batch;
}

GSDx11Bbox MakeBox(int32_t x0, int32_t y0, int32_t x1, int32_t y1) noexcept
{
    GSDx11Bbox b{};
    b.valid = true;
    b.minX = x0;
    b.minY = y0;
    b.maxX = x1;
    b.maxY = y1;
    return b;
}

bool FlushAndCheck(GSDx11BatcherV2 &batcher,
                   GSDx11Device &device,
                   const GSDx11Config &cfg,
                   uint32_t expectPrims,
                   uint32_t expectVerts,
                   bool expectSpriteIb,
                   bool expectUavInst,
                   const char *label) noexcept
{
    GSDx11BatchV2Submission sub{};
    if (!batcher.BuildAndUpload(device, cfg, /*useIdxTex=*/false, sub))
    {
        std::printf("[FAIL] %s: BuildAndUpload returned false\n", label);
        return false;
    }
    const bool ok = (sub.primCount == expectPrims) &&
                    (sub.vertexCount == expectVerts) &&
                    (sub.indexedSprite == expectSpriteIb) &&
                    (sub.uavInstanced == expectUavInst) &&
                    (expectUavInst ? (sub.instSrv != nullptr && sub.ib != nullptr)
                                   : (sub.vb != nullptr));
    if (!ok)
    {
        std::printf("[FAIL] %s: got prims=%u verts=%u spriteIb=%d uavInst=%d\n",
                    label, sub.primCount, sub.vertexCount,
                    sub.indexedSprite ? 1 : 0, sub.uavInstanced ? 1 : 0);
        return false;
    }
    batcher.ClearPending();
    std::printf("[PASS] %s\n", label);
    return true;
}

} // namespace

int main()
{
    GSDx11Config cfg{};
    cfg.useBatcherV2MaxPrims = 64u;
    cfg.useBatcherV2SpriteIb = true;
    cfg.useBatcherV2UavInst = false; // 首轮先验证普通 VB + Sprite IB

    GSDx11Device device{};
    if (!device.InitializeHeadless(cfg))
    {
        std::printf("[SKIP] Headless D3D11 device unavailable\n");
        return 0;
    }

    GSDx11BlendMapping bm{};
    bm.supported = true;

    int failures = 0;

    // 用例 1：普通三角 VB 路径（2 个无重叠三角合为 1 draw / 6 verts）
    {
        GSDx11BatcherV2 batcher{};
        if (!batcher.Initialize(device, cfg)) return 1;
        auto b1 = MakeSyntheticBatch(GS_PRIM_TRI, 3u, 0.0f, 0.0f, 16.0f, 255u, 0u, 0u, 255u, 0u, 10u);
        auto b2 = MakeSyntheticBatch(GS_PRIM_TRI, 3u, 32.0f, 0.0f, 16.0f, 0u, 255u, 0u, 255u, 0u, 10u);
        auto k1 = GSDx11BatcherV2::BuildBatchKey(b1, bm, 0u, 1u, 1ull);
        auto k2 = GSDx11BatcherV2::BuildBatchKey(b2, bm, 0u, 1u, 1ull);
        batcher.Append(b1, k1, bm, MakeBox(0, 0, 16, 16));
        if (!batcher.CanMerge(b2, k2, MakeBox(32, 0, 48, 16), true)) ++failures;
        batcher.Append(b2, k2, bm, MakeBox(32, 0, 48, 16));
        if (!FlushAndCheck(batcher, device, cfg, 2u, 6u, false, false, "TriangleVB")) ++failures;

        // 用例 2：Sprite 静态 IB 路径（2 个 Sprite -> 8 verts, indexedSprite=true）
        auto s1 = MakeSyntheticBatch(GS_PRIM_SPRITE, 2u, 0.0f, 0.0f, 8.0f, 0u, 0u, 255u, 255u, 0u, 10u);
        auto s2 = MakeSyntheticBatch(GS_PRIM_SPRITE, 2u, 16.0f, 0.0f, 8.0f, 255u, 255u, 0u, 255u, 0u, 10u);
        auto ks1 = GSDx11BatcherV2::BuildBatchKey(s1, bm, 0u, 1u, 1ull);
        auto ks2 = GSDx11BatcherV2::BuildBatchKey(s2, bm, 0u, 1u, 1ull);
        batcher.Append(s1, ks1, bm, MakeBox(0, 0, 8, 8));
        if (!batcher.CanMerge(s2, ks2, MakeBox(16, 0, 24, 8), true)) ++failures;
        batcher.Append(s2, ks2, bm, MakeBox(16, 0, 24, 8));
        if (!FlushAndCheck(batcher, device, cfg, 2u, 8u, true, false, "SpriteIB")) ++failures;

        // 用例 3：跨 CLUT 槽号必须拆批（禁止跨 CLUT 合批）
        auto kc0 = GSDx11BatcherV2::BuildBatchKey(s1, bm, /*clutSlot=*/0u, 1u, 1ull);
        auto kc1 = GSDx11BatcherV2::BuildBatchKey(s2, bm, /*clutSlot=*/1u, 1u, 1ull);
        batcher.Append(s1, kc0, bm, MakeBox(0, 0, 8, 8));
        if (batcher.CanMerge(s2, kc1, MakeBox(16, 0, 24, 8), true))
        {
            std::printf("[FAIL] CrossClutSplit: wrongly merged different clutSlot\n");
            ++failures;
        }
        else
        {
            std::printf("[PASS] CrossClutSplit\n");
        }
        batcher.ClearPending();

        // 用例 4：缺字段（fbw==0 -> keyComplete==0）必须保守拆批并计入 incompleteKeySplits
        auto bad = MakeSyntheticBatch(GS_PRIM_TRI, 3u, 0.0f, 0.0f, 8.0f, 255u, 255u, 255u, 255u, 0u, 0u);
        auto kbad = GSDx11BatcherV2::BuildBatchKey(bad, bm, 0u, 1u, 1ull);
        batcher.Append(b1, k1, bm, MakeBox(0, 0, 16, 16));
        if (batcher.CanMerge(bad, kbad, MakeBox(32, 0, 40, 8), true) ||
            batcher.Stats().incompleteKeySplits == 0u)
        {
            std::printf("[FAIL] IncompleteKeySplit\n");
            ++failures;
        }
        else
        {
            std::printf("[PASS] IncompleteKeySplit\n");
        }
        batcher.Shutdown();
    }

    // 用例 5：UAV 实例化路径（仅当设备支持 FL >= 10_0）
    {
        cfg.useBatcherV2UavInst = true;
        GSDx11BatcherV2 batcher{};
        if (!batcher.Initialize(device, cfg)) return 1;
        if (batcher.SupportsInstancing())
        {
            auto t1 = MakeSyntheticBatch(GS_PRIM_TRI, 3u, 0.0f, 0.0f, 16.0f, 128u, 64u, 32u, 255u, 0u, 10u);
            auto k1 = GSDx11BatcherV2::BuildBatchKey(t1, bm, 0u, 1u, 1ull);
            batcher.Append(t1, k1, bm, MakeBox(0, 0, 16, 16));
            if (!FlushAndCheck(batcher, device, cfg, 1u, 3u, false, true, "UavInstanced")) ++failures;
        }
        else
        {
            std::printf("[SKIP] UavInstanced: device lacks instancing\n");
        }
        batcher.Shutdown();
    }

    device.Shutdown();
    return failures == 0 ? 0 : 1;
}
```

---

### 2) D9 Present Helper 落地（防重复拷贝 + alpha==0xFF 直传 + 残余列/尾行清理）

- **呈现路径分流口径**：
  - `DirectPass`（直传）：仅当整帧像素 `alpha == 0xFF`（不透明且无需 CPU 重写 alpha 通道）且源 stride 与目标尺寸匹配时直传，零额外整帧拷贝。
  - `CopyWithAlphaFix`（staging/回拷）：存在 `alpha != 0xFF` 时才做行拷并统一置 `0xFF`，同时清理宽度收缩后的**残余列**（`width < prevWidth`）与高度收缩后的**尾部行**（`height < prevHeight`），避免 HD 4400 UMA 带宽（~20.8GB/s）被无效全帧回拷占满。
- **`GSDx11Backend::Present` 接入落点**：在 `Present(const GSPresentationRequest &request)` 生成/回读 RGBA 缓冲前调用 `PlanDx11PresentPath()`；按返回值决定直传或执行 `CopyRgbaCleanMargins()` 并更新 `prevPresentedWidth_` / `prevPresentedHeight_`。

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.h ===
```h
#pragma once

#include <cstdint>

namespace ps2x::gs::dx11
{

enum class Dx11PresentMode : uint8_t
{
    DirectPass = 0u,       // 整帧 alpha==0xFF 且无尺寸收缩残影：直接复用源缓冲
    CopyWithAlphaFix = 1u, // 含非 0xFF alpha 或发生宽/高收缩：单次行拷并清残余列/尾行
};

struct Dx11PresentDecision
{
    Dx11PresentMode mode = Dx11PresentMode::CopyWithAlphaFix;
    bool clearRightColumns = false; // 宽度收缩时清 [width, prevWidth) 残余列
    bool clearBottomRows = false;   // 高度收缩时清 [height, prevHeight) 尾行
};

// 检测整帧 RGBA8 缓冲是否全部 alpha == 0xFF（遇首个非 0xFF 立即早退，控制 UMA 带宽开销）
bool IsFrameOpaqueAlphaFF(const uint8_t *rgba,
                          uint32_t width,
                          uint32_t height,
                          uint32_t srcStrideBytes) noexcept;

// 计算本帧呈现路径（防重复拷贝 + 收缩残影清理判定）
Dx11PresentDecision PlanDx11PresentPath(const uint8_t *rgba,
                                        uint32_t width,
                                        uint32_t height,
                                        uint32_t srcStrideBytes,
                                        uint32_t prevWidth,
                                        uint32_t prevHeight,
                                        bool allowDirectPass) noexcept;

// 单遍完成：拷贝有效像素（可选强制 alpha=0xFF）+ 清右侧残余列 + 清底部尾行
void CopyRgbaCleanMargins(const uint8_t *src,
                          uint32_t srcStrideBytes,
                          uint8_t *dst,
                          uint32_t dstStrideBytes,
                          uint32_t width,
                          uint32_t height,
                          uint32_t clearWidth,
                          uint32_t clearHeight,
                          bool forceOpaqueAlpha) noexcept;

} // namespace ps2x::gs::dx11
```

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.cpp ===
```cpp
#include "gs_dx11_present_helper.h"

#include <algorithm>
#include <cstring>

namespace ps2x::gs::dx11
{

bool IsFrameOpaqueAlphaFF(const uint8_t *rgba,
                          uint32_t width,
                          uint32_t height,
                          uint32_t srcStrideBytes) noexcept
{
    if (!rgba || width == 0u || height == 0u || srcStrideBytes < width * 4u)
        return false;

    for (uint32_t y = 0u; y < height; ++y)
    {
        const uint8_t *row = rgba + static_cast<size_t>(y) * srcStrideBytes;
        for (uint32_t x = 0u; x < width; ++x)
        {
            // 任意像素 alpha != 0xFF 立即早退，走回拷修补路径
            if (row[static_cast<size_t>(x) * 4u + 3u] != 0xFFu)
                return false;
        }
    }
    return true;
}

Dx11PresentDecision PlanDx11PresentPath(const uint8_t *rgba,
                                        uint32_t width,
                                        uint32_t height,
                                        uint32_t srcStrideBytes,
                                        uint32_t prevWidth,
                                        uint32_t prevHeight,
                                        bool allowDirectPass) noexcept
{
    Dx11PresentDecision d{};
    d.clearRightColumns = (prevWidth > width);
    d.clearBottomRows = (prevHeight > height);

    const bool canDirect = allowDirectPass &&
                           !d.clearRightColumns &&
                           !d.clearBottomRows &&
                           IsFrameOpaqueAlphaFF(rgba, width, height, srcStrideBytes);
    d.mode = canDirect ? Dx11PresentMode::DirectPass : Dx11PresentMode::CopyWithAlphaFix;
    return d;
}

void CopyRgbaCleanMargins(const uint8_t *src,
                          uint32_t srcStrideBytes,
                          uint8_t *dst,
                          uint32_t dstStrideBytes,
                          uint32_t width,
                          uint32_t height,
                          uint32_t clearWidth,
                          uint32_t clearHeight,
                          bool forceOpaqueAlpha) noexcept
{
    if (!src || !dst)
        return;

    const uint32_t rowBytes = width * 4u;
    const uint32_t maxW = std::max(width, clearWidth);
    const uint32_t maxH = std::max(height, clearHeight);
    const uint32_t tailColBytes = (maxW > width) ? ((maxW - width) * 4u) : 0u;

    for (uint32_t y = 0u; y < height; ++y)
    {
        const uint8_t *sr = src + static_cast<size_t>(y) * srcStrideBytes;
        uint8_t *dr = dst + static_cast<size_t>(y) * dstStrideBytes;
        std::memcpy(dr, sr, rowBytes);
        if (forceOpaqueAlpha)
        {
            for (uint32_t x = 0u; x < width; ++x)
                dr[static_cast<size_t>(x) * 4u + 3u] = 0xFFu;
        }
        // 宽度收缩：清当前行右侧残余列，防止旧帧边缘残留
        if (tailColBytes > 0u)
            std::memset(dr + rowBytes, 0, tailColBytes);
    }

    // 高度收缩：清底部多余尾行
    const uint32_t clearRowBytes = maxW * 4u;
    for (uint32_t y = height; y < maxH; ++y)
    {
        uint8_t *dr = dst + static_cast<size_t>(y) * dstStrideBytes;
        std::memset(dr, 0, clearRowBytes);
    }
}

} // namespace ps2x::gs::dx11
```

---

### 3) Release `PS2X_FAST_ITER` 核对 + 冷构建 & sccache T0–T3 采样口径

- **`ReleaseMode.cmake` 核对结论**：无需修改。已满足全部硬要求：
  - `PS2X_FAST_ITER` 默认 `OFF`，发布基线不受影响；显式 `-DPS2X_FAST_ITER=ON` 或环境变量可开启。
  - 开启时同时移除 `/GL`、`/LTCG` 与 `INTERPROCEDURAL_OPTIMIZATION_RELEASE`，保留 `/O2 /Ob2 /Oi /Gy /Gw /GF /Zc:inline /GS- /Qspectre- /fp:precise`（默认 `PS2X_FAST_MATH=OFF`）。
  - *注*：`PS2X_CPU_BASELINE` 当前默认 `"avx"`（i3-4170 Haswell 支持 AVX1/AVX2，本机迭代无问题）；若对外分发需兼容无 AVX 老 CPU，发布构建时显式传 `-DPS2X_CPU_BASELINE=sse2`。
- **`dev_build_ninja.ps1` 小增量建议**：在 `$cfgArgs` 中顺手补传 `"-DPS2X_FAST_ITER=$(if ($ReleaseLto) {'OFF'} else {'ON'})"`，让 CMakeCache 与构建日志自解释。
- **T0–T3 冷构建 + sccache 采样口径与通过/失败判据**：

| 阶段 | 执行动作 | 采集指标 | 通过判据 | 失败判据 |
| --- | --- | --- | --- | --- |
| **T0 基线冷构建** | `-DisableSccache -Reconfigure`，全量冷构建 `ps2EntryRunner` | 总墙钟 `T0_sec`、`EXIT`、产物体积 | `EXIT == 0` | 编译或链接失败 |
| **T1 sccache 首轮冷构建** | 开启 sccache + `-ZeroStats -Reconfigure`，全量冷构建 | 总墙钟 `T1_sec`、`Cache requests`、`Non-cacheable` | `EXIT == 0`；`Non-cacheable` 占比 `< 5%` | `Non-cacheable` 过高（如漏关 PCH `/Fp`） |
| **T2 sccache 热重编** | 清 `ninja_build` 后 `-ZeroStats -Reconfigure` 重跑（保留磁盘缓存） | 总墙钟 `T2_sec`、`Cache hits` 命中率 | 命中率 `>= 90%`；`T2_sec <= 0.35 * T0_sec` | 命中率 `< 80%` 或比 T0 慢 |
| **T3 单文件增量** | 仅触碰 1 个 `.cpp`（如 `gs_dx11_present_helper.cpp`）增量构建 | 总墙钟 `T3_sec`、重编 TU 数 | 仅重编 `1` TU + 1 次非 LTCG 链接 | 触发全量重编或 LTCG 卡死 |

**下一步建议**：如果你希望我把 `dev_build_ninja.ps1` 的 `PS2X_FAST_ITER` 显式传参补丁和 S1/S3 自检单元测试（`recomp_s1_s3_selfcheck_test.cpp`）也一并按完整文件写出，告诉我即可。
WebChannel 会话已建立并关闭 (SID=ZE_-r8...BeGg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Helium
会话坐标: conversationId=c_de299b331582f48a requestId=r_8dd008064513c102 responseId=rc_412f1d2dbca9fe14
生成遥测: 出 11.7K tok · 解码 262.3 t/s (峰值 365) · 端到端 156.4 t/s · 首字 24.7s · 总 74.7s

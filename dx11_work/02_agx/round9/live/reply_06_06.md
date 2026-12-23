生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 执行补丁合入步骤并进行残留组件对接
[Agent 状态] 实施 S1 到 S3 的分阶段代码合入
[Agent 状态] 对接 V2 batcher 离屏夹具
[Agent 状态] 落实 D9 present helper 呈现路径
[Agent 状态] 核对 PS2X_FAST_ITER 采样标准
[思考] 规划研究方案以构建你的项目配置
模型输出:
## 核心裁决与定位结论

1. **S1 → S2 → S3 合入次序裁决**：必须严格按「**S1 零路径变更自检熔断地基 → S2 EE 去逐指令 PC 写回 + 安全点闭合循环 → S3 VU1 O1/O2/O4 块级原生 + 精确 UndoLog**」三阶段独立合入。任意阶段默认开关均为 `0`，关闭时与现有解释器/分派路径逐比特等价；任一自检断言触发 `MustRollbackBug` 或 `WatchdogTimeout` 时，通过 `SelfCheckKillSwitch` 立即硬熔断回退基线。
2. **S3 关键失败点定位**：嵌入式 `ps2_vu1_native_blocks.cpp` 仅做了 `isLowerDataMemStore` 布尔识别，**尚未按 VU1 下校真实编码解算 16KB qword 索引与 lane 写掩码**（`SQ` 用 `it + sign_extend_11`，`ISW` 用 `is + sign_extend_11`，`SQI` 后递增 `it`，`SQD` 先递减 `it`，且 `dest` 位域 `[24:21]` 为高位到低位 `X=bit24..W=bit21`）。若不按真实编码记录 `UndoLog`，回滚必然漏还原数据区或误判 lane。
3. **V2 Batcher 与 D9 Present 残留定位**：
   - `GSDx11BatcherV2` 已具备三条绘制路径（常规 VB / Sprite IB / UAV Instanced SRV+IB），但缺少无窗口离屏对照夹具验证 GPU 实际上传字节（`GSDx11BatchVertexV2`、`GSDx11BatchCbV2`、`GSDx11UavInstanceV2`）与拆批/跨 CLUT 红线计数。
   - `GSDx11Backend::Present` 缺少独立分流与防重复拷贝层：未验证整帧 `alpha == 0xFF` 不得直传；分辨率收缩时未清右侧残余列与底部残余行会遗留上一帧脏像素。
4. **`PS2X_FAST_ITER` 核对结论**：`ps2xRuntime/cmake/ReleaseMode.cmake` 已正确实现默认 `OFF`、开启时仅剥离 `/GL + /LTCG + IPO` 并保留 `/O2 /Ob2 /fp:precise`；**唯一缺口**在 `dx11_work/03_impl/dev_build_ninja.ps1` 未显式透传 `-DPS2X_FAST_ITER`（仅传了 `-DPS2X_ENABLE_LTO`），补齐透传后即可执行冷构建 + `sccache` T0–T3 闭环采样。

---

## ① S1 → S2 → S3 精确合入步骤

### 阶段 S1：自检与熔断地基（无执行路径变更）

- **独立默认 0 开关**：
  - `PS2X_RECOMP_SELFCHECK=0`（`SelfCheckConfig::enabled = false`）
  - `PS2X_RECOMP_SELFCHECK_SEED=0x9E3779B97F4A7C15`（确定性 PRNG 种子）
- **最小接线落点**：
  1. 保留已落盘头文件 `ee_recomp_config.h`、`ee_native_state.h`、`recomp_fastpath_proto.h`、`recomp_selfcheck.h`。
  2. 新增运行时全局熔断门控桥接文件 `ps2xRuntime/include/runtime/recomp_runtime_gate.h`，由 `PS2Runtime` 持有 `EeSafepointControl` 与 `SelfCheckKillSwitch` 两个成员（不改任何现有执行循环）。
  3. `PS2Runtime` 构造函数末尾（现有初始化完成后）挂接 `InitRecompSelfCheckGate()`，仅在 `PS2X_RECOMP_SELFCHECK=1` 时运行确定性自检样本。

=== FILE: ps2xRuntime/include/runtime/recomp_runtime_gate.h ===
```h
#pragma once

#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"
#include "runtime/recomp_fastpath_proto.h"
#include "runtime/recomp_selfcheck.h"

#include <atomic>
#include <cstdint>

namespace ps2x::runtime
{

// S1 最小运行期门控聚合体：集中持有 EE 安全点控制与全局自检熔断器
// 约定：所有快路径（S2 EE / S3 VU1）进入前必须先查询 isEeFastPathAllowed() / isVu1FastPathAllowed()
struct RecompRuntimeGate
{
    ps2x::ee::EeSafepointControl safepointCtrl{};
    ps2x::selfcheck::SelfCheckKillSwitch eeKillSwitch{};
    ps2x::selfcheck::SelfCheckKillSwitch vu1KillSwitch{};
    ps2x::selfcheck::SelfCheckConfig selfCheckCfg{};
    bool initialized = false;

    void initializeOnce() noexcept
    {
        if (initialized)
            return;
        // 单次解析环境变量，热路径严禁 getenv
        selfCheckCfg = ps2x::selfcheck::LoadSelfCheckConfigOnce();
        (void)ps2x::ee::GetEeRecompConfigOnce();
        (void)ps2x::fastpath::FastPathDispatcherProto::probeCpuOnce();
        initialized = true;
    }

    // 供 S2 EE 快路径入口调用：配置开关与熔断器双重门控
    bool isEeFastPathAllowed() const noexcept
    {
        if (eeKillSwitch.isTripped())
            return false;
        const auto &cfg = ps2x::ee::GetEeRecompConfigOnce();
        return cfg.anyFastPathEnabled();
    }

    // 供 S3 VU1 快路径入口调用：仅检查熔断状态（具体启用与层级由 Vu1NativeConfig 决定）
    bool isVu1FastPathAllowed() const noexcept
    {
        return !vu1KillSwitch.isTripped();
    }

    // 任一路径检测到 MustRollbackBug / WatchdogTimeout 时统一触发硬熔断
    void tripEeFastPath() noexcept
    {
        eeKillSwitch.trip();
        // 同时向安全点控制字打入强制回退位，确保正在跑闭合循环的线程立刻退出
        safepointCtrl.raiseFlag(ps2x::ee::kSafepointForceFallback);
        safepointCtrl.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
    }

    void tripVu1FastPath() noexcept
    {
        vu1KillSwitch.trip();
    }
};

// 进程级单实例访问器（供 PS2Runtime、EeScheduler、VU1Core 共享，避免跨模块传参污染签名）
inline RecompRuntimeGate &GetGlobalRecompGate() noexcept
{
    static RecompRuntimeGate g_gate{};
    return g_gate;
}

} // namespace ps2x::runtime
```

- **函数级补丁落点**：`ps2xRuntime/src/lib/ps2_runtime.cpp` -> `PS2Runtime::initialize()` 末尾（`return true;` 之前）插入：

```cpp
// 落点：ps2xRuntime/src/lib/ps2_runtime.cpp :: PS2Runtime::initialize() 末尾
// 插入位置：现有模块初始化全部完成后、return true 之前
{
    auto &recompGate = ps2x::runtime::GetGlobalRecompGate();
    recompGate.initializeOnce();
    // S1 默认 PS2X_RECOMP_SELFCHECK=0，此处不触发任何执行路径变更
    if (recompGate.selfCheckCfg.enabled)
    {
        // 运行确定性空跑快照自检，验证 CompareEeSnapshots / CompareVu1Snapshots 与熔断器通路
        ps2x::selfcheck::EeStateSnapshot zeroEe{};
        const auto eeRep = ps2x::selfcheck::CompareEeSnapshots(zeroEe, zeroEe, 0u);
        ps2x::selfcheck::Vu1StateSnapshot zeroVu{};
        zeroVu.hasVuData = true;
        const auto vuRep = ps2x::selfcheck::CompareVu1Snapshots(zeroVu, zeroVu, 0u);
        if (eeRep.severity != ps2x::selfcheck::DiffSeverity::ExactMatch ||
            vuRep.severity != ps2x::selfcheck::DiffSeverity::ExactMatch)
        {
            recompGate.tripEeFastPath();
            recompGate.tripVu1FastPath();
        }
    }
}
```

- **关闭时逐项一致保证**：`PS2X_RECOMP_SELFCHECK=0` 且所有 `PS2X_RECOMP_*` / `PS2X_VU1_NATIVE` 为 `0` 时，`isEeFastPathAllowed()` 恒为 `false`，没有任何 EE/VU1 指令路径被改写，零热路径分支开销。
- **S1 必过自检断言**：
  1. `CompareEeSnapshots` 对单比特翻转（`gpr`、`fprBits`、`cop0Status`、`pc`）必返回 `MustRollbackBug` 且 `firstMismatchField` 精确匹配。
  2. `CompareVu1Snapshots` 对 `vuData[16KB]` 任意字节、`mac`/`clip`/`status` 任意位翻转必返回 `MustRollbackBug`。
  3. `RunAbSelfCheck` 注入超过 `maxWallMs` 延迟时必返回 `WatchdogTimeout` 并置位 `killSwitch.isTripped() == true`。
- **失败回退动作**：调用 `tripEeFastPath()` / `tripVu1FastPath()`，后续所有阶段自动降级为 `Off`。

#### `function_emitter.cpp` 本机离线最小编译验证方式（不依赖运行时 lib）

`ps2xRecomp` 为离线代码生成工具，验证 `function_emitter.cpp` 不需要链接 `ps2_runtime.lib`、`raylib` 或 `d3d11.lib`。在 VS2022 x64 Native Tools 命令行下，仅需以 CMake 独立构建 `ps2xRecomp` 目标或直接 `cl.exe` 单文件编译验证：

```powershell
# 方式 A：CMake 仅构建离线工具链（关闭 runtime / runner / studio / dx11）
cmake -S C:\Users\nb\Desktop\ps2recomp -B C:\Users\nb\Desktop\ps2recomp\dx11_work\recomp_tool_build `
  -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DPS2X_BUILD_RECOMP=ON -DPS2X_BUILD_ANALYZER=OFF -DPS2X_BUILD_TEST=OFF -DPS2X_BUILD_STUDIO=OFF
cmake --build C:\Users\nb\Desktop\ps2recomp\dx11_work\recomp_tool_build --target ps2xRecomp -j 4

# 方式 B：单翻译单元语法/头文件最小编译验证（0 秒级，不链接任何 runtime lib）
cl.exe /nologo /std:c++20 /EHsc /W4 /c `
  /I"C:\Users\nb\Desktop\ps2recomp\ps2xRecomp\include" `
  /I"C:\Users\nb\Desktop\ps2recomp\ps2xRuntime\include" `
  "C:\Users\nb\Desktop\ps2recomp\ps2xRecomp\src\lib\function_emitter.cpp" `
  /Fo"C:\Users\nb\Desktop\ps2recomp\dx11_work\tmp_function_emitter.obj"

# 发射等价性验证：PS2X_RECOMP_FAST_DISPATCH=0 时与基线输出逐字节 diff 必须为空
$env:PS2X_RECOMP_FAST_DISPATCH = "0"
# 运行 ps2xRecomp 生成到 out_off/，与基线 out_base/ 执行 fc /b 比对
```

---

### 阶段 S2：EE 快分派（去直线 PC 回写 + 安全点 + 闭合循环）

- **独立默认 0 开关**（已定义于 `ee_recomp_config.h`）：
  - `PS2X_RECOMP_FAST_DISPATCH=0`（`EeRecompConfig::fastDispatch`）
  - `PS2X_RECOMP_SAFEPOINTS=0`（`EeRecompConfig::safepoints`）
  - `PS2X_RECOMP_CLOSED_LOOP=0`（`EeRecompConfig::closedLoop`）
  - `PS2X_RECOMP_NATIVE_STATE=0`（`EeRecompConfig::nativeState`）
  - `PS2X_RECOMP_SLICE_CYCLES=0`（`EeRecompConfig::sliceCycles`，0 时采用 `4096`）

- **补丁落点 1（离线发射器）**：`ps2xRecomp/src/lib/function_emitter.cpp`
  - 落点函数：`FunctionEmitter::shouldEmitPcStoreBeforeInst`（新增静态辅助）与主发射循环中 `ctx->pc = 0x...;` 发射处。
  - 原理：仅在基本块内纯直线 ALU/Load-Store（非分支、非跳转、非 SYSCALL/BREAK/COP0 特权/MMIO 潜在异常点、非跳转目标标签）省略逐指令 `ctx->pc` 写回；任何控制流边界、异常可能点、回边安全点之前必须精确物化 `ctx->pc`。

```cpp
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
```

- **补丁落点 2（运行期闭合循环与安全点交还）**：`ps2xRuntime/src/lib/ee_scheduler.cpp`（或 `PS2Runtime` 主调度执行片函数）
  - 落点函数：`EeScheduler::runSlice`（新增闭合循环快路径分支，默认关闭时直接走原单步分派）。

```cpp
// 落点：ps2xRuntime/src/lib/ee_scheduler.cpp :: EeScheduler::runSlice(...)
// 替换/包裹现有分派循环（当 fastPathAllowed && cfg.closedLoop 为 false 时直接落入原基线分支）
#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"
#include "runtime/recomp_runtime_gate.h"

uint32_t EeScheduler::runSlice(R5900Context &ctx, uint32_t budgetCycles)
{
    auto &gate = ps2x::runtime::GetGlobalRecompGate();
    const auto &cfg = ps2x::ee::GetEeRecompConfigOnce();

    // 开关关闭或已被自检熔断：100% 走原有精确分派基线
    if (!gate.isEeFastPathAllowed() || !cfg.closedLoop)
    {
        return runSliceBaseline(ctx, budgetCycles);
    }

    const uint32_t effectiveBudget = (budgetCycles != 0u) ? budgetCycles : cfg.effectiveSliceCycles();
    const uint64_t entrySmcEpoch = gate.safepointCtrl.smcEpoch.load(std::memory_order_acquire);
    uint32_t consumedCycles = 0u;

    // 仅在启用 nativeState 时创建 RAII 作用域；析构时自动按 dirtyMask 写回 R5900Context
    ps2x::ee::EeNativeHotState hotState{};
    hotState.sliceLimit = effectiveBudget;
    ps2x::ee::EeNativeStateScope<R5900Context> nativeScope(hotState, ctx, cfg.nativeState);

    while (consumedCycles < effectiveBudget)
    {
        // 1) 块/函数边界检查紧急安全点标志（非指令中间）
        const uint32_t flags = gate.safepointCtrl.pendingFlags.load(std::memory_order_acquire);
        const uint32_t exitMask =
            ps2x::ee::kSafepointSliceExpired |
            ps2x::ee::kSafepointIrqPending |
            ps2x::ee::kSafepointException |
            ps2x::ee::kSafepointCopUnusable |
            ps2x::ee::kSafepointCop0StateWrite |
            ps2x::ee::kSafepointSmcDirty |
            ps2x::ee::kSafepointMissingFunc |
            ps2x::ee::kSafepointForceFallback;

        if ((flags & exitMask) != 0u ||
            gate.safepointCtrl.smcEpoch.load(std::memory_order_acquire) != entrySmcEpoch)
        {
            // 清除切片耗尽与 SMC 瞬态标记，保留 IRQ/Exception 交给外层调度器精确处理
            gate.safepointCtrl.clearFlag(ps2x::ee::kSafepointSliceExpired);
            gate.safepointCtrl.clearFlag(ps2x::ee::kSafepointSmcDirty);
            gate.safepointCtrl.safepointHits.fetch_add(1ull, std::memory_order_relaxed);
            break;
        }

        // 2) 查找当前 ctx.pc 对应的静态重编译函数
        const uint32_t targetPc = ctx.pc;
        auto *fn = lookupRecompiledFunction(targetPc);
        if (fn == nullptr)
        {
            // 目标 PC 未静态重编译：立即可回退，绝不吞掉指令
            gate.safepointCtrl.raiseFlag(ps2x::ee::kSafepointMissingFunc);
            gate.safepointCtrl.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
            break;
        }

        // 3) 若开启 nativeState，先写回热态再调用（确保被调函数看到最新 R5900Context）
        if (cfg.nativeState)
            ps2x::ee::FlushHotStateToContext(hotState, ctx);

        const uint32_t stepCycles = invokeRecompiledFunction(fn, ctx, effectiveBudget - consumedCycles);
        consumedCycles += (stepCycles != 0u) ? stepCycles : 1u;

        if (cfg.nativeState)
            ps2x::ee::SyncHotStateFromContext(hotState, ctx);

        // 4) 若执行期间触发了外部熔断或强制回退，立即交还调度器
        if (!gate.isEeFastPathAllowed())
        {
            break;
        }
    }

    return consumedCycles;
}
```

- **补丁落点 3（SMC 脏标记通知）**：在 EE 代码页写入 / `SYNCI` / DMA 写入可执行页的统一入口处插入 1 行通知：
  ```cpp
  // 落点：EE 代码页写入 / SYNCI 失效函数末尾
  ps2x::runtime::GetGlobalRecompGate().safepointCtrl.notifyCodeModified();
  ```
- **关闭时逐项一致保证**：`PS2X_RECOMP_FAST_DISPATCH=0` 且 `PS2X_RECOMP_CLOSED_LOOP=0` 时，离线发射器逐字输出旧版逐指令 `ctx->pc`，运行期 `runSlice` 直接 `return runSliceBaseline(ctx, budgetCycles)`。
- **S2 必过自检断言**：
  1. 离线发射 diff 断言：`PS2X_RECOMP_FAST_DISPATCH=0` 产物与基线 100% 字节一致。
  2. A/B 状态快照断言：随机合成含分支、回边循环、浮点乘加、异常/SYSCALL 的序列，`CompareEeSnapshots(base, fast, 0u)` 返回 `ExactMatch`。
  3. 调度安全点断言：在循环中途注入 `kSafepointIrqPending`、`kSafepointCop0StateWrite`、`notifyCodeModified()`、`kSafepointForceFallback`，验证均在基本块边界退出且 `safepointHits` 严格递增、无看门狗超时。
- **失败回退动作**：任一断言失败调用 `gate.tripEeFastPath()`（置位 `eeKillSwitch` + `kSafepointForceFallback`），当拍退出闭合循环并永久切回 `runSliceBaseline`；环境变量置 `0` 即可完全关闭。

---

### 阶段 S3：VU1 块级 Native（O1 → O2/O4 + 精确 UndoLog 闭环）

- **独立默认 0 开关**（已定义于 `ps2_vu1_native_blocks.h`）：
  - `PS2X_VU1_NATIVE=0`（`Vu1NativeConfig::enabled`）
  - `PS2X_VU1_NATIVE_TIER=O1`（`O1 | O2 | O4`，默认保守 `O1`）
  - `PS2X_VU1_FORCE_FALLBACK_REPLAY=0`（强制每块执行后回滚并用基线重跑比对）
  - `PS2X_VU1_UNDO_CHECK=0`（验证回滚后 16KB 数据区与 `VU1State` 逐字节归位）

- **补丁落点 1**：升级 `ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.h` 与 `ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp`，补齐：
  1. **按 VU1 下校真实编码计算 16KB qword 索引与 lane 掩码**（`DecodeVu1LowerStoreOp`：`SQ` / `ISW` / `SQI` / `SQD`，处理 `imm11` 符号扩展、`it`/`is` 寄存器选择、`vi[0]==0` 恒等、16-bit 回绕、以及 `dest[24:21]` 到 `xyzw` lane 掩码的映射）。
  2. **显式复现硬件位语义**：`ApplyVu1Clip24Bit`（24-bit 移位）、`ApplyVu1FmacStickyFlags`（FMAC sticky 红旗累积）、`WriteVu1Vi16Wrapped`（`vi` 16-bit 回绕与 `vi[0]` 写保护）。
  3. **完整 `ExecuteVu1NativeBlockWithUndo` 闭环**：入口守卫（活跃管线/XGKICK/分支延迟槽/E-bit/停机延迟槽/并发重入）→ 入口快照 → 块编译与验证 → 执行并经 `WriteVu1DataQwordWithUndo` 记录 16KB 写入前原始数据 → 违例或 `forceFallbackReplay` 时无损 `undoLog.Rollback(vuData)` + 还原 `VU1State` 并返回 `RolledBackFallback`。

=== FILE: ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.h ===
```h
#pragma once

#include "ps2_vu1_safety_guards.h"
#include "runtime/ps2_vu1.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ps2x::vu1
{

enum class Vu1NativeTier : uint8_t
{
    Off = 0u,
    O1  = 1u, // 消除逐拍空管线检查与冗余解码分发
    O2  = 2u, // 无冲突、无停顿直线对组批量发射
    O4  = 4u, // 可静态判定依赖/延迟与尾分支的基本块原生执行
};

// 下校数据区存储指令分类（严格按 PS2 VU1 下校真实指令编码区分）
enum class Vu1LowerStoreKind : uint8_t
{
    None = 0u,
    Sq   = 1u, // op=0x41: SQ  fs, imm11(it)  -> qword = (vi[it] + sext11) & 0x3FF
    Isw  = 2u, // op=0x45: ISW it, imm11(is)  -> qword = (vi[is] + sext11) & 0x3FF
    Sqi  = 3u, // op=0x40, lo6=0x35: SQI fs, (it++) -> 先写 vi[it] & 0x3FF，再 vi[it] += 1
    Sqd  = 4u, // op=0x40, lo6=0x37: SQD fs, (--it) -> 先 vi[it] -= 1，再写 vi[it] & 0x3FF
};

// 下校存储指令静态解码描述（用于精确计算 16KB qword 索引与写入前 UndoLog 记录）
struct Vu1LowerStoreDesc
{
    Vu1LowerStoreKind kind = Vu1LowerStoreKind::None;
    uint8_t baseViReg = 0u; // 基址 VI 寄存器索引 (0..15)
    uint8_t srcReg = 0u;    // SQ/SQI/SQD 为 VF 索引 (0..31)；ISW 为 VI 索引 (0..15)
    uint8_t laneMask4 = 0u; // bit0=X, bit1=Y, bit2=Z, bit3=W（已从 dest[24:21] 翻转对齐）
    int16_t imm11 = 0;      // 有符号 11-bit 偏移（仅 SQ / ISW 有效）
};

struct Vu1NativeConfig
{
    bool enabled = false;                   // PS2X_VU1_NATIVE=1
    Vu1NativeTier tier = Vu1NativeTier::O1; // PS2X_VU1_NATIVE_TIER=O1|O2|O4
    Vu1SafetyDebugConfig safety{};          // PS2X_VU1_FORCE_FALLBACK_REPLAY / PS2X_VU1_UNDO_CHECK
};

inline const Vu1NativeConfig &GetVu1NativeConfigOnce() noexcept
{
    static const Vu1NativeConfig kCfg = []() noexcept {
        Vu1NativeConfig cfg{};
        const char *en = std::getenv("PS2X_VU1_NATIVE");
        cfg.enabled = en != nullptr &&
                      (std::strcmp(en, "1") == 0 || std::strcmp(en, "true") == 0 ||
                       std::strcmp(en, "TRUE") == 0 || std::strcmp(en, "on") == 0);

        const char *tierRaw = std::getenv("PS2X_VU1_NATIVE_TIER");
        if (tierRaw != nullptr)
        {
            if (std::strcmp(tierRaw, "O4") == 0 || std::strcmp(tierRaw, "o4") == 0 || std::strcmp(tierRaw, "4") == 0)
                cfg.tier = Vu1NativeTier::O4;
            else if (std::strcmp(tierRaw, "O2") == 0 || std::strcmp(tierRaw, "o2") == 0 || std::strcmp(tierRaw, "2") == 0)
                cfg.tier = Vu1NativeTier::O2;
            else
                cfg.tier = Vu1NativeTier::O1;
        }
        cfg.safety = LoadVu1SafetyDebugConfigFromEnvOnce();
        return cfg;
    }();
    return kCfg;
}

// 单个基本块内单条指令对的静态预编译描述
struct Vu1CompiledPairDesc
{
    uint32_t pc = 0u;
    uint32_t lower = 0u;
    uint32_t upper = 0u;
    uint8_t upperDstVf = 0u;
    uint8_t upperDestMask4 = 0u;
    uint8_t lowerDstVf = 0u;
    uint8_t effectiveLowerVfMask4 = 0u; // 经 ComputeLowerVfWriteMaskAfterUpper 计算后的有效写掩码
    uint8_t staticStallCycles = 0u;     // O4 静态依赖分析得到的停顿拍数
    bool iBit = false;
    bool eBit = false;
    bool dBit = false;
    bool tBit = false;
    bool isBranch = false;
    bool writesDataMem = false;
    Vu1LowerStoreDesc storeDesc{};      // 下校存储指令精确解码信息
};

// 静态预编译块结构（固定上限 64 对，避免堆分配抖动，控制 12GB UMA 内存占用）
struct Vu1CompiledBlock
{
    static constexpr uint32_t kMaxPairsPerBlock = 64u;

    uint32_t startPc = 0u;
    uint32_t pairCount = 0u;
    uint32_t totalCycles = 0u;
    uint64_t codeGeneration = 0ull;
    uint64_t reqCleanLaneMask = 0ull;   // O4 推测依赖的 clean lane 掩码
    uint64_t knownCleanLaneMask = 0ull; // 块入口验证通过的 clean lane 掩码
    Vu1NativeTier compiledTier = Vu1NativeTier::Off;
    Vu1TranslateRejectReason rejectReason = Vu1TranslateRejectReason::Supported;
    bool valid = false;
    bool endsWithBranch = false;
    std::array<Vu1CompiledPairDesc, kMaxPairsPerBlock> pairs{};
};

// 快路径执行统计（供自检 harness 与回归比对读取）
struct Vu1NativeRunStats
{
    uint64_t entryAttempts = 0ull;
    uint64_t entryDeclinedByGuard = 0ull;
    uint64_t entryDeclinedByConcurrency = 0ull;
    uint64_t blocksCompiled = 0ull;
    uint64_t blocksRejected = 0ull;
    uint64_t blocksCommitted = 0ull;
    uint64_t rollbacksTriggered = 0ull;
    uint64_t forceReplayRollbacks = 0ull;
    uint64_t pairsExecutedNative = 0ull;
};

// 轻量块缓存（直映 256 槽，按 startPc >> 3 索引，总内存约 ~512KB，远低于 UMA 预算上限）
class Vu1CompiledBlockCache
{
public:
    static constexpr size_t kSlotCount = 256u;

    Vu1CompiledBlock *lookup(uint32_t startPc, uint64_t codeGen, Vu1NativeTier maxTier) noexcept
    {
        Vu1CompiledBlock &slot = m_slots[(startPc >> 3u) & (kSlotCount - 1u)];
        if (slot.valid &&
            slot.startPc == startPc &&
            slot.codeGeneration == codeGen &&
            static_cast<uint8_t>(slot.compiledTier) <= static_cast<uint8_t>(maxTier))
        {
            return &slot;
        }
        return nullptr;
    }

    Vu1CompiledBlock &allocateSlot(uint32_t startPc) noexcept
    {
        Vu1CompiledBlock &slot = m_slots[(startPc >> 3u) & (kSlotCount - 1u)];
        slot = Vu1CompiledBlock{};
        slot.startPc = startPc;
        return slot;
    }

    void invalidateAll() noexcept
    {
        for (auto &slot : m_slots)
            slot.valid = false;
    }

private:
    std::array<Vu1CompiledBlock, kSlotCount> m_slots{};
};

// 将 VU1 指令 dest[24:21]（bit3=X, bit2=Y, bit1=Z, bit0=W）转为 lane 掩码（bit0=X..bit3=W）
inline uint8_t VuDestFieldToLaneMask(uint32_t destField4) noexcept
{
    uint8_t mask = 0u;
    if ((destField4 & 0x8u) != 0u) mask |= 0x1u; // X -> lane 0
    if ((destField4 & 0x4u) != 0u) mask |= 0x2u; // Y -> lane 1
    if ((destField4 & 0x2u) != 0u) mask |= 0x4u; // Z -> lane 2
    if ((destField4 & 0x1u) != 0u) mask |= 0x8u; // W -> lane 3
    return mask;
}

// 16-bit VI 寄存器写入（强制保持 vi[0] == 0 与 16-bit 无符号回绕）
inline void WriteVu1Vi16Wrapped(VU1State &state, uint8_t viReg, uint32_t value) noexcept
{
    if (viReg == 0u || viReg >= 16u)
        return;
    state.vi[viReg] = static_cast<uint16_t>(value & 0xFFFFu);
}

// CLIP 24-bit 移位寄存器更新（显式复现每次左移 6 位并截断至 24 位）
inline void ApplyVu1Clip24Bit(VU1State &state, uint32_t clipFlags6) noexcept
{
    state.clip = ((state.clip << 6u) | (clipFlags6 & 0x3Fu)) & 0xFFFFFFu;
}

// FMAC 标志与 sticky 红旗更新（status[5:0]=瞬时标志，status[11:6]=sticky 累积位）
inline void ApplyVu1FmacStickyFlags(VU1State &state, uint16_t macFlags16) noexcept
{
    state.mac = macFlags16;
    uint32_t instant6 = 0u;
    if ((macFlags16 & 0x000Fu) != 0u) instant6 |= (1u << 0u); // Z (Zero)
    if ((macFlags16 & 0x00F0u) != 0u) instant6 |= (1u << 1u); // S (Sign)
    if ((macFlags16 & 0x0F00u) !=
WebChannel 会话已建立并关闭 (SID=Tw0i6H...dFng)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_3302e0239b9cb50b requestId=r_1ef76921cc677bc1 responseId=rc_c23fe82b1387fb9e
生成遥测: 出 7.5K tok · 解码 19.0 t/s (峰值 223) · 端到端 15.6 t/s · 首字 71.8s · 总 479.5s

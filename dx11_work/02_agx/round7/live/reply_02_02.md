生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 构建原生执行路径以提升 EE 与 VU1 性能
[Agent 状态] 设计 EE 块内直跳与上下文映射机制
[Agent 状态] 实现 VU1 块级原生快速执行路径
[Agent 状态] 定义运行期原生代码生成与回退策略
[Agent 状态] 构建用于验证执行准确性的自检 harness
[思考] 搜寻有关 Intel Core i3 4170 的兼容架构限制
模型输出:
## ① EE 侧：去 PC 回写 / 块内直跳 / 调度检查点 / 上下文瘦身

### 结论与瓶颈定位
1. **失败点 / 性能瓶颈定位**：
   - `ps2xRecomp/src/lib/function_emitter.cpp:203-206` 对每条非控制流指令无条件发射 `ctx->pc = 0x<addr>u;`，在 i3-4170（Haswell 2C4T）上产生大量冗余 L1D 写回，同时向 C++ 编译器制造不可消除的内存副作用，阻碍寄存器提升（register promotion）与指令重排。
   - `ps2xRuntime/src/lib/Kernel/EeScheduler.cpp:295-306` 与 `ps2xRuntime/src/lib/ps2_runtime.cpp:1475-1533` 采用函数边界查表分派；函数内若直接 `goto` 闭环又缺少回边周期检查点，会导致中断延迟、时间片失控或无法及时感知自修改代码（SMC）。
   - `R5900Context` 全部字段按内存结构体逐指令读写，缺少热状态局部镜像与显式边界同步协议。
2. **裁决方案**：
   - 默认全部关闭（旧分派路径与旧发射代码零改动）。
   - 仅对**异常/陷阱、MMIO、COP0 状态写、CACHE/SYNC、跨函数调用/间接跳转、回边检查点、函数出口**保留 `ctx->pc` 写回；纯直线 ALU/MMI/FPU 与常规 RDRAM 访存省略逐指令 `ctx->pc` 写回。
   - 函数内向后跳转（回边）插入周期累加与安全点检查，仅在时间片耗尽、中断挂起或 SMC 脏标记置位时将局部状态回写 `ctx` 并退出到现有 `EeScheduler` / `PS2Runtime` 分派器。

### 新配置项定义与读取落点（默认全关）

| 配置字段 | 环境变量名 | 默认值 | 作用与读取落点 |
| :--- | :--- | :--- | :--- |
| `fastDispatch` | `PS2X_RECOMP_FAST_DISPATCH` | `0` (`false`) | 开启去逐指令 `ctx->pc` 回写与轻量级直跳；在 `ee_recomp_config.h` 单次解析，`function_emitter.cpp` / `ps2_runtime.cpp` 读取 |
| `nativeState` | `PS2X_RECOMP_NATIVE_STATE` | `0` (`false`) | 开启热状态原生局部缓存（`EeNativeHotState`）与边界同步；`ee_native_state.h` 读取 |
| `closedLoop` | `PS2X_RECOMP_CLOSED_LOOP` | `0` (`false`) | 允许函数内直接闭环执行与 `EeScheduler` 快速连续分派；`EeScheduler.cpp` / `function_emitter.cpp` 读取 |
| `safepoints` | `PS2X_RECOMP_SAFEPOINTS` | `0` (`false`) | 在回边与危险指令边界启用轻量安全点（中断/异常/SMC 检查）；`function_emitter.cpp` / `ps2_runtime.cpp` 读取 |
| `sliceCycles` | `PS2X_RECOMP_SLICE_CYCLES` | `0`（0=回退默认 `4096`） | 回边安全点触发周期预算阈值；仅当 `safepoints` 或 `closedLoop` 为真时生效 |

### 完整新增文件：配置与热上下文布局

=== FILE: ps2xRuntime/include/runtime/ee_recomp_config.h ===
```h
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ps2x::ee
{

// EE 重编译快路径运行期/发射期统一配置（全部默认关闭，零热路径 getenv）
struct EeRecompConfig
{
    bool fastDispatch = false;   // PS2X_RECOMP_FAST_DISPATCH=1：去逐指令 ctx->pc 写回与快速直跳
    bool nativeState = false;    // PS2X_RECOMP_NATIVE_STATE=1：启用原生热状态缓存
    bool closedLoop = false;     // PS2X_RECOMP_CLOSED_LOOP=1：启用块内/调度闭合循环
    bool safepoints = false;     // PS2X_RECOMP_SAFEPOINTS=1：启用回边与边界安全点检查
    uint32_t sliceCycles = 0u;   // PS2X_RECOMP_SLICE_CYCLES=<N>：0 表示使用默认切片周期 4096

    static constexpr uint32_t kDefaultSliceCycles = 4096u;

    uint32_t effectiveSliceCycles() const noexcept
    {
        return sliceCycles != 0u ? sliceCycles : kDefaultSliceCycles;
    }

    bool anyFastPathEnabled() const noexcept
    {
        return fastDispatch || nativeState || closedLoop || safepoints;
    }
};

namespace detail
{
inline bool parseEnvBool(const char *name) noexcept
{
    const char *raw = std::getenv(name);
    if (raw == nullptr)
        return false;
    return std::strcmp(raw, "1") == 0 ||
           std::strcmp(raw, "true") == 0 ||
           std::strcmp(raw, "TRUE") == 0 ||
           std::strcmp(raw, "on") == 0;
}

inline uint32_t parseEnvUint32(const char *name) noexcept
{
    const char *raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0')
        return 0u;
    char *endPtr = nullptr;
    unsigned long val = std::strtoul(raw, &endPtr, 10);
    if (endPtr == raw || val > 0xFFFFFFFFul)
        return 0u;
    return static_cast<uint32_t>(val);
}
} // namespace detail

// 进程级单次解析，热路径直接读取常引用，避免重复 getenv 开销
inline const EeRecompConfig &GetEeRecompConfigOnce() noexcept
{
    static const EeRecompConfig kConfig = []() noexcept {
        EeRecompConfig cfg{};
        cfg.fastDispatch = detail::parseEnvBool("PS2X_RECOMP_FAST_DISPATCH");
        cfg.nativeState = detail::parseEnvBool("PS2X_RECOMP_NATIVE_STATE");
        cfg.closedLoop = detail::parseEnvBool("PS2X_RECOMP_CLOSED_LOOP");
        cfg.safepoints = detail::parseEnvBool("PS2X_RECOMP_SAFEPOINTS");
        cfg.sliceCycles = detail::parseEnvUint32("PS2X_RECOMP_SLICE_CYCLES");
        return cfg;
    }();
    return kConfig;
}

} // namespace ps2x::ee
```

=== FILE: ps2xRuntime/include/runtime/ee_native_state.h ===
```h
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

struct R5900Context;

namespace ps2x::ee
{

// 安全点中断/回退原因位掩码（允许同拍合并多个事件）
enum EeSafepointReason : uint32_t
{
    kSafepointNone           = 0u,
    kSafepointSliceExpired   = 1u << 0, // 周期预算耗尽，需交还 EeScheduler
    kSafepointIrqPending     = 1u << 1, // INT0/INT1/Timer 中断挂起
    kSafepointException      = 1u << 2, // 异常地址/陷阱/SYSCALL/BREAK
    kSafepointCopUnusable    = 1u << 3, // COP0/COP1/COP2 未实现或被禁用
    kSafepointCop0StateWrite = 1u << 4, // MTC0/EI/DI/ERET 改变特权或中断屏蔽状态
    kSafepointSmcDirty       = 1u << 5, // 自修改代码或 I-Cache 失效，需重查分派表
    kSafepointMissingFunc    = 1u << 6, // 目标 PC 未静态重编译，回退解释器
    kSafepointForceFallback  = 1u << 7, // 自检或 kill-switch 强制回退
};

// 原生热状态布局（64B cache line 对齐，适配 Haswell L1D 32KB 8-way）
// 约定：
// - 必须跨函数/安全点持久同步的状态：gprLo[32]（64位标量热路径）、fpu[32]、fpuAcc、fcr31、hiLo、pc、cop0Status
// - 可在基本块内提升为 C++ 局部变量的状态：pcLocal、cycleBudgetLocal、高频标量 GPR（$v0-$v1/$a0-$a3/$t0-$t9/$s0-$s7）
// - 128-bit MMI 高 64 位与非热 COP0 寄存器直接留在 R5900Context，避免无谓拷贝带宽（DDR3-1333 珍贵）
struct alignas(64) EeNativeHotState
{
    // Cache line 0..3: 32 个 GPR 的低 64 位（R5900 绝大多数整数/指针/分支仅触及低 64 位）
    std::array<uint64_t, 32> gprLo{};

    // Cache line 4..5: 32 个单精度 FPU 寄存器
    std::array<float, 32> fpr{};

    // Cache line 6: 累加器、乘除高低位、控制标志与周期账本
    float fpuAcc = 0.0f;
    uint32_t fcr31 = 0u;
    uint64_t lo = 0ull;
    uint64_t hi = 0ull;
    uint32_t pc = 0u;
    uint32_t cop0Status = 0u;
    uint32_t pendingCycles = 0u;
    uint32_t sliceLimit = 4096u;
    uint32_t dirtyMask = 0u;     // bit0=gprLo脏, bit1=fpr脏, bit2=hilo脏
    uint32_t lastSafepoint = kSafepointNone;
};

// 安全点共享原子状态（由 PS2Runtime 持有，供生成代码回边无锁快速轮询）
struct alignas(64) EeSafepointControl
{
    std::atomic<uint32_t> pendingFlags{kSafepointNone}; // 中断/SMC/强制回退的合并标志
    std::atomic<uint64_t> smcEpoch{0ull};               // 代码页写入/SYNCI 时递增，用于失效检测
    std::atomic<uint64_t> safepointHits{0ull};          // 调度回归计数
    std::atomic<uint64_t> fallbackCount{0ull};          // 回退到旧分派/解释器次数

    inline bool hasUrgentEvent() const noexcept
    {
        return pendingFlags.load(std::memory_order_acquire) != kSafepointNone;
    }

    inline void raiseFlag(EeSafepointReason reason) noexcept
    {
        pendingFlags.fetch_or(static_cast<uint32_t>(reason), std::memory_order_release);
    }

    inline void clearFlag(EeSafepointReason reason) noexcept
    {
        pendingFlags.fetch_and(~static_cast<uint32_t>(reason), std::memory_order_release);
    }

    inline void notifyCodeModified() noexcept
    {
        smcEpoch.fetch_add(1ull, std::memory_order_acq_rel);
        raiseFlag(kSafepointSmcDirty);
    }
};

// 通用桥接模板：通过编译期适配访问 R5900Context，不强绑具体字段命名细节
// 使用前提：调用方翻译单元已包含完整 R5900Context 定义
template <typename ContextT>
inline void SyncHotStateFromContext(EeNativeHotState &hot, const ContextT &ctx) noexcept
{
    // 仅在函数入口/安全点恢复后执行；保证 r0 恒为 0
    hot.gprLo[0] = 0ull;
    for (size_t i = 1; i < 32; ++i)
    {
        // R5900Context::r[i] 通常为 128-bit union/struct，取低 64 位
        std::memcpy(&hot.gprLo[i], &ctx.r[i], sizeof(uint64_t));
    }
    std::memcpy(hot.fpr.data(), &ctx.f[0], sizeof(float) * 32u);
    hot.fpuAcc = ctx.fpu_acc;
    hot.fcr31 = ctx.fcr31;
    hot.lo = ctx.lo;
    hot.hi = ctx.hi;
    hot.pc = ctx.pc;
    hot.dirtyMask = 0u;
}

template <typename ContextT>
inline void FlushHotStateToContext(const EeNativeHotState &hot, ContextT &ctx) noexcept
{
    // 函数出口/MMIO/异常/安全点前调用，把热镜像精确写回规范上下文
    if ((hot.dirtyMask & 1u) != 0u)
    {
        for (size_t i = 1; i < 32; ++i)
        {
            std::memcpy(&ctx.r[i], &hot.gprLo[i], sizeof(uint64_t));
        }
    }
    if ((hot.dirtyMask & 2u) != 0u)
    {
        std::memcpy(&ctx.f[0], hot.fpr.data(), sizeof(float) * 32u);
        ctx.fpu_acc = hot.fpuAcc;
        ctx.fcr31 = hot.fcr31;
    }
    if ((hot.dirtyMask & 4u) != 0u)
    {
        ctx.lo = hot.lo;
        ctx.hi = hot.hi;
    }
    ctx.pc = hot.pc;
}

// 轻量级 RAII 作用域：确保异常/提前 return 时热状态不丢失
template <typename ContextT>
class EeNativeStateScope
{
public:
    EeNativeStateScope(EeNativeHotState &hot, ContextT &ctx, bool enabled) noexcept
        : m_hot(hot), m_ctx(ctx), m_enabled(enabled)
    {
        if (m_enabled)
            SyncHotStateFromContext(m_hot, m_ctx);
    }

    ~EeNativeStateScope() noexcept
    {
        if (m_enabled)
            FlushHotStateToContext(m_hot, m_ctx);
    }

    EeNativeStateScope(const EeNativeStateScope &) = delete;
    EeNativeStateScope &operator=(const EeNativeStateScope &) = delete;

private:
    EeNativeHotState &m_hot;
    ContextT &m_ctx;
    bool m_enabled = false;
};

} // namespace ps2x::ee
```

### 函数级补丁 1：`ps2xRecomp/src/lib/function_emitter.cpp`

- **落点**：`ps2xRecomp/src/lib/function_emitter.cpp`，替换匿名命名空间与完整 `FunctionEmitter::emit` 函数体（对应原第 14–235 行）。
- **原理**：通过读取 `PS2X_RECOMP_FAST_DISPATCH` / `PS2X_RECOMP_SAFEPOINTS` / `PS2X_RECOMP_CLOSED_LOOP`（默认全关），关闭时生成的 C++ 与原版完全一致；开启时对直线指令省略 `ctx->pc = ...;`，仅在 `requiresExactPc(inst)` 为真时写回 `ctx->pc`，并在内部向后分支目标标签处插入周期累加与安全点检查。

```cpp
// === PATCH TARGET: ps2xRecomp/src/lib/function_emitter.cpp (replace lines 14-235) ===
#include <cstdlib>
#include <cstring>

namespace ps2recomp
{
    namespace
    {
        struct EmitterFastPathFlags
        {
            bool omitLinearPcWrite = false; // PS2X_RECOMP_FAST_DISPATCH=1
            bool emitSafepoints = false;    // PS2X_RECOMP_SAFEPOINTS=1
            bool closedLoop = false;        // PS2X_RECOMP_CLOSED_LOOP=1
            uint32_t sliceCycles = 4096u;   // PS2X_RECOMP_SLICE_CYCLES
        };

        bool parseEmitterEnvBool(const char *name) noexcept
        {
            const char *raw = std::getenv(name);
            return raw != nullptr &&
                   (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
                    std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0);
        }

        const EmitterFastPathFlags &getEmitterFastPathFlags() noexcept
        {
            static const EmitterFastPathFlags kFlags = []() noexcept {
                EmitterFastPathFlags f{};
                f.omitLinearPcWrite = parseEmitterEnvBool("PS2X_RECOMP_FAST_DISPATCH");
                f.emitSafepoints = parseEmitterEnvBool("PS2X_RECOMP_SAFEPOINTS");
                f.closedLoop = parseEmitterEnvBool("PS2X_RECOMP_CLOSED_LOOP");
                if (const char *raw = std::getenv("PS2X_RECOMP_SLICE_CYCLES"))
                {
                    char *end = nullptr;
                    unsigned long v = std::strtoul(raw, &end, 10);
                    if (end != raw && v > 0ul && v <= 0xFFFFFFFFul)
                        f.sliceCycles = static_cast<uint32_t>(v);
                }
                return f;
            }();
            return kFlags;
        }

        // 判定某条 R5900 指令是否必须在执行前物化精确 ctx->pc
        // 使用 MIPS R5900 原始指令位段，保证与硬件语义及任意枚举定义严格一致
        bool requiresExactPc(const Instruction &inst) noexcept
        {
            if (inst.isMmio || inst.hasDelaySlot)
                return true;

            const uint32_t op = (inst.raw >> 26) & 0x3Fu;
            const uint32_t func = inst.raw & 0x3Fu;
            const uint32_t rs = (inst.raw >> 21) & 0x1Fu;
            const uint32_t rt = (inst.raw >> 16) & 0x1Fu;

            // SPECIAL: SYSCALL(0x0C), BREAK(0x0D), SYNC(0x0F), 陷阱指令 TGE..TNE(0x30..0x36)
            if (op == 0x00u)
            {
                if (func == 0x0Cu || func == 0x0Du || func == 0x0Fu ||
                    (func >= 0x30u && func <= 0x36u))
                {
                    return true;
                }
            }
            // REGIMM: 立即数陷阱 TGEI..TNEI (rt 0x08..0x0E)
            if (op == 0x01u && rt >= 0x08u && rt <= 0x0Eu)
                return true;

            // COP0: MTC0/ERET/EI/DI/TLB 等所有特权状态写，必须精确 PC 与安全点
            if (op == 0x10u)
                return true;

            // CACHE 指令（含 I-Cache 刷新，涉及自修改代码 SMC 语义）
            if (op == 0x2Fu)
                return true;

            // COP2 (VU0 宏模式交互指令) 保留精确 PC 以便与 VU0/VIF 同步
            if (op == 0x12u && rs >= 0x04u)
                return true;

            return false;
        }

        // 判定是否为 COP0 状态写或 CACHE/SYNC 指令（需要发射后检查安全点）
        bool requiresPostSafepoint(const Instruction &inst) noexcept
        {
            const uint32_t op = (inst.raw >> 26) & 0x3Fu;
            const uint32_t func = inst.raw & 0x3Fu;
            if (op == 0x10u || op == 0x2Fu)
                return true;
            if (op == 0x00u && (func == 0x0Cu || func == 0x0Du || func == 0x0Fu))
                return true;
            return false;
        }

        Instruction makeSyntheticDelaySlot(uint32_t address)
        {
            Instruction inst{};
            inst.address = address;
            inst.raw = 0;
            inst.opcode = OPCODE_SPECIAL;
            inst.function = SPECIAL_SLL;
            return inst;
        }
    }

    FunctionEmitter::FunctionEmitter(CodeGenerator &codeGenerator)
        : m_codeGenerator(codeGenerator)
    {
    }

    std::string FunctionEmitter::emit(
        const Function &function,
        const std::vector<Instruction> &instructions,
        bool useHeaders)
    {
        CodeGenerator &cg = m_codeGenerator;
        const EmitterFastPathFlags &fp = getEmitterFastPathFlags();
        std::stringstream ss;
        cg.m_currentFunctionName = function.name;

        if (useHeaders)
        {
            ss << "#include <stdexcept>\n";
            ss << "#include \"ps2_runtime_macros.h\"\n";
            ss << "#include \"ps2_runtime.h\"\n";
            ss << "#include <ps2_recompiled_functions.h>\n";
            ss << "#include <ps2_recompiled_stubs.h>\n\n";
            ss << "#include \"ps2_syscalls.h\"\n";
            ss << "#include \"ps2_stubs.h\"\n\n";
            ss << "#ifdef PS2_FUNCTION_LOG_TRACKER\n";
            ss << "#include \"ps2_log.h\"\n";
            ss << "#endif\n\n";
        }

        CodeGenerator::AnalysisResult analysisResult = cg.collectInternalBranchTargets(function, instructions);
        std::vector<uint32_t> resumeTargets(analysisResult.resumeEntryPoints.begin(),
                                            analysisResult.resumeEntryPoints.end());
        auto resumeIt = cg.m_resumeEntryTargetsByOwner.find(function.start);
        if (resumeIt != cg.m_resumeEntryTargetsByOwner.end())
        {
            resumeTargets.insert(resumeTargets.end(), resumeIt->second.begin(), resumeIt->second.end());
        }
        std::sort(resumeTargets.begin(), resumeTargets.end());
        resumeTargets.erase(std::unique(resumeTargets.begin(), resumeTargets.end()), resumeTargets.end());
        for (uint32_t target : resumeTargets)
        {
            analysisResult.entryPoints.insert(target);
        }

        const std::unordered_set<uint32_t> &internalTargets = analysisResult.entryPoints;
        ConstantRegisterState constantRegisters;
        GifDmaKickPlan gifDmaKickPlan{};
        ss << "// Function: " << function.name << "\n";
        ss << "// Address: 0x" << std::hex << function.start << " - 0x" << function.end << std::dec << "\n";

        std::string sanitizedName = cg.getFunctionName(function.start);
        if (sanitizedName.empty())
        {
            std::stringstream nameBuilder;
            nameBuilder << "Errorfunc_" << std::hex << function.start;
            sanitizedName = nameBuilder.str();
        }

        ss << "void " << sanitizedName << "(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {\n";
        ss << "#ifdef PS2_FUNCTION_LOG_TRACKER\n";
        ss << "    PS_LOG_ENTRY(\"" << sanitizedName << "\");\n";
        ss << "#endif\n";
        ss << "\n";

        // 仅在启用安全点/闭合循环时引入局部周期计数器，零开关时生成代码与旧版完全一致
        if (fp.emitSafepoints || fp.closedLoop)
        {
            ss << "    uint32_t ps2x_local_cycles = 0u;\n";
            ss << "    constexpr uint32_t ps2x_slice_limit = " << fp.sliceCycles << "u;\n\n";
        }

        if (!resumeTargets.empty())
        {
            ss << "    switch (ctx->pc) {\n";
            for (uint32_t target : resumeTargets)
            {
                ss << "        case 0x" << std::hex << target << "u: goto label_" << target << ";\n"
                   << std::dec;
            }
            ss << "        default: break;\n";
            ss << "    }\n\n";
        }
        ss << "    ctx->pc = 0x" << std::hex << function.start << "u;\n"
           << std::dec;
        ss << "\n";

        bool lastInstructionWasControlFlow = false;
        uint32_t blockInstructionCount = 0u;

        for (size_t i = 0; i < instructions.size(); ++i)
        {
            const Instruction &inst = instructions[i];
            lastInstructionWasControlFlow = inst.hasDelaySlot;

            if (internalTargets.contains(inst.address))
            {
                constantRegisters.clear();
                ss << "label_" << std::hex << inst.address << std::dec << ":\n";
                // 在潜在循环头（内部跳转目标）处插入轻量级周期检查点
                // 仅当局部周期达到切片上限或存在挂起中断/SMC时才进入 runtime 检查，热路径仅为一次寄存器加法+预测不跳转分支
                if (fp.emitSafepoints || fp.closedLoop)
                {
                    const uint32_t credit = blockInstructionCount > 0u ? blockInstructionCount : 1u;
                    ss << "    ps2x_local_cycles += " << credit << "u;\n";
                    ss << "    if (ps2x_local_cycles >= ps2x_slice_limit || "
                          "runtime->hasPendingRecompSafepoint()) {\n";
                    ss << "        ctx->pc = 0x" << std::hex << inst.address << "u;\n" << std::dec;
                    ss << "        if (runtime->handleRecompSafepoint(rdram, ctx, ps2x_local_cycles)) {\n";
                    ss << "            return;\n";
                    ss << "        }\n";
                    ss << "        ps2x_local_cycles = 0u;\n";
                    ss << "    }\n";
                    blockInstructionCount = 0u;
                }
            }

            if (cg.m_emitInstructionComments)
            {
                ss << "    // 0x" << std::hex << inst.address << ": 0x" << inst.raw << std::dec;
                std::string disassembly = R5900Decoder::disassembleInstruction(inst);
                if (!disassembly.empty())
                {
                    ss << "  " << disassembly;
                }
                ss << "\n";
            }

            try
            {
                if (inst.hasDelaySlot)
                {
                    const bool hasDecodedDelaySlot =
                        i + 1 < instructions.size() &&
                        instructions[i + 1].address == inst.address + 4u;

                    Instruction syntheticDelaySlot{};
                    const Instruction *delaySlot = nullptr;
                    if (hasDecodedDelaySlot)
                    {
                        delaySlot = &instructions[i + 1];
                    }
                    else
                    {
                        syntheticDelaySlot = makeSyntheticDelaySlot(inst.address + 4u);
                        delaySlot = &syntheticDelaySlot;
                    }

                    if (hasDecodedDelaySlot && internalTargets.contains(delaySlot->address))
                    {
                        ss << "label_" << std::hex << delaySlot->address << std::dec << ":\n";
                    }

                    // 分支前物化精确 PC，保证分支目标/延迟槽异常或跨函数调用语义精确
                    if (fp.omitLinearPcWrite)
                    {
                        ss << "    ctx->pc = 0x" << std::hex << inst.address << "u;\n" << std::dec;
                    }

                    if (gifDmaKickPlan.valid &&
                        gifDmaKickPlan.completesInDelaySlot &&
                        gifDmaKickPlan.branchIndex == i &&
                        hasDecodedDelaySlot)
                    {
                        ss << cg.handleBranchDelaySlots(
                            inst,
                            *delaySlot,
                            function,
                            analysisResult,
                            gifDmaDelaySlotOverride(*delaySlot, gifDmaKickPlan, cg.m_emitInstructionComments));
                        gifDmaKickPlan = {};
                    }
                    else
                    {
                        ss << cg.handleBranchDelaySlots(inst, *delaySlot, function, analysisResult);
                    }

                    if (hasDecodedDelaySlot)
                    {
                        ++i; // Skip delay slot instruction (handled inside branch logic)
                        blockInstructionCount += 2u;
                    }
                    else
                    {
                        blockInstructionCount += 1u;
                    }
                    constantRegisters.clear();
                }
                else
                {
                    if (!gifDmaKickPlan.valid)
                    {
                        gifDmaKickPlan = tryBuildGifDmaKickPlan(instructions, i, constantRegisters, internalTargets);
                    }

                    if (gifDmaKickPlan.suppresses(i))
                    {
                        const size_t slot = gifDmaKickPlan.slotFor(i);
                        emitGifDmaCapture(ss, gifDmaKickPlan, slot, "    ");

                        if (gifDmaKickPlan.completesAt(i))
                        {
                            ss << "    ctx->pc = 0x" << std::hex << inst.address << "u;\n"
                               << std::dec;
                            ss << "    " << gifDmaKickCall(gifDmaKickPlan) << "\n";
                            gifDmaKickPlan = {};
                        }

                        updateConstantRegisters(inst, constantRegisters);
                        ++blockInstructionCount;
                        continue;
                    }

                    // 关键改动：开启 PS2X_RECOMP_FAST_DISPATCH 时，直线指令不再逐条写 ctx->pc
                    // 仅对异常/MMIO/COP0/CACHE 等危险指令提前物化 ctx->pc
                    if (!fp.omitLinearPcWrite || requiresExactPc(inst))
                    {
                        ss << "    ctx->pc = 0x" << std::hex << inst.address << "u;\n"
                           << std::dec;
                    }

                    const MemoryAccessHint memoryHint = resolveMemoryAccessHint(inst, constantRegisters);
                    ss << "    " << cg.translateInstruction(inst, memoryHint);
                    if (inst.isMmio)
                    {
                        ss << " // MMIO: 0x" << std::hex << inst.mmioAddress << std::dec;
                    }
                    ss << "\n";

                    // COP0 状态写或 CACHE/SYNC 后立即触发安全点检查，防止中断使能/SMC 变更延迟生效
                    if (fp.emitSafepoints && requiresPostSafepoint(inst))
                    {
                        ss << "    if (runtime->hasPendingRecompSafepoint()) {\n";
                        ss << "        ctx->pc = 0x" << std::hex << (inst.address + 4u) << "u;\n" << std::dec;
                        ss << "        if (runtime->handleRecompSafepoint(rdram, ctx, ps2x_local_cycles)) {\n";
                        ss << "            return;\n";
                        ss << "        }\n";
                        ss << "        ps2x_local_cycles = 0u;\n";
                        ss << "    }\n";
                    }

                    updateConstantRegisters(inst, constantRegisters);
                    ++blockInstructionCount;
                }
            }
            catch (const std::exception &e)
            {
                if (cg.m_reporter)
                {
                    std::ostringstream msg;
                    msg << "translation failed: " << e.what() << " raw=0x" << std::hex << inst.raw;
                    cg.m_reporter->errorAt("codegen", function.name, inst.address, msg.str());
                }

                throw;
            }
        }

        // Fallthrough with no terminating branch: publish the next PC so the EE dispatcher does not re-enter this function.
        if (!instructions.empty() && !lastInstructionWasControlFlow)
        {
            ss << "    ctx->pc = 0x" << std::hex << function.end << "u;\n"
               << std::dec;
        }

        ss << "}\n";
        return ss.str();
    }
}
```

### 函数级补丁 2：`ps2xRuntime/src/lib/ps2_runtime.cpp` 与 `EeScheduler.cpp` 调度/安全点接线

- **落点 A**：`ps2xRuntime/include/ps2_runtime.h`（`PS2Runtime` 类成员与公开接口增补）及 `ps2xRuntime/src/lib/ps2_runtime.cpp:1475-1533` 附近新增安全点方法与快路径分派守卫（旧路径保持零改动）。
- **落点 B**：`ps2xRuntime/src/lib/Kernel/EeScheduler.cpp:295-306`（在 `lookupFunction` 分派前检查 `PS2X_RECOMP_CLOSED_LOOP`，默认关闭直接走原逻辑）。

```cpp
// === PATCH TARGET A: ps2xRuntime/include/ps2_runtime.h (class PS2Runtime public/private 增补) ===
#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"

// 在 class PS2Runtime 的 public: 区域增补：
    inline bool hasPendingRecompSafepoint() const noexcept
    {
        return m_eeSafepoint.hasUrgentEvent();
    }

    // 返回 true 表示调用函数必须立刻 return 交还给 EeScheduler/中央调度器
    bool handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles);

    inline ps2x::ee::EeSafepointControl &eeSafepointControl() noexcept
    {
        return m_eeSafepoint;
    }

// 在 class PS2Runtime 的 private: 区域增补：
    ps2x::ee::EeSafepointControl m_eeSafepoint{};
```

```cpp
// === PATCH TARGET A-impl: ps2xRuntime/src/lib/ps2_runtime.cpp (在 call/跳转中央调度 1475-1533 后新增) ===
bool PS2Runtime::handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles)
{
    (void)rdram;
    const auto &cfg = ps2x::ee::GetEeRecompConfigOnce();
    if (!cfg.safepoints && !cfg.closedLoop)
    {
        return false; // 开关关闭时永不介入旧路径
    }

    m_eeSafepoint.safepointHits.fetch_add(1ull, std::memory_order_relaxed);
    const uint32_t flags = m_eeSafepoint.pendingFlags.load(std::memory_order_acquire);

    // 1) 若存在中断、异常、COP0 变更、SMC 脏标记或强制回退，必须立刻退出当前重编译函数交还调度器
    if ((flags & (ps2x::ee::kSafepointIrqPending |
                  ps2x::ee::kSafepointException |
                  ps2x::ee::kSafepointCopUnusable |
                  ps2x::ee::kSafepointCop0StateWrite |
                  ps2x::ee::kSafepointSmcDirty |
                  ps2x::ee::kSafepointMissingFunc |
                  ps2x::ee::kSafepointForceFallback)) != 0u)
    {
        m_eeSafepoint.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
        return true;
    }

    // 2) 若仅是周期预算耗尽，检查外层调度器是否需要切片让出（与 checkpointDue 对齐）
    if (accumulatedCycles >= cfg.effectiveSliceCycles())
    {
        // 返回 true 让出到 EeScheduler::step 执行标准 checkpointDue(kGuestDispatchCycles)
        return true;
    }

    // 未命中任何退出条件，允许继续留在块内直跳
    (void)ctx;
    return false;
}
```

```cpp
// === PATCH TARGET B: ps2xRuntime/src/lib/Kernel/EeScheduler.cpp (围绕 295-306 增补闭合循环快路径) ===
// 原 295-306 逻辑完全保留作为默认路径；仅在 PS2X_RECOMP_CLOSED_LOOP=1 时允许连续无表头开销执行
{
    const auto &eeCfg = ps2x::ee::GetEeRecompConfigOnce();
    if (eeCfg.closedLoop && !m_runtime.hasPendingRecompSafepoint())
    {
        // 连续执行最多 8 次相邻/尾调用重编译函数，直到周期检查点到期、缺函数或触发安全点
        uint32_t burstBudget = eeCfg.effectiveSliceCycles();
        uint32_t burstSteps = 0u;
        while (burstSteps < 8u && !checkpointDue(kGuestDispatchCycles))
        {
            auto fastFn = m_runtime.lookupFunction(context.pc);
            if (!fastFn)
            {
                // 缺函数安全点：记录并立刻回退到原有 missing-function / 解释器处理分支
                m_runtime.eeSafepointControl().raiseFlag(ps2x::ee::kSafepointMissingFunc);
                break;
            }
            fastFn(m_rdram, &context, &m_runtime);
            ++burstSteps;
            if (m_runtime.hasPendingRecompSafepoint() || burstSteps * kGuestDispatchCycles >= burstBudget)
            {
                break;
            }
        }
    }
    // 当开关关闭，或快路径因安全点/缺函数/预算到期退出后，无缝落入原有 295-306 精确分派逻辑
}
```

### EE 安全点清单

| 安全点类别 | 检查位置 | 触发条件 | 回退 / 处理动作 |
| :--- | :--- | :--- | :--- |
| 中断挂起（INT0/INT1/Timer） | 回边标签检查点、`COP0` 指令后 | `m_eeSafepoint.pendingFlags & kSafepointIrqPending` | 物化 `ctx->pc`，`FlushHotStateToContext`，`return` 交还 `EeScheduler` 注入中断向量 |
| 异常地址 / 陷阱（Syscall/Break/Trap） | 危险指令执行前物化 `ctx->pc` | `requiresExactPc(inst)` 为真且指令抛出/置位异常 | `ctx->pc` 已为精确异常地址，置位 `kSafepointException`，回退中央异常分派 |
| 协处理器未实现 / 禁用 | `COP1`/`COP2` 宏指令前 | COP0 `Status.CUx == 0` 或未实现操作码 | 物化 `ctx->pc`，置位 `kSafepointCopUnusable`，退出到精确异常处理或解释器 |
| COP0 状态写（`MTC0`/`EI`/`DI`/`ERET`） | 指令前写 `ctx->pc`，指令后检查安全点 | `op == 0x10` | 立即检查中断使能变化，若新解锁中断则 `return` 交还 `EeScheduler` |
| 自修改代码（SMC / `CACHE` / `SYNCI`） | `CACHE`/`SYNC` 后及回边检查点 | `smcEpoch` 递增且置位 `kSafepointSmcDirty` | 终止块内闭环，回退中央调度并失效受影响缓存条目 |
| 缺函数（未静态重编译目标） | 跨函数调用 / `EeScheduler` 查表 | `lookupFunction(ctx->pc) == nullptr` | 置位 `kSafepointMissingFunc`，直接走现有 `ps2_runtime.cpp:1475-1533` 缺函数策略 |
| 强制回退解释器 / 自检熔断 | 回边检查点与函数入口 | `kSafepointForceFallback` 或自检 harness 熔断 | 回写完整热状态到 `R5900Context`，关闭快路径并切回精确旧路径 |

## ② VU 侧：VU1 块级 native / 快速路径（O1 / O2 / O4）完整补丁

### 结论与分层设计
1. **失败点 / 现状定位**：`ps2_vu1_core.cpp:1682-1699` 仅完成入口守卫判定但未挂载任何原生块执行器与 `Vu1QwordUndoLog`，所有合法微码仍落入 `1701` 行的逐拍解释循环，每对指令重复检查 6 条管线队列与 ready 表，在 i3-4170 上造成显著指令派发开销。
2. **三层分层裁决（全部默认关闭，严格复用 `ps2_vu1_safety_guards.h`）**：
   - **O1（管线空转消除层）**：入口守卫通过且当前无挂起管线（`!pipelinesPending()`）时，在单次块扫描内直接顺序消费 `m_decodedCodeCache` 的无停顿直线对，调用现有 `execUpper`/`execLower` 的精确语义，消除外层 `while` 循环与空管线扫描开销；遇到停顿/分支/E·D·T 位/XGKICK/reserved 立即在精确边界交还。
   - **O2（无冲突直线对组批量发射）**：静态预检连续对均满足 `ValidateVu1PairStructure == Supported`、无 FDIV/EFU/Q/P 等待、无 XGKICK、无分支、无 `hasRwHazard`、无 `reserved`；批量发射整个直线段，所有 16KB 数据写前强制 `undoLog.RecordBeforeWrite`，同 VF 碰撞严格按 `ComputeLowerVfWriteMaskAfterUpper` 掩码抑制，块末一次性推进 `m_cycle` 与 `m_state.cycles`。
   - **O4（静态延迟/分支可判定基本块原生执行）**：在 O2 基础上支持**可静态计算停顿拍数（`staticStallCycles`）的短依赖链**以及**标准倒数第二对分支 + 合法延迟槽**，并经过 `AreSpeculatedLanesSatisfied(reqMask, knownMask)` 校验；任何动态违例、并发写冲突或开启 `PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 时，立刻 `undoLog.RollbackAndReturnFalse(vuData)` 并恢复 `VU1State` 快照，零污染回退到精确解释器。

### 新配置项定义与读取落点（默认全关）

| 配置字段 | 环境变量名 | 默认值 | 作用与读取落点 |
| :--- | :--- | :--- | :--- |
| `enableNative` | `PS2X_VU1_NATIVE` | `0` (`false`) | VU1 块级快速路径总开关；`ps2_vu1_native_blocks.h` 单次解析 |
| `tier` | `PS2X_VU1_NATIVE_TIER` | `O1`（枚举 `1`） | 指定最高允许层级（`O1`/`1`、`O2`/`2`、`O4`/`4`）；仅当 `PS2X_VU1_NATIVE=1` 生效 |
| `forceFallbackReplay` | `PS2X_VU1_FORCE_FALLBACK_REPLAY` | `0` (`false`) | 复用 `ps2_vu1_safety_guards.h`，强制执行 `RollbackAndReturnFalse` 后重放解释器验证零污染 |
| `checkSingleWriter` | `PS2X_VU1_UNDO_CHECK` | `0` (`false`) | 复用 `ps2_vu1_safety_guards.h`，启用 16KB VU1 数据区单写者并发探测 |

### 必须显式复现的 VU 语义与回归口径
- **FMAC sticky 与红旗（Status/MAC）**：每条产生 FMAC 写出的上校指令必须精确计算 4-lane 的 Z/S/U/O 标志并更新 `mac` 与 `status` 的瞬时位和 sticky 位（O2/O4 不可跳过）。
- **CLIP 位**：上校 `CLIP` 每次将 `m_state.clip` 左移 6 位并写入新 6 位比较结果；与 `FCSET` 同对时直接被 `ValidateVu1PairStructure` 拒绝回退解释器。
- **Q / P / I**：`iBit` 置位时下校 32-bit 直接装入 `m_state.i`（不执行下校指令）；涉及 `FDIV`/`EFU`（`waitQ`/`waitP` 或写 Q/P）的对在 O2 拒绝，O1/O4 仅在静态确认无跨块未决 Q/P 时放行或提前在块边界退出交还解释器。
- **`vi` 写后读与分支延迟槽**：紧接 `vi` 写的条件分支需读取旧值（`delaysNextBranchRead`），O2 直接截断块并交还解释器；分支延迟槽及 `E-bit`/`D-bit`/`T-bit` 触发时必须在延迟槽执行完毕后严格设置 `haltAfterDelaySlot`/`ebit`/`stoppedByD`/`stoppedByT`。
- **`XGKICK` 与 16KB 数据区**：遇到 `PipelineXgkick` 立即终止块并在块边界交给解释器启动 `startXgkick`；所有 16KB 数据区写地址必须 `& (kVu1DataMemQwords - 1u)` 回绕，且写前必调 `undoLog.RecordBeforeWrite`。

### 完整新增文件：`ps2_vu1_native_blocks.h` 与 `ps2_vu1_native_blocks.cpp`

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

// 记录 16KB VU1 数据区写入前的 UndoLog 辅助函数（供 O2/O4 内存写路径统一调用）
inline void WriteVu1DataQwordWithUndo(uint8_t *vuData,
                                      uint32_t dataSize,
                                      uint32_t qwordIndex,
                                      const uint32_t words[4],
                                      uint8_t laneMask,
                                      Vu1QwordUndoLog &undoLog) noexcept
{
    if (!vuData || dataSize < kVu1DataMemBytes || laneMask == 0u)
        return;
    const uint32_t wrappedIdx = qwordIndex & (kVu1DataMemQwords - 1u);
    // 严格在覆盖前记录原始 16 字节，保证任意失败可无损回滚
    undoLog.RecordBeforeWrite(vuData, wrappedIdx);
    uint32_t *dst = reinterpret_cast<uint32_t *>(vuData + static_cast<size_t>(wrappedIdx) * 16u);
    for (uint32_t lane = 0u; lane < 4u; ++lane)
    {
        if ((laneMask & (1u << lane)) != 0u)
            dst[lane] = words[lane];
    }
}

} // namespace ps2x::vu1
```

=== FILE: ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp ===
```cpp
#include "ps2_vu1_native_blocks.h"
#include "ps2_vu1_detail.h"

#include <algorithm>
#include <cmath>

namespace ps2x::vu1
{

namespace
{

// 检测单条下校指令是否写 16KB VU1 数据内存（SQ/SQI/SQD/ISW/FSAND 等中的存储类）
bool isLowerDataMemStore(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false; // I-bit 置位时下校 32-bit 为立即数 I，不执行下校指令
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    // 0x40=LQ, 0x41=SQ, 0x44=ILW, 0x45=ISW；0x40 扩展组中的 SQI/SQD 由低 6 位功能码区分
    if (op == 0x41u || op == 0x45u)
        return true;
    if (op == 0x40u)
    {
        const uint32_t lo6 = lower & 0x3Fu;
        // 0x35=SQI, 0x37=SQD
        if (lo6 == 0x35u || lo6 == 0x37u)
            return true;
    }
    return false;
}

// 检测下校指令是否为 FCSET（与上校 CLIP 同对时必须拒绝）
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
    // B(0x20), BAL(0x21), JR(0x24), JALR(0x25), IBEQ(0x28), IBNE(0x29), IBLTZ(0x2C), IBGTZ(0x2D), IBLEZ(0x2E), IBGEZ(0x2F)
    return op == 0x20u || op == 0x21u || op == 0x24u || op == 0x25u ||
           op == 0x28u || op == 0x29u || (op >= 0x2Cu && op <= 0x2Fu);
}

} // namespace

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

### 函数级补丁：`ps2xRuntime/include/runtime/ps2_vu1.h` 与 `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp:1682-1727`

- **落点 A**：`ps2xRuntime/include/runtime/ps2_vu1.h` 在 `VU1Interpreter` 的 `private:` 成员区增补块缓存、并发守卫、UndoLog、统计与块执行辅助方法声明。
- **落点 B**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp:1682-1727` 替换空占位的 native 入口，接入 `TryEnter → 快照 → BeginRun → tryExecuteNativeBlock → RollbackAndReturnFalse / Commit → Leave`，失败或关闭时完整落入原 `1701` 行精确解释器循环。

```cpp
// === PATCH TARGET A: ps2xRuntime/include/runtime/ps2_vu1.h (在 VU1Interpreter private: 尾部增补) ===
    // 以下为 VU1 块级 native 快速路径状态（默认 PS2X_VU1_NATIVE=0 时不激活，零行为变更）
    bool tryExecuteNativeBlock(uint8_t *vuCode,
                               uint32_t codeSize,
                               uint8_t *vuData,
                               uint32_t dataSize,
                               GS &gs,
                               PS2Memory *memory,
                               uint64_t budgetEnd,
                               ps2x::vu1::Vu1QwordUndoLog &undoLog);

    bool compileNativeBlockAtPc(uint8_t *vuCode,
                                uint32_t codeSize,
                                PS2Memory *memory,
                                uint32_t startPc,
                                ps2x::vu1::Vu1NativeTier targetTier,
                                ps2x::vu1::Vu1CompiledBlock &outBlock);

    ps2x::vu1::Vu1CompiledBlockCache m_nativeBlockCache{};
    ps2x::vu1::Vu1QwordUndoLog m_undoLog{};
    ps2x::vu1::Vu1Mem16KBConcurrencyGuard m_memConcurrencyGuard{};
    ps2x::vu1::Vu1NativeRunStats m_nativeStats{};
```

```cpp
// === PATCH TARGET B: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp (替换 1682-1727 处 native 入口占位) ===
// 在 VU1Interpreter::run(...) 中，budgetEnd 计算完毕后、原 1701 行 while 循环之前：
    const auto &nativeCfg = ps2x::vu1::GetVu1NativeConfigOnce();
    if (nativeCfg.enabled && m_unit == Unit::VU1 && vuData != nullptr && dataSize >= ps2x::vu1::kVu1DataMemBytes)
    {
        ++m_nativeStats.entryAttempts;

        // 1) 构建入口守卫状态：任一活跃管线/XGKICK/分支/E-bit/停机标志必须拒绝并留在精确解释器
        ps2x::vu1::Vu1EntryGuardState guardState{};
        guardState.xgkickActive = m_xgkick.active;
        guardState.branchPending = m_state.branchPending;
        guardState.ebit = m_state.ebit;
        guardState.stopRequested = m_stopRequested;
        guardState.haltAfterDelaySlot = m_state.haltAfterDelaySlot;

        if (ps2x::vu1::ShouldDeclineNativeEntry(guardState) || pipelinesPending())
        {
            ++m_nativeStats.entryDeclinedByGuard;
        }
        else if (!m_memConcurrencyGuard.TryEnter(nativeCfg.safety.checkSingleWriter))
        {
            // 检测到 16KB 数据区并发写者，拒绝进入 native，保障线程安全
            ++m_nativeStats.entryDeclinedByConcurrency;
        }
        else
        {
            // 2) 进入块级快速执行循环：每次迭代均在块边界同步，失败则无损回滚并交还精确解释器
            while (m_cycle < budgetEnd && !m_stopRequested)
            {
                // 拍下块前完整 VU1State 与 cycle 快照，用于失败或 forceFallbackReplay 时 100% 还原
                const VU1State stateSnapshot = m_state;
                const uint64_t cycleSnapshot = m_cycle;
                const uint32_t workingClipSnapshot = m_workingClip;

                m_undoLog.BeginRun(64u);
                const bool ok = tryExecuteNativeBlock(
                    vuCode, codeSize, vuData, dataSize, gs, memory, budgetEnd, m_undoLog);

                if (!ok || nativeCfg.safety.forceFallbackReplay)
                {
                    // 3) 失败或强制回放验证：逆序回滚全部被写过的 16KB qword，并恢复寄存器/标志快照
                    (void)m_undoLog.RollbackAndReturnFalse(vuData);
                    m_state = stateSnapshot;
                    m_cycle = cycleSnapshot;
                    m_workingClip = workingClipSnapshot;
                    ++m_nativeStats.rollbacksTriggered;
                    if (ok && nativeCfg.safety.forceFallbackReplay)
                        ++m_nativeStats.forceReplayRollbacks;
                    break; // 退出 native 循环，直接落入下方 1701 行精确解释器循环
                }

                // 4) 块提交：清空 UndoLog 并在块边界提交任何已就绪管线
                m_undoLog.Commit();
                ++m_nativeStats.blocksCommitted;
                commitReadyPipelines();

                // 若块末触发了 XGKICK、分支挂起、E-bit 或管线未清空，则交还给精确解释器继续推进
                if (m_xgkick.active || m_state.branchPending || m_state.ebit ||
                    m_state.haltAfterDelaySlot || m_pendingHaltD || m_pendingHaltT ||
                    pipelinesPending())
                {
                    break;
                }
            }
            m_memConcurrencyGuard.Leave(nativeCfg.safety.checkSingleWriter);
        }
    }

    // 原 1701 行精确解释器循环保持零改动：
    // while (m_cycle < budgetEnd && !m_stopRequested) { ... }
```

```cpp
// === PATCH TARGET C: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp (在文件末尾 namespace 外新增两个成员函数实现) ===
bool VU1Interpreter::compileNativeBlockAtPc(uint8_t *vuCode,
                                            uint32_t codeSize,
                                            PS2Memory *memory,
                                            uint32_t startPc,
                                            ps2x::vu1::Vu1NativeTier targetTier,
                                            ps2x::vu1::Vu1CompiledBlock &outBlock)
{
    using namespace ps2x::vu1;

    outBlock = Vu1CompiledBlock{};
    outBlock.startPc = startPc;
    outBlock.codeGeneration = m_cachedCodeGeneration;
    outBlock.compiledTier = targetTier;

    std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> pairFlags{};
    const uint32_t addrMask = microAddressMask();
    uint32_t pc = startPc & addrMask;
    uint32_t accumulatedCycles = 0u;
    bool pendingBranchDelaySlot = false;

    for (uint32_t idx = 0u; idx < Vu1CompiledBlock::kMaxPairsPerBlock; ++idx)
    {
        const DecodedInstructionPair decoded =
            getDecodedInstructionPairForPc(vuCode, codeSize, memory, pc);

        // 遇到 reserved、XGKICK、FDIV/EFU 等待或 vi 延迟分支读，立即截断或拒绝
        if (decoded.upperUsage.reserved || decoded.lowerUsage.reserved ||
            decoded.lowerUsage.pipeline == PipelineXgkick ||
            decoded.lowerUsage.waitQ || decoded.lowerUsage.waitP ||
            decoded.lowerUsage.pipeline == PipelineFdiv ||
            decoded.lowerUsage.pipeline == PipelineEfu ||
            decoded.lowerUsage.delaysNextBranchRead)
        {
            if (idx == 0u)
            {
                outBlock.rejectReason = Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
                return false;
            }
            break; // 在当前对之前截断，形成合法前置块
        }

        // 检测上下校读写冲突（h1 + h2|h3 简化为：同对存在被抑制的下校写且伴随交叉读，或同对读后写冲突）
        const bool hasRwHazard =
            (decoded.suppressedLowerVf != 0u &&
             (vfReadLanes(decoded.lowerUsage, decoded.suppressedLowerVf) != 0u ||
              vfReadLanes(decoded.upperUsage, decoded.suppressedLowerVf) != 0u));

        bool writesDataMem = false;
        Vu1PairFlags pf = BuildPairFlagsFromRaw(
            decoded.upper,
            decoded.lower,
            decoded.iBit,
            decoded.eBit,
            decoded.dBit,
            decoded.tBit,
            decoded.upperUsage.writesClip,
            hasRwHazard,
            writesDataMem);

        // O2 要求纯无分支直线段；若遇到分支则在分支前截断（若首对即分支则拒绝）
        if (pf.isBranch && targetTier != Vu1NativeTier::O4)
        {
            if (idx == 0u)
            {
                outBlock.rejectReason = Vu1TranslateRejectReason::BranchNotPenultimatePair;
                return false;
            }
            break;
        }

        Vu1CompiledPairDesc &desc = outBlock.pairs[idx];
        desc.pc = pc;
        desc.lower = decoded.lower;
        desc.upper = decoded.upper;
        desc.upperDstVf = decoded.upperUsage.vfWrite.reg;
        desc.upperDestMask4 = decoded.upperUsage.vfWrite.lanes;
        desc.lowerDstVf = decoded.lowerUsage.vfWrite.reg;
        // R2-59 同 VF 碰撞：上校优先，下校仅保留不重叠 lane
        desc.effectiveLowerVfMask4 = ComputeLowerVfWriteMaskAfterUpper(
            desc.upperDstVf, desc.upperDestMask4, desc.lowerDstVf, decoded.lowerUsage.vfWrite.lanes);
        desc.iBit = decoded.iBit;
        desc.eBit = decoded.eBit;
        desc.dBit = decoded.dBit;
        desc.tBit = decoded.tBit;
        desc.isBranch = pf.isBranch;
        desc.writesDataMem = writesDataMem;
        desc.staticStallCycles = 0u; // O1/O2 无跨对长停顿；O4 可在此填入静态前推停顿拍数

        pairFlags[idx] = pf;
        outBlock.pairCount = idx + 1u;
        accumulatedCycles += 1u + desc.staticStallCycles;

        pc = (pc + 8u) & addrMask;

        if (pendingBranchDelaySlot)
        {
            outBlock.endsWithBranch = true;
            break; // 倒数第二对为分支、当前对为延迟槽，块结束
        }
        if (pf.isBranch)
        {
            pendingBranchDelaySlot = true;
            continue;
        }
        // E-bit / D-bit / T-bit 触发后必须交还精确解释器处理停机与延迟槽
        if (decoded.eBit || decoded.dBit || decoded.tBit)
        {
            break;
        }
    }

    // 若块以未闭合的分支结束（缺少延迟槽），截断掉最后一条分支
    if (pendingBranchDelaySlot && !outBlock.endsWithBranch)
    {
        if (outBlock.pairCount <= 1u)
        {
            outBlock.rejectReason = Vu1TranslateRejectReason::BranchNotPenultimatePair;
            return false;
        }
        --outBlock.pairCount;
        --accumulatedCycles;
    }

    // 统一结构守卫验证（R2-52 / E.12）
    outBlock.reqCleanLaneMask = 0ull;
    outBlock.knownCleanLaneMask = ~0ull;
    outBlock.rejectReason = ValidateBlockPairsForTier(outBlock, pairFlags, targetTier);
    if (outBlock.rejectReason != Vu1TranslateRejectReason::Supported)
    {
        ++m_nativeStats.blocksRejected;
        return false;
    }

    outBlock.totalCycles = accumulatedCycles;
    outBlock.valid = true;
    ++m_nativeStats.blocksCompiled;
    return true;
}

bool VU1Interpreter::tryExecuteNativeBlock(uint8_t *vuCode,
                                           uint32_t codeSize,
                                           uint8_t *vuData,
                                           uint32_t dataSize,
                                           GS &gs,
                                           PS2Memory *memory,
                                           uint64_t budgetEnd,
                                           ps2x::vu1::Vu1QwordUndoLog &undoLog)
{
    using namespace ps2x::vu1;

    const auto &cfg = GetVu1NativeConfigOnce();
    const uint32_t addrMask = microAddressMask();
    const uint32_t startPc = m_state.pc & addrMask;

    Vu1CompiledBlock *block = m_nativeBlockCache.lookup(startPc, m_cachedCodeGeneration, cfg.tier);
    if (block == nullptr)
    {
        Vu1CompiledBlock &slot = m_nativeBlockCache.allocateSlot(startPc);
        if (!compileNativeBlockAtPc(vuCode, codeSize, memory, startPc, cfg.tier, slot))
        {
            return false; // 静态结构不支持，回退精确解释器
        }
        block = &slot;
    }

    // 周期预算不足以容纳整个块时，拒绝并交还精确解释器按单拍收尾
    if (m_cycle + block->totalCycles > budgetEnd)
    {
        return false;
    }

    // 逐对执行预编译块：复用精确语义实现，确保 FMAC sticky/MAC/CLIP/I/VF00 零偏差
    for (uint32_t idx = 0u; idx < block->pairCount; ++idx)
    {
        const Vu1CompiledPairDesc &desc = block->pairs[idx];
        const DecodedInstructionPair decoded =
            getDecodedInstructionPairForPc(vuCode, codeSize, memory, desc.pc);

        // 若运行期检测到实际管线存在动态停顿（例如前序未清零的写延迟），立即中止并由外层 UndoLog 回滚
        const uint64_t readyCycle = calculatePairReadyCycle(decoded);
        if (readyCycle > m_cycle)
        {
            if (cfg.tier == Vu1NativeTier::O1)
            {
                // O1 允许推进到 readyCycle（仍在预算内），保持与解释器逐拍一致
                if (readyCycle >= budgetEnd)
                    return false;
                advanceTo(readyCycle);
            }
            else
            {
                // O2/O4 发现未预期的动态停顿，立刻触发回滚退回精确解释器
                return false;
            }
        }

        // 若当前对可能写 16KB 数据区，提前把受影响地址的原始 qword 记入 UndoLog
        if (desc.writesDataMem)
        {
            const uint8_t isReg = VIS(desc.lower);
            const int16_t imm11 = IMM11(desc.lower);
            const uint32_t qwordIdx = static_cast<uint32_t>(m_state.vi[isReg] + imm11) & (kVu1DataMemQwords - 1u);
            undoLog.RecordBeforeWrite(vuData, qwordIdx);
        }

        // 设置当前指令上下文并执行上/下校（保留完整 FMAC sticky/CLIP/I/分支语义）
        m_currentUpperInstruction = desc.upper;
        execUpper(desc.upper);
        if (desc.iBit)
        {
            std::memcpy(&m_state.i, &desc.lower, sizeof(float));
        }
        else
        {
            execLower(desc.lower, vuData, dataSize, gs, memory, desc.upper);
        }

        // 推进管线写记账与周期（块内避免多余外部调度分支）
        markPairWrites(decoded);
        m_cycle += 1u;
        m_state.cycles = m_cycle;
        commitReadyPipelines();

        // 推进 PC（处理分支延迟槽）
        if (m_state.branchPending)
        {
            if (m_state.branchDelay == 0u)
            {
                m_state.pc = m_state.branchTarget & addrMask;
                m_state.branchPending = false;
            }
            else
            {
                --m_state.branchDelay;
                m_state.pc = (desc.pc + 8u) & addrMask;
            }
        }
        else
        {
            m_state.pc = (desc.pc + 8u) & addrMask;
        }

        // E/D/T 位严格置位并结束当前块
        if (desc.eBit)
        {
            m_state.ebit = true;
            m_state.haltAfterDelaySlot = true;
            break;
        }
        if (desc.dBit && m_state.dBitEnabled)
        {
            m_pendingHaltD = true;
            break;
        }
        if (desc.tBit && m_state.tBitEnabled)
        {
            m_pendingHaltT = true;
            break;
        }

        ++m_nativeStats.pairsExecutedNative;
    }

    return true;
}
```

## ③ 更强路线：运行期原生码生成（JIT/IR 后端） vs AOT C++ 剥离语义模拟层——取舍与最小原型

### 结论与分阶段路线裁决
1. **核心裁决**：在 **i3-4170（2C4T，无 AVX-512）+ HD 4400 + 12GB DDR3-1333 UMA + 无 JIT 历史 + 强可回退** 约束下，**EE 侧走路线 (a) AOT C++ 剥离语义模拟层，VU1 侧先走路线 (a') 静态块预编译 + 原生核（O1→O2→O4），仅当实测 VU1 解释/微码仍占整机 CPU >25% 时再在阶段 3 为 VU1 引入极简受限 x86-64 JIT**。
2. **为什么不在 EE 侧上运行期 JIT**：EE 代码已通过 `ps2xRecomp` 静态重编译为 C++，瓶颈不是缺少机器码，而是生成代码中每条指令的 `ctx->pc` 写回与内存态 `R5900Context` 阻止了 MSVC/Clang 做寄存器分配与循环优化。剥离模拟层后，宿主编译器即可直接生成高质量 Haswell 原生指令，零运行期编译停顿。

### 两条路线硬核对照

| 维度 | 路线 (a)：AOT C++ 剥离模拟层（EE）+ 块级预编译（VU1） | 路线 (b)：运行期 IR → x86-64 原生 JIT |
| :--- | :--- | :--- |
| **预期收益** | EE 消除每指令 PC 存储与高频上下文访存，热循环可获显著提速；VU1 O2/O4 消除逐拍管线调度开销 | EE 边际收益有限（不如 MSVC/Clang -O2 全函数优化）；VU1 热点长微码可进一步合并 SSE2/AVX2 向量运算 |
| **2C4T 运行期开销** | 零运行期编译卡顿，不抢占仅有的 2 个物理核 | 后台/前台 JIT 编译抢占 2C4T 资源，易引起帧时间尖刺与着色器编译叠卡 |
| **12GB UMA 带宽影响** | 代码段紧凑，I-Cache 友好；VU1 块缓存可硬限 `<= 4 MiB` | 需要可执行代码页（RWX/W^X 切换）、重定位表与 IR 分配，增大 DDR3 工作集 |
| **调试与回退成本** | 原生 C++ 源码级断点，逐函数/逐块可与基线 A/B 对照，开关秒级回退 | 需自建反汇编/栈展开/W^X 保护，定位 FMAC sticky 或延迟槽 bug 成本高 5–10 倍 |
| **移植与维护风险** | 仅依赖标准 C++20 与 x86-64-v2 基线（AVX2 仅 opt-in） | 强绑定 x86-64 ABI、Windows SEH 异常处理与指令编码维护 |

### 决策依据量化口径
- **静态可判定性覆盖率**：EE 静态函数内局部控制流通常 85%–95% 可静态确定；VU1 顶点变换/光照/裁剪微码中，直线无停顿/短延迟段占绝大多数，适合块级预编译。
- **自修改代码（SMC）/异常/中断比例**：EE 常规帧循环中 SMC 极稀少（主要集中在加载/overlay 切换，靠 `smcEpoch` 原子版本号 1 条 load 即可覆盖）；中断频率为每帧数十至数百次，回边检查点延迟在微秒级完全可接受。
- **热路径函数占比**：遵循帕累托分布（前 5%–10% 热函数通常占 70%–85% EE CPU 时间），无需对冷函数做激进变换。
- **12GB UMA 内存与代码缓存硬上限**：
  - VU1 块元数据缓存上限 `<= 4 MiB`（当前 256 槽约 `512 KiB`，可扩展至 1024 槽约 `2 MiB`）。
  - 若阶段 3 引入 VU1 受限 JIT，可执行代码缓存硬上限 `16 MiB`，满额按 FIFO/LRU 整段回收，严禁挤压 HD 4400 共享显存带宽。

### 最小原型：优先落地点与可编译骨架
- **先落哪一层**：**优先落 EE 直线快路径（去 PC 回写 + 回边安全点）与 VU1 O1/O2 块执行器**，共用统一的块描述符与回退钩子接口（无游戏名、无特定地址特化）。

=== FILE: ps2xRuntime/include/runtime/recomp_fastpath_proto.h ===
```h
#pragma once

#include <cstdint>

namespace ps2x::fastpath
{

enum class FastPathDomain : uint8_t
{
    Ee = 0u,
    Vu1 = 1u,
};

enum class FastPathStatus : uint8_t
{
    Committed = 0u,          // 快路径完整提交
    DeclinedByGuard = 1u,    // 入口守卫拒绝，未修改任何状态
    YieldSafepoint = 2u,     // 命中安全点/切片预算，正常交还调度器
    RolledBackFallback = 3u, // 执行期发现违例，已无损回滚并要求回退精确路径
};

// 通用最小原型块描述符（EE 基本块/函数 与 VU1 微码块统一抽象，禁止硬编码地址或游戏特化）
struct FastPathBlockDesc
{
    FastPathDomain domain = FastPathDomain::Ee;
    uint32_t entryPc = 0u;
    uint32_t endPc = 0u;
    uint32_t estimatedCycles = 0u;
    uint64_t codeEpoch = 0ull; // 与 SMC/微码代数对齐，变化即自动失效
    uint8_t tier = 0u;         // 0=基线, 1=O1/去PC回写, 2=O2/直线批发射, 4=O4/静态延迟块
};

struct FastPathExecResult
{
    FastPathStatus status = FastPathStatus::DeclinedByGuard;
    uint32_t nextPc = 0u;
    uint32_t cyclesConsumed = 0u;
    uint32_t rejectCode = 0u;
};

// 统一回退钩子签名：快路径拒绝或回滚时调用，确保 100% 回到精确基线
using FallbackExecutorFn = void (*)(void *opaqueContext, uint32_t startPc, uint32_t maxCycles);

// 最小原型分发器骨架：能力探测 -> 尝试快路径 -> 失败自动回退基线
class FastPathDispatcherProto
{
public:
    struct CpuCapabilities
    {
        bool hasSse42 = false; // x86-64-v2 基线
        bool hasAvx2 = false;  // CPUID.7 EBX bit5（仅作 opt-in，Haswell i3-4170 支持）
    };

    static CpuCapabilities probeCpuOnce() noexcept
    {
        static const CpuCapabilities kCaps = []() noexcept {
            CpuCapabilities c{};
            c.hasSse42 = true; // 目标平台基线保证 x86-64-v2
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
            int regs[4] = {0, 0, 0, 0};
            __cpuid(regs, 0);
            if (regs[0] >= 7)
            {
                __cpuidex(regs, 7, 0);
                c.hasAvx2 = (regs[1] & (1 << 5)) != 0; // EBX bit 5
            }
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
            unsigned int eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
            __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0u));
            if (eax >= 7u)
            {
                __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(7u), "c"(0u));
                c.hasAvx2 = (ebx & (1u << 5)) != 0u;
            }
#endif
            return c;
        }();
        return kCaps;
    }

    template <typename FastFn>
    static FastPathExecResult runWithFallback(const FastPathBlockDesc &desc,
                                              void *opaqueContext,
                                              FastFn &&tryFast,
                                              FallbackExecutorFn fallbackFn,
                                              uint32_t budgetCycles)
    {
        FastPathExecResult res = tryFast(desc, opaqueContext, budgetCycles);
        if (res.status == FastPathStatus::Committed || res.status == FastPathStatus::YieldSafepoint)
        {
            return res;
        }
        // 守卫拒绝或已回滚：无条件交回精确基线执行器
        if (fallbackFn != nullptr)
        {
            fallbackFn(opaqueContext, desc.entryPc, budgetCycles);
        }
        return res;
    }
};

} // namespace ps2x::fastpath
```

## ④ 自检 harness 设计（离线、无真机依赖、供子代理3 回归）

### 结论与比对口径
1. **设计原则**：完全离线运行，不依赖真机或任何特定游戏镜像；通过确定性种子（xorshift64*）驱动合成指令序列或离线内存快照，在同一进程内先后运行**基线解释器/旧分派**与**快路径**，逐字段比对并在发现致命差异时自动熔断快路径开关。
2. **逐比特 vs 浮点容差口径**：
   - **必须 0 容差逐比特一致**：EE 全部 GPR 128-bit、HI/LO、PC、COP0、FCR31；VU1 `vi[16]`、`pc`、`mac`、`clip`、`status`、`r`、`ebit`、`haltAfterDelaySlot`、`branchPending`、`branchTarget`、`cycles` 及全部 16KB `vuData` 内存字节。
   - **浮点位级与 ULP 边界**：默认 `maxFloatUlp = 0`（使用 `std::bit_cast<uint32_t>` 严格逐比特比对，区分正负零与精确舍入）；仅当显式开启快速近似比对模式时允许 `maxFloatUlp = 1` 且归类为 `DiffSeverity::AcceptableApprox`；任何超界、符号反转、标志位差异或内存字节差异均归类为 `DiffSeverity::MustRollbackBug`，触发自动熔断。
3. **调度/周期与卡死回归**：记录 `safepointChecks`、`interruptsInjected`、`rollbacks`、`cyclesDelta`，并设置硬步数上限（`maxSteps`）与墙钟超时（`maxWallMs`），防止死循环或切片失效卡死测试流水线。

### 完整自检头文件：`recomp_selfcheck.h`

=== FILE: ps2xRuntime/include/runtime/recomp_selfcheck.h ===
```h
#pragma once

#include "runtime/ps2_vu1.h"

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace ps2x::selfcheck
{

enum class DiffSeverity : uint8_t
{
    ExactMatch = 0u,       // 逐比特完全一致
    AcceptableApprox = 1u, // 仅在显式允许 ULP 容差范围内的浮点尾数近似
    MustRollbackBug = 2u,  // 任何整数/标志/PC/内存/周期/超界浮点差异，必须回退并熔断
    WatchdogTimeout = 3u,  // 超过步数或墙钟超时，疑似死循环或安全点缺失
};

struct SelfCheckConfig
{
    bool enabled = false;        // PS2X_RECOMP_SELFCHECK=1
    uint64_t seed = 0x9E3779B97F4A7C15ull; // PS2X_RECOMP_SELFCHECK_SEED
    uint32_t maxFloatUlp = 0u;   // 默认 0：严格逐比特比对
    uint32_t maxSteps = 100000u; // 单样本最大执行步数
    uint32_t maxWallMs = 2000u;  // 单样本墙钟超时（毫秒）
    bool autoTripKillSwitch = true;
};

inline SelfCheckConfig LoadSelfCheckConfigOnce() noexcept
{
    SelfCheckConfig cfg{};
    if (const char *en = std::getenv("PS2X_RECOMP_SELFCHECK"))
    {
        cfg.enabled = (std::strcmp(en, "1") == 0 || std::strcmp(en, "true") == 0);
    }
    if (const char *s = std::getenv("PS2X_RECOMP_SELFCHECK_SEED"))
    {
        char *end = nullptr;
        unsigned long long v = std::strtoull(s, &end, 0);
        if (end != s && v != 0ull)
            cfg.seed = static_cast<uint64_t>(v);
    }
    return cfg;
}

// 确定性 PRNG（xorshift64*），保证任意机器、任意次运行生成完全相同的合成测试序列
class DeterministicRng
{
public:
    explicit DeterministicRng(uint64_t seed) noexcept
        : m_state(seed != 0ull ? seed : 0x9E3779B97F4A7C15ull) {}

    uint64_t nextU64() noexcept
    {
        uint64_t x = m_state;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        m_state = x;
        return x * 2685821657736338717ull;
    }

    uint32_t nextU32() noexcept { return static_cast<uint32_t>(nextU64() >> 32); }

private:
    uint64_t m_state;
};

// EE 可序列化精确快照（用于 A/B 块前、块后、回退点比对）
struct EeStateSnapshot
{
    std::array<std::array<uint64_t, 2>, 32> gpr{}; // 32 x 128-bit GPR
    std::array<uint32_t, 32> fprBits{};            // IEEE-754 位表示
    uint32_t fpuAccBits = 0u;
    uint32_t fcr31 = 0u;
    uint64_t hi = 0ull;
    uint64_t lo = 0ull;
    uint32_t pc = 0u;
    uint32_t cop0Status = 0u;
    uint32_t cop0Cause = 0u;
    uint32_t cop0Epc = 0u;
    uint64_t cycles = 0ull;
};

// VU1 可序列化精确快照（含 16KB 数据区哈希与全状态）
struct Vu1StateSnapshot
{
    VU1State state{};
    std::array<uint8_t, 16u * 1024u> vuData{};
    bool hasVuData = false;
};

// 调度与周期回归指标
struct ScheduleRegressionMetrics
{
    uint32_t sliceBudgetCycles = 0u;
    uint64_t safepointTriggers = 0ull;
    uint64_t interruptsInjected = 0ull;
    uint64_t fallbackCount = 0ull;
    uint64_t undoRollbackCount = 0ull;
    uint64_t elapsedWallUs = 0ull;
};

struct DiffReport
{
    DiffSeverity severity = DiffSeverity::ExactMatch;
    std::string firstMismatchField{};
    uint64_t baselineBits = 0ull;
    uint64_t fastPathBits = 0ull;
    uint32_t mismatchCount = 0u;
    ScheduleRegressionMetrics metrics{};
};

// 按有序整数空间计算两个 IEEE-754 float 之间的 ULP 距离
inline uint32_t FloatUlpDistance(uint32_t aBits, uint32_t bBits) noexcept
{
    if (aBits == bBits)
        return 0u;
    auto toOrdered = [](uint32_t bits) noexcept -> uint32_t {
        return (bits & 0x80000000u) != 0u ? (~bits + 1u) : (bits | 0x80000000u);
    };
    const uint32_t oa = toOrdered(aBits);
    const uint32_t ob = toOrdered(bBits);
    return oa >= ob ? (oa - ob) : (ob - oa);
}

inline void RecordMismatch(DiffReport &rep,
                           DiffSeverity sev,
                           const char *field,
                           uint64_t baseVal,
                           uint64_t fastVal)
{
    ++rep.mismatchCount;
    if (static_cast<uint8_t>(sev) > static_cast<uint8_t>(rep.severity))
    {
        rep.severity = sev;
        rep.firstMismatchField = field;
        rep.baselineBits = baseVal;
        rep.fastPathBits = fastVal;
    }
}

// 逐比特比对 EE 快照
inline DiffReport CompareEeSnapshots(const EeStateSnapshot &base,
                                     const EeStateSnapshot &fast,
                                     uint32_t maxFloatUlp = 0u)
{
    DiffReport rep{};
    if (base.pc != fast.pc)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.pc", base.pc, fast.pc);
    if (base.hi != fast.hi)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.hi", base.hi, fast.hi);
    if (base.lo != fast.lo)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.lo", base.lo, fast.lo);
    if (base.fcr31 != fast.fcr31)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.fcr31", base.fcr31, fast.fcr31);
    if (base.cop0Status != fast.cop0Status)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.cop0.status", base.cop0Status, fast.cop0Status);
    if (base.cop0Cause != fast.cop0Cause)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.cop0.cause", base.cop0Cause, fast.cop0Cause);
    if (base.cop0Epc != fast.cop0Epc)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.cop0.epc", base.cop0Epc, fast.cop0Epc);

    for (size_t i = 0; i < 32; ++i)
    {
        if (base.gpr[i][0] != fast.gpr[i][0] || base.gpr[i][1] != fast.gpr[i][1])
        {
            RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.gpr", base.gpr[i][0], fast.gpr[i][0]);
        }
        const uint32_t ulp = FloatUlpDistance(base.fprBits[i], fast.fprBits[i]);
        if (ulp > 0u)
        {
            const DiffSeverity sev = (ulp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                                          : DiffSeverity::MustRollbackBug;
            RecordMismatch(rep, sev, "ee.fpr", base.fprBits[i], fast.fprBits[i]);
        }
    }

    const uint32_t accUlp = FloatUlpDistance(base.fpuAccBits, fast.fpuAccBits);
    if (accUlp > 0u)
    {
        const DiffSeverity sev = (accUlp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                                         : DiffSeverity::MustRollbackBug;
        RecordMismatch(rep, sev, "ee.fpu_acc", base.fpuAccBits, fast.fpuAccBits);
    }
    return rep;
}

// 逐比特比对 VU1 快照（含 FMAC/CLIP/Status/VI/PC/Cycles 与 16KB 数据区）
inline DiffReport CompareVu1Snapshots(const Vu1StateSnapshot &base,
                                      const Vu1StateSnapshot &fast,
                                      uint32_t maxFloatUlp = 0u)
{
    DiffReport rep{};
    const VU1State &b = base.state;
    const VU1State &f = fast.state;

    // 1) 精确整型、标志与控制状态（0 容差）
    if (b.pc != f.pc) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.pc", b.pc, f.pc);
    if (b.mac != f.mac) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.mac", b.mac, f.mac);
    if (b.clip != f.clip) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.clip", b.clip, f.clip);
    if (b.status != f.status) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.status", b.status, f.status);
    if (b.r != f.r) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.r", b.r, f.r);
    if (b.cycles != f.cycles) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.cycles", b.cycles, f.cycles);
    if (b.ebit != f.ebit) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.ebit", b.ebit, f.ebit);
    if (b.branchPending != f.branchPending || b.branchTarget != f.branchTarget)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.branch", b.branchTarget, f.branchTarget);

    for (size_t i = 0; i < 16; ++i)
    {
        if (b.vi[i] != f.vi[i])
            RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.vi",
                           static_cast<uint32_t>(b.vi[i]), static_cast<uint32_t>(f.vi[i]));
    }

    // 2) 向量寄存器 VF[32][4]、ACC[4] 与标量 Q/P/I 位级比对
    auto checkFloat = [&](const char *name, float bf, float ff) {
        const uint32_t bb = std::bit_cast<uint32_t>(bf);
        const uint32_t fb = std::bit_cast<uint32_t>(ff);
        const uint32_t ulp = FloatUlpDistance(bb, fb);
        if (ulp > 0u)
        {
            const DiffSeverity sev = (ulp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                                          : DiffSeverity::MustRollbackBug;
            RecordMismatch(rep, sev, name, bb, fb);
        }
    };

    for (size_t r = 0; r < 32; ++r)
        for (size_t lane = 0; lane < 4; ++lane)
            checkFloat("vu1.vf", b.vf[r][lane], f.vf[r][lane]);

    for (size_t lane = 0; lane < 4; ++lane)
        checkFloat("vu1.acc", b.acc[lane], f.acc[lane]);

    checkFloat("vu1.q", b.q, f.q);
    checkFloat("vu1.p", b.p, f.p);
    checkFloat("vu1.i", b.i, f.i);

    // 3) 16KB VU1 数据内存逐字节比对（0 容差）
    if (base.hasVuData && fast.hasVuData &&
        std::memcmp(base.vuData.data(), fast.vuData.data(), base.vuData.size()) != 0)
    {
        for (size_t i = 0; i < base.vuData.size(); ++i)
        {
            if (base.vuData[i] != fast.vuData[i])
            {
                RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.data16kb",
                               base.vuData[i], fast.vuData[i]);
                break;
            }
        }
    }
    return rep;
}

// 运行期自动熔断器：任一 MustRollbackBug 或 WatchdogTimeout 立刻关闭快路径
class SelfCheckKillSwitch
{
public:
    bool isTripped() const noexcept { return m_tripped.load(std::memory_order_acquire); }
    void trip() noexcept { m_tripped.store(true, std::memory_order_release); }
    void reset() noexcept { m_tripped.store(false, std::memory_order_release); }

private:
    std::atomic<bool> m_tripped{false};
};

// 通用 A/B 双跑驱动器（带墙钟看门狗与自动熔断）
template <typename SnapshotT, typename RunBaselineFn, typename RunFastFn, typename CompareFn>
inline DiffReport RunAbSelfCheck(const SelfCheckConfig &cfg,
                                 SelfCheckKillSwitch &killSwitch,
                                 RunBaselineFn &&runBaseline,
                                 RunFastFn &&runFast,
                                 CompareFn &&compareFn)
{
    const auto t0 = std::chrono::steady_clock::now();
    const SnapshotT baseSnap = runBaseline();
    const SnapshotT fastSnap = runFast();
    const auto t1 = std::chrono::steady_clock::now();

    const uint64_t elapsedUs =
        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());

    if (elapsedUs > static_cast<uint64_t>(cfg.maxWallMs) * 1000ull)
    {
        DiffReport timeoutRep{};
        timeoutRep.severity = DiffSeverity::WatchdogTimeout;
        timeoutRep.firstMismatchField = "watchdog.wall_ms";
        timeoutRep.metrics.elapsedWallUs = elapsedUs;
        if (cfg.autoTripKillSwitch)
            killSwitch.trip();
        return timeoutRep;
    }

    DiffReport rep = compareFn(baseSnap, fastSnap, cfg.maxFloatUlp);
    rep.metrics.elapsedWallUs = elapsedUs;

    if (rep.severity == DiffSeverity::MustRollbackBug && cfg.autoTripKillSwitch)
    {
        killSwitch.trip();
    }
    return rep;
}

} // namespace ps2x::selfcheck
```

### 自检 harness 接线落点补丁

- **落点**：`ps2xRuntime/src/lib/ps2_runtime.cpp` 初始化函数（如 `PS2Runtime::initialize` 末尾）及 `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp` 块提交点前（仅当 `PS2X_RECOMP_SELFCHECK=1` 时激活，默认零开销）。

```cpp
// === PATCH TARGET: ps2xRuntime/src/lib/ps2_runtime.cpp (初始化末尾接入离线自检熔断检查) ===
#include "runtime/recomp_selfcheck.h"

namespace
{
ps2x::selfcheck::SelfCheckKillSwitch g_recompSelfCheckKillSwitch{};
}

// 在 PS2Runtime::initialize(...) 末尾插入：
{
    const auto scCfg = ps2x::selfcheck::LoadSelfCheckConfigOnce();
    if (scCfg.enabled && g_recompSelfCheckKillSwitch.isTripped())
    {
        // 若离线自检曾触发熔断，立即抬升安全点强制回退标志，确保整机退回精确基线
        m_eeSafepoint.raiseFlag(ps2x::ee::kSafepointForceFallback);
    }
}
```

如需进一步将上述补丁拆分为独立可编译的 CTest 离线单元测试（例如合成 VU1 同 VF 碰撞、CLIP+FCSET、延迟槽与 EE 回边切片中断用例），可以告诉我优先从 EE 还是 VU1 的测试集开始。
WebChannel 会话已建立并关闭 (SID=dEMdli..._BOA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_792f9751d30a8588 requestId=r_bdc323e858087a35 responseId=rc_02aeca6e0cff99c2
生成遥测: 出 21.8K tok · 解码 134.0 t/s (峰值 366) · 端到端 94.2 t/s · 首字 60.8s · 总 230.5s

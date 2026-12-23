#pragma once

#include "ps2_runtime.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <immintrin.h>

namespace ps2runtime
{
    // RDRAM 总容量 32MB，按 4KB 分页用于阶段 5 的用户态 SMC 页版本追踪
    static constexpr uint32_t kRdramSizeBytes = 32u * 1024u * 1024u;
    static constexpr uint32_t kSmcPageShift = 12u;
    static constexpr uint32_t kSmcPageSize = 1u << kSmcPageShift;
    static constexpr uint32_t kSmcPageCount = kRdramSizeBytes >> kSmcPageShift;

    // 阶段 0~5 统一功能开关：所有新路径默认关闭，确保默认行为与现有保守口径完全一致
    struct RecompNativeConfig
    {
        // 阶段 0：开启热路径与 missing-target 基线统计（env: PS2X_RECOMP_PROFILE，默认 0）
        bool enableProfile = false;
        // 阶段 1：开启静态函数表闭环与 miss 自动回退解释器（env: PS2X_RECOMP_CLOSED_LOOP，默认 0）
        bool enableClosedLoopTable = false;
        // 阶段 2：开启 EE 原生状态布局与基本块级本地寄存器提升（env: PS2X_RECOMP_NATIVE_STATE，默认 0）
        bool enableNativeState = false;
        // 阶段 3：开启无异常 EeDispatchStatus 快速分发（env: PS2X_RECOMP_FAST_DISPATCH，默认 0）
        bool enableFastDispatch = false;
        // 阶段 4：开启 VU0/VU1 原生 SSE 映射与微程序块缓存（env: PS2X_RECOMP_NATIVE_VU，默认 0）
        bool enableNativeVu = false;
        // 阶段 4：开启 Fast VU 近似（仅显式 opt-in，仍强制保留 CLIP 标志）（env: PS2X_RECOMP_FAST_VU，默认 0）
        bool enableFastVuApprox = false;
        // 阶段 5：开启 SMC 页版本检查与异步 safepoint（env: PS2X_RECOMP_SAFEPOINTS，默认 0）
        bool enableSafepoints = false;
        // 阶段 5：开启原生路径 vs 旧路径 Shadow Diff 校验（env: PS2X_RECOMP_SHADOW_DIFF，默认 0）
        bool enableShadowDiff = false;
        // 阶段 3：单次原生切片周期预算，默认与 EeScheduler::kIopBatchEeCycles 对齐（env: PS2X_RECOMP_SLICE_CYCLES，默认 2048）
        int32_t nativeSliceCycles = 2048;
        // 硬件能力探针：仅当 CPUID.7 EBX bit5 支持且显式允许时启用 AVX2（env: PS2X_RECOMP_ALLOW_AVX2，默认 0）
        bool allowAvx2OptIn = false;
    };

    inline bool ReadEnvFlag(const char *name, bool defaultValue) noexcept
    {
        const char *val = std::getenv(name);
        if (!val || val[0] == '\0')
        {
            return defaultValue;
        }
        return (val[0] == '1' || val[0] == 't' || val[0] == 'T' || val[0] == 'y' || val[0] == 'Y');
    }

    inline int32_t ReadEnvInt32(const char *name, int32_t defaultValue, int32_t minValue, int32_t maxValue) noexcept
    {
        const char *val = std::getenv(name);
        if (!val || val[0] == '\0')
        {
            return defaultValue;
        }
        char *endPtr = nullptr;
        const long parsed = std::strtol(val, &endPtr, 10);
        if (endPtr == val)
        {
            return defaultValue;
        }
        if (parsed < minValue)
        {
            return minValue;
        }
        if (parsed > maxValue)
        {
            return maxValue;
        }
        return static_cast<int32_t>(parsed);
    }

    // 运行时统一读取落点：在 PS2Runtime 初始化阶段调用一次并缓存，避免热路径访问 getenv
    inline RecompNativeConfig LoadRecompNativeConfigFromEnv() noexcept
    {
        RecompNativeConfig cfg{};
        cfg.enableProfile = ReadEnvFlag("PS2X_RECOMP_PROFILE", false);
        cfg.enableClosedLoopTable = ReadEnvFlag("PS2X_RECOMP_CLOSED_LOOP", false);
        cfg.enableNativeState = ReadEnvFlag("PS2X_RECOMP_NATIVE_STATE", false);
        cfg.enableFastDispatch = ReadEnvFlag("PS2X_RECOMP_FAST_DISPATCH", false);
        cfg.enableNativeVu = ReadEnvFlag("PS2X_RECOMP_NATIVE_VU", false);
        cfg.enableFastVuApprox = ReadEnvFlag("PS2X_RECOMP_FAST_VU", false);
        cfg.enableSafepoints = ReadEnvFlag("PS2X_RECOMP_SAFEPOINTS", false);
        cfg.enableShadowDiff = ReadEnvFlag("PS2X_RECOMP_SHADOW_DIFF", false);
        cfg.nativeSliceCycles = ReadEnvInt32("PS2X_RECOMP_SLICE_CYCLES", 2048, 32, 65536);
        cfg.allowAvx2OptIn = ReadEnvFlag("PS2X_RECOMP_ALLOW_AVX2", false);
        return cfg;
    }

    // 阶段 3：替代热路径 EeDispatcherTransfer 异常的轻量分发返回码
    enum class EeDispatchStatus : uint8_t
    {
        Continue = 0,            // 正常返回调用者，无需调度切换
        Yield = 1,               // 时间片耗尽或异步中断挂起，返回 EeScheduler 慢路径
        IndirectJump = 2,        // 需要通过运行时分发目标 state->pc
        Syscall = 3,             // 触发 SYSCALL / HLE 边界
        FallbackInterpreter = 4, // SMC 失效、未实现指令或校验分歧，退回解释器执行
        Exception = 5,           // 精确整数溢出/地址异常等，交由运行时异常处理
        Halt = 6,                // 收到停止请求
    };

    // 异步 safepoint 标志位（阶段 5）
    enum EeAsyncFlag : uint32_t
    {
        kAsyncNone = 0u,
        kAsyncIrqPending = 1u << 0,
        kAsyncPreemptRequested = 1u << 1,
        kAsyncStopRequested = 1u << 2,
        kAsyncSmcInvalidated = 1u << 3,
    };

    // 阶段 2：EE 热/冷分离的原生状态布局（64 字节缓存行对齐，减少 Haswell L1D 跨行与转发停顿）
    struct alignas(64) EeNativeState
    {
        // 热区 1：32 个 GPR 的低 64 位，供绝大多数标量整数/地址运算直接访问，避免 128-bit 拆装
        alignas(64) uint64_t gprLo[32]{};
        // 热区 2：控制流、周期预算与异步 safepoint 标志（紧邻 GPR 放在同一邻近缓存行）
        uint32_t pc = 0;
        int32_t cyclesRemaining = 0;
        uint32_t asyncFlags = kAsyncNone;
        uint32_t pendingExceptionCode = 0;
        uint64_t hiLo[2]{};   // LO / HI 低 64 位
        uint64_t hiLo1[2]{};  // LO1 / HI1（R5900 双乘加流水线）
        uint32_t sa = 0;      // MMI 移位量寄存器
        uint32_t fcr31 = 0;   // FPU 控制/状态寄存器

        // 热区 3：32 个单精度 FPU 寄存器（4 字节连续，适配标量 SSE）
        alignas(64) float fpr[32]{};
        float fpuAcc = 0.0f;

        // 冷区：128-bit GPR 高 64 位（仅 LQ/SQ/MMI 访问；bit i 为 1 表示高 64 位与 gprLo[i] 已同步）
        alignas(64) uint64_t gprHi[32]{};
        uint32_t gprHiValidMask = 0xFFFFFFFFu;
        uint32_t llbit = 0;
        uint32_t lladdr = 0;
        uint32_t reserved0 = 0;

        // 指向外部共享的 SMC 页版本数组（只读指针，长度 kSmcPageCount）
        const uint32_t *codePageVersions = nullptr;
        // 回指既有 R5900Context，用于慢路径/SYSCALL/解释器回退时的双向同步
        R5900Context *legacyCtx = nullptr;
    };

    // 阶段 4：VU0/VU1 原生 SSE 状态布局与编译策略
    struct alignas(64) VuNativeState
    {
        alignas(16) __m128 vf[32]{};
        alignas(16) __m128 acc{};
        uint16_t vi[16]{};
        float q = 1.0f;
        float p = 0.0f;
        float i = 0.0f;
        float r = 1.0f;
        uint32_t macFlags = 0;
        uint32_t statusFlags = 0;
        // 严格保留 24-bit CLIP 移位历史，Fast VU 亦不得省略
        uint32_t clipFlags = 0;
        uint32_t microPc = 0;
        uint32_t xgkickAddr = 0;
        uint8_t running = 0;
        uint8_t pad[3]{};
    };

    struct VuCompilePolicy
    {
        bool enableNativeMicroBlocks = false;
        bool enableDeadMacStatusElision = true;  // 仅当后续无读取时省略 MAC/STAT 更新
        bool enableFastVuApprox = false;         // 默认关：允许放宽非规范化数/溢出钳位
        bool forceExactClipFlags = true;         // 红线：始终精确维护 24-bit CLIP 标志
        uint32_t minKickHotThreshold = 4u;       // 同一微程序哈希被执行达到阈值后再缓存编译
    };

    // 原生编译函数统一入口签名（阶段 3）
    using RecompNativeFn = EeDispatchStatus (*)(EeNativeState * __restrict state,
                                                uint8_t * __restrict rdram,
                                                PS2Runtime *runtime);

    // 阶段 1/3/5 共用函数表条目
    enum class RecompFnTier : uint8_t
    {
        LegacySimulated = 0, // 现有 ps2xRecomp 生成函数（走 R5900Context）
        NativeEe = 1,        // 阶段 2/3 原生状态 + 无异常返回码函数
        InterpreterOnly = 2, // 因 SMC/校验失败/非法指令被永久或临时降级到解释器
    };

    struct RecompFunctionEntry
    {
        uint32_t guestEntry = 0;         // guest 虚拟起始地址
        uint32_t guestSizeBytes = 0;     // 静态估计函数字节长度
        uint32_t startSmcPage = 0;       // 起始 SMC 页号 (guestEntry >> 12)
        uint32_t expectedPageVersion = 0;// 编译期/注册期记录的页版本号
        RecompFnTier tier = RecompFnTier::LegacySimulated;
        uint8_t hasMmioLoop = 0;         // 是否包含 MMIO 轮询（是则缩小检查点步长）
        uint8_t reserved[2]{};
        RecompNativeFn nativeEntry = nullptr;
        void *legacyEntry = nullptr;     // 兼容现有函数表指针，零改动旧路径
        uint64_t callCount = 0;          // 阶段 0/3 热点统计
    };

    // 阶段 0：基线遥测与 missing-target 记录
    struct MissingTargetRecord
    {
        uint32_t callerPc = 0;
        uint32_t targetPc = 0;
        uint32_t hitCount = 0;
        uint32_t reasonFlags = 0; // bit0: indirect jr, bit1: jalr, bit2: unmapped overlay
    };

    struct RecompBaselineMetrics
    {
        std::atomic<uint64_t> eeCheckpoints{0};
        std::atomic<uint64_t> eeDispatcherThrows{0};
        std::atomic<uint64_t> eeFastDispatches{0};
        std::atomic<uint64_t> missingTargetHits{0};
        std::atomic<uint64_t> interpreterFallbacks{0};
        std::atomic<uint64_t> smcInvalidations{0};
        std::atomic<uint64_t> vu1MicroInstructions{0};
        std::atomic<uint64_t> vu1NativeBlockHits{0};
    };
} // namespace ps2runtime
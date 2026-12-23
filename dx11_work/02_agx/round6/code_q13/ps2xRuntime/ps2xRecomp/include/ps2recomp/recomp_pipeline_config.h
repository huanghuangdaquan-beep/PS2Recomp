#pragma once

#include <cstdint>
#include <cstdlib>

namespace ps2recomp
{
    // 翻译器代码生成分级（默认 Legacy，保证现有输出逐字节兼容）
    enum class RecompEmitTier : uint8_t
    {
        LegacyPerInstruction = 0, // 现状：逐指令 ctx 宏 + 无条件 trace + throw
        NativeBlockLocal = 1,     // 阶段 2：去无条件 trace + 基本块局部 shadow 寄存器
        NativeFastDispatch = 2,   // 阶段 3：EeNativeState + EeDispatchStatus 无异常分发
    };

    struct RecompTranslatorConfig
    {
        // 代码生成级别（env: PS2X_RECOMP_EMIT_TIER，默认 0 = LegacyPerInstruction）
        RecompEmitTier emitTier = RecompEmitTier::LegacyPerInstruction;
        // 是否在 FAST_WRITE 路径省略 ps2TraceGuestWrite（env: PS2X_EMIT_DISABLE_TRACE，默认 0 = 保留旧行为）
        bool disableFastWriteTrace = false;
        // 未实现指令是否发射软回退解释器而非 throw std::runtime_error（env: PS2X_EMIT_FALLBACK_UNHANDLED，默认 0）
        bool fallbackUnhandledToInterpreter = false;
        // 是否启用通用序言/调用图静态函数发现补全（env: PS2X_RECOMP_AUTO_DISCOVER_FUNCS，默认 0）
        bool enableAutoFunctionDiscovery = false;
    };

    inline bool ReadTranslatorEnvFlag(const char *name, bool defaultValue) noexcept
    {
        const char *val = std::getenv(name);
        if (!val || val[0] == '\0')
        {
            return defaultValue;
        }
        return (val[0] == '1' || val[0] == 't' || val[0] == 'T' || val[0] == 'y' || val[0] == 'Y');
    }

    // 翻译器侧配置读取落点：在 CodeGenerator / PS2Recompiler 初始化时加载一次
    inline RecompTranslatorConfig LoadRecompTranslatorConfigFromEnv() noexcept
    {
        RecompTranslatorConfig cfg{};
        const char *tierEnv = std::getenv("PS2X_RECOMP_EMIT_TIER");
        if (tierEnv && tierEnv[0] != '\0')
        {
            const int parsed = std::atoi(tierEnv);
            if (parsed == 1)
            {
                cfg.emitTier = RecompEmitTier::NativeBlockLocal;
            }
            else if (parsed >= 2)
            {
                cfg.emitTier = RecompEmitTier::NativeFastDispatch;
            }
        }
        cfg.disableFastWriteTrace = ReadTranslatorEnvFlag("PS2X_EMIT_DISABLE_TRACE", false);
        cfg.fallbackUnhandledToInterpreter = ReadTranslatorEnvFlag("PS2X_EMIT_FALLBACK_UNHANDLED", false);
        cfg.enableAutoFunctionDiscovery = ReadTranslatorEnvFlag("PS2X_RECOMP_AUTO_DISCOVER_FUNCS", false);
        return cfg;
    }
} // namespace ps2recomp
// 落点：ps2xRecomp/src/lib/code_generator.cpp -> CodeGenerator::emitUnhandledInstruction（完整替换）
std::string CodeGenerator::emitUnhandledInstruction(const Instruction &inst, const std::string &message)
{
    if (m_reporter)
    {
        m_reporter->recordUnhandledInstruction(m_currentFunctionName, inst.address, inst.raw, message);
    }

    // 默认关：保持旧路径行为，避免在未接入解释器桥接时静默吞掉异常
    static const bool kFallbackUnhandled = LoadRecompTranslatorConfigFromEnv().fallbackUnhandledToInterpreter;
    if (kFallbackUnhandled)
    {
        // 将当前 PC 同步给运行时并交由单步解释器兜底，完成后继续执行下一条指令
        return fmt::format(
            "{{ ctx->pc = 0x{:X}u; runtime->ExecuteInterpreterStep(rdram, ctx, 0x{:08X}u); }}",
            inst.address, inst.raw);
    }

    return fmt::format("throw std::runtime_error(\"{} at 0x{:X} raw=0x{:08X}\");", message, inst.address, inst.raw);
}
// 落点：ps2xRecomp/src/lib/instruction_translator.cpp -> 匿名命名空间 genFastWrite（完整替换）
std::string genFastWrite(int width, uint32_t address, const std::string &val)
{
    // 静态缓存环境变量，避免每条写指令重复调用 getenv
    static const bool kDisableTrace = LoadRecompTranslatorConfigFromEnv().disableFastWriteTrace;
    const std::string addr = addressLiteral(address);

    if (width == 128)
    {
        if (kDisableTrace)
        {
            // 原生热路径：省去两次 PS2_EXTRACT_EPI64 跨寄存器提取与外部 trace 函数调用障碍
            return fmt::format("FAST_WRITE128({}, ({}))", addr, val);
        }
        return fmt::format(
            "do {{ __m128i _value = ({}); "
            "const uint64_t _lo = static_cast<uint64_t>(PS2_EXTRACT_EPI64_0(_value)); "
            "const uint64_t _hi = static_cast<uint64_t>(PS2_EXTRACT_EPI64_1(_value)); "
            "ps2TraceGuestWrite(rdram, {}, 16u, _lo, _hi, \"WRITE128\", ctx); "
            "FAST_WRITE128({}, _value); }} while (0)",
            val, addr, addr);
    }

    const std::string valueType = memoryValueType(width);
    if (kDisableTrace)
    {
        // 原生热路径：直接发射定宽写，允许编译器在基本块内保留寄存器值
        return fmt::format("FAST_WRITE{}({}, static_cast<{}>({}))", width, addr, valueType, val);
    }
    return fmt::format(
        "do {{ {} _value = static_cast<{}>({}); "
        "ps2TraceGuestWrite(rdram, {}, {}u, _value, 0u, \"WRITE{}\", ctx); "
        "FAST_WRITE{}({}, _value); }} while (0)",
        valueType, valueType, val, addr, memoryAccessSize(width), width, width, addr);
}
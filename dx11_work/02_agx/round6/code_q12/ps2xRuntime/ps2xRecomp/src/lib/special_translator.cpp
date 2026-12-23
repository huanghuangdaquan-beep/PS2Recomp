#include "ps2recomp/Translators/special_translator.h"
#include "ps2recomp/code_generator.h"
#include "ps2recomp/codegen_helpers.h"
#include "ps2recomp/instructions.h"
#include "ps2recomp/types.h"

#include <cmath>
#include <cstdlib>
#include <fmt/format.h>
#include <sstream>

namespace ps2recomp
{
    namespace
    {
        // 读取重编译优化开关 PS2_RECOMP_OPT_FAST_CODEGEN（默认 0，未开启时旧路径零改动）
        bool isFastCodegenEnabled() noexcept
        {
            static const bool enabled = []() noexcept
            {
                const char *env = std::getenv("PS2_RECOMP_OPT_FAST_CODEGEN");
                return env != nullptr && env[0] == '1' && env[1] == '\0';
            }();
            return enabled;
        }
    }

    SpecialTranslator::SpecialTranslator(CodeGenerator &codeGenerator)
        : m_codeGenerator(codeGenerator)
    {
    }

    std::string SpecialTranslator::translate(const Instruction &inst)
    {
        const bool fast = isFastCodegenEnabled();

        switch (inst.function)
        {
        case SPECIAL_SLL:
            if (inst.rd == 0 && inst.rt == 0 && inst.sa == 0)
                return "// NOP";
            if (inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SLL32(GPR_U32(ctx, {}), {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_SRL:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SRL32(GPR_U32(ctx, {}), {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_SRA:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_S32(ctx, {}, SRA32(GPR_S32(ctx, {}), {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_SLLV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SLL32(GPR_U32(ctx, {}), GPR_U32(ctx, {}) & 0x1F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_SRLV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SRL32(GPR_U32(ctx, {}), GPR_U32(ctx, {}) & 0x1F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_SRAV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_S32(ctx, {}, SRA32(GPR_S32(ctx, {}), GPR_U32(ctx, {}) & 0x1F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_JR:
            return fmt::format("// JR ${} - Handled by branch logic", inst.rs);
        case SPECIAL_JALR:
            return fmt::format("// JALR ${}, ${} - Handled by branch logic", inst.rd, inst.rs);
        case SPECIAL_SYSCALL:
            return fmt::format("ctx->pc = 0x{:X}u;\nruntime->handleSyscall(rdram, ctx, 0x{:X}u);",
                               inst.address + 4u,
                               (inst.raw >> 6) & 0xFFFFFu);
        case SPECIAL_BREAK:
            return fmt::format("runtime->handleBreak(rdram, ctx);");
        case SPECIAL_SYNC:
            return "// SYNC instruction - memory barrier\n// In recompiled code, we don't need explicit memory barriers";
        case SPECIAL_MFHI:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, ctx->hi);", inst.rd);
        case SPECIAL_MTHI:
            return fmt::format("ctx->hi = GPR_U64(ctx, {});", inst.rs);
        case SPECIAL_MFLO:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, ctx->lo);", inst.rd);
        case SPECIAL_MTLO:
            return fmt::format("ctx->lo = GPR_U64(ctx, {});", inst.rs);
        case SPECIAL_MULT:
            if (inst.rd != 0)
            {
                return fmt::format("{{ int64_t result = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); ctx->lo = (uint64_t)(int64_t)(int32_t)result; ctx->hi = (uint64_t)(int64_t)(int32_t)(result >> 32); SET_GPR_S32(ctx, {}, (int32_t)result); }}", inst.rs, inst.rt, inst.rd);
            }
            return fmt::format("{{ int64_t result = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); ctx->lo = (uint64_t)(int64_t)(int32_t)result; ctx->hi = (uint64_t)(int64_t)(int32_t)(result >> 32); }}", inst.rs, inst.rt);
        case SPECIAL_MULTU:
            if (inst.rd != 0)
            {
                return fmt::format("{{ uint64_t result = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); ctx->lo = (uint64_t)(int64_t)(int32_t)result; ctx->hi = (uint64_t)(int64_t)(int32_t)(result >> 32); SET_GPR_S32(ctx, {}, (int32_t)result); }}", inst.rs, inst.rt, inst.rd);
            }
            return fmt::format("{{ uint64_t result = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); ctx->lo = (uint64_t)(int64_t)(int32_t)result; ctx->hi = (uint64_t)(int64_t)(int32_t)(result >> 32); }}", inst.rs, inst.rt);
        case SPECIAL_DIV:
            return fmt::format("{{ int32_t divisor = GPR_S32(ctx, {}); "
                               "   int32_t dividend = GPR_S32(ctx, {}); "
                               "   if (divisor != 0) {{ "
                               "       if (divisor == -1 && dividend == INT32_MIN) {{ "
                               "           ctx->lo = (uint64_t)(int64_t)INT32_MIN; ctx->hi = 0; "
                               "       }} else {{ "
                               "           ctx->lo = (uint64_t)(int64_t)(dividend / divisor); "
                               "           ctx->hi = (uint64_t)(int64_t)(dividend % divisor); "
                               "       }} "
                               "   }} else {{ "
                               "       ctx->lo = (dividend < 0) ? 1ull : 0xFFFFFFFFFFFFFFFFull; ctx->hi = (uint64_t)(int64_t)dividend; "
                               "   }} }}",
                               inst.rt, inst.rs);
        case SPECIAL_DIVU:
            if (fast)
            {
                // 缓存 dividend 避免 3 次重复展开 GPR_U32(ctx, rs)
                return fmt::format("{{ uint32_t divisor = GPR_U32(ctx, {}); uint32_t dividend = GPR_U32(ctx, {}); "
                                   "if (divisor != 0) [[likely]] {{ ctx->lo = (uint64_t)(int64_t)(int32_t)(dividend / divisor); ctx->hi = (uint64_t)(int64_t)(int32_t)(dividend % divisor); }} "
                                   "else {{ ctx->lo = 0xFFFFFFFFFFFFFFFFull; ctx->hi = (uint64_t)(int64_t)(int32_t)dividend; }} }}",
                                   inst.rt, inst.rs);
            }
            return fmt::format("{{ uint32_t divisor = GPR_U32(ctx, {}); if (divisor != 0) {{ ctx->lo = (uint64_t)(int64_t)(int32_t)(GPR_U32(ctx, {}) / divisor); ctx->hi = (uint64_t)(int64_t)(int32_t)(GPR_U32(ctx, {}) % divisor); }} else {{ ctx->lo = 0xFFFFFFFFFFFFFFFFull; ctx->hi = (uint64_t)(int64_t)(int32_t)GPR_U32(ctx,{}); }} }}", inst.rt, inst.rs, inst.rs, inst.rs);
        case SPECIAL_ADD:
            if (fast)
            {
                return fmt::format(
                    "{{ "
                    "    int32_t rs_val = GPR_S32(ctx, {}); "
                    "    int32_t rt_val = GPR_S32(ctx, {}); "
                    "    int64_t result = (int64_t)rs_val + (int64_t)rt_val; "
                    "    if (result > INT32_MAX || result < INT32_MIN) [[unlikely]] {{ "
                    "        runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                    "    }} else {{ "
                    "        SET_GPR_S32(ctx, {}, (int32_t)result); "
                    "    }} "
                    "}}",
                    inst.rs, inst.rt, inst.rd);
            }
            return fmt::format(
                "{{ "
                "    int32_t rs_val = GPR_S32(ctx, {}); "
                "    int32_t rt_val = GPR_S32(ctx, {}); "
                "    int64_t result = (int64_t)rs_val + (int64_t)rt_val; "
                "    if (result > INT32_MAX || result < INT32_MIN) {{ "
                "        runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                "    }} else {{ "
                "        SET_GPR_S32(ctx, {}, (int32_t)result); "
                "    }} "
                "}}",
                inst.rs, inst.rt, inst.rd);
        case SPECIAL_ADDU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                // 翻译期折叠常见 MIPS move 惯用法：addu rd, rs, $0 / addu rd, $0, rt
                if (inst.rs == 0 && inst.rt == 0)
                    return fmt::format("SET_GPR_S32(ctx, {}, 0);", inst.rd);
                if (inst.rt == 0)
                    return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rs);
                if (inst.rs == 0)
                    return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rt);
            }
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ADD32(GPR_U32(ctx, {}), GPR_U32(ctx, {})));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_SUB:
            if (fast)
            {
                return fmt::format(
                    "{{ uint32_t tmp; bool ov; "
                    "SUB32_OV(GPR_U32(ctx, {}), GPR_U32(ctx, {}), tmp, ov); "
                    "if (ov) [[unlikely]] runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                    "else SET_GPR_S32(ctx, {}, (int32_t)tmp); }}",
                    inst.rs, inst.rt, inst.rd);
            }
            return fmt::format(
                "{{ uint32_t tmp; bool ov; "
                "SUB32_OV(GPR_U32(ctx, {}), GPR_U32(ctx, {}), tmp, ov); "
                "if (ov) runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                "else SET_GPR_S32(ctx, {}, (int32_t)tmp); }}",
                inst.rs, inst.rt, inst.rd);
        case SPECIAL_SUBU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_S32(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SUB32(GPR_U32(ctx, {}), GPR_U32(ctx, {})));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_AND:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == 0 || inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rs);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) & GPR_U64(ctx, {}));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_OR:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                // 翻译期折叠 64 位 move 惯用法：or rd, rs, $0 / or rd, $0, rt
                if (inst.rs == 0 && inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
                if (inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rs);
                if (inst.rs == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rt);
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rs);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) | GPR_U64(ctx, {}));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_XOR:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) ^ GPR_U64(ctx, {}));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_NOR:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, ~(GPR_U64(ctx, {}) | GPR_U64(ctx, {})));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_SLT:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, ((int64_t)GPR_S64(ctx, {}) < (int64_t)GPR_S64(ctx, {})) ? 1 : 0);", inst.rd, inst.rs, inst.rt);
        case SPECIAL_SLTU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, ((uint64_t)GPR_U64(ctx, {}) < (uint64_t)GPR_U64(ctx, {})) ? 1 : 0);", inst.rd, inst.rs, inst.rt);
        // MOVZ/MOVN move the low 64 bits of rs; the upper 64 bits of rd are left unchanged.
        case SPECIAL_MOVZ:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("if (GPR_U64(ctx, {}) == 0) SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rt, inst.rd, inst.rs);
        case SPECIAL_MOVN:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("if (GPR_U64(ctx, {}) != 0) SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rt, inst.rd, inst.rs);
        case SPECIAL_MFSA:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U32(ctx, {}, ctx->sa);", inst.rd);
        case SPECIAL_MTSA:
            return fmt::format("ctx->sa = GPR_U32(ctx, {}) & 0x7F;", inst.rs);
        case SPECIAL_DADD:
            if (fast)
            {
                // 使用无符号 64 位加法避免 C++ 有符号溢出 UB 导致 -O2 消除溢出检测
                return fmt::format(
                    "{{ int64_t a = (int64_t)GPR_S64(ctx, {}); "
                    "int64_t b = (int64_t)GPR_S64(ctx, {}); "
                    "int64_t r = (int64_t)((uint64_t)a + (uint64_t)b); "
                    "if (((a ^ b) >= 0) && ((a ^ r) < 0)) [[unlikely]] runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                    "else SET_GPR_S64(ctx, {}, r); }}",
                    inst.rs, inst.rt, inst.rd);
            }
            return fmt::format(
                "{{ int64_t a = (int64_t)GPR_S64(ctx, {}); "
                "int64_t b = (int64_t)GPR_S64(ctx, {}); "
                "int64_t r = a + b; "
                "if (((a ^ b) >= 0) && ((a ^ r) < 0)) runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                "else SET_GPR_S64(ctx, {}, r); }}",
                inst.rs, inst.rt, inst.rd);
        case SPECIAL_DADDU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == 0 && inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
                if (inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rs);
                if (inst.rs == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rt);
            }
            return fmt::format(
                "SET_GPR_U64(ctx, {}, (uint64_t)GPR_U64(ctx, {}) + (uint64_t)GPR_U64(ctx, {}));",
                inst.rd, inst.rs, inst.rt);
        case SPECIAL_DSUB:
            if (fast)
            {
                // 使用无符号 64 位减法避免 C++ 有符号溢出 UB 导致 -O2 消除溢出检测
                return fmt::format(
                    "{{ int64_t a = (int64_t)GPR_S64(ctx, {}); "
                    "int64_t b = (int64_t)GPR_S64(ctx, {}); "
                    "int64_t r = (int64_t)((uint64_t)a - (uint64_t)b); "
                    "if (((a ^ b) < 0) && ((a ^ r) < 0)) [[unlikely]] runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                    "else SET_GPR_S64(ctx, {}, r); }}",
                    inst.rs, inst.rt, inst.rd);
            }
            return fmt::format(
                "{{ int64_t a = (int64_t)GPR_S64(ctx, {}); "
                "int64_t b = (int64_t)GPR_S64(ctx, {}); "
                "int64_t r = a - b; "
                "if (((a ^ b) < 0) && ((a ^ r) < 0)) runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                "else SET_GPR_S64(ctx, {}, r); }}",
                inst.rs, inst.rt, inst.rd);
        case SPECIAL_DSUBU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) - GPR_U64(ctx, {}));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_DSLL:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) << {});", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSRL:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) >> {});", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSRA:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}) >> {});", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSLLV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) << (GPR_U32(ctx, {}) & 0x3F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_DSRLV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) >> (GPR_U32(ctx, {}) & 0x3F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_DSRAV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}) >> (GPR_U32(ctx, {}) & 0x3F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_DSLL32:
            if (fast && inst.rd == 0)
                return "";
            if (fast)
                return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) << {});", inst.rd, inst.rt, 32u + inst.sa);
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) << (32 + {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSRL32:
            if (fast && inst.rd == 0)
                return "";
            if (fast)
                return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) >> {});", inst.rd, inst.rt, 32u + inst.sa);
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) >> (32 + {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSRA32:
            if (fast && inst.rd == 0)
                return "";
            if (fast)
                return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}) >> {});", inst.rd, inst.rt, 32u + inst.sa);
            return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}) >> (32 + {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_TGE:
            return fmt::format("if (GPR_S64(ctx, {}) >= GPR_S64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TGEU:
            return fmt::format("if (GPR_U64(ctx, {}) >= GPR_U64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TLT:
            return fmt::format("if (GPR_S64(ctx, {}) < GPR_S64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TLTU:
            return fmt::format("if (GPR_U64(ctx, {}) < GPR_U64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TEQ:
            return fmt::format("if (GPR_U64(ctx, {}) == GPR_U64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TNE:
            return fmt::format("if (GPR_U64(ctx, {}) != GPR_U64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        default:
            return m_codeGenerator.emitUnhandledInstruction(inst, fmt::format("Unhandled SPECIAL instruction: 0x{:X}", inst.function));
        }
    }

}
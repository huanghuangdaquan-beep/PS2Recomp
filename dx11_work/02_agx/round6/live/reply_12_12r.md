生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 查看您被截断的 cop0_translator 文件内容
模型输出:
### 续补结论

从 `cop0_translator.cpp` 的 `COP0_CO_ERET` 字符串断点直接续完，并补齐 `function_table_emitter.cpp`（含 miss 目标与重翻译判定说明）及完整的 **③ 开关、验收与回退** 一节。不重复上一条已交付的总结、`EeScheduler`、`special_translator.cpp`、`mmi_translator.cpp` 与 `fpu_translator.cpp`。

---

### ②（续）R5900 翻译/发射补丁

#### 补丁 6（完整闭合）：`ps2xRecomp/src/lib/cop0_translator.cpp`

补齐被中断的 `COP0_CO_ERET`（`ERL`/`EXL`/`ErrorEPC`/`EPC` 回填与字符串闭合）、`EI`/`DI`、`default` 分支与全部头文件。

=== FILE: ps2xRecomp/src/lib/cop0_translator.cpp ===
```cpp
#include "ps2recomp/Translators/cop0_translator.h"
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

    Cop0Translator::Cop0Translator(CodeGenerator &codeGenerator)
        : m_codeGenerator(codeGenerator)
    {
    }

    std::string Cop0Translator::translate(const Instruction &inst)
    {
        const bool fast = isFastCodegenEnabled();
        uint32_t format = inst.rs; // Format field
        uint32_t rt = inst.rt;     // GPR register
        uint32_t rd = inst.rd;     // COP0 register

        switch (format)
        {
        case COP0_MF:
            // 快路径消除写入 $zero 的死代码；旧路径保持原发射字符串不变
            if (fast && rt == 0)
                return "";
            switch (rd)
            {
            case COP0_REG_INDEX:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_index);", rt);
            case COP0_REG_RANDOM:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_random);", rt);
            case COP0_REG_ENTRYLO0:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_entrylo0);", rt);
            case COP0_REG_ENTRYLO1:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_entrylo1);", rt);
            case COP0_REG_CONTEXT:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_context);", rt);
            case COP0_REG_PAGEMASK:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_pagemask);", rt);
            case COP0_REG_WIRED:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_wired);", rt);
            case COP0_REG_BADVADDR:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_badvaddr);", rt);
            case COP0_REG_COUNT:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_count);", rt);
            case COP0_REG_ENTRYHI:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_entryhi);", rt);
            case COP0_REG_COMPARE:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_compare);", rt);
            case COP0_REG_STATUS:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_status);", rt);
            case COP0_REG_CAUSE:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_cause);", rt);
            case COP0_REG_EPC:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_epc);", rt);
            case COP0_REG_PRID:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_prid);", rt);
            case COP0_REG_CONFIG:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_config);", rt);
            case COP0_REG_BADPADDR:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_badpaddr);", rt);
            case COP0_REG_DEBUG:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_debug);", rt);
            case COP0_REG_PERF:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_perf);", rt);
            case COP0_REG_TAGLO:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_taglo);", rt);
            case COP0_REG_TAGHI:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_taghi);", rt);
            case COP0_REG_ERROREPC:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_errorepc);", rt);
            default:
                return fmt::format("SET_GPR_S32(ctx, {}, 0);  // Unimplemented COP0 register {}", rt, rd);
            }
        case COP0_MT:
            switch (rd)
            {
            case COP0_REG_INDEX:
                return fmt::format("ctx->cop0_index = GPR_U32(ctx, {}) & 0x3F;", rt);
            case COP0_REG_RANDOM:
                return "// MTC0 to RANDOM register ignored (read-only)";
            case COP0_REG_ENTRYLO0:
                return fmt::format("ctx->cop0_entrylo0 = GPR_U32(ctx, {}) & 0x3FFFFFFF;", rt);
            case COP0_REG_ENTRYLO1:
                return fmt::format("ctx->cop0_entrylo1 = GPR_U32(ctx, {}) & 0x3FFFFFFF;", rt);
            case COP0_REG_CONTEXT:
                return fmt::format("ctx->cop0_context = (ctx->cop0_context & 0xFF800000) | (GPR_U32(ctx, {}) & 0x7FFFFF);", rt);
            case COP0_REG_PAGEMASK:
                return fmt::format("ctx->cop0_pagemask = GPR_U32(ctx, {}) & 0x01FFE000;", rt);
            case COP0_REG_WIRED:
                return fmt::format("ctx->cop0_wired = GPR_U32(ctx, {}) & 0x3F; ctx->cop0_random = 47;", rt);
            case COP0_REG_BADVADDR:
                return "// MTC0 to BADVADDR register ignored (read-only)";
            case COP0_REG_COUNT:
                return fmt::format("ctx->cop0_count = GPR_U32(ctx, {});", rt);
            case COP0_REG_ENTRYHI:
                return fmt::format("ctx->cop0_entryhi = GPR_U32(ctx, {}) & 0xC00000FF;", rt);
            case COP0_REG_COMPARE:
                return fmt::format("ctx->cop0_compare = GPR_U32(ctx, {}); ctx->cop0_cause &= ~0x8000;", rt);
            case COP0_REG_STATUS:
                return fmt::format("ctx->cop0_status = GPR_U32(ctx, {}) & 0xFF57FFFF;", rt);
            case COP0_REG_CAUSE:
                return fmt::format("ctx->cop0_cause = (ctx->cop0_cause & ~0x00000300) | (GPR_U32(ctx, {}) & 0x00000300);", rt);
            case COP0_REG_EPC:
                return fmt::format("ctx->cop0_epc = GPR_U32(ctx, {});", rt);
            case COP0_REG_PRID:
                return "// MTC0 to PRID register ignored (read-only)";
            case COP0_REG_CONFIG:
                return fmt::format("ctx->cop0_config = (ctx->cop0_config & ~0x7) | (GPR_U32(ctx, {}) & 0x7);", rt);
            case COP0_REG_BADPADDR:
                return "// MTC0 to BADPADDR register ignored (read-only)";
            case COP0_REG_DEBUG:
                return fmt::format("ctx->cop0_debug = GPR_U32(ctx, {});", rt);
            case COP0_REG_PERF:
                return fmt::format("ctx->cop0_perf = GPR_U32(ctx, {});", rt);
            case COP0_REG_TAGLO:
                return fmt::format("ctx->cop0_taglo = GPR_U32(ctx, {});", rt);
            case COP0_REG_TAGHI:
                return fmt::format("ctx->cop0_taghi = GPR_U32(ctx, {});", rt);
            case COP0_REG_ERROREPC:
                return fmt::format("ctx->cop0_errorepc = GPR_U32(ctx, {});", rt);
            default:
                return fmt::format("// Unimplemented MTC0 to COP0 {}", rd);
            }
        case COP0_BC:
            return fmt::format("// BC0 (Condition: 0x{:X}) - Handled by branch logic", rt);
        case COP0_CO:
        {
            // 快路径直接复用已解码的 inst.function，避免重复位域提取 FUNCTION(inst.raw)
            uint8_t function = fast ? static_cast<uint8_t>(inst.function) : FUNCTION(inst.raw);
            switch (function)
            {
            case COP0_CO_TLBR:
                return fmt::format("runtime->handleTLBR(rdram, ctx);");
            case COP0_CO_TLBWI:
                return fmt::format("runtime->handleTLBWI(rdram, ctx);");
            case COP0_CO_TLBWR:
                return fmt::format("runtime->handleTLBWR(rdram, ctx);");
            case COP0_CO_TLBP:
                return fmt::format("runtime->handleTLBP(rdram, ctx);");
            case COP0_CO_ERET:
                // ERL 位（bit 2）仅在 Error 异常返回时置位，快路径标注 [[unlikely]] 优化分支布局
                return fmt::format(
                    "if (ctx->cop0_status & 0x4){} {{ \n" // Check ERL bit (bit 2)
                    "    ctx->pc = ctx->cop0_errorepc; \n"
                    "    ctx->cop0_status &= ~0x4; \n" // Clear ERL bit
                    "}} else {{ \n"                    // If ERL is not set, use EPC and clear EXL (bit 1)
                    "    ctx->pc = ctx->cop0_epc; \n"  // Note: If neither ERL/EXL set, behavior is undefined; using EPC is common.
                    "    ctx->cop0_status &= ~0x2; \n" // Clear EXL bit
                    "}} \n"
                    "runtime->clearLLBit(ctx); \n" // Essential: Clear Load-Linked bit
                    "return;",                     // Stop execution in this recompiled block
                    fast ? " [[unlikely]]" : "");
            case COP0_CO_EI:
                return fmt::format("ctx->cop0_status |= 0x10000; // Enable interrupts");
            case COP0_CO_DI:
                return fmt::format("ctx->cop0_status &= ~0x10000; // Disable interrupts");
            default:
                return m_codeGenerator.emitUnhandledInstruction(inst, fmt::format("Unhandled COP0 CO-OP: 0x{:X}", function));
            }
        }
        default:
            return m_codeGenerator.emitUnhandledInstruction(inst, fmt::format("Unhandled COP0 instruction format: 0x{:X}", format));
        }
    }

}
```

#### 补丁 7：`ps2xRecomp/src/lib/function_table_emitter.cpp`

- **优化点**：默认保持原有逐条赋值初始化；开启 `PS2_RECOMP_COMPACT_FUNC_TABLE_INIT=1`（或未显式设置时随 `PS2_RECOMP_OPT_FAST_CODEGEN=1` 启用）后，改为在 `.rdata` 生成 `static constexpr GeneratedFunctionTableEntry kGeneratedFunctionTableEntries[]` 紧凑描述表并用单循环回填 `g_ps2RecompiledFunctionTable`，外部 ABI 符号（`Base`/`End`/`SlotCount`/`Table`）与槽位语义完全不变，显著降低超大型静态表的构造函数体编译期优化与代码段膨胀。
- **miss 目标回填 / 重翻译判定说明**：当前仓库 HEAD 的 `function_table_emitter.cpp` 与 `EeScheduler.cpp` 为纯静态扁平数组 `(pc - tableBase) >> 2`，**不存在**运行时 miss 回填或动态重翻译逻辑（未命中时 `EeScheduler::run()` 直接 `reportMissingFunction` 并终止该线程）。若后续接入动态重翻译或解释器回退，应以 `(guest_pc, code_generation_or_hash)` 为缓存键，并在自修改代码/覆写区写入时失效对应槽位；不得在未接到运行时协议前在静态发射器里伪造回填地址。

=== FILE: ps2xRecomp/src/lib/function_table_emitter.cpp ===
```cpp
#include "ps2recomp/Emitters/function_table_emitter.h"
#include "ps2recomp/code_generator.h"
#include "ps2recomp/ps2_recompiler.h"
#include "ps2recomp/recompiler_reporter.h"
#include "ps2recomp/types.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ps2recomp
{
    namespace
    {
        // 读取紧凑函数表初始化开关：默认 0；显式设置 PS2_RECOMP_COMPACT_FUNC_TABLE_INIT 优先，否则跟随 PS2_RECOMP_OPT_FAST_CODEGEN
        bool isCompactFuncTableInitEnabled() noexcept
        {
            static const bool enabled = []() noexcept
            {
                if (const char *env = std::getenv("PS2_RECOMP_COMPACT_FUNC_TABLE_INIT"); env != nullptr)
                {
                    return env[0] == '1' && env[1] == '\0';
                }
                const char *fastEnv = std::getenv("PS2_RECOMP_OPT_FAST_CODEGEN");
                return fastEnv != nullptr && fastEnv[0] == '1' && fastEnv[1] == '\0';
            }();
            return enabled;
        }
    }

    FunctionTableEmitter::FunctionTableEmitter(CodeGenerator &codeGenerator)
        : m_codeGenerator(codeGenerator)
    {
    }

    std::string FunctionTableEmitter::emit(const std::vector<Function> &functions, const std::map<uint32_t, std::string> &stubs)
    {
        (void)stubs;

        CodeGenerator &cg = m_codeGenerator;
        std::vector<std::pair<uint32_t, std::string>> entries;
        std::unordered_set<uint32_t> registeredAddresses;

        auto addEntry = [&](uint32_t address, const std::string &name)
        {
            if (name.empty())
            {
                return;
            }
            if ((address & 3u) != 0u)
            {
                std::ostringstream oss;
                oss << "Unaligned function table entry for " << name << " at 0x" << std::hex << address;

                if (cg.m_reporter)
                {
                    cg.m_reporter->errorAt("function-table", name, address, oss.str());
                }

                throw std::runtime_error(oss.str());
            }
            if (!registeredAddresses.insert(address).second)
            {
                return;
            }
            entries.emplace_back(address, name);
        };

        std::vector<std::pair<uint32_t, std::string>> normalFunctions;
        std::vector<std::pair<uint32_t, std::string>> stubFunctions;
        std::vector<std::pair<uint32_t, std::string>> systemCallFunctions;
        std::vector<std::pair<uint32_t, std::string>> libraryFunctions;

        for (const auto &function : functions)
        {
            if (!function.isRecompiled && !function.isStub && !function.isSkipped)
                continue;

            std::string generatedName = cg.getFunctionName(function.start);

            if (function.isSkipped)
            {
                libraryFunctions.emplace_back(function.start, generatedName);
            }
            else if (function.isStub)
            {
                const auto target = PS2Recompiler::resolveStubTarget(function.name);
                if (target == StubTarget::Syscall)
                {
                    systemCallFunctions.emplace_back(function.start, generatedName);
                }
                else
                {
                    stubFunctions.emplace_back(function.start, generatedName);
                }
            }
            else
            {
                normalFunctions.emplace_back(function.start, generatedName);
            }
        }

        if (cg.m_bootstrapInfo.valid)
        {
            std::string entryTarget = cg.m_bootstrapInfo.entryName;
            if (entryTarget.empty())
            {
                entryTarget = cg.getFunctionName(cg.m_bootstrapInfo.entry);
            }
            if (entryTarget.empty())
            {
                throw std::runtime_error("No entry function name available for registration.");
            }
            addEntry(cg.m_bootstrapInfo.entry, entryTarget);
        }

        for (const auto &[address, name] : normalFunctions)
        {
            addEntry(address, name);
        }

        for (const auto &[ownerStart, targets] : cg.m_resumeEntryTargetsByOwner)
        {
            const std::string ownerName = cg.getFunctionName(ownerStart);
            if (ownerName.empty())
            {
                continue;
            }

            for (uint32_t target : targets)
            {
                addEntry(target, ownerName);
            }
        }

        for (const auto &[address, name] : stubFunctions)
        {
            addEntry(address, name);
        }
        for (const auto &[address, name] : systemCallFunctions)
        {
            addEntry(address, name);
        }
        for (const auto &[address, name] : libraryFunctions)
        {
            addEntry(address, name);
        }

        std::sort(entries.begin(), entries.end(), [](const auto &a, const auto &b)
                  { return a.first < b.first; });

        uint32_t tableBase = 0u;
        uint32_t tableEnd = 0u;
        uint32_t slotCount = 0u;
        if (!entries.empty())
        {
            tableBase = entries.front().first & ~3u;
            tableEnd = (entries.back().first + 4u + 3u) & ~3u;
            slotCount = (tableEnd - tableBase) >> 2;
        }

        std::stringstream ss;
        ss << "#include \"ps2_runtime.h\"\n";
        ss << "#include <ps2_recompiled_functions.h>\n";
        ss << "#include \"ps2_stubs.h\"\n";
        ss << "#include <ps2_recompiled_stubs.h>\n";
        ss << "#include \"ps2_syscalls.h\"\n\n";

        ss << "extern const uint32_t g_ps2RecompiledFunctionTableBase = 0x" << std::hex << tableBase << "u;\n";
        ss << "extern const uint32_t g_ps2RecompiledFunctionTableEnd = 0x" << std::hex << tableEnd << "u;\n";
        ss << "extern const uint32_t g_ps2RecompiledFunctionTableSlotCount = " << std::dec << slotCount << "u;\n";
        ss << "PS2Runtime::RecompiledFunction g_ps2RecompiledFunctionTable[" << std::dec << (slotCount == 0u ? 1u : slotCount) << "u] = {};\n\n";

        if (isCompactFuncTableInitEnabled())
        {
            // 紧凑 .rdata 项数组 + 单循环填充：降低超大静态表的构造函数编译耗时与代码体积，外部 ABI 符号 100% 不变
            ss << "namespace {\n";
            ss << "struct GeneratedFunctionTableEntry {\n";
            ss << "    uint32_t slot;\n";
            ss << "    PS2Runtime::RecompiledFunction fn;\n";
            ss << "};\n";
            if (!entries.empty())
            {
                ss << "static constexpr GeneratedFunctionTableEntry kGeneratedFunctionTableEntries[] = {\n";
                for (const auto &[address, name] : entries)
                {
                    const uint32_t slot = (address - tableBase) >> 2;
                    ss << "    {" << std::dec << slot << "u, " << name
                       << "}, // 0x" << std::hex << address << std::dec << "\n";
                }
                ss << "};\n";
            }
            ss << "struct GeneratedFunctionTableInitializer {\n";
            ss << "    GeneratedFunctionTableInitializer() {\n";
            if (!entries.empty())
            {
                ss << "        for (const auto &entry : kGeneratedFunctionTableEntries) {\n";
                ss << "            g_ps2RecompiledFunctionTable[entry.slot] = entry.fn;\n";
                ss << "        }\n";
            }
            ss << "    }\n";
            ss << "};\n";
            ss << "static const GeneratedFunctionTableInitializer g_generatedFunctionTableInitializer;\n";
            ss << "}\n";
            return ss.str();
        }

        ss << "namespace {\n";
        ss << "struct GeneratedFunctionTableInitializer {\n";
        ss << "    GeneratedFunctionTableInitializer() {\n";
        for (const auto &[address, name] : entries)
        {
            const uint32_t slot = (address - tableBase) >> 2;
            ss << "        g_ps2RecompiledFunctionTable[" << std::dec << slot << "] = " << name
               << "; // 0x" << std::hex << address << std::dec << "\n";
        }
        ss << "    }\n";
        ss << "};\n";
        ss << "static const GeneratedFunctionTableInitializer g_generatedFunctionTableInitializer;\n";
        ss << "}\n";

        return ss.str();
    }
}
```

> **需在其余未贴出文件核查的存疑项（不做猜测性改写）**：
> - `function_emitter.cpp`：`SPECIAL_SYSCALL` 处于分支延迟槽时 `ctx->pc = inst.address + 4u` 是否会覆盖跳转目标；`ADD`/`SUB`/`DADD`/`DSUB`/`T*`/`BREAK` 异常返回后是否需要补 `return;`（取决于运行时 `SignalException`/`handleTrap` 是否 `[[noreturn]]` 或抛 `EeDispatcherTransfer`）。
> - `mmi_translation_helpers.cpp` / `instruction_translator.cpp` / `r5900_decoder.cpp`：需在原文件中逐项确认是否有重复 `OPCODE/RS/RT/RD/SA/FUNCTION` 宏解码及 `$zero` 死写；上述补丁仅覆盖已贴出的 4 个 translator 与 `function_table_emitter.cpp`。

---

### ③ 开关、验收与回退

#### 1. 新优化开关定义与读取落点（默认全关，旧路径零改动）

| 环境变量 / 配置字段 | 归属侧 | 默认值 | 读取落点 | 与既有调试/校验开关关系 |
| :--- | :--- | :--- | :--- | :--- |
| `PS2_EE_FAST_SCHED`（`EeSchedulerPerfConfig::fastSched`） | Runtime | `0`（关） | `ps2xRuntime/src/lib/Kernel/EeScheduler.cpp`：`EeScheduler::loadPerfConfigFromEnv()`（构造与 `reset()` 调用） | 关时严格走原路径；开时仅跳过无事件时的 `processPendingEvents()`，并将 `publishSnapshot()`/`publishDebugContext()` 降频至 4096 次分发边界及 `waitForEvent()`/退出/异常点，不影响断点或退出态快照精度 |
| `PS2_EE_CHECKPOINT_STRIDE`（`EeSchedulerPerfConfig::checkpointStride`） | Runtime | `1`（不降频，合法范围 `1..16`） | 同上，仅当 `PS2_EE_FAST_SCHED=1` 时解析生效 | `1` 时 `advanceEeTimers()` 步进与旧路径完全一致；`2..16` 仅作实验性合并步进，若排查时序/定时器问题应最先置回 `1` |
| `PS2_RECOMP_OPT_FAST_CODEGEN` | Recomp | `0`（关） | `special_translator.cpp` / `mmi_translator.cpp` / `fpu_translator.cpp` / `cop0_translator.cpp` 内 `isFastCodegenEnabled()`（进程内一次性读取） | 独立于未处理指令日志与异常校验；不移除任何溢出/Trap/除零检测，仅修复 `DADD`/`DSUB` 有符号溢出 UB、消除 `$zero` 死写、折叠恒等移位/搬移、无分支更新 `fcr31` 与加 `[[unlikely]]` |
| `PS2_RECOMP_COMPACT_FUNC_TABLE_INIT` | Recomp | `0`（关；未显式设置时跟随 `PS2_RECOMP_OPT_FAST_CODEGEN`） | `ps2xRecomp/src/lib/function_table_emitter.cpp` 内 `isCompactFuncTableInitEnabled()` | 仅改变静态初始化代码生成形式，导出符号与函数表槽位布局与旧路径字节级等价；不影响 `missing-target` 报告或调试符号 |

#### 2. 验收口径（i3-4170 2C4T / HD4400 / DDR3-1333）

1. **三组 A/B/C 分层采样**（禁止预设收益数字，全部以实机采样为准）：
   - **A 组（基线）**：所有新环境变量保持默认（`0`/`1`）。
   - **B 组（仅 Runtime 调度）**：`PS2_EE_FAST_SCHED=1`、`PS2_EE_CHECKPOINT_STRIDE=1`。
   - **C 组（Runtime + Recomp）**：在 B 组基础上，以 `PS2_RECOMP_OPT_FAST_CODEGEN=1` 重新生成并编译受测代码。
2. **指令/函数级耗时与微架构指标**：
   - 使用 Windows WPR/ETW 或 VTune 在同一可重复合成负载（内核线程/信号量/EventFlag 高频切换 + R5900 ALU/MMI/FPU/COP0 微基准函数）下采集：
     - 热点函数独占 CPU 样本占比：`EeScheduler::run()`、`processPendingEvents()`、`publishSnapshot()`、`checkpointDue()`、`selectReady()`、`hasReadyAtOrAbovePriority()`。
     - 锁与系统调用热点：`EnterCriticalSection` / `LeaveCriticalSection` 与 `QueryPerformanceCounter`（`steady_clock::now()`）样本数。
     - Haswell 微架构指标：`BR_MISP_RETIRED.ALL_BRANCHES`（重点验证无分支 `COP1_S_C_*`）、L1D miss / `XSNP_HITM`（验证 `alignas(64)` 隔离效果）。
     - 编译期与体积指标：静态函数表 `.cpp` -> `.obj` 编译耗时与初始化函数代码段大小。
3. **寄存器 / 标志 / 异常路径一致性对照**：
   - **翻译一致性**：对比 `PS2_RECOMP_OPT_FAST_CODEGEN=0` 与 `1` 在相同输入上下文下的 GPR（含 `$zero`）、`hi`/`lo`/`hi1`/`lo1`、`f[0..31]`、`fcr31`（特别是 bit 23 条件位与 bit 20 除零标志 `DZ`）、`cop0_status`/`cop0_epc`/`cop0_errorepc` 与异常回调触发次数。必测边界：
     - `rd==0` / `ft==0` / `rt==0` 目标消除；
     - `ADDU`/`OR`/`DADDU` 与 `$0` 组合、`XOR`/`SUBU`/`DSUBU`/`SLT`/`SLTU` 同源操作数、`sa==0` 移位、`DSLL32/DSRL32/DSRA32`；
     - `DIVU`/`DIVU1` 正常除与除零；
     - `DADD`/`DSUB` 溢出边界（`INT64_MAX + 1`、`INT64_MIN - 1`）在 `-O2` 下仍触发 `EXCEPTION_INTEGER_OVERFLOW`；
     - 全部 14 条 `COP1_S_C_*` 比较指令与 `COP0_CO_ERET`（`ERL=1` 与 `ERL=0` 两条分支）。
   - **调度一致性**：在固定事件脚本（VBlank + Alarm + Semaphore + EventFlag + 多优先级抢占）下对比 `PS2_EE_FAST_SCHED=0` 与 `1` 的线程调度序列、syscall 返回值及最终 `m_eeCycle`。

#### 3. 回退判据与触发点

出现以下任一情况，立即按分层顺序回退（先降级单开关，再全关或切回解释器/未优化翻译对照），不得带病保留快路径：
1. **寄存器/标志/异常差异**：任意单元测试或回归样本中，GPR、`hi/lo`、`hi1/lo1`、`f[]`、`fcr31`、`cop0_*` 或异常触发结果出现 **1-bit 差异** → 立即置 `PS2_RECOMP_OPT_FAST_CODEGEN=0` 重新生成，并对涉事指令回退未优化翻译/解释器逐条比对。
2. **时序或中断漂移**：`PS2_EE_CHECKPOINT_STRIDE > 1` 下出现 EE 定时器中断漏触发/延迟、VSync 节拍漂移或外部依赖线程饿死 → 第一步回退 `PS2_EE_CHECKPOINT_STRIDE=1`；若仍异常，置 `PS2_EE_FAST_SCHED=0` 回退原调度路径。
3. **控制流与 `missing-target` 行为异常**：`SignalException` / `handleTrap` 后出现未预期指令续执行、线程退出路径改变，或 `missing-target` 报告地址/次数与基线不一致 → 关闭对应开关并保留旧静态表与原 `EeScheduler` 路径定位根因。
4. **负收益回退**：i3-4170 采样中若某开关在目标负载下导致总帧时间/吞吐劣化或编译期异常膨胀，直接保持该开关为 `0`。
WebChannel 会话已建立并关闭 (SID=O8xRaQ...B2eQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Helium
会话坐标: conversationId=c_dbf6c53e4bb6d114 requestId=r_e6828eb8988bd583 responseId=rc_690770c52159d708
生成遥测: 出 7.0K tok · 解码 277.0 t/s (峰值 353) · 端到端 175.9 t/s · 首字 9.2s · 总 39.7s

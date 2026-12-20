#include "ps2recomp/Emitters/function_emitter.h"
#include "ps2recomp/code_generator.h"
#include "ps2recomp/gif_dma_kick_analyzer.h"
#include "ps2recomp/instructions.h"
#include "ps2recomp/r5900_decoder.h"
#include "ps2recomp/recompiler_reporter.h"
#include "ps2recomp/types.h"

#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace ps2recomp
{
    namespace
    {
        Instruction makeSyntheticDelaySlot(uint32_t address)
        {
            Instruction inst{};
            inst.address = address;
            inst.raw = 0;
            inst.opcode = OPCODE_SPECIAL;
            inst.function = SPECIAL_SLL;
            return inst;
        }

        // Patch-08 style observation-point PC writeback.
        //
        // The per-instruction "ctx->pc = addr" store is observable only when
        // the guest instruction can raise an exception (the runtime copies
        // ctx->pc into cop0_epc in raiseCop0Exception), call into the
        // runtime/stubs/DMA code that reads ctx->pc, or be a branch/return/
        // resume point. A straight-line register ALU op that (a) belongs to a
        // strict non-faulting opcode set, (b) emits a single SET_GPR_*
        // statement with no runtime/memory/exception/control token, and
        // (c) is not an internal branch/resume target cannot observe PC.
        // The next observable instruction emits its own PC store first, so
        // EPC and every runtime read still see the correct address.
        //
        // Conservative by construction: any unknown opcode, multi-line body,
        // memory access, coprocessor/exception/control token or non-register
        // statement makes this return false and the classic store is kept.
        bool isPcDeferrablePureAlu(const Instruction &inst, const std::string &body)
        {
            size_t firstNonSpace = 0;
            while (firstNonSpace < body.size() &&
                   (body[firstNonSpace] == ' ' || body[firstNonSpace] == '\t'))
            {
                ++firstNonSpace;
            }
            const std::string trimmed = body.substr(firstNonSpace);

            if (trimmed.empty() || trimmed.find('\n') != std::string::npos)
            {
                return false;
            }

            static const char *kWritePrefixes[] = {
                "SET_GPR_U32", "SET_GPR_S32", "SET_GPR_U64", "SET_GPR_S64",
                "SET_GPR_ZE32", "SET_GPR_VEC"};
            bool startsWithWrite = false;
            for (const char *prefix : kWritePrefixes)
            {
                if (trimmed.rfind(prefix, 0) == 0)
                {
                    startsWithWrite = true;
                    break;
                }
            }
            if (!startsWithWrite)
            {
                return false;
            }

            // Any token that indicates a fault, a call, a memory slow path,
            // a checkpoint/interrupt poll, a branch/return or a non-GPR
            // context field access makes the instruction observable.
            static const char *kObservableTokens[] = {
                "runtime->", "SignalException", "raiseCop0Exception", "throw",
                "READ", "WRITE", "Load", "Store", "dispatch", "eeCheckpoint",
                "ps2_syscalls", "ps2_stubs", "ctx->pc", "ctx->f[", "ctx->vu0_",
                "ctx->cop0_", "ctx->ll", "ctx->in_delay_slot", "ctx->branch_pc",
                "ctx->hi", "ctx->lo", "ctx->sa", "goto", "return", "if (",
                "for (", "while (", "switch (", "do {", "std::memcpy"};
            for (const char *token : kObservableTokens)
            {
                if (trimmed.find(token) != std::string::npos)
                {
                    return false;
                }
            }

            // Strict opcode whitelist of non-faulting register ALU.
            // ADD/SUB/DADD/DSUB are excluded because they raise integer
            // overflow exceptions; traps, syscall/break, branches, COP0/1/2
            // and memory opcodes are excluded as well.
            switch (inst.opcode)
            {
            case OPCODE_ADDIU:
            case OPCODE_SLTI:
            case OPCODE_SLTIU:
            case OPCODE_ANDI:
            case OPCODE_ORI:
            case OPCODE_XORI:
            case OPCODE_LUI:
            case OPCODE_DADDIU:
            case OPCODE_MMI:
                return true;
            case OPCODE_SPECIAL:
                switch (inst.function)
                {
                case SPECIAL_SLL:
                case SPECIAL_SRL:
                case SPECIAL_SRA:
                case SPECIAL_SLLV:
                case SPECIAL_SRLV:
                case SPECIAL_SRAV:
                case SPECIAL_MOVZ:
                case SPECIAL_MOVN:
                case SPECIAL_MFHI:
                case SPECIAL_MTHI:
                case SPECIAL_MFLO:
                case SPECIAL_MTLO:
                case SPECIAL_MULT:
                case SPECIAL_MULTU:
                case SPECIAL_DIV:
                case SPECIAL_DIVU:
                case SPECIAL_ADDU:
                case SPECIAL_SUBU:
                case SPECIAL_AND:
                case SPECIAL_OR:
                case SPECIAL_XOR:
                case SPECIAL_NOR:
                case SPECIAL_SLT:
                case SPECIAL_SLTU:
                case SPECIAL_DADDU:
                case SPECIAL_DSUBU:
                case SPECIAL_DSLL:
                case SPECIAL_DSRL:
                case SPECIAL_DSRA:
                case SPECIAL_DSLLV:
                case SPECIAL_DSRLV:
                case SPECIAL_DSRAV:
                case SPECIAL_DSLL32:
                case SPECIAL_DSRL32:
                case SPECIAL_DSRA32:
                case SPECIAL_MFSA:
                case SPECIAL_MTSA:
                    return true;
                default:
                    return false;
                }
            default:
                return false;
            }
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

        for (size_t i = 0; i < instructions.size(); ++i)
        {
            const Instruction &inst = instructions[i];
            lastInstructionWasControlFlow = inst.hasDelaySlot;

            if (internalTargets.contains(inst.address))
            {
                constantRegisters.clear();
                ss << "label_" << std::hex << inst.address << std::dec << ":\n";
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
                        continue;
                    }

                    const MemoryAccessHint memoryHint = resolveMemoryAccessHint(inst, constantRegisters);
                    const std::string instructionBody = cg.translateInstruction(inst, memoryHint);

                    // Observation-point PC writeback (patch-08 style). The
                    // store is skipped only for a straight-line, non-faulting
                    // ALU instruction that is not an internal branch/resume
                    // target; every observable instruction still writes PC
                    // before its body runs.
                    const bool deferPcStore =
                        cg.m_deferPcStores &&
                        !internalTargets.contains(inst.address) &&
                        isPcDeferrablePureAlu(inst, instructionBody);

                    if (!deferPcStore)
                    {
                        ss << "    ctx->pc = 0x" << std::hex << inst.address << "u;\n"
                           << std::dec;
                    }
                    ss << "    " << instructionBody;
                    if (inst.isMmio)
                    {
                        ss << " // MMIO: 0x" << std::hex << inst.mmioAddress << std::dec;
                    }
                    ss << "\n";

                    updateConstantRegisters(inst, constantRegisters);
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

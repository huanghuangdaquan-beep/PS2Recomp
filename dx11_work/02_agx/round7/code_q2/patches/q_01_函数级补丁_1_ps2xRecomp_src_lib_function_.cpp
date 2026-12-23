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
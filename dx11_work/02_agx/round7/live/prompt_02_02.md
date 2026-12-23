# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q2 · 更强架构（round7 主线）：从逐指令模拟 PS2 硬件语义 → 真正 recomp 到原生执行

## 背景与现状（HEAD 工作树；源码原文贴入，行号以贴入文件为准）

承接 round6 未合入的三题（回执在 `dx11_work/02_agx/round6/live/reply_13.md`、`reply_11_11r.md`、`reply_12_12r.md`，代码在 `code_q13/`、`code_q11/`、`code_q12/`；可读参考但不要照抄，本轮要给整体可落地架构）。

### EE 侧现状落点（请对照这些真实代码给补丁）
- `ps2xRecomp/src/lib/function_emitter.cpp:203-206`：每翻译一条指令都向生成代码写 `ctx->pc = 0x<addr>u;`，再 emit 指令翻译；直落 helper 读写。
- `ps2xRuntime/src/lib/Kernel/EeScheduler.cpp:295-306`：函数级查表分派 `lookupFunction(context.pc)` → 周期检查点 `checkpointDue(kGuestDispatchCycles)` → `function(m_rdram, &context, &m_runtime)`。
- `ps2xRuntime/src/lib/ps2_runtime.cpp:1475-1533`：call/跳转中央调度：PC 回写、missing function 策略、目标函数直接 `targetFn(rdram, ctx, this)`、返回后对照 fallthroughPc。
- EE 上下文 `R5900Context`（前向声明于 `include/ps2_stubs.h`，实际结构由 recompiler 生成）：GPR、pc、HI/LO、COP0、FPU/累加器/标志位；当前经每条指令的 helper 读写。
- 翻译器族：`special_translator.cpp`、`mmi_translator.cpp`/`mmi_translation_helpers.cpp`、`fpu_translator.cpp`、`cop0_translator.cpp`、`control_flow_emitter.cpp`、`function_table_emitter.cpp`、`jump_table_switch_emitter.cpp`。

### VU 侧现状落点
- `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp:1701`：`while (m_cycle < budgetEnd && !m_stopRequested)` 逐对解释循环；`commitReadyPipelines()` → 解码对 → `calculatePairReadyCycle()` → 周期模拟/停顿 → 上/下校执行。管线队列（`m_flagPipeline/m_storePipeline/m_vfWritePipeline/...`）与 ready 表（`m_vfReady/m_viReady/m_accReady`）逐拍推进。
- `ps2_vu1_core.cpp:1682-1699`：native 槽位为空占位——`IsVu1NativeEntryEnabledOnce()` + `BuildVu1EntryGuardState` + `ShouldDeclineNativeEntry`，守卫未过必须留在精确解释器；当前即使守卫通过也落入解释器循环，未接 native 块、未用 UndoLog。
- `ps2_vu1_safety_guards.h`：入口守卫、结构校验（分支倒数第二对/延迟槽/E·D·T 位/CLIP+FCSET 同对/上下校读写冲突）、同 VF 碰撞写掩码、lane 推测守卫、`Vu1QwordUndoLog` 回滚、单写者并发探测、调试开关（默认关）。
- `include/runtime/ps2_vu1.h`：`VU1State`（vf/vi/acc/q/p/i/r/pc/mac/clip/status/cycles/ebit/branch*）与全套管线结构。
- `ps2_vu1_lower.cpp`/`ps2_vu1_upper.cpp`/`ps2_vu1_detail.h`：上/下校执行与字段抽取。

### 目标与硬约束
- 目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3-1333 UMA。
- 所有新路径默认关；保留现有精确解释器/手写 CPU 回退；不按游戏名/特定 VRAM 地址/特定图元/纹理尺寸特化。
- 正确性优先：FMAC sticky、红旗、CLIP、Q/P/I、vi 分支回绕、延迟槽、上下校碰撞、Xgkick 语义必须可逐比特对照回归。

## 要回答的问题（逐条先结论后完整可编译补丁）

### ① EE 侧：去 PC 回写 / 块内直跳 / 调度检查点 / 上下文瘦身（完整补丁与安全点）
对照 `function_emitter.cpp:203-206`、`EeScheduler.cpp:295-306`、`ps2_runtime.cpp:1475-1533`、EE 上下文：
- 去每指令 PC 回写：哪些指令必须回写 PC（异常/中断/mmio/分支目标/返回），哪些直线指令可由生成代码内部 PC 直接推进；给出 emitter 层改动（不再每指令吐 `ctx->pc=`）与对应分派/回退接口。
- 块内直跳：函数内分支/循环如何在生成代码间直接跳转（免去回到中央调度查表），同时保留周期检查点（backward edge / 切片预算）与中断/异常插入点；给出 `checkpointDue` 调用边界、安全点条件、违反条件时回退到现有分派路径。
- 上下文瘦身：把 guest GPR/CP0/FPU/累加器/标志位映射到原生结构的字段布局与读写口径；列出哪些状态必须在函数边界/分派点保存恢复，哪些可作为原生局部变量缓存；给结构草案（新 header 或现有 header 增补）与访问 helper。
- 安全点清单：中断挂起、异常地址、协处理器未实现、cop0 状态写、自修改代码、缺函数、回退到解释器各自的检查位置与回退动作。
- 开关：`PS2X_RECOMP_FAST_DISPATCH`、`PS2X_RECOMP_NATIVE_STATE`、`PS2X_RECOMP_CLOSED_LOOP`、`PS2X_RECOMP_SAFEPOINTS`、`PS2X_RECOMP_SLICE_CYCLES`（字段定义/env 名/默认值/读取落点），默认 0/未设；旧分派路径零改动。

### ② VU 侧：VU1 块级 native / 快速路径（O1/O2/O4 或更强）完整补丁
对照 `ps2_vu1_core.cpp:1682-1727`、`safety_guards.h`、`ps2_vu1.h`：
- 块级快速路径分层：O1（保留逐对精确管线，仅消冗余解码/读表/分支）、O2（无冲突、无停顿的直线对组批量发射）、O4（可静态判定依赖/延迟的基本块原生执行）；每层适用条件、降级触发、与现有守卫/UndoLog 的接线（`TryEnter → BeginRun → nativeBlock(..., &undoLog) → 失败 RollbackAndReturnFalse / 成功 Commit → Leave`）。
- 哪些 VU 指令/语义在 native 路径必须显式复现：FMAC sticky 与红旗、CLIP 位、Q/P/I、vi 写后读、分支延迟槽与 `ebit/dBit/tBit`、Xgkick、内存读写与 16KB 数据区；逐类给回归口径（状态快照、逐字段对照、回退计数）。
- 快速路径与周期模拟的衔接：native 块如何记账 cycle（预算/停顿/依赖等待），如何在块边界交还给现有 `commitReadyPipelines/advanceTo`；守卫拒绝、reserved 指令、冲突时如何完整回退到解释器循环。
- 开关：`PS2X_VU1_NATIVE`、`PS2X_VU1_NATIVE_TIER`（O1/O2/O4）、`PS2X_VU1_FORCE_FALLBACK_REPLAY`、`PS2X_VU1_UNDO_CHECK`（字段/env/默认/读取落点），默认 0/未设。

### ③ 更强路线：运行期原生码生成（JIT/IR 后端） vs AOT C++ 剥离语义模拟层——取舍与最小原型
- 两条路线对照：(a) 维持 AOT（源码级 C++ 发射/模板生成），但把运行期模拟/解释 helper 层逐步剥离；(b) 引入运行期原生码生成（IR 后端 / 原生代码缓存）。在 2C4T、无 JIT 热优化历史、要求可回退的前提下，各自的收益、复杂度、移植/维护风险、调试成本；给出推荐分阶段路线。
- 最小原型：先落哪一层（EE 直线快路径 或 VU1 O1），原型接口（状态/上下文/代码块/回退钩子），不引入游戏名/地址特化；给出可编译骨架代码。
- 决策依据：静态可判定性覆盖率、自修改/异常/中断比例、热路径函数占比、内存与代码缓存预算（在 12GB UMA 上的上限口径）。

### ④ 自检 harness 设计（供子代理3 补数值与调度回归）
给出可离线、无真机依赖的 harness 结构：
- 逐比特对照：guest 状态（GPR/CP0/FPU/acc/flags；VU vf/vi/acc/q/p/i/mac/clip/status）快照在块前/块后/回退点的采样与比对规则；容差口径（精确位 vs 浮点近似边界）。
- 调度/周期回归：切片预算、检查点触发次数、中断/异常插入点、回退与降级计数；超时保护与卡死检测。
- A/B 对照：同一 guest 镜像/样本序列，基线解释器 vs 快速路径双跑；差异分类（可接受近似 / 必须回退 bug）；模型/开关失效自动回退；随机种子可复现。
- 给出 harness 头文件/接口草案（新 `include/runtime/recomp_selfcheck.h` 或等价），与现有 `ps2x_runtime.cpp` 调用点的接线位置；不依赖真实主机或特定游戏。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 或 ps2xRecomp/ 路径> ===` 围栏；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧解释器/分派路径零改动。
- 禁止游戏名/特定地址/特定图元/纹理尺寸特化；保留 CPU/精确解释器回退与能力探测。

## 现状源码 FILE 块


----- FILE: ps2xRecomp/src/lib/function_emitter.cpp -----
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

                    ss << "    ctx->pc = 0x" << std::hex << inst.address << "u;\n"
                       << std::dec;
                    const MemoryAccessHint memoryHint = resolveMemoryAccessHint(inst, constantRegisters);
                    ss << "    " << cg.translateInstruction(inst, memoryHint);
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

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/vu/ps2_vu1_safety_guards.h -----
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace ps2x::vu1
{

static constexpr uint32_t kVu1DataMemBytes = 16u * 1024u;
static constexpr uint32_t kVu1DataMemQwords = kVu1DataMemBytes / 16u; // 1024 qwords

// E.12 Entry Guard: ANY active condition MUST decline(0) and stay in exact interpreter.
// Shared identically between main native entry and Level B kernels (lbFull/lbCopy/lbVert/lbLoop/lb8).
struct Vu1EntryGuardState
{
    bool xgkickActive = false;
    bool branchPending = false;
    bool ebit = false;
    bool stopRequested = false;
    bool haltAfterDelaySlot = false;
};

inline bool ShouldDeclineNativeEntry(const Vu1EntryGuardState &st) noexcept
{
    return st.xgkickActive ||
           st.branchPending ||
           st.ebit ||
           st.stopRequested ||
           st.haltAfterDelaySlot;
}

// Structural translation check (R2-52 / E.12):
// Any unsupported structural pattern MUST mark State::failed and remain in exact interpreter.
enum class Vu1TranslateRejectReason : uint8_t
{
    Supported = 0,
    BranchNotPenultimatePair,
    BranchInDelaySlot,
    BranchWithEdtBit,
    ClipAndFcsetSamePair,
    UpperLowerReadWriteHazard,
    UnsupportedOpcodeOrFlagRead,
};

struct Vu1PairFlags
{
    bool isBranch = false;
    bool hasEBit = false;
    bool hasDBit = false;
    bool hasTBit = false;
    bool writesClip = false;   // upper CLIP
    bool writesFcset = false;  // lower FCSET
    bool hasRwHazard = false;  // h1 + (h2 | h3) upper/lower hazard
};

inline Vu1TranslateRejectReason ValidateVu1PairStructure(const Vu1PairFlags &pair,
                                                         uint32_t pairIndex,
                                                         uint32_t totalPairs,
                                                         bool prevWasBranch) noexcept
{
    if (pair.isBranch)
    {
        if (prevWasBranch)
            return Vu1TranslateRejectReason::BranchInDelaySlot;
        if (totalPairs < 2u || pairIndex + 2u != totalPairs)
            return Vu1TranslateRejectReason::BranchNotPenultimatePair;
        if (pair.hasEBit || pair.hasDBit || pair.hasTBit)
            return Vu1TranslateRejectReason::BranchWithEdtBit;
    }
    if (pair.writesClip && pair.writesFcset)
        return Vu1TranslateRejectReason::ClipAndFcsetSamePair;
    if (pair.hasRwHazard)
        return Vu1TranslateRejectReason::UpperLowerReadWriteHazard;
    return Vu1TranslateRejectReason::Supported;
}

// R2-59 Exact PS2 upper/lower same-VF collision rule (suppress_vf):
// When upper and lower write the same VF register (reg != 0) in the same instruction pair,
// upper result wins on overlapping XYZW lanes and lower write to colliding lanes is suppressed.
// Returns the effective 4-bit XYZW write mask remaining for the lower instruction.
inline uint8_t ComputeLowerVfWriteMaskAfterUpper(uint8_t upperDstVf,
                                                 uint8_t upperDestMask4,
                                                 uint8_t lowerDstVf,
                                                 uint8_t lowerDestMask4) noexcept
{
    if (lowerDstVf == 0u)
        return 0u; // VF00 is hardwired (0,0,0,1), never writable.
    if (upperDstVf != 0u && upperDstVf == lowerDstVf)
        return static_cast<uint8_t>(lowerDestMask4 & ~upperDestMask4 & 0xFu);
    return static_cast<uint8_t>(lowerDestMask4 & 0xFu);
}

// R2-58 Lane speculation guard: checks whether all required clean lanes are proven known.
// If false, caller MUST invoke despeculate (rebuild slot with req=0 / vf00-only) before running.
inline bool AreSpeculatedLanesSatisfied(uint64_t reqMask, uint64_t knownMask) noexcept
{
    return (reqMask & ~knownMask) == 0ull;
}
class Vu1QwordUndoLog
{
public:
    struct Entry
    {
        uint16_t qwordIndex = 0u; // 0..1023 within 16KB VU1 data memory
        std::array<uint8_t, 16> originalBytes{};
    };

    void BeginRun(uint32_t reserveEntries = 64u)
    {
        entries_.clear();
        if (entries_.capacity() < reserveEntries)
            entries_.reserve(reserveEntries);
        recordedMask_.fill(0ull);
        active_ = true;
    }

    // MUST be called strictly BEFORE writing vuMem16KB + (qwordIndex & 1023) * 16.
    void RecordBeforeWrite(const uint8_t *vuMem16KB, uint32_t qwordIndex)
    {
        if (!active_ || !vuMem16KB)
            return;
        const uint32_t idx = qwordIndex & (kVu1DataMemQwords - 1u);
        const uint64_t bit = 1ull << (idx & 63u);
        if ((recordedMask_[idx >> 6u] & bit) != 0ull)
            return; // Original pre-run qword already snapshotted.

        recordedMask_[idx >> 6u] |= bit;
        Entry e{};
        e.qwordIndex = static_cast<uint16_t>(idx);
        std::memcpy(e.originalBytes.data(), vuMem16KB + static_cast<size_t>(idx) * 16u, 16u);
        entries_.push_back(e);
    }

    // Commits run without rollback.
    void Commit() noexcept
    {
        entries_.clear();
        recordedMask_.fill(0ull);
        active_ = false;
    }

    // Full reverse-order rollback of all modified qwords; always returns false for exact interpreter fallback.
    bool RollbackAndReturnFalse(uint8_t *vuMem16KB) noexcept
    {
        if (vuMem16KB && active_)
        {
            for (size_t i = entries_.size(); i > 0u; --i)
            {
                const Entry &e = entries_[i - 1u];
                std::memcpy(vuMem16KB + static_cast<size_t>(e.qwordIndex) * 16u,
                            e.originalBytes.data(),
                            16u);
            }
        }
        entries_.clear();
        recordedMask_.fill(0ull);
        active_ = false;
        return false;
    }

    size_t RecordedQwordCount() const noexcept { return entries_.size(); }
    bool IsActive() const noexcept { return active_; }

private:
    std::vector<Entry> entries_;
    std::array<uint64_t, kVu1DataMemQwords / 64u> recordedMask_{};
    bool active_ = false;
};

// Optional verification switches (both default OFF, parsed once at init, zero hot-path getenv).
struct Vu1SafetyDebugConfig
{
    bool forceFallbackReplay = false; // PS2X_VU1_FORCE_FALLBACK_REPLAY=1 (forces rollback+replay baseline check)
    bool checkSingleWriter = false;   // PS2X_VU1_UNDO_CHECK=1 (verifies no concurrent writer to 16KB VU1 mem)
};

inline Vu1SafetyDebugConfig LoadVu1SafetyDebugConfigFromEnvOnce() noexcept
{
    auto parseBool = [](const char *name) noexcept -> bool
    {
        const char *raw = std::getenv(name);
        return raw != nullptr &&
               (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
                std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0);
    };
    Vu1SafetyDebugConfig cfg{};
    cfg.forceFallbackReplay = parseBool("PS2X_VU1_FORCE_FALLBACK_REPLAY");
    cfg.checkSingleWriter = parseBool("PS2X_VU1_UNDO_CHECK");
    return cfg;
}

// Lightweight single-writer concurrency detector for 16KB VU1 data memory during native run (E.12).
class Vu1Mem16KBConcurrencyGuard
{
public:
    bool TryEnter(bool checkEnabled) noexcept
    {
        if (!checkEnabled)
            return true;
        return !inUse_.exchange(true, std::memory_order_acq_rel);
    }

    void Leave(bool checkEnabled) noexcept
    {
        if (!checkEnabled)
            return;
        inUse_.store(false, std::memory_order_release);
    }

private:
    std::atomic<bool> inUse_{false};
};

} // namespace ps2x::vu1

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/ps2_vu1.h -----
#ifndef PS2_VU1_H
#define PS2_VU1_H

#include <array>
#include <cstdint>

class GS;
class PS2Memory;

struct VU1State
{
    float vf[32][4];
    int32_t vi[16];
    float acc[4];
    float q;
    float p;
    float i;
    uint32_t r;
    uint32_t pc;
    uint32_t mac;
    uint32_t clip;
    uint32_t status;
    uint64_t cycles;
    bool ebit;
    bool haltAfterDelaySlot;
    bool dBitEnabled;
    bool tBitEnabled;
    bool stoppedByD;
    bool stoppedByT;
    uint32_t top;  // VIF TOP visible to XTOP
    uint32_t itop; // VIF ITOP visible to XITOP

    bool branchPending;
    uint32_t branchTarget;
    uint32_t branchDelay;
};

class VU1Interpreter
{
public:
    enum class Unit : uint8_t
    {
        VU0,
        VU1
    };

    explicit VU1Interpreter(Unit unit = Unit::VU1);

    void reset();

    void execute(uint8_t *vuCode, uint32_t codeSize,
                 uint8_t *vuData, uint32_t dataSize,
                 GS &gs, PS2Memory *memory = nullptr,
                 uint32_t startPC = 0, uint32_t top = 0, uint32_t itop = 0,
                 uint32_t maxCycles = 65536);

    void resume(uint8_t *vuCode, uint32_t codeSize,
                uint8_t *vuData, uint32_t dataSize,
                GS &gs, PS2Memory *memory = nullptr,
                uint32_t top = 0, uint32_t itop = 0, uint32_t maxCycles = 65536);

    VU1State &state() { return m_state; }
    const VU1State &state() const { return m_state; }

private:
    enum Pipeline : uint8_t
    {
        PipelineNone = 0,
        PipelineFmac,
        PipelineLsu,
        PipelineFdiv,
        PipelineEfu,
        PipelineIalu,
        PipelineBranch,
        PipelineXgkick
    };

    struct VfAccess
    {
        uint8_t reg = 0;
        uint8_t lanes = 0;
    };

    struct InstructionUsage
    {
        std::array<VfAccess, 2> vfRead{};
        VfAccess vfWrite{};
        uint8_t vfReadCount = 0;
        uint16_t viRead = 0;
        uint16_t viWrite = 0;
        uint8_t accRead = 0;
        uint8_t accWrite = 0;
        uint8_t latency = 0;
        uint8_t vfLatency = 0;
        uint8_t viLatency = 0;
        Pipeline pipeline = PipelineNone;
        bool waitQ = false;
        bool waitP = false;
        bool readsClip = false;
        bool writesClip = false;
        bool delaysNextBranchRead = false;
        bool reserved = false;
    };

    struct DecodedInstructionPair
    {
        uint32_t lower = 0;
        uint32_t upper = 0;
        InstructionUsage lowerUsage{};
        InstructionUsage upperUsage{};
        bool iBit = false;
        bool eBit = false;
        bool mBit = false;
        bool dBit = false;
        bool tBit = false;
        uint8_t upperVfShadowReg = 0;
        uint8_t suppressedLowerVf = 0;
    };

    struct FlagPipelineEntry
    {
        uint64_t readyCycle = 0;
        uint64_t issueCycle = 0;
        uint32_t mac = 0;
        uint32_t status = 0;
        uint32_t extraSticky = 0;
        uint32_t clip = 0;
        bool valid = false;
        bool writesMac = false;
        bool writesStatus = false;
        bool writesSticky = false;
        bool writesClip = false;
    };

    struct ScalarPipelineEntry
    {
        uint64_t readyCycle = 0;
        float value = 0.0f;
        uint32_t statusDi = 0;
        bool valid = false;
    };

    struct PendingStore
    {
        uint64_t readyCycle = 0;
        uint32_t address = 0;
        std::array<uint32_t, 4> words{};
        uint8_t laneMask = 0;
        bool valid = false;
    };

    struct PendingVfWrite
    {
        uint64_t readyCycle = 0;
        uint64_t sequence = 0;
        std::array<float, 4> value{};
        uint8_t reg = 0;
        uint8_t laneMask = 0;
        bool valid = false;
    };

    struct PendingViWrite
    {
        uint64_t readyCycle = 0;
        uint64_t sequence = 0;
        int32_t value = 0;
        uint8_t reg = 0;
        bool valid = false;
    };

    struct PendingAccWrite
    {
        uint64_t readyCycle = 0;
        uint64_t sequence = 0;
        std::array<float, 4> value{};
        uint8_t laneMask = 0;
        bool valid = false;
    };

    struct XgkickPipeline
    {
        static constexpr uint32_t kBufferSize = 0x10000u;
        std::array<uint8_t, kBufferSize> packet{};
        uint32_t sourceAddress = 0;
        uint32_t totalBytes = 0;
        uint32_t copiedBytes = 0;
        uint32_t currentTagEnd = 0;
        uint32_t cycleCredit = 0;
        uint64_t issueCycle = 0;
        bool active = false;
        bool currentTagEop = false;
    };

    static constexpr uint32_t kFmacLatency = 4u;
    static constexpr uint32_t kAccForwardLatency = 1u;
    static constexpr uint32_t kMaxFlagEntries = 8u;
    static constexpr uint32_t kMaxPendingStores = 8u;
    static constexpr uint32_t kMaxPendingVfWrites = 16u;
    static constexpr uint32_t kMaxPendingViWrites = 8u;
    static constexpr uint32_t kMaxPendingAccWrites = 8u;
    static constexpr uint32_t kMaxDecodedPairs = 0x4000u / 8u;

    Unit m_unit;
    VU1State m_state;
    std::array<DecodedInstructionPair, kMaxDecodedPairs> m_decodedCodeCache{};
    const uint8_t *m_cachedVuCode = nullptr;
    const PS2Memory *m_cachedMemory = nullptr;
    uint32_t m_cachedCodeSize = 0;
    uint64_t m_cachedCodeGeneration = 0;
    bool m_decodedCodeCacheValid = false;

    std::array<FlagPipelineEntry, kMaxFlagEntries> m_flagPipeline{};
    ScalarPipelineEntry m_fdiv{};
    std::array<ScalarPipelineEntry, 2> m_efu{};
    std::array<PendingStore, kMaxPendingStores> m_storePipeline{};
    std::array<PendingVfWrite, kMaxPendingVfWrites> m_vfWritePipeline{};
    std::array<PendingViWrite, kMaxPendingViWrites> m_viWritePipeline{};
    std::array<PendingAccWrite, kMaxPendingAccWrites> m_accWritePipeline{};
    XgkickPipeline m_xgkick{};
    std::array<std::array<uint64_t, 4>, 32> m_vfReady{};
    std::array<uint64_t, 16> m_viReady{};
    std::array<uint64_t, 4> m_accReady{};
    std::array<std::array<uint64_t, 4>, 32> m_vfLatestWrite{};
    std::array<uint64_t, 16> m_viLatestWrite{};
    std::array<uint64_t, 4> m_accLatestWrite{};

    uint64_t m_cycle = 0;
    uint64_t m_nextWriteSequence = 0;
    uint64_t m_efuResourceReady = 0;
    uint32_t m_workingClip = 0;
    uint32_t m_currentUpperInstruction = 0;
    int32_t m_viBranchBackupValue = 0;
    uint8_t m_viBranchBackupReg = 0;
    bool m_viBranchBackupValid = false;
    uint8_t *m_activeVuData = nullptr;
    uint32_t m_activeVuDataSize = 0;
    GS *m_activeGs = nullptr;
    PS2Memory *m_activeMemory = nullptr;
    bool m_stopRequested = false;
    bool m_pendingHaltD = false;
    bool m_pendingHaltT = false;

    void run(uint8_t *vuCode, uint32_t codeSize,
             uint8_t *vuData, uint32_t dataSize,
             GS &gs, PS2Memory *memory, uint32_t maxCycles);

    InstructionUsage decodeUpperUsage(uint32_t upper) const;
    InstructionUsage decodeLowerUsage(uint32_t lower) const;
    static void addVfRead(InstructionUsage &usage, uint8_t reg, uint8_t lanes);
    static void addVfWrite(InstructionUsage &usage, uint8_t reg, uint8_t lanes);
    static uint8_t vfReadLanes(const InstructionUsage &usage, uint8_t reg);
    DecodedInstructionPair decodeInstructionPair(const uint8_t *vuCode, uint32_t pc) const;
    DecodedInstructionPair getDecodedInstructionPairForPc(const uint8_t *vuCode, uint32_t codeSize, PS2Memory *memory, uint32_t pc);
    void rebuildDecodedCodeCache(const uint8_t *vuCode, uint32_t codeSize, const PS2Memory *memory, uint64_t generation);

    void execUpper(uint32_t instr);
    void execLower(uint32_t instr, uint8_t *vuData, uint32_t dataSize, GS &gs, PS2Memory *memory, uint32_t upperInstr);

    void applyDest(float *dst, const float *result, uint8_t dest);
    void applyDestAcc(const float *result, uint8_t dest);
    void applyFmacDest(float *dst, float *result, uint8_t dest);
    void applyFmacDestAcc(float *result, uint8_t dest);
    void normalizeFmacResult(float *result, uint8_t dest, uint8_t laneFlags[4]);
    bool calculateFmacExactResult(uint32_t component, long double &result) const;
    uint8_t normalizeFmacExactResult(float &value, long double exactResult) const;
    uint32_t calculateFmacProductSticky(uint8_t dest) const;
    void updateFmacFlags(const uint8_t laneFlags[4], uint8_t dest, uint32_t extraSticky);
    void queueFsset(uint16_t immediate);
    void queueClip(uint32_t clip);
    void queueFcset(uint32_t clip);
    void queueQ(float value, uint32_t latency, uint32_t statusDi);
    void queueP(float value, uint32_t latency);
    void queueStore(uint32_t address, const uint32_t words[4], uint8_t laneMask);
    void queueVfWrite(uint8_t reg, uint8_t laneMask, const float value[4], uint32_t latency);
    void queueViWrite(uint8_t reg, int32_t value, uint32_t latency);
    void queueAccWrite(uint8_t laneMask, const float value[4], uint32_t latency);
    void startXgkick(uint32_t qwordAddress);

    void resetScheduler();
    void commitReadyPipelines();
    void advanceOneCycle();
    void advanceTo(uint64_t targetCycle);
    void flushPipelines();
    void progressXgkick();
    void finishXgkick();
    uint64_t calculatePairReadyCycle(const DecodedInstructionPair &decoded) const;
    void markPairWrites(const DecodedInstructionPair &decoded);
    bool pipelinesPending() const;

    float normalizeOperand(float value) const;
    float normalizeResult(float value, uint32_t &laneFlags) const;
    uint32_t microAddressMask() const;
    int32_t readBranchVi(uint8_t reg) const;
    void recordViWriteForBranch(uint8_t reg, int32_t oldValue);
    void reportReservedInstruction(bool upper, uint32_t instruction);
    float broadcast(const float *vf, uint8_t bc);
};

#endif

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/vu/ps2_vu1_detail.h -----
#ifndef PS2_VU1_DETAIL_H
#define PS2_VU1_DETAIL_H

#include <cstdint>

// Instruction field extraction helpers
static inline uint8_t DEST(uint32_t i) { return (uint8_t)((i >> 21) & 0xF); }
static inline uint8_t FT(uint32_t i) { return (uint8_t)((i >> 16) & 0x1F); }
static inline uint8_t FS(uint32_t i) { return (uint8_t)((i >> 11) & 0x1F); }
static inline uint8_t FD(uint32_t i) { return (uint8_t)((i >> 6) & 0x1F); }
static inline uint8_t BC(uint32_t i) { return (uint8_t)(i & 0x3); }

// Lower instruction field helpers
static inline uint8_t LIT(uint32_t i) { return (uint8_t)((i >> 16) & 0x1F); }
static inline uint8_t LIS(uint32_t i) { return (uint8_t)((i >> 11) & 0x1F); }
static inline uint8_t LID(uint32_t i) { return (uint8_t)((i >> 6) & 0x1F); }
static inline uint8_t VIT(uint32_t i) { return (uint8_t)((i >> 16) & 0xF); }
static inline uint8_t VIS(uint32_t i) { return (uint8_t)((i >> 11) & 0xF); }
static inline uint8_t VID(uint32_t i) { return (uint8_t)((i >> 6) & 0xF); }
static inline int16_t IMM11(uint32_t i) { return (int16_t)(int32_t)((int32_t)(i << 21) >> 21); }
static inline int16_t IMM15(uint32_t i)
{
    uint32_t lo11 = i & 0x7FF;
    uint32_t hi4 = (i >> 21) & 0xF;
    uint32_t raw = (hi4 << 11) | lo11;
    return (int16_t)(int32_t)((int32_t)(raw << 17) >> 17);
}

#endif

----- END FILE -----


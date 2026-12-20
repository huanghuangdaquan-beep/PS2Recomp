START	unit_43	2026-12-20
ARCLINE	330646-337836	zhz3项目完整技术档案.md	第3篇源码区 unit_43 第1节 vu1_func.inc
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/vu/vu1_func.inc	330649-337834	7184	333774
FINDING	336514-336862	ps2xRuntime/src/lib/vu/vu1_func.inc	vu1FuncRunInner 主循环：h=(vi1<<3)&0x3FFF 经 switch 分派到各专用 handler；100000 步预算；PERF-BE 镜像掩码校验未命中即 fallback；audit/hist/seqTrace/vx/hprof 探针按环境变量开关在每轮运行缓存。
FINDING	336307-336343	ps2xRuntime/src/lib/vu/vu1_func.inc	handler32A0 剪影阴影体挤出：读取 476+base+j 顶点与 556+base+j 法线，按 dot(法线,光线) 符号分量 0/0x08/0x80 计算 scale 沿方向挤出，保留 .w。
FINDING	336917-337066	ps2xRuntime/src/lib/vu/vu1_func.inc	fxProgram0000 粒子程序(image 40204101,P0=0000)：fxRand3 为 3 位 LFSR 随机数；clipFlags 每顶点左移6位并 OR clipBitsV；fxFcor6 判定裁剪平面组合输出修正系数；divQ 透视除；每粒子输出 5 个 qword 后 XGKICK。
FINDING	337369-337475	ps2xRuntime/src/lib/vu/vu1_func.inc	vu1FuncRun 入口：先按 startPC 0000/04A0/0A18 走 PERF-BK 三个 fx 特化程序，失败按 UndoLog 逐 qword 回滚；256 项直连 memo 记录连续失败 streak，>=4 且每64次才重试；scene begin/commit/rollbackMscal。
FINDING	337551-337627	ps2xRuntime/src/lib/vu/vu1_func.inc	PATH1 GIF 批量提交：path1PacketBatchable 按 NLOOP/FLG/NREG 反推字节数并校验包边界，IMAGE(FLG=2) 与图片上传标记包不可批；pending 容量 256KB，跨 memory 先 flush。
FINDING	337630-337725	ps2xRuntime/src/lib/vu/vu1_func.inc	vu1FuncExec：kicks 在 gif 中连续(扣除 prefixBytes 32)则整包一次 submitPath1Batched，否则逐 kick 提交；ok 时统计 taken/fallback，audit/hist 仅在非 capture 路径记录。
ARCLINE	337837-338383	zhz3项目完整技术档案.md	第2节 vu1_hot_ops.h
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/vu/vu1_hot_ops.h	337840-338381	540	24645
FINDING	337986-338085	ps2xRuntime/src/lib/vu/vu1_hot_ops.h	fmacR 模板参数 KIND(0add/1sub/2madd/3msub/4mul)、SRC、BC、TOACC、DEST、KEEPMAC、NRM；先算浮点结果，目的 lane 指数落在[2,253]内则跳过 double 分类只取符号，否则转 fmacSlow 离线性分类；NRM 位表示 A/B/ACC 已知为归一化定点可跳过 N4/N。
FINDING	337918-337938	ps2xRuntime/src/lib/vu/vu1_hot_ops.h	classify 用 __m256d 按符号/零/上溢/下溢出 4-lane 掩码；macOf 把 zero/sign/under/over 分组按 rev4 位反转打包进 MAC 字(<<0/4/8/12)，status4 汇总 4 位标志。
FINDING	338163-338271	ps2xRuntime/src/lib/vu/vu1_hot_ops.h	storeFast 找首个空闲 pending-store 槽位(nextReadyW=0, readyCycle=cycle+1)；lq/sq/ilw/isw/lqi/sqi 地址=(vi+imm)*16 & (dataSize-1)，lqi/sqi 完成后 vi 自增，ilw 读半符号扩展。
FINDING	338315-338362	ps2xRuntime/src/lib/vu/vu1_hot_ops.h	pushQ 延迟槽：divQ 7 周期、rsqrtQ 13 周期、sqrtQ 7 周期；除零按 0/0 出 0x10 或 0x20 状态并置 ±FLT_MAX；rsqrt 先对被开方数取绝对值再 sqrt。
FINDING	338365-338379	ps2xRuntime/src/lib/vu/vu1_hot_ops.h	clip：从 vf[ft].w 取 limit（符号折叠整数），对 vf[fs] xyz 做有符号比较，bit 2k=超正、2k+1=超负；flags 左移6位累积进 m_workingClip 环形标志。
ARCLINE	338384-338452	zhz3项目完整技术档案.md	第3节 vu1_native_api.h
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/vu/vu1_native_api.h	338387-338452	64	3347
FINDING	338399-338432	ps2xRuntime/src/lib/vu/vu1_native_api.h	VuNativeOps 函数指针表封装解释器内仍需私有状态的操作(commit/advanceTo/execUpper/execLower/qVf/qVi/qAcc/xgProgress/blkHash/qStore)；VuNativeCtx 携带 budgetEnd、instrs、programEnded、vuData、nextReady/nextHash、storeMask/nextReadyW 等上下文。
FINDING	338435-338451	ps2xRuntime/src/lib/vu/vu1_native_api.h	VuHotFn = int(*)(VU1Interpreter&,VuNativeCtx&)；vu1NativeRun 返回 1=解释器循环停止(预算/结束)、2=解释器自己执行当前对；同一套生成器另出 VU0 映像(vu0HotLookup/kVu0HotStart[512]/vu0NativeRun)；k*NativeMainHash 为 FNV-1a 64 微码映像哈希。
ARCLINE	338454-340856	zhz3项目完整技术档案.md	第4节 vu1_native_hand.inc
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/vu/vu1_native_hand.inc	338458-340855	2397	109121
FINDING	338793-338980	ps2xRuntime/src/lib/vu/vu1_native_hand.inc	lbLoop Level B 闭环：校验 vi 对齐/预算/fdiv 就绪/内存规模后，对 p-1..b+1 共 K+3 顶点算 T5/Q/R7/S2Q/Wraw/BV/inner/prod 八级 FMAC，按 pass 提交整 quad 并回写 vf/vi/acc/q 与 ready 时序；kLbLoopHash=0x11f866f1c074d242。
FINDING	339049-339270	ps2xRuntime/src/lib/vu/vu1_native_hand.inc	lbVertex8 走 AVX2 SoA：lb8FromRows 8 行 xyzw 拆成 4 条分量向量；lb8Op 对每分量算浮点并检测 bad(指数出窗/非确定零)，任一 bad 回退标量；lb8ToRows 还原；macIn/curIn 由 MAC 字低4/高4位推出。
FINDING	339278-339631	ps2xRuntime/src/lib/vu/vu1_native_hand.inc	lbVertex8R 宽松变体：微码从不读 STATUS，仅 in/r7 结果读 MAC，其余 6 个算子只要值精确；用 minT/maxU 累积指数窗判定；lb2 模式按连续地址 gather 并先检测输入向量是否需要 N4；commitOut 缓存 Wraw/S2Q/P2/P3。
FINDING	339675-340169	ps2xRuntime/src/lib/vu/vu1_native_hand.inc	lbFull 整段皮肤顶点例程：先确认所有流水槽空、dsz=0x4000、N=vi5/2；分组 8 顶点经 lbVertex8R/lbVertex8/标量三级回退；提交时整 quad 存储，MAC 环在 prologue/loop/tail 三对 flgPush，最后两对(JR vi15 + XGKICK vi6)由 op.execLower/advance1 真实执行。
FINDING	340177-340342	ps2xRuntime/src/lib/vu/vu1_native_hand.inc	lbPipesEmpty 检查 fdiv/efu/storeMask 及 vf/vi/acc/flag/store 各流水槽；lbXgBegin 沿 GIF tag 反推 XGKICK 尚未拷贝的剩余范围，lbXgOverlap 环形区间判定，lbXgEnd 按内核消耗周期补 cycleCredit 并 xgProgress；lbCopy 做 n 个 quad 前向 LQI/SQ 拷贝。
FINDING	340382-340775	ps2xRuntime/src/lib/vu/vu1_native_hand.inc	lbVert 逐顶点变换/裁剪/装配：在私有 0x4000 副本上跑，按 Wd/vi8 分 A/B/C 路径，C 路径用 6 个 kMasks 判定裁剪组合，命中真实裁剪(2900+)即 decline；clipPush/macPush 暂存环形标志，提交后 memcpy 回写并设置 vf/vi/acc/q/I、workingClip 与各 readyCycle。
FINDING	340795-340855	ps2xRuntime/src/lib/vu/vu1_native_hand.inc	PERF-VAR 变体映像复用主映像执行器：vu1NativeSelectImage 按 hash 选 s_same 掩码，hot block 跨度内全部相同才 s_hotOk，三个内核范围(vertex 2440-25B8/copy 0C80-0CB8/full 1FE0-2438)由 varRange 判定；t4020 映像另有独立 executors/hot blocks。
ARCLINE	340858-341272	zhz3项目完整技术档案.md	第5节 main.cpp
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/main.cpp	340862-341272	409	15560
FINDING	340968-341017	ps2xRuntime/src/main.cpp	Windows 下 AddVectoredExceptionHandler 注册 ps2xCrashHandler：仅前 2 次 0xC0000005 访问违规记录 RtlCaptureStackBackTrace 62 帧与 exeBase/RIP 偏移到 logs/crash_report.txt；其它故障继续 EXCEPTION_CONTINUE_SEARCH。
FINDING	341050-341105	ps2xRuntime/src/main.cpp	normalizeGameId 把目录名首下划线转连字符、去点号并转大写；getExecutablePath 跳过 --iso 及其值与其它 - 选项，取首个位置参数，否则回退 PS2X_DEFAULT_BOOT_ELF（相对路径拼 current_path）。
FINDING	341108-341271	ps2xRuntime/src/main.cpp	main：PS2X_FRONTEND=sdl 时按 PS2X_SDL_RD 预设 RD_VIEW/TAKEOVER/FBTEX 等环境；打印重编译函数表 base/end/slotCount 与 table[0]/[77]；解析 --iso/xxx.iso 打开 IsoDisc，构造 PS2Runtime、挂调试面板 initialize/draw/shutdown 回调，initialize->loadELF->run，失败 _Exit(1)。
ARCLINE	341274-341288	zhz3项目完整技术档案.md	第6节 register_functions.cpp
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/runner/register_functions.cpp	341278-341288	9	492
FINDING	341282-341287	ps2xRuntime/src/runner/register_functions.cpp	未定义 PS2X_HAS_RECOMPILED_GAME 时提供占位符号：函数表 base=0/end=0x01000000，slotCount=(end-base)>>2，表为零初始化数组；编译进游戏的重编译版本则由链接器提供真实表。
ARCLINE	zhz3项目完整技术档案.md	341293-341515	ok	第7节 code_generator.h 类声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/code_generator.h	341296-341513	216	12121
FINDING	341321-341376	ps2xRecomp/include/ps2recomp/code_generator.h	CodeGenerator 聚合符号/重命名/重定位调用名/跳转表目标/resume 入口映射；BootstrapInfo 含 entry/bssStart/bssEnd/gp/entryName；m_deferPcStores 开关可对无故障、无调用的直线 ALU 指令省略逐条 ctx->pc 写回，默认 false 作杀开关。
FINDING	341379-341503	ps2xRecomp/include/ps2recomp/code_generator.h	翻译入口按指令族分函数：MMI0..3/PMFHL/PMTHL、VU 向量算术/乘加/MIN/MAX/除/根/随机/LQI/SQI/LQD/SQD、FPU/COP0/Regimm/Special；另 generateJumpTableSwitch 出跳转表 switch。
ARCLINE	zhz3项目完整技术档案.md	341516-341559	ok	第8节 codegen_helpers.h 内联辅助
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/codegen_helpers.h	341519-341557	37	1031
FINDING	341530-341553	ps2xRecomp/include/ps2recomp/codegen_helpers.h	formatFloatLiteral 非有限值出 ±INFINITY，否则 {:.9g} 格式化并补 .0 与 f 后缀；vuMaskExpr 把 dest 掩码 4 位展开成 _mm_set_epi32 全 1/0 再 cast 回 __m128。
ARCLINE	zhz3项目完整技术档案.md	341560-341594	ok	第9节 config_manager.h 配置加载/保存接口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/config_manager.h	341563-341592	28	640
FINDING	341574-341587	ps2xRecomp/include/ps2recomp/config_manager.h	ConfigManager 持 configPath 与 reporter，loadConfig 出 RecompilerConfig、saveConfig 回写；类型来自 types.h。
ARCLINE	zhz3项目完整技术档案.md	341595-341644	ok	第10节 control_flow_analyzer.h 控制流分析结果结构
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/control_flow_analyzer.h	341598-341642	43	1517
FINDING	341614-341638	ps2xRecomp/include/ps2recomp/control_flow_analyzer.h	ControlFlowAnalysisResult 含 entryPoints/externalEntryPoints/resumeEntryPoints/indirectFallbackEntryPoints 四类集合与 jumpTableTargets 映射；analyze 按 sections+配置跳转表对函数及全量函数集做入口识别。
ARCLINE	zhz3项目完整技术档案.md	341645-341686	ok	第11节 control_flow_utils.h 跳转目标与 NOP 判定
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/control_flow_utils.h	341648-341684	35	990
FINDING	341658-341680	ps2xRecomp/include/ps2recomp/control_flow_utils.h	buildAbsoluteJumpTarget = ((address+4)&0xF0000000)|(target<<2)；isGuestNop 识别 SLL //0 与 addiu ,,0 两种 NOP 表示。
ARCLINE	zhz3项目完整技术档案.md	341687-341759	ok	第12节 elf_parser.h ELF 解析接口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/elf_parser.h	341690-341757	66	2395
FINDING	341709-341751	ps2xRecomp/include/ps2recomp/elf_parser.h	ElfParser 基于 ELFIO::elfio 唯一指针，parse 后可 extractFunctions/extractExtraFunctions/extractSymbols/getSections/getRelocations；支持 loadGhidraFunctionMap 加载外部函数地址表(m_ghidraMapStarts)，私有 loadSections/loadSymbols/loadRelocations/loadDebugFunctions 区分可执行/数据段。
ARCLINE	zhz3项目完整技术档案.md	341760-341852	ok	第13节 control_flow_emitter.h 分支/跳转发射接口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Emitters/control_flow_emitter.h	341763-341850	86	3320
FINDING	341778-341845	ps2xRecomp/include/ps2recomp/Emitters/control_flow_emitter.h	ControlFlowEmitter 区分 StaticBranchKind/RegisterBranchKind 的 Jump/Call；emit 路径含延迟槽发射、内部目标、fallthrough 标签、静态/寄存器跳转、条件分支、回退指令、外部跳转/调用分发、运行时分派与重定位调用；可解析本地间接目标。
ARCLINE	zhz3项目完整技术档案.md	341853-341884	ok	第14节 function_emitter.h 函数体发射
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Emitters/function_emitter.h	341856-341882	25	557
FINDING	341869-341878	ps2xRecomp/include/ps2recomp/Emitters/function_emitter.h	FunctionEmitter 持 CodeGenerator 引用，emit(Function, instructions, useHeaders) 生成单个函数体源码。
ARCLINE	zhz3项目完整技术档案.md	341885-341917	ok	第15节 function_table_emitter.h 函数表发射
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Emitters/function_table_emitter.h	341888-341915	26	593
FINDING	341902-341911	ps2xRecomp/include/ps2recomp/Emitters/function_table_emitter.h	FunctionTableEmitter emit(functions, stubs map) 生成重编译函数注册表；stubs 为地址到桩名映射。
ARCLINE	zhz3项目完整技术档案.md	341918-341986	ok	第16节 gif_dma_kick_analyzer.h GIF DMA kick 计划分析
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/gif_dma_kick_analyzer.h	341921-341984	62	2185
FINDING	341941-341980	ps2xRecomp/include/ps2recomp/gif_dma_kick_analyzer.h	ConstantRegisterState 追踪 32 寄存器已知/值并 read/write/invalidate；GifDmaKickPlan 记录 4 路 store 索引/值/捕获表达式/捕获标志、branchIndex/endIndex、是否延迟槽完成；tryBuildGifDmaKickPlan 在指令流+内部目标集合内规划 kick，gifDmaKickCall/emitGifDmaCapture/gifDmaDelaySlotOverride 出码。
ARCLINE	zhz3项目完整技术档案.md	341987-342797	ok	第17节 instructions.h 指令编码枚举与解码宏
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/instructions.h	341990-342795	804	33106
FINDING	342004-342117	ps2xRecomp/include/ps2recomp/instructions.h	GprRegisters 0-31 映射；MipsOpcodes 覆盖 SPECIAL/REGIMM/J/JAL/分支/立即数/COP0-3/ Likely/128位 LQ/SQ/字节半字字加载存储/LL-SC/双字，LQC2=0x36、SQC2=0x3E 为 VU0 四字节加载存储别名。
FINDING	342120-342353	ps2xRecomp/include/ps2recomp/instructions.h	函数域枚举：SPECIAL 算术/移位/HILO/乘除/陷阱/双字；REGIMM 分支链接与 MTSAB/MTSAH；MMI 分组 MMI0/1/2/3 及 PMFHL/PMTHL，各组子功能码 PADDW/PMADDW/PMADDUW 等。
FINDING	342366-342519	ps2xRecomp/include/ps2recomp/instructions.h	COP0 TLBR/TLBWI/TLBWR/TLBP/ERET/EI/DI 与 STATUS/CAUSE/EPC 等寄存器号；COP1 S/W 单精度算术、取整、转换、MIN/MAX 与 16 条 C 条件码。
FINDING	342522-342732	ps2xRecomp/include/ps2recomp/instructions.h	COP2 VU0 Macro：QMFC2/QMTC2/CFC2/CTC2/BC/CO；Special1(逐分量 xyzw/q/i)、Special2(累加器 A、整数转换、ABS、CLIP、NOP、MOVE、MR32、LQ/SQ、DIV/SQRT/RSQRT、随机寄存器)；控制寄存器 STATUS16/MAC17/CLIP18/R20/I21/Q22/TPC26/FBRST28/VPU_STAT29。
FINDING	342759-342790	ps2xRecomp/include/ps2recomp/instructions.h	解码宏：OPCODE/RS/RT/RD/SA/FUNCTION/IMMEDIATE/SIMMEDIATE/TARGET；FPU FT=RT、FS=RD、FD=SA；VU 拆 I/E/M/D/T、DEST 4 位掩码、FSF/FTF 字段、FD/FS/FT/IS/IT/ID 寄存器、IMM5/11/15 及 SIMM11 符号扩展。
ARCLINE	zhz3项目完整技术档案.md	342798-342899	ok	第18节 ps2_recompiler.h 重编译器主类接口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/ps2_recompiler.h	342801-342898	97	4057
FINDING	342821-342893	ps2xRecomp/include/ps2recomp/ps2_recompiler.h	PS2Recompiler 组合 ConfigManager/ElfParser/R5900Decoder/CodeGenerator/Reporter；流程 initialize->recompile->generateOutput->printReport；静态方法 resolveStubTarget(Unknown/Syscall/Stub)、IsCorrectnessCriticalFunctionName、DiscoverAdditionalEntryPoints、ResliceEntryFunctions、CollectInternalEntryTargets、ClampFilenameLength；私有集 skip/stub/stubHandlerBindings/entryHint/correctnessCritical/renames/resumeTargets/bootstrapInfo。
ARCLINE	zhz3项目完整技术档案.md	342901-342965	ok	第19节 r5900_decoder.h R5900 解码接口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/r5900_decoder.h	342905-342964	59	2121
FINDING	342917-342959	ps2xRecomp/include/ps2recomp/r5900_decoder.h	R5900Decoder 提供静态反汇编与 decodeInstruction；判定分支/跳转/调用/返回/MMI/VU/存储/加载/延迟槽；取分支/跳转目标；私有按 R/I/J Type、Special/Regimm/COP0/1/2/MMI0-3/PMFHL 分头解码。
ARCLINE	zhz3项目完整技术档案.md	342967-343069	ok	第20节 recompiler_reporter.h 报告事件与计数器
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/recompiler_reporter.h	342971-343068	97	3640
FINDING	342987-343064	ps2xRecomp/include/ps2recomp/recompiler_reporter.h	Event 含 Severity(Info/Warning/Error)、category、message、functionName、address；Counters 统计发现/处理/重编译/桩/跳过/解码失败/额外入口/未处理指令/间接回退提升/正确性关键回退与失败；互斥锁保护事件与计数，record 系列方法+printSummary。
ARCLINE	zhz3项目完整技术档案.md	343071-343098	ok	第21节 cop0_translator.h
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/cop0_translator.h	343075-343097	22	450
FINDING	343086-343093	ps2xRecomp/include/ps2recomp/Translators/cop0_translator.h	Cop0Translator 持 CodeGenerator 引用，translate(Instruction) 输出 COP0 指令源码。
ARCLINE	zhz3项目完整技术档案.md	343100-343127	ok	第22节 fpu_translator.h
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/fpu_translator.h	343104-343126	22	445
FINDING	343115-343122	ps2xRecomp/include/ps2recomp/Translators/fpu_translator.h	FpuTranslator 持 CodeGenerator 引用，translate 输出 FPU 指令源码。
ARCLINE	zhz3项目完整技术档案.md	343129-343169	ok	第23节 instruction_translator.h 内存读写翻译
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/instruction_translator.h	343133-343168	35	1280
FINDING	343146-343164	ps2xRecomp/include/ps2recomp/Translators/instruction_translator.h	InstructionTranslator.translate(inst, memoryHint)；私有 effectiveMemoryHintFor 归一化提示，translateMemoryRead/translateMemoryWrite 按 width 与地址表达式生成读写源码。
ARCLINE	zhz3项目完整技术档案.md	343171-343198	ok	第24节 mmi_translator.h
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/mmi_translator.h	343175-343197	22	445
FINDING	343186-343193	ps2xRecomp/include/ps2recomp/Translators/mmi_translator.h	MmiTranslator 持 CodeGenerator 引用，translate 输出 MMI 指令源码。
ARCLINE	zhz3项目完整技术档案.md	343200-343227	ok	第25节 regimm_translator.h
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/regimm_translator.h	343204-343226	22	460
FINDING	343215-343222	ps2xRecomp/include/ps2recomp/Translators/regimm_translator.h	RegimmTranslator 持 CodeGenerator 引用，translate 输出 RegImm 指令源码。
ARCLINE	zhz3项目完整技术档案.md	343229-343256	ok	第26节 special_translator.h
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/special_translator.h	343233-343255	22	465
FINDING	343244-343251	ps2xRecomp/include/ps2recomp/Translators/special_translator.h	SpecialTranslator 持 CodeGenerator 引用，translate 输出 SPECIAL 指令源码。
ARCLINE	zhz3项目完整技术档案.md	343258-343285	ok	第27节 vu_translator.h
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/vu_translator.h	343262-343284	22	440
FINDING	343273-343280	ps2xRecomp/include/ps2recomp/Translators/vu_translator.h	VuTranslator 持 CodeGenerator 引用，translate 输出 VU Macro 指令源码。
ARCLINE	zhz3项目完整技术档案.md	343287-343489	ok	第28节 types.h 重编译领域数据结构
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/types.h	343291-343488	197	6238
FINDING	343305-343371	ps2xRecomp/include/ps2recomp/types.h	Instruction 含解码字段(opcode/rs/rt/rd/sa/function/imm/simmediate/target/raw)、类型标志(MMI/VU/分支/跳转/调用/返回/延迟槽/多媒体/存储/加载)、mmiType/mmiFunction/pmfhlVariation/vuFunction、Mmio 地址与反汇编；vectorInfo 记向量/Q/P/MAC/字段掩码，modificationInfo 记 GPR/FPR/VFR/VIR/VIC/内存/控制寄存器修改。
FINDING	343374-343483	ps2xRecomp/include/ps2recomp/types.h	MemoryAccessHint 记已确定地址；Function 含 name/start/end/指令/调用者/被调用者/重编译/桩/跳过标志；Symbol/Section/Relocation/JumpTableEntry/JumpTable/CFGNode/FunctionCall；RecompilerConfig 含输入输出路径、单文件/低内存/线程、syscall/COP0/缓存补丁、跳过函数、补丁表、桩实现、入口提示、mmio 映射与跳转表。
ARCLINE	zhz3项目完整技术档案.md	343491-343809	ok	第29节 code_generator.cpp 生成器实现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/code_generator.cpp	343495-343808	313	10662
FINDING	343530-343587	ps2xRecomp/src/lib/code_generator.cpp	kKeywords 为 C++ 关键字集合；sanitizeIdentifierBody 非字母数字/下划线转下划线、首字符非字母补下划线；isReservedCxxIdentifier 识别双下划线及下划线+大写保留名。
FINDING	343594-343647	ps2xRecomp/src/lib/code_generator.cpp	构造把符号按地址入表；setConfiguredJumpTables/setResumeEntryTargets 把目标地址排序去重；setRenamedFunctions/setBootstrapInfo/setRelocationCallNames/setEmitInstructionComments/setDeferPcStores/setReporter 为纯赋值。
FINDING	343664-343701	ps2xRecomp/src/lib/code_generator.cpp	getFunctionName 先查重命名再查符号；sanitizeFunctionName 把 main 改 ps2_main，关键字/下划线/保留名分别加 ps2_/ps2 前缀。
FINDING	343703-343807	ps2xRecomp/src/lib/code_generator.cpp	handleBranchDelaySlots 委托 ControlFlowEmitter；translate 族方法分别委托 Instruction/Special/Regimm/Cop0/Fpu/Mmi/VuTranslator；collectInternalBranchTargets 委托 ControlFlowAnalyzer；generateFunction 委托 FunctionEmitter；generateFunctionRegistration 委托 FunctionTableEmitter；emitUnhandledInstruction 记未处理指令并生成 throw runtime_error。
ARCLINE	zhz3项目完整技术档案.md	343811-344187	ok	第30节 config_manager.cpp TOML 配置加载/保存
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/config_manager.cpp	343815-344185	370	15846
FINDING	343842-343920	ps2xRecomp/src/lib/config_manager.cpp	loadConfig 用 toml::parse 读 general 表：input/ghidra_output/output、single_file_output/low_memory_mode、output_worker_threads(钳制到 0..2*hardware_concurrency)、patch_syscalls/patch_cop0/patch_cache；stubs/entry_points(含旧键 untracked_stubs)/skip 数组兼容 general 与顶层两种位置，入口提示排序去重。
FINDING	343922-344085	ps2xRecomp/src/lib/config_manager.cpp	patches.instructions 每条含 address/value，字符串按基 0 解析、整数转 0x 十六进制字符串；mmio 表把指令地址映射到 MMIO 地址；jump_tables.table 每条含 address/base_register/entries，entry.index 缺省回退序号，仅有 target 才入表。
FINDING	344099-344183	ps2xRecomp/src/lib/config_manager.cpp	saveConfig 反向写回 general 表、mmio/jump_tables/patches.instructions；地址/目标/MMIO 统一输出 0x 十六进制；解析异常记 error 后 rethrow；保存打开失败抛 runtime_error。
ARCLINE	zhz3项目完整技术档案.md	344188-344624	ok	第31节 control_flow_analyzer.cpp 控制流入口分析
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/control_flow_analyzer.cpp	344192-344623	431	18643
FINDING	344225-344294	ps2xRecomp/src/lib/control_flow_analyzer.cpp	isExecutableAddress 按代码段区间判定；findContainingExternalFunction 在全量函数中找最内层、已重编译、非桩/跳过、非 entry_ 前缀的包含函数；queueExternalEntryTarget 排除自身函数与函数起点后记入 externalEntryPoints。
FINDING	344316-344379	ps2xRecomp/src/lib/control_flow_analyzer.cpp	先收集指令地址；SYSCALL 在 +4 建 resume 入口(无延迟槽)；条件分支偏移 <<2 求目标，函数内记入 entryPoints 并按回边记 loop resume，否则记外部；J/JAL 用 buildAbsoluteJumpTarget 求绝对目标，JAL 在 +8 记 resume 入口。
FINDING	344382-344584	ps2xRecomp/src/lib/control_flow_analyzer.cpp	间接 JR/JALR 反推跳转表：向前找 LW/LWU 加载 jrReg 得 baseReg/偏移，再找 ADDU 得表基/索引寄存器，向上追 LUI 加 ADDIU/ORI 低位得表地址；优先用配置表目标，否则按 SLTIU/SLTI 立即数 numCases(<=1000) 从 rodata 段 memcpy 读目标；表内目标排序去重记入 jumpTableTargets。
FINDING	344588-344617	ps2xRecomp/src/lib/control_flow_analyzer.cpp	任一间接跳转找不到表即 needsIndirectFallback：记 indirectFallbackPromotion，并把函数内全部指令地址同时加入 entryPoints 与 indirectFallbackEntryPoints，保留标签与运行时注册而不发本地 switch。
ARCLINE	zhz3项目完整技术档案.md	344626-345212	ok	第32节 control_flow_emitter.cpp 分支/跳转发射实现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/control_flow_emitter.cpp	344630-345211	581	21025
FINDING	344675-344727	ps2xRecomp/src/lib/control_flow_emitter.cpp	hasRealDelaySlot 判定 override 或非 guest NOP；isCallLikeEdge 为 JAL/JALR；isInternalTarget 查 entryPoints；isLikelyBranch 覆盖 BEQL/BNEL/BLEZL/BGTZL、Regimm 链接 Likely、COP1/COP2 BCFL/BCTL；resolvedLocalIndirectTargets 从 jumpTableTargets 取排序去重目标。
FINDING	344757-344815	ps2xRecomp/src/lib/control_flow_emitter.cpp	emitDelaySlot 先写 pc/in_delay_slot/branch_pc，逐行插入延迟槽源码后清 in_delay_slot；emitResumeFromDelaySlotEntry 对 delayPc 内部目标出 if 块并跳到 fallthrough；emitInternalTarget 回边(目标<=源 PC)在非调用边上插 eeCheckpointDue 检查。
FINDING	344817-344951	ps2xRecomp/src/lib/control_flow_emitter.cpp	emitRuntimeBranchDispatch 调 runtime->dispatchGuestBranch(rdram,ctx,target,sourcePc,returnPc,GuestBranchKind,debugName)；静态跳转先写延迟槽，内部目标 goto 标签，否则依次试重定位调用、直接函数跳转、外部跳转分发；JR  返回在 STRICT_RETURN_DIAGNOSTICS 下走 dispatch Return，否则直接写 pc 返回。
FINDING	345024-345162	ps2xRecomp/src/lib/control_flow_emitter.cpp	conditionalBranchExpression 按 BEQ/BNE/BLEZ/BGTZ/Regimm BLTZ/BGEZ/COP1 fcr31 位/COP2 vu0_status 位生成比较表达式；条件分支出 branch_taken 变量，链接指令(BLTZAL/BGEZAL 无条件、BLTZALL/BGEZALL 条件)写 ；Likely 与普通分支分别组织 taken 块，内部目标 goto、外部目标写 pc 后 return。
FINDING	345183-345209	ps2xRecomp/src/lib/control_flow_emitter.cpp	emit 先发射延迟槽恢复入口、写 branchPc，按 J/JAL->emitStaticJump、JR/JALR->emitRegisterJump、isBranch->emitConditionalBranch、其余->emitFallbackInstruction，最后按需补 fallthrough 标签并写最终 fallthroughPc。
ARCLINE	zhz3项目完整技术档案.md	345214-345386	ok	第33节 cop0_translator.cpp COP0 指令翻译实现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/cop0_translator.cpp	345218-345385	167	8771
FINDING	345245-345294	ps2xRecomp/src/lib/cop0_translator.cpp	COP0_MF 按 rd 把 cop0_index/random/entrylo0/entrylo1/context/pagemask/wired/badvaddr/count/entryhi/compare/status/cause/epc/prid/config/badpaddr/debug/perf/taglo/taghi/errorepc 经 SET_GPR_S32 读出；未实现寄存器写 0 并注释。
FINDING	345295-345344	ps2xRecomp/src/lib/cop0_translator.cpp	COP0_MT 写回各寄存器并按字段掩码：INDEX&0x3F、ENTRYLO&0x3FFFFFFF、CONTEXT 保留高 9 位、PAGEMASK&0x01FFE000、WIRED&0x3F 并把 random 置 47、ENTRYHI&0xC00000FF、STATUS&0xFF57FFFF、CAUSE 只写 0x300、CONFIG 只写低 3 位；RANDOM/BADVADDR/PRID/BADPADDR 只读被忽略。
FINDING	345347-345381	ps2xRecomp/src/lib/cop0_translator.cpp	COP0_CO：TLBR/TLBWI/TLBWR/TLBP 调 runtime->handleTLBx；ERET 按 ERL 位(bit2)取 errorepc 或按 EXL 位(bit1)取 epc 并清对应位，再 clearLLBit 后 return；EI/DI 置清 Status IE 位(0x10000)；未识别 CO-OP/格式交 emitUnhandledInstruction。
PARTIAL	elf_parser.cpp	345388	本 shard 边界止于 345388；elf_parser.cpp 源码头行在边界处，正文未在本片读取，归属下一分片。
SUMMARY	unit_43	已读 14510 行 / 640382 字节	33 个源码节已记录	未读完 1 项(elf_parser.cpp 正文，分片边界止于 345388)	2026-12-20

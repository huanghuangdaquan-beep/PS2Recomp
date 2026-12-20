START	unit_44	2026-12-20 18:43:56
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	345389-347996	ok	elf_parser.cpp 完整源码：ELF 段/符号/重定位解析、DWARF 函数提取、剥离 ELF 的函数起点启发式扫描
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/elf_parser.cpp	345389-347996	解析 PS2 MIPS ELF：段/符号表/重定位加载，libdwarf 提取 subprogram，无 DWARF 时用 JAL 目标、LUI+地址物化、.ctors/.init_array 指针表、相邻 jr-ra 叶子 thunk 等启发式补函数起点；支持加载 Ghidra 函数映射表覆盖
FINDING	函数识别会跳过 .vutext/.vutext.* 与 .DVP.overlay/.DVP.overlay.* 段（VU/DVP 微程序非 EE R5900 ISA），保留字节但不纳入 EE 函数发现与重编译	zhz3项目完整技术档案.md 347087-347094 elf_parser.cpp
FINDING	剥离 ELF 函数起点探测窗口：标准 8 条指令、延迟序言（LUI 常量块后再分配栈帧）12 条；回调/叶子 thunk 允许 jr $ra 或直接 j；强地址证据下可做可达返回 CFG 遍历，安全预算 4096 条指令防循环	zhz3项目完整技术档案.md 345912-345918、346242 elf_parser.cpp
FINDING	代码地址物化跟踪：LUI 高位后经 ADDIU/DADDIU/ORI 补全，或从初始化数据槽 LW/LWU 间接加载；延迟槽内完成的地址按 a0-a3 参数寄存器判定为回调；s0-s7/fp/gp 等被调用方保留寄存器跨调用存活	zhz3项目完整技术档案.md 346335-346349、346475-346540 elf_parser.cpp
FINDING	数据指针表识别：.ctors/.dtors/.init_array/.fini_array 为专用段；32 字节内有保守形状邻居即聚簇；另识别类描述符（名字指针+普通方法+两个保留字 0+0+长叶子方法）与指针/小 ID 交替形态	zhz3项目完整技术档案.md 346795-346948 elf_parser.cpp
FINDING	解析先校验 EM_MIPS 机器类型；无段头时把 PT_LOAD 段合成 Section（含 memSize>fileSize 的 BSS 段）；支持加载外部 Ghidra map CSV（name,start,end,size）并按可执行段夹紧函数范围	zhz3项目完整技术档案.md 347685-347745、347507-347669 elf_parser.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	347997-348151	ok	fpu_translator.cpp：COP1 FPU 指令到 C 代码片段的翻译
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/fpu_translator.cpp	347997-348151	按 COP1 格式（MF/MT/CF/CT/BC/S/W）翻译 EE 浮点指令，生成经 FPU_* 内联帮助函数操作 ctx->f[] 与 fcr31 的 C 片段；除法置 DZ 标志，比较置 fcr31 的 C 标志位，未实现指令走 emitUnhandledInstruction
FINDING	FPU 浮点比较结果写入 fcr31 的 0x800000 位（C 标志）；除零检测置 0x100000（DZ 标志）；CTC1 写 FCR31 时掩码 0x0183FFFF；FCR31 为状态/控制寄存器，FCR0 为实现寄存器返回 0	zhz3项目完整技术档案.md 348034-348040、348057、348101 fpu_translator.cpp
FINDING	EE FPU 无 Inf/NaN：x/0 按符号给出 ±max（见 ps2_fdiv）；SQRT.S 对 ft 开根（fs 编码为 0）；RSQRT.S 计算 fs/sqrt(ft)；另有 ADDA/SUBA/MULA 写入累加器 FPU_SET_ACC 及 MADD/MSUB/MADDA/MSUBA 乘加乘减	zhz3项目完整技术档案.md 348056-348095 fpu_translator.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	348152-348543	ok	function_emitter.cpp：函数级 C 代码发射主循环
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/function_emitter.cpp	348152-348543	把 Function 与指令列表发射为 void func(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) 的 C 函数：收集内部分支/恢复入口标签、处理延迟槽、GIF DMA kick 计划捕获、按常量寄存器状态解析内存访问提示，并实现纯 ALU 指令的 PC 写回延迟优化
FINDING	PC 写回延迟（patch-08 风格）：仅对严格白名单内、单行 SET_GPR_*、无异常/调用/内存/分支 token 的纯寄存器 ALU 指令跳过 ctx->pc 写回；ADD/SUB/DADD/DSUB 因整数溢出异常被排除，未知操作码一律保守保留经典 PC 存储	zhz3项目完整技术档案.md 348183-348312 function_emitter.cpp
FINDING	函数恢复入口用 switch(ctx->pc) 按 case 跳转到 label_<地址>；内部分支目标处清空常量寄存器状态；末条非控制流指令落地后发布 ctx->pc = function.end 防止 EE dispatcher 重入；可经 PS2_FUNCTION_LOG_TRACKER 宏插入 PS_LOG_ENTRY	zhz3项目完整技术档案.md 348377-348387、348530-348535 function_emitter.cpp
FINDING	带延迟槽指令若解码缺失延迟槽，合成 SPECIAL_SLL 空操作延迟槽；GIF DMA kick 可在延迟槽内完成（gifDmaKickPlan.completesInDelaySlot），走 handleBranchDelaySlots 并允许覆盖延迟槽发射	zhz3项目完整技术档案.md 348173-348181、348420-348457 function_emitter.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	348544-348726	ok	function_table_emitter.cpp：函数地址→函数指针注册表发射
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/function_table_emitter.cpp	348544-348726	把已编译/stub/跳过/系统调用函数按地址分四类汇总，校验 4 字节对齐，排序后生成 g_ps2RecompiledFunctionTable 指针表与 base/end/slotCount 常量，用静态初始化器在构造期逐槽登记；含 bootstrap 入口与恢复入口归属
FINDING	函数表分四类：普通已重编译、stub（resolveStubTarget 判 Syscall 则归入系统调用类）、library（isSkipped）；同一地址去重；未编译且非 stub/skip 的函数不进表	zhz3项目完整技术档案.md 348602-348634 function_table_emitter.cpp
FINDING	表槽位由 (address-tableBase)>>2 计算；tableBase 对齐到 4 字节，tableEnd 含末槽 +4；表数组空时保底 1 槽；对齐错误会经 reporter 报错并抛 runtime_error	zhz3项目完整技术档案.md 348583-348594、348685-348705 function_table_emitter.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	348727-349107	ok	gif_dma_kick_analyzer.cpp：常量寄存器跟踪与 GIF DMA kick 指令链识别
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/gif_dma_kick_analyzer.cpp	348727-349107	维护 ConstantRegisterState 已知常量寄存器状态，解析直接内存访问地址提示；扫描最多 32 条指令匹配依次写 D_PCR/D_STAT/GIF TADR/GIF CHCR 四个 MMIO 目标的 SW 链，常量值内联、非常量寄存器先捕获到临时变量，最后调用 runtime->kickGifDmaChainFromMMIO；支持最后一个 store 在 jr $ra 延迟槽内完成
FINDING	GIF DMA kick 目标固定四个 MMIO 地址：0x1000E020 D_PCR、0x1000E010 D_STAT、0x1000A030 GIF TADR、0x1000A000 GIF CHCR；链中遇到内部分支目标、延迟槽/分支/跳转/控制寄存器修改即放弃匹配	zhz3项目完整技术档案.md 349031-349037、349096 gif_dma_kick_analyzer.cpp
FINDING	常量寄存器跟踪覆盖 LUI/ORI/ADDIU/ANDI/XORI 与 SPECIAL 的 ADDU/DADDU/OR；加载类（LB/LH/LW/LQ/LD/LL/SC 等）失效目的寄存器；若指令修改 GPR 或控制寄存器则整体清空；$zero 恒为已知 0	zhz3项目完整技术档案.md 348812-348817、348908-348985 gif_dma_kick_analyzer.cpp
FINDING	kick 调用签名 kickGifDmaChainFromMMIO(rdram, ctx, v0, v1, v2, v3) 传四个槽值；延迟槽内完成时 emitGifDmaCapture/gifDmaDelaySlotOverride 先生成临时捕获再发 kick；槽位临时名格式 gifDmaKickValue_<地址>_<槽>	zhz3项目完整技术档案.md 348988-349023 gif_dma_kick_analyzer.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	349108-349473	ok	instruction_translator.cpp：普通 EE 指令到 C 片段翻译（ALU/访存/对齐/LL-SC）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/instruction_translator.cpp	349108-349473	按操作码翻译 ADDI(U)/SLTI(U)/ANDI/ORI/XORI/LUI、各类加载存储（含 LWL/LWR/LDL/LDR/SWL/SWR/SDL/SDR 未对齐合并）、LWC1/SWC1、LDC2/SDC2、DADDI(U)、LL/SC 与 CACHE/PREF；MMIO 或 Ps2IsSpecialAddress 地址走 runtime->Load/Store，普通内存走 FAST_READ/FAST_WRITE 并打点 ps2TraceGuestWrite
FINDING	内存访问分三档：已知常量地址且非 MMIO/特殊地址→FAST_READn/FAST_WRITEn（写时先 ps2TraceGuestWrite 打点）；MMIO 或特殊地址→runtime->Loadn/Storen(rdram,ctx,addr)；未知地址→READn/WRITEn 宏；128 位写拆 lo/hi 两个 uint64 经 PS2_EXTRACT_EPI64 提取	zhz3项目完整技术档案.md 349153-349232 instruction_translator.cpp
FINDING	ADDI/DADDI 溢出检测：ADD32_OV 后若 ov 调 runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW)；DADDI 用 (src^imm)>=0 且 (src^res)<0 判溢出；ADDIU/ADDU 类无溢出；LL 置 ctx->llbit=1、lladdr，SC 比对 lladdr 成功才写并回写 1，失败回写 0 后清 llbit	zhz3项目完整技术档案.md 349265-349273、349328-349336、349451-349464 instruction_translator.cpp
FINDING	LWL/LWR/LDL/LDR/SWL/SWR/SDL/SDR 在 C 内按对齐地址+字节偏移做位掩码合并；LWR 偏移 0 时把 32 位结果符号扩展进 64 位目标；CACHE/PREF 直接忽略；J/JAL/BEQ/BNE 等分支跳转交 branch 逻辑处理，本函数只生成注释	zhz3项目完整技术档案.md 349355-349446、349341-349353 instruction_translator.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	349474-349526	ok	jump_table_switch_emitter.cpp：跳转表 switch 发射
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/jump_table_switch_emitter.cpp	349474-349526	按跳转表项 (index,target) 生成 switch(GPR_U32(ctx, rs)) 结构：每个 case 调用目标函数 func(rdram,ctx,runtime) 后 return；无登记名时用 func_<地址>；default 兜底直接 return
FINDING	跳转表目标调用参数为 (rdram, ctx, runtime)，与函数签名一致；目标函数名优先 getFunctionName 登记名，否则回退 func_<hex地址>；switch 索引寄存器取自指令 rs	zhz3项目完整技术档案.md 349493-349509 jump_table_switch_emitter.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	349527-350141	ok	mmi_translation_helpers.cpp：EE MMI0/1/2/3 及 PMFHL/PMTHL 等 SIMD 指令翻译帮助函数
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/mmi_translation_helpers.cpp	349527-350141	按 MMI0/1/2/3 子功能把 R5900 并行整数指令翻译为 SSE2 内联汇编（PS2_P* 帮助函数或 _mm_*），乘加/乘减类累加进 ctx->hi/lo 并回写 64 位结果；含 PEXT5/PPAC5、PMADDW/PMULTW/PMADDH/PHMADH、PDIVW/PDIVUW/PDIVBW、PEXEH/PEXCW/PREVH/PCPYH/PROT3W、QFSRV 等专属实现
FINDING	HI/LO 累加器有两组：标准 ctx->hi/lo 与 ctx->hi1/lo1；PMFHL 的 LW/UW/SLW/LH/SH 形态把四组 hi/lo 打包进 128 位，PMTHL_LW 则用 _mm_extract_epi32 从向量拆回四个 32 位符号扩展进 lo/hi/lo1/hi1	zhz3项目完整技术档案.md 349755-349786 mmi_translation_helpers.cpp
FINDING	乘加指令用 _mm_mul_epu32（字）或 _mm_madd_epi16（半字相邻对）/ _mm_mullo_epi16（水平对半）计算，四项乘积累加进 Ps2HiLoToU64(hi,lo)；PMADDW/PMSUBW/PMULTW/PMADDUW 累加进 HI-LO，PMULTH 结果直接求和；PMULTUW 的 HI/LO 仅取第一个乘积	zhz3项目完整技术档案.md 349834-349876、350059-350069 mmi_translation_helpers.cpp
FINDING	除法语义：PDIVW 只除 rs[0]/rt[0]，除零 lo=符号±1、hi=rs0；INT32_MIN/-1 特殊保护；PDIVUW 除零 lo=0xFFFFFFFF、hi=rs0；PDIVBW 把四个字存到对齐 int32 数组逐字除；QFSRV 移位量取 ctx->sa & 0x7F	zhz3项目完整技术档案.md 349894-349903、350017-350080、350128-350135 mmi_translation_helpers.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	350142-350287	ok	mmi_translator.cpp：MMI 主翻译分发（HI/LO1、乘除乘加、立即移位、PLZCW）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/mmi_translator.cpp	350142-350287	按 MMI 子功能分发：MFHI1/MTHI1/MFLO1/MTLO1 操作第二组 hi1/lo1；MULT1/MULTU1/DIV1/DIVU1 结果入 hi1/lo1；MADD/MADDU/MSUB/MSUBU 累加进标准 hi/lo，MADD1 类累加进 hi1/lo1；PLZCW 按 ps2_plzcw32 对 32 位位计数；PSLLH/PSRLH/PSRAH/PSLLW/PSRLW/PSRAW 做立即移位；MMI0-3/PMFHL/PMTHL 转交对应帮助函数
FINDING	MMI 乘除用 Ps2SignExt32ToU64 把 32 位结果符号扩展进 64 位 HI/LO；DIV1 除零 lo1=符号 1 或 -1(0xFFFFFFFFFFFFFFFF)、hi1=dividend；INT32_MIN/-1 特殊保护；DIVU1 除零 lo1=0xFFFFFFFFFFFFFFFF；rd=$zero 时不回写目标寄存器	zhz3项目完整技术档案.md 350181-350208 mmi_translator.cpp
FINDING	PLZCW 把 64 位拆高低 32 位分别 ps2_plzcw32 前导零计数后拼回；向量移位（半字/字）直接用 _mm_slli_epi16/_mm_srli_epi32/_mm_srai_epi16 等 SSE2 内联，移位量取自 sa 字段	zhz3项目完整技术档案.md 350245-350266 mmi_translator.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	350288-352760	ok	ps2_recompiler.cpp：重编译器主控（配置解析/函数分类/解码/入口发现/并行输出/桩与头文件生成）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/ps2_recompiler.cpp	350288-352760	主控流程：加载配置与 ELF（含 Ghidra map、BSS 区间、_gp），把函数分为 stub/skip/syscall/普通，按地址解码指令（应用配置 patch、标注 MMIO），多轮发现外部/恢复入口点并切片，生成函数体、桩函数、函数表注册与函数/桩头文件；支持单文件或逐文件输出、多 worker 并行发射
FINDING	正确性关键函数：.ctors/.init_array/.preinit_array 中的指针及 __ct__/__sinit_/_GLOBAL__sub_I_/GLOBAL__sub_I_/__static_initialization_and_destruction_0/__do_global_ctors 前缀函数；这类函数被 stub/skip 覆盖时回退重编译原始 guest 函数，解码失败计入 correctnessCriticalFailureCount	zhz3项目完整技术档案.md 352536-352559、352570-352591 ps2_recompiler.cpp
FINDING	配置 patch 按类别分类：SYSCALL/SPECIAL_SYSCALL→Syscall、COP0→Cop0、CACHE→Cache；是否套用受 config.patchSyscalls/patchCop0/patchCache 开关控制；patch 值解析失败保留原指令并告警	zhz3项目完整技术档案.md 350417-350448、352441-352466 ps2_recompiler.cpp
FINDING	入口点发现：第一轮喂 seed 地址，之后从各函数分析出的 external/resume entry 入队；目标落在已解码函数内则切片到下一个边界起点（jr-ra 叶子 thunk 截到 +8）；未覆盖的配置入口用 decodeExternalFunction 独立解码；entry_* 名称标签嵌套在真实函数内的视为合成包装，独立者需自己的恢复点	zhz3项目完整技术档案.md 350578-350893、352197-352383 ps2_recompiler.cpp
FINDING	输出并行度：低内存模式或 outputWorkerThreads=0 时取 hardware_concurrency-1（不足 2 取 1）；单文件合并输出用 mutex+condition_variable 工作队列，maxBufferedOutput=max(workers*2,workers+1) 限流，按原始 index 顺序 flush；逐文件输出同样并行写盘；生成 register_functions.cpp 与 ps2_recompiled_stubs.h/ps2_recompiled_functions.h	zhz3项目完整技术档案.md 350378-350392、351625-351635、352069-352151 ps2_recompiler.cpp
FINDING	函数名清洗：保留 alnum/_，其余转 _；main→ps2_main；C++ 关键字/保留标识（双下划线开头、下划线+大写）加 ps2_ 前缀；文件名非法字符替换为 _，文件名超 100 字符时保留 _0x 地址后缀裁剪前缀；PC 写回延迟由环境变量 PS2X_CODEGEN_PC_DEFER=1 开启	zhz3项目完整技术档案.md 352609-352708、351319-351325 ps2_recompiler.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	352761-353833	ok	r5900_decoder.cpp：R5900 指令解码与语义分类（rabbitizer 封装）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/r5900_decoder.cpp	352761-353833	基于 rabbitizer 解码 R5900 指令：提取 opcode/rs/rt/rd/sa/function/imm/target，标注分支/跳转/调用/返回/延迟槽/加载/存储/MMI/VU/多媒体；按 SPECIAL/REGIMM/MMI/COP0/COP1/COP2/PMFHL 细分修改的 GPR/FPR/VFR/VIR/VIC/控制寄存器；计算分支偏移与 J/JAL 目标地址
FINDING	解码用 RabbitizerInstructionR5900_init/processUniqueId，descriptor 判定 isBranch/isJump/isFunctionCall/isReturn/hasDelaySlot/doesLoad/doesStore/modifiesRs/Rt/Rd/Fs/Ft/Fd/doesLink/isTrap/modifiesHI/LO；eret 被视为返回且无延迟槽；LL/LLD 置加载+控制修改，SC/SCD 置存储+控制修改	zhz3项目完整技术档案.md 352865-352943 r5900_decoder.cpp
FINDING	VU COP2 macro 按 function&0x3F 分 special1（<0x3C）与 special2（≥0x3C）；vectorField 取 raw 位 21-24，VDIV/VSQRT/VRSQRT 等解析 L/M 分量选择器；按指令区分读写 VF/VI/VIC/Q/P/R/MAC/Clip；VIADD~VIOR/VIADDI 等整数操作只改 VIR 不改 VFR	zhz3项目完整技术档案.md 353630-353716 r5900_decoder.cpp
FINDING	分支目标 = address+4+(simmediate<<2)；J/JAL 目标 = (PC+4)&0xF0000000 | (target<<2)；JR/JALR 目标在寄存器内，静态不可判定返回 0；REGIMM 的 BLTZAL/BGEZAL 类既分支又链接并写 $ra；MTSAB/MTSAH 标为多媒体+SA 控制修改	zhz3项目完整技术档案.md 353794-353827、353178-353205 r5900_decoder.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	353834-354083	ok	recompiler_reporter.cpp：线程安全的编译进度/错误/计数报告器
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/recompiler_reporter.cpp	353834-354083	RecompilerReporter：互斥锁保护的事件列表与计数器；记录函数发现/处理/重编译/桩/跳过/解码失败/附加入口点/生成函数/正确性关键回退与失败/间接回退提升/未处理指令；输出分级 summary 与逐条事件（类别/函数名/地址/消息）
FINDING	计数器含 indirectFallbackPromotions 与 indirectFallbackEntries（未解析 JR/JALR 提升的回退入口数）；未处理指令记为 Error 级别 category=unhandled-instruction，消息带 raw=0x 指令码；hasErrors/hasWarnings 扫描事件级别判断是否有告警	zhz3项目完整技术档案.md 353965-353997、354004-354014 recompiler_reporter.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	354084-354276	ok	regimm_translator.cpp：REGIMM 分支/陷阱/MTSAB-MTSAH 翻译；区间内同时续读 special_translator.cpp 前段
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/regimm_translator.cpp	354084-354145	REGIMM 按 rt 分发：BLTZ/BGEZ/BLTZL/BGEZL/BLTZAL/BGEZAL/BLTZALL/BGEZALL 分支交分支逻辑（目标=地址+4+符号偏移<<2）；MTSAB/MTSAH 写入 ctx->sa（异或立即数后掩码移位）；TGEI/TGEIU/TLTI/TLTIU/TEQI/TNEI 比较命中调 runtime->handleTrap；未识别走 emitUnhandledInstruction
FINDING	MTSAB：sa=((rs ^ imm)&0xF)<<3；MTSAH：sa=((rs ^ imm)&0x7)<<4；陷阱比较分有符号 GPR_S64 与无符号 GPR_U64 两套；分支目标用 int16 符号扩展偏移再左移 2 字节	zhz3项目完整技术档案.md 354123-354138 regimm_translator.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	354147-354334	ok	special_translator.cpp：SPECIAL 子功能翻译（移位/跳转/HI-LO/乘除/加减/逻辑/比较/移动/64 位/陷阱）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/special_translator.cpp	354147-354334	按 special function 生成 C 片段：SLL/SRL/SRA 及可变移位、JR/JALR 交分支逻辑、SYSCALL 置 PC=addr+4 后调 handleSyscall(含 20 位 code)、BREAK/SYNC、MFHI/MTHI/MFLO/MTLO、MULT/MULTU/DIV/DIVU 写 HI/LO、ADD/SUB 溢出异常、ADDU/SUBU、AND/OR/XOR/NOR、SLT/SLTU、MOVZ/MOVN、MFSA/MTSA、DADD/DADDU/DSUB/DSUBU 与 64 位移位、TGE/U/TLT/U/TEQ/TNE 陷阱
FINDING	SYSCALL 系统调用号取 (raw>>6)&0xFFFFF；DIV 除零 lo=符号 1 或 -1、hi=dividend，INT32_MIN/-1 特殊保护；DIVU 除零 lo=0xFFFFFFFFFFFFFFFF、hi=dividend；MULT/MULTU 在 R5900 上 rd≠0 时同时回写 32 位乘积到 rd；DADD 溢出判 (a^b)>=0 且 (a^r)<0，DSUB 判 (a^b)<0 且 (a^r)<0	zhz3项目完整技术档案.md 354194-354237、354282-354301 special_translator.cpp
FINDING	64 位可变移位掩码 0x3F，32 位可变移位掩码 0x1F；DSLL32/DSRL32/DSRA32 移位量为 32+sa；MFSA 读 ctx->sa 到 rd，MTSA 写 sa 且掩码 0x7F；NOP 判定 rd=rt=sa=0 的 SLL；MOVZ 在 rt=0 时复制 rs 到 rd，MOVN 在 rt≠0 时复制	zhz3项目完整技术档案.md 354174-354179、354274-354281、354304-354321 special_translator.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	354335-354547	ok	区间实际为 vu_translation_helpers.cpp 开头（spec 标注 translator_factory.cpp，按档案头实际路径记录）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/vu_translation_helpers.cpp	354342-354547	VU0 向量浮点/整数指令翻译帮助：VADD/VSUB/VMUL 及 field 变体（shuffle 指定分量）、VDIV/VSQRT/VRSQRT 结果入 Q 寄存器、VMTIR/VMFIR 浮点↔VI 转换、VILWR/VISWR 访 VI 地址空间、VIADD/VSUB/VIADDI/VIAND/VIOR、VCALLMS/VCALLMSR 调微程序、VRNEXT LFSR 伪随机
FINDING	VU 访存地址固定 0x11004000 基址，vi 索引<<2 后掩码 0xFFC；VCALLMS 立即索引取 (raw>>6)&0x1FF（9 位），字节地址=索引<<3，调 runtime->executeVU0Microprogram；VCALLMSR 索引来自 rd 号 VI 寄存器，调 runtime->vu0StartMicroProgram；VIADDI imm5 由 sa 高 5 位符号扩展	zhz3项目完整技术档案.md 354463-354475、354503-354531 vu_translation_helpers.cpp
FINDING	VDIV/VSQRT/VRSQRT 经 ps2x_vu0_div/sqrt/rsqrt 计算并写入 ctx->vu0_q；分量选择 fsf/ftf 来自 vectorInfo；字段掩码 dest_mask 按 vectorField 4 位生成 _mm_set_epi32 的 -1/0，blendv 回写 VF；VRNEXT 用 ps2x_vu0_rnext(ctx) 23 位 LFSR 填满向量	zhz3项目完整技术档案.md 354417-354442、354533-354539 vu_translation_helpers.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	354548-354820	ok	vu_translation_helpers.cpp 中段：乘加/乘减/最小最大/OPMSUB 等 VU 浮点变体
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/vu_translation_helpers.cpp	354548-354820	VMADD/VMSUB/VMIN/MAX 及 Field、q、i 变体：乘加=acc+vmul(fs,ft/q/i)，乘减=acc-vmul；MINI/MAXi 用 _mm_min_ps/_mm_max_ps；VOPMSUB 先把 fs 重排为 yzx、ft 重排为 zxy 再乘减；全部按 dest_mask blendv 回写 VF
FINDING	VU 累加器为 ctx->vu0_acc；Q 系数为 ctx->vu0_q、I 系数为 ctx->vu0_i；VMADDq/VMADD i/VMULq/VMULi/VADDq/VADDi/MAXi/MINIi 用 _mm_set1_ps 广播系数；VOPMSUB 两次 shuffle：fs 取 _MM_SHUFFLE(3,0,2,1)、ft 取 _MM_SHUFFLE(3,1,0,2) 实现交叉乘减	zhz3项目完整技术档案.md 354552-354579、354636-354720、354737-354753 vu_translation_helpers.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	354821-355237	ok	vu_translation_helpers.cpp 后段：累加器型 VADDA/VSUBA/VMADDA/VMSUBA/VMULA/VOPMULA、整数浮点转换、向量负载存储、R 寄存器
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/vu_translation_helpers.cpp	354821-355237	累加器变体把结果写入 ctx->vu0_acc（而非 VF）；VITOF 整数转浮点并乘 scale(1/2^shift)，VFTOI 浮点转整数（cvttps_epi32 + 符号修正）；VLQI/VSLQI/VLQD/VSLQD 按 vi 索引顺序/逆序读写 128 位并更新 vi；VRGET 读 R 寄存器、VRINIT 用浮点种子初始化 R、VRXOR R 与 fs 异或
FINDING	累加器掩码用 codegen::vuMaskExpr(dest_mask) 生成表达式；VITOF/VFTOI scale：shift=0 为 1.0，否则 1/2^shift（VITOF）或 2^shift（VFTOI）；向量负载存储基址 0x11004000，地址=基址+((vi&0xFF)<<4)，vi 增量/减量掩码 0x3FF；VSQI/VSQD 指针字段在 rt（ft），源 VF 在 fs	zhz3项目完整技术档案.md 355076-355109、355111-355204 vu_translation_helpers.cpp
FINDING	R 寄存器伪随机：VRINIT R=0x3F800000|(fs&0x7FFFFF)；VRXOR R=0x3F800000|((R^fs)&0x7FFFFF)；VRGET 经 ps2x_vu0_rget(ctx) 广播；VFTOI 浮点≥2^31 时用 XOR 修正符号位（注释 FIX-M2）	zhz3项目完整技术档案.md 355100-355104、355206-355237 vu_translation_helpers.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355238-355376	ok	vu_translator.cpp 前段：COP2 寄存器/控制寄存器传输与 macro 分发入口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/vu_translator.cpp	355245-355376	按 COP2 format 分发：QMFC2/CFC2 把 VF/VI/控制寄存器读到 GPR，QMTC2/CTC2 写回；控制寄存器含 STATUS/MAC/CLIP/R/I/Q/TPC/CMSAR0/FBRST/VPU_STAT/CMSAR1；BC2 交分支逻辑；CO 格式按 function&0x3F 分 special1/special2 表进一步翻译
FINDING	CFC2 读 VI0-15 用 rd<16；CLIP 寄存器读掩码 0x00FFFFFF；TPC 读出后 >>3（字节地址转指令索引）；CTC2 写 VI0 被忽略；MAC/TPC/VPU_STAT 为只读，写回忽略；FBRST 写掩码 0x00000C0C；R 寄存器读写用 _mm_set1_epi32 广播	zhz3项目完整技术档案.md 355279-355326、355330-355349 vu_translator.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355377-355642	ok	vu_translator.cpp 后段：special1/special2 VU macro 到帮助函数的完整分发表
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/vu_translator.cpp	355377-355642	special2（function≥0x3C）按 VADDA/VSUBA/VMADDA/VMSUBA/VMULA 的 field 与 q/i 变体、VITOF/VFTOI 移位 0/4/12/15、VLQI/VSQI/VLQD/VSQD、VDIV/VSQRT/VRSQRT、VABS/VMOVE/VMR32/VCLIPw/VNOP/VR 系列分发到 CodeGenerator 帮助；special1（<0x3C）分发 VADD/SUB/MUL 及 field、q/i、VMADD/VMSUB/MAX/MIN/OPMSUB 与 VI 系列、VCALLMS/R；未识别走 emitUnhandledInstruction
FINDING	VABS 清符号位（与 0x7FFFFFFF）；VMOVE blendv 复制 rd→rt；VMR32 shuffle _MM_SHUFFLE(0,3,2,1) 反转字节序；VCLIPw 比较 fs>ft、fs<-ft，按 x/y/z 生成 6 位 clip 标志并左移 6 位拼入 clip_flags（掩码 0xFFFFFF）；VWAITQ 注释说明 Q 在本运行时已解析	zhz3项目完整技术档案.md 355476-355532、355466-355467 vu_translator.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355643-356376	ok	ps2xRecomp runner main.cpp + ps2xAnalyzer 头文件与 analysis_passes.cpp 前段
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/runner/main.cpp	355652-355710	命令行入口：接收 config.toml 路径，依次 initialize()/recompile()/generateOutput()，失败打印报告并返回 1，异常捕获返回 1
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/analysis_passes.h	355714-355752	声明 AnalysisPasses 静态分析：硬件 IO 信号、大而复杂 MMI 信号、自修改信号、跳转表检测、递归函数发现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/elf_analysis_context.h	355754-355792	ElfAnalysisContext：函数/符号/段/重定位列表、函数起点索引、指令缓存、findFunction/findFunctionContaining 查找
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/elf_analyzer.h	355794-355953	ElfAnalyzer 类声明：ELF 加载、分析、导出 toml、导入 Ghidra map；私有成员含库/未跟踪桩/强制重编译/SCE SDK 名集合、CFG、跳转表、调用图、补丁、MMIO 映射；私有方法覆盖解码/分类/数据用途/补丁/控制流/跳转表/性能/签名等分析阶段
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/function_classifier.h	355955-355991	FunctionClassifier：已知库函数名集合 + SCE SDK 名指针；判定库函数/运行时处理器/可靠符号名/PS2 API 前缀
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/sce_symbol_scanner.h	355993-356037	SceSymbolScanner：加载 SCE 符号数据库，扫描段得到 SceSymbolMatch（地址/大小/名/库/hash/variantHash），PIMPL 封装
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/toml_generator.h	356039-356083	TomlGenerator：输入 ELF 路径/分析上下文/库函数/桩/MMIO/跳转表/补丁/性能关键原因，生成 toml 配置；路径反斜杠转义
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/analysis_passes.cpp	356085-356376	分析实现：硬件 IO 信号按 LUI 高位落在 0x10000000-0x14000000 或 0x1F800000-0x1F900000 判定；大 MMI 信号要求函数长度超阈值且含 MMI0-3；自修改信号判定 SW/SH/SB/SQ 目标落在代码段；跳转表检测从 SLTIU+BNE/BEQ 起，后随 LW/LD 再 JR 同一寄存器，LUI 提供基址，校验有效代码目标比例
FINDING	跳转表校验：无段时 totalRead≥2；有段时 validCodeTargets≥2 且 totalRead≥2 且 validCodeTargets*2≥totalRead；LD 双字条目在 w0/w1 中挑看起来像代码目标者；条目数 0 或 ≥1000 视为非法	zhz3项目完整技术档案.md 356306-356316、356360-356364 analysis_passes.cpp
FINDING	ElfAnalyzer 私有分析阶段流水线：loadElf→decodeAllFunctionsOnce→classifyFunctions→runDataUsagePass→runPatchDetectionPass→runControlFlowPass→runJumpTablePass→runPerformancePass→runSignaturePass；另含 memcpy/memset/字符串/数学模式识别与自修改/循环密度判定	zhz3项目完整技术档案.md 355891-355948 elf_analyzer.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	356377-356603	ok	analysis_passes.cpp 收尾（跳转表基址解析、递归函数 Tarjan SCC）+ analyzer_main.cpp 入口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/analysis_passes.cpp	356377-356535	跳转表基址：LUI 后接 ADDIU（符号偏移）或 ORI（无符号或）补全地址；LD 条目先用 8 字节步长建表失败再退 4 字节；递归函数用 Tarjan 强连通分量算法：SCC 大小>1 全部递归，单节点自调用也算递归
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/analyzer_main.cpp	356538-356603	分析器命令行入口：参数 input_elf output_toml [sce_symbol_db_dir]，可选外部 SCE 符号库目录（缺省用内置库）；构造 ElfAnalyzer→setSceSymbolDatabasePath→analyze→generateToml
FINDING	递归判定基于调用图 callGraph：先收集所有节点，Tarjan 求 SCC；单节点 SCC 需自身出边指向自己才算递归；SCC 内互相调用即视为递归（可能影响重编译时的循环/栈处理）	zhz3项目完整技术档案.md 356430-356534 analysis_passes.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	356604-357231	ok	elf_analysis_context.cpp 全文 + elf_analyzer.cpp 前段（初始化/入口点/库函数/数据用途分析）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/elf_analysis_context.cpp	356618-356705	ElfAnalysisContext 实现：clear 清空全部集合；buildFunctionIndex 建起点→下标索引；clearInstructionCache 清缓存与各函数指令；findFunction 按索引查；findFunctionContaining 线性扫描 start≤addr<end
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/elf_analyzer.cpp	356708-357231	ElfAnalyzer 主控：analyze() 顺序执行 loadElf→discoverSceSdkSymbols→buildFunctionIndex→analyzeEntryPoint→analyzeLibraryFunctions→decodeAllFunctionsOnce→classifyFunctions→runDataUsage/PatchDetection/ControlFlow/JumpTable/Performance→identifyRecursiveFunctions→analyzeRegisterUsage→runSignaturePass→optimizePatches；SCE 符号库路径优先参数，其次环境变量 PS2RECOMP_SCE_SYMBOL_DB，缺省内置库；匹配符号回填函数名/扩大 end 或新增函数
FINDING	入口点定位：先按 ELF entry 精确匹配函数起点，再按区间包含；找不到时回退找 0x100000 或 0x80100000 起点函数；入口函数强制加入 m_forceRecompileStarts；库函数中带运行时处理器的入 m_libFunctions，否则入 m_untrackedStubFunctions	zhz3项目完整技术档案.md 356929-357057 elf_analyzer.cpp
FINDING	数据用途分析：$gp(寄存器28) 基址取自 .got/.data/.sdata/.sbss 段地址加偏移；直接地址 LW/SW 命中 0x10000000-0x14000000 或 0x70000000-0x70004000 记为 MMIO；被 >3 个函数访问的数据记为公共数据；SLL/SLLV/MULT 后 5 条内随 LW/SW 同寄存器判为数组访问	zhz3项目完整技术档案.md 357060-357231 elf_analyzer.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	357232-357860	ok	elf_analyzer.cpp 中段：自修改补丁识别、控制流/调用图、跳转表、性能关键路径、递归、寄存器使用、签名分析、补丁优化
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/elf_analyzer.cpp	357232-357860	补丁识别：SW 后随 J/JAL 且存储目标与跳转目标都落在代码段，记为自修改代码补丁（值 0）；基址经 LUI/ADDIU/ORI 回溯 8 条解析；控制流仅静态解析 JAL 目标（JALR 跳过），建调用图；跳转表委托 AnalysisPasses；性能关键：含 MMI/VU 或重循环；递归在合格节点间用 Tarjan；寄存器使用统计读写集合、栈帧/$fp/$ra 保存、a0-a3/v0-v1 使用；签名估算参数个数/浮点/64 位/返回值；补丁按函数归并并检测相邻 NOP 对
FINDING	紧循环判定：分支目标小于当前地址，循环条数=(addr-target)/4+1，<20 视为紧循环；性能关键原因写入 m_performanceCriticalReasons[start]；递归区分直接递归（自调用）与互递归环；补丁 >3 个的函数提示需人工复核，强制重编译函数跳过该提示	zhz3项目完整技术档案.md 357495-357531、357592-357605、357807-357816 elf_analyzer.cpp
FINDING	调用图只纳入非库函数且被调方也在合格集；寄存器写回：SPECIAL/REGIMM/COP1/COP2 写 rd，JAL 写 $ra(31)，LUI/ADDIU/ORI/LW/LB/LH 写 rt；参数计数按用到 a0-a3(4-7) 的最高编号-3；返回值判定 rt/rd 为 v0-v1(2,3)	zhz3项目完整技术档案.md 357622-357651、357724-357761 elf_analyzer.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	357861-358537	ok	elf_analyzer.cpp 后段：模式识别、CFG 构建、解码缓存、分类、循环密度、Ghidra map 导入
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/elf_analyzer.cpp	357861-358537	memcpy 模式=回环+读+写+指针递增(4/8/16)；memset=回环+常量+写+指针递增；字符串操作=回环+零检查(BEQ 零或 SLT)+字节读写；数学模式=数学指令占比>30% 或用 FPU；buildCFG 以入口/分支目标/穿透点为 leader 切基本块，分支无条件(BEQ rs==rt)无穿透边，有延迟槽穿透步长 8，J/JAL 目标限函数内；JR/JALR 不静态分析；decodeFunction 逐字解码并缓存；isLoopHeavy=反向分支>5；importGhidraMap 解析 Name,Start,End,Size CSV 更新函数边界
FINDING	CFG 终止器识别：块末第二条若为带延迟槽的分支/跳转且紧接末条，以第二条为 terminator；分支穿透边按步长 4/8 定位落入的块；返回指令不产生后继边；J/JAL 直接跳转只在 target 属本函数时加后继	zhz3项目完整技术档案.md 358087-358149 elf_analyzer.cpp
FINDING	decodeAllFunctionsOnce 跳过库函数与 start>=end 的函数；getDecodedInstructions 先取函数内嵌指令再回退 instructionCache；地址格式化为 0x 八补零；tryReadWord 校验地址不溢出且有效，读失败返回 false；Ghidra CSV 首行含 Name 跳过，地址按十六进制解析，非法行跳过	zhz3项目完整技术档案.md 358216-358328、358455-358529 elf_analyzer.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	358538-359026	ok	elf_analyzer.cpp 收尾 + function_classifier.cpp 全文 + sce_symbol_scanner.cpp 前段（数据结构/重定位类型）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/elf_analyzer.cpp	358538-358573	Ghidra CSV 导入收尾：匹配起点则更新名与 end，未匹配则新增函数；清缓存后按起点排序重建索引；getFunctions 返回上下文函数列表
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/function_classifier.cpp	358577-358799	FunctionClassifier：内置 C 标准库名集合（IO/内存/字符串/算法/数学/时间/进程等）；hasRuntimeHandler 判定 syscall/stub 可解析；hasPs2ApiPrefix 识别 sce/sif/gs/dma/iop/vif/spu/mc/libc 前缀（去前导下划线，后缀非小写）；matchesKernelRuntimeName 正则匹配内核运行时线程/信号/事件/告警/中断/DMA/堆/TLS 等名；isReliableSymbolName 排除 sub_/FUN_/func_/entry_/function_/LAB_ 与纯十六进制名；isLibraryFunction 综合运行时处理器/SCE SDK 集合/内核正则/标准库名/API 前缀/C 库正则
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/sce_symbol_scanner.cpp	358802-359026	符号扫描器内部：重定位类型 None/Mips26/MipsLo16/MipsHi16/Mips32/MipsGpRel16/MipsLiteral；SymbolRecord 含库/名/hashText/20 字节 hash/variantHash/size/是否函数/重定位表；staticBitCount 按重定位类型折算保留静态位数（None 32、Mips26 6、16 类 16、Mips32 0）；MatchNode 三叉树结构存符号键；解析重定位类型名、掩码、LE32 读写、禁用重定位后取值
FINDING	可靠符号名判定：必须含字母；纯十六进制/0x 前缀名不可靠；C 库正则 ^_*(mem|str|time|f?printf|f?scanf|malloc|free|calloc|realloc|atoi|itoa|rand|srand|abort|exit|atexit|getenv|system|bsearch|qsort|abs|labs|div|ldiv|...)；匹配前先归一化去前导下划线	zhz3项目完整技术档案.md 358699-358797 function_classifier.cpp
FINDING	重定位掩码：None 0xFFFFFFFF、Mips26 0xFC000000、16 类 0xFFFF0000、Mips32 0；Mips32 全地址重定位、不计静态位；匹配树 MatchEdge 带 value 与 child 指针	zhz3项目完整技术档案.md 358967-359018 sce_symbol_scanner.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	359027-359391	ok	sce_symbol_scanner.cpp 中段：SHA-1 实现、符号库加载、扫描候选匹配入口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/sce_symbol_scanner.cpp	359027-359391	内置 SHA-1（40 字符 hex 解析、512 位分组、80 轮 f/k 常数）；库路径解析优先目录下 symbols.json+tree.json，其次 symboldb/app/src/main/resources；空路径用内嵌 kSymbolsJsonChunks/kTreeJsonChunks；loadSymbolsJson 四级嵌套 library→name→hash→variant 解析，记录 size/type(FUNCTION/FUNC)/relocations；scan 遍历代码段每 4 字节找候选符号，matchesSymbol 比对后尾部全 0 指令扩展 actualSize，按地址+符号键归并候选
FINDING	符号键=library\nname\nhash\nvariantHash(8 位十六进制)；扫描只对 isFunction 且 size>0 的符号；候选匹配后 actualSize 向后吞连续 0 指令；候选先按地址聚合成 map，最后 resolveCandidates 去重定选	zhz3项目完整技术档案.md 359031-359042、359270-359303 sce_symbol_scanner.cpp
FINDING	SHA-1 初始 h0..h4 标准常数；消息填充 0x80 后补 0 到 56 字节再追加 64 位位长；w[16..79] = rotl(w[i-3]^w[i-8]^w[i-14]^w[i-16],1)；iv 四个 K 常数 0x5A827999/0x6ED9EBA1/0x8F1BBCDC/0xCA62C1D6	zhz3项目完整技术档案.md 359082-359176 sce_symbol_scanner.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	359392-359818	ok	sce_symbol_scanner.cpp 收尾（三叉树匹配/SHA1 校验/候选去重）+ toml_generator.cpp 前段（配置生成）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/sce_symbol_scanner.cpp	359392-359599	tree.json 解析为 MatchNode 三叉树（offset/next 边/symbols）；findCandidateSymbols 用栈遍历树，按重定位掩码比对指令值，命中边收集子节点符号；matchesSymbol 拷贝函数字节、按重定位类型把目标位清零后算 SHA-1 与库 hash 比对；resolveCandidates 只保留静态位≥256 的候选，身份(库+名)唯一才采纳，按 actualSize 与静态位择优，最后按地址排序
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/toml_generator.cpp	359602-359818	生成 PS2Recomp 配置 toml：[general] 输入/输出/单文件/patch 策略；stubs 与 entry_points 选择器格式 name@0xXXXXXXXX；收集器按起点排序、去重，未匹配上的名单独排序补入；[mmio] 指令地址→MMIO 地址映射；[jump_tables] 表地址与 index/target 条目；[patches] 指令地址/值/原因；[performance] 关键函数及原因
FINDING	候选采纳门槛 staticBitCount()>=256（即函数至少保留 256 位静态指纹）；同一地址多个不同库/名的候选视为歧义直接丢弃；择优先比 actualSize 大，再比静态位多；当前集成只保留直接哈希匹配，未用上依赖与邻库上下文（注释说明）	zhz3项目完整技术档案.md 359524-359545 sce_symbol_scanner.cpp
FINDING	配置默认 patch_syscalls=false、patch_cop0=true、patch_cache=true；skip 字段保留为空（分析器不再自动填 skip）；输出目录自动创建 output 子目录；路径反斜杠经 escapeBackslashes 转义	zhz3项目完整技术档案.md 359643-359667、359756-359757 toml_generator.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	359819-359934	ok	toml_generator.cpp 收尾 + 3.4 ps2xIOP 节起始 iop_host.h 开头（路径/日志/记忆卡枚举与 IopHost 抽象基类）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/toml_generator.cpp	359819-359843	escapeBackslashes 把单个反斜杠转义为两个；生成完成打印路径并返回 true
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_host.h	359848-359934	定义 HostPathKind（ELF 目录/CD 根/CD 镜像/宿主根/记忆卡根）、LogLevel（Debug/Info/Warning/Error）、MemoryCardOperation（Init/GetInfo/Open/Close/Seek/Read/Write/Flush/Chdir/GetDir/SetFileInfo/Delete/Format/Unformat/Mkdir）；MemoryCardRequest 带操作与 5 个参数（第 5 参走 $t0，EE n32 ABI）；IopHost 抽象基类：readGuest/writeGuest/zeroGuest/normalizeGuestAddress，另提供 IOP 独立地址空间的 read/write/zeroIopMemory 默认 false 实现
FINDING	IOP RAM 与 EE guest 是不同地址空间（注释 TODO 待合并）；IopHost 同时负责 guest 读写与 IOP 内存读写两套接口；记忆卡请求第 5 个参数经 $t0 传递，与 EE n32 ABI 参数寄存器约定相关	zhz3项目完整技术档案.md 359901-359934 iop_host.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	359935-360150	ok	iop_host.h 收尾 + iop_subsystem.h + iop_types.h 前段（子系统接口与 RPC 类型）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_host.h	359935-359986	IopHost 剩余纯虚接口：normalizeIopAddress、allocateIopHandle(kind)、allocateGuest/freeGuest、audioCommand(sid,function,send,receive)、hostPath/translateGuestPath、openHostFile/hostFileSize/readHostFile/closeHostFile、memoryCard(request)、hasGuestFunction/invokeGuestFunction(带 callToken 与 a0-a3 及 resultAddress)、sendSifCommand(IOP→EE 包，默认 false)、log(level,message)
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_subsystem.h	359990-360044	IopSubsystem 接口：reset、loadModule/loadModuleBuffer、stopModule、runEeCycles、selectRpcAbi/canBindRpc/handleRpc、onSifTransfer；物理 IOP RAM 分配/释放/读/写/清零/范围检查；debugSnapshot；PIMPL 私有 Impl，禁拷贝可移动
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_types.h	360047-360150	公共类型：GuestBuffer(address,size)、GameIdentity/GameMatcher(elfName/entryPoint/crc32)、ModuleLoadResult(handled/moduleId/startResult)、RpcAbi(RuntimeDefault/Registers/Stack)、RpcCallCandidate(sendSize/receiveAddress/receiveSize/endFunction/endParameter/plausible)、RpcAbiRequest、RpcRequest(callToken/clientAddress/serverAddress/serverFunction/serverBuffer/sid/function/mode/send/receive/endFunction/endParameter)、IopHandleKind(RpcServer/RpcPacket)、CallbackPolicy/ServerDispatchPolicy、RpcResult(handled/resultAddress...)
FINDING	RPC ABI 两种候选：寄存器传参与栈传参；RpcCallCandidate.plausible 标记是否像合法调用；endFunction/endParameter 对应 RPC 结束回调（终止函数+终止参数）；SIF 传输经 onSifTransfer 进入子系统	zhz3项目完整技术档案.md 360095-360127 iop_types.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	360151-360353	ok	iop_types.h 收尾（SIF/调试快照）+ ps2_path.h + iop_cpu.cpp 开头（异常/取指/分支 lambda）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_types.h	360151-360206	RpcResult 剩余字段：signalNowaitCompletion/signalCompletion/callbackPolicy/serverDispatchPolicy/guestFunction/guestArguments[4]/guestDefaultResultAddress；SifTransferKind(SetDma/GetOtherData)、SifTransferPhase(BeforeCopy/AfterCopy)、SifTransfer(kind,phase,sourceAddress,destinationAddress,size)；DebugMetric(name,value,hexadecimal)、DebugService(name,sids,active,metrics)、DebugSnapshot(emulatorCycles/Instructions/LoadedModules/Threads/RpcServers/services,diagnostics)
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/ps2_path.h	360209-360248	Ps2PathDevice(Invalid/Host/Cdrom/MemoryCard0/Rom0/NativeHost)；ParsedPs2Path(device,deviceName,path)，bool 转换判有效；parsePs2Path 解析路径；ps2PathLeafKey 取小写模块/文件叶名并去 .irx 后缀
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_cpu.cpp	360251-360353	IopCpuCore 异常处理：Cause 寄存器(13)写入异常码(<<2)、延迟槽位 0x80000000、EPC(14)存 faultPc 或 faultPc-4、BadVAddr(8)、Status(12) 异常进入时偏移 2 位；向量按 Status.EXL 位选 0xBFC00180 或 0x80000080；executeInstruction 取指、解析 opcode/rs/rt/rd/sa/funct/imm/simm，提供 branch/write/load 内联 lambda；$zero(0) 不写回，加载延迟槽暂存
FINDING	异常向量：Status 第 22 位(EXL/BEV)为 1 走 0xBFC00180(ROM 异常)，否则 0x80000080(普通 RAM 异常)；延迟槽异常 EPC 回退到上一条(faultPc-4)；分支目标=nextPc+simm<<2；加载指令结果先 schedule 到下一周期回写，pendingLoad 标记	zhz3项目完整技术档案.md 360285-360307、360338-360353 iop_cpu.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	360354-360908	ok	iop_cpu.cpp 全文（MIPS IOP 指令模拟）+ iop_cpu.h 状态结构 + iop_kernel.cpp 开头（线程/信号量/事件表重置与线程导入分发）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_cpu.cpp	360354-360762	完整模拟 IOP MIPS：SPECIAL 移位/JR/JALR(目标非 4 字节对齐抛 AdEL 4)/SYSCALL(8)/BREAK(9)/HI-LO/MULT/MULTU/DIV/DIVU/ADD/U/SUB/U/AND/OR/XOR/NOR/SLT/SLTU；REGIMM BLTZ/BGEZ/BLTZAL/BGEZAL；J/JAL 绝对跳转；BEQ/BNE/BLEZ/BGTZ；ADDI/U/SLTI/U/ANDI/ORI/XORI/LUI；COP0 MFC0/MTFC0/ERET；LB/LBU/LH/LHU/LWL/LW/LWR/LB 与 SB/SH/SWL/SW/SWR/SWL 未对齐合并；未实现抛 10)。加载延迟槽：pendingLoad 回写，被写同一寄存器则覆盖；延迟槽指令完成后 PC 回到 priorBranchTarget
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_cpu.h	360766-360813	IopCpuState：32 GPR、hi/lo、pc、32 COP0、pendingLoadReg/Value/pendingLoad、branchPending/branchTarget、stopped/yielded/exception；IopCpuCore 封装 executeInstruction 与 raiseException，持 IopMemory 引用
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_kernel.cpp	360815-360908	IopKernel 内核服务：alignUp 对齐；reset 清空线程/信号量/事件表、ID 计数器从 1、清当前线程；dispatchThreadImport 按序数分发：4 CreateThread(读描述符 attr/option/entry/stackSize≥0x100/优先级 1-126，栈分配 stackSize+守卫字节)、5 DeleteThread(释放栈并删除)、6/7 StartThread/StartThreadArgs
FINDING	未对齐访问异常码：LH/LHU/LW 地址错抛 AdEL(4)，SH/SW 地址错抛 AdES(5)；JALR 先写 rd=pc+8 再校验目标对齐；除法保护：DIV 除零 lo=符号 1 或 -1、hi=被除数，INT_MIN/-1 特殊；DIVU 除零 lo=0xFFFFFFFF	zhz3项目完整技术档案.md 360403-360413、360451-360478 iop_cpu.cpp
FINDING	IOP 线程栈最小 0x100 字节，优先级钳制 1..126；栈分配额外加 kStackGuardBytes 守卫；CreateThread 栈分配失败返回 -400；线程 ID 自 1 起	zhz3项目完整技术档案.md 360870-360883 iop_kernel.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	360909-361510	ok	iop_kernel.cpp 主体：线程生命周期/信号量/事件标志/就绪调度
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_kernel.cpp	360909-361510	线程服务：StartThread 初始化 CPU(pc=entry、a0 传参、gp 继承、sp=栈顶对齐、ra=返回哨兵)、Exit/ExitDelete 置 Dead/Dormant 并停止、TerminateThread 置 Dormant、优先级修改钳 1-126、WakeupThread 从 Sleep/Delay/Semaphore/EventFlag 唤醒、Suspend/Resume 置 Suspended/Ready、DelayThread 按微秒折算周期挂起、GetSystemTime/USec2SysClock/SysClock2USec 周期换算；线程状态码 0x01 Running/0x02 Ready/0x04 阻塞/0x08 Suspended/0x10 其他；referThreadStatus 写 12 个字段；信号量 Create/Delete/P(往上加)/V(往下减，无资源阻塞或返回 -419)、Refer 统计等待者；事件标志 Create/Delete/Set/Clear(按掩码)/Wait/Poll(不满足返回 -418)/Refer；唤醒按优先级挑最低者；beginNextReady 先把到期 Delay 转 Ready，再选优先级最高(同优先级 ID 小)的线程
FINDING	信号量 P 操作：current<maximum 时加；V 操作 current>0 减，否则阻塞等待；wakeOneSemaphore 按优先级挑等待线程并消耗一个资源；事件条件 mode&1=1 为 OR(任一位置位)，否则为 AND(全部置位)；mode&0x10 满足后清零事件位；WaitEventFlag 记录 waitBits/waitMode/waitResultAddress	zhz3项目完整技术档案.md 361207-361237、361293-361321、361429-361436 iop_kernel.cpp
FINDING	DelayThread 周期 = (usec*kIopClockHz+999999)/1000000，至少 1 周期；系统时间以 64 位周期存双字；线程被挂起时 cpu.yielded=true 交出执行；DeleteThread 同时唤醒挂在其上的等待线程并回 -1	zhz3项目完整技术档案.md 361076-361112、361371-361379 iop_kernel.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	361511-361776	ok	iop_kernel.cpp 收尾（调度/回收/范围终止）+ iop_kernel.h 状态与结构 + iop_memory.cpp 开头（RAM/Scratch/硬件映射）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_kernel.cpp	361511-361563	endTimeslice：pc 回到返回哨兵或已停止则置 Dormant，Running 回 Ready；cleanupDeadThreads 回收 Dead 线程栈；terminateThreadsInRange 把 PC 落在指定地址区间内的线程置 Dead；nextWakeCycle 取所有 Delay 线程最早唤醒周期；beginNextReady 选最高优先级线程置 Running 并清 stopped/yielded
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_kernel.h	361566-361679	IopThreadState 枚举 Dormant/Ready/Running/Sleep/Delay/Semaphore/EventFlag/Suspended/Dead；IopThread 含 id/state/cpu/entry/stackBase/stackSize/priority(默认 0x40)/initialPriority/option/attr/wakeCycle/waitId/waitBits/waitMode/waitResultAddress/wakeupCount；内部 Semaphore(id,attr,option,current,maximum)、EventFlag(id,bits,attr,option)；线程/信号量/事件用 std::map 按 ID 存；forEachThreadDiag 回调遍历诊断（PROBE-AU3C 标记）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_memory.cpp	361682-361776	IopMemory：RAM(m_ram)/m_owned/Scratch(m_scratch) 三块存储；reset 清零并清硬件/分配表、堆游标回 HeapBase、中断状态/掩码/控制、DMA 起始；physicalAddress 掩码 0x1FFFFFFF；read8 先查 RAM 再查 Scratch 再查硬件寄存器(按字节拼 32 位)；R16 探针记录 SPU0/1 DMA 触发/字数/最近状态掩码，由 PS2X_R16_PROBE 环境开关控制
FINDING	DMA 寄存器 SPU0 CHCR=0x1F8010C8、SPU1 CHCR=0x1F801508；kDmaStart=1<<24；SPU0 IRQ=0x24、SPU1 IRQ=0x28（探针仅取证，不在此重映射真实中断）；线程默认优先级 0x40；中断控制默认 1	zhz3项目完整技术档案.md 361699-361703、361604、361753 iop_memory.cpp / iop_kernel.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	361777-362131	ok	iop_memory.cpp 主体：读写、归属标记、中断寄存器、SPU DMA 触发与堆分配
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_memory.cpp	361777-362131	read16/32 对齐走 memcpy，未对齐按字节拼；write8/16/32 写 RAM 后 markOwned，Scratch 不标记；readRam/writeRam/zeroRam/ownsRamRange 整段 memcpy/memset 与归属校验；isHardwareAddress 覆盖 HardwareBase/HardwareEnd、Spu2Base/Spu2End、SifBase/SifEnd；中断 0x1F801070 I_STAT(写零清)/0x1F801074 I_MASK/0x1F801078 I_CTRL(仅低 1 位)；未建模 DMAC 通道 CHCR 启动位仅去重限流告警不搬运；SPU0/1 CHCR 触发后清启动位、置状态位、按块控制字算传输字数、OR 锁存 INTC_STAT(IRQ 0x24/0x28≥32 守卫跳过并告警)；R16 探针记录触发/字数/状态掩码；allocate 支持 fixed 地址或堆游标顺序分配，重叠后跳到块尾对齐，区间 HeapBase..HeapLimit
FINDING	SPU DMA 块控制字：低 16 位 wordsPerBlock、高 16 位 blockCount；传输字数=wordsPerBlock*blockCount；调度预算 transferWords*2 字，下限 64 字；I_STAT 为写零清零寄存器，武装必须 OR 不能覆盖；未建模通道含 MDECin/out、SIF2、CDVD、PIO、OTC、DEV9、SIF0/1、SIO2in/out	zhz3项目完整技术档案.md 361970-361982、362014-362027 iop_memory.cpp
FINDING	IRQ 0x24(36)/0x28(40) 超 32 位 INTC_STAT，锁存被守卫跳过；真实中断映射待运行期 intrman 注册表为准，本轮不猜位；takeDmaStart 取出并复位 DMA 启动记录；ps2x_r16_probe_iop_dump 导出探针数据	zhz3项目完整技术档案.md 362029-362073 iop_memory.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	362132-362333	ok	iop_memory.cpp 收尾（释放/空闲/字符串）+ iop_memory.h 常量与结构 + iop_cdvd.cpp 开头（CDVD 常量）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_memory.cpp	362132-362179	freeAllocation 按地址找块、清归属位并移除；maxFreeMemory 堆游标到 HeapLimit 剩余；allocationContaining 查包含地址的块；readString 按限长读至 NUL
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_memory.h	362182-362282	地址常量：RamSize 2MB、ScratchBase 0x1F800000/Size 0x400、HardwareBase 0x1F801000/End 0x1F900000、Spu2Base 0x1F900000/End 0x1FA00000、SifBase 0x1D000000/End 0x1D001000、HeapBase 0x120000/HeapLimit 0x1F0000；Allocation(address,size)、DmaStart(irq,delayCycles)；私有 m_ram/m_owned/m_scratch/m_hardware/m_allocations/堆游标/中断状态掩码控制；外部 C 函数 ps2x_r16_probe_iop_dump
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_cdvd.cpp	362284-362333	CDVD 常量：扇区 2048 字节、主卷描述符 LSN 16、卷描述符终止符 17、首目录 LSN 20；错误码 None 0/Read 0x30；盘型 PS2 DVD 0x14；就绪完成 2、暂停 0x0A、初始化退出 5；回调 Read 1/Seek 4；中断就绪位 0x29；事件标志 Multi 2；流超时 5000、同步超时 15000；cdvdman 版本 0x0226；alignSectors 按扇区向上取整
FINDING	IOP 堆区间 0x120000..0x1F0000；Scratchpad 0x1F800000 起 1KB；SIF 寄存器区 0x1D000000..0x1D001000；中断状态/掩码/控制可经 getter/setter 外部访问，I_CTRL 仅保留低 1 位	zhz3项目完整技术档案.md 362202-362212、362249-362254 iop_memory.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	362334-362754	ok	iop_cdvd.cpp 主体：ISO 目录记录构造、CDVD 导入命令分发、虚拟 ISO 建树
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_cdvd.cpp	362334-362754	LE/BE 16/32 写入与双端序同写；isoName 大写、非 ASCII 转 _、超 200 截断、非目录补 ;1；目录记录大小 33+标识符长度(奇则补 1)；directoryBytesFor 按扇区边界累计；writeDirectoryRecord 写记录长/双端 LSN/大小/标志(目录 2)/数据标志 1/标识符长度/名。Impl 状态：callback(address,gp)、IsoNode(hostPath,identifier,parent,directory,lsn,size,sectors,handle,children)；dispatchImport 序数：4 Init、5 Standby、6 Read(读扇区→信号完成→挂读回调)、7 Seek、8 GetError、10 SearchFile、11 Sync、12 GetDiskType(0x14)、13 DiskReady(2)、28 Status(0x0A)、37 Callback(登记并回旧地址)、50 SC(子命令 -23 双层 LSN 翻译/-18 读超时/-17 流超时/-15 同步超时/-11 事件标志/-9 版本/-2 错误/-1..2 流标志)、75 Mmode；ensureInterruptEventFlag 建 Multi 事件标志(就绪位 0x29)；signalCommandComplete 置位；addDirectory 递归遍历、跳过符号链接、按 ISO 名排序；buildVirtualIso 取 CdRoot 根目录建树
FINDING	SC 子命令 -23 双层盘 LSN 翻译在宿主镜像上是连续 LSN 空间、无需层偏移；-18 存 lastReadTimeout；-17/-15 返回固定流/同步超时；-9 返回 cdvdman 版本 0x0226；-1/-1/-2 读写错误码；未支持 SC 控制按空操作返回 0	zhz3项目完整技术档案.md 362585-362625 iop_cdvd.cpp
FINDING	目录记录标志位：目录=2、文件=0；双端序 LSN/大小在记录偏移 2/10；目录记录按 2048 扇区边界换段；IsoNode 记录宿主路径与虚拟 LSN/扇区数/句柄/子节点索引	zhz3项目完整技术档案.md 362424-362440、362453-362464 iop_cdvd.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	362755-363067	ok	iop_cdvd.cpp 收尾（虚拟 ISO 布局/卷描述符/目录记录/扇区读取/搜索文件）+ iop_cdvd.h 开头
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_cdvd.cpp	362755-363039	布局：目录先排（首目录 LSN 20 起），文件后排，volumeSectors≥32；主卷描述符扇区类型 1、CD001 标识、系统/卷标识 PS2XRECOMP/PS2X VIRTUAL DISC、双端序卷扇区数/根目录记录；终止符类型 255；每目录段写自记录/父记录/子记录；findVirtualIsoNode 按路径分量匹配（. 跳过、.. 拒绝）；searchFile 写 sceCdlFILE(lsn,size,name[16],dir 标志)；fileForSector 按 LSN 区间找文件；readVirtualSector 先查元数据扇区，未命中按宿主文件偏移读 2048 字节；readSectors 先尝试 CD 镜像句柄，失败退虚拟 ISO，目标 RAM 必须 owned 且不超 2MB，错误置 Read；IopCdvd 薄封装 Impl，reset/dispatchImport/takeCompletionCallback
FINDING	虚拟 ISO 目录记录：标识符 0=自、1=父；目录段内未用字节填 0；文件扇区数按 size 向上对齐扇区；镜像读取偏移=(lsn-节点lsn)*2048；readSectors 校验 ownsRamRange 防写到未授权 RAM；找不到文件的扇区清零，只要 LSN<volumeSectors 仍返回成功	zhz3项目完整技术档案.md 362767-362783、362905-362929、362949-362953 iop_cdvd.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363068-363202	ok	iop_cdvd.h 收尾 + iop_heaplib.cpp/.h（堆导入）+ iop_imports.cpp 开头（导入导出魔数/比较）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_cdvd.h	363068-363089	CompletionCallback(address,gp,reason)；IopCdvd 禁拷贝，PIMPL 封装 reset/dispatchImport/takeCompletionCallback
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_heaplib.cpp	363092-363151	堆库序数：4 CreateHeap(分配 16 字节对齐 16)、5 DeleteHeap(释放 a0)、6 malloc(a1,16)、7 free(a1，失败回 0xFFFFFFFF)、8 maxFreeMemory、11 空操作、15 查含 a0 的块大小(未找到回 0xFFFFFFFF)；结果经 v0(gpr2) 返回
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_heaplib.h	363153-363178	IopHeaplib 持 IopMemory 引用，仅 dispatchImport
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_imports.cpp	363180-363202	导入魔数 0x41E00000、导出魔数 0x41C00000；equalsIgnoreCase 大小写不敏感比较
FINDING	堆分配对齐统一 16；free/allocation 失败用 0xFFFFFFFF(-1) 表示；CreateHeap 只占 16 字节表头；Heaplib 直接复用 IopMemory 的分配器，不另建堆	zhz3项目完整技术档案.md 363120-363145 iop_heaplib.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363203-363440	ok	iop_imports.cpp 全文（导入调用解码/导出表注册/版本匹配/重启库模式）+ iop_imports.h
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_imports.cpp	363203-363379	trimLibraryName 截断到 8 字符；decode(pc) 校验首指令 JR $ra(0x03E00008)、延迟槽 LUI(0x24000000 高 16 位)，向前最多 0x10000 字节找导入表魔数 0x41E00000，表内偏移 12 读 8 字符库名、偏移 8 读版本、stubs 从表+20 起每 8 字节一项，当前 PC 须落在 stub 槽位；registerExportTable 校验导出魔数 0x41C00000，解析库名/版本/函数表(遇 0 结束，上限 1024)；findLibrary 大小写不敏感、主版本(>>8)匹配，同库取版本号大者；resolve 按序数取函数地址；setRebootTimeLibraryHandlingMode 校验表址与魔数，按 6 位掩码写模式；eraseRange 清区间内导出表
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_imports.h	363382-363437	IopImportCall(library,ordinal,version)；ExportLibrary(tableAddress,version,name,functions)；IopImportRegistry 接口 decode/registerExportTable/releaseExportTable/findTable/resolve/setRebootTimeLibraryHandlingMode/eraseRange，map 按物理地址存库
FINDING	LOADCORE 按主版本链接，次版本更新者覆盖旧导出；导入 stub 槽位 8 字节一项；函数表遇 0 终止；重启库模式掩码为 bit1-2(6)；错误码 库未找到 -213、非法库 -214	zhz3项目完整技术档案.md 363325-363331、363351-363365 iop_imports.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363441-363739	ok	iop_intrman.cpp/.h（中断处理器注册/使能/派发）+ iop_ioman.cpp 开头（设备表）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_intrman.cpp	363441-363653	序数：3 空操作；4 RegisterIntrHandler 存 Handler(function=a2,argument=a3,gp=gp)；5 ReleaseIntrHandler 移除；6 EnableIntr 置使能并 OR I_MASK(a0<32)；7 DisableIntr(把 a0 写入 a1 指向、清 I_MASK、置未使能)；8 CpuDisableIntr 清 I_CTRL；9 CpuEnableIntr 置 I_CTRL；14 经 executor 带 100000 预算执行 guest 函数；15/16/23/24/25/28/30 空操作；17 存旧 I_CTRL 后清；18 按 a0 置 I_CTRL；dispatchInterrupt 校验使能且 handler 有效后用预算执行处理器；R16 探针记录 function/argument/gp/dispatchPc/callerRa/regCount/registered/enabled 与注册/释放计数，dump 导出
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_intrman.h	363656-363698	Handler(function,argument,gp)；m_handlers/m_enabled 按 irq(int) map 存；外部 C 函数 ps2x_r16_probe_intrman_dump
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_ioman.cpp	363700-363739	IopIoman 设备表 m_devices，上限 16；AddDrv(序数 20) 校验空指针与设备数上限
FINDING	中断派发只在 m_enabled 中且为 true、handler.function 非 0 时执行；I_MASK 位操作按 irq<32 守卫；CpuDisable/EnableIntr 直接改 I_CTRL(仅低 1 位)；R16 探针仅取证不推断 INTC 位映射；处理器执行预算固定 100000	zhz3项目完整技术档案.md 363519-363631、363458-363460 iop_intrman.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363740-363986	ok	iop_ioman.cpp/.h 全文（设备注册/卸载）+ iop_libsd.cpp 开头（音频诊断快照/序数映射/按键统计）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_ioman.cpp	363740-363795	AddDrv(20)：设备描述符 a0，名址读 a0、操作表读 a0+16，名校验非空；设备存 Device(address,gp,name)；操作表首项 init 非 0 则经 executor 调 init(传设备址)，失败回滚并回 -1；DelDrv(21) 按名查找，调操作表+4 的 deinit，移除；失败/未找到回 0xFFFFFFFF
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_ioman.h	363798-363835	Device(address,gp,name)；m_devices vector 上限 16；reset 清设备表
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_libsd.cpp	363837-363986	LibsdDiagSnapshot(totalCalls/keyOns/transferBytes/28 项序数计数/naxCalls/naxChanged/envxCalls/envxChanged)；诊断互斥锁与首批日志(上限 50 条)；Nax/Envx 前后值双核心 24 通道缓存；konsum 按键汇总(计数/静音/未写/扫掠音量/零音量/零音高)每 5 秒 flush；libsdOrdinalName 映射序数 4-26 到 sceSd* 函数名；popcount24 统计 24 通道位掩码；recordLibsdCall 累计调用、按键、传输字节并落逐字日志
FINDING	设备操作表布局：偏移 0=init、偏移 4=deinit；设备表上限 16；init 返回负值视为注册失败；DelDrv 只按名字匹配	zhz3项目完整技术档案.md 363744-363787 iop_ioman.cpp
FINDING	libsd 序数名覆盖 Init/SetParam/GetParam/SetSwitch/GetSwitch/SetAddr/GetAddr/SetCoreAttr/GetCoreAttr/VoiceTrans/BlockTrans/VoiceTransStatus/BlockTransStatus/SetTransCallback/SetEffectAttr/GetEffectAttr/ClearEffectWorkArea/SetTransIntrHandler；诊断区分 Nax(声相)与 Envx(包络)前后变化计数	zhz3项目完整技术档案.md 363936-363953 iop_libsd.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	345389-347996	ok	[对齐条目1] elf_parser.cpp ELF/符号/重定位/DWARF/启发式函数起点解析
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/elf_parser.cpp	345389-347996	解析 EE MIPS ELF 段/符号/重定位，libdwarf 提函数，无 DWARF 时多启发式补函数起点，可加载 Ghidra map
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	347997-348151	ok	[对齐条目2] fpu_translator.cpp COP1 浮点指令翻译
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/fpu_translator.cpp	347997-348151	按 COP1 格式翻译 EE 浮点指令到 FPU_* 帮助函数操作 ctx->f 与 fcr31
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	348152-348543	ok	[对齐条目3] function_emitter.cpp 函数体 C 代码发射主循环
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/function_emitter.cpp	348152-348543	发射 void func(rdram,ctx,runtime)，处理延迟槽/分支标签/MMIO 提示与 PC 写回延迟优化
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	348544-348726	ok	[对齐条目4] function_table_emitter.cpp 函数地址到指针注册表发射
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/function_table_emitter.cpp	348544-348726	四类函数按地址排序生成 g_ps2RecompiledFunctionTable 指针表与 base/end/slotCount 常量
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	348727-349107	ok	[对齐条目5] gif_dma_kick_analyzer.cpp GIF DMA kick 链识别
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/gif_dma_kick_analyzer.cpp	348727-349107	常量寄存器跟踪，识别写 D_PCR/D_STAT/GIF TADR/GIF CHCR 的 SW 链并调 kickGifDmaChainFromMMIO
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	349108-349473	ok	[对齐条目6] instruction_translator.cpp 普通 EE 指令翻译
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/instruction_translator.cpp	349108-349473	翻译 ALU/访存/未对齐合并/LL-SC/立即移位，MMIO 与普通内存分档访问
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	349474-349526	ok	[对齐条目7] jump_table_switch_emitter.cpp 跳转表 switch 发射
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/jump_table_switch_emitter.cpp	349474-349526	按表项生成 switch(索引) 各 case 调目标 func(rdram,ctx,runtime) 后 return
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	349527-350141	ok	[对齐条目8] mmi_translation_helpers.cpp MMI SIMD 帮助函数
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/mmi_translation_helpers.cpp	349527-350141	MMI0-3 并行整数指令翻 SSE2 内联，乘加/乘减累加 HI-LO，PEXT/PPAC5/除法语义等
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	350142-350287	ok	[对齐条目9] mmi_translator.cpp MMI 主分发
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/mmi_translator.cpp	350142-350287	分发 HI/LO1 乘除乘加、PLZCW 位计数、向量立即移位，其余转交帮助函数
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	350288-352760	ok	[对齐条目10] ps2_recompiler.cpp 重编译器主控
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/ps2_recompiler.cpp	350288-352760	配置/ELF 加载、函数分类、解码、入口发现、并行输出、桩与头文件生成
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	352761-353833	ok	[对齐条目11] r5900_decoder.cpp R5900 指令解码分类
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/r5900_decoder.cpp	352761-353833	rabbitizer 解码，标注分支/调用/返回/延迟槽/读写寄存器与 VU 向量字段，算分支/JAL 目标
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	353834-354083	ok	[对齐条目12] recompiler_reporter.cpp 线程安全报告器
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/recompiler_reporter.cpp	353834-354083	互斥锁保护事件与计数器，汇总函数/桩/跳过/解码失败/回退/未处理指令并分级输出
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	354084-354147	ok	[对齐条目13] regimm_translator.cpp REGIMM 分支/陷阱/MTSAB-MTSAH
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/regimm_translator.cpp	354084-354147	分发 REGIMM 分支、陷阱比较与 MTSAB/MTSAH 写 sa，未识别走 emitUnhandledInstruction
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	354148-354342	ok	[对齐条目14] special_translator.cpp SPECIAL 子功能翻译
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/special_translator.cpp	354148-354342	翻译移位/JR/JALR/SYSCALL/BREAK/HI-LO/乘除/加减/逻辑/比较/移动/64 位/陷阱
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	354343-355245	ok	[对齐条目15] vu_translation_helpers.cpp VU 向量帮助函数
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/vu_translation_helpers.cpp	354343-355245	VU0 浮点/整数/向量负载存储/累加器变体/转换/Q-I-R 寄存器帮助函数
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355246-355652	ok	[对齐条目16] vu_translator.cpp VU macro 分发
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/vu_translator.cpp	355246-355652	COP2 寄存器/控制寄存器传输，special1/special2 表分发到 VU 帮助函数
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355653-355714	ok	[对齐条目17] runner/main.cpp 重编译命令行入口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/runner/main.cpp	355653-355714	接 config.toml 路径，依次 initialize/recompile/generateOutput，失败返回 1
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355715-355754	ok	[对齐条目18] analysis_passes.h 静态分析接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/analysis_passes.h	355715-355754	声明硬件 IO/MMI/自修改信号、跳转表检测、递归函数发现等静态分析函数
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355755-355794	ok	[对齐条目19] elf_analysis_context.h 分析上下文声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/elf_analysis_context.h	355755-355794	函数/符号/段/重定位列表、指令缓存与 findFunction/findFunctionContaining 查找接口
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355795-355955	ok	[对齐条目20] elf_analyzer.h 分析器类声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/elf_analyzer.h	355795-355955	ElfAnalyzer 类：ELF 加载/分析/toml 导出/Ghidra map 导入，含库/桩/CFG/跳转表/调用图/补丁/MMIO 成员与分析阶段私有方法
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355956-355993	ok	[对齐条目21] function_classifier.h 函数分类器声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/function_classifier.h	355956-355993	声明已知库函数名集合、SCE SDK 名指针与库/运行时处理器/可靠名/PS2 API 前缀判定
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	355994-356039	ok	[对齐条目22] sce_symbol_scanner.h SCE 符号扫描声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/sce_symbol_scanner.h	355994-356039	声明加载 SCE 符号库、扫描段得到 SceSymbolMatch 的 PIMPL 接口
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	356040-356085	ok	[对齐条目23] toml_generator.h 配置生成器声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/toml_generator.h	356040-356085	声明输入 ELF/上下文/库/桩/MMIO/跳转表/补丁/性能原因并生成 toml 配置
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	356086-356538	ok	[对齐条目24] analysis_passes.cpp 静态分析实现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/analysis_passes.cpp	356086-356538	硬件 IO/MMI/自修改信号判定、跳转表模式与基址解析、Tarjan SCC 递归函数发现
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	356539-356618	ok	[对齐条目25] analyzer_main.cpp 分析器命令行入口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/analyzer_main.cpp	356539-356618	参数 input_elf/output_toml [sce_db_dir]，构造 ElfAnalyzer 分析并导出 toml
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	356619-356708	ok	[对齐条目26] elf_analysis_context.cpp 上下文实现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/elf_analysis_context.cpp	356619-356708	清空集合、建起点索引、清指令缓存与 find/findContaining 查找实现
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	356709-358577	ok	[对齐条目27] elf_analyzer.cpp 分析器主控实现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/elf_analyzer.cpp	356709-358577	ELF 加载、入口/库函数分类、解码、数据用途/补丁/CFG/跳转表/性能/递归/寄存器/签名分析、Ghidra map 导入
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	358578-358802	ok	[对齐条目28] function_classifier.cpp 分类规则实现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/function_classifier.cpp	358578-358802	内置 C 标准库名集合、运行时处理器/SCE SDK/内核正则/API 前缀/可靠符号名综合判定库函数
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	358803-359602	ok	[对齐条目29] sce_symbol_scanner.cpp SCE 符号指纹匹配
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/sce_symbol_scanner.cpp	358803-359602	重定位类型/静态位/SHA-1 指纹、三叉树匹配、候选去重定选
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	359603-359848	ok	[对齐条目30] toml_generator.cpp 配置生成实现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/toml_generator.cpp	359603-359848	生成 general/stubs/entry_points/mmio/jump_tables/patches/performance 各段 toml
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	359849-359990	ok	[对齐条目31] iop_host.h IOP 宿主抽象接口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_host.h	359849-359990	路径/日志/记忆卡操作枚举与 IopHost 抽象基类：guest 读写/句柄/音频/路径翻译/宿主文件/记忆卡/guest 调用/日志
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	359991-360047	ok	[对齐条目32] iop_subsystem.h IOP 子系统接口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_subsystem.h	359991-360047	reset/模块加载/周期运行/RPC/SIF 传输/物理 RAM 管理/调试快照的 PIMPL 接口
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	360048-360209	ok	[对齐条目33] iop_types.h IOP 公共类型
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_types.h	360048-360209	GuestBuffer/GameIdentity/ModuleLoadResult/RpcAbi/RpcRequest/RpcResult/SifTransfer/DebugSnapshot 等类型定义
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	360210-360251	ok	[对齐条目34] ps2_path.h 路径解析
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/ps2_path.h	360210-360251	Ps2PathDevice/ParsedPs2Path 定义与 parsePs2Path、ps2PathLeafKey 解析归一化
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	360252-360766	ok	[对齐条目35] iop_cpu.cpp IOP MIPS 指令模拟
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_cpu.cpp	360252-360766	异常向量、取指解码、SPECIAL/REGIMM/分支跳转/ALU/访存/未对齐合并/LL-SC 与加载延迟槽模拟
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	360767-360815	ok	[对齐条目36] iop_cpu.h CPU 状态结构
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_cpu.h	360767-360815	IopCpuState(32 GPR/hi-lo/pc/COP0/加载延迟/挂起标志) 与 IopCpuCore 封装
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	360816-361566	ok	[对齐条目37] iop_kernel.cpp IOP 内核线程/信号量/事件
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_kernel.cpp	360816-361566	线程生命周期/优先级/延迟唤醒/信号量 P/V/事件标志 OR-AND/就绪调度
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	361567-361682	ok	[对齐条目38] iop_kernel.h 内核状态与结构
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_kernel.h	361567-361682	线程状态枚举、IopThread/Semaphore/EventFlag 结构与 map 存储、诊断遍历回调
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	361683-362182	ok	[对齐条目39] iop_memory.cpp IOP 内存/硬件/中断/SPU DMA
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_memory.cpp	361683-362182	RAM/Scratch/硬件寄存器读写归属、中断状态掩码控制、SPU0/1 DMA 触发、堆分配释放
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	362183-362284	ok	[对齐条目40] iop_memory.h 内存常量与结构
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_memory.h	362183-362284	RAM/Scratch/硬件/SPU2/SIF/堆地址常量、Allocation/DmaStart 与私有成员、探针导出
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	362285-363042	ok	[对齐条目41] iop_cdvd.cpp CDVD 导入与虚拟 ISO
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_cdvd.cpp	362285-363042	CDVD 命令分发、虚拟 ISO 建树/目录记录/卷描述符/扇区读取与文件搜索
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363043-363092	ok	[对齐条目42] iop_cdvd.h CDVD 接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_cdvd.h	363043-363092	CompletionCallback 与 IopCdvd PIMPL 接口 reset/dispatchImport/takeCompletionCallback
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363093-363153	ok	[对齐条目43] iop_heaplib.cpp IOP 堆库导入
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_heaplib.cpp	363093-363153	CreateHeap/DeleteHeap/malloc/free/最大空闲/块大小查询，复用 IopMemory 分配器
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363154-363180	ok	[对齐条目44] iop_heaplib.h 堆库接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_heaplib.h	363154-363180	IopHeaplib 持 IopMemory 引用，仅 dispatchImport
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363181-363382	ok	[对齐条目45] iop_imports.cpp 导入导出表注册解析
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_imports.cpp	363181-363382	JR ra+LUI stub 解码、导出表注册、主版本匹配/序数解析、重启库模式、区间擦除
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363383-363439	ok	[对齐条目46] iop_imports.h 导入注册表声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_imports.h	363383-363439	IopImportCall/ExportLibrary 结构与 IopImportRegistry 接口 map 存储
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363440-363656	ok	[对齐条目47] iop_intrman.cpp 中断处理器注册派发
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_intrman.cpp	363440-363656	注册/释放/使能/禁用中断、I_MASK/I_CTRL 操作、按预算执行处理器与 R16 探针快照
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363657-363700	ok	[对齐条目48] iop_intrman.h 中断接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_intrman.h	363657-363700	Handler 结构、m_handlers/m_enabled map 与探针导出函数声明
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363701-363798	ok	[对齐条目49] iop_ioman.cpp IOP 设备注册卸载
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_ioman.cpp	363701-363798	AddDrv 读设备描述符/调 init、DelDrv 按名查找调 deinit，设备表上限 16
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	363799-363837	ok	[对齐条目50] iop_ioman.h 设备接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_ioman.h	363799-363837	Device(address,gp,name) 结构与 m_devices vector、reset/dispatchImport 接口
SUMMARY	unit_44	693778/693778	50

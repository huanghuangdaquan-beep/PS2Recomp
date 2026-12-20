START	unit_13	2026-12-20 18:29:35
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	28887-28977	ok	agx 日记 round8：i3-4170+HD4400 实测现状、r7b 日志证据与第8轮待裁问题
DOC	_diag/agx_diary_round8.md	28887-28977	
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	28978-28985	ok	agx 续接提示：上条回复在重编译/VU1放大负载处截断，要求续写
DOC	_diag/agx_prompt_continue.md	28978-28985	1行续接提示：从截断处续写第2节剩余、第3节任务书与不确定项
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	28986-29058	ok	agx prompt r9 step0：第9轮 G0 任务书草案呈报总指挥裁定
DOC	_diag/agx_prompt_r9_step0.md	28986-29058	三墙算术 T0=750/T1=261/T2=211ms，列 R9-1 HW_RT M2 至 R9-6 压测与 G0-G4 门禁
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29059-29200	ok	agx prompt r9 step1：G1 数据集呈报+为什么只有3帧求裁
DOC	_diag/agx_prompt_r9_step1.md	29059-29200	obs3 战斗窗36.6k-49.2k prims/帧，HW白名单0覆盖，upd 101-106ms/帧，zeroPkt=图像上传
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29201-29226	ok	agx prompt r9 vc ringcrash：RING=1 启动急报与 COMPARE 复验顺序请裁
DOC	_diag/agx_prompt_r9_vc_ringcrash.md	29201-29226	
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29227-29259	ok	agx prompt round7：请专家基于日志与战神文档给根因排序与改造Top5-7
DOC	_diag/agx_prompt_round7.md	29227-29259	i3-4170+HD4400 3-4FPS，vfunc 114624次，列6问：根因排序/借鉴手段/batching评估/VU1 AOT/老机优化/工具集
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29260-29273	ok	agx prompt round7b：补充精确数字后收窄结论
DOC	_diag/agx_prompt_round7b.md	29260-29273	55.6us/prim、B≈1-2 闭区间bbox必相交；列 A-D：提交墙/合并Draw陷阱/隐藏入口/Top5清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29274-29284	ok	agx prompt round8b：area 口径核实后的补充提问
DOC	_diag/agx_prompt_round8b.md	29274-29284	rea 确为 bbox 像素面积；问区分CPU驱动vs GPU原子墙实验、硬件RT里程碑、低风险免画规则
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29285-29302	ok	agx prompt round9 code：源码级根因分析报告要求
DOC	_diag/agx_prompt_round9_code.md	29285-29302	要求按文件/函数/行号列根因链、疑似bug表、6子代理分工、最小验证路径与代码确认清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29303-29310	ok	agx prompt round9 continue：截断处续写
DOC	_diag/agx_prompt_round9_continue.md	29303-29310	1行续接：从疑似bug表第4行续写 vu1/内存/运行时/热点函数嫌疑与分工清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29311-29381	ok	agx reply r9 step0：总指挥 G0 裁定条件通过
DOC	_diag/agx_reply_r9_step0.md	29311-29381	裁 HW_RT M2+环形上传主线对；禁120s/presents口径；列HW_RT 6坑、单写者边界、验收指标
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29382-29431	ok	agx reply r9 step1：总指挥 G1 有条件放行 G2
DOC	_diag/agx_reply_r9_step1.md	29382-29431	W1/W2 主次对；纠正无250ms漏计；白名单放行COLCLAMP+ABEkind1+FGE+ATST=ALWAYS；B3禁跳reg写
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29432-29467	ok	agx reply r9 vc ringcrash：崩溃码纠偏回执
DOC	_diag/agx_reply_r9_vc_ringcrash.md	29432-29467	-1073741510=0xC000013A Ctrl-C退出非内存崩溃；否决MiniDump；R9-2 upd降78.5%
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29468-29581	ok	agx reply round7：3-4FPS根因排序与Top6改造
DOC	_diag/agx_reply_round7.md	29468-29581	首因GS提交墙61.7us/draw占98.9%；列动态顶点环/VU1 AOT/关忙等/PGO-LTCG等6项与WPR/RenderDoc工具
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29582-29672	ok	agx reply round7b：提交墙确认与Top5清单
DOC	_diag/agx_reply_round7b.md	29582-29672	确认提交墙B≈1-2；UAV RMW像素序竞争是合并Draw最大陷阱；5代理分工含隐藏入口补注册与COP1补齐
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29673-29766	ok	agx reply round8 neon：双墙诊断与R8-1~R8-4任务书
DOC	_diag/agx_reply_round8_neon.md	29673-29766	2.3万图元/帧 avgBatch1.044；NULL_PS探针拆CPU/GPU墙；R8-2硬件RT fast-path vs 精确不相交合批
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29767-29892	ok	agx reply round8 neon final：完整两段 Neon 回复（结论+任务书）
DOC	_diag/agx_reply_round8_neon_final.md	29767-29892	SubmitRun 占86-93%；R8-1 NULL_PS/PRIM_DIAG 定性，R8-2 硬件RTV+DSV 快路径整run单Draw，R8-3 去slotCb
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29893-29940	ok	agx reply round8 neon true：结论段与算术核对（截断于异常数据）
DOC	_diag/agx_reply_round8_neon_true.md	29893-29940	同 Neon 结论：2.3-3.1万图元/帧存放大嫌疑；draw 9.78µs/draw、upd 1.69µs/draw 账本
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	29941-30018	ok	agx reply round8 neon true cont：异常辨析+R8-1~R8-4 任务书续段
DOC	_diag/agx_reply_round8_neon_true_cont.md	29941-30018	异常A/B 排查 DMA 链重复/XGKICK-ITOP 翻转；R8-2 懒同步脏标记 rtDirty/vramFbDirty，整run DrawInstanced(3,count)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	30019-30092	ok	agx reply round8b neon：bbox 口径修正+硬件RT里程碑+免画规则
DOC	_diag/agx_reply_round8b_neon.md	30019-30092	area=bbox面积每图元约251px高估2-10倍；PERF_PROBE 0/1/2 三档拆墙；HW_RT 3类同步屏障与6条放行白名单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	30093-30153	ok	agx reply round9 code：源码级根因链与疑似bug表前4行
DOC	_diag/agx_reply_round9_code.md	30093-30153	根因链 EE13-15ms/VU1 25-31ms/GS 256-275ms；表列 SubmitRun/runBatch/slotCb/fillPrimFields/gs_frontend 嫌疑与判据
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	30154-30224	ok	agx reply round9 code cont：排查表续行+6子代理分工+验证路径
DOC	_diag/agx_reply_round9_code_cont.md	30154-30224	续表 vu1_func.inc/ps2_memory/0x4e6e10/0x3b2c00/ps2_runtime；B1-B5+Critic 单写者分工与 R8-1a/b/c 定性路径
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	30225-30357	ok	agx reply round9 code final：两段合并的完整源码分析（结论/分工/增补条目）
DOC	_diag/agx_reply_round9_code_final.md	30225-30357	合并版根因链+bug表+6代理分工；阶段1定性(NULL_PS/GS_AUDIT/CPU光栅对照)、阶段2破墙(R8-3/R8-2 目标18-30FPS)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	30358-31277	ok	Critic 红队独立审查报告：洋红失败链、对照战神文档、W1-W4 抽查、三四轮集成复核
DOC	_diag/critic_report.md	30358-31277	整屏洋红=host帧copy失败fallback；降级链 DX11→WARP→CPU GS、present 失败静默回落 Vulkan；4 组实测 kicks/prims/pixels 全 0，EE 停滞未修
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	31278-31550	ok	第五轮红队复核：EE/SREG31 握手、SG2 回退、GS kick 与增量补丁复核
DOC	_diag/critic_report_r5.md	31278-31550	SREG 镜像 0x76A6C0→0x718FC0 修复后 EE 越过轮询点、kicks 0→3324、46s 出 Sony logo；SG2 HLE 时序风险与 SREG stub 残留待闭环
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	31551-31875	ok	重编译器代码生成优化报告 Builder#3：PC 写回削减 emitter 改动 + 幂等后处理脚本
DOC	_diag/opt_codegen_report.md	31551-31875	纯 ALU 直线指令延迟写 ctx->pc，开关 PS2X_CODEGEN_PC_DEFER=1 默认关；脚本 T1/T2/T3 三类删 pc 写，子集可删 20.7%；未全量构建未 apply
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	31876-32184	ok	蜂群 Critic 红队审查（opt 热路径批次）：DX11/VU1/EE/codegen/Extra 五战区逐行复核
DOC	_diag/opt_critic_report.md	31876-32184	五战区代码级 PASS，但运行时等价闸门均未关闭；B3 头文件/probe_ae 披露失实需更正；基线墙钟在 vif1_fence/gs_backpressure
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	32185-32299	ok	DX11 GS 提交热路径优化报告（战区1）：逐图元 16 次 D3D11 调用改整批 DrawInstanced
DOC	_diag/opt_dx11_report.md	32185-32299	kMaxBatchPrims=64、primsBuf 20480B；同模板 memcmp 320B + 不相交 bbox 同批；PS2X_DX11_BATCH/MAX 回退；HLSL VS/PS 编译通过
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	32301-32581	ok	EE 主线程热路径优化报告（Builder#2）：profiler 计时批处理 + RDRAM 内存快路径
DOC	_diag/opt_ee_report.md	32301-32581	dispatchGuestBranch 逐次 LOCK XADD 改 256 次线程内累加；ps2FastRdamOffset 为 translateAddress 严格子集；PS2X_EE_FAST/MEM_FAST=0 回退；两 TU 编译 exit 0
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	32582-32795	ok	Builder#4 额外热点扫荡：SPU2 AutoDMA/mixer、SDL staging、GS 前端原子与探针门控
DOC	_diag/opt_extra_report.md	32582-32795	SPU2 位级等价批量拷贝+静态缓冲复用；DX11 激活跳冗余 staging 全帧拷贝；RD latch/CO 探针 sticky 门控；四 TU exit 0；瓶颈不在此三路
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	32797-32931	ok	VU1/VIF1 热路径优化报告（Builder#1）：TLS/unit 索引缓存、vw::Iter 死存储、Q/I 惰性归一化
DOC	_diag/opt_vu_report.md	32797-32931	processVIF1Data 顶部缓存 worker/trace 不变量；VU unit 索引 run 前缓存；upper 未用 q/i 跳过纯位变换归一化；PS2X_VIF1_FAST/VU_FAST=0 完整回退
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	32934-32979	ok	第10轮问题台账：28 条全量建档（涉 23 文件，含 6 个重复批处理快照）
DOC	_diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md	32934-32979	28 条按 ID 列文件/严重度/问题/负责人/状态；01 BEQL 延迟槽、02 JALR rd=0、03 EeScheduler 悬空 GS、06 bbox 相交拆批、15 VIF0 解包；G1 复现后双通道批准
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	32981-33012	ok	R10 G0 修订2版 Gemini 复审回执：6 项通道 B 修订逐条核准
DOC	_diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md	32981-33012	裁定通过并放行 6 子代理进 G1；ZMSK=0 安全优先、配置正确性验收、G1 只读边界、写者零重叠、原子锁与送达校验、口径收敛
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33014-33051	ok	R10 B4 G1-S1 双通道自检与基线证据回执
DOC	_diag/r10_attach/165105_28661c_4_r10_b4_g1-s1_reply_gemini.md	33014-33051	git HEAD cb0e586a、porcelain 17 行；PS2Recomp 子模块 4a2cbbb9 无指针漂移、工作树 27 行脏；ctest -N Total Tests:0；范围 4/4/57/4=69；裁决通过放行 B4
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33053-33280	ok	B4 G1-S2 只读分析证据 v4：问题 02/03/04/11/12/13/14/19/27/28 源码与测试复跑
DOC	_diag/r10_attach/165105_3e5896_8_r10_b4_g1-s2_evidence_v4.md	33053-33280	JALR 先锁存后写回零寄存器丢弃；EeScheduler detached worker 悬空 GS 静态风险；fps/ft/gt 口径核实；探针编译违约已剔除；启动脚本环境耦合矛盾
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33287-33303	ok	GPT-6.1 Terra R10 G0 修订2版放行回执（777B/11 行）
DOC	_diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md	33287-33303	裁定通过并放行 6 子代理进 G1；核对 Gemini 回执 4 Neon COMPLETED 同意 M2 安全回退；G1 不翻默认不改业务语义
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33305-33349	ok	B4 G1-S2 Gemini 复审回执：v4 证据通过并放行至 G1 Gate 汇总
DOC	_diag/r10_attach/165105_e95ae3_6_r10_b4_g1-s2_reply_gemini.md	33305-33349	六项更正核验到位：探针自认剔除、长帧新帧按完整代码更正、03 条件风险复现未完成、证据限定统一、脚本设置与生效区分、ft 窗口口径闭环
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33351-33376	ok	B4 G1-S1 GPT-6.1 Terra 回执：范围口径通过，双通道原始 JSON 身份校验待核验
DOC	_diag/r10_attach/165105_f98ea2_5_r10_b4_g1-s1_reply_gpt.md	33351-33376	范围 4/4/57/4=69、台账 ID 02/03/04/11/12/13/14/19/27/28；17 状态行≠变更文件数；§7.3 通道B 原始 JSON 身份字段未可核验，门禁保持未放行
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33378-33566	ok	B1 G1-S2 只读分析证据 v3：台账 06/07/08/09、RING 安全论证、上传/slotCb、M2 rev2 快核
DOC	_diag/r10_attach/165352_14548c_7_r10_b1_g1-s2_evidence.md	33378-33566	bbox 拆批/回退原因码/Draw(4,0) 语义/legacy 模板诊断；RING Desc MISC 与 CPU_ACCESS 规范冲突；容量边界压测；M1 拒绝清单与 M2 rev3 返工清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33568-33705	ok	B1 G1-S2 提交 prompt（任务书引用+台账分析+写权边界+§7.3 门禁记录标准）
DOC	_diag/r10_attach/165352_40d365_8_r10_b1_g1-s2_prompt.md	33568-33705	与 evidence 同内容的提交 prompt；列排外绝对路径；Gemini 回执以 requestId/responseId 标识、不得与历史备份拼接；GPT JSON 须 model/answerTier/response 非空
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33717-33752	ok	B1 G1-S2 Gemini 复审回执：通过，放行进 Step 3/G1 收尾（须同批次 GPT 回执有效）
DOC	_diag/r10_attach/165352_8cf8b5_5_r10_b1_g1-s2_reply_gemini.md	33717-33752	分析完备口径准确；RING 创建合法性/生命周期/压测闭环扎实；M2 快核完备无越界；G2 前置项含 Debug Layer 实测、NO_OVERWRITE 探测、后缀重提 CMP_DETAIL、新 SURVEY 联合状态键
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33764-34117	ok	B3 G1-S2 只读证据 v2：VIF0 解包三层分级、线程归属映射、VU1 约束现状、VIF0 复现测试规格
DOC	_diag/r10_attach/165747_13d04d_6_r10_b3_g1-s2_evidence_v2.md	33764-34117	VIF0 写入门禁 vl==0、窄格式条件性风险 R1-R5；四线程 g_waitTicks 归属；LAZY_UNDO design-only skeleton；V4-5 位布局待 oracle；T1-T14 测试规格
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34139-34196	ok	第10轮 G1 只读基线快照（副总控官）：HEAD/porcelain/exe/14 文件 SHA256 基线
DOC	_diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md	34139-34196	HEAD cb0e586a(PR#28 scenery-shadows)、porcelain 17 行、exe 173,209,600B SHA F4844031、ctest 0；14 关键源码 SHA256 基线 G1 结束复核不得变化
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34198-34240	ok	B3 G1-S2 Gemini 复审回执：通过，放行 G1 Gate 汇总
DOC	_diag/r10_attach/165747_f76bdc_7_r10_b3_g1-s2_reply_gemini.md	34198-34240	T1-T14 规格可落地无越权；g_waitTicks[3]/producer_blocks 双侧生产者混合改标待核实；三层分级严谨；坚守 G1 只读不编译不运行
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34277-34320	ok	B4 G1-S2 Gemini 复审回执（第二副本，requestId r_69ebf845...）：通过放行 G1 Gate
DOC	_diag/r10_attach/165953_e6382f_6_r10_b4_g1-s2_reply_gemini.md	34277-34320	与前版 B4 v4 回执同结论：JALR/PresentLatch/fps-ft-gt/stats/wait/run.ps1/bat-main 矛盾逐项核验；六项更正到位；探针编译自认剔除
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33282-33286	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/165105_46a511_1_第10轮蜂群优化任务书（G0修订2版）.md	33282-33286	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33707-33711	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/165352_7ef0a5_6_r10_issue_ledger.md	33707-33711	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33712-33716	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/165352_875d43_1_第10轮蜂群优化任务书（G0修订2版）.md	33712-33716	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33754-33758	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/165352_95b5b7_2_r10_g0_rev2_reply_gemini.md	33754-33758	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	33759-33763	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/165352_c34b39_3_r10_g0_rev2_followup_gpt61.md	33759-33763	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34119-34123	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/165747_1ad8f0_2_r10_g0_rev2_reply_gemini.md	34119-34123	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34124-34128	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/165747_7aa09f_3_r10_g0_rev2_followup_gpt61.md	34124-34128	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34129-34133	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/165747_a7fb2b_4_r10_issue_ledger.md	34129-34133	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34134-34138	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/165747_d96be0_1_第10轮蜂群优化任务书（G0修订2版）.md	34134-34138	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34242-34246	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_f98ea2_5_r10_b4_g1-s1_reply_gpt.md
DOC	_diag/r10_attach/165953_433804_5_r10_b4_g1-s1_reply_gpt.md	34242-34246	重复副本：逐字节一致于 _diag/r10_attach/165105_f98ea2_5_r10_b4_g1-s1_reply_gpt.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34247-34251	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/165953_4d030a_2_r10_g0_rev2_reply_gemini.md	34247-34251	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34252-34256	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/165953_5e7590_7_r10_issue_ledger.md	34252-34256	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34257-34261	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_3e5896_8_r10_b4_g1-s2_evidence_v4.md
DOC	_diag/r10_attach/165953_620acb_8_r10_b4_g1-s2_evidence_v4.md	34257-34261	重复副本：逐字节一致于 _diag/r10_attach/165105_3e5896_8_r10_b4_g1-s2_evidence_v4.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34262-34266	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/165953_7fdc15_1_第10轮蜂群优化任务书（G0修订2版）.md	34262-34266	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34267-34271	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/165953_ccbd34_3_r10_g0_rev2_followup_gpt61.md	34267-34271	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34272-34276	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_28661c_4_r10_b4_g1-s1_reply_gemini.md
DOC	_diag/r10_attach/165953_d77fd1_4_r10_b4_g1-s1_reply_gemini.md	34272-34276	重复副本：逐字节一致于 _diag/r10_attach/165105_28661c_4_r10_b4_g1-s1_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34322-34326	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/170312_01b4c5_1_第10轮蜂群优化任务书（G0修订2版）.md	34322-34326	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34327-34331	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/170312_452ba1_3_r10_g0_rev2_followup_gpt61.md	34327-34331	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34332-34336	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/170312_5e5400_2_r10_g0_rev2_reply_gemini.md	34332-34336	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34337-34376	ok	本段只读档案条目，详见正文
DOC	_diag/r10_attach/170312_61244d_5_r10_b1_g1-s2_reply_gemini.md	34337-34376	本段只读档案条目，详见正文
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34377-34553	ok	本段只读档案条目，详见正文
DOC	_diag/r10_attach/170312_d70416_8_r10_b1_g1-s2_prompt.md	34377-34553	B1 G1-S2 提交 prompt：台账06-09 源码实证+RING 安全论证+M2 rev2 快核；只读不改码，含 §7.3 双通道身份核验标准
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34554-34558	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/170312_f2965c_6_r10_issue_ledger.md	34554-34558	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34559-34806	ok	本段只读档案条目，详见正文
DOC	_diag/r10_attach/170312_f8c002_7_r10_b1_g1-s2_evidence.md	34559-34806	B1 G1-S2 只读证据第4版：bbox 拆批/回退脏页/Draw(4,0) 语义/legacy 模板诊断；RING Desc 规范冲突、生命周期链、5 压测规格；M1 拒绝清单与 rev3 返工清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34807-34811	dup	B1 G1-S2 提交 prompt：台账06-09 源码实证+RING 安全论证+M2 rev2 快核；只读不改码，含 §7.3 双通道身份核验标准
DOC	_diag/r10_attach/170345_29c13a_8_r10_b1_g1-s2_prompt.md	34807-34811	B1 G1-S2 提交 prompt：台账06-09 源码实证+RING 安全论证+M2 rev2 快核；只读不改码，含 §7.3 双通道身份核验标准
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34812-34816	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/170345_5d22c0_6_r10_issue_ledger.md	34812-34816	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34817-34821	dup	重复副本：逐字节一致于 _diag/r10_attach/170312_61244d_5_r10_b1_g1-s2_reply_gemini.md
DOC	_diag/r10_attach/170345_863cc0_5_r10_b1_g1-s2_reply_gemini.md	34817-34821	重复副本：逐字节一致于 _diag/r10_attach/170312_61244d_5_r10_b1_g1-s2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34822-34826	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/170345_8fa1eb_3_r10_g0_rev2_followup_gpt61.md	34822-34826	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34827-34831	dup	B1 G1-S2 只读证据第4版：bbox 拆批/回退脏页/Draw(4,0) 语义/legacy 模板诊断；RING Desc 规范冲突、生命周期链、5 压测规格；M1 拒绝清单与 rev3 返工清单
DOC	_diag/r10_attach/170345_b2808e_7_r10_b1_g1-s2_evidence.md	34827-34831	B1 G1-S2 只读证据第4版：bbox 拆批/回退脏页/Draw(4,0) 语义/legacy 模板诊断；RING Desc 规范冲突、生命周期链、5 压测规格；M1 拒绝清单与 rev3 返工清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34832-34836	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/170345_b54098_1_第10轮蜂群优化任务书（G0修订2版）.md	34832-34836	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34837-34841	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/170345_f2e950_2_r10_g0_rev2_reply_gemini.md	34837-34841	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34842-34846	dup	B1 G1-S2 提交 prompt：台账06-09 源码实证+RING 安全论证+M2 rev2 快核；只读不改码，含 §7.3 双通道身份核验标准
DOC	_diag/r10_attach/170420_25c1f6_8_r10_b1_g1-s2_prompt.md	34842-34846	B1 G1-S2 提交 prompt：台账06-09 源码实证+RING 安全论证+M2 rev2 快核；只读不改码，含 §7.3 双通道身份核验标准
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34847-34851	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/170420_4774b7_3_r10_g0_rev2_followup_gpt61.md	34847-34851	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34852-34856	dup	B1 G1-S2 只读证据第4版：bbox 拆批/回退脏页/Draw(4,0) 语义/legacy 模板诊断；RING Desc 规范冲突、生命周期链、5 压测规格；M1 拒绝清单与 rev3 返工清单
DOC	_diag/r10_attach/170420_55f993_7_r10_b1_g1-s2_evidence.md	34852-34856	B1 G1-S2 只读证据第4版：bbox 拆批/回退脏页/Draw(4,0) 语义/legacy 模板诊断；RING Desc 规范冲突、生命周期链、5 压测规格；M1 拒绝清单与 rev3 返工清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34857-34861	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/170420_675946_6_r10_issue_ledger.md	34857-34861	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34862-34866	dup	重复副本：逐字节一致于 _diag/r10_attach/170312_61244d_5_r10_b1_g1-s2_reply_gemini.md
DOC	_diag/r10_attach/170420_74389c_5_r10_b1_g1-s2_reply_gemini.md	34862-34866	重复副本：逐字节一致于 _diag/r10_attach/170312_61244d_5_r10_b1_g1-s2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34867-34871	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/170420_c58b1c_2_r10_g0_rev2_reply_gemini.md	34867-34871	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34872-34876	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/170420_d2f787_1_第10轮蜂群优化任务书（G0修订2版）.md	34872-34876	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34877-34881	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/170607_0450e5_1_第10轮蜂群优化任务书（G0修订2版）.md	34877-34881	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34882-34886	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/170607_12e94f_3_r10_g0_rev2_followup_gpt61.md	34882-34886	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34887-34891	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/170607_2fd99f_2_r10_g0_rev2_reply_gemini.md	34887-34891	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34892-34896	dup	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
DOC	_diag/r10_attach/170607_35d2f3_5_r10_g1_baseline_snapshot.md	34892-34896	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34897-34947	ok	本段只读档案条目，详见正文
DOC	_diag/r10_attach/170607_43e33c_7_r10_b3_g1-s2_reply_gemini.md	34897-34947	B3 回执打回版：§7.3 用例表 3 处编码自相矛盾+1 处对齐口径待明示；T1-T7 cmd 字/字节序、T2 期望值、T10 STCYCL 移位须修正后重交
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34948-34952	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/170607_a5c242_4_r10_issue_ledger.md	34948-34952	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	34953-35330	ok	本段只读档案条目，详见正文
DOC	_diag/r10_attach/170607_cb5697_6_r10_b3_g1-s2_evidence_v2.md	34953-35330	B3 证据 v2：VIF0 三层分级 F1-F8；四线程 g_waitTicks 归属；LAZY_UNDO design-only；T1-T15 测试规格与 oracle 分级；F8 STROW/STCOL 捕获未用
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35331-35335	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/170636_1ea040_4_r10_issue_ledger.md	35331-35335	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35336-35340	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/170636_6697d9_2_r10_g0_rev2_reply_gemini.md	35336-35340	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35341-35345	dup	B3 回执打回版：§7.3 用例表 3 处编码自相矛盾+1 处对齐口径待明示；T1-T7 cmd 字/字节序、T2 期望值、T10 STCYCL 移位须修正后重交
DOC	_diag/r10_attach/170636_897fa2_7_r10_b3_g1-s2_reply_gemini.md	35341-35345	B3 回执打回版：§7.3 用例表 3 处编码自相矛盾+1 处对齐口径待明示；T1-T7 cmd 字/字节序、T2 期望值、T10 STCYCL 移位须修正后重交
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35346-35350	dup	B3 证据 v2：VIF0 三层分级 F1-F8；四线程 g_waitTicks 归属；LAZY_UNDO design-only；T1-T15 测试规格与 oracle 分级；F8 STROW/STCOL 捕获未用
DOC	_diag/r10_attach/170636_9fa7dc_6_r10_b3_g1-s2_evidence_v2.md	35346-35350	B3 证据 v2：VIF0 三层分级 F1-F8；四线程 g_waitTicks 归属；LAZY_UNDO design-only；T1-T15 测试规格与 oracle 分级；F8 STROW/STCOL 捕获未用
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35351-35355	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/170636_c79782_1_第10轮蜂群优化任务书（G0修订2版）.md	35351-35355	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35356-35360	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/170636_cd1396_3_r10_g0_rev2_followup_gpt61.md	35356-35360	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35361-35365	dup	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
DOC	_diag/r10_attach/170636_d73a87_5_r10_g1_baseline_snapshot.md	35361-35365	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35366-35370	dup	B3 回执打回版：§7.3 用例表 3 处编码自相矛盾+1 处对齐口径待明示；T1-T7 cmd 字/字节序、T2 期望值、T10 STCYCL 移位须修正后重交
DOC	_diag/r10_attach/170711_308df0_7_r10_b3_g1-s2_reply_gemini.md	35366-35370	B3 回执打回版：§7.3 用例表 3 处编码自相矛盾+1 处对齐口径待明示；T1-T7 cmd 字/字节序、T2 期望值、T10 STCYCL 移位须修正后重交
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35371-35375	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/170711_59ce3e_1_第10轮蜂群优化任务书（G0修订2版）.md	35371-35375	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35376-35380	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/170711_6ba5ed_2_r10_g0_rev2_reply_gemini.md	35376-35380	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35381-35385	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/170711_846f72_3_r10_g0_rev2_followup_gpt61.md	35381-35385	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35386-35390	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/170711_897a04_4_r10_issue_ledger.md	35386-35390	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35391-35395	dup	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
DOC	_diag/r10_attach/170711_c3103e_5_r10_g1_baseline_snapshot.md	35391-35395	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35396-35400	dup	B3 证据 v2：VIF0 三层分级 F1-F8；四线程 g_waitTicks 归属；LAZY_UNDO design-only；T1-T15 测试规格与 oracle 分级；F8 STROW/STCOL 捕获未用
DOC	_diag/r10_attach/170711_eaa040_6_r10_b3_g1-s2_evidence_v2.md	35396-35400	B3 证据 v2：VIF0 三层分级 F1-F8；四线程 g_waitTicks 归属；LAZY_UNDO design-only；T1-T15 测试规格与 oracle 分级；F8 STROW/STCOL 捕获未用
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35401-35405	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/171032_047dcf_1_第10轮蜂群优化任务书（G0修订2版）.md	35401-35405	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35406-35785	ok	本段只读档案条目，详见正文
DOC	_diag/r10_attach/171032_2e875f_6_r10_b3_g1-s2_evidence_v2.md	35406-35785	B3 证据 v2 修正版：cmd 字统一 u32+LE 字节流，消费长度分有效载荷/32位对齐两口径；STCYCL cycle=(WL<<8)|CL；T1-T15 分级 oracle 边界
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35786-35790	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/171032_37e5d7_2_r10_g0_rev2_reply_gemini.md	35786-35790	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35791-35795	dup	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
DOC	_diag/r10_attach/171032_58122e_5_r10_g1_baseline_snapshot.md	35791-35795	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35796-35800	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/171032_8246f5_3_r10_g0_rev2_followup_gpt61.md	35796-35800	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35801-35846	ok	本段只读档案条目，详见正文
DOC	_diag/r10_attach/171032_9c101e_7_r10_b3_g1-s2_reply_gemini.md	35801-35846	B3 回执通过版：前次 4 项纠偏全部到位，只读分析/归属/分层严谨；裁定通过放行 G1 Gate 汇总
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35847-35851	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/171032_9de5d0_4_r10_issue_ledger.md	35847-35851	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35852-35856	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/171046_036644_4_r10_issue_ledger.md	35852-35856	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35857-35861	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/171046_5073fc_3_r10_g0_rev2_followup_gpt61.md	35857-35861	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35862-35866	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/171046_6c3542_1_第10轮蜂群优化任务书（G0修订2版）.md	35862-35866	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35867-35871	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/171046_baee0f_2_r10_g0_rev2_reply_gemini.md	35867-35871	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35872-35876	dup	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
DOC	_diag/r10_attach/171046_c46510_5_r10_g1_baseline_snapshot.md	35872-35876	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35877-35881	dup	B3 回执通过版：前次 4 项纠偏全部到位，只读分析/归属/分层严谨；裁定通过放行 G1 Gate 汇总
DOC	_diag/r10_attach/171046_e2ca4d_7_r10_b3_g1-s2_reply_gemini.md	35877-35881	B3 回执通过版：前次 4 项纠偏全部到位，只读分析/归属/分层严谨；裁定通过放行 G1 Gate 汇总
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35882-35886	dup	B3 证据 v2 修正版：cmd 字统一 u32+LE 字节流，消费长度分有效载荷/32位对齐两口径；STCYCL cycle=(WL<<8)|CL；T1-T15 分级 oracle 边界
DOC	_diag/r10_attach/171046_f7e9d8_6_r10_b3_g1-s2_evidence_v2.md	35882-35886	B3 证据 v2 修正版：cmd 字统一 u32+LE 字节流，消费长度分有效载荷/32位对齐两口径；STCYCL cycle=(WL<<8)|CL；T1-T15 分级 oracle 边界
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35887-35891	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
DOC	_diag/r10_attach/171143_0bbf28_4_r10_issue_ledger.md	35887-35891	重复副本：逐字节一致于 _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35892-35896	dup	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
DOC	_diag/r10_attach/171143_5b2327_1_第10轮蜂群优化任务书（G0修订2版）.md	35892-35896	重复副本：逐字节一致于 第10轮蜂群优化任务书（G0修订2版）.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35897-35901	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
DOC	_diag/r10_attach/171143_99f125_3_r10_g0_rev2_followup_gpt61.md	35897-35901	重复副本：逐字节一致于 _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35902-35906	dup	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
DOC	_diag/r10_attach/171143_9ce4ff_2_r10_g0_rev2_reply_gemini.md	35902-35906	重复副本：逐字节一致于 _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35907-35911	dup	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
DOC	_diag/r10_attach/171143_a2af42_5_r10_g1_baseline_snapshot.md	35907-35911	重复副本：逐字节一致于 _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35912-35916	dup	B3 证据 v2 修正版：cmd 字统一 u32+LE 字节流，消费长度分有效载荷/32位对齐两口径；STCYCL cycle=(WL<<8)|CL；T1-T15 分级 oracle 边界
DOC	_diag/r10_attach/171143_aff025_6_r10_b3_g1-s2_evidence_v2.md	35912-35916	B3 证据 v2 修正版：cmd 字统一 u32+LE 字节流，消费长度分有效载荷/32位对齐两口径；STCYCL cycle=(WL<<8)|CL；T1-T15 分级 oracle 边界
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35917-35921	dup	B3 回执通过版：前次 4 项纠偏全部到位，只读分析/归属/分层严谨；裁定通过放行 G1 Gate 汇总
DOC	_diag/r10_attach/171143_cf1121_7_r10_b3_g1-s2_reply_gemini.md	35917-35921	B3 回执通过版：前次 4 项纠偏全部到位，只读分析/归属/分层严谨；裁定通过放行 G1 Gate 汇总
FINDING	战斗窗 36.6k-49.2k prims/帧，avgBatch=1.044，ovl≈97% 闭区间 bbox 重叠致几乎逐图元 DrawInstanced(4,1)，每 draw 7.7-9.78µs	档案 29104/29149/29695
FINDING	三墙拆分：W1 draw 320-340ms/帧；W2 upd 101-106ms/帧（runSlots 58-79 + slotCb Map/Unmap 12-15）；W3 push/bind 约15ms	档案 29173-29175
FINDING	战斗场景 100% COLCLAMP=1、97% FGE、99.98% ABE(kind1)、64% ATE；首版 surveySafety 白名单覆盖率 0.00%	档案 29115/29121/29130
FINDING	zeroPkt 93.6% 为 GIF 图像上传不占锁，快赢被否决；VU1 idle 33.6%，emptyKick 25.58% 全 regOnlyKick（写 GS 状态寄存器），严禁早退跳过	档案 29156-29157/29416
FINDING	R9-2 环形上传 upd 70.69→15.19 ms/present（降78.5%），presents 270→340；崩溃码 -1073741510=0xC000013A Ctrl-C 退出，非 0xC0000006 内存崩溃	档案 29458/29453
FINDING	HW_RT M1 被拒：3,178,412/3,319,422≈95.8% 因 zWrite 拒绝，0 批量；连续写同一 RWByteAddressBuffer 触发 Intel 驱动插 PIPE_CONTROL flush（UAV 隐式屏障）	档案 29003/29335
FINDING	三墙单帧算术：EE 13-15ms(4.5%)、VIF1/VU1 非GS 25-31ms(9%)、GS SubmitRun 256-275ms(86-93%)；负载真伪金标准=PCSX2 同抓 GS Dump 对照 Primitives/frame 与 MSCAL/MSCNT	档案 29800-29802/29825
FINDING	整屏洋红失败链：copyLatchedHostPresentationFrame 返回 false → UploadFrame 生成 255,0,255 的 640×512；降级链 DX11→WARP→CPU GS，DX11 present 失败静默回落 Vulkan，无玩家可见终态	档案 30374-30386/30717-30738
FINDING	§8.10 已证伪七件事不得重新包装收益：UBO 替代 uniform、GL 状态缓存、调色板图集、canonical 状态比较、TEXFLUSH no-op、TexSubImage 复用、提 GS worker 优先级	档案 30793-30801
FINDING	四组实测 kicks/prims/pixels 全 0，EE 停滞 0x004311f8 等，pmode=0x0；LNK4006 重复符号 g_diagMscalCount；ps2xSafeLog 初始化 check-then-set 竞态需 call_once	档案 31121/31090/31151-31153
FINDING	RING 规范冲突：BUFFER_STRUCTURED(MISC) 与 CPU_ACCESS_WRITE 放进同一 Desc，规范禁止并用；全文件未查 MapNoOverwriteOnDynamicBufferSRV；创建合法性先于 NO_OVERWRITE 合规性，未实测前不得视为安全可启用	档案 33475/34657-34658
FINDING	容量算术：16MiB 对齐后 16,776,960B/52,428 槽尾差 256B；32MiB 对齐后 33,554,240B/104,857 槽尾差 192B；单 run 512×320B=160KiB；后缀重提重复/遗漏须 CMP_DETAIL 逐帧验证	档案 33510/34720
FINDING	批处理正确性前提：同模板 memcmp 320B + 两两不相交闭区间 bbox；CT24/Z24 非原子 32 位 RMW 依赖像素→字单射须帧对比实证；Draw(4,0) 第二参是 StartVertexLocation 非实例数	档案 31907/31926/34411
FINDING	B3 VIF0：写入门禁 807 带 vl==0，源字节 843 照耗；STMASK/USN/STMOD/STROW/STCOL 写块未读；游戏命中状态标未验证；V4-5(0x6F/7F) 位布局无权威 oracle，禁止以仓库猜测填期望	档案 33864-33868/35513/35741
FINDING	G1 基线：HEAD cb0e586a(PR#28 scenery-shadows)；exe 173,209,600B SHA F4844031；ctest Total Tests:0；14 关键源码 SHA256 基线 G1 结束复核不得变化	档案 34148-34189
END	unit_13	2026-12-20 18:41:49	done	ARCLINE=124 DOC=124 FINDING=15 已读 28887-35921 共 7035 行/698856 字节；未读完项=0

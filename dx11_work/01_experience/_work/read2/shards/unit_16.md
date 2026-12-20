START	unit_16	2026-12-20 18:31:19
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51029-51224	ok	C1 红队审查报告：复算基线哈希/源码行号抽样/28条问题归属，0阻塞8注记，Gemini 4 Neon 放行进入 G1 Gate 汇总
DOC	_diag/r10_c1_g1-s2_report.md	51029-51224	C1 红队 S2 审查：五份 G1 报告证据完备性可接受，独立复算无硬阻塞，携带 N1-N8 注记与未验证清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51225-51265	ok	Gemini 回执：复核主仓/子模块/exe 基线锚点，通过放行 C1 进入 G2-0 逐项复核
DOC	_diag/r10_c1_g2-c1-s1_reply_gemini.md	51225-51265	4 Neon 回执：基线与五条件映射核验通过，正式裁定放行进入 G2-0 逐项复核
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51266-51277	ok	Gemini 回执 FAILED，code=1060 Precondition check failed，无正文裁决
DOC	_diag/r10_c1_g2-c1-s2_reply_gemini.md	51266-51277	4 Neon 调用失败：执行阶段 FAILED，服务端错误 1060 Precondition check failed
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51278-51345	ok	r10 全量通信日志：B1/B2/B3/B4/B5/B1R/B4R/C1/Deputy 各步 gemini/gpt 回执状态与 conversationId，17:25 起 GPT 全 SKIPPED
DOC	_diag/r10_comm_log.md	51278-51345	按时间戳登记各子代理各步回执通道、attempt、长度、conv 与失败原因；17:25 用户指令后 gpt=SKIPPED
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51346-51401	ok	Deputy G1 Gate 终裁：通过附条件放行 G2，列 B4违规处置、CTest 硬门禁、注记清零、未验证项红线与裁决纪律
DOC	_diag/r10_deputy_g1-gate_reply_gemini.md	51346-51401	G1 Gate 终裁通过附条件放行 G2；前置条件含 B5 CTest 注册、N1-N4/N6-N7 清零、未验证项实测闭合
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51402-51409	ok	通道自检提示词：唯一裁决通道 Gemini 4 Neon，仅回复 OK 不展开分析
DOC	_diag/r10_diag_gemini_only_prompt.md	51402-51409	Gemini-only 通道自检 prompt：要求只回 OK、不展开、不调工具
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51410-51420	ok	Gemini ping 诊断：WebChannel 超 180s 超时，未捕获事件载荷
DOC	_diag/r10_diag_gemini_ping_now.md	51410-51420	4 Neon webchannel ping：请求超 180s 超时，未收到事件载荷，无正文
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51421-51439	ok	Gemini smoke 自检：4 Neon COMPLETED，模型输出 OK，首字 10.1s
DOC	_diag/r10_diag_gemini_smoke.md	51421-51439	4 Neon smoke 自检通过：ROUTED->STREAMING->COMPLETED，模型输出 OK，首字 10.1s
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51440-51451	ok	hydrogen ping：4 Hydrogen fast HTTP 200 但 FAILED，code=1060 Precondition check failed
DOC	_diag/r10_diag_hydrogen_ping.md	51440-51451	4 Hydrogen (fast) http 通道：HTTP 200 但执行阶段 FAILED，1060 Precondition check failed
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51452-51463	ok	Gemini g2-ping2 回执 FAILED，code=1060 Precondition check failed
DOC	_diag/r10_diagtest_g2-ping2_reply_gemini.md	51452-51463	4 Neon ping2 失败：执行阶段 FAILED，1060 Precondition check failed
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51464-51475	ok	Gemini g2-ping3 回执 FAILED，code=1060 Precondition check failed
DOC	_diag/r10_diagtest_g2-ping3_reply_gemini.md	51464-51475	4 Neon ping3 失败：执行阶段 FAILED，1060 Precondition check failed
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51476-51487	ok	Gemini g2-ping 回执 FAILED，code=1060 Precondition check failed
DOC	_diag/r10_diagtest_g2-ping_reply_gemini.md	51476-51487	4 Neon ping 失败：执行阶段 FAILED，1060 Precondition check failed
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51488-51506	ok	Gemini gemtest 回执：4 Neon COMPLETED，模型输出 OK，首字 8.9s
DOC	_diag/r10_diagtest_gemtest_reply_gemini.md	51488-51506	4 Neon gemtest 自检通过：COMPLETED，模型输出 OK，conv=c_b6bdb6af3ce1a292
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51507-51785	ok	第10轮 G0 任务书呈报与「为什么只有3帧」诊断请求：现状基线、架构代码清单、8个核心问题、28条台账、六子代理编制、双通道请示SOP、验收红线
DOC	_diag/r10_g0_prompt_gemini.md	51507-51785	副总控官 G0 呈报：捉猴啦3亚洲版静态重编译在 i3-4170+HD4400 上 new_fps 0-1，请求诊断3帧根因、审分工门禁、裁定是否放行 G1
FINDING	目标机 Intel i3-4170(2C/4T)+HD4400(DX11.1 无Vulkan驱动)+12GB Win10；游戏《捉猴啦3》亚洲版 SCAJ_201.44 静态重编译；本轮目标 new_fps 0-1 升至 ≥10 FPS(冲刺15-20)	zhz3项目完整技术档案.md:51527-51528,51671
FINDING	obs3 战斗窗: gpuPrims 9,260,834 / gpuDraws 8,871,643 / avgBatch 1.044 / ovl 8,615,977(约97.1% 重叠拆批)，CPU 回退=0；draw 约320-340ms/帧、upd 约101-106ms、bind 约1.1-1.5ms	zhz3项目完整技术档案.md:51553,51570-51572
FINDING	PS2X_DX11_RING=1 单次 A/B: upd 70.69→15.19 ms/present(-78.5%)，presents 270→340(+26%)，尚未组合终验且默认关	zhz3项目完整技术档案.md:51545,51776
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51786-51793	ok	G0 续问 cont1：上条在总裁定标题后截断(仅64tok)，要求先输出第1节根因诊断时间预算与第2节逐条对错修正
DOC	_diag/r10_g0_prompt_gemini_cont1.md	51786-51793	续问：回复截断后要求分节补全，先出根因时间预算与 §3/§4/§1 逐条裁决，3-5 节下条再出
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51794-51801	ok	G0 续问 cont2：在 1.2 表格 fillPrimFields 处再次截断，要求从该处续出 1.2 剩余+1.3 主次因+第2节八问裁决
DOC	_diag/r10_g0_prompt_gemini_cont2.md	51794-51801	续问：1.2 表格 fillPrimFields 处截断，要求续出 1.2 剩余行、1.3 主次因症状及第2节八问裁决，约600-900字
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51802-51811	ok	G0 续问 cont3：要求继续第3节优化重点/优先序/验收口径/红线，约700-900字
DOC	_diag/r10_g0_prompt_gemini_cont3.md	51802-51811	续问第3节：后续优化重点、优先序、验收指标口径与红线；RUNBATCH/SKIP_EMPTY 是否入基线、M2 是否逐状态放行
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51812-51821	ok	G0 续问 cont4：要求输出第4节分工门禁裁决与第5节 G0 总裁定+6项硬清单并写全6条
DOC	_diag/r10_g0_prompt_gemini_cont4.md	51812-51821	续问最后两节：六子代理分工文件边界门禁裁决；G0 总裁定加修订6项硬清单逐条写全、是否放行 G1
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51822-51854	ok	GPT-6.1 Terra 通道 G0 呈报 prompt：随附6个文件，给关键事实速览，要求根因诊断/逐条裁决/路线红线/分工门禁/G0裁定
DOC	_diag/r10_g0_prompt_gpt61.md	51822-51854	GPT-6.1 Terra 总指挥 G0 prompt：附任务书/审查/两轮日志共6文件，速览 new_fps 0-1、97%拆批、~250ms未归因，要求五段式裁定
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51855-51874	ok	Gemini G0 回执：总裁定条件通过，修订6项硬清单后放行6子代理进 G1；本次仅出64tok 截断
DOC	_diag/r10_g0_reply_gemini.md	51855-51874	4 Neon 回执：G0 总裁定条件通过——修订6项硬清单并参考通道B意见后立即放行进 G1；本条仅64tok 即截断
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	51875-52080	ok	Gemini G0 合并回执(part1-4+rev_reply 内嵌)：根因时间预算分层、§3 八问逐条裁决、G1/G2/G3 优先序与红线、六子代理分工修订、G0 条件通过 6 项硬清单及复审放行
DOC	_diag/r10_g0_reply_gemini_combined.md	51875-52080	4 Neon G0 完整诊断：真实帧率仅0.2-1.5FPS；主因 W1 逐图元 Draw(97.1%拆批)；次因 W2 上传+前端切碎；M2 核心集合先行逐状态放行；条件通过后复审放行进 G1
FINDING	真实有效帧率仅 0.2-1.5 FPS：旧 3-5 FPS 是 SDL 250ms 心跳空刷混算；57 条 fps 中 45 次 new_fps=0、6 次=1；长帧 2309.4/3443.3/3890.4/4109.8/5832.8 ms	zhz3项目完整技术档案.md:51888-51891
FINDING	4138ms 战斗窗时间预算: W1 Draw+状态提交 ~1909ms(46.1%)；submit_ms 非cycRate 973ms(23.5%)；W2 slot 上传 ~689ms(16.7%)；前端 GIF 切分 548ms(13.2%)；EE+VU1/VIF1 仅1-4%；不存在 250ms 黑洞	zhz3项目完整技术档案.md:51896-51924
FINDING	主因 W1: UAV PS 无硬件光栅有序混合/深度，97.1% 图元触发 ovl 拆批退化为逐图元 DrawInstanced(4,1)，avgBatch=1.044；不切入 HW_RT M2 帧率上限锁死 2-3 FPS	zhz3项目完整技术档案.md:51898,51927
FINDING	PS2X_DX11_RING 默认大小已落地 32 MiB(非草案 4-8MB)；RING=1 实证 upd 降 78.5%(70.69→15.19 ms/present)，待与 PERSIST_RUN=1 合测	zhz3项目完整技术档案.md:51928,51936
FINDING	已证伪禁复活: RUNMERGE、ATST=NEVER 前端全跳、ZPKT_DEFER、VU1 emptyKick、DYNAMIC_RING=1、INST_SLOT=1；R9 实测 mergeableFlush=0、atstNeverKeep=0、regOnlyKick 本无顶点装配	zhz3项目完整技术档案.md:51938,51985
FINDING	M2 阶段A 核心96.72%: 3顶点 VS(z24/2^24,w=1)+CT32+PSMZ32 原生 D32_FLOAT 写深(ZMSK=0 走 DepthWriteMask=ALL+swizzle 回写)+ABE kind1(98.1%) D3D11.0 单 RTV 双源混合 SRC1_ALPHA/INV_SRC1_ALPHA；阶段B ~3.1%: ATE1/ATST0/AFAIL1→DepthWriteMask=ZERO	zhz3项目完整技术档案.md:51970-51972
FINDING	验收口径: new_fps ≥10(冲刺15-20)、ft p50/p95 ≤100ms；W2 upd ≤15ms/帧；M2 batches>0、覆盖≥80%、resolveHwRt≤10/帧、avgBatch≥20、gpuDraws/帧≤1500；G3 禁以标题/attract 屏冒充战斗窗	zhz3项目完整技术档案.md:51980-51982,51987
FINDING	退出码 -1073741510 实为 0xC000013A(STATUS_CONTROL_C_EXIT) 外部脚本终止，非页崩溃；禁改 main.cpp 加 MiniDump	zhz3项目完整技术档案.md:51942,51989
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52081-52109	ok	Gemini G0 回执 part1：口径纠正(真实0.2-1.5FPS)与 4138ms 窗时间预算表 W1 46.1%/②23.5%，条②在 fillPrimFields 处截断
DOC	_diag/r10_g0_reply_gemini_part1.md	52081-52109	4 Neon 诊断首段：真实帧率仅0.2-1.5FPS；W1 Draw+提交 ~1909ms 占46.1%，submit_ms 非cycRate 973ms 占23.5%，表②截断
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52110-52154	ok	Gemini G0 回执 part2：续表 W2 16.7%/前端13.2%/EE-VU1 1-4%，主次因症状分层，§3 八问逐条对错裁决
DOC	_diag/r10_g0_reply_gemini_part2.md	52110-52154	4 Neon：W2 slot上传 ~689ms(16.7%)、前端切分548ms(13.2%)；主因 W1 逐图元 Draw；八问裁决含 250ms 黑洞错、证伪项全删、退出码误判错
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52155-52205	ok	Gemini G0 回执 part3：G1/G2/G3 优先序、RUNBATCH/SKIP_EMPTY 实验基线冻结默认、验收指标口径与五条红线
DOC	_diag/r10_g0_reply_gemini_part3.md	52155-52205	4 Neon：G1 收口验证、G2 M2 核心集合先行逐状态放行、G3 实战 A/B；RUNBATCH/SKIP_EMPTY 入基线但冻默认；M2 两条死线
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52206-52250	ok	Gemini G0 回执 part4：六子代理分工单写者边界(强制修订3处)、四条硬门禁、G0 条件通过 6 项硬清单
DOC	_diag/r10_g0_reply_gemini_part4.md	52206-52250	4 Neon：B1-B5/C1 分工与可写文件边界；G1 不重复 R9 旧观测；G0 条件通过按6项硬清单修订后放行进 G1
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52251-52479	ok	GPT-6.1 Terra G0 诊断回执(保守口径)：条件通过但当前不放行；统计口径更正、时间预算未闭合、台账 A1-A7/B1-B9/C 逐项优先序、G1-G3 路线与红线、分工修订、11 项必须修订清单；末附 rev2_followup 重复副本存根
DOC	_diag/r10_g0_reply_gpt61.md	52251-52479	GPT-6.1 Terra 回执：条件通过、暂不放行 G1；指出 45/6 是整数 FPS 字段、97.1% 为计数器比例非全图元同因；未证实驱动/页重命名机制；M2 须逐状态等价验证
FINDING	GPT 通道统计更正: 45/6 对应行首整数 FPS 字段，真正 new_fps 35 条 0.000 其余 0.998/0.999/1.000+；57 窗 57.029s 还原约126新帧≈2.21/s，后段42窗42.022s 约14新帧≈0.33/s；ABE kind1=2,660,698/2,715,585≈97.98%、t4≈98.87%、zero/image≈79.6%	zhz3项目完整技术档案.md:52278-52283,52341-52344
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52480-52729	ok	G0修订2版任务书(回应双通道复审)：计数口径纠错、RING/PERSIST/M2 证据状态、锁定口径与红线、28条台账优先序、六子代理最终写者边界、G0-G4 分步计划、双通道回执字段/原子锁/证据送达 SOP、17 项对账表
DOC	_diag/r10_g0_rev2_prompt_gemini.md	52480-52729	副总控官 G0 修订2版复审呈报：ZMSK=0 降为高频候选须等价证明否则保序回退 UAV；PERSIST/SKIP_SCISSOR 须建开启配置正确性验收；G1 不改 CMake/测试源，G2 以 CTest 非空为门禁
FINDING	写者边界最终化: B5 独占 ps2xTest/**、ps2xIOP/tests/**、ps2xTest/CMakeLists.txt、根 CMake 测试注册段、r9_pixdiff.py/test_r9_pixdiff.py、r10_*.ps1/.py；B4 的 ps2xIOP/** 排除 tests；capture_game.ps1 归 B4；会话/锁/comm log 仅 wrapper 读写；Gate 台账仅副总控官写	zhz3项目完整技术档案.md:52641-52647
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52730-52744	ok	GPT-6.1 通道 rev2 复审呈报：6 项必须修订已逐条落实(M2回退/PERSIST验收/CTest规则/写者边界/回执字段/其他修正)，请求最终 G0 复审裁定
DOC	_diag/r10_g0_rev2_prompt_gpt61.md	52730-52744	副总控官向 GPT-6.1 提交修订2版复审：列 M2 ZMSK=0 候选回退、PERSIST/SKIP_SCISSOR 正确性验收、G1/G2 CTest 规则、写者边界、回执原子锁证据送达 6 项落实，求放行裁定
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52745-52769	ok	rev2 followup：补充 Gemini 最新复审回执(已审阅修订2版、6项全同意、通过放行 G1)，请 GPT 核对附件后给最终明确裁定；含 rev2_reply_gemini 重复副本存根
DOC	_diag/r10_g0_rev2_prompt_gpt61_followup.md	52745-52769	跟进呈报：Gemini 已复审修订2版并裁定通过放行 G1，M2 未证明安全含 ZMSK=0 一律保序回退 UAV；请 GPT 确认是否仍有硬阻塞
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52770-52797	ok	GPT-6.1 rev2 复审回执：通过修订2版同意进 G1；但 Gemini 旧回执重申 ZMSK=0 禁回退与新条款实质冲突，唯一硬阻塞是 Gemini 明确复审修订2版 M2 回退条款并给放行回执
DOC	_diag/r10_g0_rev2_reply_gpt61.md	52770-52797	GPT-6.1 回执：条件通过，待 Gemini 复审 M2 回退条款；确认 M2 逐状态证明、开启配置正确性验收、G1 不改测试源/CMake、写者边界、身份证据规则均落实；源码/32MiB RING 待 G1 核实
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	52798-53036	ok	G0修订版(rev1)任务书复审请求：双通道意见合入后的全文，含计数纠错、R9未完项证据状态、锁定口径、28条台账优先序、六子代理写者边界、G0-G4 分步计划、双通道 SOP、14 项对账表；此版 M2 仍写 ZMSK=0 严禁回退 UAV(后被 rev2 改为候选回退)
DOC	_diag/r10_g0_rev_prompt_gemini.md	52798-53036	副总控官 G0 修订版呈报：复核 6 项硬清单落实、对 GPT 关键修正态度、给出 G0 复审三选一裁定；B5 独占 elf_analyzer.cpp/测试/CMake，C1 可写 r10_c1_*/r10_c1_verify/**
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	53037-53048	ok	GPT-6.1 通道修订版复审呈报：对照 12 条清单+Gemini 6 项硬清单逐项核对统计修正/写者边界/门禁可操作性/路线优先级，请求三选一 G0 裁定
DOC	_diag/r10_g0_rev_prompt_gpt61.md	53037-53048	副总控官向 GPT-6.1 提交修订版复审：核实整数 FPS 45/6、new_fps 35零/22非零、kind1 97.98%/t4 98.87%/image-zero 79.6%、写者边界、观测代码例外、M2 逐状态与 RING 32MiB，求放行裁定
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	53049-53097	ok	Gemini 修订版复审回执：6 项硬清单全部落实，同意采纳 GPT 关键修正，G0 复审通过放行 6 子代理进 G1，并给 B1-B5/C1 G1 首要要求
DOC	_diag/r10_g0_rev_reply_gemini.md	53049-53097	4 Neon 回执：6 项硬清单完整落实无越权；采纳 GPT 口径纠偏；G0 复审通过放行进 G1；B1 交 ovl/bbox 分母与 RING WRITE_NO_OVERWRITE 论证，C1 交 PERSIST_RUN 核对+M2 rev2 快核
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	53098-53213	ok	GPT-6.1 修订版复审回执：条件通过暂不放行；逐项核对统计/写者冲突/门禁可操作性/M2 回退条款/RING-PERSIST-COMPARE/28条优先级；列 8 项必须修订后再复审；末附 baseline_snapshot 重复副本存根
DOC	_diag/r10_g0_rev_reply_gpt61.md	53098-53213	GPT-6.1 回执：条件通过、停留 G0；指出 M2 ZMSK=0 严禁回退与逐状态证明冲突须改为未证明安全即保序回退；补 PERSIST/SKIP_SCISSOR 开启配置正确性验收；消除测试源/CMake/会话文件写权冲突；明确回执字段/原子锁/证据送达
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	53214-53324	ok	G1 Gate 汇总呈报(Gemini 4 Neon 单通道终裁)：基线复核、六代理 B1R/B2/B3/B4R/B5/C1 G1 状态回执与核心结论、C1 红队 0阻塞8注记、人事违规通道记录、请终裁是否放行 G2
DOC	_diag/r10_g1_gate_prompt.md	53214-53324	副总控官 G1 Gate 汇总：基线 HEAD cb0e586a…/exe 173,209,600B F4844031…/ctest 0；各代理静态结论与未验证项；B4 触发 MSVC 编译违规弃用 B4R 重做；请 Gemini 终裁放行 G2 及前置携带复核项
FINDING	RING 容量算术: 单槽 320B、kRunMaxPrims=512(单 run 160KiB)；16MiB→16,776,960B/52,428 槽(尾差256B)、32MiB→33,554,240B/104,857 槽(尾差192B)，不能恰好填满；CreateBuffer 为 DYNAMIC+CPU_ACCESS_WRITE+SHADER_RESOURCE+BUFFER_STRUCTURED stride=4，MISC/CPU_ACCESS 规范冲突待实测	zhz3项目完整技术档案.md:53256,53231-53232
FINDING	生成代码审计: recomp_source 23,245=entry15+sub23,227+注册表3；函数文件23,242；>100KB 360；min359/median5962.5/max1,198,881；C/C++解析28,757；待核1,885(另13非CC 原始1,898)；Python229/PS48/二进制登记2,737；pixdiff py3.12 Pillow13.0.0 numpy2.5.4 6 tests OK 1.523s	zhz3项目完整技术档案.md:53291,53288
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	53325-53429	ok	G1 Gate 汇总报告落盘正文(与 prompt §1-§5 同文)：基线复核、六代理状态表、各代理 G1 静态结论、C1 0阻塞8注记、人事违规通道记录
DOC	_diag/r10_g1_gate_report.md	53325-53429	G1 Gate 汇总报告存档：B1R/B2/B3/B4R/B5/C1 回执与未验证项；B4 编译探针违规弃用；C1 注记 N1-N8 挂 G2 前置
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	53430-53506	ok	C1 G2-C1-S1 红队开工复核 prompt：身份边界红线、G2-0 磁盘基线(18:16:47)、G1 Gate 五条件闭环映射、注记 N1/N2/N3/N4/N6/N7 口径、延续未验证项、复核计划与放行请求
DOC	_diag/r10_g2_c1_g2-c1-s1_prompt.md	53430-53506	C1 红队 G2 开工复核：复核执行计划与 G1 五条件映射，登记基线 HEAD cb0e586a…/exe F4844031…/ctest 0；build cache 五开关全 OFF 仅 RUNTIME ON；求放行 G2-0 逐项复核
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	53507-53589	ok	C1 G2-C1-S2 逐项复核 prompt：B5 0a CTest 落盘核对、B5 0b N4差额/pixdiff/IOP、B2 SKIP_SCISSOR+N1/N2、B1R N6+RING、B3/B4R 哈希抽查；阻塞2条+注记+已核实一致分级
DOC	_diag/r10_g2_c1_g2-c1-s2_prompt.md	53507-53589	C1 复核 G2-0 各代理产物：仅 B5 0a 回执有效(已批准落盘两 CMake)；B1R二轮/B2/B50b FAILED 1060、B3/B4R 回执未生成，不得计入 Gate；ctest 实证待受控构建
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	53590-53724	ok	C1 G2-C1-S2 红队复核报告存档：方法与基线、六代理逐项复核(回执身份/落盘核对/源码抽查/哈希)、阻塞2条+注记+已核实一致分级、红线遵守、待办、C1 自身 1060 无效回执与旁证诊断
DOC	_diag/r10_g2_c1_g2-c1-s2_report.md	53590-53724	C1 复核报告：B5 0a 两 CMake 落盘经独立核对一致；其余产物 FAILED 1060/回执未生成不计通过；1060 为 Google 账号会话级前置拒绝，跨模型/传输/特征模式复现
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	53725-54083	ok	C1 G2-C1-S2b 红队复核报告：三份 HW 审计(B1R/B3/B4R)独立复核哈希行号、其余 G2-0 产物逐项核对、回执有效性清单(有效3/1060共13份)、独立复算数字汇总、build-test 配置目录归属裁定、阻塞/未证/口径注记分级与待提交队列
DOC	_diag/r10_g2_c1_g2-c1-s2b_report.md	53725-54083	C1 S2b 复核：ps2xTest 子目录 ctest 46 条(1+45)但顶层仍 0；18:42 根配置因 CMAKE_SOURCE_DIR 错位失败、19:02 PS2Recomp 配置成功；1060 为账号会话预检拒绝，13 份尝试记录无一带过；待批草案 D-B5-01/02
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	54084-54161	ok	C1 G2-C1-S1 开工报告存档：边界红线、G1 Gate 五条件闭环映射、N1-N8 携带项分项映射、18:16:47 磁盘基线、延续未验证项、复核计划与放行请求
DOC	_diag/r10_g2_c1_plan_report.md	54084-54161	C1 开工复核报告：条件1(B4违规处置)闭环成立；条件2(CTest注册)方案在途 ctest 仍0；注记 N1/N2/N3/N4/N6/N7 随 G2-0 产物逐项复核
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	54162-54215	ok	G2 执行计划与子任务表：总目标优先级、G2-0 硬门禁与 C1 携带项清零(B5 CTest/B2 N1N2/B5 N4/B1R N6)、PS2 硬件深度静态审计分区(B3/B2/B1R/B4R/B5/C1)、28条台账分项依赖顺序、构建实跑串行调度与命名台账
DOC	_diag/r10_g2_execution_plan.md	54162-54215	副总控官 G2 计划：G2-0 门禁先行→硬件静态审计并行→分项修复独立裁决→组合验证→Gate 汇总；每项方案-批准-落盘-编译-静审-构建-实跑-裁决；翻默认须单独报批
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	54216-54223	ok	G2 通道健康探针 prompt：非任务裁决，要求只回复一行 G2-PING-OK 4 Neon
DOC	_diag/r10_g2_ping_prompt.md	54216-54223	通道 ping 探针：请求仅回 G2-PING-OK 4 Neon，用于核验 Gemini 通道可用性
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	54224-54432	ok	第10轮 Gate 台账：G0 双通道复审终态、G1 通道事件(GPT卡死/Gemini TLS Clash节点失效/孤儿锁回收/CDP解卡/附件唯一名)、各代理步骤登记与 §7.4 弃用替补、17:25 停用 GPT 转 Gemini 单通道、G1 Gate 终裁五条件、G2-0 1060 事故、构建实测与 D-B5-01~05 草案、待裁决队列；内嵌 r10_issue_ledger 重复副本存根
DOC	_diag/r10_gate_ledger.md	54224-54432	副总控官 Gate 台账全时间线：G1 Gate 通过附条件放行 G2；G2-0 除 B5 0a 外均 1060 未裁决；ps2x_tests 卡 ffmpeg 下载、gs_cache 缺 iop_types.h；5 条 CMake 草案待批；14 单待裁决
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	54433-54873	ok	第11轮 B1R G1-P0 证据刷新与 G1.5 探针设计包(只读)：ovl 拆批判据源码定位与计数器全表、97.1% 归因分类、avgBatch 提升方向 D1-D4、P2/P3 既有探针与 P4 GPU_TS/OVL_HIST 新增设计、RING Desc 冲突/生命周期复核、工作区只读快照与未验证清单
DOC	_diag/r11_b1r_g1-p0_report.md	54433-54873	B1R 证据包：ovl 仅判 bbox 相交(不看状态/混合/深度)，r9 ovl 8,615,977/ext 255,666/full 0；合批主方向 D1 像素不交+D2 页集；P2 NULL_PS/P3 PERF_PROBE=2 已内置默认 OFF，P4 时间戳/直方图待新增；RING MISC+CPU_ACCESS 冲突未实测
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	54874-54940	ok	B1R G1.5/G1b 呈报 prompt：P2 Null-PS/P3 Skip-Draw 开关名默认值与落点行号、OFF 零改动等价性自检5项、probe_patch_draft.diff 窗口拆分字段草稿(未应用)、P4 GPU_TS/OVL_HIST 落点分析、四项裁决请求
DOC	_diag/r11_b1r_g1b_prompt_gemini.md	54874-54940	B1R G1b 任务呈报：P2=PERF_PROBE1/NULL_PS1、P3=PERF_PROBE2 已内置默认 OFF；补丁仅补窗口 push/upd/bind/draw ms 与 winSkippedDraws；P4 不改码；HW_RT 冻结 0
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	54941-54964	ok	Gemini 4 Neon B1R G1b 裁决回执：总评【对/通过】；补丁草稿级通过暂不落源码，建议补 winPresents/winBatches；P4 须 3-4 帧环形查询池；批准 P1→P2→P3 零改动实跑；probeMode=3 不纳入；后续并入第2批合批
DOC	_diag/r11_b1r_g1b_reply_gemini.md	54941-54964	4 Neon 回执：P2/P3 落点与 OFF 等价性通过；补丁草稿口径无走偏；放行洁净基线后 P1-P2-P3 实跑；P4 编码待 B5 门禁全绿；conv=c_da88dbd9a9a04c43
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	54965-55196	ok	B1R G1b 报告存档：P2/P3 落点行号全表、OFF 零改动等价性六项自检、probe_patch_draft.diff 窗口字段(winPush/Upd/Bind/DrawMs/winBatches/winSkippedDraws)草稿、P4 GPU_TS 3-4帧环形池与 OVL_HIST 分类落点、G1b 回执归档、未验证清单
DOC	_diag/r11_b1r_g1b_report.md	54965-55196	B1R G1b 设计冻结报告：探针 OFF 与基线逐指令等价；diff 草稿 10,229B git apply --check 通过未应用；P4 编码待 B5 门禁全绿；旧 exe f4844031 无效，基线冻结前禁跑分
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	55197-55335	ok	B1R G2-1(D1+D2) 设计草案：三条红线(正确性/CPU开销/可回退)、D1D2 开关默认0、Tile 16px 128x128 代号戳 O(1)清零、D2 三类页集反馈冲突判定、HLSL shade/rmw 规则逐条对应、风险回退、CPU 增量估算与验收三元组、四项裁决点
DOC	_diag/r11_b1r_g2-1_design.md	55197-55335	G2-1 合批设计：D1 Tile 占用不交证明+D2 纹理反馈/页集冲突；印章表 64KB gen 戳回绕保护；MODE2 SAT 预留未接线；验收 new_fps+ft 分位+pixdiff RGBA 0差；预估 avgBatch 3-8 待实测
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	55336-55433	ok	B1R G2-1(D1+D2) 报告存档：交付 patch.diff 10,207B git apply --check 0、design.md 10,180B；源码落点行号表、开关定稿 D1D2=0/MODE=1、算法要点、自检清单、新裁决点、风险回退与通道预案
DOC	_diag/r11_b1r_g2-1_report.md	55336-55433	G2-1 草案报告：仅 backend cpp 改动；P4 GPU_TS/P5 FRAME_TRACE 取消编码，RING 留 G2-2 禁混编；本轮无跑分，0差/CPU增量/avgBatch 待基线冻结 A/B
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	55434-55596	ok	B1R G2-2 只读核查+轻统计草案报告：HW_RT M1 白名单条件与 survey 漏斗(4,968,643 图元)、0% 命中归因 step8 ABE=0 vs 99.98% ABE=1、叠加排斥项占比、放开近96%所需条件、PS_STATS 8 字段草案、670ms 定位与两条提速路线
DOC	_diag/r11_b1r_g2-2_report.md	55434-55596	G2-2 核查：HW_RT 因 ABE 近全量接受率≈0；colclamp 100% 置位待核位解码；P3 后残余~110ms 为 PS/反压/上传下界；路线A HW_RT 放开上限高、路线B UAV PS 特化稳妥；RING 排在 PS/UAV 实质提速之后
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	55597-55895	ok	B2 G1-P0 只读证据与设计报告：PERSIST_RUN/SKIP_SCISSOR 开启配置正确性验收方案(配置矩阵/T1-T10 用例/F1-F8 故障注入/RGBA 0差判据)、前端 runCalls 口径与稳态复算、#10 GIF 仲裁器软上限与 cvIdle 收窄风险及 G1-G8 复现规格、工作区快照与未验证项
DOC	_diag/r11_b2_g1-p0_report.md	55597-55895	B2 前端审计：870 runCalls/present 为全程累计均值、战斗稳态 1,170-1,260；gpuDraws/runCalls≈37.8 碎裂在后端批内合并；仲裁器单包可超软上限、cvIdle 唤醒窗口待 B5 复现；验收须与 COMPARE 隔离、像素 0 差
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	55896-55950	ok	B2 G1.5 只读准备呈报 prompt：验收执行清单(独立进程/COMPARE=0/取证字段/0差判据)、runCalls 前端侧证据复核与候选计数器建议、#10 仲裁 H1可观测/H2行为修复补丁草稿与 B5 测试对接规格、三项裁决请求
DOC	_diag/r11_b2_g1b_prompt_gemini.md	55896-55950	B2 G1b 呈报：旧实例产物 45,233B 基准；复核三文件哈希；补丁草稿 arbiter_patch_draft.diff；B5 落 ps2_gif_arbiter_tests.cpp mock ProcessPacketFn 记 FIFO；G1-G8 硬超时 dump
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	55951-55987	ok	Gemini 4 Neon B2 G1b 裁决回执：总评【对/通过】附3项技术风控+1条流程约束；验收清单/runCalls 复核/仲裁草稿均通过；候选前端计数暂不编码；H1钳制/H2空队列通知/H2 cvIdle放宽三隐患待 G2 封堵；维持只读并入第2批
DOC	_diag/r11_b2_g1b_reply_gemini.md	55951-55987	4 Neon 回执：稳态 1,180-1,260/present、runPrims/runCalls=39.57、gpuDraws/runCalls=37.79 印证单 run ~40 图元被拆 ~38 Draw；前端计数禁复用 runCalls 命名；#10 保持 P1 不抢 P0；conv=c_da88dbd9a9a04c43
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	55988-56320	ok	B2 G1b 只读准备报告存档：验收清单(前置冻结/配置矩阵/执行命令/取证字段/0差判据/T1-T10/F1-F8)、runCalls 前端复核与逐行日志复算表、#10 仲裁 H1/H2 补丁草稿与 B5 对接格式、回执裁决与三条风控流程约束
DOC	_diag/r11_b2_g1b_report.md	55988-56320	B2 G1b 报告：稳态 1,180.8-1,257.3 runCalls/present；runPrims/runCalls=39.57、gpuDraws/runCalls=37.79；仲裁器 G1-G8 规格；候选前端计数命名 frontRunSubmits；B5 门禁全绿前 B2 维持只读
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	56321-56677	ok	B3 第11轮 G1-P1 只读设计报告：P5 VIF1 侧配合方案(线程角色清单/g_waitTicks[8] 口径/busy 含反压的静态判定/7处钩子落点/对 B4R 设计两点修正/判定标准)、#15 VIF0 精简底稿(807 门禁 vl==0 三层分级/T1-T15 闭合状态/定级 P1)、只读 git 快照与未验证项
DOC	_diag/r11_b3_g1-p1_report.md	56321-56677	B3 报告：vif1_worker_busy 直接+传递包含 GS 反压，跨 Vif1Worker/Vu1Exec 两线程，不能 busy−backpressure 相减；#15 VIF0 仅 vl=0 写目标、窄格式源字节照耗，游戏是否命中未验证；P5 须探针按线程拆分
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	56678-56738	ok	B3 第11轮 G1 Gate 第2批合批呈报 prompt：P5 VIF1 侧对齐定稿(线程角色/计数口径/busy含反压判定/7处钩子落点)、D1 过滤修正择一/D2 slot编号/D3 Vu1Exec三读数、#15 VIF0 复核定级与草案A/B边界、四项裁决请求
DOC	_diag/r11_b3_g1b_prompt_gemini.md	56678-56738	B3 G1b 呈报：倾向 D1(a) 独立 Vif1Worker 线程标识；D2 slot3=wait_vu_drain/slot2=wait_ring；#15 定级 P1 不阻塞 P0；编码受 B5 门禁+C1 静审+总指挥裁决阻塞
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	56739-56762	ok	Gemini 4 Neon B3 G1b 裁决回执：总评【对/通过附 C1 纠偏-2 锚点校准前置】；D1 选(a)、D2 采纳、D3 暂不纳入；#15 通过、草案B严禁落地；批准进 G1.5 后续准备
DOC	_diag/r11_b3_g1b_reply_gemini.md	56739-56762	4 Neon 回执：P5 定稿通过；编码前须与 B4R 按 C1 实测行号核平落点表；D3 暂不纳入首版；B3 切片放行 G1.5，后续合批呈报勿单发；conv=c_da88dbd9a9a04c43
SUMMARY	unit_16	700352/694560	58

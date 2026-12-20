START	unit_15	2026-12-20
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	43066-43111	ok	Gemini 4 Neon 回执：裁决 VIF0 解包/线程归属分析【对/通过】放行 G1 Gate 汇总
DOC	_diag/r10_b3_g1-s2_reply_gemini.md	43066-43111	单通道裁决通过：VIF0 写入门禁在 ps2_vif1_interpreter.cpp:807，源消耗:843；四线程归属与 g_waitTicks[8] 映射明确
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	43112-43152	ok	GPT-6.1 Terra 回执（bak-s2v1）：裁决【错/打回】，列出 T8 打包格式、STCYCL、线程归属等六项纠偏
DOC	_diag/r10_b3_g1-s2_reply_gpt.bak-s2v1.md	43112-43152	GPT 打回：T8 vn=3/vl=3 位布局与 Gemini 说法冲突；STCYCL 需覆盖 CL</WL/=WL/>WL；等待字段生产者不能直接定 EE
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	43153-43191	ok	GPT-6.1 Terra 回执（s2 版）：再次【错/打回】，纠偏 T10 CL<WL、S 格式 lane 广播、STMOD 覆盖
DOC	_diag/r10_b3_g1-s2_reply_gpt.md	43153-43191	GPT 打回：T10 cyclePos>=CL 不得当硬件预期；S-32 标量复制到四 lane；STMOD 模式与 ROW 状态测试缺失
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	43192-43424	ok	B3 G1-S2 正式报告：VIF0 解包缺陷三层分级、四线程 waitTicks 映射、VU1 约束核查、T1-T15 测试规格
DOC	_diag/r10_b3_g1-s2_report.md	43192-43424	报告：F1 门禁 vl==0u(:807)、F2 源字节照耗(:843)；VIF0 游戏命中状态未验证；LAZY_UNDO 默认 OFF 仅骨架；emptyKick 无早退
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	43425-43780	ok	G2-0-HW 静态审计提交 prompt：T1-T15 oracle 状态、VIF/VU1 分文件核查、7 条 HW-B3 缺陷表及 19:02 修订
DOC	_diag/r10_b3_g2-0-hw_prompt.md	43425-43780	7 缺陷：01 FLUSH 空同步(:707/3037)、02 PROTECT/CONST 槽源指针(:3701)、03 VI 16 位(已反转降级低)、04 wl>3 act 复用、05 WAITQ 空过、06 0x30 死代码、07 VIF0 读未赋值 tops(:811)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	43781-43792	ok	Gemini 回执：执行阶段 FAILED，服务端 code=1060 Precondition check failed
DOC	_diag/r10_b3_g2-0-hw_reply_gemini.md	43781-43792	通道失败：4 Neon 会话 SID=mbP-bv...hDTQ，FAILED 1060 预检失败，无有效裁决
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	43793-44543	ok	G2-0-HW 完整静态审计报告：基线哈希、T1-T15 oracle 状态、分文件核查、7 条 HW-B3 缺陷补丁草案、VU0 fast/native_hand/ES 深核记录
DOC	_diag/r10_b3_g2-0-hw_report.md	43793-44543	报告含 7 缺陷：FLUSH 空同步(:707/3037)、PROTECT/CONST 源指针(:3701)、VI 16 位反转、wl>3 act 复用、WAITQ 空过、0x30 死代码、VIF0 tops 死代码(:811)；VU0 fast 开关 PS2X_VU0_FAST/CHECK
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	44544-44726	ok	B4 G1-S1 基线证据：git HEAD/porcelain、子模块状态、exe 哈希、B4 范围 69 文件清单、台账 ID02/03/04/11/12/13/14/19/27/28
DOC	_diag/r10_b4_g1-s1_baseline.md	44544-44726	基线：父仓 HEAD cb0e586(17 行)、子模块 4a2cbbb(27 行)、exe 173,209,600B SHA F4844031E6BF；B4 覆盖 runtime/platform/IOP/spu2/脚本；PS 7.6.4
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	44727-44770	ok	B4 G1-S1 提交 prompt：通道连通自检 + 69 文件范围登记 + 台账 ID 清单，请求裁决放行 Step 2
DOC	_diag/r10_b4_g1-s1_prompt.md	44727-44770	prompt：复述 G0修订2版/HEAD cb0e586/脏文件 17/exe 前缀 F4844031E6BF/ctest 0；登记 B4 核心文件哈希与两条 IOP 测试 exe
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	44771-44831	ok	B4 G1-S1 prompt v2：逐条回应 GPT 打回 5 项意见，更正文件计数 4/4/57/4=69，明示未证明项
DOC	_diag/r10_b4_g1-s1_prompt_v2.md	44771-44831	返工 v2：回应未见原始回执/计数 57/17 状态行口径/ctest 非通过/exe 来源一致性；核心文件行数 ps2_runtime 11687、memory 5424、EeScheduler 3897
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	44832-44891	ok	B4 G1-S1 prompt v3：致 GPT 通道的角色段，附 Gemini 回执与 28 条台账，IOC exe 复跑日志命名
DOC	_diag/r10_b4_g1-s1_prompt_v3.md	44832-44891	v3：明确本步 GPT 回执即本次回复；附件含 reply_gemini/issue_ledger/baseline；两条 exe 日志 r10_b4_g1-s2_iop_build_tests.log、jalr_tests.log
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	44892-44951	ok	B4 G1-S1 prompt v4：中性正文，GPT 专属说明置于末节 §7，双通道分别裁决
DOC	_diag/r10_b4_g1-s1_prompt_v4.md	44892-44951	v4：同基线证据；§6 请双通道分别裁决；§7 仅致 GPT-6.1 Terra 通道，附 Gemini 回执路径
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	44952-45017	ok	B4 G1-S1 prompt v5：子模块核实更正（指针无差异、工作树 27 行改动），补 porcelain 同数≠无写入口径
DOC	_diag/r10_b4_g1-s1_prompt_v5.md	44952-45017	v5：子模块 4a2cbbb 与索引一致；4 未跟踪含 ae3_version_map.h/ps2_dx11_gs_backend.cpp/ps2_dx11_present.cpp；补充写入边界口径
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45018-45061	ok	Gemini 回执（bak-1543）：核验基线后裁决【通过并放行】进入 Step 2；随后一行 reply_gemini.md 标注为逐字节重复副本
DOC	_diag/r10_b4_g1-s1_reply_gemini.bak-1543.md	45018-45056	4 Neon COMPLETED conv=c_8c172174c255ba8b；裁决通过放行：69 文件与 10 台账 ID 匹配；IOP exe 仅复跑不重编译；脚本只读
DOC	_diag/r10_b4_g1-s1_reply_gemini.md	45057-45061	重复副本：与 r10_attach/165105_28661c_4 逐字节一致，不重复收录
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45062-45090	ok	GPT-6.1 Terra 回执（bak-1543）：范围基本正确但暂不放行，列 5 项口径缺口；后一行 reply_gpt.md 为重复副本
DOC	_diag/r10_b4_g1-s1_reply_gpt.bak-1543.md	45062-45085	GPT 打回：未见 G0/本步原始回执；§5.3 实为 57 非 58；17 状态行≠17 文件；ctest 0 非通过；IOP exe 来源一致性未证明
DOC	_diag/r10_b4_g1-s1_reply_gpt.md	45086-45090	重复副本：与 r10_attach/165105_f98ea2_5 逐字节一致，不重复收录
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45091-45272	ok	B4 G1-S1 正式报告：双通道回执核验、69 文件范围、4 轮重提历史、写入边界与未验证项
DOC	_diag/r10_b4_g1-s1_report.md	45091-45272	报告：4 轮后双通道放行（Gemini conv c_8c172174c255ba8b、GPT conv 6b24ed7f-ead8）；台账 02/03/04/11/12/13/14/19/27/28；IOP exe 仅复跑；脚本只读
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45273-45470	ok	B4 G1-S2 只读分析证据：JALR/IOP、EeScheduler 生命周期风险、帧计数/长帧/可观测性、DiagSampler、等待标注、脚本与启动器环境表；末行 evidence_v4 重复副本
DOC	_diag/r10_b4_g1-s2_evidence.md	45273-45464	证据：JALR 先锁存旧 rs 再写 rd(iop_cpu.cpp:144-151)；PresentLatchWorker 2779-2841 detached 泄漏+GS 裸指针；[ft] 长帧 p50/p95/p99/max；[gt] 后端文案 raylib_gl 写死(:10803)；探针编译违约已剔除
DOC	_diag/r10_b4_g1-s2_evidence_v4.md	45466-45470	重复副本：与 r10_attach/165105_3e5896_8 逐字节一致，不重复收录
FINDING	run.ps1 默认 ElfPath=SCUS_975.01(美版) 而仓库实际 boot 为亚洲版 SCAJ_201.44，不传版本时默认 404 退出；Kill(bool entireProcessTree) 重载在 PS5.1(.NET Framework) 不存在，catch 静默吞掉异常且退出码不回传	zhz3项目完整技术档案.md:45410-45413
FINDING	启动脚本环境变量耦合：DX11 脚本仍设 VK_ICD_FILENAMES 与 PATH 前置 lvp_icd.json；两个根 bat 均无 setlocal，环境变量/PATH 退出后不回滚，连跑不同后端可能残留旧开关；PS2X_DEFAULT_BOOT_ELF 在 main.cpp:229-241 只读编译宏未 getenv，与 bat 设置口径矛盾	zhz3项目完整技术档案.md:45436-45450
FINDING	EeScheduler 析构 443-447 仅 requestStop 无 join/排空；PresentLatchWorker 2798 static new 刻意泄漏、2816-2836 detach 无线程退出标志，持 GS 裸指针(2787/2805/2825)，~PS2Runtime 销毁 GS 后 worker 回调存在悬空引用风险；reset() 不停该 worker	zhz3项目完整技术档案.md:45324-45339
FINDING	可观测性口径：hasNewFrame 布尔不等同全部 kicks/锁存事件；new_fps 计锁存可见新帧(关 latch 时计生产者 kicks)，非成功呈现次数；gs_ms=0 不能读作后端空闲；DiagSampler fps 未除窗口秒数，xgkick/mpg/unk_op/unsupp_gs 四字段恒写 0	zhz3项目完整技术档案.md:45354-45396
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45471-45523	ok	B4 G1-S2 提交 prompt：内联 JALR/EeScheduler/帧计数/可观测性/DiagSampler/等待标注/脚本/启动器环境证据，请求裁决进 G1 Gate 汇总
DOC	_diag/r10_b4_g1-s2_prompt.md	45471-45523	prompt：复述 JALR 144-151、两 exe 退出码 0、PresentLatch 2798/2816-2836、[fps]10784、[ft]9728-9761、[gt]10803、[wait]1612、run.ps1 26/120、main.cpp:229-241 矛盾
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45524-45691	ok	B4 G1-S2 prompt（for GPT with Gemini）v4：补齐 [ft] 完整源码与探针时间口径，末节内联本批次 Gemini 回执全文
DOC	_diag/r10_b4_g1-s2_prompt_for_gpt_with_gemini.md	45524-45691	v4：Gemini 回执 conv=c_8c172174c255ba8b req=r_69ebf84559097059 裁决【对/通过】放行 G1 Gate；[ft] 5s 窗口 p50/p95/p99/max over16.7/20/33.4；main.cpp:229-241 属跨范围候选
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45692-45762	ok	B4 G1-S2 prompt v2：中性正文，GPT 专属说明置末节 §10，双通道分别裁决
DOC	_diag/r10_b4_g1-s2_prompt_v2.md	45692-45762	v2：同证据内联；§9 请双通道分别裁决；§10 仅致 GPT-6.1 Terra 通道附 Gemini 回执路径；证据限定 ctest 0≠通过≠失败
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45763-45851	ok	B4 G1-S2 prompt v3：按 S2 第 1 次打回五项意见逐条更正，探针自认剔除、长帧口径按代码更正、03 标条件风险
DOC	_diag/r10_b4_g1-s2_prompt_v3.md	45763-45851	v3：附件含 reply_gemini.bak-s2v1/reply_gpt.bak-s2v1 备份；§10 五项更正核验；main.cpp 改动跨 B4 69 文件清单属候选
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45852-45974	ok	B4 G1-S2 prompt v4：补齐 [ft] 完整源码与探针时间口径，证据限定复述，末节 §11 仅致 GPT 通道
DOC	_diag/r10_b4_g1-s2_prompt_v4.md	45852-45974	v4：唯一送审证据 evidence_v4.md；[ft] 5s 窗口 static 状态；六项更正核验；main.cpp:229-241 getenv 缺口属跨范围候选
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	45975-46097	ok	B4 G1-S2 prompt v5：与 v4 近同，§11 补附件不可读时以正文内联 Gemini 回执全文核验的回退口径
DOC	_diag/r10_b4_g1-s2_prompt_v5.md	45975-46097	v5：§11 回退条款；证据限定 ctest 零注册≠通过≠失败、17 行相同≠无写入、两 exe 不证明源码一致
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	46098-46163	ok	Gemini 回执 bak-s2v1（v2 轮）：裁决【对/通过】放行 G1 Gate，附 3 条非阻断提醒；其后 bak-s2v4/v4b/v5/reply_gemini 均为重复副本
DOC	_diag/r10_b4_g1-s2_reply_gemini.bak-s2v1.md	46098-46142	4 Neon conv=c_8c172174c255ba8b req=r_20843d8d36ff6a5e；提醒：ctest 零注册/porcelain 同数口径须带入汇总；probe 残留确认；main.cpp 改动须明确跨代理归属
DOC	_diag/r10_b4_g1-s2_reply_gemini.bak-s2v4.md	46144-46147	重复副本：与 r10_attach/165105_e95ae3_6 逐字节一致
DOC	_diag/r10_b4_g1-s2_reply_gemini.bak-s2v4b.md	46149-46152	重复副本：与 r10_attach/165105_e95ae3_6 逐字节一致
DOC	_diag/r10_b4_g1-s2_reply_gemini.bak-s2v5.md	46154-46157	重复副本：与 r10_attach/165953_e6382f_6 逐字节一致
DOC	_diag/r10_b4_g1-s2_reply_gemini.md	46159-46162	重复副本：与 r10_attach/165953_e6382f_6 逐字节一致
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	46164-46264	ok	GPT 多轮回执：bak-s2v1 打回列 5 项纠偏；bak-s2v4 打回待补材料（六项更正评价表）；bak-s2v4b 重复；bak-s2v5 打回认定探针 MSVC 违规不可事后豁免
DOC	_diag/r10_b4_g1-s2_reply_gpt.bak-s2v1.md	46164-46191	GPT conv=6b24eefe-16c0：打回；探针编译须核清记录、长帧/新帧口径按代码更正、03 标条件风险、统一证据限定、区分脚本设置与实效
DOC	_diag/r10_b4_g1-s2_reply_gpt.bak-s2v4.md	46193-46230	GPT conv=6b24f41c：材料可核验性不足打回；六项更正评价表；补交 evidence_v4/本批 Gemini 回执/S1 身份核验记录
DOC	_diag/r10_b4_g1-s2_reply_gpt.bak-s2v4b.md	46232-46235	重复副本：与 bak-s2v4 逐字节一致
DOC	_diag/r10_b4_g1-s2_reply_gpt.bak-s2v5.md	46237-46271	GPT conv=6b24f629：打回；剔除结果不能使实际执行恢复只读合规；[ft] 5s 为触发输出时间条件非固定定时边界；阈值严格 >；违规处置交副总控官
DOC	_diag/r10_b4_g1-s2_reply_gpt.md	46273-46276	重复副本：与 bak-s2v5 逐字节一致
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	46278-46358	ok	B4 G1-S2 正式报告：双通道未通过阻塞，Gemini 通过/GPT 打回，四轮提交历史、只读分析结论、违约声明与未决项
DOC	_diag/r10_b4_g1-s2_report.md	46278-46358	报告：v5 conv=6b24f629 打回；不再重试；探针 MSVC 违规记录带入汇总；未决项含 03 压测、脚本实效、ISO/ELF 一致性、exe 快照一致性
FINDING	B4 因 G1-S2 四轮不过、v5 被 GPT 认定违反 G1「严禁编译」红线而被副总控官弃用换人；替补 B4R 采用纯静态只读纪律，不引用 B4 MSVC 探针任何数据作为结论	zhz3项目完整技术档案.md:46367-46371
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	46360-47240	ok	B4R G1-S2 只读复核证据 v1：基线取证（HEAD/porcelain/子模块/exe/ctest）、问题 02/03/04/11/12/13/14/19/27/28 源码原文与静态结论、证据限定、B4 违规事实附件
DOC	_diag/r10_b4r_g1-s2_evidence_v1.md	46360-47240	B4R 证据：HEAD cb0e586、porcelain 17(6M+11??)、子模块 4a2cbbb 内部 27(23M+4??)、exe 173,209,600B F4844031、ctest Total 0；main.cpp:206-243 位置参数优先回退编译宏，未 getenv BOOT_ELF
FINDING	开关读取口径不一致：EeScheduler.cpp:2792 读 PS2X_PRESENT_ASYNC（默认 on，注释称需 PS2X_GS_ASYNC=1 否则 inline）；ps2_memory.cpp:806-808 vif1AsyncEnabled 读 PS2X_VIF1_ASYNC（opt-in 默认关）；PS2X_EEDC/GS_DX11/DX11/GS_COMPARE 读取点本步未定位	zhz3项目完整技术档案.md:47173-47176
FINDING	两个根 bat 与 capture 基线均未设置 PS2X_DX11_RUNBATCH / PS2X_DX11_SKIP_EMPTY；仅凭 -1073741510（0xC000013A）退出码不得改 main.cpp 加 MiniDump；ISO 2,207,350,784B 存在但与 ELF 版本一致性未挂载校验	zhz3项目完整技术档案.md:47176-47193
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	47242-48041	ok	B4R G1-S2 prompt v1：内联基线取证与 10 台账源码证据、B4 违规附件、证据限定；§11/§12 按 17:25 用户指令仅 Gemini 4 Neon 单通道裁决，GPT 停用
DOC	_diag/r10_b4r_g1-s2_prompt_v1.md	47242-48041	单通道裁决请求；JALR 144-151、PresentLatch 2798/2816-2836、[fps]10784、[ft]9728-9761、[gt]10803、[stats]342、[wait]1612、run.ps1 26/120、main.cpp:229-241 矛盾
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	48043-48100	ok	B4R Gemini 回执：裁决【对/通过】放行 G1 Gate，两条非阻塞提示（VK_ICD 笔误、PresentLatch 静态单例生命周期归属）
DOC	_diag/r10_b4r_g1-s2_reply_gemini.md	48043-48100	4 Neon conv=c_73def4a3f1adb2aa req=r_11acf2b5b6ada790；核验 7 组问题定位/口径/限定全部到位；提示 G2 需将 PresentLatch 纳入 PS2Runtime/EeScheduler 实例所有权或支持干净重建
FINDING	非阻塞提示：PresentLatchWorker 为函数内 static 单例指针(EeScheduler.cpp:2798)，场景 A 反复启动→关闭→再启动时，G2 改造需把生命周期纳入实例所有权或 stop+join 后支持干净重建，避免第二轮 started==true 但后台线程已退出	zhz3项目完整技术档案.md:48082-48085
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	48102-48261	ok	B4R G1-S2 正式报告：Gemini 单通道通过放行 G1 Gate，基线取证、10 台账逐项结论、未验证项、B4 违规附件、两条非阻塞提示与产物清单
DOC	_diag/r10_b4r_g1-s2_report.md	48102-48261	报告：conv=c_73def4a3f1adb2aa attempt=2；GPT SKIPPED(user directive Gemini-4-only)；子模块 23 处修改来源待核实；未跑 IOP exe/runner/探针脚本
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	48263-48366	ok	B4R G2-0-HW 审计裁决 prompt：12 条 HW-B4R 发现摘要、台账携带项 G2 实施要点、未验证项与裁决请求
DOC	_diag/r10_b4r_g2-0-hw_prompt.md	48263-48366	12 发现：01 PresentLatch 裸指针 detached(关联#03)、02 INTC_STAT 全链路未置位、03 catch(...) 吞异常、04 idleSkipUntil 未清空、05 IOP DMA 仅 SPU0/1、06 EE IPU 仅日志/SIF 无直传、07 Vulkan 未识别 DEVICE_LOST、08 EE 中断无 handler 静默丢、09 vblank 错过多场折单次、10 run.ps1、11 bat 无 setlocal、12 COP0 覆盖/中断门控
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	48368-48378	ok	B4R G2-0-HW Gemini 回执：执行阶段 FAILED，code=1060 Precondition check failed，无有效裁决
DOC	_diag/r10_b4r_g2-0-hw_reply_gemini.md	48368-48378	通道失败：4 Neon SID=estr6G...2YeQ，FAILED 1060 预检失败
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	48380-48659	ok	B4R G2-0-HW 硬件静态审计报告：12 条 HW-B4R 发现（行号/原文/推导/影响/分级/修法/复现）、台账携带项 G2 实施要点、未验证项、B4 违规附件；Gemini 1060 故障未获裁决
DOC	_diag/r10_b4r_g2-0-hw_report.md	48380-48659	12 发现详见 prompt 条目；报告另记：18:27:34 旧会话 3 次 attempt 全失败、18:31 新会话 3 次全失败；agx.cmd 最小 ping 同样 1060，判通道/账号侧预检故障
FINDING	HW-B4R-07：Vulkan 路径只处理 OUT_OF_DATE/SUBOPTIMAL，DEVICE_LOST/OUT_OF_DEVICE_MEMORY 落入直接 return，无失败锁存/重建/通知；且 2694 vkWaitForFences 后 2713 才 vkResetFences，提前 return 路径 fence 未复位；DX11 侧有 markDeviceLost 有界重建，两后端不对称	zhz3项目完整技术档案.md:48500-48513
FINDING	HW-B4R-02：IOP INTC_STAT 全仓未见置位 OR——iop_memory.cpp:221 读回、237 写 1 清；iop_emulator.cpp:336 pending=control&&(status&mask) 恒 false；intrman.cpp:104 handler direct call 绕过 COP0 异常，STAT 寄存器语义与硬件不符	zhz3项目完整技术档案.md:48432-48445
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	48661-48984	ok	B4R G2-1 静态深挖+补丁 diff 草案：待裁决队列 12 条、新增 13-17、12 条修法草案与复现验收、台账携带项实施要点、未验证项与回执状态
DOC	_diag/r10_b4r_g2-1_report.md	48661-48984	新增：13 DMA TLB/越界异常被 catch 静默丢弃；14 kCkptBatch 批量核算延迟一周期(PS2X_CKPT_BATCH 首调后静态缓存)；15 Vif1AsyncState 函数内 static new 泄漏并入 #03；16 SPR chain call/ret 回落 cnt；17 D_STAT 高位掩码写语义待核(未判缺陷)
FINDING	HW-B4R-15：ps2_memory.cpp:803 `static Vif1AsyncState *s = new Vif1AsyncState(); return *s;` 与 EeScheduler.cpp:2798 同型函数内静态堆分配，进程退出/重置不回收；若内含线程/锁/句柄存在陈旧状态风险，建议并入 #03 所有权改造为实例成员或静态值对象	zhz3项目完整技术档案.md:48725-48734
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	48986-49174	ok	B5 G1-S1 证据：基线核实、B5 范围清单（ps2xTest/ps2xIOP/tests/elf_analyzer/pixdiff/根 CMake 测试段）、台账归属、生成代码机器扫描、既有清单复核、pixdiff 与 IOP exe 复跑、第三方项、重复快照、写入边界
DOC	_diag/r10_b5_g1-s1_evidence.md	48986-49174	B5 台账：01 elf_analyzer  likely 分支延迟槽漏边、16 CTest 注册、17 Py2 元组形参、18 SDL filters 多余标签、20-25 r7 快照、26 pixdiff；扫描 23245=15 entry+23227 sub+3 注册表，函数文件 23242，360 文件 >100KB
FINDING	既有清单复核口径：C/C++ 语法树+入口/注册 23,242、纯语法树 5,515，尝试解析合计 28,757；C/C++ 解析待核 1,885（非 C/C++ 13）；3 个大文件仅文本检查；Python 229、PS5.1 语法 48、二进制仅登记 2,737；1,885 疑点与 3 大文件未做逐行语义审查	zhz3项目完整技术档案.md:49116-49126
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	49178-49236	ok	B5 G1-S1 提交 prompt：致 GPT 通道的自检/范围/台账/Step2 交付物登记请求，附 Gemini 回执路径
DOC	_diag/r10_b5_g1-s1_prompt.md	49178-49236	prompt：基线 HEAD cb0e586a/17 行/exe F4844031E6BF/ctest 0；B5 范围 ps2xTest 27 文件+ps2xIOP/tests 5 文件；台账 01/16/17/18/20-25/26；扫描 23245/23242
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	49238-49278	ok	B5 Gemini 回执：裁决【正确/通过】放行 Step 2；范围准确、补登齐全、无走偏
DOC	_diag/r10_b5_g1-s1_reply_gemini.md	49238-49278	4 Neon conv=c_b9ff960a3168c942 req=r_abe0d211580c4355 resp=rc_aa6994fcd3faf469；放行 Step 2 只读分析/审计/设计；后续 #01/#16/A-B 与 COMPARE 规范
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	49280-49300	ok	B5 GPT 回执：裁决【对/通过】同意进入 Step 2（G1 只读）
DOC	_diag/r10_b5_g1-s1_reply_gpt.md	49280-49300	GPT-6.1 Terra 极高 conv=6b24ec19-06b0-83e8-84e5-eb07a68693ba；核验 Gemini 回执 c_b9ff960a3168c942 与两份 G0 回执；通过放行
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	49308-49420	ok	B5 G1-S1 正式报告：双通道回执核验、范围清单、条件项、5 轮重提历史、最终判定通过及产出文件
DOC	_diag/r10_b5_g1-s1_report.md	49308-49420	报告：任务 234e1d51 退出 0；GPT 附注无法独立核验封装退出码/锁协议/JSON 字段；重提 5 轮（锁超时/并发拒绝/SSL 握手失败/480s 硬超时/4b 暂不放行/5 双通道通过）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	49422-49663	ok	B5 G1-S2 证据：#16 CTest 注册空核实与 G2 设计、#01 likely 分支漏边逐行分析与测试规格、#26 pixdiff 复跑、#17/18 第三方、#20-25 快照、生成代码机器审计、A/B 与 cmpfix 方案设计
DOC	_diag/r10_b5_g1-s2_evidence.md	49422-49663	#16：根 CMake 无 enable_testing/add_test，PS2X_BUILD_TEST/PS2X_IOP_BUILD_TESTS 默认 OFF，ps2x_tests 无 add_test；#01：elf_analyzer.cpp L1397-1402 把 likely 未命中 PC+8 边整体丢弃；注册表 register_functions.cpp 35,391,903B
FINDING	#01 缺陷细节：L1397-1400 likelyBranch=BEQL/BNEL/BLEZL/BGTZL；L1402 仅当 !likelyBranch 才加 fall-through 后继（step=hasDelaySlot?8:4）；根因是把"延迟槽是否执行"与"是否存在 fall-through 边"绑成同一条件；G2 备忘需核查 R5900 REGIMM/COP1 likely（BLTZL/BGEZL/BLTZALL/BGEZALL/BC1FL/BC1TL）是否枚举覆盖	zhz3项目完整技术档案.md:49497-49540
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	49665-49728	ok	B5 G1-S2 提交 prompt：内联 #16/#01/#26/#17/#18/#20-25/扫描/A-B 与 cmpfix 方案，末节仅致 GPT 通道
DOC	_diag/r10_b5_g1-s2_prompt.md	49665-49728	设计：根 project() 后 enable_testing()；ps2x_tests 增 add_test；G2 门禁 ctest -N >0；归档 _diag/r10_ab_runs/<pair>/<variant>/<order>/<UTC>/；cmpfix_v2 120s 由副总控官串行调度
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	49730-49769	ok	B5 Gemini S2 回执：裁决【正确/通过】放行 G1 收尾复核，附两条非阻塞提示（收尾哈希复核、R5900 REGIMM/COP1 likely 覆盖备忘）
DOC	_diag/r10_b5_g1-s2_reply_gemini.md	49730-49769	4 Neon conv=c_b9ff960a3168c942 req=r_0658747e4cf06555 resp=rc_e139e3ceb3f21637；897 tok；#16/#01/#26/17/18/20-25/扫描/A-B 方案核验通过
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	49771-49806	ok	B5 GPT S2 回执：裁决【对/通过】放行收尾复核；T2 静态/动态路径分离必须纠正；其余缺口保持未验证；明示非 G1 Gate 通过、不授权 G2 编码/构建/运行
DOC	_diag/r10_b5_g1-s2_reply_gpt.md	49771-49806	GPT-6.1 Terra 极高 conv=6b24ee23-f0a4-83ee-ad34-35f6b20498ab；response 1876 字符；纠偏：一般条件 BEQL 静态 CFG 保留目标+PC+8 两边；ctest -N>0 仅最低门槛；A/B 需补固定存档/轨迹/战斗窗/p50-p95-p99
FINDING	任务书口径矛盾：§1.5 写 G1/B5 重跑 cmpfix_v2，§6 B5 本步范围写复跑方案；本次限制不启动 runner，实跑不得写成已完成；cmpfix_v2 参考路径/帧对齐/阈值/退出码/实际比较结果当前未运行未验证	zhz3项目完整技术档案.md:49801-49803
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	49808-50007	ok	B5 G1 收尾正式报告：双通道 S1/S2 回执核验、收尾基线复核（根仓 17 行/嵌套仓 27 行）、核心发现要点、未验证项、条件项落实清单、重提历史与阻塞记录
DOC	_diag/r10_b5_g1_final_report.md	49808-50007	嵌套仓 PS2Recomp HEAD 4a2cbbb；23 改+4 未跟踪；B5 负责的 ps2xTest/CMakeLists.txt 与 elf_analyzer.cpp 不在改动列表；S2 GPT 回执 conv 6b24ee23 response 1876 字符
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50009-50044	ok	B5 G2-0A 实测门禁归档：cmake 配置结果、CTest 注册实测（顶层 0 / ps2xTest 46）、两道构建阻塞（ffmpeg 下载卡死、gs_cache 缺 IOP 头）与缓解草案
DOC	_diag/r10_b5_g2-0a_measure_status.md	50009-50044	配置：Vulkan 1.4.370 于 C:/Tools/vulkan-sdk，缺 glslc/glslangValidator，rd 着色器不编译；注册：顶层无 enable_testing(D-B5-02)，ps2xTest 46=ps2x_tests 1+gs_cache 45；阻塞 D-B5-04 ffmpeg ExternalProject 下载无超时、D-B5-05 C1083 iop_types.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50059-50176	ok	B5 G2-0A 待裁决队列草案：D-B5-01 路径可移植化、D-B5-02 顶层 enable_testing、D-B5-03 Vulkan 检索、D-B5-04 ffmpeg 下载、D-B5-05 gs_cache 缺 IOP 头目录，含证据行号与建议改法（不落盘）
DOC	_diag/r10_b5_g2-0a_pending_diff_drafts.md	50059-50176	D-B5-01：15 处 ${CMAKE_SOURCE_DIR}/ps2x... 改 ${CMAKE_CURRENT_SOURCE_DIR}/../ps2x...；D-B5-03：ps2xRuntime:571 find_package(Vulkan REQUIRED) 无条件；D-B5-04：ffmpeg 方案 A OFF stub/B 本地回填 stamp/C 网络修复；D-B5-05：gs_cache 被测后端补 ps2xIOP/include
FINDING	ffmpeg ExternalProject 下载脚本无 TIMEOUT/INACTIVITY_TIMEOUT，file(DOWNLOAD) 可无限挂起；无 URL_HASH 时会删除已存在 zip 再下载，仅丢 zip 到 build-test 不能跳过下载；本地基线 zip 35,240,955 B 已解压 avcodec/avformat/avutil/swresample/swscale	zhz3项目完整技术档案.md:50144-50148
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50178-50286	ok	B5 G2-0A CTest 注册方案（#16）：现状逐行引用、落盘方案（根 enable_testing、ps2x_tests add_test、gs_cache/IOP 不改）、依赖链风险、实证命令与预期
DOC	_diag/r10_b5_g2-0a_plan.md	50178-50286	方案：project() 后 enable_testing()；ps2x_tests add_test WORKING_DIRECTORY $<TARGET_FILE_DIR:ps2x_tests> TIMEOUT 120 LABELS ps2xTest;unit；测试构建显式传 RECOMP/ANALYZER/TEST/IOP_TESTS=ON（非翻默认）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50288-50342	ok	B5 G2-0A 审批 prompt：基线实测、CMake 事实、拟落盘方案、依赖链风险与实证命令，请 Gemini 单通道裁决可否落盘
DOC	_diag/r10_b5_g2-0a_prompt.md	50288-50342	prompt 复核：build cache 四开关 OFF；ctest -N Total Tests 0；方案 A 根 enable_testing、B ps2x_tests add_test、C gs_cache/IOP 已有注册不改
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50344-50374	ok	B5 Gemini G2-0A 回执：裁决【正确/通过】批准落盘；附落盘微调（add_test 置 if(BUILD_TESTING) 内）与配置期注意（对齐生成器/编译器/构建类型）
DOC	_diag/r10_b5_g2-0a_reply_gemini.md	50344-50374	4 Neon conv=c_b9ff960a3168c942 req=r_8b494622c97bfc34 resp=rc_6d764c4acc5aa66e；598 tok；落盘后由副总控官串行配置构建，B5 跑 ctest 归档退出码与输出
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50376-50455	ok	B5 G2-0A 报告：已落盘改动清单（根 CMake +20B enable_testing、ps2xTest CMake +270B 注册块）、精确 diff、边界遵守核对、非 B5 脏状态登记、待串行构建实证步骤
DOC	_diag/r10_b5_g2-0a_report.md	50376-50455	根 CMake 4146B 3377FEE7…；ps2xTest CMake 3300B F5342936…；add_test/set_tests_properties 置于 if(BUILD_TESTING) 块内；未翻默认开关、未改业务/测试源
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50457-50494	ok	B5 G2-0B 通道诊断记录：Gemini 1060 Precondition 阻塞，两轮 attempt=3 exit=1 len=223；本地只读排查（cookie/models/探针组合/sync/accounts）与判定
DOC	_diag/r10_b5_g2-0b_channel_diagnosis.md	50457-50494	1060 在 neon+max/neon+medium/hydrogen+medium webchannel 及 neon+max http 均复现；agx sync 后仍失败；单 Pro 账号无第二账号故障转移；判定服务端/账号侧前置条件未满足
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50496-50579	ok	B5 G2-0B 证据：N4 待核差额核对（1,898/1,893/5 行明细）、pixdiff 与 IOP smoke G2 基线独立复跑、未触碰项
DOC	_diag/r10_b5_g2-0b_evidence.md	50496-50579	非 C/C++ 13=JSON 8+XML 3+脚本 1+Python 1；5 行差额：SDL filters XML、toml11 Py2、dx11 gs backend L191、EeScheduler L96、ps2_runtime L30；pixdiff 6 tests OK 1.275s；两 IOP exe 退出 0
FINDING	N4 计数口径：解析待核列非空 1,898；本次结论=解析待核未定性 1,893；差 5 行已另给定性（3 个 C/C++ 被台账条目覆盖、2 个第三方样例）；未定性维持 1,882 C/C+++13 非 C/C++，3 大文件与 360 >100KB 待核	zhz3项目完整技术档案.md:50506-50536
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50581-50622	ok	B5 G2-0B 提交 prompt：差额定位与计数口径核验、pixdiff/IOP smoke 复跑记录与未证口径，请求放行 G2-0-HW
DOC	_diag/r10_b5_g2-0b_prompt.md	50581-50622	prompt：1,898=1,885+13；5 行差额明细；pixdiff 6 tests 1.275s；两 IOP exe 退出 0；边界未编译/未配置/未跑 runner
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50624-50634	ok	B5 G2-0B Gemini 回执：执行阶段 FAILED，code=1060 Precondition check failed，无有效裁决
DOC	_diag/r10_b5_g2-0b_reply_gemini.md	50624-50634	通道失败：4 Neon SID=oK2bBn...Nufw，FAILED 1060
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50636-50707	ok	B5 G2-0-HW 静态审计报告（重编译链/生成代码）：HW-B5-01 分析器 CFG likely 识别不全、三条 OBS 观察项、维持未验证项与动作边界
DOC	_diag/r10_b5_g2-0hw_report.md	50636-50707	HW-B5-01：elf_analyzer.cpp:1397-1400 仅认 4 顶层 likely，缺 regimm BLTZL/BGEZL/BLTZALL/BGEZALL 与 COP1/COP2 BC；对照 emitter control_flow_emitter.cpp:61-72 isLikelyBranch；OBS-03 FCR31 bit23=0x800000 写侧 fpu_translator.cpp:101-131，ctc1 掩码 0x0183FFFF
FINDING	解码器已把 regimm/COP1/COP2 BC 标为 isBranch+hasDelaySlot（r5900_decoder.cpp:406-407/416-417/810-815/845-848），但分析器 likelyBranch 未识别；emitter 对 likely 延迟槽仅置于 if(taken) 内(control_flow_emitter.cpp:489-508)；两侧口径不一致，缺陷主要影响分析器/导航静态工具	zhz3项目完整技术档案.md:50664-50676
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50709-50778	ok	C1 G1-S1 提交 prompt：Critic 红队身份、审查范围（B1R/B2/B3/B4R/B5 报告 + B4 违规记录）、可写边界、G1 红线、基线关键数字、自检结论与放行请求
DOC	_diag/r10_c1_g1-s1_prompt.md	50709-50778	17:25 用户指令 GPT 全面停用；C1 可写 _diag/r10_c1_* 与 r10_c1_verify\**；14 个基线源码文件哈希 14/14 一致；wrapper r10_ask_commanders.ps1 默认 Gemini-only
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50780-50824	ok	C1 Gemini S1 回执：裁决【通过】放行 G1-S2；身份/范围/红线判定正确，附 S2 执行四点提醒
DOC	_diag/r10_c1_g1-s1_reply_gemini.md	50780-50824	4 Neon conv=c_53bd5c4ebfa72070 req=r_b43017b49b4f4ddb resp=rc_cbd64968c64f13fd；816 tok；提醒 verify 脚本禁编译器/禁跑 exe、行号一致性标红、B4 违规隔离核验
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50826-50881	ok	C1 G1-S1 报告：范围登记、基线复核表、回执四项判据核验、S2 待办四点
DOC	_diag/r10_c1_g1-s1_report.md	50826-50881	wrapper r10_ask_commanders.ps1 -Agent C1 -Step G1-S1；comm 17:38:24 gemini=True conv=c_53bd5c4ebfa72070 gpt=SKIPPED；14/14 基线哈希一致
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50883-50944	ok	C1 G1-S2 红队审查 prompt：被审产物与回执身份核验表、独立复算关键结果（扫描/obs 日志/源码行号抽样/哈希复算）、发现分级摘要
DOC	_diag/r10_c1_g1-s2_prompt.md	50883-50944	五代理回执 conv：B1R c_21dcc14cc59f9bcc、B2 c_7fce6fcbb02a0ced、B3 c_ef2d5e8ff7ad3a34、B4R c_73def4a3f1adb2aa、B5 c_b9ff960a3168c942；C1 复算 recomp_source 23245/23242 与 B5 逐项一致
FINDING	C1 独立复算 obs3（33 窗）：fence_max 4839/bp_max 4700/busy_max 4913/idle_max 21906；gsq busy 3933-6341/idle 0-18113/blocks 11-34/peakKb 8349-8447/pkts 3136-3776；gsq2 draws 149586-310881/submit 2827-4238/build_sum=0；zpkt zero 33363/image 26546(≈79.6%)	zhz3项目完整技术档案.md:50931-50932
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50945-50985	ok	C1 G1-S2 prompt 尾段：§6 发现分级（无硬性阻塞；N1-N8 非阻塞注记；已核实一致项）、§7 专项核对结论（M2 rev2/PERSIST_RUN/B4 违规留档/28 条归属）、§8 八类未验证项、§9 裁决请求
FINDING	C1 §8 未验证项清单（G2 前不得写成已证）：exe 与源码一致性、两 IOP exe 快照一致性/覆盖/越界、B3 T1-T15 oracle 闭合与 V4-5 语义、23,242 函数文件可编译性、pixdiff/IOP smoke 独立复跑、03 压测/11 生产者/19/27/28 生效值/05/10 残差、RING CreateBuffer 目标 GPU 合法性与历史 A/B 复核、SKIP_SCISSOR 静态门禁核对；§7：M2 rev2 双源混合零回退/ZMSK=0 原生支持为设计分层未编码；PERSIST_RUN 未做帧对齐图像状态比对，COMPARE=1 不能替代终验	zhz3项目完整技术档案.md:50967-50976
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	50986-51027	ok	C1 Gemini S2 回执：裁决【通过】放行 G1-S2 红队审查，携带边界条件/N1-N8 注记/§8 未验证清单进入 G1 Gate 汇总，无需补证
DOC	_diag/r10_c1_g1-s2_reply_gemini.md	50986-51027	4 Neon conv=c_53bd5c4ebfa72070 req=r_18a2df798b659612 resp=rc_076b5dce7e38d886；953 tok；Gate 携带要求：口径锁定 C1 复算、N3/N6/N7+§8 挂 G2 前置、B4 违规附件留存、N8 探针禁令持续
FINDING	C1 八条非阻塞注记：N1 B2 zpkt 26546/33363 为累计行口径（逐窗求和 72928/91663，79.6% 接近）；N2 gsq 前三窗区间与全 33 窗须注明样本范围；N3 SKIP_SCISSOR 仅验收方案未静态定位（scissorSkipOn gs_frontend.cpp:597）；N4 1,893 vs 1,898 差 5 行分类口径待对齐；N8 test_frame_accounting.py 36-40 MSVC 探针禁只读阶段再执行	zhz3项目完整技术档案.md:50955-50962
END	unit_15	2026-12-20

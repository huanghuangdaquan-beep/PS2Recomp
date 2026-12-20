START	unit_17	2026-12-20T00:00:00+08:00
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	56763-57256	ok	B3第11轮G1第2批定稿报告：P5统一帧ID/VIF1worker纯计算与等待拆分设计、#15 VIF0解包问题复核
DOC	_diag/r11_b3_g1b_report.md	56763-57256	VIF1侧P5定稿：busy含GS反压（直接+经Vu1Exec传递），D1选独立线程标识，#15 VIF0为P1不阻塞P0
FINDING	Vif1Worker/Vu1Exec/GsWorker为三个不同线程；g_waitTicks[8]索引3=gs_backpressure(多线程聚合)、4=vif1_worker_busy(仅worker)、6=worker_idle，二者不可直接相减算纯计算	zhz3项目完整技术档案.md:56847-56871
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	57257-58020	ok	B4R第11轮G1(P0)证据与设计包：统一帧ID(PS2X_FRAME_TRACE)/vif1_worker拆分(PS2X_VIF1_SPLIT)/帧计数核验/IOP JALR核验/工作区复核
DOC	_diag/r11_b4r_g1-p0_report.md	57257-58020	new_fps是presenter观测锁存新序号变化次数/秒，非Δseq也非成功呈现；[wait]窗4-22s不能与1s [fps]窗配平
FINDING	DX11后端默认 runBatch_=false、skipEmptyMask_=0、statEvery_=10；RUNBATCH/SKIP_EMPTY仅由 r8/r9_ab_matrix.ps1、r9_g2_drv_compare3.ps1 经 ExtraEnv 显式设置，启动bat与run.ps1均未设	zhz3项目完整技术档案.md:57977-57993
FINDING	IOP JALR 先锁存rs→写rd=pc+8(rd=0被writeRegister丢弃)→目标用锁存值；iop_emulator_tests.cpp:952-979 已覆盖 rd=0/16/31、rd=rs、延迟槽，未运行	zhz3项目完整技术档案.md:57878-57926
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	58021-58168	ok	B4R↔B3 P5对齐清单：已对齐项/待闭合分歧D1-D2-D3/钩子落点行号表/冻结哈希表/总指挥定稿记录
DOC	_diag/r11_b4r_g1b_align_b3.md	58021-58168	D1定稿选(a)独立线程标识t_isVif1ParserWorker；D2定slot3=wait_vu_drain、slot2=wait_ring_or_other；D3不入首版
FINDING	钩子落点行号：slot1 interp flush 共7站 interpreter 1810/2494/2573/2637/3004/3213/4412；slot0 vu turn 1788/1805仅在双执行器verify路径(默认OFF)，默认路径同类等待走D2 vpDrain	zhz3项目完整技术档案.md:58114-58123
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	58169-58234	ok	B4R G1b 呈报prompt：构建前只读取证、两DX11文件编入与无/O1证据、B3对齐清单与请总指挥裁决项
DOC	_diag/r11_b4r_g1b_prompt_gemini.md	58169-58234	CMakeCache: Release/Ninja/MSVC14.44.35207, 编译标志 /O2 /Ob2 /DNDEBUG，全树 /O1 0命中；旧exe 173,209,600B 不作基线
FINDING	构建配置：PS2X_BUILD_TEST=OFF、PS2X_ENABLE_SDL3=ON、RECOMP_ENABLE_UNITY_BUILD=ON(batch256)；ps2_dx11_gs_backend.cpp 无条件编入静态库，ps2_dx11_present.cpp 条件为 SDL3 AND NOT ANDROID AND NOT VITA；recomp_source_clang.lib 221,304,638B 预编译	zhz3项目完整技术档案.md:58196-58205
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	58235-58273	ok	总指挥合并裁决回执：B1R通过(P1→P2→P3实跑)、B4R通过并触发构建路径纠偏；D1选(a)D2采纳D3不入首版
DOC	_diag/r11_b4r_g1b_reply_gemini.md	58235-58273	禁止直接构建旧build/(缓存绑定旧绝对路径chats/2026-12-16/new-chat)；改由副总控官串行新建build-r11/洁净目录；P4 GPU_TS须用3-4帧环形查询池
FINDING	P4 GPU时间戳纠偏：GetData(...,0)非阻塞读取且丢弃Disjoint=true方向可行，但必须用3-4帧环形查询池(读3帧前query)，否则同帧GetData在DX11异步管线下几乎必然S_FALSE拿不到样本	zhz3项目完整技术档案.md:58250
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	58274-58552	ok	B4R G1b主报告：构建前现场冻结记录、两DX11文件编入与无/O1证据、B3 P5对齐清单、回执坐标与总指挥定稿、未验证项
DOC	_diag/r11_b4r_g1b_report.md	58274-58552	旧build.ninja绑定旧chats绝对路径1239处、compile_commands 4437处；recomp_source共23,245文件(23,243 .cpp)；预编译库221,304,638B mtime 12-17 11:29:19
FINDING	cl.exe命令行含 /GL /fp:fast /arch:AVX2 /GS- /Qspectre- /Zi /Oi /Gy /Gw /GF；链接 /FORCE:MULTIPLE /DEBUG /LTCG /OPT:REF /OPT:ICF；recomp_source最新mtime 12-17 10:58:33 早于库构建时间	zhz3项目完整技术档案.md:58443-58446,58542
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	58553-58593	ok	B5 G2-0门禁收口呈报prompt：修复LNK2005 CloseWindow与43个LNK2019、重配重建跑ctest，39通过11失败
DOC	_diag/r11_b5_g1b_prompt_gemini.md	58553-58593	ctest Total 50：78%通过11失败(CTEST_EXIT=8,116.12s)；ps2x_tests SegFault 0xC0000005；clut 10项Failed；旧基线gs_cache从未链接成功无可对照
FINDING	低内存护栏：首轮--parallel 8拉起4个LTCG链接、14个link.exe各~1.1GB，空闲内存跌至325MB被taskkill；后续逐目标--parallel1串行链接，编译最多--parallel4	zhz3项目完整技术档案.md:58586
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	58594-58615	ok	B5门禁收口总指挥回执：附条件通过/放行；链接处置通过；LNK4006接受现状；11项失败归P1已知基线不阻塞G2主线
DOC	_diag/r11_b5_g1b_reply_gemini.md	58594-58615	永久构建铁律：编译≤--parallel 4，LTCG链接必须--parallel 1串行独占；锁定39/50为G2零回退底线；路线 build-r11冻结→P1/P2/P3→G2-1(D1+D2)→G2-2(RING)
FINDING	11项未通过归P1已知基线失败不阻塞G2主线；LNK4006审计缺口接受现状，仅后续查ps2x_tests SegFault怀疑符号覆盖时单目标复查	zhz3项目完整技术档案.md:58607-58608
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	58616-59021	ok	B5 G2-0门禁收口主报告：符号归属复核、CMake最小diff、链接审计LNK2005/LNK4006缺口、8个PE核验、ctest 39通过11失败归因未决
DOC	_diag/r11_b5_g1b_report.md	58616-59021	gs_cache后端由STATIC改INTERFACE链ps2_runtime+Threads::Threads，移除gs_cpu_backend/gs_frontend/ps2_gs_memory独立重复编译；43个LNK2019符号全归属ps2_runtime
FINDING	测试exe依赖vulkan-1.dll(位于C:\Tools\vulkan-sdk\Bin)，缺失时0xC0000135退出、ctest表现为120s超时；ps2x_tests.exe 14,087,168B，其余7个测试exe 3.4-4.3MB	zhz3项目完整技术档案.md:58921-58932
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59022-59071	ok	C1红队静态审prompt：G0-0卫生哈希复核、各战区证据完备性核查、4项Must Fix纠偏、resume4修复条件与附条件通过建议
DOC	_diag/r11_c1_g1b_prompt_gemini.md	59022-59071	纠偏-1: SKIP_SCISSOR在gs_frontend.cpp:8486早返缺RD门控(对照PERSIST_RUN 593已挂)；纠偏-2: B4R/B3等待点锚点漂移，真实等待点memory 773/interpreter 1315-1516/vpDrain 2285/arbiter 282-604
FINDING	C1复核出 B5 证据不全：link_rerun.log仅texture/clut两例，memory exe未入日志；FFmpeg disabled但CopyFfmpegDlls.cmake:11仍找DLL致FAILED；configure未打印Vulkan_FOUND结论而链接期有vk符号	zhz3项目完整技术档案.md:59058-59059
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59072-59107	ok	C1红队静态审总指挥回执：C1对/通过，4项纠偏全部采纳并对对应战区设前置门禁，不整体打回
DOC	_diag/r11_c1_g1b_reply_gemini.md	59072-59107	纠偏1挂B2门禁(补!ps2xRdActive门控)；纠偏2挂P5编码前置(按memory 773/841等锚点重写落点表)；纠偏3/4挂B5门禁闭环；下一节点一次性合批第2批收口Gate
FINDING	合批收口4项：B5门禁全绿(46/46 ctest)、B3+B4R校准P5落点表经C1复核、C1红队复核结论、副总控官build-r11洁净基线冻结含RECOMP_CLANG_LIB SHA256及P1/P2/P3实测初值	zhz3项目完整技术档案.md:59096-59100
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59108-59358	ok	C1红队独立静态审主报告：基线G0-0实测、逐战区证据完备性核查、探针设计自洽性反例、4项Must Fix分级清单、resume4修复条件核查
DOC	_diag/r11_c1_g1b_report.md	59108-59358	无致命阻断；纠偏1 SKIP_SCISSOR 8486缺RD门控；纠偏2锚点漂移真实等待点memory 773/interpreter 1315-1516/vpDrain2285/arbiter 282-604；纠偏3 memory exe证据缺；纠偏4 FFmpeg DLL后处理与Vulkan_FOUND未闭环
FINDING	合批谓词源码策略：bbox相交即flushPending(0)、槽满flushPending(1)、状态切换本身不刷盘(每槽携完整状态)；D2表述与源码不一致需对齐；透明混合/深度页不交在页级粒度未证	zhz3项目完整技术档案.md:59237-59240
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59359-59535	ok	第11轮阶段1-2任务书草案呈报prompt：目标机i3-4170/HD4400/12GB，第10轮继承状态、实测数字、六子代理分工与G0-G4计划、验收红线
DOC	_diag/r11_g0_prompt_gemini.md	59359-59535	战斗窗240s：presents270/gpuPrims 926万/avgBatch1.044/ovl97.1%/runCalls234752；draw 320-340ms、upd101-106ms、push15ms；目标稳态≥10FPS冲刺15-20
FINDING	六战区单写者分工：B1R DX11后端/B2 GS前端GIF/B3 VU1VIF/B4R运行时平台脚本/B5测试分析器审计/C1红队只读；测试源与注册由B5唯一写；ctest build-test ps2xTest 46条	zhz3项目完整技术档案.md:59496-59505,59476
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59536-59573	ok	r11_g0_prompt_head：任务书草案呈报prompt的头部摘要段(与r11_g0_prompt_gemini.md前半重复)，含目标机/仓库/exe/第10轮继承状态与实测数字
DOC	_diag/r11_g0_prompt_head.md	59536-59573	头部副本：新帧0.33-2.21/s、avgBatch1.044、等待链4138ms窗gs_busy4119/backpressure3740/worker_busy3944(95.3%)；RING单次A/B upd 70.69→15.19ms
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59574-59675	ok	总指挥阶段1-2诊断回执：部分对存在缺口；因果分层(拆批失效+上传为主因，像素UAV待证)；14单打包并入G1；D-B5-01..05门禁裁决；P0/P1/P2分级与G1.5里程碑
DOC	_diag/r11_g0_reply_gemini.md	59574-59675	基线三元组=新帧吞吐+帧间隔分布+图像零退化；5项隔离实验：洁净同源基线/Null-PS/Skip-Draw/GPU Timestamp+ovl直方图/统一帧ID拆分；B1R头号任务拆97.1%ovl并把avgBatch从1.04提至5-20
FINDING	红线补充：无探针不开刀；画质门禁量化写死r9_pixdiff RGBA四通道阈值；存在未跟踪源码或未批准开关/O1时跑分判无效；取消握手自检类请示，G1按批次合并呈报压低调用60%+	zhz3项目完整技术档案.md:59664-59668,59650
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59676-59824	ok	G0 Gate 呈报prompt：任务书G0定稿全文(按20:31诊断5项纠偏修订)，含核心结论/量化阈值/P0-P2分级/G1.5探针规格/六战区分工/14单处置表/G0-G4计划
DOC	_diag/r11_g0_sign_prompt_gemini.md	59676-59824	画质门禁：纯提交上传拆批重构默认0差(max_abs=mean_abs=0)；容差≤1/255且差异像素≤0.01%须事先声明经批准；G1.5五探针 P1洁净基线/P2 Null-PS/P3 Skip-Draw/P4 GPU Timestamp+ovl直方图/P5统一帧ID拆分
FINDING	14单合并处置：纯握手仪式单作废不再耗配额；B1R/B5/B2/B3/B4R/C1 各包底稿并入本轮G1；D-B5-01/02/05批准方向，03/04附条件批准(Vulkan显式开关PS2X_ENABLE_VULKAN、FFmpeg测试显式跳过禁造假桩)	zhz3项目完整技术档案.md:59782-59798
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59825-59854	ok	r11_g0_sign_prompt_head：G0 Gate 签字呈报的头部摘要段(与sign_prompt_gemini前半重复)，7项纠偏落点对照与请裁项
DOC	_diag/r11_g0_sign_prompt_head.md	59825-59854	头部副本：G1按P0组(B1R+B2+B4R+B5)/P1组(B3+C1)合批；B5唯一写根CMakeLists撤/O1；DX11三文件纳管由B1R执行复核
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59855-59907	ok	G0 Gate 总指挥签字回执：批准G0定稿/放行启动6子代理，附2条执行约束；首轮两批合批呈报范围定义
DOC	_diag/r11_g0_sign_reply_gemini.md	59855-59907	约束1消除Git索引竞争：B5唯一写根CMakeLists/.gitignore/CTest文件；三DX11文件git add由副总控官串行执行，B1R/B4R只读复核；约束2线B重编必须等线A卫生完成
FINDING	首轮合批：第1批=G0-0卫生+基线冻结/B5 G2-0门禁/P0组G1设计(B1R探针B4R P5 B2验收)；第2批=P1组B3+红队C1；禁止单代理零碎敲门	zhz3项目完整技术档案.md:59892-59901
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59908-59943	ok	G1 Gate第1批截断续接prompt+1060失败回执+G1 Gate第1批合批呈报prompt起始
DOC	_diag/r11_g1a_cont_prompt_gemini.md	59908-59915	上一条回复截断(止于B1R红线无ROV的HD4400 DX11处)，请接续完成第2条B2/B4R裁决、第3条B5两处链接阻断处置、第4条洁净基线重编、第5条G1.5与第2批放行条件
DOC	_diag/r11_g1a_cont_reply_gemini.md	59916-59927	执行FAILED，服务端 code=1060 Precondition check failed(账号侧限流)，无有效裁决
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	59944-60105	ok	G1 Gate第1批prompt正文+截断回执(resume2 1060)+resume3补全裁决回执；含G0-0卫生实测、B5两处链接阻断、P0组G1设计包要点、5项请裁
DOC	_diag/r11_g1a_prompt_gemini.md	59928-60016	ctest -N 46 tests(ps2x_tests 1 + gs_cache texture12/clut20/memory13)；ps2EntryRunner 16.9MB缺DLL 0xC0000135不作基线；43个LNK2019符号归因gs_cache三cpp独立编译未链运行时对象
DOC	_diag/r11_g1a_reply_gemini.md	60017-60044	总评附条件通过；卫生/B1R/B2/B4R设计包通过；B5门禁未闭合；回执在B1R红线处截断(执行阶段仅ROUTED->STREAMING，439tok)
DOC	_diag/r11_g1a_resume2_reply_gemini.md	60045-60056	执行FAILED，code=1060 Precondition check failed，无有效裁决
DOC	_diag/r11_g1a_resume3_reply_gemini.md	60057-60108	补全裁决：B5 CloseWindow批准仅ps2x_tests加/FORCE:MULTIPLE并附LNK4006唯一符号摘录；gs_cache批准方案(a)链ps2_runtime移除三cpp重复编译、否决(b)豁免；build/增量重编勿清空；门禁全绿前禁合入新运行时源码
FINDING	resume3回执遥测实际响应模型标注为4 Hydrogen(非4 Neon)，COMPLETED；link_rerun中ps2x_tests LNK2005 CloseWindow来自raylib.lib(rcore.c.obj)冲突user32.lib(USER32.dll)	zhz3项目完整技术档案.md:60103-60104,59975
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	60106-60153	ok	resume3尾部遥测+resume4模型核验prompt(4 Hydrogen≠4 Neon判无效)+resume4回执4 Neon身份重申4条裁定
DOC	_diag/r11_g1a_resume4_prompt_gemini.md	60109-60132	resume3页脚实际响应模型4 Hydrogen而请求-m neon，按判据回执无效；请4 Neon核验补全裁决是否本人所作并逐项重申CloseWindow/gs_cache/基线/编码禁令4要点
DOC	_diag/r11_g1a_resume4_reply_gemini.md	60133-60154	4 Neon COMPLETED重申：批准ps2x_tests单目标/FORCE:MULTIPLE+LNK4006唯一符号摘录；gs_cache批(a)否(b)；build/增量不清空由副总控官串行；门禁全绿裁决前禁合入新运行时源码
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	60154-60340	ok	G1a resume截断prompt+1060回执；G2紧急授权ask1/回执；G2-1 tile D1+D2实测+P2/P3定性ask2/截断回执/resume续写prompt
DOC	_diag/r11_g1a_resume_prompt_gemini.md	60155-60186	原会话续问两次遇1060，新建会话补齐B2/B4R裁决、B5两处链接阻断处置、基线构建、放行并行4项；已确认事实清单复用
DOC	_diag/r11_g1a_resume_reply_gemini.md	60187-60198	执行FAILED，code=1060 Precondition check failed
DOC	_diag/r11_g2_ask1_prompt_gemini.md	60199-60222	用户指令请你完全修复；build-r11洁净基线编译中(FFmpeg R11_OFFLINE_REUSE守卫,zip 35,240,955B)；B5六目标EXIT=0；请示基线冻结后直入G2不等ctest、P4/P5是否跳过、D1+D2组合、RING优先级
DOC	_diag/r11_g2_ask1_reply_gemini.md	60223-60256	批准直入G2；跳过P4/P5(仅avgBatch仍<3再补轻量ovl计数)；D1+D2附条件批准：禁CPU逐像素暴算/全屏memset，优先AABB快通过+粗Tile位集SAT；RING先D1+D2第二批严禁混编；伴随指标avgBatch/gpuPrims/gpuDraws/draw/upd/push
DOC	_diag/r11_g2_ask2_prompt_gemini.md	60257-60295	G2-1 tile位集实测avgBatch1.044→1.019无增益，98%候选与16px tile相交(avg bbox≈251px²)；P2 Null-PS 1→3.5fps draw259→36ms；P3 Skip-Draw 8fps；原假设被推翻：PS/UAV为最大头
DOC	_diag/r11_g2_ask2_reply_gemini.md	60296-60324	纠偏天花板算术：P1→P2省~670ms(75%)全为PS/UAV执行反压；不降PS即使avgBatch∞天花板~1.2-1.5fps；封存G2-1 tile方案；否决(a)逐像素CPU D1；批准(b)主攻PS/UAV热点+核查已有HW_RT(ps2_dx11_gs_backend.cpp:4092 hwCandidate)；回执截断于STREAMING
DOC	_diag/r11_g2_ask2_resume_prompt_gemini.md	60325-60332	续写请求：回执在Q2(b)第2点硬件RTV/DSV消除UAV原子处截断，请续写剩余裁决与Q3答复≤300字
FINDING	P2/P3铁证：P2空PS/VS保留34k draw→3.5fps，draw提交仅占次级空间；P3跳draw→8fps；三道墙依次PS/UAV~670ms→Draw/RING上传~65-90ms→P3残余~100ms；冲≥10fps须依次打穿	zhz3项目完整技术档案.md:60280-60283,60308
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	60341-60410	ok	ask2 resume回执续写完成+ask3 PS_STATS/HW_RT审计prompt+回执+gate_ledger台账起始
DOC	_diag/r11_g2_ask2_resume_reply_gemini.md	60333-60355	续接：HW光栅化单Draw天然保序可同时消UAV原子与ovl拆批；HW_RT受限则做UAV PS特化拆快路径着色器；PS/UAV提速后接G2-2 RING压upd28-53ms；Q3附条件认可COMPARE=1独立进程验正确性，PERSIST/SKIP_SCISSOR与G3仍须r9_pixdiff四通道0差
DOC	_diag/r11_g2_ask3_prompt_gemini.md	60356-60369	PS_STATS 180s：psPrims7.02M/psTme6.94M(98.9%)/psAbe7.02M(99.98%)/psAte4.48M(63.9%)/psZNA99.96%/psHwOk=0；shadePx18.5亿≈9.3M px/present(40×过绘)；HW_RT漏斗step7=96.66%被step8 ABE=0卡死0%命中
DOC	_diag/r11_g2_ask3_reply_gemini.md	60370-60398	批准阶段收口；下一批选HW_RT W2不做UAV PS特化：固定管线ROP+硬件DSV Early-Z砍40×过绘，硬件光栅化保序同步破avgBatch拆批墙；硬红线：核colclamp位解码、严控ABE白名单+0x80=1.0缩放、atstAfail3.17%与反馈页冲突一律回退UAV
FINDING	670ms主墙=~9.3M px/present uber-PS(近全量tme+ABE+FGE+Z比较)在HD4400执行；无16-bit FBO→无Interlocked；Draw提交36ms；upd28-53ms；HW_RT前7步已过96.66%仅被ABE=0第8步卡0%	zhz3项目完整技术档案.md:60365,60383
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	60411-60560	ok	gate_ledger台账主体：阶段1-2/G0 Gate/原5代理不可达/G0-0卫生/G1第1批/B5门禁实测/缺失条款补齐/build-r11配置构建/FFmpeg解除/G2授权/P1基线/G2-1无增益/P2P3定性/PS_STATS/HW_RT裁决
FINDING	防崩机干预：B5 --parallel 8 同时链4目标致14个link.exe各~1.1GB、LTCG 600s+ CPU，空闲内存跌至325MB近乎卡死；taskkill /T /F 终止后改逐目标--parallel 1链接独占；编译最多--parallel 4	zhz3项目完整技术档案.md:60506
FINDING	FFmpeg下载阻塞根因：download-ffmpeg_external.cmake 无URL_HASH时check_file_hash判has_hash=FALSE→file(REMOVE)已存在zip后重走GitHub下载挂起；处置R11_OFFLINE_REUSE守卫本地zip存在即return；zip被截断2,842,624B从旧build复制完整35,240,955B	zhz3项目完整技术档案.md:60515-60516
FINDING	P1零改动基线(build-r11)：presents200/gpuPrims8.26M/gpuDraws7.91M/avgBatch1.044/ovl7.68M/runCalls209,204；cycMs draw70057.6 upd14337.7 push2804.0 bind165.3；new_fps≈0.998-1.000，ft稳态p50 895ms；frame_publogo.png tick242 hash0x3662c524	zhz3项目完整技术档案.md:60538-60540
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	60561-60646	ok	gate_ledger收尾+r12_survey_report普查报告起始：HW_RT Survey扩展三行口径、验证不变量、win1-6实测段长/estDraws/归因/Early-Z分桶
DOC	_diag/r11_gate_ledger.md	60399-60564	第11轮门禁台账：G0/G1/G2各节点裁决回执坐标、B5门禁两类链接阻断处置、build-r11基线冻结(173,209,600B 00:16:30)、P1基线/G2-1封存/P2P3定性/PS_STATS/HW_RT W2选型
DOC	_diag/r12_survey_report.md	60565-60658	R12 HW_RT Survey扩展普查：口径A StrictState/口径B PipelineOnly；estDraws=hwSegs+uavPrims；段长12桶；earlyz四桶(ate0/always/geAr0→earlyOk,余discard)；win2-6均值55,186 prims/帧 W2 96.73% hwAvgLen287.9 estDraws1992/帧 earlyOk99.42% discard0.56-0.60%；段均长<5不成立:StrictState HW段均287.9(max2.8k-4.7k)、PipelineOnly 1109.8(max8515);真凶3.2%非W2图元:estDraws~1992/帧中~1750为UAV逐图元Draw(95%+);UAV按段合批→~158 draws/帧→1.7-4.0ms;draw实测290ms/帧÷26872 draws≈10.8µs/次
FINDING	拆批归因win2-6每帧：blend79.8/depthAtst35.0/uav翻转25.4/texFb16.0；口径A另tex0Clut130.7+primType110.9，口径B不拆这两项；other桶实测100%primType(iip/mode/xyoff/scan全0)；earlyOk=ate0+always+geAr0=w2Prims−discard	zhz3项目完整技术档案.md:60627-60643
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	60647-60768	ok	r12 survey判读收尾+r13 phase0快查报告(COLCLAMP核清/zpsm/nonW2归因/Phase1输入清单)+phase0源码摘录索引起始
DOC	_diag/r13_phase0_report.md	60659-60729	COLCLAMP已核清:100%图元raw==0x1(bit0=1 CLAMP高位全0),hwW2_&&colclamp==1ull语义等价;潜伏bug L4176-4187 raw==0(MASK)会漏过放行;zpsm全PSMZ32(48) Z16/Z24=0 D32_FLOAT无损;As>0x80占0.624-0.687%
FINDING	non-W2 3.26%成因(win2-6均值):atst桶93.3%、texFb4.48%、notTri0.78%、z32hi0.77%，alpha/date/pabe/fba/dthe/fbmsk/scissor/texCfg全0；neverFbOnly占non-W2 81.8%(≈2.6%全场≈1303图元/帧)，AFAIL实际只用FB_ONLY(1)，ZB_ONLY/RGB_ONLY从未出现；收编neverFbOnly后non-W2残余3.26%→~0.65%	zhz3项目完整技术档案.md:60710-60720
FINDING	Phase1现状缺口:HW_RT走DrawInstanced(4,count) bbox-quad VS无真实Z输出,shade()内discard做边裁剪/ATST;hwEvaluate仍要求zmask&&ztst==1(无DSV比较);resolveHwRt走staging Map(READ)CPU同步回读;DrawInstanced(6)顶点拉取/earlydepthstencil/真实DSV均未做	zhz3项目完整技术档案.md:60726
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	60769-60959	ok	source_extract: kVsSrc bbox-quad VS(SV_InstanceID选slot/无Z输出)+kPsSrcA起始:PSM读取readPsm(CT32/CT24/Z32/Z24/C16/Z16/T8/T4/T8H/T4HL/T4HH)与表偏移常量
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	60960-61152	ok	source_extract: writePsm(16位色InterlockedAnd/Or半字RMW)+rgba5551/8888互转+applyTexa(AEM/rgbZero/TA0/TA1)+lookupClut+wrapCoord+samplePoint+sampleTexture双线性lerpChannel
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	61153-61195	ok	source_extract: kPsSrcB combineTexture(TFX 0 modulate/1 base/2 add/3 blend,hasA= TCC)+rmw函数签名(writeRgb/Alpha/Depth/writesFb/zmethod/preserveDestAlpha/is16)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	61196-61321	ok	source_extract: rmw D-TEST(transparent test datm)/ZTEST(zmethod1始终过/2 zv>=/3 zv>)/ABE混合(ASEL-BSEL-CSEL-DSEL+CAlpha, PABE&a<0x80跳过)/FBMSK/preserveDestAlpha/16位转换/ZMASK不写深度；kPsSrcC PixelIn+shade起始(sprite分支TME/FST)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	61322-61439	ok	source_extract: shade三角形分支-重心坐标w0/w1/w2(eps1e-4边裁剪)+ds双精度Z插值+IIP顶点色/TME纹理采样+FGE雾混合(fr/inv按位8位)；ATST分类8种比较(never/always/</<=/==/>=/>/!=)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	61440-61548	ok	source_extract: AFAIL四模式(1 FB-only/2 Z-only/3 FB+RGB/4全弃)写掩码；zmethod/test>>17；preserveDestAlpha=writeRgb&&!writeAlpha&&fpsm0；kPsSrcC main(iid+g_slotBase)；HwBlendKey双源混合键(enable/src/dst/blendOp/factorKind/fix)；HW VS补丁加slot TEXCOORD0并D3DCompile vs_5_0
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	61549-61693	ok	source_extract: HW PS补丁(vram u0→u1避X4509寄存器冲突,删UAV-RMW main改SV_Target0+SV_Target1.a双源fac=As/128,FBA|0x80,pixProbe注入InterlockedAdd)；mapW2Blend白名单:!abe不混合/pabe拒绝/A-B-C-D编码, C=1(Ad目标alpha)拒绝,C=2且fix>0x80拒绝
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	61694-61773	ok	source_extract: getOrCreateHwBlend 24槽BlendState惰性缓存(命中复用/满槽回退opaque,Alpha Blend ONE/ZERO ADD)；hwEvaluate起始:非三角(HW_R_NOT_TRI)/FBP非PSM0(HW_R_FBP_PSM)拒绝；M1不从PS写DSV不做硬件深度比较
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	61774-61930	ok	source_extract: hwEvaluate拒绝条件链-Z写(zmask=0或ztst≠1)/DATE/ABE(pabe拒绝)/FBA(仅W2接受)/ATE(仅alwaysPass=ATST1或GEQUAL5&AREF0)/FGE(仅W2)/DTHE/COLCLAMP(仅W2且==1ull)/FBMSK/Scissor越界/TEX_PSM/TEX_OVERLAP(hwOwned_/batchColor_/batchZ_交集)；noteHwEligibility起始
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	61931-62010	ok	source_extract: noteHwEligibility批内固定函数状态一致性检查(fbp/fbw/psm/scissor/BlendKey不一致→HW_R_MIXED_STATE)，hwReject_[reason]计数；activateHwTarget:目标切换先resolveHwRt+pushGpu回写旧FBP，清hwOwned_/hwInitPages_
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62011-62166	ok	source_extract: initHwPagesForBatch 64x32 C32块CPU反swizzle UpdateSubresource入RTV；resolveHwRt CopyResource→staging Map(READ)逐页回写host_(cpu VRAM),Map失败不标hostNewer_,hostNewer_.orWith(hwOwned_)；bindHwState:VS/PS绑prims/tables/clut SRV+slotCb,UAV u0=null/u1=vram/u2=probe,OMSetRTV+DSV,拓扑TRIANGLESTRIP
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62167-62249	ok	source_extract: bindHwState ScissorRects+hwBatchBlend_(factorKind2混色因子fix/128)+hwDepthState；flushPending:cause0/1/2分计fOverlap/fFull/fExt，d1d2Gen_世代戳O(1)清tile占用(batchTexReads_/d1d2Stamp_回绕memset)，pushGpu每批一次，runMode/ringActive_ slotBase处理
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62250-62305	ok	source_extract: flushPending slotBase失败runSlotFail_/runFailFirst_弃脏页交集;instSlotActive_用StartInstanceLocation=batchFirst_;legacy打包上传复位g_slotBase(0);ringActive_强制inst=0后恢复resident词
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62306-62461	ok	source_extract: flushPending环形/动态buf Map(WRITE_DISCARD)memcpy,ringActive_ discard重命名强制下run DISCARD防NO_OVERWRITE覆盖;hwCandidate=hwRtWanted&&Ready&&hwBatchOk&&!noDraw&&probeMode0;激活失败resolveHwRt计HW_R_TARGET;UAV前pushGpu;DrawInstanced(4,count,0,startInstanceLocation)vs legacy Draw(4,0);t0-t4分计push/upd/bind/draw周期;usedHw页入hwOwned_不并入gpuColor_
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62462-62522	ok	source_extract: gpuDraw:runBegin非0先flushPending保程序序;fillPrimFields失败flush+noteFillFail返9;stDiff_=模板memcmp变化计数;mustFlush=d1d2Test或bboxOverlapsBatch,满maxBatch_flushPending(1);空批重置hwBatchOk_/hwBatchHasTarget_;slot拷贝prim+batchBBox_;d1d2Record入占;sprite/tri计数dArea_
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62523-62572	ok	source_extract: gpuDraw收尾 noteHwEligibility→满maxBatch_flushPending(1)；HwRtReason 19码枚举(NOT_TRI/FBP_PSM/Z_WRITE/DATE/ABE/PABE/FBA/ATE/FOG/DTHE/COLCLAMP/FBMSK/TEX_OVERLAP/TEX_PSM/SCISSOR/DISABLED/TARGET/MIXED_STATE)；HW_RT成员 hwRtWanted_/hwW2_/hwRtReady_/hwBatchBlend_/hwRtActive_/hwDirty_/hwOwned_/hwInitPages_/hwFbp-Fbw-Fpsm_/hwBound*/hwScissor_
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62573-62715	ok	source_extract收尾(HwRtReason计数成员)+r15 builder-a第二批残余Bug审计+第二批修复报告起始
DOC	_diag/r13_phase0_source_extract.md	60730-62598	ps2_dx11_gs_backend.cpp 7121行全量摘录：HLSL kVsSrc/kPsSrc A/B/C(读取/采样/双线性/rmw/ATST/重心插值/雾/FBA)+C++ HwBlendKey/HW VS-PS编译/mapW2Blend白名单/hwEvaluate 19拒绝码/noteHwEligibility/activateHwTarget/initHwPages/resolveHwRt/bindHwState/flushPending/gpuDraw/HW_RT成员
DOC	_diag/r15_builder_a_batch2_audit.md	62599-62702	审计未改产品文件：①present.cpp:271 strtoul解析interval无上下钳制/未查errno，DXGI Present合法域0..4，越界返回E_INVALIDARG回落Vulkan；②backend activePages[512]与g_pages[128]uint4=512uint32容量对齐，今日不越界，残余为隐式不变量未强制+命名易误读
DOC	_diag/r15_builder_a_batch2_report.md	62703-62829	Critic 5.3 ALLOW_FIX后修复：present.cpp补cctype/cstdlib包含+interval严格clamp[0,4]；backend HwAux常量static_assert+ByteWidth绑定+uploadHwAux数组钳制memcpy；括号平衡 present 93/93 447/447；backend花括号849/849圆括号4412/4418(6差额HLSL字符串噪声)
FINDING	present interval风险定级：崩溃性低/功能性中；非法interval每帧Present失败、节流1/300日志、表面表现DX11不可用持续回落Vulkan；解析仅在initDx11Present()做一次，除:734 Present与日志:329/:769外无其他使用点	zhz3项目完整技术档案.md:62645-62647
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62716-62801	ok	batch2_report:interval严格解析(去前后导空白/leadingMinus/errno ERANGE/noDigits/trailingOk判定,失败回退1)+min/max[0,4]；activePages加固常量kHwAux* 548uint32/2192B static_assert+ByteWidth绑定+钳制pageCount；numstat backend 385/180 present 45/4
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62802-62900	ok	batch2_report静态检查证据+遗留风险；r15_builder_a_report起始：硬伤1 HwAux cb对齐/硬伤2 vram只读SRV替代UAV/硬伤3 unbind清t0-t3 u0-u3/硬伤4 HwBoundCache差量绑定/硬伤5 activePages紧凑派发/硬伤6 DXBC磁盘缓存
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	62901-63006	ok	r15_builder_a_report:硬伤6 FNV-1a64 DXBC缓存(%TEMP%\zhz3_dx11_cache,PS2X_DX11_SHADER_CACHE=0关)/硬伤7 HW_RT默认1+FLIP_DISCARD优先回退DISCARD+DEVICE_HUNG/DRIVER_INTERNAL_ERROR；Diff backend362/180 present19/2；REJECT-A2返工:剥离writePsm/rmw只读SRV误用
DOC	_diag/r15_builder_a_report.md	62830-63054	R15 Builder-A交付:backend七项缺陷0diff落地(HwAux对齐/vramSrv/unbind清残留/HwBoundCache差量/紧凑派发/DXBC缓存/HW_RT默认1+FLIP回退)+REJECT-A2返工剥离writePsm/rmw;遗留未编译验证/HW PS复用软件PS主体需实机复核/缓存键不含硬件指纹
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	63007-63127	ok	r15_builder_a_report收尾(err blob生命周期/常量缓冲加固/累计diff 482/185 45/4/遗留风险)+r15_builder_b_batch2_audit起始:LibC裸字符串操作越界核验
DOC	_diag/r15_builder_b_batch2_audit.md	63055-63352	Builder-B GS前端/仲裁器审计6项:①LibC.cpp strcpy:317/strcat:438无RDRAM剩余长度校验(strncpy:353/strncat:473同类)②arbiter static new+.detach()缺停机排空join握手③StudioState/main.cpp 6处catch(...){}静默吞异常④run.ps1默认ELF名/无用/Kill重载/超时非零退出码⑤两bat缺setlocal/endlocal且DX11未清PS2X_GS_COMPARE⑥arbiter票券异步语义保留;待裁定:strncpy同类站点与2处catch与游戏bat COMPARE残留是否纳入本轮
FINDING	地址换算:ps2ResolveGuestPointer对phys>=PS2_RAM_SIZE(0x02000000)执行phys&0x01FFFFFF回绕映射而非拒绝;LibC已有guestContiguousBytes(guestAddr)助手(scratchpad/RDRAM/越界0)但两strcpy/strcat站点未使用	zhz3项目完整技术档案.md:63121-63123
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	63128-63344	ok	builder_b审计:arbiter static new/detach生命周期(缺停机排空join握手)/Studio 6处catch(...)静默吞异常/run.ps1四子项(默认ELF名/无用/Kill重载/超时退出码)/两bat环境隔离/arbiter票券异步语义保留核查
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	63345-63440	ok	builder_b审计遗留裁定事项+builder_b_batch2_report起始:LibC写路径有界化/Studio catch限流诊断
DOC	_diag/r15_builder_b_batch2_report.md	63353-63524	Critic §14-16放行落地:LibC 115/6 StudioState 25/8 main.cpp 7/1 run.ps1 39/10 两bat各3/0;写路径boundedStrLen+warnStrOp前8条限流,charRoom=destRem-1留NUL(REJECT-B1);只读站点ALLOW_DIAG_ONLY未改;Studio LogSwallow限流前8条覆盖7处catch;run.ps1默认ELF SCAJ_201.44/删$psi死代码/5.1走taskkill /PID /T /F兜底Kill()无空catch/超时exit124否则exit ExitCode;两bat setlocal-endlocal+清PS2X_GS_COMPARE;arbiter线程生命周期ARCH_DEFER不改
FINDING	strncpy已知行为差异:原实现按size补零至全长,落地仅源短于n时补单个NUL不再补零剩余区间;Critic未要求保留补零语义避免越界优先	zhz3项目完整技术档案.md:63420
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	63441-63558	ok	builder_b_batch2_report收尾(run.ps1四子项落地/两bat隔离/静态自检/arbiter ARCH_DEfer方案/遗留风险)+r15_builder_b_report起始:arbiter+frontend改动与符号映射核对
DOC	_diag/r15_builder_b_report.md	63525-63709	Builder-B交付:arbiter 633→649行(+24/-8) frontend 8692→8728行(+40/-4);MD伪标识符submitImpl/g_gsSubmitTicks不存在,真实流程GS::processGIFPacket(gs_frontend.cpp:5890)+flushPendingDraws(:8570),计时原子g_gqSubmit(:23)经ps2_gs_front_stats读出(:3049)
FINDING	arbiter/frontend哈希:arbiter备份1A4626FA现状2B37DE79,frontend备份24424678现状77B3B4F6,差异仅R15第一轮已验收改动;本轮未触碰NOT_A_BUG/ARCH_DEFER其他文件	zhz3项目完整技术档案.md:63497
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	63559-63709	ok	builder_b_report主体:第一轮改动复核/符号映射核对/哈希对照/遗留风险
DOC	_diag/r15_builder_c_batch2_audit.md	63710-63929	Builder-C审计5项:①Vulkan设备丢失/OOM漏判:ps2_sdl_platform RD路径围栏3563/取帧3578/呈现3670+ps2_vk_gs_backend 7处提交等待点+rd_gfx_vk 3处submit,全仓0处DEVICE_LOST/OOM专门判定且未馈全局锁存②三处detach:rd_fsr_vk:171看门狗可安全join/probe_ae:4251 BM采样器中风险需架构补停机/probe_prof:997性能采样器低-中风险③EeScheduler中断无匹配handler静默丢弃未锁存pending④无界strcpy/strcat六处(probe_prof:100唯一潜在1字节栈溢出)⑤sdl_platform呈现链返回值完整性清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	63710-63929	ok	builder_c_batch2_audit:Vulkan致命错误漏判/RD路径三站+GS后端七站+RD三站/三detach分类/EeScheduler未匹配中断/六处无界字符串/呈现链返回值清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	63930-64162	ok	builder_c_batch2_report:统一锁存C入口ps2x_vk_report_device_lost/GS后端七站/RD三站/sdl_platform六站SURFACE_LOST分级/FSR看门狗joinable/dev_console核验既成实现/EeScheduler仅诊断计数
DOC	_diag/r15_builder_c_batch2_report.md	63930-64162	Critic §14-16放行落地:ps2_vk_backend新增C锁存入口(atomic唯一留本TU)/ps2_vk_gs_backend 7站识别LOST/OOM限流日志保vkFailed_兜底/rd_gfx_vk 3站同接线/sdl_platform legacy3+RD3补致命分支(SURFACE_LOST仅重建不永久锁死)/rd_fsr_vk看门狗改可join线程shutdown置停后join可重复shutdown/dev_console命令线程核验既成joinable/EeScheduler未匹配cause原子计数+限流日志未锁存pending未晚注册补发
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	64163-64347	ok	builder_c_report第一轮交付:EeScheduler PresentLatchWorker生命周期重构/DiagSampler帧计数原子化/vu1_upper special2误分类0x30移除/vk_backend设备丢失锁存API/sdl_platform legacy呈现链致命错误捕获
DOC	_diag/r15_builder_c_report.md	64163-64347	Builder-C第一轮交付5文件:①EeScheduler.cpp PresentLatchWorker裸指针new+.detach悬空→可join托管线程+stopAndDrain(析构/reset排空join,引用捕获)②DiagSampler.h帧转储计数裸uint32→atomic<uint32_t> fetch_add/load③ps2_vu1_upper.cpp special2误并case 0x30(真实NOP仅0x2F)删除,0x30-0x33保留reportReservedInstruction④ps2_vk_backend.cpp g_vkDeviceLost atomic锁存+ps2x_vk_device_lost/clear C入口⑤ps2_sdl_platform.cpp legacy围栏/取帧/呈现三处DEVICE_LOST/OOM/SURFACE_LOST分支触发重建
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	64348-64828	ok	builder_d_batch2_audit:GS特权寄存器判位归一/12处detach分类/SPR CALL-RET无栈/IOP DMA通道缺口/IPU DMA不拷贝/SPU INTC位映射连带问题
DOC	_diag/r15_builder_d_batch2_audit.md	64348-64828	6项核验:①write128已有GS分支但write32/64/read32/64归一前判位,KSEG1/uncached别名落空 ②12处detach+1静态new VifBufPool:2处需架构重构/2处低风险评估/1处条件窄可join/3处低风险/2处已正确join ③SPR CALL/RET未建模无返回栈判不修 ④IOP DMA仅SPU0/1其余通道无搬运无告警 ⑤EE IPU DMA仅探针不拷贝 ⑥SPU DMA INTC 0x24/0x28≥32被守卫跳过,真实位表bit3 DMAC/bit9 SPU2
FINDING	IOP中断真实位映射(PS2Tek):I_STAT 0x1F801070 bit3=DMA DMAC主中断 bit9=SPU2;DICR 0x1F8010F4 bits24-30 ch0-6完成标志 bits16-22掩码 bit23主使能 bit31主标志;36/40在真实INTC位表不存在	zhz3项目完整技术档案.md:64794-64796
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	64829-65083	ok	builder_d_batch2_report:GS归一ALLOW_FIX九站点/iop_memory两项ALLOW_DIAG_ONLY(越界诊断+未建模通道CHCR告警)/dev_console:351 ALLOW_FIX joinable/其余ARCH_DEFER或NOT_A_BUG
DOC	_diag/r15_builder_d_batch2_report.md	64829-65083	Critic §14-16放行落地:isGsPrivReg/gsRegPtr/read32/64/write32/64/write128/writeIORegister/读helper九站点Ps2PhysicalAddress归一(KSEG0/1&0x1FFFFFFF,kuseg/uncached镜像原样);iop_memory SPU INTC越界限流诊断不改常量不猜位;未建模通道CHCR(0x1F801088/098/A0/B8/D8/E8/1518/1528/1538/1548/1558)启动位去重告警不搬运;dev_console命令线程存静态句柄+stop标志+ps2xDevConsoleShutdown()析构先置停再join;vif1Worker/dma1CopierWorker/VifBufPool/vpExec/vpExec2/RPC探针/日志flush/AN1观察ARCH_DEFER;SPR CALL-RET/IPU DMA/SPU INTC映射NOT_A_BUG待运行取证
TAIL	unit_17	2026-12-20T00:00:00+08:00	read=8322_lines	bytes=687719/687719	docs=51	unfinished=0

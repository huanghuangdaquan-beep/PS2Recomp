START	unit_10	2026-12-20T18:29:23+08:00
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	8343-8645	ok	审查结果/新版参考MD与项目差异审查.md：v2(HW_RT W2+16MB RingBuffer+批处理)提案与工程逐项对照，判定状态/缺口/落地分档与红线
DOC	审查结果/新版参考MD与项目差异审查.md	8343-8645	v2 提案符号与工程对照：Dual-Source/四态渲染路径/全量Key/16MB环多数缺失或部分已有，深度管线前提不成立
FINDING	工程 GSDx11Backend 现有 32MiB primsBuf 环(SRV,320B对齐,NO_OVERWRITE/DISCARD)，无 ID3D11Fence/Query；v2 提案 16MB VB 环类型不同不能直接互换	zhz3项目完整技术档案.md:8637,8417
FINDING	实测基线 gpuPrims=8,257,220/gpuDraws=7,907,733(≈39,538/present) avgBatch=1.044 shadePx≈1.85B(≈40×过绘) psAbe 99.98%	zhz3项目完整技术档案.md:8359
FINDING	深度管线前提不成立：VS z=0.0、HW PS 不写 SV_Depth、DepthEnable=FALSE/Func=ALWAYS；ZTST→D3D11 比较表直接套用会反剔除	zhz3项目完整技术档案.md:8502,8625
FINDING	工程 COLCLAMP 按整寄存器 !=0 判(偏严)，手册为 bit0(1=CLAMP/0=MASK)；survey 100% 无法静态归因，落地前须核前端写入位	zhz3项目完整技术档案.md:8488-8490
FINDING	v2 双源混合 saturate(c.a/128) 对 As>128 钳到 1.0，工程整数公式 (A-B)*C>>7+D 不钳 C，As>128 场景仍不等价	zhz3项目完整技术档案.md:8463
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	8646-8788	ok	审查结果/项目审查与低帧率诊断.md：SCAJ_201.44 静态重编译工程审查，按文件列问题/风险/建议，附第一轮修复与验证证据
DOC	审查结果/项目审查与低帧率诊断.md	8646-8785	低吞吐根因指向 GS 后端提交与像素处理；逐图元拆批(avg 1.044)与重叠冲刷是瓶颈，含已落盘修复与待验收项
FINDING	r9_g1_obs3 4138ms 窗口：GS忙4119/空闲0/提交3571/图形队列等待3740/VIF1同步等待3867ms；累计9,260,834图元、8,871,643批、8,615,977重叠拆批(≈97.1%)，CPU回退0	zhz3项目完整技术档案.md:8660
FINDING	包围盒相交即拆批(两条路径都如此)，每次绘制仅1.044图元；r7_duo_fix_sync2 新构建 455,194图元/435,164批 avg1.046 ovl=424611 full=0，VIF1等待13,527/13,729ms	zhz3项目完整技术档案.md:8694,8779
FINDING	已落盘修复：后端无实例路径 Draw(4,count)→Draw(4,0)；JALR 先锁存rs目标再按rd写PC+8(rd=0丢弃)；新帧与呈现尝试分开计数；pixdiff 统一 RGBA 四通道最大差/均差	zhz3项目完整技术档案.md:8767-8771
FINDING	长帧记录 2309.4/3443.3/3890.4/4109.8/5832.8ms；此前 3~4 FPS 含每秒约4次无新帧呈现，不能当作真实新画面率	zhz3项目完整技术档案.md:8778
FINDING	审查共 36,911 文件；28,757 C/C++ 语法树解析，23,242 实现匹配入口/注册名；注册表匹配 425,142 条槽位赋值；当前 build 目录 ctest -N 列出 0 项测试	zhz3项目完整技术档案.md:8753-8757,8714
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	8789-10255	ok	ApeEscape3_Recomp/NOTES.md：SCUS_975.01 静态重编译已确认知识库，含种子事实核对、内存/VFI/CLUT/音频协议、任务A-CE 修复与 hack 台账
DOC	ApeEscape3_Recomp/NOTES.md	8789-10255	完整知识基底：重编译23,351 cpp、VIF1/GS 快路径、.sz 透明解压、CID1 协议、调度节流与 VU0/MMI 翻译器 bug 修复清单
FINDING	GS 多条快路径开关：DrawSprite 1:1 CT32 拷贝/双线性(PS2X_GS_SPRITE_FAST/VERIFY)、整页对齐全屏 CT32 页线性(PS2X_GS_PAGE_FAST)、显示拷贝 sprite 可跳过直接呈现(PS2X_GS_SKIP_DISPLAY_COPY)、页填充接受恒定 alpha 的 ATST sprite	zhz3项目完整技术档案.md:10203-10222
FINDING	电影批次：原生电影块按 kick 合入一个有序 GIF 包(PS2X_MOVIE_BATCH)；VU1 YCbCr->RGB HLE 替代约 1100 MSCAL/s 与约 6M 点图元/s 开销；RAW8 列步长=mbCapacity/mbCols	zhz3项目完整技术档案.md:10153,10224,10191
FINDING	解压节流绕过：.sz 解压/XML 解析循环地址 0x3D7000-0x3E5000 每 4096/1024 次迭代才查调度器；移除 processDueDeadlines 的 host sleep  pacing；启动解压由 46s 降到约 3s	zhz3项目完整技术档案.md:10043,10072-10074
FINDING	15FPS 根因：checkpointDue 对 sub_001037E8 每个子 tick 扣整段 VBlank(4,915,200 cycles)，4 子 tick 耗 4 VBlank；改为扣 kVBlankPeriodCycles/4(1,228,800)，恢复真 60Hz	zhz3项目完整技术档案.md:10099-10101
FINDING	VIF1 解包 bug：链式 DMA TTE=1 时 m_vif1PendingPath2ImageQwc 在循环顶部拦截，把 w2/w3 VIFcode 当像素，插入 8 字节头部并整体位移；修复后 tex 直接失配 52.87%→0.00%(0/8192)	zhz3项目完整技术档案.md:9899-9909
FINDING	构建：根 CMakeLists UNITY_BUILD ON、batch size 64，23,351 个 recomp_source/*.cpp 编入 ps2EntryRunner；改广泛包含头会触发全部 365 个 unity 批次重编	zhz3项目完整技术档案.md:8840,9156
FINDING	翻译器已修 bug：分支比较须用 GPR_S64(12 分支码,影响2227文件)；MOVZ/MOVN 须 SET_GPR_U64 保高64位(1085文件)；VU0 宏内存基址 0x11004000+4KB wrap；PMFHL 须含 hi1/lo1；PROT3W 仅转低三字	zhz3项目完整技术档案.md:9282-9293,9452,10239
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	10256-10602	ok	ApeEscape3_Recomp/PLAN.md：M0-M10 里程碑、依赖图、风险登记 R1-R5、开放问题、决策日志与 10 任务 backlog
DOC	ApeEscape3_Recomp/PLAN.md	10256-10602	项目计划：稳定启动→CID1 流式→首像素→FMV→标题/关卡/3D/玩法/音频/存读档；含每条风险的缓解与任务文件锚点
FINDING	风险登记 R1-R5：VU0 宏内存基址误写 0x0000-0x3FF0(应 0x11004000)；R5900 分支比较须 GPR_S64；MPEG.cpp 外游戏硬写 0x1717BC/0x1209F8 会毁 .text 与 VFI 索引；SPR DMA tag bit31 被 &0x7FFFFFFF 剥掉；VIF0 MSCAL/MSCAL 未实现	zhz3项目完整技术档案.md:10419-10423
FINDING	决策 D5：永久修复不手改 recomp_source(23,352 文件,重跑即覆盖)；运行时钩子放 ps2xRuntime；翻译器缺陷汇总成一次 ps2xRecomp 再生；迭代期优先改 .cpp 避免 365 批 unity 全量重编	zhz3项目完整技术档案.md:10453,10463
FINDING	R3000 IOP 解释器未编入 ps2xRuntime/CMakeLists.txt:36-49，缺 IOP 内核/SIF DMA/CDVD/SPU2 绑定；选型 HLE 实现 file3.irx(CID1)/dbcman，sg2iopm1 评估 HLE	zhz3项目完整技术档案.md:10451
FINDING	里程碑体量分级：S<100 LOC、M 100-400、L 400-1000、XL>1000；M0 已 95% 完成(主循环逐帧跑通、INTC_VIF1 等待解除)；依赖链 M0→M1→…→M8，M1→M9，M5→M10	zhz3项目完整技术档案.md:10267,10275,10387-10411
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	10603-10750	ok	ApeEscape3_Recomp/README.md：项目自述、当前可玩状态、构建/运行步骤、键位映射、环境开关与仓库布局
DOC	ApeEscape3_Recomp/README.md	10603-10747	静态重编译说明：基于 PS2Recomp fork，MIPS R5900 提前翻译为原生 C++；含 Vulkan/SDL3 渲染、存读档、补丁脚本与启动环境变量
FINDING	实测性能：测试本 Ryzen 7 7435HS 大多 60fps，重场景有掉帧/卡顿；混响未模拟；仅支持 Windows；崩溃仍可能发生	zhz3项目完整技术档案.md:10634-10637
FINDING	构建要求：VS2026(含 C++工具)+CMake+Ninja+Python3+Vulkan SDK；全量生成代码编译需数小时，必须 Release(Debug 慢到不可玩)；先跑 fix_branch_s64 等补丁脚本，fix_hidden_entries 按顺序跑两次	zhz3项目完整技术档案.md:10643,10656-10670
FINDING	启动环境变量：PS2X_FRONTEND=sdl、PS2X_SDL_RD=1、PS2X_GS_VULKAN=1、PS2X_GS_ASYNC=1、PS2X_VIF1_ASYNC=1、PS2X_EEDC=1；ps2x.ini [graphics] renderer=new aspect=fill msaa=4 vsync=on	zhz3项目完整技术档案.md:10690-10691,10679-10685
FINDING	仓库结构：PS2Recomp 为 submodule(重编译器+运行时)；recomp_source 不入库需本地生成；docs/golden_pcsx2.md 为参考行为；NOTES.md 存已验证系统事实/内存映射/协议布局	zhz3项目完整技术档案.md:10729-10734
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	10751-10815	ok	ApeEscape3_Recomp/docs/AUDIO_PLAN.md：SG2 音频路线图(phase2)：事实、LLE 真驱动+HLE libsd 软件 SPU2 方案、流路径与 AU3b 诊断
DOC	ApeEscape3_Recomp/docs/AUDIO_PLAN.md	10751-10814	音频方案：sg2iopm1.irx 经 RPC 0x11223344 通信；现状 HLE 回零状态块无 PCM；规划软件 SPU2(2MB RAM/2核24声/48kHz)与流回填
FINDING	sg2iopm1.irx：EE 绑定 SIF RPC 0x11223344，发 N×16 字节命令包，1024 槽命令环，调度器 36 项 op 表调 libsd；每次回 448 字节(0x1C0)状态块(48×u32 ENVX + 48×u32 流位置 + BlockTrans)	zhz3项目完整技术档案.md:10760-10763,10794
FINDING	IOP R3000A 解释器(~6k 行)已编译链接，随 EE 周期推进(EeScheduler accountCycles→IopSubsystem::runEeCycles)，可加载可重定位 IRX；缺 libsd 导入库、SPU2 模型、vblank 回调投递	zhz3项目完整技术档案.md:10768-10771
FINDING	方案 AU1/AU2：真驱动 LLE + HLE libsd 写到新软件 SPU2(2MB SPU RAM、2 核×24 声、pitch 4.12、ADSR1/2、SSA/LSAX、ENDX、48kHz 输出)；CPU 预算 IOP 解释器+混音每核 1-2ms/帧	zhz3项目完整技术档案.md:10777-10782,10786
FINDING	CID1 op 0x07：flags&1 选 IOP RAM 目标(无 SIF DMA memcpy) vs EE RAM(flags&1==0)；旧 RPC 忽略 flags 一直写 EE rdram，导致 sg2 解释器在 0x177B00 收不到流数据	zhz3项目完整技术档案.md:10801
FINDING	AU3b 已 PARKED(用户优先性能)：状态块每次全零(iopNZ=0)；NAX 轮询在首个流内停于 500 次，VoiceTrans 仅 82-89；IRX 无定时器，状态更新每次 RPC 一次	zhz3项目完整技术档案.md:10808-10810,10806
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	10816-11484	ok	ApeEscape3_Recomp/docs/AUTONOMOUS_LOG.md：2026-11-09 起无人值守 A/B 性能与修复日志 1-93 轮，含 VU1 函数引擎、双线程 executor、GS 后端重构、EE 调度与音频 LLE
DOC	ApeEscape3_Recomp/docs/AUTONOMOUS_LOG.md	10816-11483	长周期性能实验台账：dev/PGO/AVX2 基线、各轮 A/B 指标与结论(KEEP/REFUTED/PARKED)、VU1 32/32 handler 反编译、GS per-run 路径与音频链路进展
FINDING	关键路径模型：frame=(EE pre-kick 工作)+(VU1 job 延迟)；job>~13.5ms 即丢一帧；GS/parser/EE kick 之后的 CPU 节省不能提 fps。VU1 任务基线 20.3ms(后降至 11.94ms)	zhz3项目完整技术档案.md:11012-11013,11130
FINDING	双 VU1 executor(PS2X_VU1_DUAL)已 PARKED：跨程序依赖 qword1023 输出缓冲 toggle、双缓冲 80-qword 表 636-715/716-795、头部程序传常量 994-1000；快照/diff/apply+每程序 GS flush 开销大于并行收益，19-21fps vs 单线程 41	zhz3项目完整技术档案.md:10961,10997-11001
FINDING	VU1 函数引擎：image 86503d39 全部 32 个 handler 反编译(13 默认+15 靠 PS2X_VU1_FUNC_NEW)，shop/early/snow 回放 mem=0 gif=0；ps2_vu1 退出寄存器有效位 vfValid/viValid 追踪 live-in	zhz3项目完整技术档案.md:11261,11286-11292
FINDING	GS 后端重构：GA 按 run 校验状态一次/页集取并集 bbox；GB 按字段比较 GSDrawState 跳过冗余 break(普通场景 720 run/真 break 108/冗余 3580)；GD AVX2 SIMD 分块 swizzle 上传 T8 2.3→0.78ms；MF PATH1/2 包合并入 64KB 缓冲	zhz3项目完整技术档案.md:11165-11180,11211-11213,10928
FINDING	构建优化链：/arch:AVX2 全量重编(~-3% EE)；CG2 直调替代 ps2Dcall(EE -4~-9%)；PERF-SA 调度器 scratch 复用；缓冲日志(LG)消除逐行 fflush；PGO(route 训练 profile)为当前最优 exe	zhz3项目完整技术档案.md:11376-11385,11406-11410
FINDING	音频 LLE：AU1 把 sg2iopm1.irx 载入 IOP 解释器+libsd HLE 到新 SPU2(2MB/2×24 声)；AU2 spu2_mixer ADPCM 5 滤波器/ADSR/14bit pitch/48kHz s16 立体声，256 帧块 SPSC 环；AU3 流回填；默认 OFF 待新音频 pad 录制	zhz3项目完整技术档案.md:11336-11350,11464-11472
FINDING	BGM 静默根因：生成的 BLTZ/BGEZ/BLEZ/BGTZ 用 GPR_S32(旧生成器)，fix_branch_s64.py 改写 2227 文件 3762 条分支；修后音序器推进、538 key-ons	zhz3项目完整技术档案.md:11478-11480
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	11485-11697	ok	ApeEscape3_Recomp/docs/CAPABILITY_AUDIT.md：运行时能力审计，逐子系统标注 CONFIRMED/INFERRED/UNKNOWN，列已接线路径、确认 bug 与关键缺口
DOC	ApeEscape3_Recomp/docs/CAPABILITY_AUDIT.md	11485-11696	子系统矩阵：EE/内存/调度/INTC/DMA/VIF/VU/GIF/GS/IPU/SPU2/Pad/MC/IOP 现状与文件行号锚点；渲染路径结构端到端接通
FINDING	三条 GIF 提交路径：Path1 VU1 XGKICK(ps2_vu1_lower.cpp:695-747)；Path2 VIF1 DIRECT/DIRECTHL(ps2_vif1_interpreter.cpp:447-468)；Path3 DMA2 GIF FIFO(ps2_memory.cpp:740-750)；GS::processGIFPacket 解析 PACKED/REGLIST/IMAGE，Raylib 按 PMODE/DISPFB1-2/DISPLAY1-2 取帧呈现	zhz3项目完整技术档案.md:11504-11508
FINDING	EE 确认 bug：REGIMM 分支 BLTZ/BGEZ/BLEZ/BGTZ 用 GPR_S32 比较(应 S64)；MOVZ/MOVN 整 128 位覆盖(应仅低 64 位保高 64)；MMI 乘累加/搬运忽略 hi1/lo1 上 64 位通道；PADDUH/PSUBUH 未饱和；FPU_CVT_W_S 用 nearbyintf(应 truncf 向零)	zhz3项目完整技术档案.md:11555-11562,11569
FINDING	DMA/中断缺口：DMA tag ADDR bit31(0x80000000 SPR 选择)被 &0x7FFFFFFF 剥掉；INTC_TIM0..3(cause 9-12)未接入 EeScheduler；VIF0 缺 MSCAL/MSCALF/MSCNT 与 sub-32-bit UNPACK；VU0 宏模式 VLQI/VSQI/VLQD/VSQD/VILWR/VISWR 访问 RDRAM 0x0..0x3FF0(应基址 0x11004000)；$vf0/$vi0 未写保护	zhz3项目完整技术档案.md:11622,11605,11633,11648-11649
FINDING	上游残留污染：MPEG.cpp 含硬写访客游戏 RAM 0x1717BC..0x171904/0x1209F8(本作为 .text 与 0x120000 VFI 索引)，sceMpegIsEnd 硬编码返回 1；sg2iopm1.irx RPC 0x80001800 为 no-op stub；DBC 64 字节 DMA 环未接到 PS2PadBackend	zhz3项目完整技术档案.md:11674,11680,11685
FINDING	审计口径提示(旧)：ps2xRuntime/CMakeLists.txt:36-49 当时未编译链接 ps2xIOP emulator 源码(仅 HLE 模块)；CID1 file3.irx 回假 DFCF 状态从不读 DATA.BIN；config.toml 解析 589 条 @0x，202 绑 stub，386 已有 guest 函数，1 条缺 _printf_r@0x0042B4E8	zhz3项目完整技术档案.md:11693-11695
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	11698-12109	ok	ApeEscape3_Recomp/docs/CID1_SPEC.md：file3.irx(CID1)与 DATA.BIN VFI 字节级规格：归档格式、CRC-16、SIF 协议、命令 0x03/04/06/07/09/0B、HLE 实现指南与验收标准
DOC	ApeEscape3_Recomp/docs/CID1_SPEC.md	11698-12108	VFI 存档解析 + CID1 RPC 协议：3994 文件记录/目录树/CRC 查找；FCFD 槽位 16B 布局与环尾推进规则；含可直接替换 RPC.cpp:1201-1256 的 C++ 逻辑
FINDING	归档布局：DATA.BIN 位于 ISO LSN 3576(0x006FC000)；VFI 头 63 扇区/129,024 字节；magic "VFI\0" 版本 1；entry count 0x0F9A=3994；记录表偏移 0x3E88、目录树 0x1E340；文件载荷自扇区 63(0x1F800)起	zhz3项目完整技术档案.md:11714,11728,11752-11757
FINDING	CRC-16：Kermit/CCITT reverse(表[1]=0x1189)，init 0xFFFF；查档条目 lo16=CRC key、hi16=(record_off-0x3E88)>>2；连续 "/" 折叠为单 "/"、前导 "/" 剥离；3994/3994 匹配	zhz3项目完整技术档案.md:11762-11763,11808-11829
FINDING	FCFD 槽位(guest RAM instance+0x34+16*slot)：+0x00 magic DFCF、+0x04 seq、+0x08 status(+0x0B 字节=opcode<<1 挂起，bit7 完成)、+0x0C result；两实例 0x00771798/0x00771B88 各 16 槽	zhz3项目完整技术档案.md:11837-11846
FINDING	环尾推进规则：reply+0x24 必须 = destExtra + aligned_cmdSize((cmdSize+15)&~15)；写 0 会毁环分配器导致后续请求覆盖活动缓冲；完成位(bit7)置上前必须已把文件字节写入 rdram+ee_dst_buf，同步完成可被 100% 容忍	zhz3项目完整技术档案.md:11852,11974-11978
FINDING	命令集：0x03 Open 回 fd(0..15)；0x04 Close；0x06 Read by fd 回 bytes_read；0x07 Seek 回 new_offset；0x09 Getstat(112B 回复=48 头+64 stat，mode+0x00 目录 0x2000/文件 0x1000，size+0x08)；0x0B Read by path，size=0 读到 EOF；越界夹紧 file_size-offset	zhz3项目完整技术档案.md:11858-11961,11967-11972
FINDING	透明 .sz 回退：精确匹配失败时 VfiArchive::find 自动查 path+".sz"(如 exdb_sound.pck.sz 40,448B)；验收：apefnt 6728B@0x00A0F380、ttxbin 7156B 载入，STREAM:0 越过 0	zhz3项目完整技术档案.md:12100-12105,12073-12080
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	12110-12216	ok	ApeEscape3_Recomp/docs/CODEGEN_PLAN.md：EE 重编译器输出提速方案：现状成本拆解、分阶段改造(pc 存储/直调/寄存器缓存)、风险与每阶段验收
DOC	ApeEscape3_Recomp/docs/CODEGEN_PLAN.md	12110-12215	代码生成优化草案：目标 60fps(现状 ~23 vsync/s)；对比 PCSX2 真机 14ms；列 4 个候选阶段与评审后修订顺序(0a 度量→0b 基建→1 廉价事件→2 直调→3 pc→4 寄存器缓存)
FINDING	现状：EE ~78% 忙 ~33ms/vsync，生成代码比 294MHz R5900 在 4+GHz Ryzen 上慢约 2.3×；每条指令存 ctx->pc，寄存器住在 ctx->r[32](__m128i 内存)，MSVC 无法上宿主机寄存器；每次调用走 dispatchGuestBranch(scope/probe/accountCycles/查表)，后向分支 eeCheckpointDue	zhz3项目完整技术档案.md:12121-12143
FINDING	候选阶段：P1 仅在可观察处保留 pc 存(READnP/WRITEnP 慢路径带 pc)；P2 静态已知目标直调内联 helper(去查表+每调用 30-60 宿主指令)；P3 基本块/函数范围把 guest 寄存器缓存到 C++ 局部；P4($sp RAM 证明)在 addr<32MB 比较后收益≈0 已弃	zhz3项目完整技术档案.md:12146-12169,12213
FINDING	风险：recomp_source 不在 git，带 18 文件 ~190 行手改与 PROBE 行；runtime 慢路径隐藏 ctx->pc 读取(ps2_runtime.cpp 61 处)；抢占/恢复须精确 pc 与 resume label；异常 EPC 须保精确；__forceinline 曾致 MSVC C1002 内存溢出	zhz3项目完整技术档案.md:12172-12177
FINDING	评审后事实：Release 仅 /O2 /Ob2(当时无 /arch:AVX2、无 /fp:fast)；eeCheckpointDue 为 EeScheduler.cpp:519 越界调用，含范围检查+0x3D7000-0x3E5000 节流 hack+accountCycles(EE 计时+IOP 步进)；SPR(0x70000000)与未缓存 RAM 镜像走慢路径 LoadN/StoreN	zhz3项目完整技术档案.md:12194,12196-12200
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	12217-12450	ok	ApeEscape3_Recomp/docs/DBC_SPEC.md：dbcman/ds1o 手柄输入协议：4 个 EE RPC 服务、fno 表、SIF DMA 推送链路、128 字节包布局与位掩码、HLE 挂钩点与参考实现
DOC	ApeEscape3_Recomp/docs/DBC_SPEC.md	12217-12449	DBC 输入规格：非 RPC 拉取；VBlank 采样经 SIF DMA 推到 EE 工作缓冲 0x757D40；EE 主循环双缓冲解包数字键/摇杆/压力；含 renderFrame 挂钩与 Raylib 映射代码
FINDING	交付模型：sceDbcInit 绑 0x80001300/131C/131E/131F；sceDbcSetWorkAddr(0x80001304) 把 128B 工作缓冲 0x757D40 告知 IOP；每 VBlank ds1o 走 SIO2 采样→dbcman 导出 #10(0x031C)→sceSifSetDma 直推 EE workAddr；信号量 0x00757E00(max127/init1) 包裹 RPC	zhz3项目完整技术档案.md:12227-12231,12247,12284-12289
FINDING	fno 集：0x80001363 取版本(回 0x0310，校验 version>>4==0x31)；0x80001301 复位/02 模式/03 马达/15 端口状态/16 能力/17 键掩码/1D 马达配置/18 压力模式/19 配置态/1A 退出配置/1C 轮询回调	zhz3项目完整技术档案.md:12254-12266
FINDING	EE 消费链：sub_001037E8→279B84→26ED90→405E30→407A60(sceDbcRead)；读 +8 包长校验 ≤128，拷入双缓冲 0x757BC0+index*192；解包 16 位活跃低掩码并算沿触发；摇杆字节 0..255 减 128→float÷128 归一 [-1,1]，模平方做死区	zhz3项目完整技术档案.md:12293-12316
FINDING	128B 包：+0 status(0x00 连/0xFF 断)、+1 device_id 0x73 模拟/0x79 压力、+2 ack 0x5A、+3/4 按键低有效、+5..8 rx/ry/lx/ly 中心 0x80、+9..0C 方向键压力、+0D..14 动作肩键压力、+15..7F 保留；无键 buttons=0xFFFF	zhz3项目完整技术档案.md:12326-12347,12350
FINDING	挂钩建议：PS2Runtime::renderFrame 内(前后 displayVramBuffer)调 updateDbcPadState 写 kDbcWorkAddr；按键位：lo SELECT/L3/R3/START/上/右/下/左，hi L2/R2/L1/R1/三角/圆/叉/方；键鼠摇杆映射 WASD 左、TFGH 右	zhz3项目完整技术档案.md:12386-12434
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	12451-12760	ok	ApeEscape3_Recomp/docs/DECOMP_LOG.md：图形反编译台账(2026-11-17 起)：VU1 语料/镜像、EE 引擎库批量 decomp 与双跑校验器、直渲路径 RD1-RD50 各轮改动与坑
DOC	ApeEscape3_Recomp/docs/DECOMP_LOG.md	12451-12759	反编译日志：VU1 三镜像全部函数位精确；EE 0x3A0000-0x3C8000 引擎 356/356 decomp；RD 直渲自场景缓冲→GS 状态→纹理缓存→2D/阴影/宽屏/性能优化
FINDING	语料：vu1corpus_full.bin 2.87GB/139,074 跑；镜像 86503d39(hub/shop)、38aed21f(关卡,8 handler 差异 C453)、40204101(稀有全屏粒子/广告牌)、d6b2281a/4279fa21 一次性；运行时镜像哈希=FNV-1a64 基 1469598103934665603；回放需 <2GB(32-bit ftell)按镜像拆分	zhz3项目完整技术档案.md:12462-12469,12484
FINDING	EE 图形引擎库 0x3A0000-0x3C8000(719 recomp 文件/8.8MB)；decomp 经 rt.replaceFunction 装在生成函数后；开关 PS2X_EEDC=1、CHECK=N 双跑、CENSUS、ONLY=每调用穷举、NOYIELD；校验器只比 ABI 可见态(v0/v1/s0-s8/gp/sp/ra/f20-f31/pc/RAM/scratch)	zhz3项目完整技术档案.md:12504,12510-12519,12578
FINDING	decomp 规则教训：128 位搬移(movn/movz)保高 64；每次 guest 调用临时寄存器 t4-t7/a0/a2 须与原码一致；可恢复入口在 decomp 内恢复；PS2_DCALL 后传播 yield；尾跳入口 noCheck；DMA tag 地址须 28 位掩码(sll4/srl4)；采样校验会漏罕见类型项(须穷举/3800 kick 门禁)	zhz3项目完整技术档案.md:12560,12582,12607,12574
FINDING	直渲 RD 主线：RD1 自有 GL pass 场景缓冲；RD2 按 kick 接 GS 状态；RD3 自 CPU VRAM 解码+内容哈希缓存(CLUT 按索引纹理记录)；RD4 裁剪多边形扇形；RD5 kick 序列号走 GS NOP 0x7F，原始页 CRC32C 先于解码；RD6 纹理替换；RD8/9 非 VU1 2D 抓取；RD10 序列号 bit30 标 HUD；RD12 接管跳过光栅/回读；RD14 精简捕获 28B 顶点；RD15 GL 状态缓存；RD16 Hor+ 宽屏	zhz3项目完整技术档案.md:12707-12737,12743-12744
FINDING	渲染坑：rlSetBlendMode 会冲掉 raylib 批次并解绑程序须重绑；TEX0 CLD=0/CBP=0 调色板预载 CLUT 缓存；ADC 取自 FOG qword 会把 VU1 剔除背面画出来(RD26/27 修)；RD48-50 自适应守卫：RT 同步 EMA>6ms 强制回经典路径，场景切换复位；整轮 148 关存活	zhz3项目完整技术档案.md:12713,12715,12747,12758
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	12761-12836	ok	ApeEscape3_Recomp/docs/DEV_LOOP_PLAN.md：开发循环提速计划：构建耗时拆解、dev 增量构建、一键 benchmark/ab.ps1、离线 VIF1/VU1 与 GS 回放工具
DOC	ApeEscape3_Recomp/docs/DEV_LOOP_PLAN.md	12761-12835	开发循环方案：目标单轮 1 分钟内；链接耗时主因 /GL+/LTCG 全程序优化；分四部分(dev build→bench+ab→脚本路径→离线回放)与体量/收益表
FINDING	构建实测：改文件 2.5s、ps2_runtime.lib 21s、exe 链接约 60s；链接占主因是运行时 /GL+/LTCG 全程序优化，每次改动链接期重生成全运行时代码；dev 开关 PS2X_DEV_BUILD=ON 同 /O2 去 /GL/LTCG 增量链接	zhz3项目完整技术档案.md:12776-12789
FINDING	基准设施：PS2X_BENCH=<秒> 进游戏测量(线程 CPU/帧分位/VIF/GS 计数)写 logs/bench_<tag>.json；ab.ps1 交替 A B A B 内置 env 块并打印噪声；PS2X_INJECT_PAD 扩展为脚本自走到 shop(依赖时间线确定性)	zhz3项目完整技术档案.md:12794-12801
FINDING	离线回放：vif_replay.exe 跑真实 worker 代码测每帧 ms + GIF 包哈希校验；gs_replay.exe 喂 Vulkan 后端无窗口测 GS 线程 ms + 帧缓冲哈希；确定性无噪声；录屏只覆盖已录场景，关卡与 shop 需分别录制，游戏内跑仍是最终判据	zhz3项目完整技术档案.md:12807-12814
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	12837-12884	ok	ApeEscape3_Recomp/docs/DISCORD_SETUP.md：Discord Rich Presence 配置说明：本地 IPC 命名管道、应用/资产创建、discord.ini 字段与行为预期
DOC	ApeEscape3_Recomp/docs/DISCORD_SETUP.md	12837-12883	内置 Windows Discord RPC：无外部 SDK/DLL、不传个人数据；流程建应用→传 logo 资产→填 discord.ini；缺配置即禁用，非 Windows no-op
FINDING	实现走 Discord 本地 IPC 命名管道 \\.\pipe\discord-ipc-0..9；控制台日志 [discord] connected；Discord 未开时不阻塞不刷屏，每 15 秒静默重试；退出前自动清活动；非 Windows 平台 no-op	zhz3项目完整技术档案.md:12844,12879-12882
FINDING	配置：门户建应用取 Application ID，Rich Presence Art Assets 传 ≥512² 正方形图命名 logo(小写)；discord.ini 字段 enabled=1/client_id/large_image=logo/large_text/details/state；缺 ini、enabled=0 或 client_id 空即完全禁用；details/state 短于 2 字符或留空省略	zhz3项目完整技术档案.md:12855-12874
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	12885-13442	ok	ApeEscape3_Recomp/docs/EE_GFX_DATA_MODEL.md：EE 图形引擎反编译数据模型：RenderCtx/PktBufState/DrawListNode/Mat/RenderState/ Mesh/动画/灯光/场景迁移等结构偏移表与调度函数锚点
DOC	ApeEscape3_Recomp/docs/EE_GFX_DATA_MODEL.md	12885-13441	引擎内存布局：256 桶循环链表状态哈希；DrawObj→材质→灯光→对象头四阶段 VU1 包构建；含 VU0 包围盒/SAT 裁剪、骨架/蒙皮 DMA、物理与雪橇实体反编译批次 16-31
FINDING	RenderCtx($a0)：+0x10 PktBufState、+0x20 当前 DrawListNode、+0x6868 链表头/+0x6870 空闲头、+0x709C 剩余预算、+0x70D8 StateCache(DMA CALL 目标表)；PktBufState +0x08 尾游标(按 qwc*16 减)、+0x14 写指针	zhz3项目完整技术档案.md:12902-12909,12919-12920
FINDING	DrawListNode：+0x00 起 3 对 prev/next 链接槽，+0x18 状态/排序键，+0x1C 包尾指针，+0x20 标志(0x1 free/0x100 active/0x10000 allocated/0x10 pinned/0x1000 coalesceable)，+0x28 句柄反指，+0x2C 容量；DrawNodeHandle +0 节点/+8 请求大小/+C 禁用标志	zhz3项目完整技术档案.md:12930-12947
FINDING	状态哈希：StateCacheCtx +0x14 RenderStateEntry[256]、+0x414 MatStateEntry[256]；MatStateEntry/RenderStateEntry 各 4 QW(0x40B) 循环链表 next/prev + 32 位全哈希 + 键元组；lookupOrAlloc 3BBB50/3B7A00	zhz3项目完整技术档案.md:13056-13084
FINDING	DrawObj VU1 包流水线(3BB8E8)：相机/视图 3BBDC8→蒙皮/morph 预头(仅 itemMat+0x1C>=0)→1 材质通道 3BBF80→2 灯光 3BC278→3 灯目表 3BC770→4 对象头 3BCC50；LightData 5 个数组(0x20/0x20/0x40/0x30/0x30 步长)	zhz3项目完整技术档案.md:13220-13229,13205-13209
FINDING	RenderCtx 初始化(3B4178)：清零 $a0 处 0x70F0 字节；从 +0x6800 反向建 513(0x201) 个 0x34B 池项(+0x54=0x00100000)；+0x7098 建 512 项指针栈(计数 +0x70A0=0x200)；+0x70A8=0x003B3640	zhz3项目完整技术档案.md:13270
FINDING	驱动分派表：3C72E8 校验 driverIdx[0,7]，调 drv->open(*(0x0069C0B8+idx*4)+0x00)，返回句柄[0,63]存入 0x00746218+handle*44；3C7FD0 调 drv->ctrl(+0x0C)，enableFlag 夹到[0,1]；槽位 44B	zhz3项目完整技术档案.md:13362,13268
FINDING	帧冲刷(3B3820)：发 VIF FLUSH 0x11000000→解链当前链表 3B81A8→提交 3B85B8→冲刷 +0x70A4 纹理/CLUT 上传(3B9758/3B99B8)→追加 FINISH 0x3F + TEX0_1 0x06 的 DMA CNT+CALL 块；GS 纹理块 6-QW A+D(0x1000000000008005, TEX0/TEX1/TEX2/MIPTBP1/MIPTBP2)	zhz3项目完整技术档案.md:13281-13282
FINDING	几何/裁剪：VU0 SAT OBB-vs-OBB 15 分离轴(3C4360)；VU0 AABB vs 边跨(3C3D80)；椎体 AABB 测试 3BA898 走 VU0 微码 0x348/0x4B0；256 桶 radix/哈希插入 3B8A18；桶排序四趟走 SPR 0x70000000/0x70002000(3B8A98)	zhz3项目完整技术档案.md:13267,13253,13041-13042,13332,13350
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	13443-14280	ok	ApeEscape3_Recomp/docs/EE_RENDER_MAP.md：EE 图形引擎 [0x3A0000,0x3C8000) 719 函数扫描表：起止/指令数/被调/调用者/标志(VU1CMD/VIF/DMA/GIF/VU0)，含调用链与根节点表
DOC	ApeEscape3_Recomp/docs/EE_RENDER_MAP.md	13443-14279	函数地图：根 3B45E8 场景/模型 pass 扇出到各网格/蒙皮/裁剪构建器；3B3E28 排序分组→3B3D98→3B3820 帧冲刷；3BB8E8 材质包链；第三表列无内部调用者的可达 VIF/VU1CMD 根
FINDING	扫描区间 719 函数；表列 Function/Start/Last/Insns/Callees(max12)/Callers(in set)/Flags；标志标签 VU1CMD 指令号、VIF 立即数/包型、DMA、GIF、VU0；最大函数 3C7FD0 987 条、3C72E8 769、3BEE20 284、3BE9F0 292、3BAF98 552、3B5900 621	zhz3项目完整技术档案.md:13450,14174,14172
FINDING	场景调度根链：3B45E8(场景/模型 pass,同步 DMAC Ch8)→3B4818/3B4A60→3B5048/3B5508→3BBB50 状态哈希→3BB8E8(相机/材质/灯光/对象头)；网格构建器 3B5900/3B62C0/3B6508/3B6740/3B69D8/3B6CF0/3B6FE0/3B7220/3B7460 均挂 3B5048/3B5368/3B5508	zhz3项目完整技术档案.md:13895-13912,14218-14226
FINDING	提交/冲刷链：3B3E28(排序项分组)→3B3D98(kickDmaListPass)→3B3820(帧冲刷+纹理上传)→3B85B8 提交；3B8A98/3B8CC8 走 SPR 桶排序(VIF 0x7000)；3B7FC0 VIF 0x7FFF 空闲链	zhz3项目完整技术档案.md:13887,13886,13875,13946-13949,13932
FINDING	0 指令未反编译/桩：3BD648、3C5BE8、3C5C80、3C5D20、3C5F98、3C6498、3C66B8、3C6898、3C69F0、3C6AA0、3C6B50、3C6BE8、3C6CE0(Last 与 Start 相同/Insns=0)	zhz3项目完整技术档案.md:14038,14152-14165
FINDING	第三表 Roots：集合内无调用者但可达 VIF/VU1CMD 的入口；3B45E8 可达 14+ 目标，3B3E28 可达 13+；3B0A48/3B0B78/3B0C50/3B2D90/3B2E28/3B2EA8/3B2F98/3B3470/3B3640/3B4010/3B90B0/3B9158/3BAF98/3C4B28/3C4C78/3C5120 为无根内调用者	zhz3项目完整技术档案.md:14248-14279
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	14281-14418	ok	ApeEscape3_Recomp/docs/EE_TODO.md：EE 反编译待办普查(2026-11-18 batch14 后)：816 函数/336 被调/209 已反/127 待办，按调用次数排序
DOC	ApeEscape3_Recomp/docs/EE_TODO.md	14281-14417	待办清单：标注跳过的分片/桩/gated 3C5770；insns=? 表示子条目在另一文件内；列出每函数 calls 与指令数，供反编译优先级排序
FINDING	普查口径：0x3A0000-0x3C8000 共 816 个不同函数，slow1 运行中 336 被调用，209 已反编译，127 待办；按 calls 降序；insns="?"=子条目(在别的文件生成函数内)	zhz3项目完整技术档案.md:14287
FINDING	跳过项：分片 3AD018/3B2448/3BD648/3AFE00/3BD238/3ACFB8/3AD09C/3BA71C/3BA680、桩函数、gated 3C5770；高频未反调用：3AD018 538534、3B1268 454911、3B2448 409277、3B88B8 245159、3AFE00 243577	zhz3项目完整技术档案.md:14288,14290-14294
FINDING	待办中指令数最大：3C7FD0 987、3C72E8 769、3BAF98 552、3AD608 424、3C17B0 341、3BE9F0 292、3BEE20 284、3A8C90 253、3B42D0 196、3B6CF0 188	zhz3项目完整技术档案.md:14415,14395,14328,14377,14315
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	14419-14447	ok	ApeEscape3_Recomp/docs/EFFECTS_PLAN.md：缺失特效计划(2026-11-22)：雾/光晕/粒子/模糊/转场普查与 E1-E5 方案、进度和新增调试开关
DOC	ApeEscape3_Recomp/docs/EFFECTS_PLAN.md	14419-14446	特效路线：游戏内无 RT 绘制；雾已落地(逐顶点 F+批次 FOGCOL+shader mix)；转场快照/E3 森林雾霭/漩涡待办；列各场景 census 与混合模式解码
FINDING	普查(PS2X_RD_CENSUS=1, 10 场景)：所有关卡 rt={} 无 RT 绘制，每帧仅 1 次 fb 读取(显示拷贝 tbp0=0 psm0)；line=0 point=0；精灵约 360/s(UI)，snowfesta_c 约 108000/s(雪=精灵)；遮罩绘制 fbmsk!=0 仅 1/帧	zhz3项目完整技术档案.md:14428-14431
FINDING	雾实测：woods_a 15.6k/36k 图元 fogcol 0xFFD6B2、toyhouse_a 31k 0xBFB2B2、arabian_a 7.5k 0xFFD8CC、space_b 51k、boss1_a 22k、snowfesta_c 14k；castle_a/studio_b 为 0；新渲染器原本 grep fog 0 命中，RdVert 无雾值	zhz3项目完整技术档案.md:14430
FINDING	E1 雾已完成(Vulkan)：VU1 XYZF qword bits36..43→RdVert.fog(32B)，FOGCOL 存 RdBatch，PRIM.FGE 批次 shader mix(fogcol,rgb,vFog)；95% FGE 批次 F=1，约1% 变化，约4% 全零(地面无雾数据)；开关 PS2X_RD_FOG=0 / PS2X_RD_FOG_ZERO=1	zhz3项目完整技术档案.md:14442
FINDING	混合模式：0x44 标准 alpha、0x48 加色(Cs*As+Cd)、0x46 乘色压暗(角色/物体阴影)、0x21/0x28 恒定 FIX、0x5a；0x21(FIX 0x80)与 0x5a 为恒等颜色混合(alpha/深度画家，无纹理 ZTST GEQUAL，约82/41 批/帧，黑底不可见)	zhz3项目完整技术档案.md:14431,14443
FINDING	E3 发现：新渲染森林更暗更饱和，缺远处雾霭；远树 RGB 经典 71/108/107 vs 新 62/100/95(每次运行确认)；未同步捕获不可比；转场快照(scratch fbp 0xE0/tbp0=0xE00)E2 未启动，需用户录制门转场+关卡入口做确定性回放	zhz3项目完整技术档案.md:14443,14445,14432
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	14448-14559	ok	ApeEscape3_Recomp/docs/ENH_LEVEL_DATA.md：从游戏内存提取关卡几何(castle_a/seaside_a)：实例记录、I3D_BIN 网格格式、导出计数修正、轴向/阴影材质结论与未决项
DOC	ApeEscape3_Recomp/docs/ENH_LEVEL_DATA.md	14448-14558	关卡几何提取：EE RAM 可独立于相机读区几何；模型实例矩阵/包围球/LOD；0x56 批次表 VIF 链 A/B；含两次计数修正、+Y 向上、蒙皮节点与 kage 阴影材质判定
FINDING	模型实例记录：世界矩阵 +0x50..+0x8F(末行平移)，包围球 +0xC0(xyz, 半径 .w)，LOD 数组指针 +0x3C、计数 +0x40；LOD 项 0x80(模型+4, 范围 +0x30/+0x34)；实例先经 0x26831C 视球/LOD 测试再由 0x3B45E8 出网格；0x25364C/0x2692DC 两调用者未查	zhz3项目完整技术档案.md:14461-14464
FINDING	网格格式：I3D_BIN 头，资源树 model+0x10；节点 16B(数据/类型<<24|子数/子数组 0x10 步长/extra)；网格部件 type 0x2D，批次表 type 0x56；链 A 点 V3-32(masked cmd0x78)/V4-32 到 VU 0x1DC+i，法线 0x22C+i；链 B 每组≤20：V2-16 地址3(点号|0x8000 无三角)、V3-32 0x17、V2-32 0x2B(UV/色)，MSCAL 1；三角 j-2/j-1/j	zhz3项目完整技术档案.md:14471-14477
FINDING	计数修正：每个 0x56 节点=一个批次(旧读者并入邻项重复)；链 B 用 VIF 填充写(STCYCL cl=0 wl=20)不吃流数据，旧读者跳过并吞掉后续索引组；索引组补零到 4 的倍数(≤3)；实数 seaside_a 41,629 / castle_a 50,871 三角	zhz3项目完整技术档案.md:14513-14514,14525-14529
FINDING	轴向：游戏视图矩阵把世界 +Y 映到屏幕上；旧"世界上为 -Y"错误，OBJ 曾倒置重导；fx_effects.frag/default.ini sun.dir y -0.8 仍假设 -Y，待随场景调试视图定稿	zhz3项目完整技术档案.md:14537-14539
FINDING	蒙皮/阴影：含 type 0x31 节点的模型为蒙皮(敌/猴/玩家)，+0x32 标志=1，导出时排除；材质节点 type 0x25，第 4 字指向名字，阴影材质名含 kage；混合模型(对象+阴影)照常绘制，阴影部分仍与我们叠加；海滩/选关无缺失几何，游戏阴影已消失、 ours 对齐 PCSX2	zhz3项目完整技术档案.md:14548-14557
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	14560-14748	ok	ApeEscape3_Recomp/docs/ENTRY_COVERAGE.md：VU1 捕获覆盖地图 logs/vu1regions.bin：记录数/入口 PC 统计、按周期 Top15 及前 6 条反汇编
DOC	ApeEscape3_Recomp/docs/ENTRY_COVERAGE.md	14560-14747	覆盖普查：Region0 命令流/几何 35,388 条/177 入口，Region1 分派循环 1,000 条/5 入口；Top15 全部未验证(1 条模型被阻、14 条周期不匹配)，附双管道反汇编
FINDING	数据集 36,388 记录：Region0(命令流/几何处理) 35,388 条跨 177 个入口 PC；Region1(分派循环) 1,000 条跨 5 入口 0008/0010/0028/0030/0040	zhz3项目完整技术档案.md:14568-14570
FINDING	Top15 按周期全部 Region0、各 200 记录、Verified=no：0x24E0 648,232 周期(模型被阻：pc=24E0 sig=50d77ae74cdce622 无块元数据)；0x29D8 625,816、0x2908 593,126、0x2A50 591,342、0x2E00 591,298、0x2E10 589,230、0x2DE0 588,722、0x2E18 588,603、0x2EC8 579,636、0x2DB8 576,164、0x2A60 572,853、0x2EF8 572,814、0x2E88 564,396、0x2DD8 562,609、0x2E50 551,354(均 mismatch in cycle)	zhz3项目完整技术档案.md:14578-14592
FINDING	反汇编特征：VU 浮点/整数双管道并行；入口多为 LQI/SQI 流式搬移 + IADDIU/IBNE 循环；含 CLIP.xyz、MULA/MADD 矩阵积、ABS/WAITQ、DIV Q；0x2EF8 段含透视除法 DIV Q + 叉积式 SUB.x/MADDx	zhz3项目完整技术档案.md:14610-14616,14710-14715
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	14749-14774	ok	ApeEscape3_Recomp/docs/FG_RUN_LOG.md：帧生成/插值迭代日志 FG1-FG10c：批匹配、插值渲染、状态缓存、管线绑定与回放额外呈现的实测指标
DOC	ApeEscape3_Recomp/docs/FG_RUN_LOG.md	14749-14773	FG 实验台账：RD 插值 PS2X_RD_INTERP；状态缓存 PS2X_RD_STATECACHE；2-pass afail 管线交替；回放路径 0.09ms/extra；最终 PARKED 2026-11-23(运动下插值几何错乱，需匹配/传送修复，不进 release 1)
FINDING	批匹配：FG2 内容键匹配 70-89% 批、delta 0.04px 均值；FG2b 匹配 64-94%(未匹配顶点 5-37%)，全部帧 60/s => 场景内游戏 tick 60Hz(无 30Hz)；设计为 rd_view 上传路径槽位级 lerp	zhz3项目完整技术档案.md:14756-14757
FINDING	FG3b 修好：PS2X_RD_INTERP=1 T=0.5 时 3D 正常(hub/woods)，applyUs 约 0.5ms；FG4 额外呈现被 overrun guard 跳过(woods drawRealMs 9.2，再加倍会超)；成本本体是 ps2xRdDraw 本身	zhz3项目完整技术档案.md:14759,14762-14763
FINDING	FG5 drawprof：woods 7.5ms/帧(stateBind 2.4/upload 1.5/未归因 2.5)，2859 次状态变更约 250 次真实；hub 4.7ms；FG6 状态缓存(PS2X_RD_STATECACHE=1) hub 4.7→3.45、woods 7.5→7.3	zhz3项目完整技术档案.md:14764-14765
FINDING	FG8 元凶 uAtInvert(2-pass afail 批)移到 firstInstance/gl_InstanceIndex；woods pcUpd 2842→119；FG9 woods stateBind 2.7ms 中 bindPipe 1.64ms(2785 管线绑定/帧，2-pass afail 交替管线；查找 0.12ms/0 未命中/desc 0.21)属固有开销	zhz3项目完整技术档案.md:14767-14768
FINDING	FG10 回放：路径 0.09ms/extra 但仅 25% 回放(15/45)；FG10b hub replay hit=59/58 extras·s 约 2.1-2.5ms；woods 录缓存把真实绘制 8.5→13-14ms、56fps、额外呈现被跳过；FG10c  woods recordMs=0 但真实绘制仍 12-14ms(开销非录制)；按用户要求停止，提交仅本地	zhz3项目完整技术档案.md:14769-14771
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	14775-14802	ok	ApeEscape3_Recomp/docs/FG_RUN_PLAN.md：帧生成无人值守运行计划(2026-11-23)：角色分工/构建运行规则、已知基线、Phase A-E 插值/节流/回退/提交方案与验收
DOC	ApeEscape3_Recomp/docs/FG_RUN_PLAN.md	14775-14801	FG 计划：Gemini 写 FGn 代码 Claude 构建判定(不动仓码)；dev exe 约 25s；全部走 PS2X_RD_INTERP* 默认关；先内容键匹配≥90% 再做原型插值；含传送/切镜/转场回退与本地提交流程
FINDING	运行规则：CLAUDE.md 分工——Gemini 4 Hydrogen Medium 写 docs/tasks/FGn.md，Claude 构建/运行/判定，Claude 不写仓码；构建 cmd /c tools\build_avx2.bat(dev exe build_avx2\...\ps2EntryRunner_dev.exe，仅改 rd_view.cpp 约 25s)；scatchpad warp_shots.ps1；仅本地提交、分支 feat/sdl3-vulkan-platform、不 push；新功能全在 PS2X_RD_INTERP* 后默认关	zhz3项目完整技术档案.md:14781
FINDING	FG1 已知基线：索引匹配使每帧约 2700 绘制中 25-50% 未匹配；woods/castle p95 位移 100+px；camHash 从不变化；hub p95 约 0.06px(多数连续已发布帧相同，逻辑可能 30Hz)	zhz3项目完整技术档案.md:14783
FINDING	匹配键=hash(tex0,prim,count,alpha,test,首顶点 uv/rgba) + 同键消歧计数器(第 k 次出现配第 k 次)；上报匹配率/均值/p95/最大位移/传送(>64px)/同帧比(每匹配顶点 delta<0.01px 且批全匹配)/同帧连续长度；场景 hub/woods_a/castle_a/space_a，目标 ≥90%	zhz3项目完整技术档案.md:14786
FINDING	插值原型(B 阶段)：保留前/当前主 3D 帧(顶点+批)，相位 t∈(0,1) 额外呈现；匹配批 lerp pos xyz(不插值 uv/rgba/fog)，未匹配或传送>64px 批 t>=0.5 用当前帧否则前帧；2D/HUD 永不插值(画最新)；开关 PS2X_RD_INTERP=1 / PS2X_RD_INTERP_MODE=2|3；验收 t=0.5 无鬼影/撕裂，默认路径 env 关时截图一致	zhz3项目完整技术档案.md:14789-14790
FINDING	回退(D 阶段)：传送/切镜检测(camHash 变或 >40% 未匹配 → 该帧对不插值)；HUD/暂停/转场(淡入淡出)帧不插值；启动器 Video 页加 interp 键(tools/launcher 仅)；阻塞后记录原因且不改默认路径	zhz3项目完整技术档案.md:14796,14800
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	14803-14872	ok	ApeEscape3_Recomp/docs/FRAME_GEN_PLAN.md：FSR/DLSS 帧生成可行性与计划(2026-11-28)：SDK 状态、所需输入、版权冲突、FSR 接入步骤与提议顺序
DOC	ApeEscape3_Recomp/docs/FRAME_GEN_PLAN.md	14803-14871	帧生成方案：FSR 首版已跑(PS2X_FRAMEGEN=fsr，仅相机运动，默认关)；DLSS 因 GPLv3 与 NVIDIA SDK 许可冲突搁置；缺运动向量与呈现控制权；含相机 MV 调试→FSR 分支→对象 MV 评估→DLSS 顺序
FINDING	SDK 状态(2026-11-28)：AMD FidelityFX SDK v1.1.4(MIT) 与 NVIDIA Streamline v2.14.16 已解包 external/(git-ignored)，主 DLL 由 AMD/NVIDIA 有效签名；FSR 帧生成首版可用：PS2X_FRAMEGEN=fsr 或 F1 面板(Graphics,需重启)，默认关，仅相机运动，PS2X_FSR_DIAG=1 打每秒计数；仅当 SDK 在 external/fsr/sdk 才把 DLL 拷到游戏旁	zhz3项目完整技术档案.md:14810-14816
FINDING	DLSS 搁置：引擎 PS2Recomp 为 GPLv3，NVIDIA RTX SDK 许可禁止以任何使其受开源许可约束的方式使用，GPLv3 也不允许分发与专有库合并的程序；自用单机不算分发，带 DLSS 发布移植很可能违其中一方；商用发布还须先通知 NVIDIA 并在应用中展示其标识；非法律意见	zhz3项目完整技术档案.md:14818-14823
FINDING	帧生成所需输入现状：世界深度——增强特效阶段可用；相机矩阵——当前帧可用，留前一帧代价小；无 HUD 画面——可用(特效已在 HUD 前跑)；运动向量——缺失(相机+深度只能算相机运动)；呈现控制权——缺失(工具须自持 swapchain，代码 platform/ps2_sdl_platform.cpp)	zhz3项目完整技术档案.md:14827-14833
FINDING	仅相机运动时角色/敌人/粒子/雪会拖影或重影；真实对象运动需各对象前一位置，早先几何匹配尝试已失败；FSR SDK 替换自有 swapchain/present 调用并需要额外队列(RTX4060 有)；工作量：设备/队列设置、swapchain 替换、运动向量 pass、帧 pacing(游戏60/屏幕144)、HUD 处理、调参	zhz3项目完整技术档案.md:14835-14845
FINDING	DLSS 经 Streamline 套件；支持 Vulkan，但 NVIDIA 指南称带帧生成与多帧模式的 VSync 仅限 Direct3D 12；RTX40 做 2x、RTX50 更多，本机 RTX4060 为 2x；提议顺序：①深度出相机运动向量+调试视图 ②FSR 帧生成放设置后/独立分支，判角色拖影 ③评估对象运动向量是否值得做 ④接受 NVIDIA 条款后再上 DLSS	zhz3项目完整技术档案.md:14849-14851,14861-14864
END	unit_10	2026-12-20T18:29:23+08:00

START	unit_20	2026-12-20
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	79739-80317	ok	C1 Critic 第9轮 G1 红队审查报告 A/B/C 三段：预审 HW_RT 六坑、核对 B1-B5 观测代码落地、列 G2 P0 缺陷清单
DOC	_diag/r9_c1_review_g1.md	79739-80317	C1 只读审查 B1-B5：无实测证据即 FAIL；列出 SURVEY/upd/zeroPkt/run 合并最小证据与默认开关核对
FINDING	UAV→HW 页交接缺 pullGpu()：UAV 写后 host_ 未更新，HW initHwPagesForBatch 读陈旧 host，未覆盖像素 resolve 回写会覆盖 UAV 结果；M1 因 batches=0 未暴露，M2 乒乓场景确定性画错	zhz3项目完整技术档案.md:79760,80225
FINDING	M1 深度通路整体关闭：D32F DSV 已建但 DepthEnable=FALSE/WriteMask=ZERO/Func=ALWAYS，HW PS 不写 SV_Depth；zpsm 已保存但 hwEvaluate 完全不检查 ctx.zbuf.psm	zhz3项目完整技术档案.md:79776,79778
FINDING	单 run 容量上界：kRunMaxPrims=512 × kPrimStride=80 × 4B = 163,840B，环形缓冲需按此容量与 GPU 在途字节设计	zhz3项目完整技术档案.md:79943
FINDING	返修后 targetKey=fbp|fbw<<16|zbp<<32|fbpsm<<48|zpsm<<56 五字段位段不重叠，swFbp 仅相邻同标签且 targetKey 变化时计数，swTotal=swLabel+swFbp+swFrame	zhz3项目完整技术档案.md:80263,80264
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	80318-80351	ok	总指挥 Gate：B5 compare2 Q1 四项微补丁（CPU ref 步长 640、ref_ 事件转发、CMP_DETAIL 逐帧增量、>40% 差异帧落盘）编译证据呈报
DOC	_diag/r9_g2_b1_cmpfix_prompt.md	80318-80351	四项补丁：compareFrames 由真实 pitch 推导行步长；ref_ 补齐 LoadClut/BeginTransfer/UploadImage/Flush 转发；big40 one-shot 落盘，单进程最多 3 对
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	80352-80396	ok	Gate 裁定回执：打回 Item1 步长公式（整除校验失败会静默回退 W=512），Item2/3/4 PASS，要求按 6 行精确修法改后重编
DOC	_diag/r9_g2_b1_cmpfix_reply.md	80352-80396	裁定：缓冲 640×512×4=1,310,720B 而 H=448 不能整除；修法改为尺寸==640×512×4 且 W<=640/H<=512 时 stride=640，否则按 H 推导
FINDING	CPU Present 固定 640×512×4 缓冲而显示 width=512/height=448，原 compareFrames 用 W*4 推行步长导致逐行错位；修法以尺寸常量 640×512×4 判定后 stride=640	zhz3项目完整技术档案.md:80330,80369,80373
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	80397-80606	ok	R9-2 COMPARE 四项微补丁报告 v1+v2：行步长 640 修复、ref_ 四事件转发、逐帧增量、big40 one-shot 落盘，附单 TU 编译证据
DOC	_diag/r9_g2_b1_cmpfix_report.md	80397-80606	旧比较器用 W*4 推行步长致首行后逐行错位、制造 44-50% 假差异；v2 按 640×512×4 尺寸常量判定 stride=640；obj 2,131,541B exit=0
FINDING	ref_ 缺失事件：LoadClut/BeginTransfer/UploadImage/Flush 四处在 cpu_ 调用后、同一 m_ 锁内 if(ref_) 转发；顺序为先 flushPending() 再转发状态事件，保证 ref 图元/CLUT/传输/flush 顺序与 GPU 一致	zhz3项目完整技术档案.md:80456,80495
FINDING	逐帧增量基线 cmpLastGpuPrims_/cmpLastSkipEmpty_ 在 compareFrames 入口推进，size-mismatch 早退也推进；detail 行格式 [dx11cmp] frame= primsD= skipEmptyD= dispBad= dispBytes= pct= refPrims=	zhz3项目完整技术档案.md:80503,80510,80519
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	80607-80643	ok	cmpfix v2 步长修正编译回执：按裁定精确修法替换 cpp:3059-3080，stridePx=640u，单 TU exit=0，obj 2,131,541B
DOC	_diag/r9_g2_b1_cmpfix_v2_prompt.md	80607-80643	尺寸==640×512×4 且 W<=640/H<=512 时 stride=640，否则按 H 推导；Item2/3/4 未动；请求放行整树构建+120s COMPARE 复验
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	80644-80670	ok	Gate 裁定 PASS：立即放行整树构建与 120s 复验；核验 .meta stride=640、ref_ 转发后 f12 差异收敛、ring 指标与 atstInvariantMismatch 归零
DOC	_diag/r9_g2_b1_cmpfix_v2_reply.md	80644-80670	复验 env：PS2X_GS_COMPARE=1/CMP_DECOUPLE=1/CMP_DETAIL=1/RUNBATCH=1/SKIP_EMPTY=4/RING=1；核验 ringRuns/ringMidFrameDiscard/ringAllocFail/atstInvariantMismatch
FINDING	整树复验环境开关组：PS2X_DX11_RING=1 环形缓冲、RUNBATCH=1、SKIP_EMPTY=4、CMP_DECOUPLE/DETAIL；观测指标 ringRuns/ringMidFrameDiscard/ringAllocFail 与不变量 atstInvariantMismatch	zhz3项目完整技术档案.md:80659
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	80671-80844	ok	B1 G2 第一轮 G1.5 Step A 完成呈报：surveySafety 放行 FGE/COLCLAMP，W2 收紧为 ABE kind1 only，附单 TU 编译证据请 Gate 裁定
DOC	_diag/r9_g2_b1_g15a_prompt.md	80671-80844	W2 白名单=tri+fbpsm=0+zpsm 48/49+!z32hi+无 texFB/Z 重叠+!texCfgBad+(ate=0||atst=ALWAYS||afail=KEEP)+(abe=0||kind1)；W3 仍实验 ZB_ONLY
FINDING	ATST/AFAIL 放行次序：ATE=0 直接过；ATST=ALWAYS(1) 在 afail 判断前 early-return，不要求 afail=KEEP；仅 ate=1 且 atst≠ALWAYS 才要求 afail=0(KEEP) 或 W3 的 ZB_ONLY(2)；误杀 ALWAYS 是明确禁止项	zhz3项目完整技术档案.md:80688,80702,80804
FINDING	PSMZ 编码：zpsm 48=PSMZ24、49=PSMZ32；alphaKind 1=src-over(Cd+(Cs-Cd)*a/128)、2=加法(Cs*a/128+Cd)；surveySafety 放行 fge/colclamp 但仍禁 date/pabe/fba/dthe/fbmsk/scissorBad/texCfgBad	zhz3项目完整技术档案.md:80724,80714,80715
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	80845-80885	ok	G1.5 Step A 裁定回执：判对 PASS，准予整树构建跑 60s SURVEY；指示并行推进 R9-2 环形缓冲设计与 COMPARE 解耦
DOC	_diag/r9_g2_b1_g15a_reply.md	80845-80885	W3 保留 kind1||kind2+ZB_ONLY 作实验对照；整树复验搭车 PS2X_STALL_DIAG_FIX=1；G2a 设计 4-8MB DYNAMIC 环+MAP_WRITE_NO_OVERWRITE，目标 upd≤15ms/帧
FINDING	COMPARE 阻断 GPU 快路径：SubmitRun L2262 needPerPrim=(ref_!=nullptr)||... 导致开 COMPARE 后 GPU 不能走快路径；解耦方向=ref_ 独立接收逐图元、GPU 照走 RUNBATCH/HW_RT 快路径、Present 照常 compareFrames，否则 M2 无法用 COMPARE=1 验收	zhz3项目完整技术档案.md:80876
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	80886-81029	ok	B1 G2 第二轮 G1.5 实跑数据分析：240s 四窗 SURVEY 预测，w2 覆盖率 96.72% 达标，resolve swAvg win2/3 超 15，定位乒乓来源 ATST/AFAIL 非 KEEP
DOC	_diag/r9_g2_b1_g15b_prompt.md	80886-81029	战斗窗 w2 cov=6,939,089/7,174,638=96.72%；swAvg 10.95/20.73/21.92 阈值≤15；r7_atstAfail 223,912(3.12%) 主导，AFail=FB_ONLY 占多数；建议 w4_fbOnly/w5_atstAll 复测
FINDING	实测漏斗 step0_all→step7_atstAfail：win1 1,467,262→1,421,472(96.88%)，损失集中 step7；step8_abe0/step9_safety 是 W1 口径非 w2；win2 kind1=2,933,177 kind2=22,578 kind3=32,696，csel2=20,618 fixNz=21,584 srcAgt128=19,048	zhz3项目完整技术档案.md:80963,80980
FINDING	约 75-80% label 翻转发生在 SubmitRun 边界（swRunBnd/swLabel：win1 475/597=79.6%、win2 940/1184=79.4%、win3 943/1255=75.1%），HW/UAV 交替主要在 run 之间；swFbp=0 目标切换均伴随 label 翻转	zhz3项目完整技术档案.md:80915,80934
FINDING	UPD 旁证：win2 runs=73,868 runPrims=2,988,733 bytes=956,394,560（≈15.94MB/帧、≈1231 runs/帧），win3≈14.48MB/帧；fillFailAttempts 与 geomFail3 完全相等（3949/8622/8327），w2 未排除 geomFail 可能轻微高估覆盖率	zhz3项目完整技术档案.md:80997,80995
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81030-81071	ok	G1.5 实测终裁：条件达标放行 G2 编码；否决不跑纯 survey；裁定追加 ATST=NEVER+AFAIL=FB_ONLY 原生 DepthWriteMask=ZERO 规则；R9-2 环形/COMPARE 解耦先行
DOC	_diag/r9_g2_b1_g15b_reply.md	81030-81071	swAvg 为双向翻转+帧边界，单向 HW→UAV ~10/帧；r7 中 atst0(NEVER)=78,332 占 86%；其余非 ALWAYS FB_ONLY/ZB_ONLY 一律回退 UAV；禁退化空图元触发 resolve
FINDING	原生白名单红利：ATE=1 && ATST=NEVER(0) && AFAIL=FB_ONLY(1) 在 D3D11 100% 原生等价 DepthWriteMask=ZERO（保留 DepthEnable+ZTST，PS 无需 discard/2-pass）；预计覆盖~99%、resolve≤5/帧；其余 FB_ONLY/ZB_ONLY 回退 UAV	zhz3项目完整技术档案.md:81052,81053
FINDING	F2 计数 bug 实锤：三窗 Σatst−prims 精确等于 atst7（5208/10248/9996），svAtst_[7] 双计数；随 R9-2 步骤 1 顺手修复，并修 F1 过时注释	zhz3项目完整技术档案.md:81056
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81072-81498	ok	R9-1 HW_RT M2 G2a 设计稿：w2_alpha 白名单+NEVER/FB_ONLY 原生规则，C1 P0 六条落方案，深度状态机/同态键/环适配/开关回退与验收口径
DOC	_diag/r9_g2_b1_m2_design.md	81072-81498	M2-a 保留 bbox 四边形+PS 双精度 zv 经 SV_Depth 输出 late-Z；Z24 归一 z/16777216；ZTST 0 NEVER/1 ALWAYS/2 GEQUAL/3 GREATER；Z32 高字节非零保守拒绝
FINDING	环规格：默认 32MiB（clamp 16-64、320B 对齐），ringBaseSlot=writeOffset/320，DYNAMIC 帧内 Map(WRITE_DISCARD) ringDiscardPending，环内强制 updateSlotBase(forceLegacyInst=true)；kPrimStride=80 字节/槽	zhz3项目完整技术档案.md:81293,81365
FINDING	HW 批次同态键：fbp/fbw/fpsm/zbp/zpsm/scissor/zte/ztst/zmask/ate/atst/afail/abe/alphaKind/fge/colclamp/dthe/fbmsk/date/pabe/fba/tme tex；任一变化先 flush 再开新批，否则整批回退 UAV（HW_R_MIXED_STATE）	zhz3项目完整技术档案.md:81385,81395
FINDING	kind1 混合 (A,B,C,D)=(0,1,0,1)：Cd+(Cs-Cd)*a/128，整数 >>7 后 clampU8，与 D3D 固定 Cs*a/255+Cd*(1-a/255) 分母/截断/clamp 不同；首版倾向 PS 内目标色拷贝（RTV 不能同时绑 SRV），BlendEnable=FALSE；选择器 2/3→常量 0 沿用既有行为	zhz3项目完整技术档案.md:81281,81284,81287
FINDING	新增 env 子开关（默认全 0）：HW_RT_M2/HW_RT_DEPTH/HW_RT_BLEND/HW_RT_REALTRI/HW_RT_PAGECOPY；拒绝原因码扩 HW_R_Z32HI/ZBONLY/RGBONLY/AFTER_NEVER_FB/DEPTH_INIT/UAV_PULL/STATE_KEY；resolve 双向 hwToUav/uavToHwPull 按 7 类原因分桶	zhz3项目完整技术档案.md:81405,81424,81319
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81499-81548	ok	Gate 呈报：R9-1 M2 G2a 设计稿请总指挥裁定，列裁定依据 G1.5b/C1 P0/C1 G2/B5 对照与 7 个开放项，本轮只设计未改码
DOC	_diag/r9_g2_b1_m2_prompt.md	81499-81548	摘要：M2-a late-Z、ZTST 大者近映射、UAV→HW 页交接、kind1 PS 目标色拷贝、同态键、环接口；验收两跑 A/B 双帧落盘，基线未归因前不宣称零差异
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81549-81599	ok	HW_RT M2 G2a 设计修订回执 rev2：按总指挥 Q2 改判 B/E——禁止 ZMSK=0 回退、升级 D3D11 双源混合；A/C/F/G/H 逐条落点与 P2/P3 编码项
DOC	_diag/r9_g2_b1_m2_rev1.md	81549-81599	rev2：ZMSK=0 原生写深 D32_FLOAT DSV WriteMask=ALL；双源混合 PS 双输出 SV_Target0/1，RGB SRC1_ALPHA/INV_SRC1_ALPHA，alpha ONE/ZERO；NumViews=1 禁 MRT=2；FL10_1+ 检测
FINDING	实测战斗窗 zmask1(不写深)仅 0.004%、ZMSK=0(开写深)占 99.99%；回退 UAV 会重演 M1 reject{zWrite=3,178,412} 0 批量事故；M2 首版即建 D32_FLOAT DSV+Z 页(PSMZ32 专用 swizzle) Resolve/Pull/init	zhz3项目完整技术档案.md:81561,81570
FINDING	双源混合落地：SV_Target0=float4(rgb,rawPs2Alpha)、SV_Target1=float4(0,0,0,saturate(As*255/128))；RGB Src1Alpha/InvSrc1Alpha/ADD，alpha One/Zero/ADD；OMSetRenderTargets 只绑 1 个 RTV(NumViews=1)，不可绑 MRT=2 否则忽略 SRC1_ALPHA；HD4400=FL11_1 原生支持	zhz3项目完整技术档案.md:81562,81572
FINDING	A 项深度铁律：DepthEnable=TRUE 绝不能用常数 z=0 测试；bbox 回退路径只要 DepthEnable=TRUE 就必须无条件 SV_Depth=zv/16777216.0；WriteMask=ZERO 只禁写 DSV 不禁测试取深度；M1 门为 !zmask||ztst!=1 reject（要求 ZMSK=1 且 ZTST=ALWAYS）	zhz3项目完整技术档案.md:81569,81573
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81600-81630	ok	Gate 呈报：M2 设计修订回执 rev1（A/B/C/E/F/G/H），请总指挥裁定是否进 C1 快核及两个编码前问题（E-alpha 回退条件、B-写深范围）
DOC	_diag/r9_g2_b1_m2_rev1_prompt.md	81600-81630	rev1 要点：E 改判 D3D11 硬件 blend，单 RT 无法同时校正因子 blend 并写回原始源 alpha，首版拟对 alpha 被读取的 kind1 回退 UAV 待确认；F 修 !zmask 笔误（cpp:3570 要求 ZMSK=1 且 ZTST=ALWAYS）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81631-81666	ok	Gate 裁定回执：打回 2 处——B 禁止 ZMSK=0 回退（否则重演 0 批量）、E 升级 D3D11.0 双源混合零回退；A/C/F/G/H 与 P2/P3 全 PASS
DOC	_diag/r9_g2_b1_m2_rev1_reply.md	81631-81666	裁定：ZMSK=0 原生写深 D32_FLOAT DSV WriteMask=ALL+PSMZ32 swizzle Z 页；双源混合 SV_Target0/1，Src1Alpha/InvSrc1Alpha/ADD，alpha One/Zero/ADD；HD4400 FL11_1 原生支持；修订后送 C1 快核
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81667-81683	ok	M2 rev2 修订重报：按 Q2 打回 B/E 原地修订设计文档，删除 ZMSK=0 回退与 alpha 读取回退，改原生写深+双源混合；请确认可否送 C1 快核
DOC	_diag/r9_g2_b1_m2_rev2_prompt.md	81667-81683	B：ZMSK=0 原生 D32_FLOAT DSV WriteMask=ALL+PSMZ32 swizzle Z 页；E：双源混合 SV_Target0/1，Src1Alpha/InvSrc1Alpha/ADD，FL10_1+ 检测不支持才回退；A/C/F/G/H 维持 rev1
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81684-81708	ok	Gate 裁定回执：M2 rev2 PASS，B/E 修订准确，立即放行送 C1 快核；提醒双源混合 OMSetRenderTargets 只绑 1 个 RTV（NumViews=1）
DOC	_diag/r9_g2_b1_m2_rev2_reply.md	81684-81708	裁定：双源混合虽输出 SV_Target0/1，但不可绑 MRT=2 否则 D3D11 报错或忽略 SRC1_ALPHA；C1 快核 PASS+副总控编码指令后开始 M2 编码，仍走单 TU 编译+C1 静审门禁
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81709-81767	ok	B1 R9-2 G2a 编译 Gate：环缓冲 32MiB/槽步长 320B/DYNAMIC 禁 UpdateSubresource、COMPARE 解耦、F2 越界计数 bug 修复，单 TU exit=0 请裁定
DOC	_diag/r9_g2_b1_r92_compile_prompt.md	81709-81767	kPrimBytes=kPrimStride*4=320，ringBaseSlot=baseBytes/320；环内强制 forceLegacyInst 走 slotCb；失败回退整 run legacy 重放；计数 ringRuns/ringAllocFail/ringMapFail/ringMidFrameDiscard/ringLegacyDiscard
FINDING	F2 根因=svAlphaCombo_[81] 数组越界写：a/b/c/d 为 2-bit 选择器(可达3)最大索引 255，编码键 90=(a2,b2,c1,d1) 恰好落 svAtst_[7]，解释 Σatst-prims=atst7(5208/10248/9996)；修复数组扩 256，新增 svAtst7Calls_/svLastTestRaw_/atstInvariantMismatch 不变量	zhz3项目完整技术档案.md:81751,81752,81753
FINDING	COMPARE 解耦：SubmitRun 入口按序整包 ref_->Submit，needPerPrim 移除 ref 阻断；submitOneLocked(feedRef=true)，5 处 replay 传 !decoupleRef 防双喂；CMP_DETAIL=1 只比显示区，支持 CMP_RECT=x,y,w,h，落盘目录 CMP_DUMP_DIR 默认 _diag	zhz3项目完整技术档案.md:81743,81744
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81768-81805	ok	编译 Gate 裁定回执：r9b1_r92 PASS，立即放行交 C1 红队静态审查；环 6 门禁/解耦 5 处 replay/256 数组边界为静审重点；整树实跑分短窗 COMPARE 与无 COMPARE 性能窗
DOC	_diag/r9_g2_b1_r92_compile_reply.md	81768-81805	裁定：kPrimBytes=320/32MiB clamp16-64/320B 对齐/ringBaseSlot=baseBytes/320；DYNAMIC 零 UpdateSubresource；legacy 置 ringDiscardPending_；先短窗验 ring 指标与不变量归零，再无 COMPARE 测 upd≤15ms/帧
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	81806-82100	ok	R9-2 G2a 设计稿：环形上传+COMPARE 解耦+compareFrames 升级+F1/F2；含 C1 六条门禁对照、帧生命周期/槽位换算/失败回退与裁定回填
DOC	_diag/r9_g2_b1_r92_design.md	81806-82100	单 run 512×80B=40,960B；环帧首一次 DISCARD rename、帧内 NO_OVERWRITE 追加不回绕；INST 环内强制 slotCb；默认环裁定改 32MiB clamp16-64/320B 对齐；F2 越界根治
FINDING	单 run 容量：kPrimStride=80(=20 uint32=80B)，kPrimBytes=kPrimStride*4=320；单 run 上限 512 prims=40,960B（C1 早期 163,840B 系把 80B 又乘 4 有误）；ringBaseSlot=baseBytes/320	zhz3项目完整技术档案.md:81838,81839,82093
FINDING	环同步机制：帧首 WRITE_DISCARD rename 由 D3D11 运行时保活旧分配，帧内只追加不回绕；满环/分配失败不前进偏移，整 run legacy 重放；无细粒度 fence（i3-4170/HD4400 无高效 fence）；obs3 峰值≈49.2k prims/帧×80B≈3.94MB	zhz3项目完整技术档案.md:81928,81929
FINDING	INST_SLOT 路径 identity VB 仅 512 项，环基址可达 10 万级会越界；v1 决策 RING run 强制 slotCb 基址（置 g_instMode=0，HLSL 走 iid+g_slotBase），run 结束恢复；备选扩 identity VB 到环容量（8MB 环对应 4MB identity）列后续优化	zhz3项目完整技术档案.md:81914,81915
FINDING	F2 求和异常实测：win1/2/3 atstΣ−prims=+5,208/+10,248/+9,996 恰等于 atst7(NOTEQUAL)，ateΣ/afailΣ=prims；w2 覆盖率/swAvg 走 surveyAtstRule 与独立 r7 计数，不依赖 svAtst_ 求和，结论不受污染	zhz3项目完整技术档案.md:82004,82009,82029
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	82101-82288	ok	R9-2 G2c P1/P2/P3 快补报告：P1 环计数入 upd_diag、P2 size-mismatch 帧号门控、P3 discardPending 清除时机与 RING_BYTES 非法回退；单 TU exit=0
DOC	_diag/r9_g2_b1_r92_p1_report.md	82101-82288	P1 累计计数 ringRuns/ringAllocFail/ringMidFrameDiscard/ringLegacyDiscard/ringBytesUsed；P3 修 ringDiscardPending_ 须 Map/Unmap 成功后清除；RING_BYTES 非法/0 回退 32MiB 默认（旧被 clamp 到 16MiB 下限），合法 clamp[16,64]MiB
FINDING	ringDiscardPending_ 清除时机 bug：旧代码 Map 之前就清标志，Map 失败则下一次同帧重试不再 DISCARD；修复为 Map 前只复位 ringWriteBytes_/ringFrameId_，Unmap 成功后才清 pending；Map 失败保持 pending=true 下次重试 rename	zhz3项目完整技术档案.md:82190,82191,82206
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	82289-82358	ok	R9-2 G2a 设计稿 Gate 提示词：环上传/COMPARE 解耦/compareFrames 升级/F1/F2 拟改清单，C1 六门禁对照与 6 个开放项，请总指挥裁定对/放行
DOC	_diag/r9_g2_b1_r92_prompt.md	82289-82358	拟改：RING/RING_BYTES/CMP_DECOUPLE/CMP_DETAIL 四 env；needPerPrim 移除 ref 阻断、replay 传 feedRef=false；compareFrames 显示区/全帧双指标+双帧落盘；F2 先插桩不变量+atst7 专项，不盲改语义
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	82359-82405	ok	G2a 设计稿裁定回执：2 处致命硬伤——槽步长少算 4 倍（应 320B/槽）、DYNAMIC 禁 UpdateSubresource；修正后直接放行编码+单 TU 编译
DOC	_diag/r9_g2_b1_r92_reply.md	82359-82405	实测 2,952,082 prims=944,666,240B →320B/槽，战斗峰值 15.94MB/帧；环默认改 32MiB clamp16-64/kPrimBytes 对齐；满环 Map(WRITE_DISCARD) 重置计 ringMidFrameDiscard；frame= 严格放 CMP_DETAIL=1 后
FINDING	槽步长勘误：kPrimStride=80 是 uint32 数非字节，每槽 320B(80×sizeof(uint32_t))；单 run 上限 512×320=163,840B（C1 原值正确，design 中 40,960B 系漏乘 4）；ringBaseSlot=writeOffset/kPrimBytes 严禁 /80	zhz3项目完整技术档案.md:82377,82379,82381
FINDING	D3D11 规范：禁止对 DYNAMIC 缓冲调用 UpdateSubresource（静默丢数据/未定义）；RING 满环超限改用 Map(WRITE_DISCARD) 重置 writeOffset=0 计 ringMidFrameDiscard，32MiB 环稳态应为 0；或独立 DEFAULT 兜底缓冲	zhz3项目完整技术档案.md:82383,82384
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	82406-82753	ok	B1 总报告：G1.5 Step A surveySafety 放行 FGE/COLCLAMP+W2 首版白名单（agx 判对）；240s 四窗实测 w2 覆盖 96.72%；G1.5b 终裁放行 G2；R9-2 设计裁定→编码→单 TU PASS 闭环
DOC	_diag/r9_g2_b1_report.md	82406-82753	W2 谓词=tri&&fbpsm=0&&zpsm48/49&&!z32hi&&!texFbOvl&&!texZOvl&&!texCfgBad&&(ate0||atstALWAYS||afailKEEP)&&(abe0||kind1)&&surveySafety；门槛覆盖≥85%、swAvg≤15；F2 越界根治；cpp 246,097→265,242B
FINDING	实测四窗（win0 pre / win1-3 战斗）：w2 pct 0.00/96.88/96.80/96.54%，合并 6,939,089/7,174,638=96.72%；swAvg 0/10.95/20.73/21.92，合并 17.87（帧边界 180 次，纯 label 翻转 16.87/帧）；单向 HW→UAV≈swLabel/2≈5-10/帧	zhz3项目完整技术档案.md:82649,82650,82651,82653,82678
FINDING	漏斗与 reject（win1-3 合计）：step7_atstAfail=w2 cov 逐窗相等，是最后唯一主闸门；r7_atstAfail=223,912(3.12%)、r18_blendOther=81,268(1.13% kind2/3)、r17_geom=20,898；w3 与 w2 完全相同（afail2 仅 244）；w0_m1/w1_base 四窗全 0	zhz3项目完整技术档案.md:82669,82671,82654,82655
FINDING	F2 根因布局：svAlphaCombo_[81] 索引 a+4b+16c+64d，2-bit 选择器最大 255，越界写邻近 svAte_[2]=81/82、svAtst_[8]=83..90、svAfail_[4]=91..94；键 90=(a2,b2,c1,d1) 落 svAtst_[7]；修复数组扩 256+atstInvariantMismatch 不变量	zhz3项目完整技术档案.md:82724,82725,82726
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	82754-82802	ok	B2 编译回执：PS2X_GS_SKIP_SCISSOR=1（默认关）裁剪 bbox 早退；真实顶点数 helper+保守外扩 1px+退化 scissor 不自动跳过；gs_frontend.cpp 单 TU exit=0
DOC	_diag/r9_g2_b2_compile_prompt.md	82754-82802	scissorVertexCount：POINT=1/LINE/LINESTRIP/SPRITE=2/TRI*=3 且以 vc 为上界，绝不读 Sprite vertices[2]；kScissorMarginPx=1.0f；半开矩形 [x0,x1+1) 之外才 scDisjoint；退化(x1<x0/y1<y0)只观测不跳过；独立 [gs:scissorskip] 计数
FINDING	安全红线：bbox 按图元真实顶点数算（Sprite/Line 2 顶点、Point 1 顶点，禁误读 Sprite 第 3 顶点）；坐标对齐 XYOFFSET 后屏幕坐标并留保守边界；退化 scissor 若在 COMPARE 有异即拆出；放行硬条件=单 TU exit=0 + COMPARE=1 逐字节零差异配对实跑	zhz3项目完整技术档案.md:82767,82774,82779
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	82803-82835	ok	B2 编译回执续 + 总指挥 G2 编译裁定：源码/单 TU PASS 零警告、红线落实；抓出 §4 验证口径关键盲区，须修正验收方式后再排期实跑
DOC	_diag/r9_g2_b2_compile_reply.md	82815-82835	裁定：scissorVertexCount 真实顶点数、1px 外扩保守、退化仅观测、默认关零开销；exit=0 0 error 0 warning；COMPARE 配对基线/实验组逐字节零差异，预期 skipped ≤ scissorEmpty
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	82836-82880	ok	B2 裁定回执续（验收口径假阳性修正）+ PERSIST_RUN 跨包持久 run 全屏障审计开篇：现状 RAII 包末 flush、拟改跳过 flush、packed 路径已天然跨包存活
DOC	_diag/r9_g2_b2_persist_audit.md	82856-82880	PERSIST_RUN=1 默认关：普通 processGIFPacket 包末 RAII ~RunFlush 无条件 flushPendingDraws；拟改无强制条件时只留诊断收尾、m_runPrims 跨包保留；对齐 processNativePackedGIFPacket 已验证行为；本轮不编码
FINDING	假阳性陷阱：早退点在 m_backend->SubmitRun 之前，ref_ 在 ps2_dx11 后端内部；同进程 COMPARE=1+SKIP_SCISSOR=1 时 GPU 与 ref_ 同时收不到跳过图元，0 differing bytes 不能证明没误裁；否决双开 240s，改 SKIP_SCISSOR=0 vs 1（不带 COMPARE）r9_pixdiff.py 截图比对 + skipped≤scissorEmpty 闭环	zhz3项目完整技术档案.md:82838,82839
FINDING	背景数据：战斗三窗 runs=180,214、serialFlush=24,023(13.3%)，其余 ~86.7% 被 processGIFPacket 末尾 RAII ~RunFlush() 打断；flushPendingDraws L8396-8448，SubmitRun L8408，m_runPrims.clear() L8447；packed 路径 processNativePackedGIFPacket L6361-6407 仅 lock_guard+ZpktGuard 无包末 flush	zhz3项目完整技术档案.md:82865,82876,82878
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	82881-83180	ok	PERSIST_RUN 审计续：19 条既有硬屏障表、B1 present/B2 快照新增屏障、非屏障点、线程锁序、验证方案与裁定回填；含审计回执、编译证据提示词与审计提示词
DOC	_diag/r9_g2_b2_persist_audit_reply.md	83020-83055	G2a 裁定：Q1 锁内 flush 批准严禁二次加 state 锁；Q2 快照选方案1；Q3 SIGNAL/LABEL 不补 flush；增补必核①原生图像早退入口 flush、必核②RD takeover 强制关持久化；放行编码
DOC	_diag/r9_g2_b2_persist_compile_prompt.md	83057-83133	PERSIST_RUN 编码完成单 TU exit=0：persistRunActive()=persistOn()&&!ps2xRdActive()；KPersist 计数 packets/deferredEnds/rdForced/presentFlush/snapshotFlush/imageFlush/runSubmits/runPrims；isfinite 守卫 NaN/Inf；obj 6,963,495B
DOC	_diag/r9_g2_b2_persist_prompt.md	83135-83174	审计摘要：19 条硬屏障保持无条件 flush；移除包末 flush 后补 present/快照屏障；SIGNAL/LABEL/逐顶点寄存器非屏障；验证禁同进程 COMPARE 双开，走 0/1 截图 pixdiff+runs/帧对比
FINDING	锁序红线：现状 state→backendLifetime（setRasterBackend 先 state 后 backend；present 先放 state 再取 backend）；B2 快照实现为先 state flush 释放、再取 backendLifetime，两锁不嵌套，避免 AB-BA 死锁；present 严禁 L4205 后端 Flush 前二次加 state 锁	zhz3项目完整技术档案.md:83067,83115,83038
FINDING	RD takeover 强制关闭：persistRunActive()=persistOn()&&!ps2xRdActive()；RD active（env 开但被强制关）保持原每包 flush 并计 rdForced，防止干扰 RD serial/kick 记账；RAII 析构与 B1/B2 均以此为准	zhz3项目完整技术档案.md:83094,83105,83014
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83181-83213	ok	PERSIST_RUN 编译 Gate 裁定：PASS 批准锁序修正，立即交 C1 静态复核 3 项（原生图像早退 flush、drawStateEqual 覆盖、present/快照锁序），过检即整树构建 G3 实测
DOC	_diag/r9_g2_b2_persist_reply.md	83176-83208	裁定：exit=0 0 error 0 warning obj 6,963,495B；snapshotVRAM 先 state flush 释放再取 backendLifetime 避免 AB-BA；G3 跑 PERSIST_RUN=0/1 核对 runs/帧降幅+pixdiff，可叠加 RING=1（实测 upd 降 78.5%）联合收益
FINDING	C1 快核三项：① tryProcessNativeImageUploadPacket L5995 所有内部写 VRAM 分支确已先 flush；② drawStateEqual+m_stateDirty 覆盖全绘制状态；③ latchHostPresentationFrame L4153 与 snapshotVRAM L3787 锁序安全	zhz3项目完整技术档案.md:83199
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83214-83466	ok	B2 第一轮报告：三观测开关（ZPKT_AUDIT/SPLITDIAG/SKIPDIAG）只计数不改语义；split/skip/zpkt 精确格式与直方图提取口径；解析脚本 r9_g2_b2_parse_split.ps1 与实跑 env 清单
DOC	_diag/r9_g2_b2_report.md	83214-83466	16 组 split 原因=多标签位掩码边际计数（sum flushGroups≥serialFlush）；mergeableFlush/mergeablePrims 为跨 run 合并上界；skipdiag atstNever 宽口径、atstNeverKeep 安全子集；候选互相重叠；RUNMERGE/SKIP_ATSTNEVER 待 agx 对后编码
FINDING	split 切分口径：serialFlush=m_runSerial!=m_stateSerial；geomSplit=纯 geom 种类变化（geomDiff&&!serialDiff）提前 return，不计 serialFlush 也不进 flushGroups；capFlush=512 上限；redundantBump=等价可抑制的 state bump；ignoreMask 取双方交集防关→开翻转被误合并	zhz3项目完整技术档案.md:83311,83312,83314,83315
FINDING	zpkt 实测先验（r9_g1_obs3）：win=60 pkts=1545 zero=1101 pct=71.26 image=880 runOpen=0 flush=0；win=180 pkts=35201 zero=32784 image=26081 runOpen=0 flush=0；zeroPkt 主要是图像上传包、不触发包末提交；基线 runs/帧 883–1229、runSlotsMsPerFrame 58–79	zhz3项目完整技术档案.md:83369,83429
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83467-83500	ok	B1 报告未验证项收尾 + B2 第二轮报告：scissor 编码/编译/PERSIST 审计三裁定汇总，假阳性验收口径修正与冻结状态
DOC	_diag/r9_g2_b2_round2_report.md	83473-83500	scissor 裁空 7.57%（3,016 prims/帧）批准编码 SKIP_SCISSOR=1 默认关；三条安全红线；COMPARE 假阳性陷阱否决 240s 配对，改 0/1 截图 pixdiff+skipped≤scissorEmpty；冻结待 C1 静审 G3 验收
FINDING	scanmsk 合并待定：ignoreMask 当前保守把 scanmsk 标候选（gs_frontend.cpp:892），需 B1 确认 DX11 后端/呈现不消费；确认前 RUNMERGE 首版先不合并 scanmsk 差异	zhz3项目完整技术档案.md:83468
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83501-83544	ok	B2 第二轮报告续：scissor 改动行号与编译结果（obj 6,956,204B exit=0）、PERSIST 审计裁定 6 要点、下一步 scissor 截图验收与 C1 复核安排
DOC	_diag/r9_g2_b2_round2_report.md	83501-83544	scissorVertexCount 真实顶点数；skipNote 双模式；[gs:scissorskip] 独立计数；早退在 serial flush/emplace 之前；PERSIST 先审后码：present 锁内 flush、快照方案1、SIGNAL/LABEL 不补、原生图像已 flush、RD 强制关
FINDING	验收红线：nVerts==0 返回 false 不跳；NaN/Inf 顶点用 </> 直判结果为 false（不取反）；退化 scissor 只观测；期望 skipped≤scissorEmpty，差额来自 1px 外扩与退化不跳	zhz3项目完整技术档案.md:83540,83538
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83545-83580	ok	B2 产物清单收尾 + SKIP_SCISSOR 0/1 A/B 实跑解析呈报：开关生效计数自洽、像素未见裁剪事故、FPS 噪声内、无同跑 scissorEmpty 闭环缺口
DOC	_diag/r9_g2_b2_scissor_prompt.md	83553-83580	skipped 合计 669,889（win60/120/180/240），scissor0 零行；未开 SKIPDIAG 无 scissorEmpty 数值闭环（仅子集关系结构保证）；32 对 GS-kick 截图无黑场/品红/缺块；FPS 3.975 vs 3.957 差 ~0.5% 噪声内；瓶颈 EE 模拟/upd 非 GPU draw
FINDING	证据局限：两次独立 240s 战局非确定性、墙钟截图、GS kick 不对齐动画相位；原始像素差（均值 ~38% 像素差>16）主要是运动/动画/光照，不能作逐帧等价证明；素材为标题/attract 演示战斗，无法确认玩家实机操作战斗	zhz3项目完整技术档案.md:83572,83574
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83581-83629	ok	scissor A/B 运行参数与启动行、[gs:scissorskip] 原行证据：scissor1 四窗增量 72/76435/367537/225845 合计 669889，scissor0 零行；格式不含 scissorEmpty
DOC	_diag/r9_g2_b2_scissor_prompt.md	83581-83629	两跑 240s 整树 exe 20:15:01；skipEmptyMask=0x4 为既有帧缓冲空跳过，与 scissor 几何早退两条独立路径；skipped 为窗内增量打印后清零；窗分布与标题/演示 2D 叠加 quad、scissor 外图元较多相符
FINDING	启动行参数：batch=on max=256 statEvery=10 skipEmptyMask=0x4 dynRing=0 runBatch=1 tscHz≈3.7GHz；env 本身不回显，开关生效以 scissorskip 行为为准	zhz3项目完整技术档案.md:83589,83590
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83630-83666	ok	skipped≤scissorEmpty 闭环论证：代码路径、skipNote 判定顺序与子集关系结构性保证；scissorEmpty 仅存在于 skipdiag 行，本轮两跑未开 SKIPDIAG 无数值闭环
DOC	_diag/r9_g2_b2_scissor_prompt.md	83630-83666	skipped 只在 scDisjoint=true（非退化且外扩后仍不相交）+1；scissorEmpty=scDegenerate||scDisjoint；行为模式（只开 SKIP_SCISSOR）退化 scissor 不跳过；子集关系同进程同窗恒成立，数值闭环需补跑 SKIP_SCISSOR=1+SKIPDIAG=1
FINDING	skipNote 判定链：diag=skipOn()/act=scissorSkipOn() 双关直接 false；XYOFFSET 对齐 ofx/ofy=xyoffset.ofx/ofy*1/16；kScissorMarginPx=1.0f；退化 x1<x0||y1<y0；半开矩形 [x0,x1+1) 判 disjoint；scEmpty=scDegenerate||scDisjoint	zhz3项目完整技术档案.md:83655,83656,83657,83658
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83667-83701	ok	子集差值=退化 scissor 候选数；数值缺口原因（未开 SKIPDIAG，scissorEmpty 自增被 if(diag) 门控）；6.39% 口径限制与截图对齐方法（32 配对、最近 GS-kick 配对）
DOC	_diag/r9_g2_b2_scissor_prompt.md	83667-83701	669,889/10,484,567≈6.39% 分母不含早退图元非严格跳过率；skipEmpty/fb9degen 为既有 0x4 路径与 scissor 无关不可相加；截图 1600×900 每 5s，FirstNonBlank 83s，32 对（83→240s）单调最近 GS-kick 配对
FINDING	截图指标：整帧 RGB 平均绝对差、max channel diff、diff_ratio>0/>16、平均亮度及差、黑场率(亮度<8)、16×9 网格亮度位移定位局部缺块；脚本 r9_g2_b2_scissor_pixdiff.py	zhz3项目完整技术档案.md:83699,83701
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83702-83738	ok	32 对截图聚合结果与目检：无品红/黑场跳变/局部缺块；diff16 均值 0.385、meanAbs 27.33；局限如实说明（非确定性战局、attract 素材、禁同进程 COMPARE 双开）
DOC	_diag/r9_g2_b2_scissor_prompt.md	83702-83738	diff16 mean/median 0.385/0.379（min0.136 max0.628），meanAbs 27.33，lum_delta -1.46，黑场率 0.378/0.380，网格最大位移 107.4，dGS mean 4.81；MagentaRatio 最大 0；异常扫描（黑场跳变>0.12/|亮度差|>20/diff16>0.8）零命中
FINDING	严格像素正确性条件：确定性同输入回放+同帧锁定截图，或对被跳过图元单独做不经共享后端的 CPU 参考光栅化；禁止同进程 COMPARE=1+SKIP_SCISSOR=1（ref_ 同后端会同样收不到跳过图元→0 differing bytes 假阳性）	zhz3项目完整技术档案.md:83731
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83739-83782	ok	末行 dx11 原行对比与 FPS 分析：跨跑 present/战局不同绝对值不可比；演示段 FPS 3.975 vs 3.957 噪声内；瓶颈 EE 模拟/upd；代码现状无缺陷，Q1 数值闭环补跑方案
DOC	_diag/r9_g2_b2_scissor_prompt.md	83739-83782	run0 presents280 gpuPrims10.56M run1 presents270 gpuPrims10.45M；avgBatch 1.043/1.046；runCalls 267,295/272,552；FPS 全程 4.382/4.332，kick≥255 段 3.975/3.957 差 -0.018fps(~0.5%)；Q1 方案A 零代码补跑 SKIP_SCISSOR=1+SKIPDIAG=1 同窗闭环
FINDING	瓶颈定位：EE 模拟约 1000ms/帧、draw 率约 630-650ms/s；scissor 跳过 queueDraw 阶段少量图元且 avgBatch≈1.04 run 切分频繁，不足以改变整体帧率；run1 单 present 图元反略高，不能宣称减少 GPU 负载	zhz3项目完整技术档案.md:83756,83766
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83783-83818	ok	scissor 呈报 Q1-Q4 开放项与产物清单；Q1 数值闭环两方案（A 零代码补跑/B 加 disjoint/degenerate 计数重编译），Q2 证据充分性、Q3 性能方向、Q4 场景覆盖待裁定
DOC	_diag/r9_g2_b2_scissor_prompt.md	83783-83818	跳过图元未 append，后续真实图元 serial 失配仍正常 flush（L8355-8363）；方案B 独立开关默认关纯计数、tag r9b2_g2_scissordiag exit0 再报 gate；产物含 pixdiff py/csv/json 与两跑截图
FINDING	Q2 证据链：保守几何边界+退化不跳+与既有早退相同记账/不触发额外 flush+无黑/品红/缺块弱负面目检；独立战局无法逐帧证明；独立 CPU 参考比对须不经过共享 ref_ 后端以规避 COMPARE 假阳性	zhz3项目完整技术档案.md:83787,83789
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83819-83854	ok	scissor Gate 裁定回执：SKIP_SCISSOR 阶段性结案保持默认关；Q1 方案A 搭车 G3 闭环、Q2 接受现有证据、Q3 全力编码 PERSIST_RUN、Q4 场景并入 G3 终验
DOC	_diag/r9_g2_b2_scissor_reply.md	83819-83854	裁定：C1 对 SKIP_SCISSOR 静态 PASS，留 1 项 P2（:1094-1101 哨兵 std::min(1e30f,NaN) 理论漏洞），搭车 PERSIST_RUN 编码补 1 行 isfinite；PERSIST_RUN 砍 86.7% SubmitRun 是真正大头；R9E2 跳过包末 RAII、RD 强制关、present/快照屏障、原生图像入口先 flush、[gs:persist] 计数
FINDING	C1 P2 漏洞：skipNote 顶点 bbox 哨兵 std::min(1e30f, NaN) 在 NaN 下理论不可靠；修法 if(!std::isfinite(x)||!std::isfinite(y)) return false;（保守不跳过）	zhz3项目完整技术档案.md:83829
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83855-83919	ok	B2 split/skip/zpkt 直方图解析：SPLITDIAG 三窗 180 帧边界统计、flushGroups/bumpGroups 边际直方图
DOC	`_diag/r9_g2_b2_split_hist.md`	83855-83919	runs 180,214(1001.189/帧)、runPrims 7,174,640(39,859/帧)、meanPrims 39.81、serialFlush 24,023(133.461/帧)、capFlush/geomSplit/mergeableFlush/redundantBump 全 0；flushGroups prim 20,086(83.61%) alpha 8,546(35.57%) 多标签
FINDING	mergeableFlush=0 说明无仅等价可忽略字段差异的可合并 serial flush；RUNMERGE 首版无可直接落地收益；合并上界假设每次计数 flush 都消失且不产生新边界，实际须 COMPARE=1 加改后重跑 splitdiag 确认	zhz3项目完整技术档案.md:83875,83878,83882
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83920-83956	ok	runSizeB 分布桶与 SKIPDIAG 免画候选计数：scissorEmpty/atstNever/atstNeverKeep/fullMaskNoDepth/alpha0/alpha0Safe
DOC	`_diag/r9_g2_b2_split_hist.md`	83920-83956	draws 7,174,640；scissorEmpty 542,928(7.57%,3016.267/帧)；atstNever 191,688(2.67%,1064.933/帧)；atstNeverKeep 0；fullMaskNoDepth 0；alpha0 39,523(0.55%,219.572/帧)；alpha0Safe 0；runSizeB 33-128 35.12%、2-4 25.47%
FINDING	atstNeverKeep=0：ATE=1&&ATST=0&&AFAIL=KEEP 子集为零，即 ATST=NEVER 图元的 AFAIL 均非 KEEP（写颜色或深度），不能整 prim 免画；atstNeverKeep/atstNever=0%；候选互相重叠，分母排除既有 s_gsSkipActive 早退与延迟拷贝	zhz3项目完整技术档案.md:83947,83952,83953
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83957-83991	ok	ZPKT 零追加包审计：包数/zero 包/标签分布/runOpen/flush/锁等待周期与 runSizeB 桶
DOC	`_diag/r9_g2_b2_split_hist.md`	83957-83991	pkts 88,470/zero 82,422(93.16%)/image 65,572/nloop0 1/vreg 1；runOpen/serialDiff/flush/flushPrims/outsideFlush/outsidePrims 全 0；lockWaitZeroCycles 10,880,385；zero 包 runSizeB 全 0
FINDING	runOpen=0/flush=0：zero 包到达时 m_runPrims 恒空、包末提交数为零，zeroPkt 主要是图像上传包；包末 flush 延迟收益很小，性能大头在 serial 切分与 SubmitRun 数量（PERSIST_RUN/RUNBATCH）	zhz3项目完整技术档案.md:83968,83970,83971
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	83992-84035	ok	split/skip/zpkt 三窗原始匹配行证据（splitdiag/skipdiag/zpkt 各 3 行）+ split Gate 呈报提示词开篇
DOC	`_diag/r9_g2_b2_split_hist.md`	83992-84019	三窗原始行：win120/180/240 runs 35,220/73,965/71,029，serialFlush 4,546/9,649/9,828；scissorEmpty 128,725/263,804/150,399；atstNever 36,846/77,966/76,876；zpkt zero 16,562/32,836/33,024；RA 0x7ff7459746b2 为唯一调用方
DOC	`_diag/r9_g2_b2_split_prompt.md`	84023-84035	Gate r9_g2_b2_split：240s 战斗窗实测呈报，请求裁定跨 run 合并方向与 ATST 免画范围；本轮未改源码仅解析；启动行 RUNBATCH=1/SKIP_EMPTY=4/dynRing=0
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84036-84082	ok	split 呈报结论先行：RUNMERGE/ZPKT 零候选、ATST NEVER 安全子集为零、scissor 裁空为正候选；原始日志启动窗 win60 与战斗窗 win120 原行
DOC	`_diag/r9_g2_b2_split_prompt.md`	84036-84082	建议：(A) RUNMERGE/ZPKT_DEFER 不编码避免死代码；(B) ATST NEVER 不做全跳过，先加 AFAIL×ZMSK/fbmsk 纯观测交叉直方图再定；(C) 批准 SKIP_SCISSOR=1 独立默认关开关，COMPARE=1 逐帧零差异放行；scissorEmpty 542,928(7.57%, 逐窗 8.77/8.83/5.53%)
FINDING	跨 run 合并零候选：mergeableFlush/mergeablePrims/redundantBump/capFlush/geomSplit 全 0；主导切分 prim（拓扑/插值/纹理/混合/上下文使能位，永不忽略）与 alpha（混合状态，与 prim 共现）均为活状态；TME=0/ABE=0/FGE=0 死字段写入未产生可抑制 bump	zhz3项目完整技术档案.md:84042
FINDING	ATST NEVER 全带失败侧写：atstNever 191,688(2.67%) 而 atstNeverKeep=0；AFAIL=1/2/3 写颜色或深度；真正无写子集候选 AFAIL=ZB_ONLY(2) 且 ZMSK=1 被掩，缺交叉计数无法量化；alpha0Safe/fullMaskNoDepth 同为 0	zhz3项目完整技术档案.md:84043,84049
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84083-84124	ok	win180/240 原行 + 战斗三窗 SPLITDIAG 聚合：runs/runPrims/serialFlush/mergeable 与 flushGroups 边际计数表
DOC	`_diag/r9_g2_b2_split_prompt.md`	84083-84124	三窗 180 帧：runs 180,214(1001.2/帧)、runPrims 7,174,640(39,859.1/帧)、serialFlush 24,023(133.5/帧，占 SubmitRun 13.33%)、capFlush/geomSplit/mergeableFlush/redundantBump=0；flushGroups sum 30,337>serialFlush 24,023 多标签；prim 20,086(83.61%)、alpha 8,546(35.57%)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84125-84162	ok	mergeable=0 口径自检、SKIPDIAG 候选聚合与 AFAIL 位域核对、ZPKT 三窗聚合开篇
DOC	`_diag/r9_g2_b2_split_prompt.md`	84125-84162	SKIPDIAG：draws 7,174,640；scissorEmpty 542,928(7.57%,3016.3/帧)；atstNever 191,688(2.67%,1064.9/帧)；atstNeverKeep/fullMaskNoDepth/alpha0Safe=0；alpha0 39,523(0.55%)；AFAIL 位域 bits12-13；未量化子集 AFAIL=ZB_ONLY(2)&&ZMSK=1
FINDING	TEST 重排位域：ATE=bit0、ATST=bits1-3、AREF=bits4-11、AFAIL=bits12-13、ZTE=bit16、ZTST=bits17-18；writesNoColour 提取 (test>>12)&3；atstNeverKeep=0 是真实结果：无任何 NEVER 图元用 AFAIL=KEEP；FB_ONLY(1)/RGB_ONLY(3) 恒写颜色不可免画	zhz3项目完整技术档案.md:84149,84151
FINDING	mergeable 可信度：mergeableFlush 与 redundantBump 同时为 0，说明每次状态 bump/flush 都至少有一个活字段变化；alpha 仅在双方 abe==0 时为死字段，本战斗 alpha 差异几乎都伴随 prim/混合使能变化，不满足双方都死	zhz3项目完整技术档案.md:84131,84132
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84163-84204	ok	ZPKT 聚合结论、五项裁定问题（RUNMERGE/ATST/scissor/ZPKT_DEFER/per-flush 主因）与纪律放行条件；split Gate 回执开篇
DOC	`_diag/r9_g2_b2_split_prompt.md`	84163-84192	裁定选项：RUNMERGE A1 不编码/A2 保险落地；ATST B1 加 AFAIL×ZMSK 交叉观测/B2 放弃前端免画/B3 总指挥给子集定义；scissor 仅退化+bbox 不相交、不做三角内裁；ZPKT_DEFER 确认放弃；语义改动独立开关默认关、COMPARE=1 零差异硬条件
FINDING	zero 包无提交：runOpen/flush/flushPrims/outsideFlush/outsidePrims 全 0，G1 §3.4 ZPKT_DEFER 无候选量；RA 0x7ff7459746b2 单调用方需 PDB 符号化，本轮不阻塞	zhz3项目完整技术档案.md:84166,84168
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84205-84246	ok	split Gate 裁定回执：RUNMERGE/ATST/ZPKT/共现观测放弃，scissor 批准编码；P0 金矿定位=86.7% SubmitRun 被包末 RAII 打断，指令 PERSIST_RUN 全屏障审计
DOC	`_diag/r9_g2_b2_split_reply.md`	84205-84246	裁定：A1 放弃 RUNMERGE；B2 放弃 ATST 前端免画（afail2 仅 ~200-243 图元 0.009%，afail1 真实写色）；scissor 红线三条；PERSIST_RUN 屏障：stateSerial 变化/512 上限/Present/IMAGE/原生图传/TRXDIR/FINISH/SIGNAL/Reset/RD takeover；runs/帧 1001→150-250，upd 70→15ms/帧
FINDING	P0 金矿量化：runs 180,214(1001/帧)，serialFlush 24,023(133.5/帧,13.3%)，capFlush/geomSplit=0；剩余 86.7%(156,191 次,~867/帧) SubmitRun 被 processGIFPacket 末尾 RAII ~RunFlush() 强行打断，即便下包 GS 状态完全相同；收益估算 runs/帧 1001→150-250(4-6×)，HW_RT M2 Draw 数同步砍 4-6×	zhz3项目完整技术档案.md:84224,84225,84226
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84247-84293	ok	B3 VU1 G2a 裁定请求：regOnlyKick/emptyKick 微优化静态追踪与方案评估；G1 obs3 末窗 hist 数据与 pc=0008/regOnlyKick 静态链路开篇
DOC	`_diag/r9_g2_b3_g2a_prompt.md`	84247-84293	建议方案 A 不做 EMPTYKICK_FAST 开关零代码改动：NLOOP=0 kick 无空图元装配可省；跳 tag 会丢 PRE=1 PRIM 写/EOP 包边界 flush/Path1 fence 顺序；regOnlyKick 前提按当前代码不成立（TEX0/ALPHA/TEST/CLAMP 写在 nloop 循环内）；方案 B 观测增强待批
FINDING	G1 末窗 hist：ok=65,664 idle=22,089(33.6%) kicks=61,341 emptyKick=15,696(25.58%) imageKick=0 regOnlyKick=15,696 prims=552,405 prims/kick=9.00；emptyKickPc 全 0008=15,696；handlers 1EE0=29,904/0C80=59,709/0000=61,683；口径：emptyKick=kick 数、idle=run 数不可相减	zhz3项目完整技术档案.md:84278,84281,84286
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84294-84337	ok	vu1_func.inc 入口/指令流静态链路与 kick() NLOOP=0 处理：tag 解析/分类/越界校验/拷贝入列，无早退无顶点装配
DOC	`_diag/r9_g2_b3_g2a_prompt.md`	84294-84337	kick() L2613：nloop=tagLo&0x7FFF、format=(tagLo>>58)&3、nreg=(tagLo>>60)&15(0→16)、EOP=(tagLo>>15)&1；NLOOP=0 tagBytes=16；gif.resize+逐 16B memcpy 入列+kicks.emplace_back；kicks 61,341 中 XGKICK 微指令 0050+0088=27,252，其余 C++ handler 直接调 kick
FINDING	源码不可静态枚举：0008 入口 VU 微码本体是游戏加载到 VU 内存的二进制，不在仓库；源码只能给解释器分派与同窗口 handler 计数，逐指令还原需运行时 dump VU 内存（本轮禁跑游戏）	zhz3项目完整技术档案.md:84310
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84338-84377	ok	lean 路径/hist 分类定义、提交路径 VU1→Path1→内存层、GS 侧 NLOOP=0 寄存器写入追踪开篇
DOC	`_diag/r9_g2_b3_g2a_prompt.md`	84338-84377	regOnlyKick 字面=本 kick 内 PACKED/REGLIST NLOOP 之和 0 且无 IMAGE tag，非携带 TEX/ABE/CLAMP 写；非连续逐 kick 回退只跳 second=0，16B 零 NLOOP tag 不被跳过；path1PacketBatchable 重解析 nloop=0 payload 0；ps2_vif1_fence 防 EE 线程 overtaking VIF1 PATH1/2
FINDING	GS 侧 pre 位：pre=((tagLo>>46)&1)!=0；NLOOP=0 时 TEX0/ALPHA/TEST/CLAMP 等寄存器数据写全部在 nloop 循环内，唯一可能状态写是 PRE=1 的 PRIM；G1 hist 未记 PRE 位/tag 数/REGS 地址，无法证明实测 15,696 kick 的 PRE=0	zhz3项目完整技术档案.md:84377,84267
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84378-84420	ok	PRE 写副作用、红牌前提更正（regOnlyKick 不等于携带寄存器写）与可省开销逐行分析
DOC	`_diag/r9_g2_b3_g2a_prompt.md`	84378-84420	PRE=1 唯一无条件状态写：writeRegisterUnlocked(GS_REG_PRIM,(tagLo>>47)&0x7FF)，置 m_stateDirty、复位 m_vtxCount/m_vtxIndex；PACKED/REGLIST 数据循环 nloop=0 不执行；算术下限 15,696×16=251,136B/窗口；VU 侧无可跳过装配，GS 侧 nloop=0 本不装配
FINDING	跳 16B 提交的不等价后果：丢 PRE=1 PRIM 写、丢 EOP/包边界改变 SubmitRun 批次切分与连续区间 expect 判定、改变 Path1 fence/arbiter 顺序、影响 scene 解析/M8 watch/capture；违反红牌严禁跳过寄存器写	zhz3项目完整技术档案.md:84417,84418,84419,84420
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84421-84462	ok	方案选项 A/B/C 与三条裁定问题；B3 G2a 回执开篇
DOC	`_diag/r9_g2_b3_g2a_prompt.md`	84421-84455	A 推荐不做 EMPTYKICK_FAST 零改动；B 可选观测增强 preAny(bit46)/tagCount/regsMask 并集位图/eop，默认关不改提交字节；C 若坚持开关须运行时证明 PRE=0+COMPARE 零差异+配对 A/B 性能+确认边界语义变更；唯一理论优化=缓存全零 loop 判定跳过二次解析，无 A/B 数据不落地
FINDING	方案 B 编译链：批准后改 vu1_func.inc 默认关，脚本 _diag/r8b3_compile_tu.ps1 编译 ps2_vu1_core.cpp（tag r9g2_b3_v1），记录 exit/obj/log/警告，gate r9_g2_b3_compile 报编译证据	zhz3项目完整技术档案.md:84440
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84463-84498	ok	B3 G2a 裁定回执：方案 A 批准零改动、方案 B 否决、方案 C 不选；采纳 regOnlyKick 源码纠偏；PRE 位勘误备忘
DOC	`_diag/r9_g2_b3_g2a_reply.md`	84463-84495	裁定：A 对；regOnlyKick=NLOOP=0&&imageTags=0；15,696×16B≈251KB/窗拷贝耗时可忽略，跳过破坏等价与边界属负 ROI；B 否决（第一矛盾 B1 W1 HW_RT M2/W2 环形上传）；C 严禁破坏包边界；B3 待命，VU1 ~25-31ms/帧 升主瓶颈后接手 LAZY_UNDO
FINDING	勘误：PRE 位于 tagLo bit46（gs_frontend.cpp:5821 (tagLo>>46)&1，L2645 已读到），非 tagHi bit46；方案 B 描述有误，未来扩展注意修正	zhz3项目完整技术档案.md:84480
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84499-84542	ok	B3 第一轮报告：G2a 裁定 A 批准/B 否决/C 不选；零源码零编译；源码纠偏采纳；G1 末窗 hist 原行与口径
DOC	`_diag/r9_g2_b3_report.md`	84499-84542	TL;DR：regOnlyKick=NLOOP 总和 0 且无 IMAGE；VU1 侧无可跳过装配；跳 tag 破坏 PRE PRIM/EOP flush 边界/Path1 fence/scene watch capture；PRE 在 tagLo bit46；B3 待命待 VU1 25-31ms/帧 升主瓶颈后接手 LAZY_UNDO
FINDING	零改动证据：vu1_func.inc mtime 停在 G1 2026-12-17 16:13:27，grep EMPTYKICK_FAST/emptyDetail/preAny 0 命中；git status 中 M 为 G1 及更早既有未提交改动非本轮；vfunc taken=1,714,560 fallback=0	zhz3项目完整技术档案.md:84519,84537
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84543-84584	ok	B3 报告静态链路复述：入口/指令流 XGKICK 分派、kick() tag 解析与拷贝入列（同 g2a prompt 行号证据）
DOC	`_diag/r9_g2_b3_report.md`	84543-84584	kicks 61,341 中 XGKICK 微指令 0050+0088=27,252，其余 C++ handler 直接调 kick；nloop=0 tagBytes=16；越界返回 s_fbPc=0xF011；EOP=(tagLo>>15)&1；GIF 拷贝逐 16B memcpy 入列
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84585-84625	ok	B3 报告提交路径与 GS 侧开篇复述：Path1 连续区间扫描/batched 重解析/内存层 fence arbiter/GS 包边界
DOC	`_diag/r9_g2_b3_report.md`	84585-84625	非连续回退只跳 second=0，16B 零 NLOOP tag second=16 不被跳过；t_path1BatchOn 默认 false；path1PacketBatchable nloop=0 payload 0；ps2_vif1_fence 防 EE 线程 overtaking VIF1 PATH1/2；GS 包 RAII RunFlush 析构 flushPendingDraws
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84626-84667	ok	B3 报告 GS 侧写什么、红牌前提更正与可省操作评估复述（结论同 g2a prompt）
DOC	`_diag/r9_g2_b3_report.md`	84626-84667	PRE=1 写 GS_REG_PRIM (tagLo>>47)&0x7FF 置脏复位顶点计数；PACKED/REGLIST 循环 nloop=0 不执行；算术下限 251,136B/窗；跳 16B 丢 PRIM/EOP 边界/fence 顺序/scene watch capture；缓存全零判定二次解析无 A/B 数据不落地
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84668-84709	ok	B3 报告裁定回执摘录、改动/编译/未闭环局限：零改动零编译；PRE/REGS 未实测；窗口时长未知；VU 微码未还原；LAZY_UNDO 列后续阶段
DOC	`_diag/r9_g2_b3_report.md`	84668-84702	回执 GATE_SEND_OK attempt=1 exit=0 bytes=2385；方案 A 对/B 否决/C 不选；vu1_func.inc mtime 2026-12-17 16:13:27 grep 0 命中；未闭环：15,696 kick 中 PRE=1 比例/tag 数/REGS 集合未知，GS 侧跳过空包须先补观测；251KB 为字节下限非 CPU 时间
FINDING	职责边界：B3 不越界改 gs_frontend.cpp；若 B2 SKIP_EMPTY 要在 GS 侧跳过空包，必须由 B2 在自有文件内加埋点或先补 PRE/REGS 观测；B3 仅维护 vu1_func.inc	zhz3项目完整技术档案.md:84698,84701
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84710-84753	ok	B4 呈报：G1.5 搭车 r9_g2_g15 240s 实跑 STALL_DIAG_FIX 证据、运行元数据/env 核实与 §3.4 九项计数
DOC	`_diag/r9_g2_b4_g15_prompt.md`	84710-84753	ExitCode=-1 为 capture_game.ps1 到点杀进程非崩溃（crash/fatal/exception/abort/assert/0xC0000005/access violation 0 匹配）；九项计数：transition 0/Same scene 0/suppressed 1/cur=0 0/cur=非0 0；stall:lib/timer/gs/intc 各 18 条（~180s 每 10s 一组）；env 注入 9 项 RUNBATCH/SKIP_EMPTY=4/HW_RT_SURVEY/SURVEY_EVERY=60/UPD_DIAG/SPLITDIAG/SKIPDIAG/ZPKT
FINDING	bh 探针默认关：probe_ae.cpp:4007 提前 return，FIX 抑制分支跳过 onBlStallDiag 零行为差异；本次实跑 bh init enabled=0、bh tick n=1 enabled=0 同样成立	zhz3项目完整技术档案.md:84727
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84754-84795	ok	FPS 稳态区间、A 组判定通过（5 条判据）、B 组 active 分支未触达不能判通过；Q1-Q4 裁定请示与纪律声明开篇
DOC	`_diag/r9_g2_b4_g15_prompt.md`	84754-84792	FPS 180 样本 min3/max21/median4/avg4.37，175/180 ≤6；A 组通过：无重复 cur=0 误报、stall 四类各 18 条 10s 节奏、无崩溃签名、FIX=1 核实；B 组 active 全程未触达（transition=0 cur/vtable 恒 0），不得宣称玩法验证完成；Q2 B 组搭车 G3 战斗实跑或独立补跑 240s；Q3 保持默认关 ps2_runtime.cpp:10929 未改
FINDING	场景覆盖局限：本次 G1.5 窗口 prims=0 pixels=0、日志 debug/hk/static 资源读取，疑似停留标题/启动菜单未进可操作关卡；属 B1 G1.5 SURVEY 覆盖问题，B4 不越界评价；active 分支须真实关卡同场景停留≥15s+切换 1 次场景验证	zhz3项目完整技术档案.md:84775,84780
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84796-84838	ok	B4 纪律声明 + g15 裁定回执：A 组正式 PASS 闭环；B 组坚持搭车 G3 否决无人操作空跑；默认关；B 组回填判据确认
DOC	`_diag/r9_g2_b4_g15_reply.md`	84796-84831	Q1 A 组闭环（suppressed=1/Same scene=0/四类转储各 18/ExitCode=-1 正常/0 崩溃），不再补菜单标题窗；Q2 首选搭车 G3 真实关卡实跑追加 FIX=1 复用 G3 基线 C 组对照；不批准无输入自动化空跑；Q3 保持默认关零改动不重构；Q4 B 组回填 9 项计数+fps 稳态+退出码，未进关如实记 active 未触达等 G3
FINDING	独立空跑前提：仅当人工确认能进关操作（进入关卡→停留≥15s→切 1 次场景）才准排独立 180-240s 跑，最小 JSON 不必强绑渲染开关；无人操作重复停菜单属浪费机时	zhz3项目完整技术档案.md:84819
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84839-84881	ok	B4 G2a 静态复核：可写边界、G1 裁定原文、默认值确认（默认关）与误报根因链时间戳/钩子/cur-vtable 初值追踪
DOC	`_diag/r9_g2_b4_g2a_prompt.md`	84839-84881	s_stallDiagFix=getenv(PS2X_STALL_DIAG_FIX) 仅首字符 1 才开；全仓 3 处引用（注释/getenv/日志文本）无渲染调度内存路径读取；启动脚本不默认注入；误报根因：g_lastSceneTransitionTime 初值=进程启动，钩子 0x15A488 唯一更新点，cur/vtable 初值 0 全文件仅 :4090-4091 两处 store
FINDING	钩子未武装时 cur/vtable 恒 0 无复位清零路径；时间戳初值与钩子更新脱节，导致未武装态首个 ≥10s 门把进程启动以来时长误判为同场景停留；FIX 抑制分支在 probe inactive(cur=0/vtable=0) 时跳过 onBlStallDiag	zhz3项目完整技术档案.md:84879,84880,84881
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84882-84923	ok	停留秒数/10s 门/cur-vtable 读取/误报日志行号；FIX=1 分支行为、半更新边界、原始转储与 onBlStuckSec 不受影响、日志判读注意
DOC	`_diag/r9_g2_b4_g2a_prompt.md`	84882-84921	stallProbeInactive=(cur==0&&vtable==0)；FIX=1 未武装片段首个 10s 门 1 条 suppressed 后不重复；武装(cur/vtable 非 0)走 else 复位 s_stallInactiveNoted 正常输出 Same scene 并调 onBlStallDiag；半更新(一 0 一非 0)保守走基线；stall:lib/timer/gs/intc 原始转储在 if/else 外按 10s 节奏；onBlStuckSec 独立
FINDING	日志判读陷阱：suppressed 行仍以 [stall:diag] 开头，grep -c [stall:diag] 不归零；必须分别统计字面量 Same scene for 与 suppressed false same-scene；FIX 开/关原始转储与 onBlStuckSec 行为不变	zhz3项目完整技术档案.md:84918,84919,84921
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	84834-85059	ok	B4 G2a 静态复核 + 玩法验证实跑请求 + 代码动作请示：默认关证据/误报根因链/FIX 分支行为/A/B/C 组判据/Q1-Q2 请示
DOC	`_diag/r9_g2_b4_g2a_prompt.md`	84834-85059	开关 ps2_runtime.cpp:10927 static const bool 唯一读取点 :10933；FIX 跳过仅 1 条日志+onBlStallDiag 调用（bh 默认关 :4007 即返回，零行为差异）；A 组 60s 冒烟/B 组 ≥10min 玩法/C 组默认对照；Q2 三选一：(a) 不改默认关 (b) 行为保持重构移调用 (c) 翻默认开（不建议）；PS2X_DMA_AUDIT 默认关只读
FINDING	onBlStallDiag 内部：setScheduler 一次性 latch 幂等、s_cachedRdram 空才缓存、:4010 无条件 return 之后为死代码；跳过该调用只省略两个幂等一次性缓存写入，无状态机/计时/客户机内存/渲染副作用	zhz3项目完整技术档案.md:84947
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	85060-85108	ok	G2a 裁定回执：A 组强制搭车 G1.5、B 组否决 600s 独占改 180-240s 搭车 G3、C 组否决；Q2 选 (a) 不改源码默认关；9 项判据通过增补 fps 区间+退出码
DOC	`_diag/r9_g2_b4_g2a_reply.md`	85060-85105	A 组不单起进程搭 B1 G1.5 SURVEY 追加 FIX=1；B 组操作路径：进真实关卡触发 transition 使 cur/vtable 非 0→同场景停留≥15s→切 1 次场景；不选 (b) 理论洁癖重构；严禁 (c) 无 active 证据翻默认；DMA_AUDIT 只读；未进关如实记 active 未触达
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	85109-85342	ok	B4 第一轮报告：静态复核 PASS、G2a 裁定摘录、误报根因链/FIX 分支/无运行时语义改动证据、A/B/C 组实跑判据、G1.5 搭车回填实测计数
DOC	`_diag/r9_g2_b4_report.md`	85109-85340	源码改动 0 行零编译；G2a Q1 A 组搭车 G1.5/B 组 180-240s 搭 G3/C 组否决；Q2 (a) 不改默认关；G1.5 实测：transition 0/Same scene 0/suppressed 1/四类转储各 18；FPS 180 样本 min3 max21 median4 avg4.37；A 组正式闭环待 G3 active 终审
FINDING	ps2_memory.cpp PS2X_DMA_AUDIT 默认关只读（:696-703）；G1 单 TU 编译产物 r7_r9b4_v1.obj 5,224,036B、log 16B 无 error/warning；后续翻默认或重构仅改 ps2_runtime.cpp 边界内	zhz3项目完整技术档案.md:85284,85301
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	85343-85428	ok	B5 compare2 实测裁定请求：解耦代码层成立但比较器 stride 缺陷+ref 传输/CLUT 缺口；f12 双帧像素分析与归因、B1 四项改动点
DOC	`_diag/r9_g2_b5_compare2_prompt.md`	85343-85426	解耦首帧 refPrims=31/gpuPrims=31 无重复喂入乱序；缓冲固定 640 行步长而 detail 扫描用 W=512 致 y>0 错位（f12 正确 130,261/917,504=14.20%，错位 94,317=10.28%）；ref_ 仅收 Submit/Reset/Init/Present，未收 LoadClut/BeginTransfer/UploadImage/Flush；B1 改动：stride 字段/meta stride、ref 传输转发、逐帧 gpuPrims 计数、晚期帧落盘
FINDING	参考侧不完整结论：主机→GS 传输与 CLUT 只更新 DX 自己 cpu_ 镜像，独立 ref_ 不更新；启动加载条/标题纹理经传输/CLUT 进 VRAM 时 ref_ 全黑，造成系统性 GPU 有 CPU 无；当前 COMPARE 对传输/CLUT 驱动画面不是完整黄金参考，差异不能判 GPU 回归或固有语义差	zhz3项目完整技术档案.md:85362,85394
FINDING	末周期记账：runPrims=1,517,151、gpuPrims=1,513,153，差约 3,998 与 skipEmpty=4,070 量级一致（被跳过/未上 GPU 图元计入 runPrims 属预期，无 fallback）；runCalls=37,358	zhz3项目完整技术档案.md:85378
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	85429-85467	ok	G2c 裁定回执：PASS 揪出 ref_ 传输/CLUT 转发缺失与 640 步长错位两根因；Q1 四项转 B1、Q2 停跑旧对照冻结默认、Q3 修复后 120s 复验、Q4 Q5 独立建档、Q5 扩展矩阵脚本
DOC	`_diag/r9_g2_b5_compare2_reply.md`	85429-85465	Q1 四项 ~20 行微补丁：stride 640+meta stride、LoadClut/BeginTransfer/UploadImage/Flush 同 m_ 锁内转发 ref_、per-frame gpuPrims/skipEmpty 增量、首个 >40% 帧落盘封顶；保单写者边界不跨改 gs_cpu_backend.cpp；修复后先 120s COMPARE 复验再定 G3；B5 立即扩展 r9_ab_matrix.ps1/r9_parse_summary.ps1 支持 RING/PERSIST_RUN/SKIP_SCISSOR
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	85468-85658	ok	B5 r9_g2_compare 实测 63 帧差异裁定请求：不能判 SKIP 零回归；早期基线差异与标题段放大、skip 旁证、方案 A/B/C 对照实验与 RUNBATCH 截图 A/B
DOC	`_diag/r9_g2_b5_compare_prompt.md`	85468-85656	63 差异帧 min5766/median598331/max650314/sum32,527,459；skipEmpty=6865=fb9degen=6865 全退化三角形；首差异 L419 早于 skip 激活 L790(skip=0)；COMPARE 下 runCalls=0 runPrims=0 强制逐图元；方案 A SKIP=0 对照 240s(必要 300s)、方案 B 帧号+双帧转储+refPrims、方案 C 战斗覆盖；RUNBATCH A/B 不带 COMPARE
FINDING	cpuPrims_ 是 GPU 绘制失败回退 cpuDraw() 计数（非 CPU 参考后端 ref_ 图元数）；ref_ 在 submitOneLocked L2194-2195 无条件 Submit；cpuPrims=0 仅表示无 GPU 回退，不能证明参考后端没收到图元	zhz3项目完整技术档案.md:85534
FINDING	比较口径弱点：遍历整个 640×512 缓冲而显示区 512×448，非显示行/列差异被计入；pullGpu 只复制 gpuColor_/gpuZ_ 标记页，标记遗漏/Map 未完成会致 CPU 显示帧旧数据/零值（critic_report L226 中风险，未确认未排除）	zhz3项目完整技术档案.md:85546,85547
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	85659-85698	ok	G2b 裁定回执：COMPARE 未通过冻结默认翻转；暂缓 SKIP=0 旧路径对照；Q2 授权 B1 升级 compareFrames；战斗场景延后 G3；RUNBATCH A/B 暂缓；标题破损独立建档
DOC	`_diag/r9_g2_b5_compare_reply.md`	85659-85696	Q6 冻结 capture/bat/backend 默认翻转，压测靠 -ExtraEnvJson 显式注入；Q1 暂缓等 B1 方案 B 后短窗 60-120s 精准对比；Q2 仅比显示区 width*height*4、帧序号+首帧 refPrims、首差异帧+首个 >10% 帧双帧落盘；Q3 战斗 COMPARE 硬门禁延后 G3；Q4 RUNBATCH 默认 false 待解耦后一次验 RUNBATCH+HW_RT M2；Q5 优先怀疑 pullGpu 脏页标记或 UAV 光栅
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	85699-85956	ok	B5 G2a 裁定请求：COMPARE 行为源码核实、RUNBATCH 口径修正（COMPARE=1 强制逐图元回退）、配置漂移/存量证据、过检后精确改动点与裁定问题
DOC	`_diag/r9_g2_b5_g2a_prompt.md`	85699-85954	submitOneLocked L2194-2195 先 ref_->Submit(batch) 收全部图元（含被跳过零像素图元）作对照基准；needPerPrim=ref_!=nullptr||!dxReady||RD takeover，COMPARE 下 L2262 强制逐图元、run 快路径不执行；skipEmptyMask 4=0x4=bit2 只选第 3 fill-fail 分支，全开应传 1/15；改动点：capture 基线加 RUNBATCH=1/SKIP=4、bat 同步、backend 默认 skipEmptyMask_=4u/runBatch_=true（L1995/L2008/L4032/L4034）
FINDING	COMPARE 日志口径：无阈值无像素坐标无帧号，1 字节差异也打印；bad 为 RGBA 字节数，差异像素≈bad/4；周期行每 300 被比较帧一次，3-5FPS 60s 约 180-300 present 周期行可能不出现不能据此判失败；退出不打最终计数	zhz3项目完整技术档案.md:85747,85748,85762
FINDING	脚本/bat 基线漂移：capture_game.ps1 $baselineEnv 无 RUNBATCH/SKIP_EMPTY/COMPARE；启动游戏_DX11.bat 仅 cmp 参数设 COMPARE；代码默认 skipEmptyMask_=0u、runBatch_=false；obs3 两开关来自 ExtraEnv 注入非默认；r8 从未实跑 COMPARE 无历史基线	zhz3项目完整技术档案.md:85807,85808,85809,85826
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	85957-86015	ok	G2a 裁定回执：方案 A 闭环 SKIP+legacy、RUNBATCH 非 COMPARE 截图 A/B；追加 B1 解耦指令防 M2 被绕开；60s 冒烟+必要 180-240s 战斗；改动点与放行顺序；矩阵排期
DOC	`_diag/r9_g2_b5_g2a_reply.md`	85957-86013	Q1：COMPARE 仅闭环 SKIP_EMPTY=4+legacy；RUNBATCH 用不带 COMPARE 同场景 1 vs 0 截图+r9_pixdiff 闭环；L2262 needPerPrim 会一并绕开 HW_RT M2 致 M2 无法 COMPARE 验收，B1 须将 ref_ 逐图元喂入与 GPU 快路径解耦；Q2 先 60s 探雷未进战补 battle；Q3 过检后 B5 改 capture/bat 不写 COMPARE 常驻，B1 翻 backend 默认；Q4 矩阵禁 M2 落地前空跑 hwrt 档
FINDING	防坑架构指令：needPerPrim=(ref_!=nullptr)||!dxReady||RD takeover 不仅绕开 RUNBATCH，未来也绕开 HW_RT M2；解耦后 ref_ 独立收图元、GPU 照走 RUNBATCH/HW_RT 快路径、Present 照常 compareFrames——这是 M2 可被 COMPARE 验收的前提	zhz3项目完整技术档案.md:85980
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	86016-86272	ok	B5 第一轮报告：G2a 裁定摘录+源码核实结论+实跑请求；G2b 追加 63 帧基线差异实测与裁定；G2c compare2 解耦验证/双帧分析/Q5 矩阵脚本扩展落地
DOC	`_diag/r9_g2_b5_report.md`	86016-86270	G2b：63 差异帧 median598331/44-50% 缓冲，冻结默认翻转；候选根因 pullGpu 脏页或 DX 光栅/混合。G2c：首帧 refPrims=31=gpuPrims=31 解耦恰好一次；f12 正确 130,261/917,504=14.20% 错位 94,317=10.28%；两大根因 stride bug(640 vs 512)+ref 缺 LoadClut/BeginTransfer/UploadImage/Flush 转发；Q5 解析器/矩阵扩 RING/PERSIST/SCISSOR/CMP_DETAIL，自检 18 断言 PASS
FINDING	compare2 落盘素材：cmp_f12_firstdiff_{cpu,gpu}.rgba、cmp_f12_big10_{cpu,gpu}.rgba 各 1,310,720B，.meta 116/120B；CPU 帧全黑 ref 侧未收加载条/CLUT/传输，GPU 帧有深蓝加载条；f12 130,261B/43,423 像素差(18.93%)，alpha 差 0，MAE R1.46/G1.49/B5.76	zhz3项目完整技术档案.md:86231,86235,86236
FINDING	矩阵 persist 档 GATED：全树对 PS2X_GS_PERSIST_RUN/[gs:persist]/persistRun 0 命中，当前 build env 被忽略，B2 编码+compile gate 通过且出现 [gs:persist] 前禁止下性能结论；cmpdetail 诊断专用不得用于性能口径；ringActive 需 runBatch	zhz3项目完整技术档案.md:86263,86262,86260
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	86273-86377	ok	RING 矩阵解析请求（已作废·副总控官纠偏令：从未发 agx，结论一律不得引用；仅过程留痕）
DOC	`_diag/r9_g2_b5_ring_prompt.md`	86273-86375	【已作废】r2/r3/r2b/r3b 启动即死 0xC000013A/0xC0000006，矩阵仅 b1/r1 一对有效，RING=1 启动崩列 P0；正文：r1 upd/present 中位 18.49ms 0/21 段≤15 未达标，runSlots 40-47×、累计 upd 70.69→15.19ms(4.65×)，ringAllocFail=0、midFrameDiscard=5/251,180(0.002%)，ringBytesUsed 2.96GiB 约 95 次回绕；全程标题未进战斗；裁定 Q1-Q5 后作废
FINDING	作废纠偏令：r9_g2_ring_analyze.ps1 与 r9_g2_ring_*.csv/.out.txt 仅过程留痕，不得作为结论依据或据此排矩阵/调 agx；RING=1 启动崩列 P0 由 B1 主查	zhz3项目完整技术档案.md:86277
FINDING	回绕安全源码语义：ringAllocFail=0 硬失败(单 run 连新环放不下 L4300-4303)；ringLegacyDiscard=0 旧缓冲回退丢弃(L4069)；ringMidFrameDiscard 累计不重置(L4494/L5733-5740)，帧中溢出且非新帧 DISCARD rename 保留已提交 draw、当前 run 新环重试，非丢弃已提交绘制	zhz3项目完整技术档案.md:86354,86355
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	86378-86432	ok	C1 红队 G2 第一轮：G1.5 新白名单预审，谓词层静态核对 11 项 PASS，验收仍待审（缺编译 exit 原行/改后 SURVEY 日志/变更报告/直方图求和解释）
DOC	`_diag/r9_g2_c1_g15_prompt.md`	86378-86429	11 项静态 PASS：COLCLAMP/FGE 放行、ABE kind1 不含 kind2、ATST=ALWAYS 无视 AFAIL、z32hi==0、无 texFb/texZ 重叠、DATE 禁止、w0_m1 复刻不动、swTotal=swLabel+swFbp+swFrame、开关默认关、仅观测区不碰渲染语义；待补 F1 行头 note 过时/B5 新口径、F2 旧日志 atst 求和多 10,080、F3 缺 exit=0、F4 无阈值运行数据、F5 变更报告；R9-2 全文件 0 命中仍每批 WRITE_DISCARD dynamicRing 关
FINDING	F2 数据完整性异常：改前 obs3 win=3 prims=2,715,585，atst0..7 求和=2,725,665 恰多 10,080(=atst7)，abe/kind/ate/afail 直方图均精确等于 prims；G1.5 重跑必须 Σatst=prims 且各直方图求和=prims	zhz3项目完整技术档案.md:86411
FINDING	R9-2 预声明门槛：容量须大于 GPU 在途字节、回绕同步(fence/帧边界 DISCARD)、每帧至多一次 DISCARD、回绕后 StartInstanceLocation/slotCb 基址正确、失败回退不画错槽、默认关+COMPARE	zhz3项目完整技术档案.md:86420
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	86433-86477	ok	G1.5 预审裁定回执：维持 w2_alpha 不增 w4、swAvg 代理筛选 G3 终裁、F2 重跑后求和校验、预审 PASS 终裁待实跑
DOC	`_diag/r9_g2_c1_g15_reply.md`	86433-86475	Q1 维持 g15a w2_alpha，F1 note 不阻塞 60s 实跑纳入 B1 下次顺手改；Q2 批准 swAvg 作 G1.5 快速筛选代理，G3 以 resolveHwRt 实测计数终裁，M2 编码须补窗口计数；Q3 F2 占比 0.37% 不阻塞，重跑仍 Σatst!=prims 列 B1 G2a 必查 P2；Q4 预审 PASS 待 60s 日志；同步：g15a exit=0 已放行整树构建跑 60s SURVEY(搭车 STALL_DIAG_FIX=1)，B3 方案 A 零改动、B4 零改动，R9-2 6 条预声明正式采纳为硬门禁
FINDING	全局状态同步：B3 裁定方案 A 本轮零源码改动不做 EMPTYKICK_FAST；B4 本轮零源码改动；R9-2 环形上传 6 条预声明（容量>在途、回绕同步、每帧至多 1 DISCARD、回绕槽位基址正确、失败安全回退、默认关+COMPARE 解耦）作为 B1 R9-2 G2c 硬门禁	zhz3项目完整技术档案.md:86464,86465
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	86478-86535	ok	C1 G1.5 实跑终审：覆盖率 PASS(96.717%)，resolve 字面未过条件放行待 G3，F2 复现根因未定位，COMPARE 证据不足不代下结论
DOC	`_diag/r9_g2_c1_g15b_prompt.md`	86478-86532	覆盖率：w2_alpha 三窗 96.88/96.80/96.54% 合并 96.717%≥85%；resolve swAvg win1=10.95/win2=20.73/win3=21.92 合并 17.87 超 15，“单向≈10”是 swLabel/2 估计无方向埋点；F2 三窗 Σatst−prims 恰=atst7(5208/10248/9996)，源码仅 :4733 单次自增根因未定位；新 M2 规则缺 (ate1,atst0,afail1) 联合计数；COMPARE 63 差异帧 min5766/max650314/均值516309(39.4%)，无帧号/参考端有效性未证；R9-2 win2 runs=73868 bytesPerFrame=15,939,909 runSlots=80.847ms slotCbHits=2586
FINDING	F2 根因定位：Desktop 与 Doubao 源码哈希一致 440BC64C…，仅 ps2_dx11_gs_backend.cpp:4733 单次 ++svAtst_[f.atst]，打印 :5037-5056、清零 :5200，静态未见第二写入点；G2a 须定位写入点/排除数组重叠或字段提取问题，加窗口末 Σatst==prims 断言与 atst7 专项计数	zhz3项目完整技术档案.md:86507,86508
FINDING	新 M2 规则证据缺口：(ate==1 && atst==NEVER && afail==FB_ONLY)→DepthWriteMask=ZERO；win2 atst0=78,332 含 ate=0，78332/90898=86.18% 仅上界近似，缺联合计数；实现须写色不 discard、保留深度测试、仅关深度写，其余 FB_ONLY/ZB_ONLY 保持 UAV 回退，COMPARE 零差异为前提	zhz3项目完整技术档案.md:86513
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	86536-86576	ok	G1.5 终审裁定回执：三处严谨限定全票采纳；Q1 建档口径；Q2 步骤1修F2/F1+Σatst校验、步骤2埋双向计数；Q3 步骤1闭环基线为 M2 G3 硬前提；Q4 两步顺序严格维持
DOC	`_diag/r9_g2_c1_g15b_reply.md`	86536-86574	Q1 建档：覆盖率 PASS 96.72%/resolve 条件放行(G3 前禁称≤15 已验证)/F2 与 COMPARE 为 G2a-G3 拦截项；Q2 步骤1(R9-2)修 F2/F1 加 Σatst==prims 校验，步骤2(M2)埋 HW→UAV/UAV→HW 双向计数+触发原因+统计 (ate1,atst0,afail1) 命中，不单独插纯 survey；Q3 步骤1落地方案B(仅比显示区+帧号+refPrims+双帧落盘)+解耦 L2262，B5+C1 定性 50% 差异后 M2 才可 G3 验收；Q4 先步骤1单 TU 编译/C1 静审/实跑验 upd，后步骤2
FINDING	F2 关键线索：三窗 atst0+atst1+atst6 已精确等于 prims(win2: 78332+2881571+29036=2,988,939)，而 atst7=10,248 与同窗 section=alpha 的 csel1=10,248 完全相等；极大概率是 :5037-5056 打印参错位或 svAtst_ 数组大小/越界别名	zhz3项目完整技术档案.md:86557

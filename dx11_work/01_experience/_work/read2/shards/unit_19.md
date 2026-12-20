START	unit_19	2026-12-20 18:31:13
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	72623-72894	ok	r8_b2 GS前端图元真伪审计报告：PS2X_GS_AUDIT 开关、7处埋点、gsq2 draws口径与CPU/DX11后端计数对照
DOC	_diag/r8_b2_gs_audit_report.md	72623-72892	tgs_frontend.cpp GS负载真伪审计：审计开关默认关、7埋点、dup/off640/zeroTri/wind/passTop3统计口径
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	72895-73248	ok	r8_b3 VU1引擎审计：entryPc/handler直方图、AVX2标量裁剪一致性测试0差异、LAZY_UNDO骨架、实测idle 33.3%
DOC	_diag/r8_b3_vu1_report.md	72895-73246	vu1_func.inc VU1审计：PS2X_VU1_AUDIT默认关、裁剪/归一化独立测试TOTAL_DIFF=0、99%重复率为窗口饱和伪影
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	73249-73636	ok	r8_b4 EE/DMA/Stall审计：4隐藏入口命中计数、VIF1标签链无重复消费证明、COP1回退核查、stall误报修复
DOC	_diag/r8_b4_dma_report.md	73249-73634	DMA/Stall审计：PS2X_VIF1_AUDIT/STALL_DIAG_FIX默认关；VIF1实测5.71MB/s、CALL/RET配平open=0；4个FPU桩入口本轮未命中
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	73637-74277	ok	r8_b5 自动化矩阵与日志解析：capture_game.ps1加固、r8_ab_matrix 10标签串行矩阵、r8_parse_summary 24项基线断言全PASS、PS5.1兼容修复
DOC	_diag/r8_b5_report.md	73637-74275	脚本/解析层：10个A/B tag env注入与残留清理；r7b基线gpuPrims=8326506、avgBatch=1.044、ft p99=536.1；DX11开关getenv位置清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	74278-74819	ok	r8_critic 红队四轮门禁审计：B1-B5静态核对PASS；INST_SLOT在BATCH=0组合FAIL；HW_RT M1白名单/fbp<<5阻断项及v7销项复审PASS
DOC	_diag/r8_critic_report.md	74278-74817	红队审计：PERF_PROBE/NULL_PS/FRAME/PRIM/COVERED探针核对；HW_RT拒绝码18+OK；fbp页号需<<5；512 run槽/256批；staging 16MB、约48MB共享内存
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	74820-75034	ok	r8_full_part1 完整技术报告开头：执行摘要与背景；三层墙量化（GPU UAV原子/每run上传/slotCb）、r7b基线数字与agx假设裁决
DOC	_diag/r8_full_part1.md	74820-75032	r8完整报告：dup=0.45%/off640=6.45%排除放大负载；NULL_PS 2.9×；HW_RT M1被zWrite白名单拒99.9%；ovl=7744867致97%单独Draw
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75035-75178	ok	r8_full_part10 蜂群六角色复盘与按文件代码变更审计清单（B1后端/B2前端/B3 VU1/B4内存运行时/B5脚本）
DOC	_diag/r8_full_part10.md	75035-75176	协作复盘：5 Builder+1 Critic 并发≤5；B1三阶段改动点位行号；HW_RT三阻断项与v7五项销项；未越界文件清单
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75179-75304	ok	r8_full_part11 风险登记R-01~R-18与回滚手册、实跑前后检查清单、术语辞典（PS2硬件/工程内部/DX11/诊断开关/指标名）
DOC	_diag/r8_full_part11.md	75179-75302	风险与术语：INST_SLOT 512上限、DYNAMIC_RING实测倒退、HW_RT约48MB；FBP页号32像素块需<<5；64x32页2048像素=8KB
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75305-75374	ok	r8_full_part12 FAQ 20问：三层墙归因、NULL_PS 2.9×、INST_SLOT省slotCb Map、DYNAMIC_RING倒退、HW_RT zWrite拒99.9%、复现命令
DOC	_diag/r8_full_part12.md	75305-75372	FAQ：uploadRunSlots约63µs/run；avgCoveredPx 689万/帧≈24×过绘；pushGpu第三大项；M2优先深度映射与合并上传
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75375-75481	ok	r8_full_part13 交付物清单与验收对照、第9轮设计草案W1上传合并/W2深度映射/W3同场景AB/W4低风险复测及蜂群编成
DOC	_diag/r8_full_part13.md	75375-75479	下一轮草案：目标presents≥8-10/s；Z页映射+DepthFunc/ZMSK；白名单扩展顺序zWrite→纹理→混合→sprite→16bit；primsBuf扩N倍或环复用
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75482-75537	ok	r8_full_part14 附录E定量性能模型：三档探针每帧分解、Amdahl估算、可玩帧率路径与误差口径
DOC	_diag/r8_full_part14.md	75482-75535	性能模型：base≈750ms/帧(draw456/upd81/push16/其他197)；probe2≈210ms；每像素shader约52ns；叠加仅2.07×；下轮现实目标4-6 FPS
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75538-75632	ok	r8_full_part15 附录F复现指南：环境前提、三种改动构建路径、120s实跑命令、解析断言、常用grep与失败处理表
DOC	_diag/r8_full_part15.md	75538-75630	复现：recomp_source改动须先重建clang lib再重链；HD4400/FL11.1；INST_SLOT不支持时自动回legacy；开关取值清单与BASELINE CHECK断言
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75633-75713	ok	r8_full_part16 附录G全过程记录：阶段0分工、阶段1并行R8-1、2A INST_SLOT、2B HW_RT M1、阶段3验收与5条经验
DOC	_diag/r8_full_part16.md	75633-75711	过程记录：r8_base submit_ms/window_ms=4190/5018(83%)EE反压；inst_probe2 740 presents；dynring 120 upd773反优化；hwrt2 reject zWrite=3178412
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75714-75870	ok	r8_full_part17 附录H源码逻辑讲解：run/flushPending路径、INST_SLOT VS取槽、HW绑定解绑、hwEvaluate 18拒绝码、fbp<<5往返验证、HLSL字符串手术
DOC	_diag/r8_full_part17.md	75714-75868	源码讲解：一实例=一图元=4顶点quad；identity VB 512静态缓冲；拒绝码zWrite为最大门；单位换算必须纯CPU往返断言；M1哲学宁可拒绝不画错
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75871-75912	ok	r8_full_part18 附录I结语：一页纸复述结论、阅读路线、给下一轮负责人的交接信（两波推进、拆其他197ms、目标4-6 FPS）
DOC	_diag/r8_full_part18.md	75871-75910	交接信：同场景归一/存档点固定；observer绝对值不可混用；相邻run合并上传或脏区局部更新；深度映射8种比较+ZMSK；保留失败记录
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75913-75942	ok	r8_full_part19 附录J第9轮开工清单：开工前五件事、头三天行动表、三天后三项判定、明确不要做的事
DOC	_diag/r8_full_part19.md	75913-75940	开工清单：合并上传先保守方案；前端统计可合并连续提交；固定存档点或分桶；深度映射先列ZBP/zbw/ZMSK/ZTST位置；禁开DYNAMIC_RING常规测试
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	75943-76258	ok	r8_full_part2 方法论/诊断体系/B1三阶段：单写者边界、串行构建实跑、12项开关逐项说明、area/ovl/coveredPx口径、INST_SLOT与HW_RT M1实现概要及拒绝码
DOC	_diag/r8_full_part2.md	75943-76256	B1：TSC标定约3.7GHz；r8_opt0 220 presents/runCalls110637；r8_opt1 190；obj体积v1 1.84MB→v7 1.96MB；HW_RT资源约48MB；六处resolve屏障；uavs[2]={nullptr,vramUav}
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	76259-76583	ok	r8_full_part20/21/3/4交错：附录K数字速查、附录L版本字数维护、B2 GS审计/B3 VU1/B4 EE-DMA三角色章节、B5脚本加固与两次现场修复
DOC	_diag/r8_full_part20.md	76259-76290	数字速查卡：基线/探针/观测/优化/换算五类数字口径与口诀；每run上传约63µs；过绘约24×；下轮目标4-6 FPS
DOC	_diag/r8_full_part21.md	76292-76312	附录L：归档版约17万字符/汉字约4万；修订须以原始日志为准；分片仅中间产物，引用以合并完整报告为准
DOC	_diag/r8_full_part3.md	76314-76515	B2/B3/B4：gs_frontend +587/-11 obj6.85MB；VU1 clip check TOTAL_DIFF=0；4原生入口0命中；VIF1 call/ret配平；stall cur=0误报修正
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	76584-76872	ok	r8_full_part4/5交错：B5截图修复、C1四轮门禁、总控11次实跑总表与不确定性、根因建模三层墙、INST_SLOT实测、HW_RT M1失败修复与0批量真相
DOC	_diag/r8_full_part4.md	76517-76723	C1/总控：四轮门禁FAIL组合项与fbp<<5阻断；11 run全量数字；tscHz=3.69999GHz；cycRate为窗口瞬时值；跨run仅比同run内相对比例；截图黑帧是加载未出画面
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	76873-77184	ok	r8_full_part5/6交错：M1经验、未完成14项与M2设计建议、run上传优化、附录A开关总表、附录B日志原行、附录C产物清单
DOC	_diag/r8_full_part5.md	76725-76938	定稿：14项未完成/未验证清单；M2七步（survey统计/深度映射/真VS/整页resolve/SRV纹理/alpha blend/验收avgBatch≥25）；上传优化常驻512槽或NO_OVERWRITE环
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	77185-77498	ok	r8_full_part6/7/8/9交错：时间线附录D、GS与DX11后端剖析、诊断方法陷阱、HW_RT M1设计通读、INST_SLOT设计通读、实跑数据精读
DOC	_diag/r8_full_part6.md	76940-77240	附录C/D：产物字节数清单与脚本行号；10:58-14:15时间线；构建链vcvars64→clang lib→重链exe；附录A/B开关与日志原行
DOC	_diag/r8_full_part7.md	77242-77364	深度剖析：4MB VRAM=1M uint32结构化缓冲；UAV原子路径微观代价；upd大头uploadRunSlots；INST_SLOT收益被GPU墙吸收；VU1/DMA/EE非独立墙；fps与presents口径分叉
DOC	_diag/r8_full_part8.md	77366-77473	HW_RT/INST_SLOT通读：RTV2048²+DSV D32F+staging约48MB；所有权协议六屏障；fbp<<5往返断言；18拒绝码；512身份VB；dynring UPDATE 773.3为基线7倍
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	77499-77813	ok	r8_full_part9/hwrt_m1_design/r9_b1_report交错：逐条run精读、HW_RT M1设计清单（白名单字段/三屏障/ownership/可复用资产/回退条件）、R9 G1纯观测开关设计
DOC	_diag/r8_full_part9.md	77475-77585	数据精读：四类对比维度；nullps每presents归一；probe2纯CPU天花板约6FPS；inst_probe2净收益p50 44.3→17.7；12个tag汇总表；base与opt0基线不可直接相减
DOC	_diag/r8_hwrt_m1_design.md	77587-77729	M1设计：gs_types.h寄存器位置；FBP/ZBP PSM白名单；DATE/ABE/PABE/FBA/ATE/SCISSOR/DTHE/COLCLAMP/FOG/ZTST逐条判定；PageSet 512bit=4MB；现有VS为bbox四角展开需新写；验收avgBatch≥25
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	77814-78039	ok	r9_b1_report 续：SURVEY 14行输出格式规范（meta/type/z/fb/zpsm/z32/tex/alpha/atest/overlap/other/reject r0-r18/funnel/whitelist四候选与切换预测模型）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	78040-78215	ok	r9_b1_report 续：w0_m1/W1/W2/W3候选定义与安全判据≥80%/≤10次每帧；UPD_DIAG字段口径与静态分解；M2坑1 Z24归一化/坑2 w=1 noperspective/坑3 ATST-AFAIL KEEP
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	78216-78361	ok	r9_b1_report 收尾 + r9_b2_report 开头：M2坑4 ABE因子/坑5半像素/坑6整页resolve/坑7屏障缺口；R9-2环形上传4-8MB与split-run接口；B2审计TL;DR六点
DOC	_diag/r9_b1_report.md	77731-78327	R9 B1定稿：M2七坑设计；R9-2 ring WRITE_NO_OVERWRITE/每帧至多1次DISCARD；slotBase=baseOffset/80；v2 obj 2.103MB exit0；9项未验证风险；swTotal非全局严格上界
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	78362-78562	ok	r9_b2_report 续：zeroPkt证据链与调用来源表、ZPKT_AUDIT观测行、包末flush延迟G2方案；冗余state-split字段清单与SPLITDIAG/RUNMERGE；四类免画削减候选与SKIPDIAG
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	78563-78865	ok	r9_b2收尾 + r9_b3开头：后端FillFail位与CPU回退跳过、前端后端契约与G2改动点；B3 r8基线复核、zeroPkt不可归因VU1空包、VU1_HIST五类直方图
DOC	_diag/r9_b2_report.md	78329-78687	R9 B2定稿：SubmitRun契约不变；RUNMERGE/ZPKT_DEFER/四类SKIP均为G2未实现默认关；obj 6.95MB；diff 1235+/11-约600行观测脚手架；7项未验证待COMPARE
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	78866-79161	ok	r9_b3收尾 + r9_b4开头：idle依赖感知评估与清理候选；B4 Stall FIX转正评估、native-hit玩法验证清单、DMA审计开关与平台P1-P8开销
DOC	_diag/r9_b3_report.md	78689-78955	R9 B3定稿：idle是run数占比不可外推CPU时间；writes=0且kicks=0才是纯空转候选；obj 10.27MB；numstat 561+/4-约248行；裁剪后仍kick规模未量化；13950 idle-run有kick为算术推断
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	79162-79326	ok	r9_b4收尾 + r9_b5开头：VU1只读审查、编译/git核对；B5交付清单、矩阵脚本用法参数、严格串行与残留校验、内置档位
DOC	_diag/r9_b4_report.md	78957-79247	R9 B4定稿：VU1默认路径无明显浪费；obj 5.22MB；ps2_memory diff 389+/9-约126行R9-B4块；DMA_AUDIT未覆盖PATH3掩码FIFO；7项未验证
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	79327-79587	ok	r9_b5续：解析器字段映射表、14-section SURVEY归组、3×配对统计与NOISY、15项硬指标判定阈值、r8日志49断言自测与12日志73项交叉核对
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	79588-79701	ok	r9_b5续：r8代表原始行解析值、合成3×端到端与N=1降级验证、pixdiff双引擎自测、语法自检汇总、14项未验证风险与git核对
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	79702-79738	ok	r9_b5收尾：git核对、给总控最小执行建议（矩阵→解析→pixdiff三步）；r9_c1_review_g1.md 标题起于79738，正文在本片区间外
DOC	_diag/r9_b5_report.md	79249-79736	R9 B5定稿：矩阵4档base/hwrt/survey/upddiag；解析器14-section归组+对齐门控+N<3降级；pixdiff双引擎；14项风险；_diag工作树外未跟踪
DOC	_diag/r9_c1_review_g1.md	79738-79738	标题起于79738，正文在本片区间外（r9_c1_review_g1.md），未读取内容
END	unit_19	2026-12-20 18:41:09

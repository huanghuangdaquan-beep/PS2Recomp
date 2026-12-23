# unit_39 · entries 123-153 · 31 entries · 653458 bytes
ROW	123	r8_acceptance_summary.md	15202	yes	# 第 8 轮蜂群性能优化 · 总控验收汇总 / 日期：2026-12-17（Asia/Shanghai） / 工程根：`C:\Users\nb\Desktop\zhz3\ApeEscape3_Recomp`
ROW	124	r8_b1_report.md	57954	yes	# R8-B1 阶段 1 报告：DX11 GS 后端诊断开关与口径审计 / - 任务：第 8 轮蜂群优化任务书 §0.4 / §1 / §2 R8-1 / §3 B1 行 / §4 / - 唯一改动源码：`ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib
ROW	125	r8_b2_gs_audit_report.md	26737	yes	# R8-B2 · gs_frontend.cpp GS 负载真伪审计（PS2X_GS_AUDIT=1） / - 轮次：第 8 轮阶段 1 / B2（GS 前端图元真伪） / - 日期：2026-12-17
ROW	126	r8_b3_vu1_report.md	34028	yes	# R8-B3 VU1 引擎审计 + entryPc 直方图 + LAZY_UNDO 预备报告 / - 轮次：第 8 轮阶段 1（B3） / - 日期：2026-12-17
ROW	127	r8_b4_dma_report.md	36022	yes	# R8-B4 阶段1 审计报告：EE/DMA/Stall + 4 个原生命中计数 / - 轮次：第 8 轮蜂群 · B4（DMA/Stall/原生入口证据） / - 日期：2026-12-17
ROW	128	r8_b5_report.md	40639	yes	# B5 第 8 轮阶段 1 报告：无 PCSX2 配对 A/B 自动化矩阵与日志解析 / - 日期：2026-12-17（UTC+8） / - 执行者：B5（脚本/解析，不启动游戏、不改 `ApeEscape3_Recomp` 源码）
ROW	129	r8_critic_report.md	73096	yes	# C1 红队 Critic · 第 8 轮阶段 1 门禁审计报告（只读） / - 审计时间：2026-12-17 11:20–11:35（UTC+8） / - 审计人：C1（红队 Critic，第 8 轮）
ROW	130	r8_full_part1.md	19599	yes	# 第 8 轮蜂群性能优化 · 完整技术报告 / > **项目**：Ape Escape 3（捉猴啦 3）PS2 静态重编译版（`ApeEscape3_Recomp`）DX11 GS 光栅后端性能优化 / > **轮次**：第 8 轮 · 蜂群（Swarm）多代理协同
ROW	131	r8_full_part2.md	28591	yes	--- / ## 3. 方法论：蜂群分工、单写者边界、串行构建/实跑、红队门禁 / ### 3.1 组织结构
ROW	132	r8_full_part3.md	16192	yes	--- / ## 6. B2（gs_frontend）：GS 负载真伪审计（`PS2X_GS_AUDIT`） / > 唯一写文件：`PS2Recomp\ps2xRuntime\src\lib\gs\gs_frontend.cpp`（+587/−11）。单 TU 编译 `_diag\r8b2_v1_c
ROW	133	r8_full_part4.md	25316	yes	--- / ## 9. B5（压测回归）：无 PCSX2 配对 A/B 矩阵、解析器与两次现场修复 / > 唯一可写：`_diag\capture_game.ps1`（原 18,714 B → 983 行）、新建 `_diag\r8_ab_matrix.ps1`（382 行）、`_diag\r8_p
ROW	134	r8_full_part5.md	21915	yes	--- / ## 12. 根因建模：三层墙的量化分解 / ### 12.1 分解方法
ROW	135	r8_full_part6.md	18103	yes	--- / ## 16. 附录 A：全部开关与默认值总表 / > 读取方式：全部 `getenv` 一次性缓存（构造时解析），运行中改环境变量不生效。默认（未设置）= 第 7 轮基线行为。
ROW	136	r8_full_part7.md	17942	yes	--- / ## 20. 深度补充：PS2 GS 与本工程 DX11 后端实现剖析 / ### 20.1 为什么“GS 后端”会成为性能瓶颈
ROW	137	r8_full_part8.md	15390	yes	--- / ## 22. 阶段 2B 深度补充：HW_RT（硬件渲染目标）M1 设计通读 / ### 22.1 目标与非目标
ROW	138	r8_full_part9.md	12765	yes	--- / ## 24. 实跑数据精读：逐条 run 的数值含义与对比方法 / ### 24.1 为什么必须先讲“怎么比”再讲“比出了什么”
ROW	139	r8_full_part10.md	16233	yes	--- / ## 25. 蜂群协作复盘：六个角色各自改变了主线什么 / ### 25.1 分工与并发的约束
ROW	140	r8_full_part11.md	11034	yes	--- / ## 27. 风险登记与回滚手册 / ### 27.1 风险总表
ROW	141	r8_full_part12.md	7090	yes	--- / ## 29. 常见问题（FAQ） / **Q1：这一轮到底让游戏变快了吗？**
ROW	142	r8_full_part13.md	9375	yes	--- / ## 30. 交付物清单与验收对照 / ### 30.1 交付物清单
ROW	143	r8_full_part14.md	5810	yes	--- / ## 附录 E：定量性能模型（基于本轮实测的估算） / > 说明：以下全部是由 §24 的实测速率做四则运算得到的**推算值**，口径是“每呈现一帧（per present）”，用于把 `cycRate`（ms/s）翻译成“每帧毫秒”以便与 `ft p50`/`steady` 对照。不同
ROW	144	r8_full_part15.md	6188	yes	--- / ## 附录 F：复现指南（从零到拿到本轮任意一个数据） / ### F.1 环境前提
ROW	145	r8_full_part16.md	10184	yes	--- / ## 附录 G：第 8 轮全过程记录（按阶段） / > 本附录按“发生了什么 → 为什么这样决定 → 留下了什么”的顺序记录第 8 轮的实际推进过程。不写具体钟点（避免与日志时间戳冲突），只保留阶段顺序与决策逻辑。
ROW	146	r8_full_part17.md	8357	yes	--- / ## 附录 H：关键源码逻辑逐段讲解（逻辑示意，非逐字原文） / > 本附录用伪代码/流程说明本轮触及的几段核心逻辑，目的是让读者不看 C++ 也能理解“新开关在哪里、为什么这样改”。真实代码以 `ps2_dx11_gs_backend.cpp` 行号（§26）为准。
ROW	147	r8_full_part18.md	7490	yes	--- / ## 附录 I：结语、阅读路线与给下一轮的交接信 / ### I.1 一页纸复述本轮结论
ROW	148	r8_full_part19.md	5666	yes	--- / ## 附录 J：第 9 轮开工清单与头三天行动表 / ### J.1 开工前必须确认的五件事
ROW	149	r8_full_part20.md	6328	yes	--- / ## 附录 K：数字速查卡（每个数字代表什么、能不能用来下结论） / ### K.1 基线类数字
ROW	150	r8_full_part21.md	3043	yes	--- / ## 附录 L：文档版本、字数与维护说明 / ### L.1 版本
ROW	151	r8_hwrt_m1_design.md	13046	yes	# R8-2 / 阶段 2B · HW_RT M1 实现设计清单（只读准备，未改源码） / > 状态：**等待总控"开始改 HW_RT"指令**。本文件仅为设计草稿；行号基于阶段 2A r8b1_v3 / > 磁盘版本（2026-12-17），开工时以符号名重新定位（行号会漂移）。
ROW	152	r9_b1_report.md	48715	yes	# R9 蜂群 G1 / B1 报告：DX11 GS 纯观测开关 + HW_RT M2 / R9-2 设计稿 / - 轮次：第 9 轮 G1（纯观测/纯计数，默认关；不实现 R9-1/R9-2 主代码语义变更） / - 执行人：B1（DX11 GS 核心）
ROW	153	r9_b2_report.md	31926	yes	# R9 蜂群 G1 · B2（GS 前端）审计与设计报告 / - 轮次：第 9 轮 G1（只读审计 + 纯观测开关，默认关；不改渲染结果、不翻默认、不落地语义改动） / - 执行人：B2（GS 前端）
SUMMARY	unit_39	653458/32850537	31

# unit_46 · entries 511-534 · 24 entries · 662541 bytes
ROW	511	r16_builder_c_audit.md	26671	yes	# R16 第一阶段只读审计报告 — Builder-C / - 角色：Builder-C（内核 / GS 后端 / 平台 / 探针线程生命周期 / VK 锁存链） / - 阶段：R16 Phase-1 **只读审计**。本阶段未修改任何产品文件，未执行 cmake / ninja / cl / m
ROW	512	r16_builder_c_report.md	49959	yes	# R16 第二阶段实现报告 — Builder-C / - 角色：Builder-C（RPC / runtime 守护线程 / EeScheduler 对接 / VK 锁存桩测） / - 依据：`_diag\r16_critic_report.md` §8.1（T5/T6/T7）、§8.1.4（统
ROW	513	r16_builder_d_audit.md	38119	yes	# R16 第一阶段 · Builder-D 只读审计/取证报告 / - 角色：Builder-D（名下文件：`ps2xRuntime/src/lib/ps2_memory.cpp`、`ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp`、`ps2xRuntim
ROW	514	r16_builder_d_report.md	34736	yes	# R16 第二阶段 · Builder-D 实现报告（停机落地 + 硬件取证探针） / - 角色：Builder-D（名下文件：`ps2xRuntime/src/lib/ps2_memory.cpp`、`ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp`、`
ROW	515	r16_critic_report.md	104357	yes	# R16 红队独立预审报告（Critic · Phase-1 基线与设计审查） / > 角色：独立红队 Critic。本轮只读：未改任何产品文件、未编译、未实机；未触碰 `_diag\r16_backup\`。 / > 审查对象：R16 目标清单所涉 live 源码（路径根 `C:\Users\n
ROW	516	w1_doc.md	41387	yes	# W1 文档对照审计报告：《战神原生PC移植-技术详解》× DX11 呈现层 / - 工人：W1（呈现管线组） / - 时间：2026-12-16
ROW	517	w1_report.md	20497	yes	# W1 呈现管线组报告：DX11 呈现路径紫屏排查与修复 / - 工人：W1（呈现管线组） / - 时间：2026-12-16
ROW	518	w2_doc.md	37567	yes	# W2 对照报告：《战神原生PC移植-技术详解.md》 × `ps2_dx11_gs_backend.cpp` / - worker：W2（DX11 GS 光栅后端组） / - 唯一可改文件：`ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/gs/p
ROW	519	w2_report.md	16817	yes	# W2 报告：DX11 GS 光栅后端（ps2_dx11_gs_backend.cpp）紫屏根因排查 / - Worker：W2（DX11 GS 光栅后端组） / - 唯一可改文件：`ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/gs/ps2_dx
ROW	520	w3_doc.md	43550	yes	# W3 对照《战神原生PC移植-技术详解》审计报告 / ## GS 前端（gs_frontend.cpp）+ CPU 后端（gs_cpu_backend.cpp）呈现帧生产链 / - 审计人：W3 Worker（GS 前端 + CPU 后端呈现帧组）
ROW	521	w3_report.md	18317	yes	# W3 报告：GS 前端 + CPU 后端呈现帧生产链审计 / - 审计时间：2026-12-16 / - 审计范围（唯一可改文件）：
ROW	522	w4_doc.md	29795	yes	# W4 文档对照报告：《战神原生PC移植-技术详解》× ApeEscape3 呈现链路 / - Worker：W4（运行时帧供给与回退路径组） / - 对照文档：`C:\Users\nb\Desktop\战神原生PC移植-技术详解.md`（137,255 字节，实际 1763 行，已分 5 段通读
ROW	523	w4_report.md	15657	yes	# W4 报告：呈现/帧上传/FXC/洋红回退根因修复（最终版） / - Worker：W4（运行时帧供给与回退路径组） / - 唯一改动文件：`PS2Recomp/ps2xRuntime/src/lib/ps2_runtime.cpp`
ROW	524	w5_report.md	27668	yes	# W5：EE/boot 停滞根因取证 — `sub_00439100` 定时器链表编程器反编译级分析 / - 审计方式：只读检索 / 阅读 recomp 源码与运行时源码；**未修改任何源码、未编译、未运行 exe**。 / - 工程根：`C:\Users\nb\Doubao\chats\2026
ROW	525	w6_report.md	15200	yes	# W2：EE Timer2 / 中断投递链路静态取证 / - 审计方式：只读检索与阅读；未修改源码、未编译、未运行。 / - 主要文件：
ROW	526	w7_report.md	16632	yes	# W7 取证报告：EE/boot 停滞 — GS 写路径与探针错页 / 日期：2026-12-16（HKT） / 工程根：`C:\Users\nb\Doubao\chats\2026-12-16\new-chat`
ROW	527	w8_report.md	17849	yes	# W8 报告：EE/boot 停滞根因取证（只读日志重建） / - 取证时间：2026-12-16 / - 主样本：`_diag/run_final2_normal_err.log`（261 行，19:48:57→19:49:35 文件时间；截图序列显示实际约 75s，stderr 块缓冲导致落盘
ROW	528	w9_report.md	16719	yes	# W1 ISO 资源盘点报告：`g/hk/movie/new_dolby_pl2.str` 缺失/黑屏攻坚 / - 轮次：第 6 轮 · W1（只读分析，未改源码、未编译、未运行游戏 exe） / - 日期：2026-12-16
ROW	529	w10_report.md	17116	yes	# W10 报告：电影缺失/黑屏攻坚 — VFI 路径解析 & 游戏侧 movie 路径审计 / - 日期：2026-12-16 / - 范围：只读审计（未改源码、未编译、未运行游戏）
ROW	530	w11_report.md	19971	yes	# W11 报告：电影缺失（`g/hk/movie/new_dolby_pl2.str`）黑屏后的游戏侧降级路径分析 / - 日期：2026-12-16 / - 方式：只读静态分析（未改源码、未编译、未运行游戏）
ROW	531	w12_report.md	24904	yes	# W12 报告：SG2 HLE 一次性注册评估 + 电影缺失后黑屏期运行行为 / - 日期：2026-12-16 / - 方式：只读分析（未改源码、未编译、未运行游戏）
ROW	532	agx_diary_round8.md	15465	yes	# 给 agx 助理的日记 / 日志信息（Gemini 4 Neon 深度分析请求） / ## 0. 你的任务 / 你是资深 PS2 静态重编译、x86 低预算 CPU 性能优化、GS 图形后端专家。请阅读我（工程总控）给你的“第 7 轮工作日记 + 最新实跑日志”，重点回答用户原话要求搞清楚的问题
ROW	533	agx_prompt_continue.md	303	yes	上一条回复在第2节「但有两个数据异常，足以怀疑存在重编译/VU1 放大负载」处被截断。请直接从截断处继续输出完整剩余内容（第2节剩余、第3节第8轮任务书清单、不确定项），不要重复已输出部分，中文，控制在 2500 字以内。
ROW	534	agx_prompt_r9_step0.md	10434	yes	你是**总指挥**（Gemini 4 Neon），我是**副总控官**（MainAgent/总控）。用户已下达第 9 轮指令：「查看所有 md → 写任务书 → 派 6 个子代理审查全部代码并优化；规则：6 个子代理、每一步都要问总指挥一次、由总指挥判断对错，不能让子代理走偏」。这是第 9 轮的 *
SUMMARY	unit_46	662541/32850537	24

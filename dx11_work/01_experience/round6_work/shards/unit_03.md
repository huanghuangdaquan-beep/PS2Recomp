# unit_03 · entries 40-76 · 37 entries · 595852 bytes
ROW	040	gpu-performance-2026-10-30.md	13111	yes	# 弱 GPU 上的 60 fps：GS 批次开销与自适应内部分辨率（2026-10-30） / 目标：GT 630 / 老 AMD（HD 5000-7000）/ Intel 核显这一档硬件在 720p 窗口下跑满 60 帧， / 以及没有独显时仍然能跑。
ROW	041	handoff-2026-10-25-performance-phases.md	25517	yes	# Handoff: performance phases 1-5 (state on 2026-10-25) / Context for whoever continues this work (a person or another AI). It covers what the five pe
ROW	042	iop-changes.md	7701	yes	# Changes to the IOP emulator (ps2xIOP) / ps2xIOP runs the game's real IRX modules on an R3000 interpreter with an HLE kernel. All changes below are g
ROW	043	jit-delivery-2026-10-26.md	12027	yes	# JIT and incremental-build delivery (2026-10-26) / Base: `prototipo-claude` at `30b007f`. After fetching origin and tags, `git merge-base --is-ancest
ROW	044	jp-boot-state-and-measurements-2026-10-30.md	6363	yes	# Getting in, and how to measure it / > **Status (2026-10-30, after the RPC fix).** The blocker described below was the SIF RPC completion-semaphore /
ROW	045	jp-edition-boot-fixes-2026-10-29.md	26551	yes	# The Japanese edition (SCAJ_973.99): boot fixes, one blocker left / **Status.** The purple screen is gone as a *symptom of a dead boot*: the guest no
ROW	046	jp-edition-port-2026-10-29.md	7329	yes	# The Japanese edition (SCAJ_973.99): a second build of the game / **What was wrong.** The profile of the game accepts the Japanese disc since `c85b19
ROW	047	jp-widescreen-patch-desync-2026-10-29.md	6398	yes	# The Japanese template carried the USA widescreen patch verbatim, and that deadlocked the boot / **What was wrong.** `games/gow1/recomp-jpn.template.
ROW	048	LANZADOR.md	13813	yes	# God Of War: Tobiichi Launcher / Lanzador gráfico del port (`launcher/`, C++20 y Qt 6 Quick). Guarda los ajustes y arranca `ps2EntryRunner` con / las
ROW	049	LATEST.md	7235	yes	# 最近一份任务书 / - session: `session-306fa110-98ce-419f-b0ba-f4835c2890fa` / - 生成时间: 2026-10-28T16:01:39.947Z
ROW	050	LEEME.md	544	yes	# Fuentes / - `Cinzel.ttf`: [Cinzel](https://github.com/NDISCOVER/Cinzel) (Natanael Gama, The Cinzel Project Authors), con la / licencia SIL Open Font
ROW	051	levels-STATE.md	1847	yes	# agent/levels state (stopped on user STANDBY, 2026-10-13 ~21:40) / Build: worktree ext/PS2Recomp-kl-levels (branch agent/levels = gow-usa-kl, no code
ROW	052	memory-card.md	5376	yes	# PS2 memory card: format facts for the native memory-card service / Goal (docs/native-port.md, standing order step 1): replace the hardware path EE l
ROW	053	MEMORY_CARD.md	3514	yes	# Memory card (2026-10-07) / ## Estado / Con una copia de una tarjeta de PCSX2 (`Mcd001.ps2`, 8 MB con ECC) que tiene una partida de God of War:
ROW	054	menuclock-STATE.md	2370	yes	# agent/menuclock — state (2026-10-13, stopped on the user's standby order) / ## Measured / - Title, main menu, pause menu, gameplay: game speed 1.000
ROW	055	native-port.md	21438	yes	# Native port plan: replacing every emulated layer / Goal (user, 2026-10-10): no emulation. 1920x1080 internal, 60 fps minimum, in every zone. / End t
ROW	056	opt_codegen_report.md	25277	yes	# 重编译器代码生成优化报告（Builder #3） / - 工程根：`C:\Users\nb\Doubao\chats\2026-12-16\new-chat\ApeEscape3_Recomp` / - 日期：2026-12-16（KST）
ROW	057	opt_critic_report.md	39500	yes	# 蜂群 Critic 红队审查报告（opt 热路径优化批次） / - 审查者：Critic 红队（只读） / - 工程根：`C:\Users\nb\Doubao\chats\2026-12-16\new-chat\ApeEscape3_Recomp`
ROW	058	opt_dx11_report.md	10978	yes	# DX11 GS 提交热路径优化报告（战区 1） / ## 1. 根因 / 基线 `_diag/run_r6fix1_err.log`（i3-4170 + HD 4400，PS2X_GS_DX11=1）：
ROW	059	opt_ee_report.md	16337	yes	# EE 主线程热路径优化报告（蜂群 Builder #2） / - 工程根：`C:\Users\nb\Doubao\chats\2026-12-16\new-chat\ApeEscape3_Recomp` / - 诊断目录：`C:\Users\nb\Doubao\chats\2026-12-16\
ROW	060	opt_extra_report.md	19096	yes	# Builder #4 额外热点扫荡报告（SPU2 / SDL 呈现 / GS 前端） / - 工程根：`C:\Users\nb\Doubao\chats\2026-12-16\new-chat\ApeEscape3_Recomp` / - 诊断目录：`C:\Users\nb\Doubao\cha
ROW	061	opt_vu_report.md	12372	yes	# VU1 / VIF1 热路径优化报告（蜂群 Builder #1） / - 工程根：`C:\Users\nb\Doubao\chats\2026-12-16\new-chat\ApeEscape3_Recomp` / - 改动文件（均在允许写入范围内）：
ROW	062	optimization-tasks-2026-10-29.md	19432	yes	# 《战神1》PC 移植性能优化任务书（i3-4170） / **日期**：2026-10-29 · **依据**：`docs/performance-audit-i3-4170.md`（30 项审查发现，行号已逐条核实） / **执行人**：AI 代理 / 维护者 · **开工前必读**：`AGE
ROW	063	performance-audit-i3-4170.md	33057	yes	# 《战神1》重编译项目性能审查报告（目标硬件：i3-4170） / 审查范围：`engine/runtime` 全部运行时源码、PS2Recomp 重编译器本体、VU1 x64 JIT 链路、GS/IOP/音频路径、构建编排。 / 所有发现均经逐行核对，行号以当前工作区代码为准。
ROW	064	performance.md	26103	yes	# Performance (USA build on the KIexster stack) / Target (user, 2026-10-09): ≥ 60 fps, "see this game fly". / ## Baseline (2026-10-09, port/perf1.log,
ROW	065	ps2-ports-review-2026-10-25.md	9377	yes	# Revisão do relatório de ports PS2 (2026-10-25) / Revisão do `ps2-ports-landscape.md` (2026-10-24) contra o estado atual: runtime fixado + `engine/pa
ROW	066	ps2_dx11_gs_hw_rt_w2_ringbuffer (1).md	35800	yes	# PS2 DX11 GS 后端完整优化实现（HW_RT W2 修正版 + 16MB RingBuffer + 批处理） / 本实现针对 `PS2Recomp/ps2xRuntime/src/lib/gs/ps2_dx11_gs_backend.cpp` 在 Intel HD 4400 上的第 11
ROW	067	ps2_dx11_gs_hw_rt_w2_ringbuffer.md	34049	yes	# PS2 DX11 GS 后端完整优化实现（HW_RT W2 + RingBuffer + 批处理） / 针对 `PS2Recomp/ps2xRuntime/src/lib/gs/ps2_dx11_gs_backend.cpp` 在 Intel HD 4400 上暴露的三大瓶颈（UAV 软像素 4
ROW	068	ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md	44878	yes	# PS2 DX11 GS 后端完整优化实现（HW_RT W2 + RingBuffer + 批处理）【修复版】 / > **修复说明**：本文件为技术审校后的修复版，保留原文结构与章节编号。所有就地改正处均以行内注释 `// [FIX-n]`（HLSL 中为 `// [FIX-n]`）标注；编号与
ROW	069	PS2_PROJECT_STATE.md	36560	yes	<!-- ⛔ RULES — Re-read this section EVERY TIME you open this file. --> / <!-- These rules also appear in the SKILL.md. Redundancy is intentional. --> 
ROW	070	README.es.md	15725	yes	<div align="center"> / # God of War — Tobiichi Port / [English](README.md) · [Türkçe](README.tr.md) · **Español**
ROW	071	README.md	6366	yes	# Research notes (index) / Working documents for whoever continues the project (a person or another AI). Each one says what was / done, how it was mea
ROW	072	README.pt-BR.md	6843	yes	<div align="center"> / # God of War — Native PC / [English](README.md) · **Português (Brasil)**
ROW	073	README.tr.md	15431	yes	<div align="center"> / # God of War — Tobiichi Port / [English](README.md) · **Türkçe** · [Español](README.es.md)
ROW	074	recompiler-optimization-review-2026-10-29.md	9126	yes	# Review of the recompiler and of the MIPS to C++ path / **Scope.** The code that turns the MIPS of the game into C++ (`engine/runtime/PS2Recomp/ps2xR
ROW	075	recompiler-speed-review-2026-10-28.md	8557	yes	# Recompiler speed review (first pass, 2026-10-28) / Measured on the machine this port was built on for the first time: an **Intel Core i3-4170 (2 cor
ROW	076	renderer-and-resolution-cli-2026-10-30.md	6200	yes	# 渲染器与分辨率的命令行开关 + 软渲染器（2026-10-30） / > 本文是**使用手册 + 软渲染器设计记录**。硬件路径的三层修复见 / > `black-screen-battle-plan-2026-10-30.md` §10-§12。
SUMMARY	unit_03	595852/32850537	37

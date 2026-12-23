# unit_04 · entries 77-94 · 18 entries · 1070611 bytes
ROW	077	RENDERIZADO.md	90307	yes	# Renderer CPU y OpenGL / `patches/ps2recomp-gs-opengl.patch` adapta `GSGpuBackend` y `GSThreadedBackend` del fork / de [Taylor N. Albarnaz / LightVel
ROW	078	RENDIMIENTO.md	38399	yes	# Rendimiento / ## Seleccionar ventanas de partida cargada / El menú y las pantallas de carga también llaman a `vid::Flip`; contar esas entradas no de
ROW	079	roadmap-2026-10-27.md	27939	yes	# Roadmap 2026-10-27: build quality, a locked 60 fps, audio, mods, upscaling, GoW2 hook / Scope: a code-level survey of the pinned runtime (Tobiichi-P
ROW	080	runtime-changes.md	10845	yes	# Changes to the EE runtime (ps2xRuntime) and recompiler (ps2xRecomp) / All in `ext/PS2Recomp`, uncommitted. "Generic" = correct PS2 behavior for any 
ROW	081	saves.md	3689	yes	# Saves: memory card copies for testing (F1 > Saves, launcher Saves tab) / Goal: play forward to an area once, keep that progress, and later start tes
ROW	082	sound.md	7039	yes	# Sound: the native sound engine / The game's sound engine is its own IOP code: 989snd (`989NOMID.IRX`, sequencer, voice allocation, streaming) with t
ROW	083	STATE.md	1847	yes	同文副本 → #051（正文未重复收录，凭据指向代表条目）
ROW	084	status.md	87547	yes	# Status (updated 2026-10-09, evening) / ## How to resume (saved 2026-10-09 ~13:30) / Everything is committed **locally** (nothing pushed anywhere):
ROW	085	switch.md	3580	yes	# Nintendo Switch target / The user's Switch runs Atmosphère (custom firmware). Target: homebrew NRO (devkitPro/libnx); an NSP would need the / user's
ROW	086	tested-hardware.md	12706	yes	# Tested hardware and results / Frame rates of the game itself (the in-game counter, `TOBIICHI_FPS_GOSTER=1` / launcher "FPS counter"), on the / Aegea
ROW	087	translations.md	2635	yes	# Translations and languages / ## How a disc is recognised / `tools/disc/identify.py` reads `SYSTEM.CNF` (boot ELF name → game profile), the ELF's PCS
ROW	088	ULTIMATE.md	10639	yes	# Tobiichi Ultimate: runtime de Waffle565 + funciones de Tobiichi Port / Rama `ultimate` (15 de octubre de 2026). Une este port con / [Waffle565/God-O
ROW	089	visual-audit.md	4880	yes	# Visual audit of the zone captures / This is a list of suspected rendering defects. It was made by looking at every zone capture in the latest gate, 
ROW	090	vu1-jit-prototype-2026-10-26.md	8072	yes	# VU1 code for every area: disc extraction + background compiler (prototype, 2026-10-26) / > Update (same day): the full JIT of step 3 is done: **engi
ROW	091	vu1-native-flags.md	5733	yes	# VU1 native blocks: flag latency across blocks (character shadows) / Character shadows are drawn by a shadow-volume pass: / - the game clears G to 12
ROW	092	vu1-x64-jit.md	22903	yes	# VU1 x86-64 JIT (engine/patches/18, 27) — design, contracts, tests, how to change it / Windows real-game validation and follow-up patches 19-23 are r
ROW	093	yuanbao-repair-plan-2026-10-29.md	67894	yes	# 元宝诊断：6 个卡点的修复方案 + 8 条 AI 修复提示词 / - 日期：2026-10-29 / - 来源：腾讯元宝网页版（专家模式 / Hy3），经本地 `yuanbao-chat-mcp` 两轮问答 + 一轮返工
ROW	094	zhz3_dx11.md	1047762	yes	# 《捉猴啦3》（zhz3 / SCAJ_201.44）DX11 架构深度根因分析与全仓 Bug 全量修复方案 / 本文档基于项目技术档案（`zhz3项目完整技术档案.md`）中 R5–R14 全量诊断实测数据与 302 份手写源码的逐行审计写成。文档第一至三部分给出「为什么连续优化 14 轮仍持续
SUMMARY	unit_04	1070611/32850537	18

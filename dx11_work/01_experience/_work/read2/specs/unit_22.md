# 阅读分片任务 unit_22（archive_p3）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_22.md`

## 读取口径（硬性）
1. 用 Read 工具读取原文；大文件/大区段必须按 offset/limit 分块读到**最后一行**（Read 默认每次最多 2000 行，必须继续翻页直到 EOF；若单行过长导致截断，用 PowerShell 按字节/行切片补齐）。不得只看开头或只 grep。
2. 边读边把结果**追加**写进分片文件（每读完一个条目/每 500–800 行就追加一次），避免上下文压缩丢进度。**禁止**最后才一次性凭记忆补写。
3. 严禁编造要点；`一句话要点` 必须来自你实际读到的内容（可含关键数字/型号/开关名/函数名）。没读完的条目必须写 `no` 并在备注说明读到第几行。
4. 只读资料，不修改 `C:\Users\nb\Desktop\新建文件夹 (2)` 与 `C:\Users\nb\Desktop\ps2recomp` 的源码；只写本分片 shard 文件。

## 分片文件格式（严格按行，TAB 分隔；用 Write/Edit 追加，不要重排既有行）
- 普通文件（kind=md 或 extract）每个条目一行：
  `ROW	<kind>	<绝对路径>	<字节数>	<yes|no>	<一句话要点>`
- 档案行区间（kind=archive_meta / archive_p2 / archive_p3）：
  读完后每个区间写一行：`ARCLINE	<path>	<start>-<end>	<ok|partial|fail>	<一句话说明这段是什么>`
  - archive_p2 每个 `### \`文档标题\`` 文档再写一行：`DOC	<文档标题>	<start>-<end>	<一句话要点（≤60字）>`
  - archive_p3 每个 `### \`源码路径\`` 源码再写一行：`SRC	<源码路径>	<start>-<end>	<一句话职责>`
- 每读完一段，追加有价值的新发现（与 DX11 后端 / 老电脑优化 / 全游戏适配 / 游戏兼容 / 构建 相关；最多 15 条，务必带数字、型号、开关名、函数名等）：
  `FINDING	<结论>	<出处：文件名或档案路径与行号>`
无新发现也要写一行：`FINDING	无	<来源>`

## 完成标准
- 分片内**每个条目**都有 ROW（yes）或 ARCLINE（ok），总读取字节 = 分片总字节；分片文件末尾写一行 `SUMMARY	<unit_id>	<已读字节>/<总字节>	<条目数>`。
- 最终回复：给出 shard 绝对路径、已读字节/总字节、条目数、未读完项（应为 0）、最重要的 3–8 条新发现（带出处）。


## 本分片条目（共 38 条，总 317028 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 93323-93384（含首尾）| ~2655 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/game_overrides.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 93385-93395（含首尾）| ~268 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/games_database.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 93396-94334（含首尾）| ~37731 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/probe_ae.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 94335-95035（含首尾）| ~31208 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_call_list.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 95036-95132（含首尾）| ~3247 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_dcall.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 95133-95164（含首尾）| ~754 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_debug_panel.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 95165-95174（含首尾）| ~220 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_host_backend.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 95175-95391（含首尾）| ~7011 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_log.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 95392-96024（含首尾）| ~24827 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_runtime.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 96025-96117（含首尾）| ~2493 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_runtime_calls.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 96118-97426（含首尾）| ~60659 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_runtime_macros.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 97427-97451（含首尾）| ~557 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_stubs.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 97452-97493（含首尾）| ~1604 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ps2_syscalls.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 97494-97957（含首尾）| ~14215 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/ee_scheduler.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 97958-98019（含首尾）| ~2102 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/gs_backend.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 98020-98107（含首尾）| ~3887 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/gs_cpu_backend.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 98108-98374（含首尾）| ~8878 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/gs_frontend.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 98375-98418（含首尾）| ~1200 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/gs_texture_page_cache.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 98419-98740（含首尾）| ~6081 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/gs_types.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 98741-98793（含首尾）| ~1196 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/ps2_gif_arbiter.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 98794-98862（含首尾）| ~1313 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/ps2_gs_common.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 98863-99457（含首尾）| ~14376 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/ps2_gs_memory.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 99458-99560（含首尾）| ~3076 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 99561-99607（含首尾）| ~1508 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 99608-99665（含首尾）| ~3792 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/ps2_gs_psmt4.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 99666-99719（含首尾）| ~2473 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/gs/ps2_gs_psmt8.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 99720-99790（含首尾）| ~2357 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/ps2_address.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 99791-99846（含首尾）| ~1627 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/ps2_audio.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 99847-100318（含首尾）| ~16753 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/ps2_memory.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 100319-100341（含首尾）| ~433 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/ps2_pad.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 100342-100391（含首尾）| ~1524 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/ps2_rom_device.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 100392-100480（含首尾）| ~2380 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/ps2_vfs.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 100481-100786（含首尾）| ~9841 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/runtime/ps2_vu1.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 100787-100846（含首尾）| ~1545 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/ThreadNaming.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 100847-100870（含首尾）| ~399 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/trace_logger.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 100871-100900（含首尾）| ~543 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/include/types.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 100901-100980（含首尾）| ~3448 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/ae3_version_map.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 100981-102153（含首尾）| ~38847 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/config/ps2x_config.cpp

## 起始时先写一行（便于续作）
`START\tunit_22\t<当前时间>`

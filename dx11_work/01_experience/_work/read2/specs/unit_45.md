# 阅读分片任务 unit_45（archive_p3）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_45.md`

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


## 本分片条目（共 46 条，总 441896 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363838-364353（含首尾）| ~21432 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_libsd.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 364354-364395（含首尾）| ~1024 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_libsd.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 364396-364467（含首尾）| ~2023 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_loadcore.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 364468-364496（含首尾）| ~619 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_loadcore.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 364497-364570（含首尾）| ~2103 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_stdio.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 364571-364603（含首尾）| ~599 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_stdio.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 364604-364946（含首尾）| ~11708 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_sysclib.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 364947-364973（含首尾）| ~530 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_sysclib.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 364974-365052（含首尾）| ~2328 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_sysmem.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 365053-365085（含首尾）| ~602 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_sysmem.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 365086-365568（含首尾）| ~16921 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_timrman.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 365569-365642（含首尾）| ~2382 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_timrman.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 365643-365803（含首尾）| ~5550 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_vblank.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 365804-365857（含首尾）| ~1560 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_vblank.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 365858-367063（含首尾）| ~50288 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/iop_emulator.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 367064-367119（含首尾）| ~2081 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/iop_emulator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 367120-367141（含首尾）| ~941 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/iop_emulator_const.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 367142-367709（含首尾）| ~23518 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/services/iop_module_loader.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 367710-367764（含首尾）| ~1387 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/services/iop_module_loader.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 367765-368148（含首尾）| ~14172 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/services/iop_rpc.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 368149-368241（含首尾）| ~3397 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/services/iop_rpc.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 368242-368428（含首尾）| ~5410 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/iop_module_manager.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 368429-368484（含首尾）| ~1607 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/iop_module_manager.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 368485-368539（含首尾）| ~1423 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/iop_service.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 368540-368823（含首尾）| ~9204 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/iop_subsystem.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 368824-368840（含首尾）| ~455 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/module_factories.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 368841-368985（含首尾）| ~5159 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/modules/dbcman.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 368986-369061（含首尾）| ~1990 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/modules/libsd.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 369062-369472（含首尾）| ~16072 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/modules/mcserv.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 369473-369602（含首尾）| ~4204 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/ps2_path.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 369603-369631（含首尾）| ~853 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/rpc_reply.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 369632-370360（含首尾）| ~33271 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/spu2/spu2_mixer.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 370361-370440（含首尾）| ~2457 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/spu2/spu2_mixer.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 370441-370952（含首尾）| ~18167 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/spu2/spu2_state.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 370953-371138（含首尾）| ~6458 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/spu2/spu2_state.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 371139-371382（含首尾）| ~8567 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/tests/iop_compat_test_support.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 371383-371704（含首尾）| ~14930 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/tests/iop_compatibility_tests.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 371705-372926（含首尾）| ~56912 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/tests/iop_emulator_tests.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 372927-373271（含首尾）| ~13853 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/tests/iop_import_tests.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 373272-373450（含首尾）| ~7904 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/tests/iop_import_version_tests.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 373451-373473（含首尾）| ~633 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xStudio/include/GUI.hpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 373474-374067（含首尾）| ~20700 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xStudio/include/StudioState.hpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 374068-374085（含首尾）| ~487 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xStudio/include/ui/StyleManager.hpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 374086-374834（含首尾）| ~30706 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xStudio/src/GUI.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 374835-375006（含首尾）| ~5342 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xStudio/src/main.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 375007-375217（含首尾）| ~9967 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xStudio/src/ui/StyleManager.cpp

## 起始时先写一行（便于续作）
`START\tunit_45\t<当前时间>`

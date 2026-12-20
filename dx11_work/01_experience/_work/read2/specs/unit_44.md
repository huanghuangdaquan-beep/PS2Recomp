# 阅读分片任务 unit_44（archive_p3）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_44.md`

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


## 本分片条目（共 50 条，总 693778 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 345389-347996（含首尾）| ~93421 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/elf_parser.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 347997-348151（含首尾）| ~9214 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/fpu_translator.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 348152-348543（含首尾）| ~15398 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/function_emitter.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 348544-348726（含首尾）| ~6272 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/function_table_emitter.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 348727-349107（含首尾）| ~12019 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/gif_dma_kick_analyzer.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 349108-349473（含首尾）| ~19585 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/instruction_translator.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 349474-349526（含首尾）| ~1486 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/jump_table_switch_emitter.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 349527-350141（含首尾）| ~32092 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/mmi_translation_helpers.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 350142-350287（含首尾）| ~9988 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/mmi_translator.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 350288-352760（含首尾）| ~93550 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/ps2_recompiler.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 352761-353833（含首尾）| ~33371 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/r5900_decoder.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 353834-354083（含首尾）| ~9396 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/recompiler_reporter.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 354084-354147（含首尾）| ~2805 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/regimm_translator.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 354148-354342（含首尾）| ~11938 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/special_translator.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 354343-355245（含首尾）| ~47737 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/vu_translation_helpers.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 355246-355652（含首尾）| ~19177 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/vu_translator.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 355653-355714（含首尾）| ~1425 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/runner/main.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 355715-355754（含首尾）| ~1393 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/analysis_passes.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 355755-355794（含首尾）| ~1164 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/elf_analysis_context.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 355795-355955（含首尾）| ~6354 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/elf_analyzer.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 355956-355993（含首尾）| ~1109 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/function_classifier.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 355994-356039（含首尾）| ~1027 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/sce_symbol_scanner.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 356040-356085（含首尾）| ~1328 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/include/ps2recomp/toml_generator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 356086-356538（含首尾）| ~13740 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/analysis_passes.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 356539-356618（含首尾）| ~2358 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/analyzer_main.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 356619-356708（含首尾）| ~2556 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/elf_analysis_context.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 356709-358577（含首尾）| ~65105 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/elf_analyzer.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 358578-358802（含首尾）| ~7666 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/function_classifier.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 358803-359602（含首尾）| ~27487 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/sce_symbol_scanner.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 359603-359848（含首尾）| ~8508 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xAnalyzer/src/toml_generator.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 359849-359990（含首尾）| ~4459 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_host.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 359991-360047（含首尾）| ~2154 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_subsystem.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 360048-360209（含首尾）| ~3614 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/iop_types.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 360210-360251（含首尾）| ~987 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/include/ps2x/iop/ps2_path.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 360252-360766（含首尾）| ~17895 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_cpu.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 360767-360815（含首尾）| ~1379 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_cpu.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 360816-361566（含首尾）| ~25160 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_kernel.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 361567-361682（含首尾）| ~3527 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_kernel.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 361683-362182（含首尾）| ~19608 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_memory.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 362183-362284（含首尾）| ~4175 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/core/iop_memory.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 362285-363042（含首尾）| ~27956 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_cdvd.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363043-363092（含首尾）| ~1065 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_cdvd.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363093-363153（含首尾）| ~1569 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_heaplib.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363154-363180（含首尾）| ~530 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_heaplib.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363181-363382（含首尾）| ~6908 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_imports.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363383-363439（含首尾）| ~1699 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_imports.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363440-363656（含首尾）| ~7606 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_intrman.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363657-363700（含首尾）| ~1128 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_intrman.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363701-363798（含首尾）| ~2874 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_ioman.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 363799-363837（含首尾）| ~816 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xIOP/src/emulator/imports/iop_ioman.h

## 起始时先写一行（便于续作）
`START\tunit_44\t<当前时间>`

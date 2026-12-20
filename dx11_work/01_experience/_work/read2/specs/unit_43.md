# 阅读分片任务 unit_43（archive_p3）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_43.md`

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


## 本分片条目（共 33 条，总 632502 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 330646-337836（含首尾）| ~326780 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/vu/vu1_func.inc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 337837-338383（含首尾）| ~24294 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/vu/vu1_hot_ops.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 338384-338454（含首尾）| ~3473 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/vu/vu1_native_api.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 338455-340858（含首尾）| ~106921 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/vu/vu1_native_hand.inc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 340859-341274（含首尾）| ~15328 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/main.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341275-341292（含首尾）| ~748 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/runner/register_functions.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341293-341515（含首尾）| ~12103 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/code_generator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341516-341559（含首尾）| ~1191 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/codegen_helpers.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341560-341594（含首尾）| ~809 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/config_manager.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341595-341644（含首尾）| ~1677 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/control_flow_analyzer.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341645-341686（含首尾）| ~1154 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/control_flow_utils.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341687-341759（含首尾）| ~2521 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/elf_parser.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341760-341852（含首尾）| ~3445 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Emitters/control_flow_emitter.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341853-341884（含首尾）| ~738 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Emitters/function_emitter.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341885-341917（含首尾）| ~779 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Emitters/function_table_emitter.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341918-341986（含首尾）| ~2326 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/gif_dma_kick_analyzer.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 341987-342797（含首尾）| ~32498 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/instructions.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 342798-342901（含首尾）| ~4156 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/ps2_recompiler.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 342902-342967（含首尾）| ~2257 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/r5900_decoder.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 342968-343071（含首尾）| ~3744 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/recompiler_reporter.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343072-343100（含首尾）| ~636 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/cop0_translator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343101-343129（含首尾）| ~630 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/fpu_translator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343130-343171（含首尾）| ~1461 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/instruction_translator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343172-343200（含首尾）| ~630 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/mmi_translator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343201-343229（含首尾）| ~648 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/regimm_translator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343230-343258（含首尾）| ~654 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/special_translator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343259-343287（含首尾）| ~624 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/Translators/vu_translator.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343288-343491（含首尾）| ~6229 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/include/ps2recomp/types.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343492-343811（含首尾）| ~10539 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/code_generator.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 343812-344188（含首尾）| ~15666 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/config_manager.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 344189-344626（含首尾）| ~18409 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/control_flow_analyzer.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 344627-345214（含首尾）| ~20640 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/control_flow_emitter.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 345215-345388（含首尾）| ~8794 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRecomp/src/lib/cop0_translator.cpp

## 起始时先写一行（便于续作）
`START\tunit_43\t<当前时间>`

# 阅读分片任务 unit_05（md）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_05.md`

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


## 本分片条目（共 57 条，总 381366 字节）

- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\LANZADOR.md` | 13813 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q01.md` | 13018 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\tested-hardware.md` | 12706 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\jit-delivery-2026-10-26.md` | 12027 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q07.md` | 10897 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\ULTIMATE.md` | 10639 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q09.md` | 10574 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q02.md` | 10421 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q08.md` | 10408 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q13.md` | 10111 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q21.md` | 9634 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q12.md` | 9501 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\COMPARACION_PCSX2.md` | 9135 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\recompiler-optimization-review-2026-10-29.md` | 9126 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\FMV_Y_AUDIO.md` | 9111 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q16.md` | 8849 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q18.md` | 8657 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\recompiler-speed-review-2026-10-28.md` | 8557 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q14.md` | 8027 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q10.md` | 7766 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q19.md` | 7756 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q15.md` | 7391 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\LATEST.md` | 7235 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q04.md` | 7045 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\README.pt-BR.md` | 6843 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q29.md` | 6798 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q06.md` | 6477 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\README.md` | 6366 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\jp-boot-state-and-measurements-2026-10-30.md` | 6363 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q20.md` | 6253 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\renderer-and-resolution-cli-2026-10-30.md` | 6200 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\cutscene-audio-2026-10-26.md` | 6068 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q11.md` | 5998 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q24.md` | 5606 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q22.md` | 5196 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q23.md` | 5058 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q17.md` | 4980 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q34.md` | 4907 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q32.md` | 4844 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q05.md` | 4839 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q25.md` | 4793 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\detalle.pt-BR.md` | 4561 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\detalle.es.md` | 4538 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q28.md` | 4495 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\detalle.en.md` | 4412 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q30.md` | 4138 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q27.md` | 3721 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q33.md` | 3506 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\CREDITS.md` | 3417 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q37.md` | 3278 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q35.md` | 2728 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\AGENTS.md` | 2567 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\menuclock-STATE.md` | 2370 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q31.md` | 2284 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\STATE.md` | 1847 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q26.md` | 1838 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q36.md` | 1673 字节 | 读全文

## 起始时先写一行（便于续作）
`START\tunit_05\t<当前时间>`

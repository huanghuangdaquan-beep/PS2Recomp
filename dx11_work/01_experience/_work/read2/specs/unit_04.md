# 阅读分片任务 unit_04（md）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_04.md`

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


## 本分片条目（共 26 条，总 699891 字节）

- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\black-screen-battle-plan-2026-10-30.md` | 54024 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r16_builder_c_report.md` | 49959 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\RENDIMIENTO.md` | 38399 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\CONTROLES.md` | 36947 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\PS2_PROJECT_STATE.md` | 36560 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\ps2_dx11_gs_hw_rt_w2_ringbuffer (1).md` | 35800 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r16_builder_d_report.md` | 34736 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\ps2_dx11_gs_hw_rt_w2_ringbuffer.md` | 34049 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\performance-audit-i3-4170.md` | 33057 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\god_hand_rearmed (1).md` | 30811 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r16_builder_a_report.md` | 29370 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\jp-edition-boot-fixes-2026-10-29.md` | 26551 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\performance.md` | 26103 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\handoff-2026-10-25-performance-phases.md` | 25517 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r16_builder_b_report.md` | 23354 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\vu1-x64-jit.md` | 22903 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\optimization-tasks-2026-10-29.md` | 19432 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\gow1-visual-bugs-postmortem-2026-10-30.md` | 18597 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\ee_sight_ps2_recomp_architecture.md` | 18584 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\任务书-老CPU性能优化.md` | 18105 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\game-internals.md` | 17469 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\README.es.md` | 15725 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\ee_modstudio_architecture.md` | 15676 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\README.tr.md` | 15431 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\任务书-1帧根因取证.md` | 14664 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\q03.md` | 8068 字节 | 读全文

## 起始时先写一行（便于续作）
`START\tunit_04\t<当前时间>`

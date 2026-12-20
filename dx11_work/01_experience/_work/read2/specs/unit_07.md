# 阅读分片任务 unit_07（extract）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_07.md`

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


## 本分片条目（共 15 条，总 470798 字节）

- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.4.txt` | 153174 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.5.txt` | 67138 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.2.txt` | 31589 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.19.txt` | 30696 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.18.txt` | 28969 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.19_code.cpp` | 25711 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.3.txt` | 25176 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.8.txt` | 23740 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.9.txt` | 18190 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.10.txt` | 18069 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.17.txt` | 14477 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.6.txt` | 13524 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.11.txt` | 10360 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.15.txt` | 8942 字节 | 读全文
- FILE `C:\Users\nb\Desktop\新建文件夹 (2)\r15_md_extract\sec_4.16.txt` | 1043 字节 | 读全文

## 起始时先写一行（便于续作）
`START\tunit_07\t<当前时间>`

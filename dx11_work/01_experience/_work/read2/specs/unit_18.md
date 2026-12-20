# 阅读分片任务 unit_18（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_18.md`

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


## 本分片条目（共 21 条，总 677685 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 65085-65288（含首尾）| ~16433 字节 | 标题/源码: _diag/r15_builder_d_report.md | 内嵌 SHA256=7636472067a66cb1c3fb5fb6ff1f6e04e267ee7bd4fcc843c9438c14de55b0c3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 65289-66184（含首尾）| ~90173 字节 | 标题/源码: _diag/r15_critic_report.md | 内嵌 SHA256=dac3d583f3638d34d56fc6e851f6961b14e20c0b912d2d30bcee53a9f917e819
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 66185-66384（含首尾）| ~21139 字节 | 标题/源码: _diag/r15_report.md | 内嵌 SHA256=f922e68ac3d89d9b1ffc973db4d8d89a2f9100d436017a7499d7e34c29abbff7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 66385-66645（含首尾）| ~26407 字节 | 标题/源码: _diag/r16_builder_a_audit.md | 内嵌 SHA256=956fbfbb9a8f9d83f78720df0a03acf0724442cfb673014c6b298bceafda52f3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 66646-67034（含首尾）| ~27210 字节 | 标题/源码: _diag/r16_builder_a_report.md | 内嵌 SHA256=80db0662eb4d9a85df7d2073c63eac738f9f4413931ed482ae977fbb71fb5854
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 67035-67304（含首尾）| ~21994 字节 | 标题/源码: _diag/r16_builder_b_audit.md | 内嵌 SHA256=247cbb4042214364c1848b433e508c8a8075b9269ac48061eedea5f58f63b75a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 67305-67533（含首尾）| ~16735 字节 | 标题/源码: _diag/r16_builder_b_report.md | 内嵌 SHA256=44acd2d0ebbf95c6e3755ee8b88b15724cb74d7e664d77b7ae13c67f20e3053b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 67534-67901（含首尾）| ~26831 字节 | 标题/源码: _diag/r16_builder_c_audit.md | 内嵌 SHA256=eccbe168726f2b9a1213370b955561fab788ea755a1f1badb456316e89ea988e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 67902-68185（含首尾）| ~21267 字节 | 标题/源码: _diag/r16_builder_c_report.md | 内嵌 SHA256=836ae064a32c7b2d119976b314fb3fc9905f3a43036dbf1fd4adee8d4808909c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 68186-68587（含首尾）| ~38279 字节 | 标题/源码: _diag/r16_builder_d_audit.md | 内嵌 SHA256=a8ccf63713c51f4662d53fcd0593686b993f61282b14c6e3459860765148d374
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 68588-68931（含首尾）| ~26775 字节 | 标题/源码: _diag/r16_builder_d_report.md | 内嵌 SHA256=087c379e4945fe4fb0a8a5e66d6c6a21818754036e71f12b2f764ff00651b200
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 68932-69665（含首尾）| ~72920 字节 | 标题/源码: _diag/r16_critic_report.md | 内嵌 SHA256=4ea1203c69e3b79f1cfc8d1a20c92f34035990c2917f3a2a7bea9186873681fb
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 69666-69721（含首尾）| ~5443 字节 | 标题/源码: _diag/r5_summary.md | 内嵌 SHA256=87e79a9655e31b5bbe0ac3fa45cafb145fc55ad21d829deeb9f3170835d107af
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 69722-70126（含首尾）| ~37777 字节 | 标题/源码: _diag/r7_b1_report.md | 内嵌 SHA256=9b72ea6e3720351dd67e3d2f76bb5ad541a70fc47549b775f1a80c6ded032cb0
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 70127-70546（含首尾）| ~27263 字节 | 标题/源码: _diag/r7_b2_report.md | 内嵌 SHA256=4ed8f159a3f5bfa597aba56f533ca245bc140d92c4511480525b5fe1adbb56e1
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 70547-70773（含首尾）| ~20665 字节 | 标题/源码: _diag/r7_b3_report.md | 内嵌 SHA256=de39b3fefa79add6166f43e2b4ecf01e14a21384bbacac4aefc75b058dadf103
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 70774-71053（含首尾）| ~25580 字节 | 标题/源码: _diag/r7_b4_report.md | 内嵌 SHA256=e53a1b787c81ab5591cb547158d8310559c6708274d73c04d44ffc2c55641a1e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 71054-71365（含首尾）| ~27328 字节 | 标题/源码: _diag/r7_b5_report.md | 内嵌 SHA256=fff74af3b7095c5b96c0c0df072f1b98eee1782698beadeee3acc9516bbb50b3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 71366-71657（含首尾）| ~53994 字节 | 标题/源码: _diag/r7_critic_report.md | 内嵌 SHA256=029f937e078f2f3336cdbef49afc73de82e6ce3c807ecb5d2945296d9b56b36d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 71658-71813（含首尾）| ~15365 字节 | 标题/源码: _diag/r8_acceptance_summary.md | 内嵌 SHA256=8fb1859ed81cae091d5d2a4ea931f60fae1a814e97ea651554ffe6365b79a535
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 71814-72622（含首尾）| ~58107 字节 | 标题/源码: _diag/r8_b1_report.md | 内嵌 SHA256=6f9ad5759393d9be1dc3fd9a8c6dcda13c65059298a02e8c0426a9ff3760c10c

## 起始时先写一行（便于续作）
`START\tunit_18\t<当前时间>`

# 阅读分片任务 unit_19（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_19.md`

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


## 本分片条目（共 32 条，总 679301 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 72623-72894（含首尾）| ~26899 字节 | 标题/源码: _diag/r8_b2_gs_audit_report.md | 内嵌 SHA256=0baf8e3d49d98352b108fe921316dea2025ea3f4007bc8b13dca601b0ca4ad82
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 72895-73248（含首尾）| ~34185 字节 | 标题/源码: _diag/r8_b3_vu1_report.md | 内嵌 SHA256=d1f0b2e477dc9166d9c0e7b83801d16b66e110ce95d8eee51988d23fb5c0df4e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 73249-73636（含首尾）| ~36179 字节 | 标题/源码: _diag/r8_b4_dma_report.md | 内嵌 SHA256=daf0178cc77873f55d64edf491980db45aa2986df75eeda672fe28a94c3d0afb
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 73637-74277（含首尾）| ~40792 字节 | 标题/源码: _diag/r8_b5_report.md | 内嵌 SHA256=2f47e7473b9c3fef41c080e2fd1e03dcfe662a01037f025919d06aa432093472
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 74278-74819（含首尾）| ~73251 字节 | 标题/源码: _diag/r8_critic_report.md | 内嵌 SHA256=fa07b73e39cdc250153646fe242e36cce98e395150322e9a7dffff8011501949
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 74820-75034（含首尾）| ~19752 字节 | 标题/源码: _diag/r8_full_part1.md | 内嵌 SHA256=3fb63d2f77b3e928c25ce66bc10b0ea2273ac794f882e0d28cd4b26fc5a5dde9
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75035-75178（含首尾）| ~16387 字节 | 标题/源码: _diag/r8_full_part10.md | 内嵌 SHA256=299006df5775bb86f13102dc59da04c2f398beb4c3417af8197d3db2d66a941a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75179-75304（含首尾）| ~11188 字节 | 标题/源码: _diag/r8_full_part11.md | 内嵌 SHA256=c587b9c6760b017b98a23d6b582c74cfb9bcac08d617844a57bffdc4ab51ed64
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75305-75374（含首尾）| ~7242 字节 | 标题/源码: _diag/r8_full_part12.md | 内嵌 SHA256=a5f61521bb612b837a0c38ed6103167818bfbbca70ead1e0dce3382301fbf31c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75375-75481（含首尾）| ~9528 字节 | 标题/源码: _diag/r8_full_part13.md | 内嵌 SHA256=0a0354710c51743782700d1bd89bfc86bc95f8fc0b71bce2da50a3985b6f8838
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75482-75537（含首尾）| ~5962 字节 | 标题/源码: _diag/r8_full_part14.md | 内嵌 SHA256=eb05f62547b0a3e312769370a9292de593ecf14c3cce2b122f8f4b383b02c6b1
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75538-75632（含首尾）| ~6342 字节 | 标题/源码: _diag/r8_full_part15.md | 内嵌 SHA256=793dc3fab0f9bc612b149b90eac902aceac711699a716bbc212caf396d94a734
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75633-75713（含首尾）| ~10337 字节 | 标题/源码: _diag/r8_full_part16.md | 内嵌 SHA256=6797660b8ad4320d13d4a76dc33223e54eabdf995692d99e41d5057e3f7017da
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75714-75870（含首尾）| ~8512 字节 | 标题/源码: _diag/r8_full_part17.md | 内嵌 SHA256=4d5531bb9b887afd7f6c4353dc21ac31d535d4a811258eea3bcf41ddb0d8f9ac
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75871-75912（含首尾）| ~7642 字节 | 标题/源码: _diag/r8_full_part18.md | 内嵌 SHA256=9587494152607e0a01a35322e5e220c3a8bf82372a055d6ecc5a1265484f2d15
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75913-75942（含首尾）| ~5818 字节 | 标题/源码: _diag/r8_full_part19.md | 内嵌 SHA256=502d3ba249a0dc4f00a2ccf97066afd43b9e720278178b20a1cb7405912fd855
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 75943-76258（含首尾）| ~28746 字节 | 标题/源码: _diag/r8_full_part2.md | 内嵌 SHA256=a2ae316c3102c667cf8190874dcb6ee688f120e106a48f5a3e9358199317cff0
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 76259-76292（含首尾）| ~6480 字节 | 标题/源码: _diag/r8_full_part20.md | 内嵌 SHA256=6c444561e467a7d1976ce01fd7a1f5bc877221204cc8832281d66f3c75227905
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 76293-76314（含首尾）| ~3195 字节 | 标题/源码: _diag/r8_full_part21.md | 内嵌 SHA256=5bce0058825de511ddeb09239849b1f415ac0c71b2dded3bd68d3eecc388b69f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 76315-76517（含首尾）| ~16347 字节 | 标题/源码: _diag/r8_full_part3.md | 内嵌 SHA256=7967065cd6fa82993f32d785aebed6a9bdbf10352f8af7521d59cea022c34936
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 76518-76725（含首尾）| ~25471 字节 | 标题/源码: _diag/r8_full_part4.md | 内嵌 SHA256=c0cde63ac5a5bb3e1b2871c4340d8201e9ecd80c55d27dbe9558121f38c8d937
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 76726-76940（含首尾）| ~22070 字节 | 标题/源码: _diag/r8_full_part5.md | 内嵌 SHA256=71fa954876755561b5abdf7ed0e3560b4f03b2bd5de3f3a01c81e02fb465a936
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 76941-77242（含首尾）| ~18258 字节 | 标题/源码: _diag/r8_full_part6.md | 内嵌 SHA256=dcd28e7135085f813f68d95cb62baa6b78b19d2092f2c671f73fa6d2067bd80c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 77243-77366（含首尾）| ~18095 字节 | 标题/源码: _diag/r8_full_part7.md | 内嵌 SHA256=0fc27eff691233429887a0560c457943c87f83e0d0153ce4ac005847d8ae2551
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 77367-77475（含首尾）| ~15543 字节 | 标题/源码: _diag/r8_full_part8.md | 内嵌 SHA256=2048403a7bbd1d22ff3cf2007dc5fc02b0508cadf901b4f428e01786ea22be2b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 77476-77587（含首尾）| ~12918 字节 | 标题/源码: _diag/r8_full_part9.md | 内嵌 SHA256=546507ad2202bbcdde3677b0aa1f3727ef475a0bcaebf1b7e4e78e7126b7c54a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 77588-77731（含首尾）| ~13202 字节 | 标题/源码: _diag/r8_hwrt_m1_design.md | 内嵌 SHA256=49831807d90066468a05cee38bb1cfc764f066fa039cc4ba30dc60dba3eb6364
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 77732-78329（含首尾）| ~48868 字节 | 标题/源码: _diag/r9_b1_report.md | 内嵌 SHA256=a0e9a5f93616695ab640af1cac5764a29d01ef57a734c901b91342479ff87854
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 78330-78689（含首尾）| ~32079 字节 | 标题/源码: _diag/r9_b2_report.md | 内嵌 SHA256=3c131e0a0ca9605fcdc90a42a4f07f65be02887e820645bf96dcf63bb58aaa87
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 78690-78957（含首尾）| ~28869 字节 | 标题/源码: _diag/r9_b3_report.md | 内嵌 SHA256=4ff043e586b1d98853c3f942ed2a044955fd42a513d064e6b3de7e06e429c3ad
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 78958-79249（含首尾）| ~26565 字节 | 标题/源码: _diag/r9_b4_report.md | 内嵌 SHA256=58493aae3c7f858fc1b1d55246e52df5bb2deb59ccec4a7d1d9e4560d38ce095
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 79250-79738（含首尾）| ~42579 字节 | 标题/源码: _diag/r9_b5_report.md | 内嵌 SHA256=01a8e1cece8c4a04d302bd3d31c6b06f5ae7c49c8cc3fadc9ecf0114404ffa56

## 起始时先写一行（便于续作）
`START\tunit_19\t<当前时间>`

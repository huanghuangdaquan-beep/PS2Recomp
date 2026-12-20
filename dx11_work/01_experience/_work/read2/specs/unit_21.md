# 阅读分片任务 unit_21（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_21.md`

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


## 本分片条目（共 28 条，总 522537 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86983-87342（含首尾）| ~54085 字节 | 标题/源码: _diag/r9_g2_c1_review_g1.md | 内嵌 SHA256=e133fb5bd2eda02771da22bd245262067f4d85557ed826f13b6e601b8409c24a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 87343-87392（含首尾）| ~5458 字节 | 标题/源码: _diag/r9_g2_c1_skipscissor_prompt.md | 内嵌 SHA256=708342bdbcf1146e7c7e87713daad9024d8761a4b422115cc9a74ba2159fe206
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 87393-87420（含首尾）| ~2060 字节 | 标题/源码: _diag/r9_g2_c1_skipscissor_reply.md | 内嵌 SHA256=eddfaac5d05fa8edb9c4c437a70bda3d1eed090fbbdfbeab05766ea030b8dc86
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 87421-87653（含首尾）| ~17267 字节 | 标题/源码: _diag/w10_report.md | 内嵌 SHA256=4a1b01020e36dede58c0e19e1e7de896994d99f73ef2793429dfcec1899d2898
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 87654-87910（含首尾）| ~20120 字节 | 标题/源码: _diag/w11_report.md | 内嵌 SHA256=851b763ba1f25eacfb763721feb07bb5e28160ab1ac93d908ae5be6423cb4659
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 87911-88119（含首尾）| ~25055 字节 | 标题/源码: _diag/w12_report.md | 内嵌 SHA256=1ef8c270d5736fe560cd31be5219d1fcda74cbc2772d67b6ff488dd5d4d08417
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 88120-88632（含首尾）| ~41534 字节 | 标题/源码: _diag/w1_doc.md | 内嵌 SHA256=458bc2b6714a9abd94d9f27cb8965942bdb3e6bc70711bb75331a1a176ef2400
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 88633-88846（含首尾）| ~20647 字节 | 标题/源码: _diag/w1_report.md | 内嵌 SHA256=4877553f33a542234579f668daed0e5058aa5f36e20d819688492f10415f8e65
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 88847-89330（含首尾）| ~37714 字节 | 标题/源码: _diag/w2_doc.md | 内嵌 SHA256=0085596c6957a826cae0db72f217eac17048337edd2423dd8d549187c9f6b29d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 89331-89502（含首尾）| ~16967 字节 | 标题/源码: _diag/w2_report.md | 内嵌 SHA256=b31c2b4ed29db1d611bb345aaeed76df1565f45f34db3dbd86ad538ce6c2f779
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 89503-90088（含首尾）| ~43697 字节 | 标题/源码: _diag/w3_doc.md | 内嵌 SHA256=11cfb89be58a076a7fbf08febadce65199159701cf28c30aacb7a59e46e61229
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 90089-90261（含首尾）| ~18465 字节 | 标题/源码: _diag/w3_report.md | 内嵌 SHA256=76bdf3fbdee6560ec44e445b94fd86755d13dce0639a0370c3ce8e113547633e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 90262-90623（含首尾）| ~29942 字节 | 标题/源码: _diag/w4_doc.md | 内嵌 SHA256=bf9ce500c4359b71f579824f161f0360eb16dd6c69a5b31293b6bf0411076170
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 90624-90779（含首尾）| ~15807 字节 | 标题/源码: _diag/w4_report.md | 内嵌 SHA256=52ca979ae41f463b076228f1df8a4b6ac9595039b33549ce7f25bface6a98468
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 90780-91051（含首尾）| ~27816 字节 | 标题/源码: _diag/w5_report.md | 内嵌 SHA256=31c77ca6c120a7a29b6ea1473fe0b3b2d515054adca18df68944842a8a402e3c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 91052-91394（含首尾）| ~15350 字节 | 标题/源码: _diag/w6_report.md | 内嵌 SHA256=ec99942c20ee15a45cecfa49c1c687033adc25e98b579445dc3e0008c0cf75fd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 91395-91608（含首尾）| ~16782 字节 | 标题/源码: _diag/w7_report.md | 内嵌 SHA256=831463b06f384d3eb90f8921839830748ccd8c118e3f7404c16f4a51ec54c6c5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 91609-91768（含首尾）| ~17997 字节 | 标题/源码: _diag/w8_report.md | 内嵌 SHA256=4b642ed0485441f4046bb7f2861d7bcb368c31a81da9fcc767ba68dade40781a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 91769-92053（含首尾）| ~16883 字节 | 标题/源码: _diag/w9_report.md | 内嵌 SHA256=b3314899b40ea60f6cd000881282085950825f85804822a56a2f73542efdb71f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 92054-92268（含首尾）| ~12904 字节 | 标题/源码: ApeEscape3_Recomp/docs/superpowers/plans/2026-11-27-enhanced-graphics-stage1.md | 内嵌 SHA256=728971031405d12f3a384ec5cb9d90ffcda462815991ab150e7ca2300e68b43e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 92269-92465（含首尾）| ~12575 字节 | 标题/源码: ApeEscape3_Recomp/docs/superpowers/plans/2026-11-28-scenery-shadows.md | 内嵌 SHA256=61b2359ead6cb2d8b8dfa98a9b2e6d6155dfe400f06c9e970799707404f1a7bd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 92466-92533（含首尾）| ~4309 字节 | 标题/源码: ApeEscape3_Recomp/docs/superpowers/plans/2026-12-05-true-darkness.md | 内嵌 SHA256=45e0c2848f17976066cee9e67d53b7c27f9687a9d92b727b67bbc1d0c10beb3f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 92534-92988（含首尾）| ~29916 字节 | 标题/源码: ApeEscape3_Recomp/docs/superpowers/specs/2026-11-27-enhanced-graphics-design.md | 内嵌 SHA256=7db63d936a44c66c59a57e52e1dee6d48648a507bd3356bd7cb5f080ac9524fb
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 92989-93030（含首尾）| ~2090 字节 | 标题/源码: ApeEscape3_Recomp/docs/superpowers/specs/2026-11-27-level-select-widescreen-design.md | 内嵌 SHA256=7d8ed61046c6da9250472f6e5503b86aad79e5b2d6d8e0d231e9c64f7d9a2075
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 93031-93167（含首尾）| ~7764 字节 | 标题/源码: ApeEscape3_Recomp/docs/superpowers/specs/2026-11-28-scenery-shadows-design.md | 内嵌 SHA256=fb6afec6f4a71723a8db604eaf4b592d670bb340c2fb19c0f603cb851d0581fd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 93168-93186（含首尾）| ~1138 字节 | 标题/源码: ApeEscape3_Recomp/docs/superpowers/specs/2026-12-04-effects-ready-design.md | 内嵌 SHA256=254b5fef2d840c62448d7a211b70e4030b05fb713bfa93c02c290bad136396c6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 93187-93281（含首尾）| ~6295 字节 | 标题/源码: ApeEscape3_Recomp/docs/superpowers/specs/2026-12-05-true-darkness-design.md | 内嵌 SHA256=7621711671db2b6c214fa4ea56fa1012b9e571a588320fc3f363a88c407d23cd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 93282-93317（含首尾）| ~1900 字节 | 标题/源码: ApeEscape3_Recomp/docs/superpowers/specs/2026-12-07-f1-panel-and-controllers-design.md | 内嵌 SHA256=7785c22c06cc72111684b935db2a72d060c60431ebb1ebfc4b55dcc14245d011

## 起始时先写一行（便于续作）
`START\tunit_21\t<当前时间>`

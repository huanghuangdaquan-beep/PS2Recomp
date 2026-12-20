# 阅读分片任务 unit_09（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_09.md`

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


## 本分片条目（共 17 条，总 676675 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 1478-1632（含首尾）| ~11343 字节 | 标题/源码: DX11渲染后端技术文档.md | 内嵌 SHA256=9a22ed909afcc4025a70bccb48894cc33137862dc1df778db5587d7506bee46a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 1633-1926（含首尾）| ~20635 字节 | 标题/源码: 亚洲版适配与构建技术文档.md | 内嵌 SHA256=6813a2b79f262ce4aa1998aecd7c11acd9e6992ab1043c544d9fb3e8a91c962d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 1927-2159（含首尾）| ~38656 字节 | 标题/源码: 第10轮蜂群优化任务书（G0修订2版）.md | 内嵌 SHA256=e1b2948bf41416b4cd0d852294d852d2f47dd7bc4685387fa4388d8264b5d7f6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 2160-2386（含首尾）| ~29571 字节 | 标题/源码: 第10轮蜂群优化任务书（G0修订版）.md | 内嵌 SHA256=6ac1b5adc70b7b109a9ac5e6ca7b7ac078816663831dd48654530770a572069b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 2387-2624（含首尾）| ~23740 字节 | 标题/源码: 第10轮蜂群优化任务书（阶段1草案·待总指挥诊断）.md | 内嵌 SHA256=7ac50b668c483b108a710fa46182e42be89bfa7528ab6930086cd276f628a2b7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 2625-2750（含首尾）| ~17237 字节 | 标题/源码: 第11轮蜂群优化任务书（G0定稿·待总指挥签字）.md | 内嵌 SHA256=73702aa1703766df0903d73ab064ef8b036c6ff9dd8e1ecc6fec9779432909d5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 2751-2896（含首尾）| ~16988 字节 | 标题/源码: 第11轮蜂群优化任务书（阶段1草案·待总指挥诊断）.md | 内嵌 SHA256=e368451a1b7ee1c06fbb7f8477157000f43b125eebce9ebf67620c3b31aa1625
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 2897-3166（含首尾）| ~35855 字节 | 标题/源码: 第7轮蜂群优化任务书.md | 内嵌 SHA256=e937a400619e709e6315577c7acb28d5fb7e6e207ada5380e22dea154ffdbd19
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 3167-3370（含首尾）| ~33262 字节 | 标题/源码: 第8轮蜂群优化任务书.md | 内嵌 SHA256=e3f969ed0910f70e4a99ef7c5315f873e560bdbf9efc95a3addad83f10a5a6aa
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 3371-5998（含首尾）| ~272806 字节 | 标题/源码: 第8轮蜂群性能优化完整报告.md | 内嵌 SHA256=202b8dda9ae631bd090cc4cc44801e02437e97f752bc20b5527b8e05b6d7e5dd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 5999-6205（含首尾）| ~20688 字节 | 标题/源码: 第9轮G1呈报与G2任务书（草案）.md | 内嵌 SHA256=7cafaf42f55ecb7b438115f4e609737b5fff0112c1c16ff311d2c7c0ec3c2d8f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 6206-6381（含首尾）| ~18386 字节 | 标题/源码: 第9轮蜂群优化任务书.md | 内嵌 SHA256=2ff0dc5cec3ee9aad71d62f9a55cbb9bbf9ecb03a0ae0b01332aa41341adfed9
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 6382-6446（含首尾）| ~2942 字节 | 标题/源码: 部署进度与后续步骤.md | 内嵌 SHA256=0c7140e1e0f2c16d37bcd46925b85781f5befc83ef7dcf01530168b215deb950
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 6447-7413（含首尾）| ~45067 字节 | 标题/源码: 参考修复/ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md | 内嵌 SHA256=333d3434f5ef44f3fef420aadcc6ebc1d070f4aae5607f66df1462bc1920ac85
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 7414-7627（含首尾）| ~20583 字节 | 标题/源码: 参考修复/修复说明.md | 内嵌 SHA256=df02938915b78b372c8dc3d14acf25b1204ce729bc7286fb23e0252d10d4589d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 7628-8008（含首尾）| ~28714 字节 | 标题/源码: 参考修复/新版参考MD(v2)审查报告.md | 内嵌 SHA256=9612e9d03d6d9900c4cfe8e9edeeb7ba009030b9ef894cfac75927a8beee9a60
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 8009-8342（含首尾）| ~40202 字节 | 标题/源码: 审查结果/参考MD与项目差异审查.md | 内嵌 SHA256=cc2ca579deb18713b64d49a4f2e404ede494f30fe50f7c4b5a42aa6712a47334

## 起始时先写一行（便于续作）
`START\tunit_09\t<当前时间>`

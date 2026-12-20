# 阅读分片任务 unit_13（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_13.md`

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


## 本分片条目（共 52 条，总 698804 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 28887-28977（含首尾）| ~15622 字节 | 标题/源码: _diag/agx_diary_round8.md | 内嵌 SHA256=6341b4a585fb5037c16f8ebde973f08228d86acd1625ea5e49618ab649157619
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 28978-28985（含首尾）| ~458 字节 | 标题/源码: _diag/agx_prompt_continue.md | 内嵌 SHA256=e083bc1afa3268a5f6769c26d3296db88fc5b650eee45316f99ee71ae4139428
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 28986-29058（含首尾）| ~10592 字节 | 标题/源码: _diag/agx_prompt_r9_step0.md | 内嵌 SHA256=03ce881bb2677ebb464a5adfa5443db14823d121f1e2e7f1da2be302a94a66cd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29059-29200（含首尾）| ~13550 字节 | 标题/源码: _diag/agx_prompt_r9_step1.md | 内嵌 SHA256=ef1ed0d188551ac18ca21b119cf2f1a75e235628eaa0dd9bd1fa68fcbc3231fc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29201-29226（含首尾）| ~2386 字节 | 标题/源码: _diag/agx_prompt_r9_vc_ringcrash.md | 内嵌 SHA256=1eb435801327e9b8afb63d2f8753665150d7103429213edce8a6f9550b94160f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29227-29259（含首尾）| ~4783 字节 | 标题/源码: _diag/agx_prompt_round7.md | 内嵌 SHA256=2b4002ee7d0348675b4e626a447a8aa4121f200a487e95c09b99293c1eb39d41
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29260-29273（含首尾）| ~2585 字节 | 标题/源码: _diag/agx_prompt_round7b.md | 内嵌 SHA256=84d4244eb4d05b073192e39874841ec7d112cf070b2248ef55d1037f05a26978
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29274-29284（含首尾）| ~1214 字节 | 标题/源码: _diag/agx_prompt_round8b.md | 内嵌 SHA256=848ab939221ffac66bf89fb74937473c82cddb23c29d48aff8f96e53006101c3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29285-29302（含首尾）| ~3221 字节 | 标题/源码: _diag/agx_prompt_round9_code.md | 内嵌 SHA256=a2bbe9e8ba41f880e94372b03bc2bb74e42dfe79ff9cd7d705ff1b1bf4a2ec40
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29303-29310（含首尾）| ~809 字节 | 标题/源码: _diag/agx_prompt_round9_continue.md | 内嵌 SHA256=4e80c4c30b07794b250a0a018329ec0f3c9f52fc695ccd4c6054ebdbb4680e29
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29311-29381（含首尾）| ~7392 字节 | 标题/源码: _diag/agx_reply_r9_step0.md | 内嵌 SHA256=c9ba98708972222d52fb6fd78a2def0f7ff171074d376944bee67b592ab8ac0a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29382-29431（含首尾）| ~5761 字节 | 标题/源码: _diag/agx_reply_r9_step1.md | 内嵌 SHA256=640acb62f2588778b157f7536243d4adead058226ea8eb36038e44b6b87eb419
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29432-29467（含首尾）| ~2393 字节 | 标题/源码: _diag/agx_reply_r9_vc_ringcrash.md | 内嵌 SHA256=097cc30eb48bb03ba3ef366ec66a15f7565b51198a579067b35667e0f0b1e01e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29468-29581（含首尾）| ~12435 字节 | 标题/源码: _diag/agx_reply_round7.md | 内嵌 SHA256=7fa8a43d3f6d610b02a1ef93c9080cec05ff359e20cbba6d71136fb2384c2d06
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29582-29672（含首尾）| ~9021 字节 | 标题/源码: _diag/agx_reply_round7b.md | 内嵌 SHA256=0be00c213c015fbba79b580ee8a30da10837e6ee3bb1f33e0b78e656673bce08
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29673-29766（含首尾）| ~11931 字节 | 标题/源码: _diag/agx_reply_round8_neon.md | 内嵌 SHA256=adc8b2bb20a455b445548e039acaf07d41bcf4775cb98340a2060d60aba35770
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29767-29892（含首尾）| ~13340 字节 | 标题/源码: _diag/agx_reply_round8_neon_final.md | 内嵌 SHA256=94eefb967986ee7e7aa0fa4b4db77100728164bb20353d1b86aef0fc261abfa0
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29893-29940（含首尾）| ~4543 字节 | 标题/源码: _diag/agx_reply_round8_neon_true.md | 内嵌 SHA256=47ad1d87235b02a6bf83f44304167b93ba83587dcc6d2c505abed0ddc81075dd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 29941-30018（含首尾）| ~8801 字节 | 标题/源码: _diag/agx_reply_round8_neon_true_cont.md | 内嵌 SHA256=3936d85b166aec96cbef22013a869461a71f826a61b46d9f66abab3c4ba11360
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 30019-30092（含首尾）| ~6723 字节 | 标题/源码: _diag/agx_reply_round8b_neon.md | 内嵌 SHA256=a10d2a7ff706c05719f4985113b803c0a41791ca8e2e4e9f912679ea08072cee
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 30093-30153（含首尾）| ~5225 字节 | 标题/源码: _diag/agx_reply_round9_code.md | 内嵌 SHA256=55d0ab8e7d579f0ee05d8aa7761a60ce0af8f7533dee2c38c23f12400880709d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 30154-30224（含首尾）| ~6994 字节 | 标题/源码: _diag/agx_reply_round9_code_cont.md | 内嵌 SHA256=3e3065d21e5b51161c32542a594513c475c3f288b3e60ee60529113869f88ce0
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 30225-30357（含首尾）| ~12279 字节 | 标题/源码: _diag/agx_reply_round9_code_final.md | 内嵌 SHA256=eae77a106e5b47bee8859e0e3de1485d820dae93b39990e9aa44b082f9258823
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 30358-31277（含首尾）| ~87650 字节 | 标题/源码: _diag/critic_report.md | 内嵌 SHA256=c44abbe978a569638c4d749b2d6be76702e6d2d6127f277963317b42390e22e8
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 31278-31550（含首尾）| ~14760 字节 | 标题/源码: _diag/critic_report_r5.md | 内嵌 SHA256=6b91b85bf734b94ac0aef5f105390fdded7af7734079fc51df23dc919c3af0dd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 31551-31875（含首尾）| ~25436 字节 | 标题/源码: _diag/opt_codegen_report.md | 内嵌 SHA256=66227c6f5f6048be2436d7d4db93a47e46821ee7ec213ac627b35004a34d0e1e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 31876-32184（含首尾）| ~39656 字节 | 标题/源码: _diag/opt_critic_report.md | 内嵌 SHA256=bcf95d6ecfe5391494d248f2844c336f76c081793a33cf2364662cf1e429b04f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 32185-32300（含首尾）| ~11135 字节 | 标题/源码: _diag/opt_dx11_report.md | 内嵌 SHA256=013cf74538603c28f98698f037097a760761e515aafdb7b09ceff01bc10d5c9b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 32301-32582（含首尾）| ~16491 字节 | 标题/源码: _diag/opt_ee_report.md | 内嵌 SHA256=86b66158f7d50cb795ceb90ae4948ed632b5e3307ecea9c27cedb6f212fd7384
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 32583-32796（含首尾）| ~19253 字节 | 标题/源码: _diag/opt_extra_report.md | 内嵌 SHA256=927425e9e47531329829698ee8a68e0d072737c1c938b64dac21acf71c2de9d4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 32797-32933（含首尾）| ~12526 字节 | 标题/源码: _diag/opt_vu_report.md | 内嵌 SHA256=7e299f7578bf28bb1391c0b2fd37e8c71ed9279fedc5e920fddfb055364d76d1
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 32934-32980（含首尾）| ~8431 字节 | 标题/源码: _diag/r10_attach/165105_0a6530_7_r10_issue_ledger.md | 内嵌 SHA256=5282e07f81fbd4f8822cf9f09d173647c085a26f1ca0cbda1ddd1c98b3e69b9a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 32981-33013（含首尾）| ~3171 字节 | 标题/源码: _diag/r10_attach/165105_0f1b27_2_r10_g0_rev2_reply_gemini.md | 内嵌 SHA256=5e7ffae8e5319b209eb41d53f16a4926e3bde2c36f6134ea47a2b3b40cb75b87
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 33014-33052（含首尾）| ~3491 字节 | 标题/源码: _diag/r10_attach/165105_28661c_4_r10_b4_g1-s1_reply_gemini.md | 内嵌 SHA256=c286ef1aa0cc341c1ad4c320444b39a0d42df943fa1622c10b5a7e93309fe581
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 33053-33286（含首尾）| ~21788 字节 | 标题/源码: _diag/r10_attach/165105_3e5896_8_r10_b4_g1-s2_evidence_v4.md | 内嵌 SHA256=e96d7d4b99929fb60b34fb8529c5c7b905567c3797cebea8268c87475648cf5c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 33287-33304（含首尾）| ~967 字节 | 标题/源码: _diag/r10_attach/165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md | 内嵌 SHA256=edcc572ee192b0012f2822febec4bb09b06019cdf069850ed1ecd185f40d9795
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 33305-33350（含首尾）| ~4535 字节 | 标题/源码: _diag/r10_attach/165105_e95ae3_6_r10_b4_g1-s2_reply_gemini.md | 内嵌 SHA256=69f3d47712862901cf8d1f813b210d5e2d1417092c93703beaa5b6e7946766d3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 33351-33377（含首尾）| ~3160 字节 | 标题/源码: _diag/r10_attach/165105_f98ea2_5_r10_b4_g1-s1_reply_gpt.md | 内嵌 SHA256=086faef8c25c7f53118a17edc0b02356fbbccc8e866eab969e8f30fecaee5d0a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 33378-33567（含首尾）| ~22885 字节 | 标题/源码: _diag/r10_attach/165352_14548c_7_r10_b1_g1-s2_evidence.md | 内嵌 SHA256=5ab99c88e6253d2a42fb2af0fdd4d365671230b8fbce93f440ac867e85f3711a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 33568-33716（含首尾）| ~23190 字节 | 标题/源码: _diag/r10_attach/165352_40d365_8_r10_b1_g1-s2_prompt.md | 内嵌 SHA256=180ce6b7a344860f308755a34ac11796819cde9b6820123f2ac55b84c6b5542f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 33717-33763（含首尾）| ~4089 字节 | 标题/源码: _diag/r10_attach/165352_8cf8b5_5_r10_b1_g1-s2_reply_gemini.md | 内嵌 SHA256=18870a366203bdc54b22afae5d11f548cf5dc7df67119a5ed5130230b12503dc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 33764-34138（含首尾）| ~33189 字节 | 标题/源码: _diag/r10_attach/165747_13d04d_6_r10_b3_g1-s2_evidence_v2.md | 内嵌 SHA256=d16cb050c923983efadaa7847b86558f6ea1ecbce71a3755c073b8b64b443d47
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 34139-34197（含首尾）| ~3913 字节 | 标题/源码: _diag/r10_attach/165747_edfe3b_5_r10_g1_baseline_snapshot.md | 内嵌 SHA256=0eb32ebba4c815eb96b63c69037c0b2dfc76e33097865ed54d92a7f82499001c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 34198-34276（含首尾）| ~5896 字节 | 标题/源码: _diag/r10_attach/165747_f76bdc_7_r10_b3_g1-s2_reply_gemini.md | 内嵌 SHA256=8c0868d741b1a54276ec7c2afc5778047140d888382a0c63db52ebe783fcb6bf
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 34277-34336（含首尾）| ~5365 字节 | 标题/源码: _diag/r10_attach/165953_e6382f_6_r10_b4_g1-s2_reply_gemini.md | 内嵌 SHA256=ac5947b92eb8fff7eb9b38772c36809b45987c33b0787a01c2f6995f39ad7b70
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 34337-34376（含首尾）| ~4159 字节 | 标题/源码: _diag/r10_attach/170312_61244d_5_r10_b1_g1-s2_reply_gemini.md | 内嵌 SHA256=67f7779fd763647b59968fa65c8a8cdc5dc4ac384b24d185489936fb1a74d293
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 34377-34558（含首尾）| ~30186 字节 | 标题/源码: _diag/r10_attach/170312_d70416_8_r10_b1_g1-s2_prompt.md | 内嵌 SHA256=c5dc9ebe73a6e7b1b05fec0dfc45883ecd7404c416cb493968a77aa2e2e26f78
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 34559-34896（含首尾）| ~38396 字节 | 标题/源码: _diag/r10_attach/170312_f8c002_7_r10_b1_g1-s2_evidence.md | 内嵌 SHA256=1a100987e971d3415c9c90b4323d49e2505d79a311f3b484d7f56e9c6fa868b7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 34897-34952（含首尾）| ~4721 字节 | 标题/源码: _diag/r10_attach/170607_43e33c_7_r10_b3_g1-s2_reply_gemini.md | 内嵌 SHA256=1fb620512655184dc4514ef9dae795db247cc4954a70edfee422dc1ef6d8fb4e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 34953-35405（含首尾）| ~41751 字节 | 标题/源码: _diag/r10_attach/170607_cb5697_6_r10_b3_g1-s2_evidence_v2.md | 内嵌 SHA256=0c5bbaf103ccd02905743f59d5c3501889f287b89a33106b530831ed43497df6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 35406-35800（含首尾）| ~38557 字节 | 标题/源码: _diag/r10_attach/171032_2e875f_6_r10_b3_g1-s2_evidence_v2.md | 内嵌 SHA256=caa37b19b672f217b0481c3ea85cf5197209b7abf91a8f69d4e4f3b8ac55acd3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 35801-35921（含首尾）| ~7999 字节 | 标题/源码: _diag/r10_attach/171032_9c101e_7_r10_b3_g1-s2_reply_gemini.md | 内嵌 SHA256=2f70393f862bea61c832d7f2e2e3cce4e52e28532549e1669e965442cdd51ce0

## 起始时先写一行（便于续作）
`START\tunit_13\t<当前时间>`

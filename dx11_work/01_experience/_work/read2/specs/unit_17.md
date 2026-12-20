# 阅读分片任务 unit_17（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_17.md`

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


## 本分片条目（共 51 条，总 687719 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 56763-57256（含首尾）| ~55654 字节 | 标题/源码: _diag/r11_b3_g1b_report.md | 内嵌 SHA256=7884b8a93fd8aa52cb8443bb0d2b3021be02175ef6582137f85df3b857804017
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 57257-58020（含首尾）| ~71051 字节 | 标题/源码: _diag/r11_b4r_g1-p0_report.md | 内嵌 SHA256=0631a6644c78c3fabef1d909b3e4124256f32f60f5404d7a694c24ae7bec6495
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 58021-58168（含首尾）| ~15022 字节 | 标题/源码: _diag/r11_b4r_g1b_align_b3.md | 内嵌 SHA256=523e55839460cbbfa06158a5228ffd482ad631423e8e384a0d4474c2b92a21f4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 58169-58234（含首尾）| ~7941 字节 | 标题/源码: _diag/r11_b4r_g1b_prompt_gemini.md | 内嵌 SHA256=ce835bd5b82cdf69a73bc84124836457badf954211fa82aa46173422076cd3ea
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 58235-58273（含首尾）| ~5129 字节 | 标题/源码: _diag/r11_b4r_g1b_reply_gemini.md | 内嵌 SHA256=5563f634302f39d7bbc2dc6c8771319c68d157697d1fc87770d83b943fe5fa49
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 58274-58552（含首尾）| ~32614 字节 | 标题/源码: _diag/r11_b4r_g1b_report.md | 内嵌 SHA256=70cfc5fc02bc7c2fac9784e6abc01dea264b7aa28b5506a650faaac35d4981ce
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 58553-58593（含首尾）| ~5592 字节 | 标题/源码: _diag/r11_b5_g1b_prompt_gemini.md | 内嵌 SHA256=0c535aa4e157ae6b5f1fc9fa3f428de0d06ac3c0d55640ff4f82783d9dda5b89
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 58594-58615（含首尾）| ~1602 字节 | 标题/源码: _diag/r11_b5_g1b_reply_gemini.md | 内嵌 SHA256=8f790471f7458f4205c622051176feef4312c7b7ea10adfb729117272dce029a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 58616-59021（含首尾）| ~24269 字节 | 标题/源码: _diag/r11_b5_g1b_report.md | 内嵌 SHA256=bd9db6a227595a2b01559219f8d6c67bcead9c4f6a1276c818cd2b2175f02402
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59022-59071（含首尾）| ~5564 字节 | 标题/源码: _diag/r11_c1_g1b_prompt_gemini.md | 内嵌 SHA256=24b43e41c772ebd1bbc1878e9e630160bf3969b77d24f9d807f46e57fb079be4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59072-59107（含首尾）| ~3787 字节 | 标题/源码: _diag/r11_c1_g1b_reply_gemini.md | 内嵌 SHA256=5561324d4eeca0183f551b2bb0be1e868b4ed7832aef2fe84d7b2190ce9ef03d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59108-59358（含首尾）| ~25017 字节 | 标题/源码: _diag/r11_c1_g1b_report.md | 内嵌 SHA256=e2793e74be649c1c7af085c7114d04f989abd3603cc0060666aec4eb153218ec
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59359-59535（含首尾）| ~22147 字节 | 标题/源码: _diag/r11_g0_prompt_gemini.md | 内嵌 SHA256=78ca14a1cdd2cbe10809046c41f3613dfd551f369f1d2dbc7aa23139fb20cb0b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59536-59573（含首尾）| ~5356 字节 | 标题/源码: _diag/r11_g0_prompt_head.md | 内嵌 SHA256=a0dca66935b4f9eb78d732a10916e8d0abe4675d9cd1c76d7e84514bbec57fe4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59574-59675（含首尾）| ~13245 字节 | 标题/源码: _diag/r11_g0_reply_gemini.md | 内嵌 SHA256=e19dd73d5e7f8434573a316400094b09d926488f845cde821e70f0912bb458f1
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59676-59824（含首尾）| ~20348 字节 | 标题/源码: _diag/r11_g0_sign_prompt_gemini.md | 内嵌 SHA256=e5275963616e4a59fc80d568258591f44a261c59aa8888403dcbf993d2481e8e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59825-59854（含首尾）| ~3303 字节 | 标题/源码: _diag/r11_g0_sign_prompt_head.md | 内嵌 SHA256=27adb6c2f2672387ccb519a074cf77d88ef92047374ac05b6641d0be363682c5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59855-59907（含首尾）| ~5209 字节 | 标题/源码: _diag/r11_g0_sign_reply_gemini.md | 内嵌 SHA256=d6c80e7062dd56dffb10e9182284300e7af33123150ff1b2fdcd50b28a96c7cd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59908-59915（含首尾）| ~788 字节 | 标题/源码: _diag/r11_g1a_cont_prompt_gemini.md | 内嵌 SHA256=f67998db15f8fc5a718452b143cecd5069cf1d5710dd6654a027565c2235f6b7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59916-59927（含首尾）| ~428 字节 | 标题/源码: _diag/r11_g1a_cont_reply_gemini.md | 内嵌 SHA256=629b2c7ef942c915aeb86f4917aaf6b0945eebcec7fea66bc67d89a6acec4d8a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 59928-60016（含首尾）| ~13950 字节 | 标题/源码: _diag/r11_g1a_prompt_gemini.md | 内嵌 SHA256=a243be5874c1534a9f216a31fb230519e77c13c4978b20696ebfa3259a59a0bb
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60017-60044（含首尾）| ~2312 字节 | 标题/源码: _diag/r11_g1a_reply_gemini.md | 内嵌 SHA256=e29253be10f0b274d7cc131b0e40499d519cefd3acb1cbbd94321d8cd6be5b98
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60045-60056（含首尾）| ~431 字节 | 标题/源码: _diag/r11_g1a_resume2_reply_gemini.md | 内嵌 SHA256=8894229a2d5629d27471f9096dc95407aca561fd6a7b747c51cec5addc5f7435
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60057-60108（含首尾）| ~5726 字节 | 标题/源码: _diag/r11_g1a_resume3_reply_gemini.md | 内嵌 SHA256=8b48ff0c28fd90a34020b98e0511ecde371a1ea64d77a0b175edc655b4735132
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60109-60132（含首尾）| ~1896 字节 | 标题/源码: _diag/r11_g1a_resume4_prompt_gemini.md | 内嵌 SHA256=b73d9a268f6fa5773f018c388c0bee3b6303d770a806f03d5cb902730d61c9db
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60133-60154（含首尾）| ~2315 字节 | 标题/源码: _diag/r11_g1a_resume4_reply_gemini.md | 内嵌 SHA256=4a69b1e9b2408aa4c3b3e4feed8795f5a51f6cf0bf399b761a47016b2bf1a5a4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60155-60186（含首尾）| ~4315 字节 | 标题/源码: _diag/r11_g1a_resume_prompt_gemini.md | 内嵌 SHA256=c5c0851ea1ab77b9998ccffc32c8eba491152a127fcf9df62c87b9a08d277e07
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60187-60198（含首尾）| ~430 字节 | 标题/源码: _diag/r11_g1a_resume_reply_gemini.md | 内嵌 SHA256=ccd439e459904d510e76f4b108a363898aedf9c32cda4e0850e46baa2ecb46c9
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60199-60222（含首尾）| ~3128 字节 | 标题/源码: _diag/r11_g2_ask1_prompt_gemini.md | 内嵌 SHA256=16ff38cd57167c0d713cee32545d9c428a0cf7dfbd8f375afe7c905d23507f8b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60223-60256（含首尾）| ~3969 字节 | 标题/源码: _diag/r11_g2_ask1_reply_gemini.md | 内嵌 SHA256=397a372e1fbe12df1f7d16725313d59cf948090f2e8bc9bcce01daa57291e4e8
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60257-60295（含首尾）| ~3650 字节 | 标题/源码: _diag/r11_g2_ask2_prompt_gemini.md | 内嵌 SHA256=0e1ba05f298e773dcc1be2825f8464f2cd29bd22dd65fa304677b1a9cc18550f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60296-60324（含首尾）| ~2726 字节 | 标题/源码: _diag/r11_g2_ask2_reply_gemini.md | 内嵌 SHA256=d1e296e7b26faae28663139d8b14172784c4a0ca40271818743c8c84decb77a5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60325-60332（含首尾）| ~555 字节 | 标题/源码: _diag/r11_g2_ask2_resume_prompt_gemini.md | 内嵌 SHA256=7eb72cc0874e2a0536a0d8cd143e62455d3d0706cb3d38f660aed049837dca44
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60333-60355（含首尾）| ~1793 字节 | 标题/源码: _diag/r11_g2_ask2_resume_reply_gemini.md | 内嵌 SHA256=52cf77117e59973540669f9b096cf829cd90a1361c7211acc3a2b06b8803cc4d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60356-60369（含首尾）| ~1460 字节 | 标题/源码: _diag/r11_g2_ask3_prompt_gemini.md | 内嵌 SHA256=d8b4fa4bf1ec206b2ee9b10f9c7a7063316bdbe2c1d475c66d4c04aed71aaef6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60370-60398（含首尾）| ~2226 字节 | 标题/源码: _diag/r11_g2_ask3_reply_gemini.md | 内嵌 SHA256=c0ced7a4fe7aa7cb217d306904bbd5bdaee5f1aad444138028ca73365fce62e5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60399-60564（含首尾）| ~27545 字节 | 标题/源码: _diag/r11_gate_ledger.md | 内嵌 SHA256=4a62a2beafbc8a68582a2751bbd2aec28b8de3916528cb95be33736b637de93c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60565-60658（含首尾）| ~8009 字节 | 标题/源码: _diag/r12_survey_report.md | 内嵌 SHA256=e0fd5d9e01290c44b773da97cb4d577902968272faaaf99abf55de1cc57b2398
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60659-60729（含首尾）| ~6680 字节 | 标题/源码: _diag/r13_phase0_report.md | 内嵌 SHA256=67826fd2c8065430a59a626c6a060f7547cab7392dc088768df9c70da2c85f4a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 60730-62598（含首尾）| ~93317 字节 | 标题/源码: _diag/r13_phase0_source_extract.md | 内嵌 SHA256=c226182dcf1104047d3eab62b8f365a2beab088023fd6f6e5932474857a2ed0b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 62599-62702（含首尾）| ~8566 字节 | 标题/源码: _diag/r15_builder_a_batch2_audit.md | 内嵌 SHA256=d8fd80e11e933ee6e14f92506f35431ce43a9454bebc00c838dac6b53e1ea816
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 62703-62829（含首尾）| ~7672 字节 | 标题/源码: _diag/r15_builder_a_batch2_report.md | 内嵌 SHA256=9beae9d06f4c404387e9aee94f2f8e7491b973343cdcd4e3153a11676c453b93
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 62830-63054（含首尾）| ~19916 字节 | 标题/源码: _diag/r15_builder_a_report.md | 内嵌 SHA256=dfef5600528fa3ea319f716d4b07e29fd18d76c615b9cb969952ab890401dbfa
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 63055-63352（含首尾）| ~20660 字节 | 标题/源码: _diag/r15_builder_b_batch2_audit.md | 内嵌 SHA256=06a643207a26a97428febd7cd6dd17cbb967cdba25460b7fd59168e34a50dc5a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 63353-63524（含首尾）| ~12434 字节 | 标题/源码: _diag/r15_builder_b_batch2_report.md | 内嵌 SHA256=693f12da50e585514c8a52cc3edba84fe47631f389dac12bf287f5d964464808
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 63525-63709（含首尾）| ~13610 字节 | 标题/源码: _diag/r15_builder_b_report.md | 内嵌 SHA256=b81f1982e4335550012f434b08138d38ab8bc688fbac17ba3f579d585126c842
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 63710-63929（含首尾）| ~19319 字节 | 标题/源码: _diag/r15_builder_c_batch2_audit.md | 内嵌 SHA256=2bf175ae9332de3b1aee953ae0c7ee7de33db40a2896840c22cbd87a4336567b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 63930-64162（含首尾）| ~14599 字节 | 标题/源码: _diag/r15_builder_c_batch2_report.md | 内嵌 SHA256=8960d6ba39e7175a0d33101d6bb9aba53ea6b14a412f20396d0ac88aa81cf0b3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 64163-64347（含首尾）| ~13912 字节 | 标题/源码: _diag/r15_builder_c_report.md | 内嵌 SHA256=d0d394cfe6e9ebf66bf09302649bfc72dcaf9c947e54febae5e855a0b481f8fe
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 64348-64828（含首尾）| ~30024 字节 | 标题/源码: _diag/r15_builder_d_batch2_audit.md | 内嵌 SHA256=c581b0c45db0068926d5a98a3fb64e9bf0ce2b6bd7945bd58734c289448f6648
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 64829-65084（含首尾）| ~16508 字节 | 标题/源码: _diag/r15_builder_d_batch2_report.md | 内嵌 SHA256=b3a8d105770dadc587e60d3e7a1e1a0da764765324aaabf4dea3e2678d33887d

## 起始时先写一行（便于续作）
`START\tunit_17\t<当前时间>`

# 阅读分片任务 unit_20（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_20.md`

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


## 本分片条目（共 66 条，总 672330 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 79739-80317（含首尾）| ~83197 字节 | 标题/源码: _diag/r9_c1_review_g1.md | 内嵌 SHA256=f48d42a4a185fc5a6b0f66d8ebb58227c0b1617fe7894ae529cdf4d2a43dcb61
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 80318-80351（含首尾）| ~3136 字节 | 标题/源码: _diag/r9_g2_b1_cmpfix_prompt.md | 内嵌 SHA256=d01dd0a6c2c1387805da258aa6a1fa2d81487b8ee7b5c717bf17bd7f8ac89802
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 80352-80396（含首尾）| ~2201 字节 | 标题/源码: _diag/r9_g2_b1_cmpfix_reply.md | 内嵌 SHA256=fac6c05d0b0746a98d7d6191d16b11aa4c43f306cf368648f9959811a8482506
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 80397-80606（含首尾）| ~10169 字节 | 标题/源码: _diag/r9_g2_b1_cmpfix_report.md | 内嵌 SHA256=48a15c17bd2f51445cf64397d8bf24700852a6c953e97770287268f82a9c9f19
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 80607-80643（含首尾）| ~1387 字节 | 标题/源码: _diag/r9_g2_b1_cmpfix_v2_prompt.md | 内嵌 SHA256=116cd8bc70aa30cea0c54f5dee1b918d17e8ac8b10c21db28919f2b896f928da
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 80644-80670（含首尾）| ~1588 字节 | 标题/源码: _diag/r9_g2_b1_cmpfix_v2_reply.md | 内嵌 SHA256=736b624b27dc65c6d2573fa32a72151fda211f211380ea2af5b409b650d06d6d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 80671-80844（含首尾）| ~10951 字节 | 标题/源码: _diag/r9_g2_b1_g15a_prompt.md | 内嵌 SHA256=a7b0c1a100505a07f43bb1a1758041a5283a920e8cf38c278bdf8169d8de992e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 80845-80885（含首尾）| ~3032 字节 | 标题/源码: _diag/r9_g2_b1_g15a_reply.md | 内嵌 SHA256=80a62a3a42569558eb966025feed5dc0f66db2fb27d0463d8717673908315ffa
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 80886-81029（含首尾）| ~18287 字节 | 标题/源码: _diag/r9_g2_b1_g15b_prompt.md | 内嵌 SHA256=c86b61e3cc26e24668aefa6fc832d3773df0c1c7881ca2dc66a2e7877e4626a9
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81030-81071（含首尾）| ~3943 字节 | 标题/源码: _diag/r9_g2_b1_g15b_reply.md | 内嵌 SHA256=3284719fdfd3ea3893e65249cd18e32dae142c45b9d06edc276eab1cb194d1ed
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81072-81498（含首尾）| ~44154 字节 | 标题/源码: _diag/r9_g2_b1_m2_design.md | 内嵌 SHA256=e7222e5f6bca8b210893f01c64034c6fc5519241d8c030d07aef0724ccaabfdf
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81499-81548（含首尾）| ~5275 字节 | 标题/源码: _diag/r9_g2_b1_m2_prompt.md | 内嵌 SHA256=819a9de9eacfd2a235c11f9b11fb064198bb66822245f35be82e4b51aa50be35
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81549-81599（含首尾）| ~9700 字节 | 标题/源码: _diag/r9_g2_b1_m2_rev1.md | 内嵌 SHA256=54ae85d6a0853f240124eba1e082862887d00d8251f750d454bbe0bc60ad4c26
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81600-81630（含首尾）| ~2792 字节 | 标题/源码: _diag/r9_g2_b1_m2_rev1_prompt.md | 内嵌 SHA256=7f4774473227393cb67f65d3da5036dc751b242837f4e6c16bc8855e9518653b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81631-81666（含首尾）| ~2560 字节 | 标题/源码: _diag/r9_g2_b1_m2_rev1_reply.md | 内嵌 SHA256=7b59acb7da6c998230844a711c145f8ce8eef7f9313d6b73cfe3b171032549e5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81667-81683（含首尾）| ~1397 字节 | 标题/源码: _diag/r9_g2_b1_m2_rev2_prompt.md | 内嵌 SHA256=be40f8ba3f01195e0bd5cd3e4fa6b46cfaeea10101c5ec486492fc8a6edaed97
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81684-81708（含首尾）| ~1451 字节 | 标题/源码: _diag/r9_g2_b1_m2_rev2_reply.md | 内嵌 SHA256=f6950246cbf535306dc6ad2fcb1343c03058e8e1db3f9e2b881420aaa1b44695
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81709-81767（含首尾）| ~7124 字节 | 标题/源码: _diag/r9_g2_b1_r92_compile_prompt.md | 内嵌 SHA256=75639b26f8ba9336cd5c53cf25ba1700871f8dfce9b8d89b96522997552156e4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81768-81805（含首尾）| ~2796 字节 | 标题/源码: _diag/r9_g2_b1_r92_compile_reply.md | 内嵌 SHA256=3ba2aacd2df8194418aa7275d2eedbacf2c30bb7e468ea91fddf8e47179d52a5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 81806-82100（含首尾）| ~32321 字节 | 标题/源码: _diag/r9_g2_b1_r92_design.md | 内嵌 SHA256=dd427c4e4ffbb7ccd7d4f4b4e73f2910eca428953dc7161e7e151cc6ed0423f4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 82101-82288（含首尾）| ~9565 字节 | 标题/源码: _diag/r9_g2_b1_r92_p1_report.md | 内嵌 SHA256=82a5179aaa6a7e0d33e6c36fa6bed6f1e6b393a2dfba278f3299dca7ffdc48bf
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 82289-82358（含首尾）| ~8343 字节 | 标题/源码: _diag/r9_g2_b1_r92_prompt.md | 内嵌 SHA256=0c8b0ae0921aca8a4cb6ee6d589fbea2ee3f9947c2f7e252208b1e9cbb10faba
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 82359-82405（含首尾）| ~3534 字节 | 标题/源码: _diag/r9_g2_b1_r92_reply.md | 内嵌 SHA256=51d0d6f5e275d5041d7fd0af95a5655388f5bd73984da3b609450697854aeeb4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 82406-82753（含首尾）| ~33839 字节 | 标题/源码: _diag/r9_g2_b1_report.md | 内嵌 SHA256=4b6f9c9ac8d5cb5c318b8eb525db631cdd2aff76afccf0da8d1c98c62cd95ade
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 82754-82815（含首尾）| ~5790 字节 | 标题/源码: _diag/r9_g2_b2_compile_prompt.md | 内嵌 SHA256=d7d412268a535556da04516334e314e42bee26dad7f5611ea1f0b084af65ad1c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 82816-82856（含首尾）| ~2982 字节 | 标题/源码: _diag/r9_g2_b2_compile_reply.md | 内嵌 SHA256=b119ae73cfaa10eacc55dfa842d3a08b50813850d919843fff4588f4899d5b68
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 82857-83020（含首尾）| ~19550 字节 | 标题/源码: _diag/r9_g2_b2_persist_audit.md | 内嵌 SHA256=5b190ebd5eed7b5155a6897d4addfddcebae183d71666992d8e26ad3cbd14ad8
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 83021-83057（含首尾）| ~3022 字节 | 标题/源码: _diag/r9_g2_b2_persist_audit_reply.md | 内嵌 SHA256=d925eeb9edff14c73a7bd4bd0ae7276c853b08cb5efbbb61fb2ec9f94567c1d4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 83058-83135（含首尾）| ~7162 字节 | 标题/源码: _diag/r9_g2_b2_persist_compile_prompt.md | 内嵌 SHA256=e5852fce3f566b019628297b1569a39e916acf4c96e9340ddd9a428118276c18
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 83136-83176（含首尾）| ~3629 字节 | 标题/源码: _diag/r9_g2_b2_persist_prompt.md | 内嵌 SHA256=0b15be85a355971f29d44139bf69c52223cbea166b1b7092db39bba9551ae670
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 83177-83210（含首尾）| ~2299 字节 | 标题/源码: _diag/r9_g2_b2_persist_reply.md | 内嵌 SHA256=6a4ac404d1ffc2602c6bad655b8ab6edc44ba5bd44f3cfc31f4316b4b94fe2df
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 83211-83473（含首尾）| ~22468 字节 | 标题/源码: _diag/r9_g2_b2_report.md | 内嵌 SHA256=60ea1e8b77099a93016f64211e4d930d9a4af3bbd4d37ea609443d11fb2573c1
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 83474-83553（含首尾）| ~6418 字节 | 标题/源码: _diag/r9_g2_b2_round2_report.md | 内嵌 SHA256=5ba049ee6b46f6ba8dd12a042e2eb4ecc521124c7aef60171ea88bb23baec76e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 83554-83809（含首尾）| ~18993 字节 | 标题/源码: _diag/r9_g2_b2_scissor_prompt.md | 内嵌 SHA256=9591b5c525be6e94e20d832bf4dd6a883ed7606cc3610e720377417022e88fee
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 83810-83847（含首尾）| ~2938 字节 | 标题/源码: _diag/r9_g2_b2_scissor_reply.md | 内嵌 SHA256=e97da1408baf31ab0282012a04fa16c30af24a1aef454f3c7ec7140a15fa2287
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 83848-84023（含首尾）| ~6880 字节 | 标题/源码: _diag/r9_g2_b2_split_hist.md | 内嵌 SHA256=1344c9f0f3e759856524fc8a66f007cdcf7f618f99f9dc4eb2bc7f5876785be3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 84024-84195（含首尾）| ~15315 字节 | 标题/源码: _diag/r9_g2_b2_split_prompt.md | 内嵌 SHA256=09adf5aabde419b70cd6c2db53255a04dbfe6a38f24085fde5150cac7b534675
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 84196-84243（含首尾）| ~3621 字节 | 标题/源码: _diag/r9_g2_b2_split_reply.md | 内嵌 SHA256=a4fdc5849912c7608fd4424dc14e7eae019b933865c19920f793eb11d72b45b0
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 84244-84457（含首尾）| ~18739 字节 | 标题/源码: _diag/r9_g2_b3_g2a_prompt.md | 内嵌 SHA256=252949e3b4b34d5b8a7beba298e5a0cb09b061bce49a6799084bea3b088527a0
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 84458-84497（含首尾）| ~2507 字节 | 标题/源码: _diag/r9_g2_b3_g2a_reply.md | 内嵌 SHA256=43349db4b92688a70f0db11ecfd185693146b31481123586f6b90af21a79ab18
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 84498-84705（含首尾）| ~18325 字节 | 标题/源码: _diag/r9_g2_b3_report.md | 内嵌 SHA256=814b5eb02a8f8474cfaa563e61ca80bdba0ce7756928023e34e6735b6f00dabe
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 84706-84799（含首尾）| ~7742 字节 | 标题/源码: _diag/r9_g2_b4_g15_prompt.md | 内嵌 SHA256=1ed0e9aae93b1948dc9bcb0c1989506df2912fcb1178927b161f40d25b087551
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 84800-84833（含首尾）| ~2604 字节 | 标题/源码: _diag/r9_g2_b4_g15_reply.md | 内嵌 SHA256=5b28028ad9422acbc6a89b9c6261337eec735521bd9deba4c89276660440d48d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 84834-85059（含首尾）| ~16999 字节 | 标题/源码: _diag/r9_g2_b4_g2a_prompt.md | 内嵌 SHA256=816cd62ac7bd57cbb8f097641b728086e57bb3562076807140ea90c0d31cd96b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 85060-85108（含首尾）| ~3429 字节 | 标题/源码: _diag/r9_g2_b4_g2a_reply.md | 内嵌 SHA256=3845e97f1ff825863567d4c91253d8efc4851d9c009b473164f0c4cb7157eb39
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 85109-85342（含首尾）| ~18234 字节 | 标题/源码: _diag/r9_g2_b4_report.md | 内嵌 SHA256=7d2b442fb014181b54bbbaee9302a9a7a2713b2fdd750903ab3e71b22528709b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 85343-85428（含首尾）| ~11346 字节 | 标题/源码: _diag/r9_g2_b5_compare2_prompt.md | 内嵌 SHA256=9c02b80fba30e52141280f11129ac66d017bf4433f2540b6965600fd873c4620
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 85429-85467（含首尾）| ~3225 字节 | 标题/源码: _diag/r9_g2_b5_compare2_reply.md | 内嵌 SHA256=1bf3aacd8285b4df5bcd31f61b860bd99eeb4c1f2da3be169492dbe6da450c8f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 85468-85658（含首尾）| ~15603 字节 | 标题/源码: _diag/r9_g2_b5_compare_prompt.md | 内嵌 SHA256=b354551b43d91e4456778caf4da65d01ba3be3f82365628fc11480ad825205f4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 85659-85698（含首尾）| ~3445 字节 | 标题/源码: _diag/r9_g2_b5_compare_reply.md | 内嵌 SHA256=027acd1f58e93ecefeb1fd1f5f3566ebbfe00bdbc942b75d6489875211bb362f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 85699-85956（含首尾）| ~19154 字节 | 标题/源码: _diag/r9_g2_b5_g2a_prompt.md | 内嵌 SHA256=e77e11872e5d3de268ea57f6ddc8cd8a5c5a14b4fee1a3ac0cf51689dfa4224c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 85957-86015（含首尾）| ~4138 字节 | 标题/源码: _diag/r9_g2_b5_g2a_reply.md | 内嵌 SHA256=e213938c6bf12a6e5e46398819c22634688150e212f611f46a761d79e5ff8aae
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86016-86272（含首尾）| ~23668 字节 | 标题/源码: _diag/r9_g2_b5_report.md | 内嵌 SHA256=7358aba36c5f2dbf93b2060bd68415bbbd272bbf74ebe5e9b72eba43fe06314b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86273-86377（含首尾）| ~12280 字节 | 标题/源码: _diag/r9_g2_b5_ring_prompt.md | 内嵌 SHA256=0b467b47cefaa8ed50fb01e5e6e43f4f3fead638bf76b048070d54e0a2905a35
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86378-86432（含首尾）| ~6409 字节 | 标题/源码: _diag/r9_g2_c1_g15_prompt.md | 内嵌 SHA256=0cb11be1b22ef195acaff099f451cb1482bd2e0560d4f37278fcd399e557ce8a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86433-86477（含首尾）| ~2845 字节 | 标题/源码: _diag/r9_g2_c1_g15_reply.md | 内嵌 SHA256=466ebdd6640427d355c9e7dadc4d29cadaa9eb80fb05ba4e78729f89ea77d695
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86478-86535（含首尾）| ~5658 字节 | 标题/源码: _diag/r9_g2_c1_g15b_prompt.md | 内嵌 SHA256=36c2e180b27de17a347c03bc63d9e52d700aa3cebfa21553fe02100bab075d89
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86536-86576（含首尾）| ~3308 字节 | 标题/源码: _diag/r9_g2_c1_g15b_reply.md | 内嵌 SHA256=f07bdf3962fd9982111e11c18290aa1fe3fc48c93d04d2a6a895df269ac166bc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86577-86737（含首尾）| ~24712 字节 | 标题/源码: _diag/r9_g2_c1_m2_preaudit.md | 内嵌 SHA256=b46ea71442ad2ddf099a9d144ebe52f6ab6055b721ab0ae38a6e098f07e225de
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86738-86757（含首尾）| ~2418 字节 | 标题/源码: _diag/r9_g2_c1_m2_prompt.md | 内嵌 SHA256=5994ed1db2bcaa9de7e7eec4793b17e5b11c0b29fbf58db687a1adcb762f35d7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86758-86799（含首尾）| ~3341 字节 | 标题/源码: _diag/r9_g2_c1_m2_reply.md | 内嵌 SHA256=f3b3e1dabd2dda9ee1859ecf6f2ea4da5bcbfc0129b01c5b9d253770380ad3fc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86800-86863（含首尾）| ~7696 字节 | 标题/源码: _diag/r9_g2_c1_persist_check.md | 内嵌 SHA256=e9b58974c52c83c8aac1a1038dfcb08c2685b67a6aa7a28cde4ef3e8ae939199
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86864-86878（含首尾）| ~1589 字节 | 标题/源码: _diag/r9_g2_c1_persist_prompt.md | 内嵌 SHA256=6432775733e0680b43170e826f34b489370605d7bacfa54fbd2c1ca95c16cc37
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86879-86899（含首尾）| ~1386 字节 | 标题/源码: _diag/r9_g2_c1_r92_p1_prompt.md | 内嵌 SHA256=e676bef6fa13e848cae24f4129d0e8881454eda71bb06579e7310b5bd0b84cd1
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86900-86947（含首尾）| ~5373 字节 | 标题/源码: _diag/r9_g2_c1_r92_prompt.md | 内嵌 SHA256=c2a1418afa40f5376fcd53bd65332793ae5ac49dec0dc69ea7d7d3745eb942d8
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 86948-86982（含首尾）| ~2348 字节 | 标题/源码: _diag/r9_g2_c1_r92_reply.md | 内嵌 SHA256=015f9fbca0f1ef93a85f96c88e4d46dcafc0187ac2e4220fa0373b824453e7fe

## 起始时先写一行（便于续作）
`START\tunit_20\t<当前时间>`

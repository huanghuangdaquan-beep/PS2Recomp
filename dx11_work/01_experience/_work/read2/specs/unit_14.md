# 阅读分片任务 unit_14（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_14.md`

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


## 本分片条目（共 69 条，总 697826 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 35922-35972（含首尾）| ~9407 字节 | 标题/源码: _diag/r10_b1_g1-s1_prompt.md | 内嵌 SHA256=f3e30f4e913dfaa4764dcdfaaaf605d82f7f98dffd0c798fe74c05883b0c294a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 35973-36010（含首尾）| ~3720 字节 | 标题/源码: _diag/r10_b1_g1-s1_reply_attempt1_gemini.md | 内嵌 SHA256=a70e810531ce94708f7fdc134aaba960cf5560b374b66397a2ccaa9bb88a511d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36011-36041（含首尾）| ~3397 字节 | 标题/源码: _diag/r10_b1_g1-s1_reply_attempt1_gpt.md | 内嵌 SHA256=2f20c3e0f57f7744c311b2896585b0834c39ec7cf915049173f261320f25d106
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36042-36049（含首尾）| ~290 字节 | 标题/源码: _diag/r10_b1_g1-s1_reply_attempt2_gemini.md | 内嵌 SHA256=b5358535496791c80751e9c7c29e4921e56410ad4367370e6ae882037b8a019d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36050-36087（含首尾）| ~4309 字节 | 标题/源码: _diag/r10_b1_g1-s1_reply_attempt2_gpt.md | 内嵌 SHA256=f375e4d52825f04b8a365fe1daee7455930a8032b509321538f646aa709a97a0
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36088-36131（含首尾）| ~3823 字节 | 标题/源码: _diag/r10_b1_g1-s1_reply_gemini.md | 内嵌 SHA256=751bba64347c46ff031f73dd7469204f80ee70f5149783c1342daa3915926673
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36132-36157（含首尾）| ~3145 字节 | 标题/源码: _diag/r10_b1_g1-s1_reply_gpt.md | 内嵌 SHA256=da7661c2e19700404e0172b8cdae83248751cec119a4a9d0604f7da76cde916b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36158-36251（含首尾）| ~10265 字节 | 标题/源码: _diag/r10_b1_g1-s1_report.md | 内嵌 SHA256=83cea0b61ae820df31854ca5e199b412f410ff14849c13229688efa8faa2ae91
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36252-36320（含首尾）| ~6876 字节 | 标题/源码: _diag/r10_b1_g1-s1_scope.md | 内嵌 SHA256=7936a664a03a34482a5df5cdf3e9df743ffcb11771648521570c9c5e39bdc456
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36321-36537（含首尾）| ~34133 字节 | 标题/源码: _diag/r10_b1_g1-s2_prompt_for_gpt_with_gemini.md | 内嵌 SHA256=1ae557ef52553837f50cef93d1c94ad3fe60dd03b55adbf30976fd689c842f74
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36538-36575（含首尾）| ~3729 字节 | 标题/源码: _diag/r10_b1_g1-s2_reply_attempt1_gemini.md | 内嵌 SHA256=06d1282662ced68c976a267d4dbff31dc7b0bc26fae61b376f1599376c842a31
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36576-36610（含首尾）| ~4404 字节 | 标题/源码: _diag/r10_b1_g1-s2_reply_attempt1_gpt.md | 内嵌 SHA256=59525377dc60e97b6a62a82c4467163b69a1ae676f411a15020fb03b332b266e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36611-36654（含首尾）| ~3959 字节 | 标题/源码: _diag/r10_b1_g1-s2_reply_attempt2_gemini.md | 内嵌 SHA256=b9458a75dd5d05e596cc0c95b729b9ac7eede54ff0c0d3a899de2ba9df325a58
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36655-36695（含首尾）| ~4921 字节 | 标题/源码: _diag/r10_b1_g1-s2_reply_attempt2_gpt.md | 内嵌 SHA256=18312df77a246e71c1cd8a377e2f2701b49e5367475baf758f5b7ff080953f6b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36696-36735（含首尾）| ~3775 字节 | 标题/源码: _diag/r10_b1_g1-s2_reply_attempt3_gemini.md | 内嵌 SHA256=3929492171f9943b9566e8cfab130cf4e014d1cb201dea3344d2e160115c3b4b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36736-36766（含首尾）| ~3519 字节 | 标题/源码: _diag/r10_b1_g1-s2_reply_attempt3_gpt.md | 内嵌 SHA256=b616b55d82d3660e5f18e6c0efc2f24e95f9a189175779b5a00480213b7a8918
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36767-36806（含首尾）| ~3563 字节 | 标题/源码: _diag/r10_b1_g1-s2_reply_attempt4_gemini.md | 内嵌 SHA256=0af4bd3e324aa0f82c35bf940f0e93a381370f1af0beccf70a97256bbed9b50f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36807-36845（含首尾）| ~3693 字节 | 标题/源码: _diag/r10_b1_g1-s2_reply_attempt4_gpt.md | 内嵌 SHA256=365b2bae366da02fcf25de0a84f40931d15b9697f2c6e8ac3c9ce16e9a20c278
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36846-36899（含首尾）| ~5644 字节 | 标题/源码: _diag/r10_b1_g1-s2_reply_attempt5_gpt.md | 内嵌 SHA256=39f5d8ddcb79f29da8e7fef568969e4175fd0bfc0c3129d67701e36aa722c698
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36900-36946（含首尾）| ~4230 字节 | 标题/源码: _diag/r10_b1r_blocker_channel_1060.md | 内嵌 SHA256=e8220dbca293a39832bbccc975386677afb6b35d4a1f0a88b3edac47d9dacb4c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 36947-37547（含首尾）| ~46749 字节 | 标题/源码: _diag/r10_b1r_g1-s2_evidence.md | 内嵌 SHA256=b6637ed27cd7b38ac2869fe60d03e2cd293f4ef018b1e99925f3ea1fd82aed7f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 37548-37687（含首尾）| ~21819 字节 | 标题/源码: _diag/r10_b1r_g1-s2_prompt.md | 内嵌 SHA256=2d9d6070d3cde2a0c6630fd9f1184fb909c777ad31d7f411ae53ced39dd10e6d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 37688-38638（含首尾）| ~89367 字节 | 标题/源码: _diag/r10_b1r_g1-s2_prompt_with_evidence.md | 内嵌 SHA256=82061c23e88d62ad3ef3373d842a82cf52f27b04a0bcaf77c5389efca8fb44b7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 38639-38691（含首尾）| ~5763 字节 | 标题/源码: _diag/r10_b1r_g1-s2_reply_gemini.md | 内嵌 SHA256=c40562c5f874f1fb62c64cc91dde0f47cf81885226f2beb683f23970a5c22301
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 38692-38746（含首尾）| ~5445 字节 | 标题/源码: _diag/r10_b1r_g1-s2_reply_gemini_attempt1.md | 内嵌 SHA256=57d7f844cf8d0d136ee227404e5ce11b3d281af8b10e83138e14a9fee9018571
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 38747-38903（含首尾）| ~21476 字节 | 标题/源码: _diag/r10_b1r_g1-s2_report.md | 内嵌 SHA256=a88341e5b2bf0ca16adcfb9c3037156f68388497db5bd25d4e179bb211bfedd7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 38904-38966（含首尾）| ~4503 字节 | 标题/源码: _diag/r10_b1r_g2-0-hw_prompt.md | 内嵌 SHA256=264d75c8c4a01c8b5e07e4d14ab229ce951ed1d3cd885207e7190395503be00f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 38967-39211（含首尾）| ~22163 字节 | 标题/源码: _diag/r10_b1r_g2-0-hw_prompt_with_report.md | 内嵌 SHA256=ef624519641f95740ab88abc1637892f0cbc32b4a8982bd20c890975a7bf1005
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 39212-39394（含首尾）| ~17702 字节 | 标题/源码: _diag/r10_b1r_g2-0-hw_report.md | 内嵌 SHA256=7fe802abdfae86858b40a0c45f67204c0ac55ce8a9edff44fd0ffd7b6d0eef83
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 39395-39466（含首尾）| ~7647 字节 | 标题/源码: _diag/r10_b1r_g2-0_prompt.md | 内嵌 SHA256=06570d3be135ec80f9a5bd53e0e98e13339f06abe08d9eec27e6aceff3cc5b25
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 39467-39727（含首尾）| ~20666 字节 | 标题/源码: _diag/r10_b1r_g2-0_prompt_with_report.md | 内嵌 SHA256=56b7988583dcdab79355a4b45ac2d8190cdb971f0cfde4f9955b6f3cd3f4996b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 39728-39739（含首尾）| ~428 字节 | 标题/源码: _diag/r10_b1r_g2-0_reply_gemini.md | 内嵌 SHA256=4e1ffc0997d1a11305efd467e3d6d5557d9bc31fee746b0a3e0e6505d47cf52b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 39740-39788（含首尾）| ~4209 字节 | 标题/源码: _diag/r10_b1r_g2-0_reply_gemini_attempt1.md | 内嵌 SHA256=f5e8ceeda23564d546af009feca1046c02bd0f86cb09eb44c7ee4b1fb2233f39
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 39789-39978（含首尾）| ~13066 字节 | 标题/源码: _diag/r10_b1r_g2-0_report.md | 内嵌 SHA256=3f392cd0774167ce5df958150c0d95f15f579d14718210e243556b5b8fc32e2b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 39979-40038（含首尾）| ~4657 字节 | 标题/源码: _diag/r10_b1r_g2-1_prompt.md | 内嵌 SHA256=33a2712d8da26c5416c329c562dc6fa23ac24e4fb16353ff7054c15106b9a9c2
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 40039-40302（含首尾）| ~19800 字节 | 标题/源码: _diag/r10_b1r_g2-1_prompt_with_report.md | 内嵌 SHA256=e71e6724bef605b91c7a8fb5f091164407ff64e68f1f58d9e7b87a31997bc1f1
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 40303-40507（含首尾）| ~15179 字节 | 标题/源码: _diag/r10_b1r_g2-1_report.md | 内嵌 SHA256=936ad1554ca89a296c54528365a40d9956b67007d254148b15ad3299e0f79ce9
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 40508-40560（含首尾）| ~9100 字节 | 标题/源码: _diag/r10_b2_g1-s1_prompt.md | 内嵌 SHA256=31c2616bd1e554fccb6934a33aa20caa29862e3bac2ec33c1168402d1c6e930e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 40561-40592（含首尾）| ~3131 字节 | 标题/源码: _diag/r10_b2_g1-s1_receipts_bak_1540/r10_b2_g1-s1_reply_gpt.md | 内嵌 SHA256=52eb236c3dbb0ad8811cf8d035ba70dd581b88240b4385818d9f3cc95ee0a77c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 40593-40628（含首尾）| ~2822 字节 | 标题/源码: _diag/r10_b2_g1-s1_reply_gemini.md | 内嵌 SHA256=c023e21b841a06d581da4998c7351f5808d3df1ad01a08d30c8a9bfca9885ca6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 40629-40656（含首尾）| ~3161 字节 | 标题/源码: _diag/r10_b2_g1-s1_reply_gpt.md | 内嵌 SHA256=30f0d421e980c17935c10d15d0e5b2f5d4639d4ccf2e6fcef246acdb4540cdb4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 40657-40743（含首尾）| ~8137 字节 | 标题/源码: _diag/r10_b2_g1-s1_report.md | 内嵌 SHA256=a2e0d3fd9587c328636d03ae38f815521799f094651f0bc6dc5bac04c55a5bc9
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 40744-40953（含首尾）| ~18641 字节 | 标题/源码: _diag/r10_b2_g1-s2_evidence.md | 内嵌 SHA256=b43b9239d2e86680e50d385d566b324a6bc8e941c3ff70978da5b9217f913676
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 40954-41004（含首尾）| ~8761 字节 | 标题/源码: _diag/r10_b2_g1-s2_prompt.md | 内嵌 SHA256=2d952b463739c1904b53ed5c1d77696b6a1a1420dd4fddfd4aa405bd0a9da579
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 41005-41060（含首尾）| ~5377 字节 | 标题/源码: _diag/r10_b2_g1-s2_reply_gemini.md | 内嵌 SHA256=7c52697d68b9708f0d703bc04197e7492cf70cf7922f67ffa08e3108fb023a5b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 41061-41102（含首尾）| ~5143 字节 | 标题/源码: _diag/r10_b2_g1-s2_reply_gpt.md | 内嵌 SHA256=bfd6b556dd85fb990b46b1bad37c3caad6c38207f2c7b9432d5ce414d20dee08
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 41103-41209（含首尾）| ~10730 字节 | 标题/源码: _diag/r10_b2_g1-s2_report.md | 内嵌 SHA256=875288c6f4a9b2137d98f69f11f453d4af6cf51fa279b1a123e924ddf92d8a6f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 41210-41345（含首尾）| ~10267 字节 | 标题/源码: _diag/r10_b2_g1_final_report.md | 内嵌 SHA256=476d9fc0b5d994e0396f939b3b5a359a4d5f0d0e85ef33efa2366077f3bb3c9d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 41346-41666（含首尾）| ~23080 字节 | 标题/源码: _diag/r10_b2_g2-0-hw_report.md | 内嵌 SHA256=3c517f0a6507ab7e3dbbcedd1558c61580611489dbc1ce33e8db6aaf9f4441f4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 41667-41862（含首尾）| ~11468 字节 | 标题/源码: _diag/r10_b2_g2-0_evidence.md | 内嵌 SHA256=b3643d53d05e2e0563cbf2f3410d4316fd3dc948092e8567bf1e42db05b4ca5a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 41863-42047（含首尾）| ~10444 字节 | 标题/源码: _diag/r10_b2_g2-0_prompt.md | 内嵌 SHA256=363508be9cf3014718c7a0ad795e2c4a5fc00004e76dce4ec12b164ea22a685c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42048-42059（含首尾）| ~458 字节 | 标题/源码: _diag/r10_b2_g2-0_reply_bak_attempt1/r10_b2_g2-0_reply_gemini.md | 内嵌 SHA256=f55d19e77392b50ac715c1c7c231594da252311f1be0469eafd005dc28a22bd5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42060-42071（含首尾）| ~458 字节 | 标题/源码: _diag/r10_b2_g2-0_reply_bak_attempt2/r10_b2_g2-0_reply_gemini.md | 内嵌 SHA256=34d72c2b0bb47ec764a1c073277ffe829e43f087f44886a4c5de03fd1e24fd00
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42072-42083（含首尾）| ~458 字节 | 标题/源码: _diag/r10_b2_g2-0_reply_bak_attempt3/r10_b2_g2-0_reply_gemini.md | 内嵌 SHA256=5da6aa10db4b86a774326361ef93ec0273afbfc1821aa988ca7bde8a830b47fc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42084-42100（含首尾）| ~766 字节 | 标题/源码: _diag/r10_b2_g2-0_reply_bak_attempt4/r10_b2_g2-0_reply_gemini.md | 内嵌 SHA256=eb73764a343b3909552b2e143320a37a6a8334f08c0ebccb1801aff0f8631a16
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42101-42154（含首尾）| ~3376 字节 | 标题/源码: _diag/r10_b2_g2-0_status.md | 内嵌 SHA256=38706166909053e1c33d594a899545320def4aa0b61d966ae637afff15b3c274
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42155-42204（含首尾）| ~7519 字节 | 标题/源码: _diag/r10_b3_g1-s1_prompt.md | 内嵌 SHA256=cfb365b1f0f646b949e677ea2427bff7337ebbe69a70cf91f6f7b9313f99f60d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42205-42262（含首尾）| ~7239 字节 | 标题/源码: _diag/r10_b3_g1-s1_prompt_run1.md | 内嵌 SHA256=3790e6a6b1893680595c8c2968dcf9a341cdcfb1e56298c0aa16d4ded1c69a37
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42263-42314（含首尾）| ~7549 字节 | 标题/源码: _diag/r10_b3_g1-s1_prompt_run2.md | 内嵌 SHA256=959f97a7330793e11bd689d0ba206a085c2c267e540a1ef39daeccbdf04f7bda
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42315-42353（含首尾）| ~2426 字节 | 标题/源码: _diag/r10_b3_g1-s1_reply_gemini.md | 内嵌 SHA256=f6c631672b7af1ed376278d60e4fd632d8774ce8f9a3807d2bc9a34a7925466b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42354-42396（含首尾）| ~3180 字节 | 标题/源码: _diag/r10_b3_g1-s1_reply_gemini_run1.md | 内嵌 SHA256=a5dd69e4019e7534e87bb738a8c2607fb7317b5b4738388e4ceee2416c302c8d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42397-42435（含首尾）| ~2531 字节 | 标题/源码: _diag/r10_b3_g1-s1_reply_gemini_run3.md | 内嵌 SHA256=04422051571610d7108d0a0246246ed6d1b90dc3677f9aeedaba836e45ff48ac
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42436-42461（含首尾）| ~2372 字节 | 标题/源码: _diag/r10_b3_g1-s1_reply_gpt.md | 内嵌 SHA256=37a7768b494d949f5253b09575daeb1f08b62bc2a9da6ec89632299bc1b18d3f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42462-42489（含首尾）| ~3064 字节 | 标题/源码: _diag/r10_b3_g1-s1_reply_gpt_run1.md | 内嵌 SHA256=b382715fe20b05e04d3671310fbee08d3ac5bb07a9876a0b8ca2d9bee6133377
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42490-42588（含首尾）| ~8545 字节 | 标题/源码: _diag/r10_b3_g1-s1_report.md | 内嵌 SHA256=a1526bd5dca03a8680a09eb5887979bee3db1a6c423718754268efd19914a1d8
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42589-42679（含首尾）| ~15889 字节 | 标题/源码: _diag/r10_b3_g1-s2_prompt.md | 内嵌 SHA256=13a21895818d2c18ab37a2a7162348867555a7fb3d7e7daf1b0c572161890c9b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42680-42874（含首尾）| ~30339 字节 | 标题/源码: _diag/r10_b3_g1-s2_prompt_for_gpt_with_gemini.md | 内嵌 SHA256=7f8d38e9f484b6dedd1d1508aa636a8530dd264408f994c2823365455b085697
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 42875-43023（含首尾）| ~26582 字节 | 标题/源码: _diag/r10_b3_g1-s2_prompt_v2.md | 内嵌 SHA256=bcd754dedd797d1505e6a69fabefa406ab01f3bb7b1d81b30ee2aca709c0fea4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 43024-43065（含首尾）| ~3372 字节 | 标题/源码: _diag/r10_b3_g1-s2_reply_gemini.bak-s2v1.md | 内嵌 SHA256=0b724cb16f456bc9f223ccf2822ddfede94aac9b7e88fd8703ef681deef9982e

## 起始时先写一行（便于续作）
`START\tunit_14\t<当前时间>`

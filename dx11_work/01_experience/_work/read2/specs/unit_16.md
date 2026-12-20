# 阅读分片任务 unit_16（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_16.md`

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


## 本分片条目（共 58 条，总 694560 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51029-51224（含首尾）| ~23436 字节 | 标题/源码: _diag/r10_c1_g1-s2_report.md | 内嵌 SHA256=cc1d2b1ed42de86f271a409536fda9fc80049df132c3fb855a9a806ea91a6ecf
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51225-51265（含首尾）| ~3483 字节 | 标题/源码: _diag/r10_c1_g2-c1-s1_reply_gemini.md | 内嵌 SHA256=0264023d5eab009b07f4688302d44b859302c29d7f324ee107696f484eb03c8e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51266-51277（含首尾）| ~431 字节 | 标题/源码: _diag/r10_c1_g2-c1-s2_reply_gemini.md | 内嵌 SHA256=24eb5868dc1a5fe2088941baa470b563b22216d793d416d154c58d04ce9c83b8
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51278-51345（含首尾）| ~15962 字节 | 标题/源码: _diag/r10_comm_log.md | 内嵌 SHA256=1f7581709259cb9433c01a5420092b6ce5968333dbbbf3a84e0c539410ec13c0
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51346-51401（含首尾）| ~4680 字节 | 标题/源码: _diag/r10_deputy_g1-gate_reply_gemini.md | 内嵌 SHA256=add3706c7094a6dfa2c4e41a15d8feea2f7738b6130dfb9a96a041850e1a5190
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51402-51409（含首尾）| ~289 字节 | 标题/源码: _diag/r10_diag_gemini_only_prompt.md | 内嵌 SHA256=aa6836dfaf3754aea4bf2ac60342d9354ec48f371c49a927f82c57054402fd8c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51410-51420（含首尾）| ~451 字节 | 标题/源码: _diag/r10_diag_gemini_ping_now.md | 内嵌 SHA256=e1f72847da7293f404d954d20a96c358c05bfc36dcf05b7d16d2a5a405261597
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51421-51439（含首尾）| ~733 字节 | 标题/源码: _diag/r10_diag_gemini_smoke.md | 内嵌 SHA256=bf89d79364e127ac0ef9ce936e2d9ae5365e3653b04e889c4eb732c38ea36155
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51440-51451（含首尾）| ~384 字节 | 标题/源码: _diag/r10_diag_hydrogen_ping.md | 内嵌 SHA256=78b0fb81b5d2128cb03b3ac892fa05f66ab3d57828bd309cb79e72e739f44b29
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51452-51463（含首尾）| ~437 字节 | 标题/源码: _diag/r10_diagtest_g2-ping2_reply_gemini.md | 内嵌 SHA256=5a661e322751358c0c2f7aa9ac49fcc3fa998aa70fd79bbd2bb8e260dc505351
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51464-51475（含首尾）| ~437 字节 | 标题/源码: _diag/r10_diagtest_g2-ping3_reply_gemini.md | 内嵌 SHA256=d482e43f9ca91e42b4138d97749aa9722821d8d404ecf07fe398ce950dde43b7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51476-51487（含首尾）| ~436 字节 | 标题/源码: _diag/r10_diagtest_g2-ping_reply_gemini.md | 内嵌 SHA256=70920aa7d95ccfc293207ba22b6a1b20f4ebcc331c7813abbc4f9b0cb019a5da
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51488-51506（含首尾）| ~768 字节 | 标题/源码: _diag/r10_diagtest_gemtest_reply_gemini.md | 内嵌 SHA256=998668e94c3228264c8c82ee8041a9401dfe8a953141f2a006ec2e3413e999c5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51507-51785（含首尾）| ~28384 字节 | 标题/源码: _diag/r10_g0_prompt_gemini.md | 内嵌 SHA256=759094f44e0a53d19624749789713147402c1531fd440ed49813e50eaa56e6c6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51786-51793（含首尾）| ~767 字节 | 标题/源码: _diag/r10_g0_prompt_gemini_cont1.md | 内嵌 SHA256=41543de794f5371c4fed0677806b189a8edfb7ecb9abc68b2ec359357a2e792d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51794-51801（含首尾）| ~507 字节 | 标题/源码: _diag/r10_g0_prompt_gemini_cont2.md | 内嵌 SHA256=22187f3b8d65fd1a8197228040307e185958b5751c068eb49f5124b909749aea
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51802-51811（含首尾）| ~570 字节 | 标题/源码: _diag/r10_g0_prompt_gemini_cont3.md | 内嵌 SHA256=fdc055712991a9403716411ede0b384b90b6681b66fc2161e4ad6129953db364
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51812-51821（含首尾）| ~523 字节 | 标题/源码: _diag/r10_g0_prompt_gemini_cont4.md | 内嵌 SHA256=18c11b22cdbe81b295f9699f2f1ad2e82c0ad85bd8fd6de9120bbbb77d0d7cdc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51822-51854（含首尾）| ~3598 字节 | 标题/源码: _diag/r10_g0_prompt_gpt61.md | 内嵌 SHA256=38b5cc04b3e1da42b6794640b00112f17ee8152a77f1e02d062c66ce4c0b03bb
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51855-51874（含首尾）| ~1043 字节 | 标题/源码: _diag/r10_g0_reply_gemini.md | 内嵌 SHA256=13838e890c7472509d0d11d662fdbb6f4754400036ed241b8e1d1ec1bdd700b8
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 51875-52080（含首尾）| ~18086 字节 | 标题/源码: _diag/r10_g0_reply_gemini_combined.md | 内嵌 SHA256=e5d9c027c7067779da889b100f306249250d30db55eab053d5beb1b7465ef3f6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52081-52109（含首尾）| ~2258 字节 | 标题/源码: _diag/r10_g0_reply_gemini_part1.md | 内嵌 SHA256=8767082dc62858fca0934b2dd0aa71e3540e09fb63d99cffcd650600dfd6f035
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52110-52154（含首尾）| ~4100 字节 | 标题/源码: _diag/r10_g0_reply_gemini_part2.md | 内嵌 SHA256=27075bfdb7ae32bdeda3a0e887a3c815fafda9825e511aaac2400145ce289d0c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52155-52205（含首尾）| ~3992 字节 | 标题/源码: _diag/r10_g0_reply_gemini_part3.md | 内嵌 SHA256=2f0e6fdcd42b25fb7599dbf1ec903ed598a25dcc8ae28015800ea345b67a61c5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52206-52250（含首尾）| ~4265 字节 | 标题/源码: _diag/r10_g0_reply_gemini_part4.md | 内嵌 SHA256=cbd32d5057abc0720575cd5e58ece07541e9d8d9eba8dcdb37b0f6fecd8efcd4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52251-52479（含首尾）| ~26406 字节 | 标题/源码: _diag/r10_g0_reply_gpt61.md | 内嵌 SHA256=ca8ab332bdab6fcb79cbf89e4ea9d069fce7f149f1cfc032191b5545c21ee919
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52480-52729（含首尾）| ~41527 字节 | 标题/源码: _diag/r10_g0_rev2_prompt_gemini.md | 内嵌 SHA256=00e8658c1429c8e9423ec92f715fe4a52d009273c392688398fbee2dcd0c7870
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52730-52744（含首尾）| ~3285 字节 | 标题/源码: _diag/r10_g0_rev2_prompt_gpt61.md | 内嵌 SHA256=116213344626efe651f964ea8ad768be2dc901f3880e2c1fd21afc19e026e64f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52745-52769（含首尾）| ~2547 字节 | 标题/源码: _diag/r10_g0_rev2_prompt_gpt61_followup.md | 内嵌 SHA256=a39a83f4403da1bb808f9c273c2268a670a7096785235f9fd0fa239ca0f400dd
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52770-52797（含首尾）| ~1990 字节 | 标题/源码: _diag/r10_g0_rev2_reply_gpt61.md | 内嵌 SHA256=9ae3cd8422fe95d07da5da9ede16179304096d6c4a3c3c77b522cb7db2d38f72
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 52798-53036（含首尾）| ~30982 字节 | 标题/源码: _diag/r10_g0_rev_prompt_gemini.md | 内嵌 SHA256=0d24b38e0a9ede5e9b28cf892062c5d213251d3c73e2186af7b4a5b8acbcc056
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 53037-53048（含首尾）| ~2245 字节 | 标题/源码: _diag/r10_g0_rev_prompt_gpt61.md | 内嵌 SHA256=748cba07473a0e7a7bea3ec19c28b94a9687d1d75d9a4c4f8891bcd2feda2e6b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 53049-53097（含首尾）| ~3899 字节 | 标题/源码: _diag/r10_g0_rev_reply_gemini.md | 内嵌 SHA256=70c24e2f9145f8237bef73615da2d4344a31c622d98a3d138cf17d8160c15ef4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 53098-53213（含首尾）| ~12010 字节 | 标题/源码: _diag/r10_g0_rev_reply_gpt61.md | 内嵌 SHA256=8e27af15c20336643db1d25804b67aafbc8a526a373ed9e3cb2ed5e4ed4cf69f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 53214-53324（含首尾）| ~19430 字节 | 标题/源码: _diag/r10_g1_gate_prompt.md | 内嵌 SHA256=bb9fc2c3dad946271fab659e2830deb15886572545275fd44d7f1dd23fe97025
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 53325-53429（含首尾）| ~18633 字节 | 标题/源码: _diag/r10_g1_gate_report.md | 内嵌 SHA256=c8fc2d1578df29b96df3fc19ba43a565fd730a2a17154f474d256301c0c81b65
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 53430-53506（含首尾）| ~7781 字节 | 标题/源码: _diag/r10_g2_c1_g2-c1-s1_prompt.md | 内嵌 SHA256=009da11752f0bdad8c50aaefdefa7412d18c2355d6b501dc25345df11d217207
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 53507-53589（含首尾）| ~8266 字节 | 标题/源码: _diag/r10_g2_c1_g2-c1-s2_prompt.md | 内嵌 SHA256=1c8fc14578cd56694e20e1addf3ea5e8f520fd85310b71268237ff5e6f5828ff
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 53590-53724（含首尾）| ~18133 字节 | 标题/源码: _diag/r10_g2_c1_g2-c1-s2_report.md | 内嵌 SHA256=9132eb56285bf50ba4b2eb94a183e077f479ebda1ab7ecd2d297397fb1c03c20
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 53725-54083（含首尾）| ~33772 字节 | 标题/源码: _diag/r10_g2_c1_g2-c1-s2b_report.md | 内嵌 SHA256=531f756f6392fba190db413e50aa5f5be3bde4084e32a7baf0c629ca78cb4b67
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 54084-54161（含首尾）| ~10874 字节 | 标题/源码: _diag/r10_g2_c1_plan_report.md | 内嵌 SHA256=471c6d151c213b10b7d6999fea971993932c32d28f4a370254cafce648eaaa50
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 54162-54215（含首尾）| ~7964 字节 | 标题/源码: _diag/r10_g2_execution_plan.md | 内嵌 SHA256=6ef2ece418e19f1f864aa3f2bc4cfa4b30650ef06b5bc964836f4b8b81b29d82
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 54216-54223（含首尾）| ~236 字节 | 标题/源码: _diag/r10_g2_ping_prompt.md | 内嵌 SHA256=5a6a223b5d3104a3783f304deb88315e124c6d61d8b3e3d76acc8f3ff5c3df46
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 54224-54432（含首尾）| ~53395 字节 | 标题/源码: _diag/r10_gate_ledger.md | 内嵌 SHA256=178f639134933e38c5a81925d061214809c3f6ecfd81ca0935fe93aa1712ab2d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 54433-54873（含首尾）| ~56295 字节 | 标题/源码: _diag/r11_b1r_g1-p0_report.md | 内嵌 SHA256=f654fd1984bc8c70db3b31850259b1ca12503b54f21305e5c5b378cd3989b224
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 54874-54940（含首尾）| ~6333 字节 | 标题/源码: _diag/r11_b1r_g1b_prompt_gemini.md | 内嵌 SHA256=3f24224df3b6609b1ea2bd3f01a40fc584df3d318db9cc8ef3a446ec802dce79
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 54941-54964（含首尾）| ~1821 字节 | 标题/源码: _diag/r11_b1r_g1b_reply_gemini.md | 内嵌 SHA256=65e6120a1ce1db742dba27b858c183750c8486da988f6af0e3d7d2728e8dcae6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 54965-55196（含首尾）| ~23675 字节 | 标题/源码: _diag/r11_b1r_g1b_report.md | 内嵌 SHA256=2ad67d1c26b8e3708ee66e37533105f1398296296fc1af661d609dba33937857
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 55197-55335（含首尾）| ~10338 字节 | 标题/源码: _diag/r11_b1r_g2-1_design.md | 内嵌 SHA256=89d9a2ba7597948b2b61ecf9604ddeb372f8520176d86ea93ac4066651ed2801
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 55336-55433（含首尾）| ~7038 字节 | 标题/源码: _diag/r11_b1r_g2-1_report.md | 内嵌 SHA256=428b1f93fc2a18fad24c462880c67317c3150e7c2320003ed95fc6e01fa6fe11
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 55434-55596（含首尾）| ~11541 字节 | 标题/源码: _diag/r11_b1r_g2-2_report.md | 内嵌 SHA256=79e5769ff4302748251a4a92cfc74943f8d633eafa0702b866ee8c34260548f8
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 55597-55895（含首尾）| ~45393 字节 | 标题/源码: _diag/r11_b2_g1-p0_report.md | 内嵌 SHA256=eb4a0ef347652815237db89b0069977ecf9ecc317b530448716adee6456cc7ba
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 55896-55950（含首尾）| ~7181 字节 | 标题/源码: _diag/r11_b2_g1b_prompt_gemini.md | 内嵌 SHA256=9eb7639a0e754785bbb9a6fb73bf3ff82aa108192a69b1f102ca47958f714a3f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 55951-55987（含首尾）| ~3919 字节 | 标题/源码: _diag/r11_b2_g1b_reply_gemini.md | 内嵌 SHA256=a1e118a0af4cc642262d957e58aa401215826545d927101c4b72dd5cdb2b3e35
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 55988-56320（含首尾）| ~39867 字节 | 标题/源码: _diag/r11_b2_g1b_report.md | 内嵌 SHA256=6a506fc6719d4bdb2d67686308f2ebdbbb28ec3a4cbcde923df4fb114fd4fe7b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 56321-56677（含首尾）| ~46464 字节 | 标题/源码: _diag/r11_b3_g1-p1_report.md | 内嵌 SHA256=3c6062949c3449adf431e5b77559c5e969221850d25df3fa4eaaac64149ba024
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 56678-56738（含首尾）| ~9341 字节 | 标题/源码: _diag/r11_b3_g1b_prompt_gemini.md | 内嵌 SHA256=23cdd8a5e7a7adaa406507a4b40c44fa8c238606f24cafc0e8af8fcfcd7aebe7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 56739-56762（含首尾）| ~1959 字节 | 标题/源码: _diag/r11_b3_g1b_reply_gemini.md | 内嵌 SHA256=b4c1b707dc5b6adb615eee70209d22818243b745ddcd29493d3b680ecf09850f

## 起始时先写一行（便于续作）
`START\tunit_16\t<当前时间>`

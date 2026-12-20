# 阅读分片任务 unit_11（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_11.md`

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


## 本分片条目（共 48 条，总 699160 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 14873-15234（含首尾）| ~43945 字节 | 标题/源码: ApeEscape3_Recomp/docs/golden_pcsx2.md | 内嵌 SHA256=b3c6c4b1622ce846bf12321c40f4583b570bf74610bd142607bf48af415bf170
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 15235-15389（含首尾）| ~11567 字节 | 标题/源码: ApeEscape3_Recomp/docs/HAND_EDITS.md | 内嵌 SHA256=d49fc32a0201c676858a4c3f81071b68cd3074798d33c93e26e6366619750af7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 15390-15487（含首尾）| ~11450 字节 | 标题/源码: ApeEscape3_Recomp/docs/HANDOFF.md | 内嵌 SHA256=7fcf3268329d0b4067b6e11047f554afbedcd1e0e5981f0b7dd46a77547779e9
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 15488-15539（含首尾）| ~5478 字节 | 标题/源码: ApeEscape3_Recomp/docs/HANDOFF_2026_11_25.md | 内嵌 SHA256=75b20e32f1d7ea51f74dfd9077c7b1325a43babd59ff5cb028aa9031316eab8f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 15540-16334（含首尾）| ~287819 字节 | 标题/源码: ApeEscape3_Recomp/docs/HYPOTHESES.md | 内嵌 SHA256=b167e1a4dfb67994f9ce3bdfe7bdb7ed8c93c79a1c4e96db838ddb88be2aa13a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 16335-16367（含首尾）| ~4472 字节 | 标题/源码: ApeEscape3_Recomp/docs/LAUNCHER_PLAN.md | 内嵌 SHA256=1f190260b6791bf08172540f4c7d8b99db65cd722e7cdd32eff1cad8639fec32
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 16368-16425（含首尾）| ~5266 字节 | 标题/源码: ApeEscape3_Recomp/docs/LIGHTING_PLAN.md | 内嵌 SHA256=6df0836e73d4d4375ac55f86cb869c98b4f320d9e9dcb562e3c7bd5917ce0913
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 16426-16544（含首尾）| ~9748 字节 | 标题/源码: ApeEscape3_Recomp/docs/LOCKED60_PLAN.md | 内嵌 SHA256=fcfa7c41bf5e1db1ac53221c5011a97efe1215585232d931f769eee0e07a67a3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 16545-16565（含首尾）| ~2271 字节 | 标题/源码: ApeEscape3_Recomp/docs/LONG_RUN_LOG.md | 内嵌 SHA256=bd06eb6b69410924dd4c1ff1c3519f9f9126ba82a89987dc573eca6ba43ede56
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 16566-16657（含首尾）| ~11435 字节 | 标题/源码: ApeEscape3_Recomp/docs/LONG_RUN_PLAN.md | 内嵌 SHA256=8fae67df06100f14c44dab51cfa504d445d687a05ea30ac36996dc9cc1e7ed93
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 16658-16691（含首尾）| ~3812 字节 | 标题/源码: ApeEscape3_Recomp/docs/LONG_RUN_REPORT.md | 内嵌 SHA256=d4103ebfd4f6da95afac996a916da5b83d895c0b2c8dc26fc643a649d7d55510
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 16692-16871（含首尾）| ~22844 字节 | 标题/源码: ApeEscape3_Recomp/docs/MATH_AUDIT.md | 内嵌 SHA256=faf00e63c28a52413febc372c372eb57fa3dcf0f591803c71077282dd5299342
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 16872-17045（含首尾）| ~17127 字节 | 标题/源码: ApeEscape3_Recomp/docs/MEMORY_MAP_AUDIT.md | 内嵌 SHA256=b5bdc34aae8cfad9b847cfddbd3b2e7b6a561c1382ef5675daeb24d6d91024f2
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17046-17094（含首尾）| ~4450 字节 | 标题/源码: ApeEscape3_Recomp/docs/MORNING_REPORT_2026-11-21.md | 内嵌 SHA256=25e84ece13d6f46ec85616e8de10ec97eccaa24c50d88f18a932ff2c897614cf
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17095-17280（含首尾）| ~17718 字节 | 标题/源码: ApeEscape3_Recomp/docs/OPINIONS.md | 内嵌 SHA256=43aab22902d4fb4f2786fcf8044c851bc0040097e6bc81af9c9530c50a681f56
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17281-17342（含首尾）| ~5487 字节 | 标题/源码: ApeEscape3_Recomp/docs/OVERHAUL_PLAN.md | 内嵌 SHA256=75820c4495256089104ef7d9848ef3cefe89b322079f561465d43be7cc2ce38c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17343-17372（含首尾）| ~3693 字节 | 标题/源码: ApeEscape3_Recomp/docs/OVERNIGHT_2026-11-23.md | 内嵌 SHA256=efdb9f445fb9721e17d3fd16685dcf0d4bdb7c30e8936e27fbaf7e6b317af718
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17373-17420（含首尾）| ~8804 字节 | 标题/源码: ApeEscape3_Recomp/docs/OVERNIGHT_LOG.md | 内嵌 SHA256=8c9a0b649d6b7561d049f10a15a5241dc681acf244e39feeb7dc7c60023d1668
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17421-17473（含首尾）| ~6036 字节 | 标题/源码: ApeEscape3_Recomp/docs/OVERNIGHT_PLAN.md | 内嵌 SHA256=65af1a053ca5e6cb25caab700ed31b452dd341dfccbf674a564022c76d7a2cc1
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17474-17516（含首尾）| ~3187 字节 | 标题/源码: ApeEscape3_Recomp/docs/PARKED_2026_11_26.md | 内嵌 SHA256=6edf32312ff12ce9420fe51508d43fe1f275863d68a1e821cfe9a628d9d6dd73
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17517-17576（含首尾）| ~4031 字节 | 标题/源码: ApeEscape3_Recomp/docs/PARKED_graphics.md | 内嵌 SHA256=cf2af4717d3dfa573cc7005f248d8b31e8f1c6e25fea24cfb60170ac562eab51
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17577-17623（含首尾）| ~3980 字节 | 标题/源码: ApeEscape3_Recomp/docs/PERF_ROADMAP_60.md | 内嵌 SHA256=4dcc7b4a699ca590b081dd7459500f571fbd99d011d5dd9ba04050ba76682841
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 17624-18092（含首尾）| ~36549 字节 | 标题/源码: ApeEscape3_Recomp/docs/PERFORMANCE.md | 内嵌 SHA256=120d93be507eb51036e44b44d5fbc4f9a09904274f43dbc6d232ffb658eacaf7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 18093-18125（含首尾）| ~5128 字节 | 标题/源码: ApeEscape3_Recomp/docs/RD_RTT_PLAN.md | 内嵌 SHA256=df712a916fe7d886503c1c367f7ce43d3486cc8641bc69aa148f75e776a3b210
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 18126-18243（含首尾）| ~6079 字节 | 标题/源码: ApeEscape3_Recomp/docs/REGEN.md | 内嵌 SHA256=289019a459909fbac9bda77bd03f628469ba79b65f212e6b1cff0c29e4c9985b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 18244-18389（含首尾）| ~24863 字节 | 标题/源码: ApeEscape3_Recomp/docs/RELEASE1_PLAN.md | 内嵌 SHA256=e3a9048ba111c31c3c07ce3d1a49e7fb69f611ec737060476271047f5bfa097d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 18390-18413（含首尾）| ~1735 字节 | 标题/源码: ApeEscape3_Recomp/docs/RELEASE_CHECKLIST.md | 内嵌 SHA256=a3bd3a6a5de71530f0a25484098b770dffec3a36225ef4796da90cb23e0f38fc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 18414-18528（含首尾）| ~10022 字节 | 标题/源码: ApeEscape3_Recomp/docs/RENDER_DIRECT_PLAN.md | 内嵌 SHA256=5305b8ceca9f0e5872745b1143a036d1d45769df7daaa60de7bd97fea6c3d5a3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 18529-18679（含首尾）| ~8674 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPO_HYGIENE.md | 内嵌 SHA256=f20a34590cf6fcb2f38d61f7f8bcceb5668e9bf249903f216466961758545ba6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 18680-18729（含首尾）| ~3035 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT.md | 内嵌 SHA256=0a69727a6ce34e3d07c09f31320cfaf6d9f4dcb46571664bd9d6b5e40d262bc9
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 18730-18928（含首尾）| ~13375 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GA.md | 内嵌 SHA256=f08c921c04072e816d3400795a7f72875326775fd3fbcfa3f67b53d7e75fd69f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 18929-19076（含首尾）| ~5595 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GB.md | 内嵌 SHA256=9d5078eda23db9a5819cdc0884a7a1d1add8a4af7d22bc0d1cf314ea93f0bdd4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19077-19159（含首尾）| ~3828 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GC.md | 内嵌 SHA256=d3db544cbe915e0e07feb9b4261bc65e89344fe6c1b81d7bd1e8cd2444091fe4
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19160-19245（含首尾）| ~4323 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GD.md | 内嵌 SHA256=32a744fb65cf03925cb731ad3050d06c71ab3a575d966b8191ccb711f55bb6ee
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19246-19334（含首尾）| ~5022 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GE.md | 内嵌 SHA256=1d6b12e2d7dbd76788415ab329a7ec00b8ecac9e37ca718fa7002a62f01bbdc6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19335-19395（含首尾）| ~3627 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GF.md | 内嵌 SHA256=9285084aea4edd1d7bf90bf55691d3d53b2c0a0a0aece435451a8cf39a408484
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19396-19495（含首尾）| ~4541 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GG.md | 内嵌 SHA256=326ce5f9742388f14be5c8857ebf50e41674fef2f569a9c37211bb8e85f2569a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19496-19550（含首尾）| ~3415 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GH.md | 内嵌 SHA256=6ce4304ddcbd61205dff3f13473131d87711d2f9fe5a79c58cc5efbcb4def9de
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19551-19686（含首尾）| ~7818 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GI.md | 内嵌 SHA256=076fbb64e5687e049df29c07062629fb5e63a806c8311d1469ce887762a5916d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19687-19785（含首尾）| ~4916 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GJ.md | 内嵌 SHA256=6efeb68219fc906e8e93130b4341d9a271fc4ae0330ec3e1322e94727f292313
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19786-19891（含首尾）| ~5839 字节 | 标题/源码: ApeEscape3_Recomp/docs/REPORT_GK.md | 内嵌 SHA256=84649a3185482d115f6fd6dfcd45b7774387c3091156b2e649ecac2c73b99921
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19892-19923（含首尾）| ~4001 字节 | 标题/源码: ApeEscape3_Recomp/docs/RESOLUTION_PLAN.md | 内嵌 SHA256=4ae7730627a35ad0c4754c288224220b3c6628286df3edeb3b7afef63188933d
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19924-19986（含首尾）| ~6565 字节 | 标题/源码: ApeEscape3_Recomp/docs/REVERSAL_MEMO.md | 内嵌 SHA256=ca64aea3ac7ad76ce53818ed899ba2626315235452b655f9cb17cb8a6081b211
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 19987-20030（含首尾）| ~2825 字节 | 标题/源码: ApeEscape3_Recomp/docs/ROUTES.md | 内嵌 SHA256=c808ec9984936872203e1cac780c5ae4dd2608a0a9665eeae5a4a553aff13cf9
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 20031-20108（含首尾）| ~11749 字节 | 标题/源码: ApeEscape3_Recomp/docs/RTT_ANALYSIS.md | 内嵌 SHA256=f3b3465d03ab70eef44f94a5edc8a926f307b5898cb1864e4abbf8d9a6b67045
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 20109-20350（含首尾）| ~13436 字节 | 标题/源码: ApeEscape3_Recomp/docs/SG2_SPEC.md | 内嵌 SHA256=fd2a0e4265fafcac9fc412d40f5e8eee593d9239b66cf914f7b35c5393a3cbd7
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 20351-20412（含首尾）| ~5039 字节 | 标题/源码: ApeEscape3_Recomp/docs/SPU2_REVERB.md | 内嵌 SHA256=c764c04019d6fc0fe67df2f4f1cb350e5b0ee42198a75d7a9e51ca9a2b705ac5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 20413-20449（含首尾）| ~2541 字节 | 标题/源码: ApeEscape3_Recomp/docs/STATUS_2026-11-10.md | 内嵌 SHA256=a6ee12d6810e46ebc2629b733c4222f0257a6d31f77b8ec508660e19228370bb

## 起始时先写一行（便于续作）
`START\tunit_11\t<当前时间>`

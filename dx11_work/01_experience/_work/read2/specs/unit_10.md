# 阅读分片任务 unit_10（archive_p2）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_10.md`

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


## 本分片条目（共 23 条，总 672326 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 8343-8645（含首尾）| ~36281 字节 | 标题/源码: 审查结果/新版参考MD与项目差异审查.md | 内嵌 SHA256=c10c81a8a57e07d341fae10057202906a42e803b31cf19c9d1e22933313f94b3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 8646-8788（含首尾）| ~16152 字节 | 标题/源码: 审查结果/项目审查与低帧率诊断.md | 内嵌 SHA256=b6ef78d991321e54582ffa998a2036c3ad2bb59182ca463f810795e31b9e0d66
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 8789-10255（含首尾）| ~175050 字节 | 标题/源码: ApeEscape3_Recomp/NOTES.md | 内嵌 SHA256=1946cd013c2a6d1d02314c5df2b5b8f7095f7edb63b21c041fd7ee3e783ea05b
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 10256-10602（含首尾）| ~36226 字节 | 标题/源码: ApeEscape3_Recomp/PLAN.md | 内嵌 SHA256=e0d8fa8069f42e4f6e0a5c9fa0311079d35956d05239182ca5d65d8096ca6b3f
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 10603-10750（含首尾）| ~6683 字节 | 标题/源码: ApeEscape3_Recomp/README.md | 内嵌 SHA256=4ea9d55cb145b3e80d328b158b67482e114036f9610fa543a2e2bb0f184e3248
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 10751-10815（含首尾）| ~6701 字节 | 标题/源码: ApeEscape3_Recomp/docs/AUDIO_PLAN.md | 内嵌 SHA256=f1764d36bbea506ad9a6bacd0ccec01e71c5e64c1c865b443af822fe878f1adb
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 10816-11484（含首尾）| ~88202 字节 | 标题/源码: ApeEscape3_Recomp/docs/AUTONOMOUS_LOG.md | 内嵌 SHA256=41a50bf05a143b469136f91861e80202043e2bca7369ffd27cddc2f32c59a0b1
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 11485-11697（含首尾）| ~41438 字节 | 标题/源码: ApeEscape3_Recomp/docs/CAPABILITY_AUDIT.md | 内嵌 SHA256=eb9864ef9154c57bacb83e6354d7592adf91a7eba7ee30268f0405f1a8d6d921
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 11698-12109（含首尾）| ~24548 字节 | 标题/源码: ApeEscape3_Recomp/docs/CID1_SPEC.md | 内嵌 SHA256=8eef3a23a6ee26bbb41b5ef3c273e5cd4b1375524ce883a51a68dcbaa9543dbf
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 12110-12216（含首尾）| ~8553 字节 | 标题/源码: ApeEscape3_Recomp/docs/CODEGEN_PLAN.md | 内嵌 SHA256=e1367e3ee4bb203bd918657f6a5aa81ee7279ea2c527db79b74ecb3e1f75f25e
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 12217-12450（含首尾）| ~17104 字节 | 标题/源码: ApeEscape3_Recomp/docs/DBC_SPEC.md | 内嵌 SHA256=40f3cdbcc45c3bfc4caf18dbfeb95e2251993583aa3bd1027dcfe1195c045d21
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 12451-12760（含首尾）| ~35381 字节 | 标题/源码: ApeEscape3_Recomp/docs/DECOMP_LOG.md | 内嵌 SHA256=1929757849373806863a71524e291027ac361611007af4d35d98d761f4bd01c6
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 12761-12836（含首尾）| ~5484 字节 | 标题/源码: ApeEscape3_Recomp/docs/DEV_LOOP_PLAN.md | 内嵌 SHA256=e5f9bfb64b76ddcefe2facce5b92144210b997ce7238c77cd6a737545b9eb11c
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 12837-12884（含首尾）| ~2425 字节 | 标题/源码: ApeEscape3_Recomp/docs/DISCORD_SETUP.md | 内嵌 SHA256=274baba86f5b9af20e59ba76c38bd6f63f3b847485e8ad61b6a9553705e4e813
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 12885-13442（含首尾）| ~58655 字节 | 标题/源码: ApeEscape3_Recomp/docs/EE_GFX_DATA_MODEL.md | 内嵌 SHA256=3d2d1e2dc2cde8b16cc2dbdd24d68b237f2e388742d0fc327d32b9e717b398bb
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 13443-14280（含首尾）| ~77866 字节 | 标题/源码: ApeEscape3_Recomp/docs/EE_RENDER_MAP.md | 内嵌 SHA256=f61f283648591026350cb5f9c4745ddeac0a4ea2d58f62d9e65099df7f4d8579
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 14281-14418（含首尾）| ~3908 字节 | 标题/源码: ApeEscape3_Recomp/docs/EE_TODO.md | 内嵌 SHA256=4fbdb9da891dc155559f1abb4759f8d3720e2197162dd7c967632c3b7493c85a
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 14419-14447（含首尾）| ~4824 字节 | 标题/源码: ApeEscape3_Recomp/docs/EFFECTS_PLAN.md | 内嵌 SHA256=bddb71186fe4b362ecca8411e57ceac952856d4cbb22d621363d3fb4ebdb6904
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 14448-14559（含首尾）| ~8482 字节 | 标题/源码: ApeEscape3_Recomp/docs/ENH_LEVEL_DATA.md | 内嵌 SHA256=3a538ec321ef9012515a84fdf7e57f933e041def58386cf35956b126f074bbed
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 14560-14748（含首尾）| ~8164 字节 | 标题/源码: ApeEscape3_Recomp/docs/ENTRY_COVERAGE.md | 内嵌 SHA256=7d564f0f6fbb1181bd5c725e748e60a2aacd59d773c8b8ff13f404c9e55c04a5
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 14749-14774（含首尾）| ~2987 字节 | 标题/源码: ApeEscape3_Recomp/docs/FG_RUN_LOG.md | 内嵌 SHA256=158ead2cd18b91c8a597ef11ca5a9f9907d4cf38fe3d1fd7d03098b7d52923f3
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 14775-14802（含首尾）| ~3400 字节 | 标题/源码: ApeEscape3_Recomp/docs/FG_RUN_PLAN.md | 内嵌 SHA256=fe7f59c2e4e7d2c66207e88a4e41f0b57cfbc85a3f49ba231773233a82b6a790
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 14803-14872（含首尾）| ~3812 字节 | 标题/源码: ApeEscape3_Recomp/docs/FRAME_GEN_PLAN.md | 内嵌 SHA256=8c4a98547292748f34a4afc8451ddc78901d8cc0173f8f7cb626213cadeaaee7

## 起始时先写一行（便于续作）
`START\tunit_10\t<当前时间>`

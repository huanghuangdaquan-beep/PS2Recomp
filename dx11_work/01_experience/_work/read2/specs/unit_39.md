# 阅读分片任务 unit_39（archive_p3）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_39.md`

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


## 本分片条目（共 13 条，总 679129 字节）

- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 282225-288086（含首尾）| ~229633 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_gfx_vk.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 288087-288187（含首尾）| ~4015 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_gfx_vk.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 288188-289279（含首尾）| ~46666 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_grass.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 289280-289355（含首尾）| ~2511 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_grass.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 289356-291926（含首尾）| ~90274 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_lamps.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 291927-292469（含首尾）| ~19620 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_lamps.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 292470-292773（含首尾）| ~11666 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_memprobe.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 292774-293660（含首尾）| ~39531 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_relief_vk.inc
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 293661-295200（含首尾）| ~60921 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 295201-295283（含首尾）| ~3477 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 295284-296553（含首尾）| ~56030 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery_decode.cpp
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 296554-296615（含首尾）| ~2380 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery_decode.h
- ARCLINES `C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md` | 行 296616-299231（含首尾）| ~112405 字节 | 标题/源码: ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery_vk.inc

## 起始时先写一行（便于续作）
`START\tunit_39\t<当前时间>`

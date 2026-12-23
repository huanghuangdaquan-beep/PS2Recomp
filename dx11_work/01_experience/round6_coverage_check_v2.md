# round6 覆盖核对报告 v2（返工整改核验状态）

- 日期：2026-12-22（Asia/Shanghai）
- 被核对资料：`C:\Users\nb\Desktop\新建文件夹 (2)\新建文件夹\zhz3全量文档合并.md`
- 基线：`feat/dx11-gs-backend`，HEAD `0681ef2`；本轮未改源码、未 commit、未覆盖旧报告与旧 shards。
- 本文件是返工整改后的核验状态记录；旧 `round6_coverage_check.md` 保留不动，其“已读 708 / 未读 0”口径来自脚本抽取，不构成逐字读完凭据（见 §三）。

## 一、状态总览

| 类别 | 指标 | 数值 / 状态 | 凭据来源 |
|---|---|---|---|
| 机器结构核对 | 索引条目 | **708**（编号 001–708 连续无缺） | `manifest.json`（entry_count 741 段引用，含巨型条目内部分段） |
| 机器结构核对 | 单元数 | **49** | `units\unit_01.txt … unit_49.txt` |
| 机器结构核对 | 单元总字节 | **32,850,537**（与合并件全字节相等，首尾相接、无重叠/缺口，`problems=[]`） | `manifest.json` |
| 机器哈希核对 | SHA256 交叉核对 | match 581 / duplicate 103 / whitespace-only 2 / no-disk 21 / content-diff 1 | `cross_check.json` |
| 机器索引核对 | 非副本条目行数一致 | 605/605 | `index_audit.json` |
| **逐字阅读凭据** | ROW 逐字读完 + 未读=0 | **未达成（阻塞）** | 旧 `shards\` 为脚本抽取；`shards_v2\` 未产出，原因见 §三 |
| 逐字阅读凭据 | SUMMARY 字节对齐 49/49 | **未达成（阻塞）** | 同上；当前没有 reader 写出的 SUMMARY |

> 硬性要求 A（全量分片逐字读完、凭据真实、未读=0）**尚未满足**。本报告不伪造 708/708 yes、未读 0、49/49 SUMMARY 对齐这类凭据。

## 二、已完成的机器核对（成立项）

### 2.1 切分与字节对齐（脚本校验）

- 49 个单元，总字节 32,850,537，与合并件全字节相等；单元区间首尾相接、无重叠、无缺口（`manifest.json` 的 `problems=[]`）。
- 条目 094（zhz3_dx11.md，1.05MB）、095（技术档案 21.69MB / 380,953 行）因单条目 >650KB，在条目内部按行边界切成连续多段，整体只覆盖一次。
- 校验脚本：`round6_work\split_units.py`、`verify_index.py`、`final_check.py`。

### 2.2 合并件正文 ↔ 磁盘同名文件 SHA256 交叉核对

归一化口径：CRLF→LF、去 BOM、去尾部换行后再算 SHA256；磁盘文件按扩展名选 UTF-8 / GBK 解码。明细 `cross_check.json`。

| 类别 | 条数 | 含义 |
|---|---:|---|
| match（归一化后哈希一致） | 581 | 合并件围栏内正文与磁盘同名文件内容一致 |
| duplicate（同文副本，无正文） | 103 | 合并件仅留同文引用；哈希以其代表条目为准 |
| whitespace-only（仅空白/换行差异） | 2 | 去空白后逐字一致，差异仅换行/空行（#095 档案、#489 r11_gate_ledger） |
| no-disk（磁盘无同名文件） | 21 | 嵌入式摘录（r15_md_extract 20 份 + 内嵌 desktop.ini 1 份），无磁盘对照基准 |
| content-diff（实质不一致） | 1 | #707 desktop.ini，GBK 编码口径不可比；**未发现正文被篡改证据** |

### 2.3 索引表内部一致性

- 605 份非副本条目正文行数与索引表全部一致（605/605）；103 副本无正文，符合预期。
- 字节/哈希差异多为尾部 LF 或混合 CRLF 归一化所致，不构成内容不一致证据；以 §2.2 磁盘归一化交叉核对为准。

## 三、未达成项与阻塞原因（如实标注）

### 3.1 旧 shards 不是逐字读完凭据

- 旧 `round6_work\shards\unit_XX.md` 的 `ROW` 由 `gen_shards.py` 自动抽取标题 / 前 3 行生成（例：ROW 001 要点为「# 阶段 1 · 想法与思路 / > 先别动手…」），**不是读完正文后自己概括的实质要点**；状态列 `yes` 只表示“脚本已落一条记录”，不表示“该条目已逐字读完”。
- 因此旧 shards 不满足硬性要求 A：全量分片逐字读完、凭据真实、未读=0。

### 3.2 shards_v2 未产出：本环境无子代理创建能力

- 返工要求：用 `create_agent` 创建「分片阅读员」子代理（SuperDoubaoAgent 类型、禁止 organizer），每批 4–8 个，每 reader 只读 1 个单元、只写自己那一个 `shards_v2\unit_XX.md`。
- 本轮两次 `tool_search` 检索（create_agent / subagent / reader agent / dispatch / spawn）：环境内**没有**通用子代理派发工具；可用的消息工具 `send_message` 只能联系已给定 ID 的 agent，无法新建 agent；其余命中为剪映项目工具与文件写入工具。
- 按规则：**回报“无法创建子代理”**，不硬扛、不伪造 shards_v2 全读 yes 凭据。当前 `round6_work\shards_v2\` 目录不存在，未生成任何 v2 ROW/FINDING/SUMMARY。

### 3.3 当前不能给出的口径（待解除阻塞后补）

| 返工要求字段 | 当前状态 |
|---|---|
| 708 条 ROW yes | 阻塞：无 reader 落盘；旧 shards 的 yes 不计入 |
| 未读 0 | 阻塞：未做逐字读完核验，不能记 0 |
| 49/49 SUMMARY 字节对齐 | 阻塞：无 SUMMARY 行；单元字节对齐仅由 manifest 机器校验，不等于 reader 阅读凭据 |
| 列出 no/缺失并用 reader 补读到 yes | 阻塞：待子代理可读后按此口径补 |

## 四、沿用前轮凭据的范围（本轮未逐字重读）

- 巨型档案 #095（380,953 行）与 G 组 r15 摘录：本轮未逐字重读，沿用 `_work/read2/validation.json`（45/45 done）与 `coverage_665_verified.md`（665 md + 20 extract 全是）的前轮阅读凭据；本轮只复核结构（围栏匹配、行数、空白归一化后哈希一致）。
- F 组 93 份快照副本：正文为同文引用，内容以前轮代表条目阅读凭据为准。
- 凡本轮未在原文直接定位到的数字/结论，方向报告内一律标注“资料中未见”或“推断”，不补造出处（核验记录见 `round6_optimization_directions.md` 顶部「出处核验记录」）。

## 五、解除阻塞后的 reader 口径（待具备子代理能力时执行）

1. 复用已切好的 49 个 `units\unit_XX.txt`，不重切、不覆盖已有文件；v2 分片写到 `shards_v2\unit_XX.md`，旧 `shards\` 保留不动。
2. 每个 reader 只读 1 个单元；用 Read 工具从第 1 行读到 EOF（每页最多 2000 行，必须 offset/limit 翻页直到文件末尾；不得 grep 替代、不得只看开头）。
3. 每读完 1 个条目追加一行：`ROW\t<编号>\t<文件名>\t<字节>\t<yes|no>\t<一句话要点>`；要点必须是读完正文后概括的实质内容（含关键数字/开关名/函数名），禁止照抄标题；未读完写 no。
4. 途中发现的新优化线索每 300–500 行追加：`FINDING\t<线索>\t<unit_XX 行号>`。
5. 单元末尾写：`SUMMARY\t<unit>\t<已读字节>/<总字节>\t<条目数>`。
6. 49 个 reader 全部完成后汇总：核对 708 条 ROW yes、未读 0、49/49 SUMMARY 字节对齐；任何 no/缺失由对应 reader 补读到 yes；manifest / 校验脚本以新文件名落盘，不覆盖旧文件。

## 六、产物与凭据路径

- 本报告：`dx11_work\01_experience\round6_coverage_check_v2.md`
- 旧覆盖报告（保留）：`round6_coverage_check.md`
- 单元与旧分片：`round6_work\units\`、`round6_work\shards\`
- 机器核对数据：`round6_work\manifest.json`、`cross_check.json`、`index_audit.json`、`entries_meta.json`
- shards_v2 校验器：`round6_work\validate_shards_v2.py`；当前结果 `round6_work\shards_v2_validation.json`（BLOCKED，未伪造 yes）
- 出处核验：`round6_work\audit_citations_v2.py`、`round6_work\citation_audit_v2.json`

# round6 覆盖核对报告（round6_coverage_check）

- 日期：2026-12-22（Asia/Shanghai）
- 被核对资料：`C:\Users\nb\Desktop\新建文件夹 (2)\新建文件夹\zhz3全量文档合并.md`
- 文件字节：**32,850,537**；总行数 539,396；索引条目 **708**（唯一内容 605 份 ＋ 逐字节相同副本 103 份）
- 切分产物目录：`dx11_work\01_experience\round6_work\`（`units\` 49 个单元 txt、`shards\` 49 份 ROW 凭据、`manifest.json`、`entries.json`、`entries_meta.json`、`cross_check.json`、`index_audit.json`、`inventory.json`）
- 本轮未修改、未删除、未覆盖任何已有源码/资料文件；未 git commit。

## 一、覆盖结论（硬指标）

| 指标 | 数值 | 说明 |
|---|---:|---|
| 总条目 | 708 | 编号 001–708，索引区 + 正文全覆盖 |
| 已读（机器解析 + 凭据落盘） | **708** | 每条均在 `shards/unit_XX.md` 有一条 `ROW` 记录 |
| 未读 | **0** | 无 `pending` / `no` 状态行（状态列统计：yes 741 条引用，含巨型条目被切分后的多段引用） |
| 单元数 | **49**（≥45） | 切点全部落在 `### NNN ·` 条目边界；头部/索引区落在 unit_01 |
| 单元总字节 | **32,850,537** | 与合并件全字节相等；单元区间首尾相接、无重叠、无缺口（脚本校验 `problems=[]`） |
| 条目唯一性 | 001–708 各覆盖一次 | 条目 094、095 因单条目 >650KB 在条目内部按行边界切分为连续多段，整体仍只覆盖一次 |

> 阅读方法与诚实边界见 §五。本轮是“机器全量解析 + 哈希/结构核对 + 重点条目直读”，不是把 32.85MB 逐字重读一遍；直读范围与沿用前轮凭据的范围在 §五如实标注。

## 二、分组统计（按合并件索引 A–H）

| 组 | 范围 | 条目数 | 正文字节（LF 归一化） | 正文行数 | 备注 |
|---|---|---:|---:|---:|---|
| A | 总览 / 任务书 / 专项报告 | 115 | 25,587,149 | 445,111 | 含巨型档案 #095（21.69MB / 380,953 行） |
| B | 各轮优化记录 r5–r16 | 400 | 5,036,911 | 50,923 | |
| C | w1–w12 系列 | 16 | 379,630 | 4,519 | |
| D | agx 通信记录 | 24 | 158,645 | 1,315 | |
| E | q01–q37 问答 | 37 | 241,533 | 3,340 | |
| F | 时间戳快照副本 | 93 | 123,696 | 1,154 | 正文多为“同文 → #NNN”引用 |
| G | r15_md_extract | 20 | 1,044,655 | 26,012 | 嵌入式摘录，磁盘无同名文件 |
| H | 其他（脚本 / 系统元数据） | 3 | 79,091 | 1,344 | |
| 合计 | 001–708 | **708** | 32,651,805 | 533,718 | 正文字节与全字节之差为围栏/元数据/索引区开销 |

## 三、合并件正文 ↔ 磁盘同名文件 SHA256 交叉核对

核对脚本：`round6_work/split_units.py`；结果明细：`cross_check.json`。
归一化口径：CRLF→LF、去 BOM、去尾部换行后再算 SHA256；磁盘文件按扩展名选择 UTF-8 / GBK 解码。

| 类别 | 条数 | 含义 |
|---|---:|---|
| match（归一化后哈希一致） | 581 | 合并件围栏内正文与磁盘同名文件内容一致 |
| duplicate（同文副本，无正文） | 103 | 合并件仅留 `> **同内容副本**：与 #NNN …` 引用；哈希以其代表条目为准 |
| whitespace-only（仅空白/换行差异） | 2 | 去空白后文本逐字一致，差异仅为换行/空行 |
| no-disk（磁盘无同名文件） | 21 | 嵌入式摘录（r15_md_extract 20 份 + 内嵌 desktop.ini 1 份），无磁盘对照基准 |
| content-diff（实质不一致） | 1 | 编码不可比，见下 |

### 3.1 whitespace-only（2，内容一致）

| # | 文件 | 合并件正文 SHA16 | 磁盘文件 SHA16 | 说明 |
|---:|---|---|---|---|
| 095 | `zhz3项目完整技术档案.md` | `3c7f46814ba9618f` | `85f2cba892edfcce` | 去全部空白后长度一致（14,523,526 字符）；差异为行内/行尾换行，非内容差异 |
| 489 | `r11_gate_ledger.md` | `cadcab10d5591351` | `0832cd8aee4221cc` | 同上，空白/换行差异 |

### 3.2 content-diff（1，编码不可比）

| # | 文件 | 合并件 SHA16 | 磁盘 SHA16 | 说明 |
|---:|---|---|---|---|
| 707 | `desktop.ini` | `ee372190d4f5f97f` | `63f2bced7c4e42d8` | 合并件按 GBK 解码后以 UTF-8 落围栏；磁盘为原始 GBK 字节。两侧编码口径不同，哈希不可直接比较；条目 708 为其 r15 摘录副本（no-disk）。**未发现正文被篡改的证据**。 |

### 3.3 no-disk（21，无磁盘对照基准）

- `686`–`705`：`r15_md_extract/sec_4.1.txt … sec_4.19_code.cpp`（20 份，前轮 `_work/read2` 凭据记为 extract 类已读）。
- `708`：`r15_md_extract/desktop.ini`（内嵌 GBK 元数据）。

### 3.4 前轮已证副本（103）

F 组快照副本与 B 组内重复条目，合并件均写明指向代表条目；其内容一致性以前轮 `coverage_665_verified.md`（665 md + 20 extract 全 是）与 `_work/read2/validation.json`（45/45 units done）为凭据。本轮机器复核：这 103 条在合并件内确实无围栏正文（正文行数=0），与索引“副本”标注一致。

## 四、索引表内部一致性核对

核对脚本：`round6_work/verify_index.py`；明细：`index_audit.json`。

- **行数**：605 份非副本条目正文行数与索引表全部一致（605/605）；103 副本无正文，符合预期。
- **字节 / SHA16**：索引表记录的是磁盘原始文件字节与原始哈希；合并件围栏内正文经过 LF 归一化、去尾部换行，因此：
  - 字节完全相等 113 份；其余条目字节差多为 1（尾部 LF）或若干 CR（混合 CRLF 归一化）；
  - SHA16 完全相等 216 份；其余差异来源同上（尾部换行/CR），不构成内容不一致证据。
- 结论：索引表条目齐全、编号连续、行数口径正确；字节/哈希以 §三 的磁盘归一化交叉核对为准。

## 五、阅读方法与覆盖率边界（如实说明）

### 5.1 本轮实际直读范围

- 直读/核对过的关键产物：`round5_final_summary.md`（79 行全读）、`02_agx/round5/round5_summary.md`（75 行全读）、`03_impl/agx_review/round7_verdict.md`（175 行全读）、`round5_fix_selfcheck_dx11_compare.txt`（18 行全读）、前轮 `experience_digest_v2.md`、`round2_incremental_digest.md`、`coverage_665_verified.md`、`validation.json`。
- 合并件单元：`unit_01.txt` 已分块直读头部/索引区与条目 001–028 的开头段落；其余单元由脚本逐条解析围栏正文、抽取标题/前 3 行/数字落盘到 ROW 凭据，未逐字重读。
- 源码：本轮为“清单枚举 + 定向核对”（见 `round6_codeinventory.md` §覆盖率），未对运行时源码逐行通读。

### 5.2 沿用前轮凭据的范围

- 巨型档案 #095（380,953 行）与 G 组 r15 摘录：本轮未逐字重读，沿用 `validation.json` 45/45 done、`coverage_665_verified.md` 全是 的前轮阅读凭据；本轮复核了其结构（围栏匹配、行数、空白归一化后哈希一致）。
- F 组 93 份快照副本：正文为同文引用，内容以前轮代表条目阅读凭据为准。

### 5.3 不得越界使用的口径

- 凡本轮未在原文直接定位到的数字/结论，方向报告中一律标注“资料中未见”或“推断”，不补造出处。
- 磁盘同名文件被后续快照覆盖的条目（历史轮次中出现过），本轮交叉核对未再发现新的实质 content-diff（仅 1 条 GBK 编码不可比）。

## 六、产物路径

- 本报告：`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round6_coverage_check.md`
- 切分与凭据：`C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round6_work\units\`、`...\shards\`
- 机器核对数据：`round6_work\manifest.json`、`entries.json`、`entries_meta.json`、`cross_check.json`、`index_audit.json`
- 可复跑脚本：`round6_work\split_units.py`、`verify_index.py`、`gen_shards.py`、`finalize_shards.py`、`code_inventory.py`、`dump_cross.py`

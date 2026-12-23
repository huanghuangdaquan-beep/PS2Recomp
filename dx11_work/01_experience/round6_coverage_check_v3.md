# round6 覆盖校验 v3（round6_coverage_check_v3）

- 基线：分支 `feat/dx11-gs-backend`，HEAD `0681ef2`；校验时间 2026-12-22。
- 本轮只做静态复核与状态落账；**未重读 32MB 归档资料**，未改动 `shards_v2/` 既有分片内容，未伪造任何 `yes` 凭据。
- 机器可读凭据：`dx11_work/01_experience/round6_work/shards_v2_validation_v3.json`（由 `validate_shards_v3.py` 生成，2026-12-22 14:13）。本报告所有数字均来自该 JSON；脚本口径见 `validate_shards_v3.py:25-115`。
- 与 v2 的关系：`round6_coverage_check_v2.md` 落账时 shards_v2 分片尚未落盘；v3 时 49 个单元中 48 个已有分片，校验脚本已跑过一遍 ROW / SUMMARY 对账。

## 一、汇总数字（v3 JSON `totals`）

| 指标 | 值 | 说明 |
|---|---:|---|
| 单元总数 `units` | 49 | manifest 切片总数 |
| 已有分片 `units_with_shard` | 48 | 仅 `unit_49` 缺分片文件 |
| 应覆盖条目 `expected_entries` | 741 | 各单元 parts 中带编号的条目合计 |
| 已落 ROW `covered_rows` | 399 | 分片里能找到对应编号的条目 |
| 其中 `yes` | 397 | 状态严格为 yes |
| 非 yes（partial / 其他） | 2 | 见 §三 未决条目 |
| 未读 `unread` | 342 | 741 − 399，尚无 ROW 凭据 |
| SUMMARY 对账通过 `summary_ok` | 20 | SUMMARY 行字节数与 manifest 一致 |
| SUMMARY 缺失 `summary_missing` | 17 | 分片无 SUMMARY 行 |
| SUMMARY 字节不符 `summary_mismatch` | 11 | 有 SUMMARY 行但字节数对不上 |
| FINDING 行合计 `finding_lines_total` | 851 | 分片内 FINDING 标注条数 |

口径提醒：`yes_rows=397` 不等于“397 条结论已核实通过”；它只表示该条目在分片内被标注为 yes，条目内容本身仍受分片阅读深度限制。未读的 342 条在补齐前一律按 **partial / blocked** 处理，不得在方向报告或自检结论里当作已核实。

## 二、单元分片现状（逐单元）

状态列：`ok` = SUMMARY 对账通过；`missing` = 无 SUMMARY 行；`mismatch` = SUMMARY 字节不符。`miss` = 缺 ROW 条目数；`notyes` = ROW 存在但状态非 yes。

| 单元 | 应覆盖 | 已落 ROW | 缺 ROW | 非 yes | SUMMARY |
|---|---:|---:|---:|---:|---|
| unit_01 | 28 | 8 | 21 | 0 | missing |
| unit_02 | 11 | 11 | 0 | 0 | ok |
| unit_03 | 37 | 37 | 0 | 0 | missing |
| unit_04 | 18 | 18 | 0 | 0 | ok |
| unit_05 | 2 | 2 | 0 | 0 | ok |
| unit_06 | 1 | 1 | 0 | 0 | mismatch |
| unit_07 | 1 | 1 | 0 | 0 | mismatch |
| unit_08 | 1 | 1 | 0 | 0 | mismatch |
| unit_09 | 1 | 1 | 0 | 0 | missing |
| unit_10 | 1 | 1 | 0 | 0 | ok |
| unit_11 | 1 | 1 | 0 | 0 | ok |
| unit_12 | 1 | 1 | 0 | 0 | mismatch |
| unit_13 | 1 | 1 | 0 | 0 | mismatch |
| unit_14 | 1 | 1 | 0 | 0 | mismatch |
| unit_15 | 1 | 1 | 0 | 0 | ok |
| unit_16 | 1 | 1 | 0 | 0 | ok |
| unit_17 | 1 | 1 | 0 | 0 | mismatch |
| unit_18 | 1 | 1 | 0 | 0 | ok |
| unit_19 | 1 | 1 | 0 | 0 | ok |
| unit_20 | 1 | 1 | 0 | 0 | mismatch |
| unit_21 | 1 | 1 | 0 | 0 | mismatch |
| unit_22 | 1 | 1 | 0 | 0 | ok |
| unit_23 | 1 | 1 | 0 | 0 | ok |
| unit_24 | 1 | 1 | 0 | 0 | mismatch |
| unit_25 | 1 | 1 | 0 | 0 | ok |
| unit_26 | 1 | 1 | 0 | 0 | ok |
| unit_27 | 1 | 1 | 0 | 0 | mismatch |
| unit_28 | 1 | 1 | 0 | 0 | missing |
| unit_29 | 1 | 1 | 0 | 0 | ok |
| unit_30 | 1 | 1 | 0 | 0 | ok |
| unit_31 | 1 | 1 | 0 | 0 | ok |
| unit_32 | 1 | 1 | 0 | 0 | ok |
| unit_33 | 1 | 1 | 0 | 0 | ok |
| unit_34 | 1 | 0 | 1 | 0 | missing |
| unit_35 | 1 | 0 | 1 | 0 | missing |
| unit_36 | 1 | 1 | 0 | 0 | ok |
| unit_37 | 12 | 9 | 3 | 0 | missing |
| unit_38 | 16 | 16 | 0 | 0 | ok |
| unit_39 | 31 | 30 | 1 | 1 | missing |
| unit_40 | 63 | 46 | 17 | 0 | missing |
| unit_41 | 69 | 56 | 13 | 0 | missing |
| unit_42 | 68 | 31 | 37 | 0 | missing |
| unit_43 | 77 | 26 | 51 | 0 | missing |
| unit_44 | 34 | 19 | 15 | 0 | missing |
| unit_45 | 46 | 37 | 9 | 0 | missing |
| unit_46 | 24 | 7 | 17 | 0 | missing |
| unit_47 | 151 | 18 | 133 | 0 | missing |
| unit_48 | 6 | 0 | 6 | 0 | missing |
| unit_49 | 17 | — | 0 | 0 | missing（分片文件缺失） |

> 单元编号对应归档切片（历史文档 / cross-check 条目），**不是源码文件**；源码结论以 `round6_directions_delta.md` 的定向 file:line 核验为准。

## 三、未决 / 非 yes 条目明细

- `unit_04:094`：状态 `partial`（v3 JSON `not_yes_list`）。
- `unit_39:149`：状态字段为 `27行`（非标准 yes/partial 词表；脚本 `validate_shards_v3.py:58` 仅认 `yes`/`partial`，故计入非 yes）。需补标标准状态或在分片内注明 27 行阅读深度。
- `unit_49`：分片文件 `shards_v2/unit_49.md` 不存在（v3 JSON `units[49].shard_exists=false`），17 条待读；先补分片再对账。

## 四、缺口分布与后续补齐口径

1. **缺口最重的单元**：`unit_47`（151 条缺 133）、`unit_43`（77 缺 51）、`unit_42`（68 缺 37）、`unit_46`（24 缺 17）、`unit_40`（63 缺 17）、`unit_44`（34 缺 15）、`unit_41`（69 缺 13）、`unit_45`（46 缺 9）、`unit_01`（28 缺 21）、`unit_48`（6 缺 6）、`unit_34/35/37/39`（各缺 1–3）。
2. **补齐顺序建议**：先补 `unit_49` 分片文件 → 再补 §四.1 缺口单元的 ROW → 最后修 SUMMARY（17 missing + 11 mismatch）。
3. **补齐规则**：
   - 每条补读后按分片模板写 `ROW\t<编号>\t<名称>\t<字节>\t<状态>\t<备注>`；状态只能取 `yes` / `partial`，未读透的写 `partial`，禁止写 `yes`。
   - SUMMARY 行须回填与 manifest 一致的字节数（脚本对账口径：`validate_shards_v3.py:79-91`）。
   - 改完重跑 `validate_shards_v3.py`，刷新 `shards_v2_validation_v3.json`；本报告数字以重跑结果为准。
4. **不得做的事**：不改 `shards_v2/` 既有分片的已读结论；不把未读条目挪到 yes；不据此报告对外宣称“归档已全量覆盖”。

## 五、与源码核验的边界

- 本覆盖只反映“归档资料分片”的阅读进度；`round6_optimization_directions.md` 中 D1–D14 各方向是否落地，以工作区源码定向核验为准，凭据见 `round6_directions_delta.md`。
- 已知归档侧未读透的部分（342 条）若被方向报告引用为“证据”，需在补齐后复核；当前凡引用未读分片的结论，口径均为 **待实测 / 待复核**。

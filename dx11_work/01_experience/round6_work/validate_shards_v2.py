# -*- coding: utf-8 -*-
"""
shards_v2 校验器（返工整改用；不覆盖旧 verify_index.py / manifest.json）。

用途：待子代理 reader 把逐字读完凭据写到 round6_work/shards_v2/unit_XX.md 后，
本脚本对照 manifest.json 校验：
  1) ROW 编号覆盖该单元全部条目，无重复；文件名/字节与索引一致；
  2) SUMMARY 存在：已读字节/总字节与单元字节对齐，条目数一致；
  3) 汇总 ROW yes / no / 缺失；任何 no 或字节不齐列入报告，待 reader 补读到 yes。

当前 shards_v2 未产出时，脚本如实输出 blocked / 0 行，不伪造 yes 凭据。
结果：shards_v2_validation.json。
"""
import json, os, re

ROUND6 = os.path.dirname(os.path.abspath(__file__))
MANIFEST = os.path.join(ROUND6, "manifest.json")
SHARDS_V2 = os.path.join(ROUND6, "shards_v2")

manifest = json.load(open(MANIFEST, encoding="utf-8"))
index = {int(k): v for k, v in manifest["index"].items()}
units = manifest["manifest"]

report = {"units": [], "totals": {}, "blocked": False}

if not os.path.isdir(SHARDS_V2):
    report["blocked"] = True
    report["note"] = "shards_v2 目录不存在：本环境无 create_agent 派发能力，reader 凭据未产出，未伪造 yes。"
else:
    for u in units:
        unit = u["unit"]
        path = os.path.join(SHARDS_V2, f"{unit}.md")
        expected = list(range(u["entry_first"], u["entry_last"] + 1))
        rec = {
            "unit": unit, "expected_entries": len(expected),
            "unit_bytes": u["bytes"], "row_nums": [], "rows_no": [],
            "row_missing": [], "row_name_bytes_mismatch": [],
            "summary": None, "summary_byte_mismatch": [], "exists": os.path.isfile(path),
        }
        rows = []
        if os.path.isfile(path):
            for ln in open(path, encoding="utf-8", errors="replace"):
                parts = ln.rstrip("\n").split("\t")
                if not parts or not parts[0]:
                    continue
                if parts[0] == "ROW" and len(parts) >= 5:
                    num = int(parts[1]); name = parts[2]; byte = int(parts[3]); state = parts[4]
                    rows.append((num, name, byte, state))
                    rec["row_nums"].append(num)
                    if state != "yes":
                        rec["rows_no"].append(num)
                    idx = index.get(num)
                    if idx is None or idx["name"] != name or idx["bytes"] != byte:
                        rec["row_name_bytes_mismatch"].append(
                            {"num": num, "row_name": name, "row_bytes": byte,
                             "index_name": idx["name"] if idx else None,
                             "index_bytes": idx["bytes"] if idx else None})
                elif parts[0] == "SUMMARY" and len(parts) >= 4:
                    try:
                        read_b, total_b = [int(x) for x in parts[2].split("/")]
                        entries = int(parts[3])
                        rec["summary"] = {"read": read_b, "total": total_b, "entries": entries}
                        if read_b != u["bytes"] or total_b != u["bytes"]:
                            rec["summary_byte_mismatch"].append(
                                {"read": read_b, "total": total_b, "unit_bytes": u["bytes"]})
                        if entries != len(expected):
                            rec["summary_byte_mismatch"].append(
                                {"entries": entries, "expected": len(expected)})
                    except ValueError:
                        rec["summary"] = {"raw": parts[2:4]}
        missing = sorted(set(expected) - set(rec["row_nums"]))
        rec["row_missing"] = missing
        report["units"].append(rec)

    rows_yes = sum(1 for r in report["units"] for n in r["row_nums"]) - \
               sum(len(r["rows_no"]) for r in report["units"])
    rows_no = sum(len(r["rows_no"]) for r in report["units"])
    missing_rows = sum(len(r["row_missing"]) for r in report["units"])
    missing_summaries = [r["unit"] for r in report["units"] if r["summary"] is None]
    byte_mismatches = [r["unit"] for r in report["units"] if r["summary_byte_mismatch"]]
    report["totals"] = {
        "units": len(units), "rows_yes": rows_yes, "rows_no": rows_no,
        "missing_rows": missing_rows, "missing_summaries": missing_summaries,
        "byte_mismatch_units": byte_mismatches,
        "pass": rows_no == 0 and missing_rows == 0 and not missing_summaries and not byte_mismatches,
    }

json.dump(report, open(os.path.join(ROUND6, "shards_v2_validation.json"), "w", encoding="utf-8"),
          ensure_ascii=False, indent=1)

if report["blocked"]:
    print("BLOCKED: shards_v2 未产出（无子代理派发能力）；未伪造 yes 凭据。")
else:
    t = report["totals"]
    print(f"units={t['units']} rows_yes={t['rows_yes']} rows_no={t['rows_no']} "
          f"missing_rows={t['missing_rows']} missing_summaries={len(t['missing_summaries'])} "
          f"byte_mismatch={len(t['byte_mismatch_units'])} pass={t['pass']}")

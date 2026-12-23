#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""round6 shards_v2 覆盖校验：逐单元核对 ROW / SUMMARY / 条目覆盖。只读，只写 json 输出。"""
import json, os, re, sys, io

ROOT = r"C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round6_work"
SHARDS = os.path.join(ROOT, "shards_v2")
UNITS = os.path.join(ROOT, "units")
OUT = os.path.join(ROOT, "shards_v2_validation_v3.json")

man = json.load(open(os.path.join(ROOT, "manifest.json"), encoding="utf-8"))
units = man["manifest"]

report = {"units": [], "problems": [], "totals": {}}
covered_rows = 0
yes_rows = 0
no_list = []
missing_nums = []
sum_ok = 0
sum_missing = []
sum_mismatch = []
extra_rows = []
finding_total = 0

for u in units:
    un = u["unit"]
    exp_nums = [str(p["num"]).zfill(3) for p in u["parts"] if p.get("num") is not None]
    spath = os.path.join(SHARDS, un + ".md")
    rec = {"unit": un, "expected_refs": len(exp_nums), "expected_bytes": u["bytes"],
           "shard_exists": os.path.exists(spath)}
    if not os.path.exists(spath):
        report["problems"].append(f"{un}: shard missing")
        report["units"].append(rec)
        missing_nums.extend([un + ":" + n for n in exp_nums])
        continue
    txt = open(spath, encoding="utf-8", errors="replace").read()
    lines = txt.splitlines()
    rows = {}
    sum_line = None
    nfind = 0
    for ln in lines:
        if ln.startswith("ROW\t"):
            f = ln.split("\t")
            if len(f) >= 6:
                num = f[1].strip().lstrip("#").strip()
                rows.setdefault(num, []).append({"name": f[2], "bytes": f[3], "status": f[4].strip(), "note": f[5][:200], "nfields": len(f)})
            else:
                report["problems"].append(f"{un}: malformed ROW line ({len(f)} fields): {ln[:80]}")
        elif ln.startswith("SUMMARY\t") or ln.startswith("SUMMARY ") or ln.rstrip().startswith("SUMMARY"):
            sum_line = ln
        elif ln.startswith("FINDING\t"):
            nfind += 1
    finding_total += nfind
    rec["finding_lines"] = nfind

    # coverage of expected nums
    miss = [n for n in exp_nums if n not in rows]
    not_yes = [n for n in exp_nums if n in rows and rows[n][0]["status"] not in ("yes", "partial")]
    if miss:
        missing_nums.extend([un + ":" + n for n in miss])
    for n in exp_nums:
        if n in rows:
            covered_rows += 1
            if rows[n][0]["status"] == "yes":
                yes_rows += 1
            else:
                no_list.append(f"{un}:{n}:{rows[n][0]['status']}")
    # extras (e.g. 000 header row)
    extras = [n for n in rows if n not in exp_nums and n not in ("000", "0", "(头部与索引区)")]
    if extras:
        extra_rows.append(f"{un}:{extras}")

    # SUMMARY check
    rec["summary_line"] = (sum_line or "")[:200]
    if not sum_line:
        sum_missing.append(un)
    else:
        f = sum_line.split("\t")
        okb = False
        if len(f) >= 4 and "/" in f[2]:
            a, b = f[2].split("/", 1)
            try:
                okb = int(a.strip()) == int(u["bytes"]) and int(b.strip()) == int(u["bytes"])
            except Exception:
                okb = False
        rec["summary_bytes_ok"] = okb
        rec["summary_fields"] = len(f)
        if okb:
            sum_ok += 1
        else:
            sum_mismatch.append(f"{un}: {sum_line[:160]}")

    rec["rows_found"] = len(rows)
    rec["missing"] = miss
    rec["not_yes"] = not_yes
    report["units"].append(rec)

t = report["totals"]
t["units"] = len(units)
t["units_with_shard"] = sum(1 for r in report["units"] if r.get("shard_exists"))
t["expected_entries"] = sum(len([p for p in u["parts"] if p.get("num") is not None]) for u in units)
t["covered_rows"] = covered_rows
t["yes_rows"] = yes_rows
t["unread"] = t["expected_entries"] - covered_rows
t["not_yes"] = len(no_list)
t["summary_ok"] = sum_ok
t["summary_missing"] = len(sum_missing)
t["summary_mismatch"] = len(sum_mismatch)
t["finding_lines_total"] = finding_total
report["missing_nums"] = missing_nums
report["not_yes_list"] = no_list
report["summary_missing_units"] = sum_missing
report["summary_mismatch_list"] = sum_mismatch
report["extra_rows"] = extra_rows

json.dump(report, open(OUT, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print(json.dumps(t, ensure_ascii=False))
print("problems:", len(report["problems"]))
for p in report["problems"][:30]:
    print("  ", p)
print("missing_nums:", len(missing_nums), missing_nums[:20])
print("not_yes:", no_list[:30])
print("summary_missing:", sum_missing[:40])
print("summary_mismatch:", sum_mismatch[:20])
print("extra_rows:", extra_rows[:10])
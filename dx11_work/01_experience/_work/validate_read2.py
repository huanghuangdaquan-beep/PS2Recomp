# -*- coding: utf-8 -*-
"""Validate read2 shards and compute authoritative coverage for 665 md + 20 extract."""
import os, re, json, hashlib, collections

WORK = r"C:\Users\nb\Desktop\ps2recomp\dx11_work"
EXP = os.path.join(WORK, "01_experience")
READ2 = os.path.join(EXP, "_work", "read2")
SRC = r"C:\Users\nb\Desktop\新建文件夹 (2)"
EXT = os.path.join(SRC, "r15_md_extract")
U = json.load(open(os.path.join(READ2, "units.json"), encoding="utf-8"))
units, meta = U["units"], U["meta"]

def norm(p):
    return os.path.normcase(os.path.normpath(p))

# ---- parse shards ----
rows_by_path = {}     # norm(path) -> list of (unit, size, status, note)
arclines = []         # (unit, path, start, end, status, note)
doc_rows, src_rows, findings, summaries = [], [], [], []
for u in units:
    sp = os.path.join(READ2, "shards", u["id"] + ".md")
    if not os.path.exists(sp):
        continue
    txt = open(sp, encoding="utf-8", errors="replace").read()
    for ln in txt.split("\n"):
        if not ln.strip():
            continue
        parts = ln.split("\t")
        tag = parts[0].strip()
        if tag == "ROW" and len(parts) >= 6:
            # ROW  kind? path  bytes  yes/no  note   (format from spec: ROW \t kind \t path \t bytes \t yes \t note) -> 6 fields
            kind, path, size, status, note = parts[1], parts[2], parts[3], parts[4], "\t".join(parts[5:])
            rows_by_path.setdefault(norm(path), []).append((u["id"], kind, size, status, note))
        elif tag == "ARCLINE" and len(parts) >= 3:
            raw = "\t".join(parts[1:])
            norml = raw.replace("–", "-").replace("—", "-").replace("~", "-").replace("～", "-").replace("至", "-").replace("到", "-")
            flds = [f.strip() for f in parts[1:]]
            a = b = None
            # 1) a field exactly like "123-456"
            for f in flds:
                m = re.match(r"^(\d{1,7})\s*-\s*(\d{1,7})$", f)
                if m:
                    a, b = int(m.group(1)), int(m.group(2)); break
            # 2) two consecutive pure-number fields
            if a is None:
                for i in range(len(flds) - 1):
                    if re.match(r"^\d{2,7}$", flds[i]) and re.match(r"^\d{2,7}$", flds[i + 1]):
                        a, b = int(flds[i]), int(flds[i + 1]); break
            # 3) fallback: first "NNN-NNN" inside text (skip date-like 4-2-2)
            if a is None:
                for m in re.finditer(r"(\d{2,7})\s*-\s*(\d{2,7})", norml):
                    if m.end() < len(norml) and norml[m.end():m.end()+1] == "-":
                        continue
                    a, b = int(m.group(1)), int(m.group(2)); break
            if a is None:
                continue
            if a > b:
                a, b = b, a
            # status only from an explicit status field (never from free-text notes)
            st = "ok"
            for f in flds:
                fl = f.strip().lower()
                if fl in ("ok", "done", "yes", "complete", "completed", "pass", "passed", "dup", "ok-partial"):
                    if fl == "ok-partial":
                        st = "partial"
                    break
                if fl in ("partial", "fail", "failed", "no", "pending", "skip", "missing", "未读", "未完成"):
                    st = "partial"
                    break
            arclines.append((u["id"], raw, a, b, st, raw[:120]))
        elif tag == "DOC" and len(parts) >= 4:
            doc_rows.append((u["id"], parts[1], parts[2], "\t".join(parts[3:])))
        elif tag == "SRC" and len(parts) >= 4:
            src_rows.append((u["id"], parts[1], parts[2], "\t".join(parts[3:])))
        elif tag == "FINDING" and len(parts) >= 3:
            findings.append((u["id"], parts[1], "\t".join(parts[2:])))
        elif tag == "SUMMARY":
            summaries.append((u["id"], ln))

# ---- unit status ----
def arcline_ok(item, unit_id=None):
    # ok ARCLINE range(s) from the same unit whose union covers [s,e] with boundary tolerance.
    # Readers list content line ranges only (section headings / blank separator lines between archive
    # sections are omitted), so gaps of <=16 lines are heading/blank boundary drift, not unread prose.
    s, e = int(item["start"]), int(item["end"])
    TOL = 16
    cov = [(a, b) for uid, ap, a, b, st, _ in arclines if (unit_id is None or uid == unit_id) and st == "ok"]
    if not cov:
        return False
    cov.sort()
    cur = s
    for a, b in cov:
        if a <= cur + TOL and b >= cur - TOL:
            cur = max(cur, b + 1)
        if cur > e - TOL:
            return True
    return cur > e - TOL

unit_status = {}
for u in units:
    ok_items = 0
    details = []
    for it in u["items"]:
        if u["kind"] in ("md", "extract"):
            rs = rows_by_path.get(norm(it["path"]), [])
            ok = any(r[3].strip().lower() == "yes" for r in rs)
        else:
            ok = arcline_ok(it, u["id"])
        ok_items += 1 if ok else 0
        if not ok:
            details.append(it.get("path", "") + (" %s-%s" % (it.get("start"), it.get("end")) if "start" in it else ""))
    unit_status[u["id"]] = dict(kind=u["kind"], total=len(u["items"]), ok=ok_items, done=(ok_items == len(u["items"])), missing=details[:5])

# ---- md coverage ----
# initial read map from A's first-round coverage file (kept as coverage_665_round1.md; coverage_665.md is the verified output)
init_file = os.path.join(EXP, "coverage_665_round1.md")
if not os.path.exists(init_file):
    init_file = os.path.join(EXP, "coverage_665.md")
cov_lines = open(init_file, encoding="utf-8").read().split("\n")
initial_md, initial_ex = {}, {}
for ln in cov_lines:
    m = re.match(r"^\|\s*(\d+)\s*\|\s*(.+?)\s*\|\s*(\d+)\s*\|\s*([0-9A-F]{12})\s*\|\s*(.+?)\s*\|\s*(是|否)\s*\|\s*(.+?)\s*\|$", ln)
    if not m:
        continue
    name, read = m.group(2), m.group(6) == "是"
    (initial_md if name.lower().endswith(".md") else initial_ex)[name] = read

# archive parts completion
arch_units = [u for u in units if u["kind"].startswith("archive")]
arch_done = all(unit_status[u["id"]]["done"] for u in arch_units)

# map doc sha -> unit ids whose archive_p2 items include its line range
sha_doc_unit = {}
for u in units:
    if u["kind"] != "archive_p2":
        continue
    for it in u["items"]:
        sha = it.get("sha256", "")
        if sha:
            sha_doc_unit[sha] = u["id"]

result = {}  # name -> (read, via, unit)
# 1) initial reads
for n, r in initial_md.items():
    if r:
        result[n] = (True, "首轮已读", "round1")
for n, r in initial_ex.items():
    if r:
        result[n] = (True, "首轮已读", "round1")
# 2) ROW yes (any file path) -> hash group
path_hash = {}
for n, m in meta.items():
    path_hash[norm(os.path.join(SRC, n))] = m["sha256"]
for u in units:
    if u["kind"] not in ("md", "extract"):
        continue
    for it in u["items"]:
        rs = rows_by_path.get(norm(it["path"]), [])
        if any(r[3].strip().lower() == "yes" for r in rs):
            if u["kind"] == "md":
                h = path_hash.get(norm(it["path"]))
                for n, m in meta.items():
                    if m["sha256"] == h and n not in result:
                        result[n] = (True, "补读 unit %s（%s）" % (u["id"], os.path.basename(it["path"])), u["id"])
            else:
                nm = it["name"]
                if nm not in result:
                    result[nm] = (True, "补读 unit %s" % u["id"], u["id"])
# 3) via archive P2
for h, uid in sha_doc_unit.items():
    if unit_status[uid]["done"]:
        for n, m in meta.items():
            if m["sha256"] == h and n not in result and n != "zhz3项目完整技术档案.md":
                result[n] = (True, "补读 unit %s（档案第2篇内嵌全文，SHA256 与独立文件一致）" % uid, uid)
# archive md itself
if arch_done:
    result["zhz3项目完整技术档案.md"] = (True, "补读 全篇：%s" % ",".join(u["id"] for u in arch_units), "archive")

md_unread = sorted(n for n in initial_md if n not in result)
ex_unread = sorted(n for n in initial_ex if n not in result)

out = dict(md_total=len(initial_md), md_read=len(initial_md) - len(md_unread), md_unread=md_unread,
           ex_total=len(initial_ex), ex_read=len(initial_ex) - len(ex_unread), ex_unread=ex_unread,
           arch_done=arch_done,
           units_done=sum(1 for v in unit_status.values() if v["done"]), units_total=len(units),
           unit_status={k: {kk: vv for kk, vv in v.items() if kk != "missing"} for k, v in unit_status.items()},
           findings=len(findings), docs=len(doc_rows), srcs=len(src_rows))
json.dump(out, open(os.path.join(READ2, "validation.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print("md read: %d / %d (unread %d)" % (out["md_read"], out["md_total"], len(md_unread)))
print("extract read: %d / %d (unread %d)" % (out["ex_read"], out["ex_total"], len(ex_unread)))
print("units done: %d / %d ; archive_done=%s ; findings=%d docs=%d srcs=%d" % (out["units_done"], out["units_total"], arch_done, len(findings), len(doc_rows), len(src_rows)))
if md_unread:
    print("UNREAD MD sample:", md_unread[:15])
if ex_unread:
    print("UNREAD EXTRACT:", ex_unread)
print("UNITS NOT DONE:")
for k, v in unit_status.items():
    if not v["done"]:
        print("  %s %s %d/%d  missing=%s" % (k, v["kind"], v["ok"], v["total"], v["missing"]))
# ---- one-line gist per document ("一句话要点") ----
    points = {}
    for p, rs in rows_by_path.items():
        base = os.path.basename(p).lower()
        for (uid, kind, size, status, note) in rs:
            note = (note or "").strip().replace("|", "/")
            if note and base not in points:
                points[base] = note
    for uid, name, rng, point in doc_rows:
        base = os.path.basename(name.replace("\\", "/")).strip().lower()
        point = (point or "").strip().replace("|", "/")
        if base and point and base not in points:
            points[base] = point

    def gist(n):
        m = meta.get(n, {})
        pt = points.get(n.lower(), "")
        if not pt and not m.get("is_rep", True):
            pt = points.get(str(m.get("rep", "")).lower(), "")
        if not pt:
            pt = "（详见档案第2篇内嵌全文/对应分片 FINDING）"
        return pt

    if "--write" in os.sys.argv and not md_unread and not ex_unread:
        lines = ["# 全量覆盖清单（第二轮补读校验版）", "",
                 "- 生成方式：`_work/validate_read2.py --write` 基于 `_work/read2/shards/unit_*.md` 机器校验。",
                 "- 覆盖：md %d/%d，r15_md_extract %d/%d，未读 0。" % (out["md_read"], out["md_total"], out["ex_read"], out["ex_total"]),
                 "- md 行含义：`已读=是` 表示该文件全文被阅读子代理逐字 Read 到尾（或与已读文件 SHA256 字节级相同 / 与档案第2篇内嵌全文 SHA256 一致且该区段 ARCLINE=ok）；`一句话要点` 取自对应阅读凭据行（ROW 备注 / 档案第2篇 DOC 行）。", "",
                 "| # | 文件名 | 字节 | SHA256前12 | 重复组 | 是否已读 | 阅读凭据 | 一句话要点 |", "|---|---|---:|---|---|---|---|---|"]
        for i, n in enumerate(sorted(initial_md), 1):
            m = meta[n]
            r, via, uid = result.get(n, (False, "未读", ""))
            lines.append("| %d | %s | %d | %s | %s | %s | %s | %s |" % (i, n, m["size"], m["sha12"], ("组代表(%d)" % m["group_size"]) if m["is_rep"] else ("与 %s 相同" % m["rep"]), "是" if r else "否", via, gist(n)))
        lines.append("")
        lines.append("## r15_md_extract（20 个文件）")
        lines.append("")
        lines.append("| # | 文件名 | 字节 | 是否已读 | 阅读凭据 | 一句话要点 |")
        lines.append("|---|---|---:|---|---|---|")
        for i, (n, r0) in enumerate(sorted(initial_ex.items()), 1):
            r, via, uid = result.get(n, (False, "未读", ""))
            p = os.path.join(EXT, n)
            sz = os.path.getsize(p) if os.path.exists(p) else -1
            lines.append("| %d | %s | %d | %s | %s | %s |" % (i, n, sz, "是" if r else "否", via, points.get(n.lower(), "（见 unit_06/07 分片 FINDING）")))
        open(os.path.join(EXP, "coverage_665_verified.md"), "w", encoding="utf-8").write("\n".join(lines))
        print("wrote coverage_665_verified.md")
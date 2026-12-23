# -*- coding: utf-8 -*-
"""Verify every entry against index table: bytes, lines, sha16; emit audit stats."""
import re, json, os, hashlib

SRC = r"C:\Users\nb\Desktop\新建文件夹 (2)\新建文件夹\zhz3全量文档合并.md"
BASE = r"C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round6_work"
raw = open(SRC, "rb").read()
text = raw.decode("utf-8")
lines = text.split("\n")

hdr_re = re.compile(r"^### (\d{3}) · `([^`]+)`\s*$")
entries = []
for i, ln in enumerate(lines):
    m = hdr_re.match(ln)
    if m:
        entries.append((int(m.group(1)), m.group(2), i))

man = json.load(open(os.path.join(BASE, "manifest.json"), encoding="utf-8"))
index = {int(k): v for k, v in man["index"].items()}
cross = {c["num"]: c for c in json.load(open(os.path.join(BASE, "cross_check.json"), encoding="utf-8"))}

fence_open = re.compile(r"^(`{3,})(\w*)\s*$")
rows = []
for ei, (num, name, li) in enumerate(entries):
    next_li = entries[ei + 1][2] if ei + 1 < len(entries) else len(lines)
    j = li + 1
    body = ""
    ref = None
    while j < next_li:
        if lines[j].startswith("### "):
            break
        mr = re.search(r"同内容副本\*\*：与 #(\d+)", lines[j])
        if mr: ref = int(mr.group(1))
        mo = fence_open.match(lines[j])
        if mo:
            fj = len(mo.group(1)); oj = j
            close_re = re.compile(r"^`{%d}\s*$" % fj)
            for k in range(oj + 1, next_li):
                if close_re.match(lines[k]):
                    cj = k; break
            body = "\n".join(lines[oj + 1:cj])
            break
        j += 1
    idx = index.get(num, {})
    body_bytes = len(body.encode("utf-8"))
    body_lines = body.count("\n") + (1 if body else 0)
    sha16 = hashlib.sha256(body.replace("\r", "").lstrip("﻿").rstrip("\n").encode("utf-8")).hexdigest()[:16]
    c = cross[num]
    rows.append(dict(
        num=num, name=name, group=idx.get("group", "?"),
        idx_bytes=idx.get("bytes"), idx_lines=idx.get("lines"), idx_sha16=idx.get("sha16"),
        body_bytes=body_bytes, body_lines=body_lines, body_sha16=sha16,
        kind=c["kind"], ref=ref,
        bytes_ok=idx.get("bytes") == body_bytes,
        lines_ok=idx.get("lines") == body_lines,
        sha_ok=(idx.get("sha16") == sha16) if body else True,
    ))

bad = [r for r in rows if not (r["bytes_ok"] and r["lines_ok"] and r["sha_ok"])]
print("entries:", len(rows))
print("index mismatches:", len(bad))
for r in bad[:25]:
    print(" ", r["num"], r["name"], "bytes", r["idx_bytes"], r["body_bytes"],
          "lines", r["idx_lines"], r["body_lines"], "sha", r["idx_sha16"], r["body_sha16"], r["kind"])

from collections import defaultdict
g = defaultdict(lambda: dict(n=0, bytes=0))
for r in rows:
    g[r["group"]]["n"] += 1
    g[r["group"]]["bytes"] += r["body_bytes"]
for k in sorted(g):
    print(f"group {k}: {g[k]['n']} entries, {g[k]['bytes']} body bytes")

json.dump(rows, open(os.path.join(BASE, "index_audit.json"), "w", encoding="utf-8"),
          ensure_ascii=False, indent=1)

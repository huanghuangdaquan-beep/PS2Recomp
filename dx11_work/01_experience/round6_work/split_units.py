# -*- coding: utf-8 -*-
"""round6: split merged doc into >=45 units at entry boundaries; emit manifest.

The giant archive entry 095 (>21MB) is internally split at line boundaries into
consecutive units; every entry 001-708 is covered exactly once overall.
"""
import re, json, os, hashlib

SRC = r"C:\Users\nb\Desktop\新建文件夹 (2)\新建文件夹\zhz3全量文档合并.md"
BASE = r"C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round6_work"
UNITS = os.path.join(BASE, "units")
os.makedirs(UNITS, exist_ok=True)

raw = open(SRC, "rb").read()
total_bytes = len(raw)
text = raw.decode("utf-8")
lines = text.split("\n")

offs = [0]
for ln in lines:
    offs.append(offs[-1] + len(ln.encode("utf-8")) + 1)

hdr_re = re.compile(r"^### (\d{3}) · `([^`]+)`\s*$")
entries = []
for i, ln in enumerate(lines):
    m = hdr_re.match(ln)
    if m:
        entries.append((int(m.group(1)), m.group(2), i, offs[i]))

# ---- index table ----
idx_re = re.compile(
    r"^\|\s*(\d{3})\s*\|\s*`([^`]+)`\s*\|\s*([A-H])\s*\|\s*([\d,]+)\s*\|\s*([\d,]+)\s*\|\s*`([0-9a-f]{16})`"
)
index = {}
head_end = entries[0][2]
for ln in lines[:head_end]:
    m = idx_re.match(ln)
    if m:
        index[int(m.group(1))] = dict(
            name=m.group(2), group=m.group(3),
            bytes=int(m.group(4).replace(",", "")),
            lines=int(m.group(5).replace(",", "")), sha16=m.group(6),
        )

# ---- segments: each entry [bs, be); split oversized entries at line bounds ----
segments = []
segments.append(dict(kind="HEAD", num=None, name=None, start=0, end=entries[0][3], sub=None))

MAXB = 650 * 1024
for k, (num, name, li, bs) in enumerate(entries):
    be = entries[k + 1][3] if k + 1 < len(entries) else total_bytes
    if be - bs <= MAXB:
        segments.append(dict(kind="ENTRY", num=num, name=name, start=bs, end=be, sub=None))
    else:
        # split by line offsets inside [bs, be)
        line_idx = [i for i in range(li, len(lines)) if offs[i] >= bs and offs[i] < be]
        cuts = [bs]
        cur = bs
        for i in line_idx[1:]:
            if offs[i] - cur >= MAXB:
                cuts.append(offs[i])
                cur = offs[i]
        cuts.append(be)
        for s in range(len(cuts) - 1):
            segments.append(dict(kind="ENTRY", num=num, name=name,
                                 start=cuts[s], end=cuts[s + 1], sub=s + 1))

# ---- greedy pack ----
MINB = 450 * 1024
units, cur, cur_bytes = [], [], 0
for seg in segments:
    sz = seg["end"] - seg["start"]
    if cur and cur_bytes >= MINB and cur_bytes + sz > MAXB:
        units.append(cur); cur, cur_bytes = [], 0
    cur.append(seg); cur_bytes += sz
if cur:
    units.append(cur)

manifest = []
all_nums = []
for ui, segs in enumerate(units, start=1):
    u = f"unit_{ui:02d}"
    start, end = segs[0]["start"], segs[-1]["end"]
    nums = [s["num"] for s in segs if s["kind"] == "ENTRY"]
    all_nums += nums
    with open(os.path.join(UNITS, u + ".txt"), "wb") as f:
        f.write(raw[start:end])
    manifest.append(dict(
        unit=u, entry_first=nums[0] if nums else None,
        entry_last=nums[-1] if nums else None,
        entries=len(set(nums)), entry_refs=len(nums),
        start=start, end=end, bytes=end - start,
        parts=[dict(num=s["num"], name=s["name"], sub=s["sub"]) for s in segs],
    ))

# ---- verification ----
problems = []
if sorted(set(all_nums)) != list(range(1, 709)):
    missing = [n for n in range(1, 709) if n not in set(all_nums)]
    problems.append(f"missing={missing}")
tot = sum(m["bytes"] for m in manifest)
if tot != total_bytes:
    problems.append(f"unit bytes {tot} != file bytes {total_bytes}")
for i, m in enumerate(manifest):
    if i == 0:
        if m["start"] != 0: problems.append(f"{m['unit']} start != 0")
    elif m["start"] != manifest[i - 1]["end"]:
        problems.append(f"{m['unit']} not contiguous")
# refs>1 allowed only for oversized split entries (parts of one entry)
from collections import Counter
ref_count = Counter(all_nums)

# ---- per-entry body extraction ----
fence_open = re.compile(r"^(`{3,})(\w*)\s*$")
entry_bodies = {}
for num, name, li, bs in entries:
    j = li + 1
    open_j = None
    while j < len(lines):
        mo = fence_open.match(lines[j])
        if mo:
            open_j = j
            fence_len = len(mo.group(1))
            break
        # duplicate entries: blockquote note, no fence
        if lines[j].startswith("### "):
            break
        j += 1
    if open_j is None:
        entry_bodies[num] = dict(name=name, sha256="", note="duplicate")
        continue
    close_re = re.compile(r"^`{%d}\s*$" % fence_len)
    close_j = None
    for k in range(open_j + 1, len(lines)):
        if close_re.match(lines[k]):
            close_j = k
            break
    if close_j is None:
        entry_bodies[num] = dict(name=name, sha256="", note="no-close")
        continue
    body_text = "\n".join(lines[open_j + 1:close_j])
    note = "duplicate" if body_text.strip().startswith("同文 →") else ""
    norm = body_text.replace("\r", "").rstrip("\n").encode("utf-8")
    entry_bodies[num] = dict(name=name, sha256=hashlib.sha256(norm).hexdigest(), note=note)

# ---- cross-check vs disk ----
DISK = r"C:\Users\nb\Desktop\新建文件夹 (2)"
disk_files = {}
for root, _, fs in os.walk(DISK):
    for fn in fs:
        if fn == os.path.basename(SRC):
            continue
        disk_files[fn] = os.path.join(root, fn)
disk_sha = {}
disk_ws = {}
disk_raw = {}
for fn, p in disk_files.items():
    try:
        raw_d = open(p, "rb").read()
        if fn.lower().endswith(".ini"):
            txt_d = raw_d.decode("gbk", errors="replace")
        else:
            txt_d = raw_d.decode("utf-8", errors="replace")
        norm = txt_d.replace("\r", "").lstrip("﻿").rstrip("\n").encode("utf-8")
        disk_sha[fn] = hashlib.sha256(norm).hexdigest()
        disk_ws[fn] = re.sub(r"\s+", "", txt_d)
        disk_raw[fn] = txt_d
    except Exception as e:
        disk_sha[fn] = f"err:{e}"; disk_ws[fn] = ""; disk_raw[fn] = ""

cross = []
for num, eb in entry_bodies.items():
    fn = eb["name"]
    if eb["note"] == "duplicate":
        cross.append(dict(num=num, name=fn, on_disk=fn in disk_sha, match=None,
                          body_sha16="", disk_sha16="", note="duplicate", kind="duplicate"))
        continue
    # reload body text for normalization
    body_text = None
    for n2, name2, li2, bs2 in entries:
        if n2 == num:
            j = li2 + 1
            while j < len(lines) and not fence_open.match(lines[j]):
                j += 1
            open_j = j
            close_re = re.compile(r"^`{%d}\s*$" % len(fence_open.match(lines[open_j]).group(1)))
            for k in range(open_j + 1, len(lines)):
                if close_re.match(lines[k]):
                    close_j = k; break
            body_text = "\n".join(lines[open_j + 1:close_j])
            break
    if fn in disk_sha:
        norm_b = body_text.replace("\r", "").lstrip("﻿").rstrip("\n").encode("utf-8")
        hb = hashlib.sha256(norm_b).hexdigest()
        same = hb == disk_sha[fn]
        ws_same = re.sub(r"\s+", "", body_text) == disk_ws[fn]
        kind = "match" if same else ("whitespace-only" if ws_same else "content-diff")
        cross.append(dict(num=num, name=fn, on_disk=True, match=bool(same),
                          body_sha16=hb[:16], disk_sha16=disk_sha[fn][:16],
                          note=eb["note"], kind=kind,
                          body_chars=len(body_text), disk_chars=len(disk_raw[fn])))
    else:
        cross.append(dict(num=num, name=fn, on_disk=False, match=None,
                          body_sha16=eb["sha256"][:16], disk_sha16="", note=eb["note"],
                          kind="no-disk", body_chars=len(body_text or ""), disk_chars=0))

summary = dict(total_bytes=total_bytes, unit_count=len(units), entry_count=len(all_nums),
               problems=problems, manifest=manifest, index=index)
with open(os.path.join(BASE, "manifest.json"), "w", encoding="utf-8") as f:
    json.dump(summary, f, ensure_ascii=False, indent=1)
with open(os.path.join(BASE, "entries.json"), "w", encoding="utf-8") as f:
    json.dump({str(k): v for k, v in entry_bodies.items()}, f, ensure_ascii=False, indent=1)
with open(os.path.join(BASE, "cross_check.json"), "w", encoding="utf-8") as f:
    json.dump(cross, f, ensure_ascii=False, indent=1)

print("file bytes:", total_bytes)
print("units:", len(units))
print("entry refs:", len(all_nums), "unique:", len(set(all_nums)))
print("problems:", problems)
from collections import Counter
kind_count = Counter(c["kind"] for c in cross)
print("kind counts:", dict(kind_count))
for k in ("content-diff", "whitespace-only", "no-disk", "duplicate"):
    rows = [c for c in cross if c["kind"] == k]
    print(f"-- {k}: {len(rows)}")
    for c in rows[:30]:
        print("  ", c["num"], c["name"], c.get("body_sha16", ""), c.get("disk_sha16", ""))

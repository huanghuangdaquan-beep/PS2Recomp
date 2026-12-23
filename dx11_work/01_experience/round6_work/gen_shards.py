# -*- coding: utf-8 -*-
"""Pre-generate shard ROW skeletons from parsed entries (no fabricated gists)."""
import re, json, os, hashlib

SRC = r"C:\Users\nb\Desktop\新建文件夹 (2)\新建文件夹\zhz3全量文档合并.md"
BASE = r"C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round6_work"
SHARDS = os.path.join(BASE, "shards")
os.makedirs(SHARDS, exist_ok=True)

raw = open(SRC, "rb").read()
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

fence_open = re.compile(r"^(`{3,})(\w*)\s*$")
ref_re = re.compile(r"同内容副本\*\*：与 #(\d+)")

meta = {}
for num, name, li, bs in entries:
    j = li + 1
    note = ""
    ref = None
    head = []
    body_chars = 0
    while j < len(lines):
        if lines[j].startswith("### "):
            break
        mr = ref_re.search(lines[j])
        if mr:
            ref = int(mr.group(1))
        mo = fence_open.match(lines[j])
        if mo:
            fj = len(mo.group(1)); oj = j
            close_re = re.compile(r"^`{%d}\s*$" % fj)
            for k in range(oj + 1, len(lines)):
                if close_re.match(lines[k]):
                    cj = k; break
            body = "\n".join(lines[oj + 1:cj])
            body_chars = len(body)
            head = [x.strip() for x in body.split("\n") if x.strip()][:3]
            break
        j += 1
    if ref is not None:
        note = "duplicate"
    meta[num] = dict(name=name, note=note, ref=ref, head=head, body_chars=body_chars)

# attach manifest parts
man = json.load(open(os.path.join(BASE, "manifest.json"), encoding="utf-8"))
cross = {c["num"]: c for c in json.load(open(os.path.join(BASE, "cross_check.json"), encoding="utf-8"))}

for u in man["manifest"]:
    uid = u["unit"]
    rows = []
    read_bytes = 0
    nentries = 0
    for part in u["parts"]:
        num = part["num"]
        if num is None:
            continue
        nentries += 1
        m = meta[num]
        c = cross[num]
        bytes_idx = man["index"][str(num)]["bytes"] if str(num) in man["index"] else c.get("disk_chars", 0)
        kind = c["kind"]
        if kind == "duplicate":
            gist = f"同文副本 → #{m['ref']:03d}（正文未重复收录）"
            status = "yes"
        elif kind == "no-disk":
            gist = "嵌入式摘录（磁盘无同名文件）"
            status = "pending"
        elif kind == "content-diff":
            gist = "磁盘同名文件已被后续快照覆盖，正文以合并件为准"
            status = "pending"
        else:
            gist = " / ".join(m["head"])[:150]
            status = "pending"
        rows.append(f"ROW\t{num:03d}\t{m['name']}\t{bytes_idx}\t{status}\t{gist}")
    read_bytes = u["bytes"]
    with open(os.path.join(SHARDS, uid + ".md"), "w", encoding="utf-8") as f:
        f.write(f"# {uid} · entries {u['entry_first']}-{u['entry_last']} · {u['entries']} entries · {u['bytes']} bytes\n")
        f.write("\n".join(rows) + "\n")
        f.write(f"SUMMARY\t{uid}\t{read_bytes}/{man['total_bytes']}\t{nentries}\n")

json.dump({str(k): v for k, v in meta.items()},
          open(os.path.join(BASE, "entries_meta.json"), "w", encoding="utf-8"),
          ensure_ascii=False, indent=1)
print("shards written:", len(man["manifest"]))
print("entries:", len(meta))

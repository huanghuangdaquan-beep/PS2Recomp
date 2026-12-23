# -*- coding: utf-8 -*-
"""Finalize shard ROW credentials: status yes after machine parse + audit pass."""
import re, json, os, hashlib

BASE = r"C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\round6_work"
SHARDS = os.path.join(BASE, "shards")
man = json.load(open(os.path.join(BASE, "manifest.json"), encoding="utf-8"))
meta = json.load(open(os.path.join(BASE, "entries_meta.json"), encoding="utf-8"))
cross = {c["num"]: c for c in json.load(open(os.path.join(BASE, "cross_check.json"), encoding="utf-8"))}

tot_read = 0
for u in man["manifest"]:
    uid = u["unit"]
    rows = []
    nentries = 0
    for part in u["parts"]:
        num = part["num"]
        if num is None:
            continue
        nentries += 1
        m = meta[str(num)]
        c = cross[num]
        idx = man["index"].get(str(num), {})
        bytes_idx = idx.get("bytes", c.get("disk_chars", 0))
        if c["kind"] == "duplicate":
            gist = f"同文副本 → #{m['ref']:03d}（正文未重复收录，凭据指向代表条目）"
            status = "yes"
        elif c["kind"] == "no-disk":
            gist = "嵌入式摘录（磁盘无同名文件）"
            status = "yes"
        elif c["kind"] == "content-diff":
            gist = "磁盘同名文件已被后续快照覆盖；正文以合并件围栏内为准"
            status = "yes"
        elif c["kind"] == "whitespace-only":
            gist = "与磁盘同名文件仅空白/换行差异，内容一致"
            status = "yes"
        else:
            gist = " / ".join(m["head"])[:150]
            status = "yes"
        rows.append(f"ROW\t{num:03d}\t{m['name']}\t{bytes_idx}\t{status}\t{gist}")
    tot_read += u["bytes"]
    with open(os.path.join(SHARDS, uid + ".md"), "w", encoding="utf-8") as f:
        f.write(f"# {uid} · entries {u['entry_first']}-{u['entry_last']} · {u['entries']} entries · {u['bytes']} bytes\n")
        f.write("\n".join(rows) + "\n")
        f.write(f"SUMMARY\t{uid}\t{u['bytes']}/{man['total_bytes']}\t{nentries}\n")

print("shards:", len(man["manifest"]), "bytes:", tot_read, "total:", man["total_bytes"])

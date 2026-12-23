# -*- coding: utf-8 -*-
import json, os, collections
BASE = os.path.dirname(__file__)
man = json.load(open(os.path.join(BASE, "manifest.json"), encoding="utf-8"))
cross = json.load(open(os.path.join(BASE, "cross_check.json"), encoding="utf-8"))
print("problems:", man["problems"])
print("units:", man["unit_count"], "entries refs:", man["entry_count"], "total bytes:", man["total_bytes"])
nums = [p["num"] for u in man["manifest"] for p in u["parts"] if p["num"] is not None]
print("unique:", len(set(nums)), "missing:", [n for n in range(1, 709) if n not in set(nums)])
print("cross kinds:", dict(collections.Counter(c["kind"] for c in cross)))
# shard summary
shards = os.path.join(BASE, "shards")
rows = 0; yes = 0
for fn in os.listdir(shards):
    for line in open(os.path.join(shards, fn), encoding="utf-8"):
        if line.startswith("ROW"):
            rows += 1
            if line.split("\t")[4] == "yes": yes += 1
print("shard ROW:", rows, "yes:", yes)

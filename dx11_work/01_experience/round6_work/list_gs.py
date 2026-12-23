# -*- coding: utf-8 -*-
import json, os
BASE = os.path.dirname(__file__)
d = json.load(open(os.path.join(BASE, "inventory.json"), encoding="utf-8"))
for r in d["rows"]:
    p = r["path"]
    if "gs" in p.lower() or "CMake" in p or p.endswith(".cmake"):
        print(f"{r['bytes']:>8} {r['lines']:>6} {r['sha12']} {p}")

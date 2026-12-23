# -*- coding: utf-8 -*-
import json, os
BASE = os.path.dirname(__file__)
c = json.load(open(os.path.join(BASE, "cross_check.json"), encoding="utf-8"))
for k in ["content-diff", "whitespace-only", "no-disk"]:
    print("==", k)
    for x in c:
        if x["kind"] == k:
            print(f"  {x['num']:03d} {x['name']} body={x['body_sha16']} disk={x['disk_sha16']}")

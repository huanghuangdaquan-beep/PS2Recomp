# -*- coding: utf-8 -*-
"""Aggregate FINDING lines from all read2 shards into one TSV for digest / agx sync."""
import json, os, sys, io

ROOT = os.path.dirname(os.path.abspath(__file__))
READ2 = os.path.join(ROOT, "read2")
SHARDS = os.path.join(READ2, "shards")

def main():
    rows = []
    per_unit = []
    for i in range(1, 46):
        p = os.path.join(SHARDS, "unit_%02d.md" % i)
        if not os.path.exists(p):
            continue
        n = 0
        with io.open(p, "r", encoding="utf-8", errors="replace") as f:
            for ln in f:
                ln = ln.rstrip("\r\n")
                if not ln.startswith("FINDING\t") and not ln.startswith("FINDING "):
                    continue
                parts = ln.split("\t")
                if len(parts) < 2:
                    continue
                text = "\t".join(parts[1:]).strip()
                if not text:
                    continue
                rows.append((i, text))
                n += 1
        per_unit.append((i, n))
    out = os.path.join(READ2, "findings_all.tsv")
    with io.open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("unit\ttext\n")
        for i, t in rows:
            f.write("unit_%02d\t%s\n" % (i, t.replace("\t", " | ")))
    print("wrote %s : %d findings" % (out, len(rows)))
    print("per unit:", " ".join("%02d:%d" % (i, n) for i, n in per_unit))

if __name__ == "__main__":
    main()
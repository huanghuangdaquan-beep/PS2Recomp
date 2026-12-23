# -*- coding: utf-8 -*-
"""Enumerate project source files (exclude VCS / work dirs / build outputs / save data)."""
import os, json, hashlib, collections

ROOT = r"C:\Users\nb\Desktop\ps2recomp"
EXCLUDE_DIR = {".git", "dx11_work", "baseline_build", "mc0", "mc1",
               "out", "build", "CMakeFiles", ".idea", ".vscode"}
SRC_EXT = {".cpp", ".h", ".hpp", ".c", ".hlsl", ".inc", ".java", ".sh",
           ".cmake", ".yml", ".yaml", ".suprx", ".txt", ".gradle",
           ".properties", ".xml"}
# pure data / binary assets excluded from source table
SKIP_NAME = {".gitignore", ".gitattributes"}

rows = []
for dirpath, dirnames, filenames in os.walk(ROOT):
    dirnames[:] = [d for d in dirnames if d not in EXCLUDE_DIR]
    for fn in filenames:
        if fn in SKIP_NAME:
            continue
        ext = os.path.splitext(fn)[1].lower()
        if ext not in SRC_EXT:
            continue
        p = os.path.join(dirpath, fn)
        rel = os.path.relpath(p, ROOT)
        try:
            data = open(p, "rb").read()
        except Exception as e:
            rows.append(dict(path=rel, bytes=0, lines=0, sha12="ERR", error=str(e)))
            continue
        lines = data.count(b"\n") + (1 if data and not data.endswith(b"\n") else 0)
        sha = hashlib.sha256(data).hexdigest()[:12]
        rows.append(dict(path=rel, bytes=len(data), lines=lines, sha12=sha))

rows.sort(key=lambda r: r["path"])

def group(rel):
    top = rel.split(os.sep)[0]
    if top in ("android", "vita", ".github"):
        return top
    if top == "ps2xRuntime":
        parts = rel.split(os.sep)
        if len(parts) >= 3:
            return "ps2xRuntime/" + parts[2]
        return "ps2xRuntime"
    return top

grp = collections.defaultdict(lambda: dict(n=0, bytes=0, lines=0))
for r in rows:
    g = group(r["path"])
    grp[g]["n"] += 1
    grp[g]["bytes"] += r["bytes"]
    grp[g]["lines"] += r["lines"]

summary = dict(
    total_files=len(rows),
    total_bytes=sum(r["bytes"] for r in rows),
    total_lines=sum(r["lines"] for r in rows),
    groups={k: dict(v) for k, v in sorted(grp.items())},
)
json.dump(dict(summary=summary, rows=rows),
          open(os.path.join(os.path.dirname(__file__), "inventory.json"), "w", encoding="utf-8"),
          ensure_ascii=False, indent=1)

print("files:", summary["total_files"], "bytes:", summary["total_bytes"], "lines:", summary["total_lines"])
for k, v in sorted(grp.items()):
    print(f"  {k}: {v['n']} files, {v['bytes']} B, {v['lines']} lines")

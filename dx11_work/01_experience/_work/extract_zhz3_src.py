# -*- coding: utf-8 -*-
"""Extract embedded source files (Part 3) from zhz3 archive into a reference tree."""
import os, re, json

ARC = r"C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md"
OUT = r"C:\Users\nb\Desktop\ps2recomp\dx11_work\ref\zhz3_src"
os.makedirs(OUT, exist_ok=True)
lines = open(ARC, encoding="utf-8", errors="replace").read().split("\n")
P3 = (93318, 375217)  # 1-based inclusive

heads = []
for i in range(P3[0] - 1, P3[1]):
    m = re.match(r"^### `(.+?)`\s*$", lines[i])
    if m:
        heads.append((i + 1, m.group(1)))

manifest = []
for k, (start, path) in enumerate(heads):
    end = (heads[k + 1][0] - 1) if k + 1 < len(heads) else P3[1]
    block = lines[start - 1:end]
    # metadata line
    meta = ""
    sha = ""
    nlines = ""
    nbytes = ""
    for j in range(1, min(8, len(block))):
        m2 = re.match(r"^- (\d+) 行 ｜ (\d+) 字节 ｜ SHA256 `([0-9a-f]{64})`", block[j])
        if m2:
            nlines, nbytes, sha = m2.group(1), m2.group(2), m2.group(3)
            meta = block[j]
            break
    # find code fence: first line starting with ``` then last closing ```
    fi = None
    for j in range(len(block)):
        if block[j].startswith("```"):
            fi = j
            break
    li = None
    if fi is not None:
        for j in range(len(block) - 1, fi, -1):
            if block[j].startswith("```"):
                li = j
                break
    code = "\n".join(block[fi + 1:li]) if (fi is not None and li is not None and li > fi) else None
    out_rel = path.replace("ApeEscape3_Recomp/PS2Recomp/", "").replace("../", "_").replace(":", "_")
    out_rel = re.sub(r'[<>"|?*]', "_", out_rel)
    out_path = os.path.join(OUT, out_rel)
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    if code is not None:
        with open(out_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(code)
            if code and not code.endswith("\n"):
                f.write("\n")
    manifest.append(dict(start=start, end=end, path=path, out=out_path, meta_lines=nlines, meta_bytes=nbytes, sha256=sha,
                         extracted=(code is not None), code_lines=(code.count("\n") + 1) if code else 0))
json.dump(manifest, open(os.path.join(OUT, "MANIFEST.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
ok = sum(1 for m in manifest if m["extracted"])
print("sections:", len(manifest), "extracted:", ok)
for m in manifest:
    if any(k in m["path"].lower() for k in ["dx11", "gs_backend", "gs_frontend", "gs_cpu_backend", "gs_types", "present", "platform"]):
        print("  %7d lines  %s" % (m["code_lines"], m["out"]))
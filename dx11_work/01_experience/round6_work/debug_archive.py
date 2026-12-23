# -*- coding: utf-8 -*-
import re, hashlib, os

SRC = r"C:\Users\nb\Desktop\新建文件夹 (2)\新建文件夹\zhz3全量文档合并.md"
DISK = r"C:\Users\nb\Desktop\新建文件夹 (2)"
raw = open(SRC, "rb").read()
text = raw.decode("utf-8")
lines = text.split("\n")
hdr_re = re.compile(r"^### 095 · `([^`]+)`\s*$")
li = next(i for i, ln in enumerate(lines) if hdr_re.match(ln))
fence_open = re.compile(r"^(`{3,})(\w*)\s*$")
j = li + 1
while not fence_open.match(lines[j]): j += 1
fj = len(fence_open.match(lines[j]).group(1)); oj = j
close_re = re.compile(r"^`{%d}\s*$" % fj)
for k in range(oj+1, len(lines)):
    if close_re.match(lines[k]):
        cj = k; break
body = "\n".join(lines[oj+1:cj])
d = open(os.path.join(DISK, "zhz3项目完整技术档案.md"), "rb").read().decode("utf-8", errors="replace")

b = body.replace("\r", "").lstrip("﻿").rstrip("\n")
dd = d.replace("\r", "").lstrip("﻿").rstrip("\n")
print("len body", len(b), "len disk", len(dd))
print("hash:", hashlib.sha256(b.encode()).hexdigest()[:16], hashlib.sha256(dd.encode()).hexdigest()[:16])
# whitespace-insensitive compare
bw = re.sub(r"\s+", "", b)
dw = re.sub(r"\s+", "", dd)
print("ws-insensitive equal:", bw == dw, "lens:", len(bw), len(dw))
if b != dd:
    diffs = 0
    first = None
    for i in range(min(len(b), len(dd))):
        if b[i] != dd[i]:
            if first is None: first = i
            diffs += 1
    print("char diffs:", diffs, "first:", first)
    if first is not None:
        print("B:", repr(b[first-50:first+50]))
        print("D:", repr(dd[first-50:first+50]))

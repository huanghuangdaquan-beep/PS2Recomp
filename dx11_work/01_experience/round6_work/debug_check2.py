# -*- coding: utf-8 -*-
import re, json, os, hashlib

SRC = r"C:\Users\nb\Desktop\新建文件夹 (2)\新建文件夹\zhz3全量文档合并.md"
DISK = r"C:\Users\nb\Desktop\新建文件夹 (2)"
raw = open(SRC, "rb").read()
text = raw.decode("utf-8")
lines = text.split("\n")
hdr_re = re.compile(r"^### (\d{3}) · `([^`]+)`\s*$")
entries = []
for i, ln in enumerate(lines):
    m = hdr_re.match(ln)
    if m:
        entries.append((int(m.group(1)), m.group(2), i))

fence_open = re.compile(r"^(`{3,})(\w*)\s*$")
def body_of(num):
    for n, name, li in entries:
        if n == num:
            j = li + 1
            while j < len(lines):
                mo = fence_open.match(lines[j])
                if mo:
                    fj = len(mo.group(1)); open_j = j; break
                j += 1
            close_re = re.compile(r"^`{%d}\s*$" % fj)
            for k in range(open_j + 1, len(lines)):
                if close_re.match(lines[k]):
                    close_j = k; break
            return name, "\n".join(lines[open_j+1:close_j]), open_j, close_j, fj
    return None, None, None, None, None

disk = {}
for root, _, fs in os.walk(DISK):
    for fn in fs:
        disk.setdefault(fn, []).append(os.path.join(root, fn))

for num in [83, 95, 115, 171, 267, 353]:
    name, body, oj, cj, fj = body_of(num)
    print("="*70)
    print(num, name, "fence_len=", fj, "body_lines=", cj-oj-1)
    paths = disk.get(name, [])
    print("disk copies:", paths)
    for p in paths:
        d = open(p, "rb").read().decode("utf-8", errors="replace").replace("\r", "")
        b = body.replace("\r", "")
        print(f"  disk chars={len(d)} body chars={len(b)}")
        # hash normalized
        hb = hashlib.sha256(b.rstrip("\n").encode()).hexdigest()[:16]
        hd = hashlib.sha256(d.rstrip("\n").encode()).hexdigest()[:16]
        print("  hash body/disk:", hb, hd)
        if len(b) != len(d):
            for i in range(min(len(b), len(d))):
                if b[i] != d[i]:
                    print("  first diff@", i, "B:", repr(b[max(0,i-40):i+40]))
                    print("             D:", repr(d[max(0,i-40):i+40]))
                    break
            else:
                print("  prefix equal; body tail:", repr(b[-80:]))
                print("  disk tail:", repr(d[-80:]))

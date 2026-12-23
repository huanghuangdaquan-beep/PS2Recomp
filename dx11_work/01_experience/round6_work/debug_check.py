# -*- coding: utf-8 -*-
import re, json, hashlib, os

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

idx_re = re.compile(
    r"^\|\s*(\d{3})\s*\|\s*`([^`]+)`\s*\|\s*([A-H])\s*\|\s*([\d,]+)\s*\|\s*(\d+)\s*\|\s*`([0-9a-f]{16})`"
)
head_end = entries[0][2]
miss = []
for ln in lines[:head_end]:
    if ln.startswith("| 0"):
        m = idx_re.match(ln)
        if not m:
            miss.append(ln)
print("unmatched index lines:", len(miss))
for x in miss[:5]:
    print(repr(x))

# locate entry 009 body and compare with disk
def body_of(num):
    for k, (n, name, li) in enumerate(entries):
        if n == num:
            j = li + 1
            while j < len(lines) and not re.match(r"^`{3,}(\w*)\s*$", lines[j]):
                j += 1
            open_j = j
            for k2 in range(open_j + 1, len(lines)):
                if re.match(r"^`{3,}(\w*)\s*$", lines[k2]):
                    close_j = k2
                    break
            return name, "\n".join(lines[open_j + 1:close_j])
    return None, None

disk = {}
for root, _, fs in os.walk(DISK):
    for fn in fs:
        disk[fn] = os.path.join(root, fn)

for num in [9, 12, 18, 39]:
    name, body = body_of(num)
    p = disk.get(name)
    print("=" * 60)
    print(num, name, "disk:", p)
    if p:
        d = open(p, "rb").read().decode("utf-8", errors="replace").replace("\r", "")
        b = body.replace("\r", "")
        print("body chars:", len(b), "disk chars:", len(d))
        # first diff
        for i in range(min(len(b), len(d))):
            if b[i] != d[i]:
                print("first diff at", i, repr(b[max(0,i-30):i+30]), "VS", repr(d[max(0,i-30):i+30]))
                break
        else:
            print("prefix equal; tail body:", repr(b[-60:]), "tail disk:", repr(d[-60:]))

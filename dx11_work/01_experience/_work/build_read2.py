# -*- coding: utf-8 -*-
"""Build reading partitions (units) for full 665-md coverage (round 2)."""
import os, re, json, hashlib

WORK = r"C:\Users\nb\Desktop\ps2recomp\dx11_work"
EXP = os.path.join(WORK, "01_experience")
READ2 = os.path.join(EXP, "_work", "read2")
SPECS = os.path.join(READ2, "specs")
SHARDS = os.path.join(READ2, "shards")
SRC = r"C:\Users\nb\Desktop\新建文件夹 (2)"
EXT = os.path.join(SRC, "r15_md_extract")
ARC = os.path.join(SRC, "zhz3项目完整技术档案.md")
for d in (READ2, SPECS, SHARDS):
    os.makedirs(d, exist_ok=True)

TARGET = 700_000  # bytes per unit (except single big file)

# ---------- 1. parse coverage ----------
cov_lines = open(os.path.join(EXP, "coverage_665.md"), encoding="utf-8").read().split("\n")
cov_md, cov_ex = [], []
for ln in cov_lines:
    m = re.match(r"^\|\s*(\d+)\s*\|\s*(.+?)\s*\|\s*(\d+)\s*\|\s*([0-9A-F]{12})\s*\|\s*(.+?)\s*\|\s*(是|否)\s*\|\s*(.+?)\s*\|$", ln)
    if not m:
        continue
    r = dict(idx=int(m.group(1)), name=m.group(2), size=int(m.group(3)), sha12=m.group(4), group=m.group(5), read=m.group(6), note=m.group(7))
    if r["name"].lower().endswith(".md"):
        cov_md.append(r)
    else:
        cov_ex.append(r)
assert len(cov_md) == 665 and len(cov_ex) == 20, (len(cov_md), len(cov_ex))

# ---------- 2. hash all md ----------
meta = {}
for r in cov_md:
    p = os.path.join(SRC, r["name"])
    b = open(p, "rb").read()
    h = hashlib.sha256(b).hexdigest()
    assert len(b) == r["size"], r["name"]
    meta[r["name"]] = dict(name=r["name"], size=len(b), sha256=h, sha12=r["sha12"], read_initial=(r["read"] == "是"), note=r["note"])

groups = {}
for n, m in meta.items():
    groups.setdefault(m["sha256"], []).append(n)
for h, names in groups.items():
    rep = sorted(names)[0]
    for n in names:
        meta[n]["group_size"] = len(names)
        meta[n]["rep"] = rep
        meta[n]["is_rep"] = (n == rep)

# ---------- 3. archive parts ----------
arc_txt = open(ARC, encoding="utf-8", errors="replace").read()
lines = arc_txt.split("\n")
# 1-based line numbers for parts
P1 = (30, 1473)       # 第1篇
P2 = (1474, 93317)    # 第2篇 md 全文
P3 = (93318, 375217)  # 第3篇 源码
P4 = (375218, len(lines))

def blen(a, b):  # inclusive 1-based lines -> bytes
    return len("\n".join(lines[a - 1:b]).encode("utf-8"))

# parse P2 docs by metadata line pattern
doc_heads = []
for i in range(P2[0] - 1, P2[1]):
    l = lines[i]
    m = re.match(r"^### `(.+?)`\s*$", l)
    if not m:
        continue
    # look ahead up to 6 lines for metadata
    for j in range(i + 1, min(i + 7, P2[1])):
        m2 = re.match(r"^- (\d+) 字节 ｜ (\d+) 行 ｜ SHA256 `([0-9a-f]{64})`", lines[j])
        if m2:
            doc_heads.append(dict(start=i + 1, title=m.group(1), bytes=int(m2.group(1)), lines=int(m2.group(2)), sha256=m2.group(3)))
            break
# end of each doc = next doc start - 1 (or P2 end)
for k, d in enumerate(doc_heads):
    d["end"] = (doc_heads[k + 1]["start"] - 1) if k + 1 < len(doc_heads) else P2[1]
    d["arc_bytes"] = blen(d["start"], d["end"])
print("P2 docs parsed:", len(doc_heads), "P2 bytes:", blen(*P2), "sum doc bytes:", sum(d["arc_bytes"] for d in doc_heads))
sha2doc = {d["sha256"]: d for d in doc_heads}

# parse P3 source sections
src_heads = []
for i in range(P3[0] - 1, P3[1]):
    l = lines[i]
    m = re.match(r"^### `(.+?)`\s*$", l)
    if m:
        src_heads.append(dict(start=i + 1, path=m.group(1)))
for k, d in enumerate(src_heads):
    d["end"] = (src_heads[k + 1]["start"] - 1) if k + 1 < len(src_heads) else P3[1]
    d["arc_bytes"] = blen(d["start"], d["end"])
print("P3 src sections:", len(src_heads), "P3 bytes:", blen(*P3))

# ---------- 4. classify unread reps ----------
unread_reps = [n for n, m in meta.items() if m["is_rep"] and not m["read_initial"]]
print("unread reps:", len(unread_reps))
p2_text = "\n".join(lines[P2[0] - 1:P2[1]]).encode("utf-8")
standalone, via_p2 = [], []
for n in unread_reps:
    m = meta[n]
    if n == "zhz3项目完整技术档案.md":
        continue
    d = sha2doc.get(m["sha256"])
    if d is not None:
        via_p2.append((n, d))
    else:
        standalone.append(n)
print("standalone unread reps:", len(standalone), "bytes:", sum(meta[n]["size"] for n in standalone))
print("via P2 docs:", len(via_p2), "bytes:", sum(meta[n]["size"] for n, _ in via_p2))
print("unmatched:", [n for n in standalone if n == "zhz3项目完整技术档案.md"])
# sanity: verify each via_p2 doc block contains the standalone bytes verbatim (CRLF-normalized; archive stores LF)
bad = []
for n, d in via_p2:
    b = open(os.path.join(SRC, n), "rb").read().replace(b"\r\n", b"\n")
    blk = "\n".join(lines[d["start"] - 1:d["end"]]).encode("utf-8")
    if b not in blk:
        bad.append(n)
print("via_p2 verbatim verify failures:", len(bad), bad[:5])
via_p2 = [(n, d) for n, d in via_p2 if n not in bad]

units = []  # list of dict(id, kind, items=[...], bytes)

def add_unit(kind, items, total_bytes):
    uid = "unit_%02d" % (len(units) + 1)
    units.append(dict(id=uid, kind=kind, items=items, bytes=total_bytes))

def pack_files(kind, files, target=TARGET):
    """greedy bin packing of (name, size)"""
    bins = []
    for n in sorted(files, key=lambda x: -meta[x]["size"]):
        sz = meta[n]["size"]
        placed = False
        if sz <= target:
            for b in bins:
                if b["bytes"] + sz <= target:
                    b["items"].append(dict(path=os.path.join(SRC, n), name=n, bytes=sz))
                    b["bytes"] += sz
                    placed = True
                    break
        if not placed:
            bins.append(dict(items=[dict(path=os.path.join(SRC, n), name=n, bytes=sz)], bytes=sz))
    for b in bins:
        add_unit(kind, b["items"], b["bytes"])

# standalone md
pack_files("md", standalone)

# r15_md_extract: all 20 files into units ~550KB
ex_items = []
for r in cov_ex:
    p = os.path.join(EXT, r["name"])
    if not os.path.exists(p):
        # try name with r15_md_extract prefix
        p2 = os.path.join(SRC, r["name"])
        assert os.path.exists(p2), r["name"]
        p = p2
    ex_items.append(dict(path=p, name=r["name"], bytes=os.path.getsize(p)))
bins = []
for it in sorted(ex_items, key=lambda x: -x["bytes"]):
    placed = False
    if it["bytes"] <= 550_000:
        for b in bins:
            if b["bytes"] + it["bytes"] <= 600_000:
                b["items"].append(it); b["bytes"] += it["bytes"]; placed = True; break
    if not placed:
        bins.append(dict(items=[it], bytes=it["bytes"]))
for b in bins:
    add_unit("extract", b["items"], b["bytes"])

# archive P1+P4
add_unit("archive_meta", [dict(path=ARC, name="zhz3项目完整技术档案.md", start=P1[0], end=P1[1], bytes=blen(*P1)),
                          dict(path=ARC, name="zhz3项目完整技术档案.md", start=P4[0], end=P4[1], bytes=blen(*P4))], blen(*P1) + blen(*P4))

# archive P2 docs -> pack into units by bytes (split by doc boundaries; oversized docs split by line range)
def pack_docs(kind, docs, target=TARGET):
    cur = []
    cur_b = 0
    def flush():
        nonlocal cur, cur_b
        if cur:
            add_unit(kind, cur, cur_b)
            cur, cur_b = [], 0
    for d in docs:
        title = d.get("title") or d.get("path")
        if d["arc_bytes"] > int(target * 1.15):
            flush()
            # split by lines into ~target-byte chunks
            a, b = d["start"], d["end"]
            chunk_start = a
            acc = 0
            part = 0
            pieces = []
            for ln_no in range(a, b + 1):
                ln_b = len((lines[ln_no - 1] + "\n").encode("utf-8"))
                if acc + ln_b > target * 0.92 and ln_no > chunk_start:
                    pieces.append((chunk_start, ln_no - 1, acc))
                    chunk_start = ln_no
                    acc = 0
                acc += ln_b
            pieces.append((chunk_start, b, acc))
            total = len(pieces)
            for i, (s, e, ab) in enumerate(pieces, 1):
                it = dict(path=ARC, start=s, end=e, bytes=ab, title="%s（大文件分块 %d/%d）" % (title, i, total), sha256=d.get("sha256", ""))
                add_unit(kind, [it], ab)
            continue
        if cur and cur_b + d["arc_bytes"] > target:
            flush()
        cur.append(dict(path=ARC, start=d["start"], end=d["end"], bytes=d["arc_bytes"], title=title, sha256=d.get("sha256", "")))
        cur_b += d["arc_bytes"]
        if cur_b >= target:
            flush()
    flush()

pack_docs("archive_p2", doc_heads)
pack_docs("archive_p3", src_heads)

# ---------- 5. write manifest / specs ----------
manifest = dict(
    total_md=665, total_extract=20,
    initial_read_md=sum(1 for m in meta.values() if m["read_initial"]),
    unread_reps=len(unread_reps), standalone_unread=len(standalone), via_p2=len(via_p2), via_p2_bad=bad,
    archive_parts=dict(P1=P1, P2=P2, P3=P3, P4=P4, bytes=dict(P1=blen(*P1), P2=blen(*P2), P3=blen(*P3), P4=blen(*P4))),
    units=[dict(id=u["id"], kind=u["kind"], bytes=u["bytes"], n_items=len(u["items"])) for u in units],
)
json.dump(dict(manifest=manifest, units=units, meta=meta,
               sha2doc={h: dict(title=d["title"], start=d["start"], end=d["end"]) for h, d in sha2doc.items()}),
          open(os.path.join(READ2, "units.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)

RULES = """# 阅读分片任务 {uid}（{kind}）

你是“经验组补读”的分片阅读员。目标：把本分片列出的全部内容**逐字读完读懂**（不是抽样、不是只 grep），并把每个条目的阅读凭据与一句话要点写进分片文件。

## 分片输出文件（唯一允许写入的文件）
`{shard}`

## 读取口径（硬性）
1. 用 Read 工具读取原文；大文件/大区段必须按 offset/limit 分块读到**最后一行**（Read 默认每次最多 2000 行，必须继续翻页直到 EOF；若单行过长导致截断，用 PowerShell 按字节/行切片补齐）。不得只看开头或只 grep。
2. 边读边把结果**追加**写进分片文件（每读完一个条目/每 500–800 行就追加一次），避免上下文压缩丢进度。**禁止**最后才一次性凭记忆补写。
3. 严禁编造要点；`一句话要点` 必须来自你实际读到的内容（可含关键数字/型号/开关名/函数名）。没读完的条目必须写 `no` 并在备注说明读到第几行。
4. 只读资料，不修改 `C:\\Users\\nb\\Desktop\\新建文件夹 (2)` 与 `C:\\Users\\nb\\Desktop\\ps2recomp` 的源码；只写本分片 shard 文件。

## 分片文件格式（严格按行，TAB 分隔；用 Write/Edit 追加，不要重排既有行）
- 普通文件（kind=md 或 extract）每个条目一行：
  `ROW\t<kind>\t<绝对路径>\t<字节数>\t<yes|no>\t<一句话要点>`
- 档案行区间（kind=archive_meta / archive_p2 / archive_p3）：
  读完后每个区间写一行：`ARCLINE\t<path>\t<start>-<end>\t<ok|partial|fail>\t<一句话说明这段是什么>`
  - archive_p2 每个 `### \`文档标题\`` 文档再写一行：`DOC\t<文档标题>\t<start>-<end>\t<一句话要点（≤60字）>`
  - archive_p3 每个 `### \`源码路径\`` 源码再写一行：`SRC\t<源码路径>\t<start>-<end>\t<一句话职责>`
- 每读完一段，追加有价值的新发现（与 DX11 后端 / 老电脑优化 / 全游戏适配 / 游戏兼容 / 构建 相关；最多 15 条，务必带数字、型号、开关名、函数名等）：
  `FINDING\t<结论>\t<出处：文件名或档案路径与行号>`
无新发现也要写一行：`FINDING\t无\t<来源>`

## 完成标准
- 分片内**每个条目**都有 ROW（yes）或 ARCLINE（ok），总读取字节 = 分片总字节；分片文件末尾写一行 `SUMMARY\t<unit_id>\t<已读字节>/<总字节>\t<条目数>`。
- 最终回复：给出 shard 绝对路径、已读字节/总字节、条目数、未读完项（应为 0）、最重要的 3–8 条新发现（带出处）。
"""

for u in units:
    lines_out = [RULES.format(uid=u["id"], kind=u["kind"], shard=os.path.join(SHARDS, u["id"] + ".md")), "\n## 本分片条目（共 %d 条，总 %d 字节）\n" % (len(u["items"]), u["bytes"])]
    for it in u["items"]:
        if u["kind"] in ("md", "extract"):
            lines_out.append("- FILE `%s` | %d 字节 | 读全文" % (it["path"], it["bytes"]))
        else:
            lines_out.append("- ARCLINES `%s` | 行 %d-%d（含首尾）| ~%d 字节 | 标题/源码: %s%s" % (
                it["path"], it["start"], it["end"], it["bytes"], it.get("title", ""),
                (" | 内嵌 SHA256=" + it["sha256"]) if it.get("sha256") else ""))
    lines_out.append("\n## 起始时先写一行（便于续作）\n`START\\t%s\\t<当前时间>`\n" % u["id"])
    open(os.path.join(SPECS, u["id"] + ".md"), "w", encoding="utf-8").write("\n".join(lines_out))

print("UNIT SUMMARY:")
from collections import Counter
c = Counter()
for u in units:
    c[u["kind"]] += 1
    print("  %s %-13s %7d bytes  %2d items" % (u["id"], u["kind"], u["bytes"], len(u["items"])))
print("total units:", len(units), dict(c), "total bytes:", sum(u["bytes"] for u in units))
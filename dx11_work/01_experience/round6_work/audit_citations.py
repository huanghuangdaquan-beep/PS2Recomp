# -*- coding: utf-8 -*-
"""Audit directions-report citations: quoted substring must appear near cited line (±3)."""
import json, os, re, sys

BASE = r"C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience"
FILES = {
    "final": os.path.join(BASE, "..", "03_impl", "round5_final_summary.md"),
    "summary": os.path.join(BASE, "..", "02_agx", "round5", "round5_summary.md"),
    "selfcheck": os.path.join(BASE, "..", "03_impl", "round5_fix_selfcheck_dx11_compare.txt"),
    "verdict": os.path.join(BASE, "..", "03_impl", "agx_review", "round7_verdict.md"),
    "digest": os.path.join(BASE, "round2_incremental_digest.md"),
    "sccache": os.path.join(BASE, "..", "03_impl", "round5_sccache_report.md"),
}
lines = {k: open(v, encoding="utf-8", errors="replace").read().split("\n") for k, v in FILES.items()}

# (id, file_key, cited_line, quote, expected_kind)
CLAIMS = [
    ("D1-ev1", "selfcheck", 2, "A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=253/65536"),
    ("D1-ev2", "summary", 58, "A_Solid 残差 253"),
    ("D1-ev3", "digest", 172, "avgBatch=1.044"),
    ("D2-ev1", "selfcheck", 4, "B_Textured_CT32"),
    ("D2-ev2", "summary", 61, "B_Textured_CT32 残差 547"),
    ("D3-ev1", "summary", 63, "CT16/CT16S/Z32 swizzle 未移植"),
    ("D4-ev1", "final", 19, "A_Solid diff=253"),
    ("D4-ev2", "verdict", 28, "R7-1"),
    ("D5-ev1", "summary", 25, "CopySubresourceRegion"),
    ("D5-ev2", "digest", 64, "UpdateSubresource"),
    ("D5-ev3", "digest", 178, "双向拷贝"),
    ("D6-ev1", "summary", 33, "48B / CB 80B"),
    ("D6-ev2", "digest", 82, "avgBatch 1.044"),
    ("D6-ev3", "digest", 84, "状态键"),
    ("D7-ev1", "summary", 51, "PresentFromLocalMemory"),
    ("D8-ev1", "summary", 52, "gs_cpu_opt_avx2.cpp"),
    ("D8-ev2", "digest", 146, "CLIP"),
    ("D8-ev3", "digest", 156, "Fast VU"),
    ("D8-ev4", "digest", 229, "march=native"),
    ("D9-ev1", "summary", 53, "UploadFrame"),
    ("D9-ev2", "digest", 132, "smode2_bq"),
    ("D10-ev1", "summary", 43, "FBO 深度附件"),
    ("D10-ev2", "digest", 228, "4.6"),
    ("D11-ev1", "sccache", 39, "Compile requests 0"),
    ("D13-ev1", "digest", 88, "32MiB"),
    ("D13-ev2", "digest", 90, "DYNAMIC_RING"),
    ("D14-ev1", "digest", 70, "hostNewer_"),
    ("D14-ev2", "digest", 194, "resolve"),
]

results = []
for cid, fk, ln, quote in CLAIMS:
    ls = lines[fk]
    lo, hi = max(0, ln - 4), min(len(ls), ln + 4)
    window = "\n".join(ls[lo:hi])
    # normalize for compare
    q = quote.replace(" ", "")
    win_n = window.replace(" ", "")
    match = q in win_n
    # locate first occurrence anywhere in file
    hit_line = None
    for i, l in enumerate(ls):
        if quote.replace(" ", "") in l.replace(" ", ""):
            hit_line = i + 1
            break
    results.append(dict(id=cid, file=fk, cited_line=ln, quote=quote,
                        match=match, actual_line=hit_line,
                        status="match" if match else ("line-offset" if hit_line else "mismatch")))

n_match = sum(r["status"] == "match" for r in results)
n_off = sum(r["status"] == "line-offset" for r in results)
n_mis = sum(r["status"] == "mismatch" for r in results)
print(f"total={len(results)} match={n_match} line-offset={n_off} mismatch={n_mis}")
for r in results:
    print(f"  [{r['status']}] {r['id']} {r['file']}:{r['cited_line']} -> actual={r['actual_line']} :: {r['quote']}")

json.dump(results, open(os.path.join(BASE, "round6_work", "citation_audit.json"), "w", encoding="utf-8"),
          ensure_ascii=False, indent=1)

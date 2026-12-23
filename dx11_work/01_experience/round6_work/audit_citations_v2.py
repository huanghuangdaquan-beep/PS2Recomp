# -*- coding: utf-8 -*-
"""
v2 出处核验（返工整改用，不覆盖 audit_citations.py / citation_audit.json）。
口径：
  - 资料引用：引号内关键词必须在被引文件该行 ±3 行内做子串匹配（去空白后比较）；
    匹配不上记 mismatch；文件内别处命中记 line-offset。
  - 代码引用：只核验文件存在；行号为 HEAD 定向 Grep/Read 复核记录（见报告 §出处核验记录）。
输出：citation_audit_v2.json + 控制台汇总。
"""
import json, os

REPO = r"C:\Users\nb\Desktop\ps2recomp"
BASE = os.path.join(REPO, "dx11_work", "01_experience")
FILES = {
    "final": os.path.join(BASE, "..", "03_impl", "round5_final_summary.md"),
    "summary": os.path.join(BASE, "..", "02_agx", "round5", "round5_summary.md"),
    "selfcheck": os.path.join(BASE, "..", "03_impl", "round5_fix_selfcheck_dx11_compare.txt"),
    "verdict": os.path.join(BASE, "..", "03_impl", "agx_review", "round7_verdict.md"),
    "digest": os.path.join(BASE, "round2_incremental_digest.md"),
    "sccache": os.path.join(BASE, "..", "03_impl", "round5_sccache_report.md"),
}
lines = {k: open(v, encoding="utf-8", errors="replace").read().split("\n") for k, v in FILES.items()}

# (id, file_key, cited_line, 关键词列表[任一命中即算该行匹配])
CLAIMS = [
    # selfcheck
    ("S1", "selfcheck", 2, ["A_Solid", "diff=253"]),
    ("S2", "selfcheck", 4, ["B_Textured_CT32", "bothDiffColor=547"]),
    # final summary
    ("F1", "final", 19, ["A_Solid diff=253"]),
    ("F2", "final", 19, ["B_CT32 diff=800"]),
    ("F3", "final", 38, ["边覆盖 253"]),
    ("F4", "final", 38, ["非索引 CT32 纹理镜像颜色 547"]),
    ("F5", "final", 38, ["CT16/CT16S/Z32 swizzle 未移植"]),
    ("F6", "final", 17, ["未做"]),
    ("F7", "final", 18, ["未做"]),
    ("F8", "final", 25, ["读侧复用未接线"]),
    ("F9", "final", 26, ["未做"]),
    ("F10", "final", 27, ["未做"]),
    ("F11", "final", 28, ["阻断（已留证）"]),
    ("F12", "final", 28, ["无 IsoDisc 光盘层"]),
    ("F13", "final", 71, ["config 桩表注册"]),
    ("F14", "final", 33, ["已修 R7-1..R7-8"]),
    ("F15", "final", 37, ["已修"]),
    ("F16", "final", 39, ["全部已修"]),
    ("F17", "final", 29, ["Ninja"]),
    # round5_summary.md (Q3/Q4/Q5/Q6)
    ("Q3-1", "summary", 25, ["CopySubresourceRegion"]),
    ("Q3-2", "summary", 26, ["mirrorDirty_"]),
    ("Q3-3", "summary", 27, ["75%"]),
    ("Q3-4", "summary", 28, ["PS2X_DX11_INCREMENTAL_MIRROR"]),
    ("Q4-1", "summary", 33, ["VB 48B / CB 80B"]),
    ("Q4-2", "summary", 39, ["48B/80B"]),
    ("Q5-1", "summary", 43, ["FBO 深度附件"]),
    ("Q5-2", "summary", 44, ["glTexSubImage2D"]),
    ("Q5-3", "summary", 45, ["glFenceSync"]),
    ("Q5-4", "summary", 46, ["HGLRC"]),
    ("Q5-5", "summary", 47, ["ABE 走 GPU"]),
    ("Q6-1", "summary", 51, ["PresentFromLocalMemory"]),
    ("Q6-2", "summary", 52, ["gs_cpu_opt_avx2.cpp"]),
    ("Q6-3", "summary", 53, ["UploadFrame"]),
    # verdict
    ("V1", "verdict", 59, ["保持所有新默认开关为 0"]),
    ("V2", "verdict", 59, ["不得扩大 GPU 路径默认启用面"]),
    # digest
    ("Dg1", "digest", 64, ["UpdateSubresource"]),
    ("Dg2", "digest", 70, ["hostNewer_"]),
    ("Dg3", "digest", 82, ["avgBatch 1.044"]),
    ("Dg4", "digest", 84, ["状态键"]),
    ("Dg5", "digest", 88, ["32MiB"]),
    ("Dg6", "digest", 90, ["DYNAMIC_RING"]),
    ("Dg7", "digest", 114, ["truncated"]),
    ("Dg8", "digest", 120, ["自旋忙等"]),
    ("Dg9", "digest", 122, ["持锁 join"]),
    ("Dg10", "digest", 132, ["smode2_bq"]),
    ("Dg11", "digest", 140, ["exact engine"]),
    ("Dg12", "digest", 146, ["CLIP"]),
    ("Dg13", "digest", 156, ["Fast VU"]),
    ("Dg14", "digest", 162, ["VU1 当前不是主墙"]),
    ("Dg15", "digest", 172, ["avgBatch=1.044"]),
    ("Dg16", "digest", 176, ["常数 z=0"]),
    ("Dg17", "digest", 178, ["双向拷贝"]),
    ("Dg18", "digest", 180, ["SRV"]),
    ("Dg19", "digest", 184, ["真实 bbox"]),
    ("Dg20", "digest", 194, ["六处"]),
    ("Dg21", "digest", 220, ["常数 z=0"]),
    ("Dg22", "digest", 228, ["4.6"]),
    ("Dg23", "digest", 229, ["march=native"]),
    ("Dg24", "digest", 230, ["参数级"]),
    ("Dg25", "digest", 231, ["std140"]),
    ("Dg26", "digest", 235, ["帧率口径"]),
    ("Dg27", "digest", 56, ["gs_backend.h"]),
    ("Dg28", "digest", 62, ["UMA"]),
    ("Dg29", "digest", 182, ["解绑泄漏"]),
    # sccache
    ("C1", "sccache", 41, ["CLToolExe"]),
    ("C2", "sccache", 45, ["Compile requests 0"]),
    ("C3", "sccache", 47, ["Cache hits 0"]),
    ("C4", "sccache", 55, ["Ninja"]),
]

# 代码文件存在性核验（相对仓库根）
CODE_FILES = [
    r"ps2xRuntime\src\lib\gs\dx11\gs_dx11_eval.cpp",
    r"ps2xRuntime\src\lib\gs\dx11\gs_dx11_config.cpp",
    r"ps2xRuntime\src\lib\gs\glhw\gs_gl_config.cpp",
    r"ps2xRuntime\src\lib\gs\gs_cpu_backend.cpp",
    r"ps2xRuntime\src\lib\gs\gs_cpu_dirty_present.h",
    r"ps2xRuntime\src\lib\gs\gs_cpu_opt_helpers.h",
    r"ps2xRuntime\src\lib\ps2_runtime.cpp",
    r"ps2xRuntime\src\lib\gs\dx11\shaders\gs_uav_common.hlsl",
    r"ps2xRuntime\src\lib\gs\dx11\shaders\gs_uav_ps.hlsl",
    r"ps2xRuntime\src\lib\gs\glhw\gs_gl_device.cpp",
    r"ps2xRuntime\src\lib\gs\glhw\gs_gl_hw_backend.cpp",
    r"ps2xRuntime\src\lib\gs\glhw\gs_gl_vram.cpp",
    r"ps2xRuntime\src\lib\gs\glhw\gs_gl_vram.h",
    r"ps2xRuntime\src\lib\gs\glhw\gs_gl_state.cpp",
    r"ps2xRuntime\include\runtime\gs\dx11\gs_dx11_pages_estimate.h",
    r"ps2xRuntime\src\lib\gs\dx11\gs_dx11_backend.cpp",
    r"ps2xRuntime\src\lib\vu\ps2_vu1_core.cpp",
    r"ps2xRuntime\CMakeLists.txt",
    r"ps2xRuntime\src\lib\Kernel\Stubs\CD.cpp",
]


def norm(s: str) -> str:
    return s.replace(" ", "").replace("\t", "").replace("\r", "")


results = []
for cid, fk, ln, kws in CLAIMS:
    ls = lines[fk]
    lo, hi = max(0, ln - 4), min(len(ls), ln + 3)
    window = "\n".join(ls[lo:hi])
    win_n = norm(window)
    hit = any(norm(k) in win_n for k in kws)
    actual = None
    for i, l in enumerate(ls):
        if any(norm(k) in norm(l) for k in kws):
            actual = i + 1
            break
    results.append(dict(
        id=cid, file=fk, cited_line=ln, keywords=kws,
        match=hit, actual_line=actual,
        status="match" if hit else ("line-offset" if actual else "mismatch"),
    ))

n_match = sum(r["status"] == "match" for r in results)
n_off = sum(r["status"] == "line-offset" for r in results)
n_mis = sum(r["status"] == "mismatch" for r in results)

code_check = []
for rel in CODE_FILES:
    p = os.path.join(REPO, rel)
    code_check.append(dict(file=rel, exists=os.path.isfile(p)))
code_missing = [c["file"] for c in code_check if not c["exists"]]

summary = dict(
    total=len(results), match=n_match, line_offset=n_off, mismatch=n_mis,
    code_files=len(code_check), code_missing=code_missing,
)
out = dict(summary=summary, citations=results, code_check=code_check)
json.dump(out, open(os.path.join(BASE, "round6_work", "citation_audit_v2.json"), "w", encoding="utf-8"),
          ensure_ascii=False, indent=1)

print(f"total={len(results)} match={n_match} line-offset={n_off} mismatch={n_mis}")
print(f"code-files={len(code_check)} missing={len(code_missing)}")
for r in results:
    if r["status"] != "match":
        print(f"  [{r['status']}] {r['id']} {r['file']}:{r['cited_line']} -> actual={r['actual_line']} :: {r['keywords']}")
for rel in code_missing:
    print(f"  [missing-code] {rel}")

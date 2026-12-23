# -*- coding: utf-8 -*-
"""Generate round6_codeinventory.md from inventory.json."""
import json, os, collections

BASE = os.path.dirname(__file__)
d = json.load(open(os.path.join(BASE, "inventory.json"), encoding="utf-8"))
rows = d["rows"]
summ = d["summary"]

ROLES = {
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp": "DX11 VRAM 双镜像页集维护；pushGpu/pullGpu 上传下载与脏页交集判定。",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp": "DX11 后端主提交路径；状态绑定、批次发射、跨路径解绑与回退衔接。",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp": "GPU 准入漏斗；按图元/PSM/深度/混合/纹理配置判定放行或回退 CPU。",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp": "CLUT 状态跟踪；CPSM/CSM2 合法性校验与索引采样准备。",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp": "DX11 后端环境开关与默认值（合批/纹理采样/CLUT/混合/异步拉取）。",
    "ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl": "UAV 软路径共享函数库；含 CT32 地址 swizzle 与读色辅助。",
    "ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl": "UAV 软路径片元着色；逐像素颜色/CLUT/混合写入 UAV。",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.cpp": "DX11 环形顶点/实例上传缓冲与槽位分配。",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp": "D3D11 设备/交换链/上下文创建与设备移除检测。",
    "ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp": "CPU 逐像素光栅后端（主回退路径）；脏行记账、AVX2 探针与 Present 组装。",
    "ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h": "CPU Present 脏行/脏像素缓存；写侧记账已在，读侧复用待接。",
    "ps2xRuntime/src/lib/gs/gs_frontend.cpp": "GS 前端；图元收集、状态合并、批次分段与提交编排。",
    "ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp": "GS 4MB VRAM 内存访问与各 PSM 读写辅助。",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp": "GL 硬件光栅后端；FBO/blit 路径与双 PBO + FenceSync 异步读回。",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp": "GL 侧 VRAM 页集、颜色/深度纹理跟踪与 resolve。",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp": "WGL/EGL 上下文创建、函数指针加载与 RAII 上下文绑定守卫。",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp": "GL 管线状态绑定；混合/深度/裁剪/纹理状态切换与去重。",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp": "GLSL 着色器编译链接；FBO blit 与 ImageStore 程序装配。",
    "CMakeLists.txt": "顶层 CMake 工程；子目录与目标开关入口。",
    "ps2xRuntime/CMakeLists.txt": "运行时目标定义、源文件分组、sccache launcher 与编译选项。",
}

TOP20_ORDER = [
    "ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp",
    "ps2xRuntime/src/lib/gs/gs_frontend.cpp",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp",
    "ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp",
    "ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp",
    "ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl",
    "ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl",
    "ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.cpp",
    "ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp",
    "CMakeLists.txt",
    "ps2xRuntime/CMakeLists.txt",
]

by_path = {r["path"].replace("\\", "/"): r for r in rows}

out = []
w = out.append
w("# round6 代码全量盘点（round6_codeinventory）\n")
w("- 基线：`feat/dx11-gs-backend`，HEAD `0681ef2`；盘点时间 2026-12-22。")
w("- 盘点方式：脚本枚举（`round6_work/code_inventory.py`），逐文件统计字节数、行数、SHA256 前 12 位；机器可读全表见 `round6_work/inventory.json`。")
w("- 排除目录：`.git`、`dx11_work`、`baseline_build`、`mc0`、`mc1`、`out`、`build`、`CMakeFiles`、`.idea`、`.vscode`。")
w(f"- 收录文件：**{summ['total_files']}** 个；合计 **{summ['total_bytes']:,}** 字节、**{summ['total_lines']:,}** 行。\n")

w("## 一、分组统计\n")
w("| 分组 | 文件数 | 字节 | 行数 |")
w("|---|---:|---:|---:|")
for k, v in sorted(summ["groups"].items()):
    w(f"| {k} | {v['n']} | {v['bytes']:,} | {v['lines']:,} |")
w("")

w("## 二、热路径 Top 20（DX11 / GS / GL / CPU 光栅 / 构建）\n")
w("职责描述为按文件用途归纳；本轮未逐行通读，具体函数以源码为准。\n")
w("| # | 文件 | 字节 | 行数 | SHA12 | 职责 |")
w("|---:|---|---:|---:|---|---|")
for i, rel in enumerate(TOP20_ORDER, 1):
    r = by_path.get(rel)
    if not r:
        w(f"| {i} | {rel} | — | — | — | 未在盘点表中找到 |")
        continue
    w(f"| {i} | `{rel}` | {r['bytes']:,} | {r['lines']:,} | `{r['sha12']}` | {ROLES[rel]} |")
w("")

w("## 三、全量文件清单（按目录分组）\n")
w("| 路径 | 字节 | 行数 | SHA256前12 |")
w("|---|---:|---:|---|")
groups = collections.defaultdict(list)
for r in rows:
    top = r["path"].replace("\\", "/").split("/")[0]
    groups[top].append(r)
for g in sorted(groups):
    w(f"| **{g}** | | | |")
    for r in sorted(groups[g], key=lambda x: x["path"]):
        rel = r["path"].replace("\\", "/")
        w(f"| `{rel}` | {r['bytes']:,} | {r['lines']:,} | `{r['sha12']}` |")
w("")

w("## 四、覆盖率与阅读边界（如实说明）\n")
w("### 4.1 脚本枚举覆盖")
w("- 上表 350 个文件全部经过脚本枚举与哈希统计，无遗漏目录；新增/删除文件可由 `code_inventory.py` 复跑核对。")
w("- 本轮对源码做的是**清单枚举 + 定向核对**：按方向报告需要，直接读过以下文件的指定区段：")
w("  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp`（全文件 299 行）；")
w("  - `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`（`:1865-1880`、`:4280-4324`）；")
w("  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`（开关默认值区段）、`ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp`（全文件）；")
w("  - `ps2xRuntime/src/lib/ps2_runtime.cpp`（`:380-494`）；")
w("  - DX11/GL 目录经 Grep 核对符号、开关与文件存在性。")
w("- **未逐行通读**：其余运行时/重编译器/测试/分析器源码；VU1、DMA、调度器、内存、stub 层的内部正确性不在本轮盘点结论内。")
w("")
w("### 4.2 生成产物 / 预编译二进制（不计入可编辑源码评估）")
w("- `ps2xAnalyzer/include/ps2recomp/sce_symbol_database_data.h`（约 12.08MB，1,484 行）：符号数据库生成头文件。")
w("- `ps2xRuntime/module/*`（5 个，约 3.48MB / 27,024 行）：模块/ AOT 生成产物。")
w("- `ps2xRuntime/vita/module/*.suprx`（libGL/libGLESv2/libIMGEGL，约 3.32MB）：Vita 平台预编译 stub 二进制，非手工源码。")
w("- `ps2xTest/**`（28 个，约 1.26MB / 26,346 行）：测试用例，不计入热路径。")
w("")
w("### 4.3 口径限制")
w("- 字节/行数以磁盘当前文件为准；SHA256 前 12 位仅用于本轮去重与改动核对，不作为完整性校验基准。")
w("- 报告中“已落地 / 未落地”的判断仅针对 HEAD 0681ef2 工作区；历史轮次结论见 `dx11_work/01_experience/` 凭据文件。")

open(os.path.join(BASE, "..", "round6_codeinventory.md"), "w", encoding="utf-8").write("\n".join(out))
print("written:", len(rows), "rows")

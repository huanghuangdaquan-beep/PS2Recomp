# Q1（R6-D1）DX11 compare A_Solid 残差 253：边覆盖 / 重心口径根因与完整修复补丁

## 已核对的自检数字（HEAD 0681ef2，`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp` 实跑日志）

原始日志行：
```
[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=253/65536 firstDiff=(138,102) cpu=0xFF3C3CFF dx=0xFF3C3CFF | cpuOnly=253 dxOnly=0 bothDiffColor=0 bothSame=547 snapMismatch=0 cpuOnlyBbox=[114,102..138,138] -> DIFF
```

- 图元：type=3 三角形，v0=(100,100)、v1=(140,100)、v2=(120,140)，纯色 RGBA(255,60,60,255)，tme=0、abe=0；fbp=0、fbw=4、psm=CT32；zbuf=Z32、zmask=1、ztst=Always；scissor 0..255。
- 结果口径：dxActive=1、accepted=1、fallback=0；diff=253/65536；firstDiff=(138,102)，cpu 与 dx 同色 0xFF3C3CFF（纯覆盖差异，无颜色偏差）；**cpuOnly=253、dxOnly=0、bothDiffColor=0、bothSame=547**；cpuOnlyBbox=[114,102..138,138]；snapMismatch=0。
- 含义：CPU 覆盖而 GPU 未覆盖 253 像素；GPU 覆盖的 547 像素颜色全部一致；无纹理镜像/采样色偏。即 CPU 覆盖 800（547+253）vs GPU 覆盖 547，缺口在三角形边缘带。

## 现状源码（原样贴入，逐字为准；行号以贴入文件为准）

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp>>>
<<<FILE:dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp>>>

CPU 后端三角光栅现状（`gs_cpu_backend.cpp` 约 3513–3670 行，供对照 oracle）：
- 采样点：`py = y + 0.5f`、`px = x + 0.5f`（像素中心）；
- 重心：`w0/w1/w2` 由边方程在像素中心求出，`w2 = 1 - w0 - w1`；
- 边判定容差：`w0 < -kEdgeEpsilon || w1 < -kEdgeEpsilon || w2 < -kEdgeEpsilon` 才剔除（带 epsilon 内扩）；
- 行 span：先按三条边用 double 精度、margin=2.0 裁剪出 [spanX0,spanX1]，再逐像素重心复核。

DX11 现状（`gs_uav_ps.hlsl` psMain 138–153）：scissor 裁剪后取像素中心 `p = (px+0.5, py+0.5)`，重算 `w1/w2/w0`，`w0<0 || w1<0 || w2<0` 直接 discard（**无 epsilon 内扩**）；D3D11 硬件光栅按左上规则（top-left rule）发射片元，PS 内重心 discard 是第二道过滤。

## 要回答的问题（逐条给结论 + 代码）

1. **根因裁决**：这 253 残差属于哪一类——(a) D3D11 左上规则 vs PS2 GS 边覆盖口径差；(b) PS 重心采样点/容差与 CPU 光栅不一致；(c) bbox 口径（floor/ceil）差；(d) 二者叠加。结合 firstDiff=(138,102)、bbox=[114,102..138,138] 与顶点坐标，推演残差带落在哪条边（上边 v0→v1 y=100、左边 v0→v2、右边 v1→v2、下边 v2 附近），是边带还是重心内点。给出每条边的方程与像素中心落点复核。
2. **采样点对齐**：CPU 逐像素光栅采样点规则（像素中心）与 GPU 三角形插值对照点应在 PS 哪一段对齐；现有 PS pixel-center 重心与 CPU 3518/3556 是否一致，差异具体落在哪一行判定；是否需要显式 centroid 插值（本场景无 MSAA，说明 centroid 是否适用）。
3. **完整补丁**：HLSL（`gs_uav_ps.hlsl` / `gs_uav_common.hlsl`）与 C++（`gs_dx11_eval.cpp` 等，若 bbox 口径需要改）的函数级补丁，标明落点（文件、函数、插入/替换位置）；给完整函数体或完整替换片段，不用"其余省略"。新口径用门控开关 **`PS2X_DX11_EDGE_COVERAGE`**，**默认 0**：关时走现状代码路径，旧行为零改动；开时启用对齐后的边覆盖/重心口径。开关读取位置与 config 字段（若需新增，给出字段定义、env 名、默认值）。
4. **验证口径**：如何用 `dx11_compare_selfcheck` 复跑确认 A_Solid diff=0、cpuOnly=0、dxOnly=0、bothSame 对齐 CPU 覆盖数、snapMismatch=0；给开关 0/1 两次运行的预期日志与判定标准（哪些计数必须为 0，哪些必须相等）。
5. **风险防护**：口径改歪导致原本正确内点回退/错绘的防护措施；CPU 后端对照必须保留；不得引入游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸的特化捷径。

## 交付格式

- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。
- 给完整文件时逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，语言标注 `cpp`/`h`/`hlsl`；给函数级补丁时标明落点，完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 每条补丁必须能对照现有接口签名落地；新配置项给字段定义与默认值/env 名；所有新行为默认关。

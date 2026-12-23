# Q2（R6-D2 + R6-D3）非索引 CT32 纹理镜像布局残差 547；CT16 / CT16S / Z32 swizzle 地址移植

## 已核对的自检数字（HEAD 0681ef2，`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp` 实跑日志）

原始日志行：
```
[gs:prim] idx=1 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x0 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] B_Textured_CT32: dxActive=1 lost=0 accepted=1 fallback=0 diff=800/65536 firstDiff=(100,100) cpu=0xFF2D1E3F dx=0xFF2D1E3F | cpuOnly=253 dxOnly=0 bothDiffColor=547 bothSame=0 snapMismatch=0 cpuOnlyBbox=[114,102..138,138] -> DIFF
```

- 图元：type=3 三角，tme=1；tex0 tbp0=0、tbw=4、psm=0x0(CT32)、tw=4、th=4、tcc=0、tfx=0；uv0=(0,0)、uv1=(4,4)、uv2=(8,8)；顶点 v0=(100,100)、v1=(140,100)、v2=(120,140)，纯色 255,60,60,255。
- 结果口径：diff=800；firstDiff=(100,100)，cpu 与 dx 同色 0xFF2D1E3F；**cpuOnly=253、dxOnly=0、bothDiffColor=547、bothSame=0**；cpuOnlyBbox=[114,102..138,138]；snapMismatch=0。
- 拆分：cpuOnly=253 与 A_Solid 同源（边覆盖/拓扑，见 Q1 回执）；**bothDiffColor=547 是双方都覆盖但颜色不一致**——非索引 CT32 纹理镜像/块序与 CPU 逐块采样不一致；bothSame=0 说明纹理命中像素无一颜色对齐。注意 firstDiff=(100,100) 落在三角形左上顶点附近，且日志里 cpu/dx 显示同值 0xFF2D1E3F 是自检打印口径（PackedName 复用同一 buf），不能据此判颜色一致。

## 现状源码（原样贴入，逐字为准；行号以贴入文件为准）

<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp>>>
<<<FILE:dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp>>>

## 要回答的问题（逐条给结论 + 代码）

### ① 非索引 CT32 纹理镜像布局差异表与修复补丁
- 非索引 CT32 纹理在 PS2 VRAM 内的镜像布局（8×8 块内 64 像素列序、块间排布、tbw 行跨度、行列翻转关系）与 CPU 采样函数（`GSMem::ReadTexture` / `PixelStorageTraits<C32>::Read`，`ps2_gs_memory.cpp` 45–51、130–140、223–229）逐块映射表。
- 指出现状错位在哪一步：上传侧（hostVram → gpuBuf_/texBuf_ 镜像）与采样侧（PS `g_texTex` 采样、`SampleTex` 111–116）各自的问题；给出上传侧补丁与采样侧补丁，说明选哪一侧对齐、理由（能否在 C++ 侧经 GSMem 解 swizzle 后再上传 HLSL 不重复发明寻址）。
- 门控开关 **`PS2X_DX11_TEX_MIRROR_LAYOUT`，默认 0**；关时沿用现状上传/采样，旧行为零改动。

### ② CT16 / CT16S / Z32 swizzle 地址函数移植
- 现状 HLSL 仅有 `AddrC32Swizzle`（`gs_uav_common.hlsl` 227–245）；缺 CT16/CT16S/Z32 地址函数。参照 CPU 表：
  - `BlockTableC16`（`ps2_gs_memory.cpp` 61–71）、`BlockTableC16S`（73–83）、`BlockTableZ32`（53–59）、`ColumnTable32`（130–140，Z32 与 C32 共享）、`ColumnTable16`（142–152）；
  - 头文件 `ps2_gs_psmct16.h` 的 `addrPSMCT16Like`（58–72）给出 16 位页/块/列换算口径，注意 16 位页几何为 64×64 像素、块 16×8。
- 给出完整 HLSL：`AddrC16Swizzle` / `AddrC16SSwizzle` / `AddrZ32Swizzle`（块序表、列序表、页/行/列号换算、字节地址掩码 0x3FFFFF）；说明按 16 位单元还是 32 位字实现、回写打包顺序如何对应 `WriteVram16Atomic`（高低半字）。
- 调用点：PS 颜色写回（`psMain` 216–250）、Z 写回（252–257）；若存在 CS 或路径同步点一并列出；C++ 侧 `ComputePixelOffset`/`ReadVram`/`WriteVram`（`gs_dx11_vram.cpp` 506–583）如涉及 swizzle 也给补丁。
- 门控开关 **`PS2X_DX11_SWIZZLE_C16`** 与 **`PS2X_DX11_SWIZZLE_Z32`**，默认 0；关时走现状 `AddrLinearBytes` 占位口径。

### ③ 自检扩展用例
- 说明 `dx11_compare_selfcheck.cpp` 如何补 CT16 / CT16S / Z32 用例（batch 构造、PSM 选择、fbmsk 掩码口径、比对方式）；并把"边覆盖差（cpuOnly/dxOnly）"与"颜色差（bothDiffColor）"拆成两个可分别计数的指标，日志字段怎么加（现状 175–182 行口径）。

### ④ Oracle 与准入现状核对
- CPU 端可作逐位对照的函数/文件清单；CT16/CT16S/Z32 在准入白名单与 fbmsk 掩码口径（`gs_dx11_eval.cpp` 29、32–35、41、69）的现状说明，哪些组合当前即便准入也会地址错位。

## 交付格式

- 先结论（定位到哪个失败点 / 裁决），再代码；代码内关键行加中文注释说明原理。
- 给完整文件时逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，语言标注 `cpp`/`h`/`hlsl`；给函数级补丁时标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不省略 include、成员声明、常量与注释。
- 每条补丁必须能对照现有接口签名落地；新配置项给字段定义、env 名、默认值；所有新行为默认关；不得引入游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸的特化捷径。

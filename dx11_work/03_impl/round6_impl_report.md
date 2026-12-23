# Round6 实施报告（子代理3：审查 / 修复 / 保存 / 编译实测）

- 工作区：`C:\Users\nb\Desktop\ps2recomp`；源码根 `ps2xRuntime\`；既有构建目录 `dx11_work\baseline_build`（VS 生成器，缓存 DX11=ON / OPENGL=ON）。
- 硬约束执行：未 clean、未删 CMakeCache、未删任何既有文件/日志/构建产物；全部为增量/追加式修改；新开关默认 0（关路径行为与 HEAD 等价）；CPU 回退保留；未按游戏名/地址/图元序列/纹理尺寸特化；目标机 i3-4170 + HD4400。
- 本轮合入：R6-D1（A_Solid 边覆盖 253 残差）、R6-D2（CT32 纹理镜像布局，部分落地）、R6-D3（CT16/CT16S/Z32/Z24 swizzle 地址）；Q3 构建缓存方案仅落盘独立脚本。Q4 回执本轮尚未产出，未处理。

---

## 一、R6-D1：A_Solid 边覆盖 + 重心口径对齐（已落地，开关默认关）

**回执**：`dx11_work\02_agx\round6\live\reply_01_01r.md`（result_01_01r.txt：ok=True，bodyIncomplete=False，trunc=False）。

### 审查结论与偏差
- 逐条对照 HEAD 源码（未盲抄回执）：回执 PS 重心分支与 HEAD 现状逐行一致；开关位 bit7 在 `gs_uav_common.hlsl` 为空闲；HLSL 为运行时 `D3DCompileFromFile`，改 `.hlsl` 即生效（staged→smoke 由 bat 拷贝）。
- 偏差 1：回执 `gs_dx11_config.cpp` 用裸 `getenv`，落地改用既有 `ParseBoolEnv` 工具（支持 1/true/yes/on），口径与现有 `enableEdgeCoverage` 一致。
- 偏差 2：回执 `FillCbFromBatch` 新增 `enableEdgeCoverage` 形参；落地时保留 HEAD Batch 内联 CB 填充（未重构为统一调用），只在其中追加 bit7，Group 路径走共享 helper。
- 偏差 3（回执附带修复）：`smoke\dx11_compare_selfcheck.cpp` 旧 `PackedName` 复用 static 缓冲，同一 `printf` 调两次导致 dx 色值被第二次覆盖（基线 `dx=0xFF3C3CFF` 实为假象）。已改为 `%08X` 直传原始色值并删除该 helper。
- 未改：`eval.cpp` 准入层（HEAD 已是同口径）；CPU 回退路径保持原样。

### 落点（file:line）
| 项 | 文件 | 位置 |
| :-- | :-- | :-- |
| 配置字段 `enableEdgeCoverage=false` | `ps2xRuntime\include\runtime\gs\dx11\gs_dx11_config.h` | L92 |
| env 读取 `PS2X_DX11_EDGE_COVERAGE`（默认 false） | `ps2xRuntime\src\lib\gs\dx11\gs_dx11_config.cpp` | L153 |
| `FLAG_EDGE_COVERAGE = 1u<<7u` | `ps2xRuntime\src\lib\gs\dx11\shaders\gs_uav_common.hlsl` | L27 |
| PS 重心/退化/epsilon 双分支（开路径对齐 CPU DrawTriangle：v2 基、denom 阈值 0.001、winding*invAbsDenom、kEdgeEpsilon=1e-4） | `ps2xRuntime\src\lib\gs\dx11\shaders\gs_uav_ps.hlsl` | L187–211 |
| CB bit7 注入（共享 helper） | `ps2xRuntime\src\lib\gs\dx11\gs_dx11_backend.cpp` | L215–247 |
| Batch 路径：开关 1 时 `Alloc(4u)`、`verts[3]=verts[2]`、TRIANGLESTRIP、`Draw(4,0)`；开关 0 保持 `Alloc(3u)`/TRIANGLELIST/`Draw(3,0)` | 同上 | L855–856, L929, L942, L963 |
| Group 路径：开路径逐图元 CB + TRIANGLESTRIP Draw(4,0)；关路径 HEAD 等价 | 同上 | L1053–1114 |
| 自检 firstDiff 打印口径修复 | `dx11_work\03_impl\smoke\dx11_compare_selfcheck.cpp` | L197–198 |

### 编译结果
- 命令：`cmake --build baseline_build --config Release --target ps2EntryRunner -- /m:4`（只构建目标，并行 4）。
- 日志：`dx11_work\03_impl\round6_build_ps2EntryRunner.log`；计时：`dx11_work\03_impl\round6_rebuild_timing.txt`。
- 结果：EXIT=0，增量 33.64s；日志无 `error C` / `warning C`（仅既有 raylib/user32 LNK4006/LNK4088 重复符号告警，非本轮新增）。

### 自检真实数字
| 用例 | 开关 | diff | cpuOnly | dxOnly | bothDiffColor | bothSame | snapMismatch | 结论 |
| :-- | :-- | --: | --: | --: | --: | --: | --: | :-- |
| A_Solid | 0（默认） | 253 | 253 | 0 | 0 | 547 | 0 | 与 round5 基线一致（DIFF） |
| A_Solid | 1（EDGE_COVERAGE=1） | 0 | 0 | 0 | 0 | 800 | 0 | PASS ✔ |
| B_Textured_CT32 | 0 | 800 | 253 | 0 | 547 | 0 | 0 | 与 round5 一致（DIFF，D2 范围） |
| B_Textured_CT32 | 1 | 800 | 0 | 0 | 800 | 0 | 0 | DIFF（边覆盖补齐，颜色残留属 D2） |
| C_T8_CLUT / D_ABE / E_xyOffset / F_ZWrite | 0 与 1 | 0 | 0 | 0 | 0 | 800/1600 | 0 | PASS ✔ |

- 日志：`round6_selfcheck_dx11_compare_off.txt`、`round6_selfcheck_dx11_compare_on.txt`（stderr 均 0 字节）。

---

## 二、R6-D3：CT16/CT16S/Z32/Z24 swizzle 地址（已落地，开关默认关）

**回执**：`dx11_work\02_agx\round6\live\reply_02_02r.md`（result_02_02r.txt：ok=True，bodyIncomplete=False，trunc=False）。

### 审查结论与偏差
- 表核对：HLSL 块/列表序表逐行比对 `ps2_gs_memory.cpp` BlockTableC16/C16S/Z32、ColumnTable32/16；C16 页内进位代数等价于 CPU `addrPSMCT16Like`；Z32 复用 C32 列序表。
- 偏差 1：HEAD `ComputePixelOffset` 为静态自由函数（含 vramSize 边界检查），回执改为实例方法。落地保留 HEAD 边界检查与 BPP 判定，改为 `const` 实例方法，读取新注入成员；初版漏 `const` 导致 C2662，已修（见编译记录）。
- 偏差 2：回执 C++ 侧把 CT32/CT24 无条件走 Oracle 页/块/列 swizzle；落地保留该口径（对齐 CPU Oracle 读回），CT16/CT16S 与 Z32/Z24 由对应开关门控，关时沿用 HEAD 线性占位。
- 偏差 3：回执 PS 整文件替换；落地按最小增量，只新增 `ApplyNonIndexedTexAlpha`/`FetchNonIndexedTexel` 与地址分派 `AddrColorBufferBytes`/`AddrZBufferBytes`/`AddrZ32Swizzle`/`AddrC16Swizzle`/`AddrC16SSwizzle`/`ReadVram16`，HEAD 其余逻辑未覆盖。
- 未改：`eval.cpp` 准入（CT16/CT16S 已在 M1Uav 帧缓冲白名单；Z32/Z24 由 zmask/ztst 门控，HEAD 已同口径）。

### 落点（file:line）
| 项 | 文件 | 位置 |
| :-- | :-- | :-- |
| 配置 `enableSwizzleC16=false` / `enableSwizzleZ32=false` | `gs_dx11_config.h` | L97, L99 |
| env `PS2X_DX11_SWIZZLE_C16` / `PS2X_DX11_SWIZZLE_Z32`（默认 false） | `gs_dx11_config.cpp` | L156, L157 |
| 标志位 bit9 SWIZZLE_C16、bit10 SWIZZLE_Z32 | `gs_uav_common.hlsl` | L31, L32 |
| swizzle 表与 5 个地址/读取函数 | `gs_uav_common.hlsl` | L253–398 |
| 深度/颜色地址分派 + 16 位半字读取对称化 | `gs_uav_ps.hlsl` | L226, L228, L280, L282 |
| vram 成员 + `SetSwizzleFlags` + `ComputePixelOffset` Oracle 分派 | `gs_dx11_vram.h` / `gs_dx11_vram.cpp` | h: L45, L126–127；cpp: L114–117, L514–547 |
| 后端初始化注入开关；CB bit9/bit10 注入 | `gs_dx11_backend.cpp` | L325, L244–247, L902–905, L1072–1074, L1108–1110 |

### 编译结果
- 首轮：EXIT=1，22.56s，`gs_dx11_vram.cpp(564) error C2662`（const 限定符丢失）；改 `ComputePixelOffset` 为 `const` 后重试。
- 重试：EXIT=0，19.74s；日志无 `error C` / `warning C`。
- 日志：`round6_build_ps2EntryRunner_q2.log`；计时：`round6_rebuild_timing_q2.txt`。

### 自检真实数字（默认关基线 / D3 开关开）
| 用例 | 关（默认） | 开（EDGE_COVERAGE=1 + SWIZZLE_C16=1 + SWIZZLE_Z32=1） |
| :-- | :-- | :-- |
| A_Solid | diff=253 cpuOnly=253 dxOnly=0 bothSame=547 | diff=0 cpuOnly=0 dxOnly=0 bothSame=800 PASS ✔ |
| B_Textured_CT32 | diff=800 cpuOnly=253 bothDiffColor=547 | diff=800 cpuOnly=0 bothDiffColor=800（D2 残留） |
| G_Solid_CT16 | diff=1126 colorDiff=1126 edgeDiff=0 | diff=0 bothSame=65536 PASS ✔ |
| H_Solid_CT16S | diff=1168 edgeDiff=1168（cpuOnly=795 dxOnly=373） | diff=0 bothSame=800 PASS ✔ |
| I_Z32_WriteTest | fallback CPU，zDiff=0 PASS | fallback CPU，zDiff=0 PASS（B1 门控下未走 DX 深度写） |
| C/D/E/F | 全 PASS | 全 PASS |

- 日志：`round6_selfcheck_dx11_compare_q2_off.txt`、`round6_selfcheck_dx11_compare_q2_d3on.txt`（stderr 均 0 字节）。

---

## 三、R6-D2：CT32 纹理镜像布局（部分落地，残留见风险）

**回执**：`reply_02_02r.md` 落点 2（DecodeNonIndexedTextureToRgba8 / UploadDecodedNonIndexedTexture）+ 2B PS Load 分支。

### 已落地
- PS 侧 `FLAG_TEX_MIRROR_LAYOUT = 1u<<8u`（common.hlsl L29）；`FetchNonIndexedTexel` 整数 Load + 4-tap ClampWrap 双线性（ps.hlsl L44, L140–157）；CB bit8 注入（backend.cpp L245, L903, L1073, L1109）；配置 `enableTexMirrorLayout=false`（config.h L95 / config.cpp L155）。
- 自检扩展：`ReadVramByPsm`/`MaskValueForPsm`/`ExpectedBgForPsm`/`PackBg16`，拆分 `edgeDiff`/`colorDiff`/`zDiff` 与 `firstColorDiff`；新增 G/H/I 用例（`dx11_compare_selfcheck.cpp` 全文按回执重写，保留 HEAD 基础三角字段）。

### 未落地（原因：回执未给槽位生命周期，不硬塞）
- **缺失项**：HEAD 非索引纹理走 `vram_->TexSrv()`（结构化缓冲 raw 镜像），**没有** R8G8B8A8 `Texture2D` 槽位与刷新时机。回执只给解码/上传 helper，未给纹理创建、尺寸切换、flush 时机的 C++ 接线。
- **实测表现**：D2 单独开启（`TEX_MIRROR_LAYOUT=1`，其余同 D3）后，B_Textured_CT32 仍为 diff=800、colorDiff=800、`dx=0xFF000000`（日志 `round6_selfcheck_dx11_compare_q2_d2on.txt`），与关路径一致——说明 HLSL Load 分支已编入，但后端仍绑结构化缓冲镜像，解码纹理槽位未接通。
- **遗留建议（下轮）**：仿 `gs_dx11_clut_state` 的 `IdxTexEntry` 模式，建 R8G8B8A8 Texture2D+SRV 缓存，按 `(tbp0,tbw,psm,w,h,epoch)` 键解码 host VRAM 后 `UpdateSubresource`，Draw 前替换 t1 绑定；开关关时回退现有 `TexSrv()`。

---

## 四、Q3：构建缓存 / Ninja 方案（仅落盘脚本，未执行冷构建）

**回执**：`reply_03_03r.md`（result_03_03r.txt：ok=True，bodyIncomplete=False，trunc=False）。

### 审查结论
- 回执选项与 HEAD 核对：`PS2X_ENABLE_SCCACHE/LTO/RUNNER_PCH/RUNNER_UNITY_BUILD/BATCH_SIZE` 存在于 `ps2xRuntime/CMakeLists.txt` 与 `cmake/ReleaseMode.cmake`；`PS2X_BUILD_RECOMP/ANALYZER/TEST/STUDIO` 存在于顶层 `CMakeLists.txt`。脚本传参均为合法 CMake 缓存变量。
- 本机工具链：`ninja.exe`、`sccache.exe` 均已装（winget）。
- 观察项（未改 CMake，避免影响 baseline）：`ReleaseMode.cmake` MSVC 分支无条件注入 `/GL`、`/LTCG`，`PS2X_ENABLE_LTO=OFF` 只跳过 `INTERPROCEDURAL_OPTIMIZATION_RELEASE`；脚本 `-ReleaseLto` 口径下这一点需在后续 Ninja 构建里复核。

### 落点
- 新脚本：`dx11_work\03_impl\dev_build_ninja.ps1`（独立 `dx11_work\ninja_build` 目录，不动 `baseline_build`，不删缓存；含 vswhere/VsDevCmd 环境、sccache launcher、ZeroStats/KeepPch/DisableUnity/DisableSccache 开关、Stopwatch 计时与 `--show-stats` 采样）。
- 已做 PowerShell 解析校验：`PARSE OK`。
- **未执行**：本轮未跑冷 Ninja configure + 首编（全新目录需重建 FetchContent/ExternalProject 依赖，首编耗时大；当前回归基线为 baseline VS 工程）。回执 ③2 的 T0 真 no-op / T1 单 TU 冷 miss(LTO=ON) / T2 单 TU 冷 miss(LTO=OFF) / T3 单 TU 热 hit 采样口径已随脚本留档，下轮在 ninja_build 实测。

---

## 五、回归自检（开关默认 0，全部复跑）

| 自检 | 可执行 | 结果 | 日志 |
| :-- | :-- | :-- | :-- |
| dx11 | `dx11_selfcheck.exe` | device OK（HARDWARE FL 0xb100），VS/PS shader COMPILED，EXIT=0 | `round6_selfcheck_dx11.txt` |
| gl3 | `gl_selfcheck3.exe` | backend ready glVer=430 pathMode=2，CASE1 PASS，EXIT=0 | `round6_selfcheck_gl3.txt` |
| gl1 | `gl_selfcheck2.exe` | GL backend ready HD4400 4.3.0，EXIT=0 | `round6_selfcheck_gl1.txt` |
| hw | `gl_selfcheck_hw.exe` | backend ready，CASE1 PASS，EXIT=0 | `round6_selfcheck_hw.txt` |
| pages | `gs_pages_selfcheck.exe` | rounds=4000 mismatches=0 PASS，EXIT=0 | `round6_selfcheck_pages.txt` |
| vu1 | `vu1_guards_selfcheck.exe` | PASS failures=0，EXIT=0 | `round6_selfcheck_vu1.txt` |
| compare(GL) | `gs_compare_selfcheck.exe` | A/B/C/D 全 PASS，STATUS PASS，EXIT=0 | `round6_selfcheck_compare.txt` |
| cpu_present | `cpu_present_selfcheck.exe` | pixel_match=PASS，3.242ms/frame，复用解码 7.6%，EXIT=0 | `round6_selfcheck_cpu_present.txt` |

- 各自检 stderr：GL 上下文日志（与 round5 同口径）；dx11/CPU/pages/vu1/compare 为 0 字节。
- smoke 重编日志：`round6_build_smoke_*.log`（9 个目标全部 EXIT=0，无 error C/warning C；单目标 relink 3.45–8.91s，dx11_compare 4.23s）。

---

## 六、本轮增量重编耗时实测（“重新编译慢”观测）

| 环节 | 命令/口径 | 并行 | 结果 | 耗时 |
| :-- | :-- | :-- | :-- | --: |
| D1 运行时增量 | `cmake --build baseline_build --target ps2EntryRunner -- /m:4` | MSBuild /m:4 | EXIT=0 | **33.64s** |
| Q2 运行时增量（首轮，含 C2662） | 同上 | /m:4 | EXIT=1（const 修复） | 22.56s |
| Q2 运行时增量（重试） | 同上 | /m:4 | EXIT=0 | **19.74s** |
| 单 smoke 目标 relink | 各 `compile_*.bat`（cl /nologo，直连 lib） | 单进程 | 9/9 EXIT=0 | 3.45–8.91s（dx11_compare 4.23s） |

- **只构建目标**：运行时只编 `ps2EntryRunner`（连带 `ps2_runtime.lib`），未编 recomp/analyzer/test/studio；smoke 自检按单 exe 重编。
- **并行**：VS 路径用 MSBuild `/m:4`；未用 Ninja。
- **sccache 观测**：baseline 缓存里 `CMAKE_CXX_COMPILER_LAUNCHER` 指向 sccache，但 VS 生成器不把 launcher 写进 `.vcxproj`（与 round5 结论一致），故本轮增量实际由 MSBuild 调度 `cl.exe`，sccache 未参与拦截；冷命中/命中率未采样。ninja+sccache 已装，待下轮在 `ninja_build` 按 Q3 脚本跑 T0–T3 闭环。
- 计时文件：`round6_rebuild_timing.txt`（D1）、`round6_rebuild_timing_q2.txt`（Q2）。

---

## 七、Q4–Q7 续批合入（审查 → 最小增量 → 编译 → 自检）

> 本批回执：`reply_04.md`（Q4）、`reply_05_05r.md`（Q5）、`reply_06_06r.md`（Q6，prefix `reply_06.md`/`reply_06_neon_partial.md`）、`reply_07_07r2.md`（Q7）；`result_*.txt` 均 ok=True / bodyIncomplete=False / trunc=False。

### 7.1 Q4：R6-D5 增量纹理镜像同步（已落地，开关默认关）

**回执**：`dx11_work\02_agx\round6\live\reply_04.md`（`result_04.txt`）。

**审查结论与偏差**
- HEAD `vram_->CopyTextureMirror()` 原为每 flush 整块 `CopyResource`；补丁加默认关开关，开启时按脏页位图走 `CopySubresourceRegion` 增量，段数 >32 或边界非法回退整块；`NoteGpuWrites` 统一记脏 gpuColor_/gpuZ_/mirrorDirty_；`FlushPending` 仅在存在非索引纹理图元（绑 t1）时同步镜像。
- 偏差 1：回执 helper `PageToPixelRect` 未被 vram 调用，仍按补丁追加到 `pages_estimate.h`（无副作用，留作后续增量计算复用）。
- 偏差 2：`alignedSize_` 替代原局部 `alignedSize` 供 box 对齐检查；未删除 HEAD 整块回退路径。

**落点（file:line）**
| 项 | 文件 | 位置 |
| :-- | :-- | :-- |
| 配置 `incrementalTextureMirror=false` | `ps2xRuntime\include\runtime\gs\dx11\gs_dx11_config.h` | L102 |
| env `PS2X_DX11_INCREMENTAL_MIRROR`（默认 false） | `ps2xRuntime\src\lib\gs\dx11\gs_dx11_config.cpp` | L159 |
| 页几何/像素矩形 helper | `ps2xRuntime\include\runtime\gs\dx11\gs_dx11_pages_estimate.h` | L133–189 |
| 镜像脏页成员、`kMaxMirrorIncrementalRuns=32`、`CopyTextureMirror(forceFull)`/`NoteGpuWrites`/`InvalidateTextureMirror`/`buildMirrorCopyRuns`/`updateMirrorIncremental` | `ps2xRuntime\src\lib\gs\dx11\gs_dx11_vram.h` / `.cpp` | h: L40,L55–69,L130–143,L163–187；cpp: L128–157,L298–411 |
| 后端下发开关；排空/FlushPending 镜像门控；`NoteGpuWrites` 取代旧 orWith | `ps2xRuntime\src\lib\gs\dx11\gs_dx11_backend.cpp` | L329,L888,L1198–1225,L1289–1290,L1357 |

**编译**：`round6_build_ps2EntryRunner_q4.log`，EXIT=0，**36.09s**；计时 `round6_rebuild_timing_q4.txt`；无新增 error/warning C。

### 7.2 Q5：CPU 回退脏行簿记（双增量）（已落地，开关默认关）

**回执**：`reply_05_05r.md`（`result_05_05r.txt`）。

**审查结论与偏差**
- HEAD 早一轮已引入 `m_dirtyPresent`；补丁扩展为活后端 `m_liveDirtyDelta` + 捕获帧 `m_capturedDirtyDelta` 双增量：写侧在 SubmitNow/WriteVram/UploadImage/LocalToLocal/ClearFramebuffer 按行区间记脏（SubmitNow 加 NaN 顶点回退 scissor 整段）；读侧 `PresentFromLocalMemory` 经 `BeginPresentSlot/Commit/Abort` 行级复用解码槽，未脏行沿用上一帧 RGBA；默认关时走原全帧解码零改动。
- 偏差 1：保留 HEAD `fbp<<5` 页投影口径（回执称 dbp 已是块单位，`RecordFrameRows` 内部 `>>5` 仍要求 fbp<<5 约定）。
- 偏差 2：upload/transfer 内循环 `recordDirty=false`，避免逐像素重复记账。
- `gs_cpu_dirty_present.h` 整文件替换为回执版（新增 GSDirtyDelta、ApplyDirtyDelta、UnionShiftedFrom、双 CRT 拦截、清位原子化、非对齐 fbp +1 页投影修正）。

**落点（file:line）**
| 项 | 文件 | 位置 |
| :-- | :-- | :-- |
| 前向声明、`PresentFromLocalMemory`/`CopyFrameToHostRgba`/`BindSnapshotMemoryView`/`SnapshotVramAndTakeDirtyNow` 签名、双 delta 成员与开关 | `ps2xRuntime\include\runtime\gs\gs_cpu_backend.h` | L21,L116,L312–330,L435–439 |
| GSDirtyDelta / ApplyDirtyDelta / UnionShiftedFrom / RecordFrameRows / MergeFrom | `ps2xRuntime\src\lib\gs\gs_cpu_dirty_present.h` | L75,L140,L228,L263,L344,L438 |
| 环境解析+双 delta 绑定；写侧记账；捕获/快照抽取；`recordDirty` 形参 | `ps2xRuntime\src\lib\gs\gs_cpu_backend.cpp` | L1910–1927,L1943–1975,L2146–2157,L2184–2224,L3979–3980 |

**编译**：首轮 `round6_build_ps2EntryRunner_q5.log` EXIT=1（21.26s，`GSDirtyScanlineMask` 缺前向声明）；补声明后 `round6_build_ps2EntryRunner_q5b.log` EXIT=0，**43.66s**；计时 `round6_rebuild_timing_q5b.txt`。

### 7.3 Q6：V2 batcher + 独立 shader 族（子系统落地，开关默认关；绘制路径未自检）

**回执**：`reply_06_06r.md`（prefix `reply_06.md`/`reply_06_neon_partial.md`）。

**审查结论与偏差（对照 HEAD 源码逐处核验，非盲抄）**
1. 回执 `device.FeatureLevel()` 在 HEAD 无此方法 → 改 `device.Caps().featureLevel`。
2. 回执枚举 `GS_PRIM_TRIANGLESTRIP/TRIANGLEFAN`，HEAD 名为 `GS_PRIM_TRISTRIP/TRIFAN`，已对齐。
3. 回执 `ParseUintEnv` HEAD 不存在 → 用既有 `ParseUintClampedEnv`（1..1024）。
4. 回执 `useBatcherV2Swizzle` 默认 1；按本轮“默认关”约束下调为 0（V2 子系统整体由 `useBatcherV2=false` 门控，子开关不影响 HEAD 路径）。
5. batcher.h/.cpp 尾部 markdown 反引号围栏泄漏，已去除。
6. `InitializeV2` 未重置主 shader（回执 `Shutdown()` 会清掉主 vs/ps/layout，改为只重置 V2 成员）。
7. **未实测**：V2 HLSL 仅在运行时 `D3DCompileFromFile`；自检未开 `PS2X_DX11_BATCHER_V2`，V2 三条绘制路径（独立三角 VB / Sprite 静态 IB / UAV 实例化）未在真机对照中验证。

**落点（file:line）**
| 项 | 文件 | 位置 |
| :-- | :-- | :-- |
| V2 顶点/实例常量/着色器（vsV2Main/psV2Main/vsV2InstMain/psV2InstMain） | `ps2xRuntime\src\lib\gs\dx11\shaders\gs_v2_common.hlsl`、`gs_v2_vs.hlsl`、`gs_v2_ps.hlsl` | 新文件 |
| batcher 状态键合批、跨 CLUT/epoch/bbox 冲突拆批、三条绘制路径上传 | `ps2xRuntime\src\lib\gs\dx11\gs_dx11_batcher.h` / `.cpp` | 新文件 |
| 配置 5 字段（主闸/IB/实例化/swizzle/最大图元） | `gs_dx11_config.h` / `gs_dx11_config.cpp` | h: L105–109；cpp: L161–165 |
| V2 shader ComPtr/访问器/`InitializeV2`/`CompileShaderFile` | `gs_dx11_shaders.h` / `.cpp` | h: L33,L42–48,L72–78；cpp: InitializeV2/CompileShaderFile 追加段 |
| batcherV2_ 挂载、`IsBatcherV2Active`、`FlushBatcherV2Locked`、Submit/FlushPending/Reset/OnDeviceLost/析构接线 | `gs_dx11_backend.h` / `.cpp` | h: L25,L91–93,L104–105；cpp: L291,L337–341,L397,L542–558,L1178–1180,L1330–1454,L1466 |
| CMake 源文件登记 + V2 hlsl 拷贝列表 | `ps2xRuntime\CMakeLists.txt` | DX11 块 |

**编译**：首轮 `round6_build_ps2EntryRunner_q6.log` EXIT=1（78.96s，围栏 + 枚举名）；修后 `round6_build_ps2EntryRunner_q6b.log` EXIT=0，**14.71s**；计时 `round6_rebuild_timing_q6b.txt`。

### 7.4 Q7：AVX2 独立编译单元 + 函数指针分派（D8 落地；D9 present helper 未落地）

**回执**：`reply_07_07r2.md`（捆绑 D8 AVX2 内核 TU + D9 present 上传 helper；`result_07_07r2.txt`）。

**审查结论与偏差**
- 落地范围（D8）：新增独立 `/arch:AVX2`（MSVC）/ `-mavx2`（GCC）TU `gs_cpu_opt_avx2.cpp`；基线 TU 只持函数指针；`LoadCpuOptConfigFromEnvOnce` + CPUID/XCR0 探针 + 双开关三重门控；CMake 按文件属性分派，不全局开 AVX2。
- 偏差 1：回执用 `PS2X_IS_VITA/PS2X_IS_ANDROID` 判定，HEAD 无该变量；改 `CMAKE_SYSTEM_PROCESSOR` 匹配 x86（AMD64/amd64/x86_64/…）。
- 偏差 2：保留 HEAD 既有 inline `FillCt32Span32`（旧路径），新增标量 `FillCt32Span32Scalar`/`BlendLinearRgba8Span32Scalar`、fn 别名、`GSCpuAvx2KernelTable`、`ResolveCpuAvx2KernelTable`。
- 偏差 3：`clearRows` 快路径与 Present 混合 span 未接线（非对齐块 + 逐像素 factor 耦合，避免改正确性关键路径）；指针默认绑标量回退。
- **未落地（D9）**：回执捆绑的 present 上传 helper（`gs_present_upload_helper.h` + `ps2_runtime.cpp` `UploadFrame` 替换）属上层 UI 运行时路径，需独立 C1–C7 回归矩阵，本轮不硬塞，留待下轮。

**落点（file:line）**
| 项 | 文件 | 位置 |
| :-- | :-- | :-- |
| AVX2 填充/线性混合内核（intrinsic 受 `PS2X_COMPILED_WITH_AVX2` 与 `__AVX2__` 双守卫，尾部标量回退） | `ps2xRuntime\src\lib\gs\gs_cpu_opt_avx2.cpp` | 新文件 |
| 配置主闸/内核闸、fn 别名、标量实现、分派表、探针解析 | `ps2xRuntime\src\lib\gs\gs_cpu_opt_helpers.h` | L109–110,L116–117,L160–164,L198–211 |
| 函数指针成员 | `ps2xRuntime\include\runtime\gs\gs_cpu_backend.h` | L445–449 |
| 一次性解析 env、绑定分派表、`m_cpuAvx2=usingAvx2` | `ps2xRuntime\src\lib\gs\gs_cpu_backend.cpp` | L1877–1881 |
| CMake 源文件 + per-file AVX2 属性（`SKIP_UNITY_BUILD_INCLUSION`，`PS2X_HAS_AVX2_TU=1`） | `ps2xRuntime\CMakeLists.txt` | ps2_runtime 块后 |

**编译**：`round6_build_ps2EntryRunner_q7.log` EXIT=0，**325.10s**；计时 `round6_rebuild_timing_q7.txt`。耗时偏高原因：`helpers.h` 头变更触发多个 CPU 后端 TU 重编（见第九节实测）。

### 7.5 本轮自检真实数字（round6b）

**dx11_compare 对照**（harness 已按新 `ps2_runtime.lib` 重编）：

| 用例 | 开关 | diff | cpuOnly | dxOnly | colorDiff/bothDiffColor | bothSame | 结论 |
| :-- | :-- | --: | --: | --: | --: | --: | :-- |
| A_Solid | 0（默认） | 253 | 253 | 0 | 0 | 547 | 与 round6 基线一致（DIFF） |
| A_Solid | 1（EDGE_COVERAGE=1） | 0 | 0 | 0 | 0 | 800 | PASS ✔ |
| B_Textured_CT32 | 0 | 800 | 253 | 0 | 547 | 0 | 与基线一致（DIFF，D2 残留） |
| B_Textured_CT32 | 1 | 800 | 0 | 0 | 800 | 0 | DIFF（边覆盖补齐，颜色残留属 D2） |
| G_Solid_CT16 | 0 | 1126 | 0 | 0 | 1126 | 64410 | DIFF（swizzle 开关默认关） |
| H_Solid_CT16S | 0 | 1168 | 795 | 373 | 0 | 5 | DIFF（swizzle 开关默认关） |
| I_Z32_WriteTest | 0 | 0 | 0 | 0 | 0 | 800 | fallback CPU，zDiff=0 PASS |
| C_T8/D_ABE/E_xy/F_ZWrite | 0 与 1 | 0 | 0 | 0 | 0 | 800/1600 | PASS ✔ |

**既有 8 项回归**（全部 EXIT=0）：

| 自检 | 可执行 | 结果 | 日志 |
| :-- | :-- | :-- | :-- |
| dx11 | `dx11_selfcheck.exe` | device OK（HARDWARE FL 0xb100），VS/PS COMPILED | `round6b_selfcheck_dx11.txt` |
| gl3 | `gl_selfcheck3.exe` | STATUS PASS | `round6b_selfcheck_gl3.txt` |
| gl1 | `gl_selfcheck2.exe` | GL ready HD4400 4.3.0（与 round6 输出逐字节一致） | `round6b_selfcheck_gl1.txt` |
| hw | `gl_selfcheck_hw.exe` | STATUS PASS | `round6b_selfcheck_hw.txt` |
| pages | `gs_pages_selfcheck.exe` | STATUS PASS | `round6b_selfcheck_pages.txt` |
| vu1 | `vu1_guards_selfcheck.exe` | PASS failures=0 | `round6b_selfcheck_vu1.txt` |
| compare(GL) | `gs_compare_selfcheck.exe` | STATUS PASS | `round6b_selfcheck_compare.txt` |
| cpu_present | `cpu_present_selfcheck.exe` | pixel_match=PASS，2.608ms/frame，复用解码 7.6% | `round6b_selfcheck_cpu_present.txt` |

- 日志目录：`dx11_work\03_impl\`；同名 `_stderr.txt`。GL 上下文 stderr 与 round5/round6 同口径（compare 1276B、gl3/hw 319B）；其余 0 字节。

---

## 八、本轮增量重编耗时实测（“重新编译慢”观测，续批）

| 环节 | 命令/口径 | 并行 | 结果 | 耗时 |
| :-- | :-- | :-- | :-- | --: |
| Q4 运行时增量 | `cmake --build baseline_build --target ps2EntryRunner -- /m:4` | MSBuild /m:4 | EXIT=0 | **36.09s** |
| Q5 首轮（前向声明缺失） | 同上 | /m:4 | EXIT=1 | 21.26s |
| Q5 重试 | 同上 | /m:4 | EXIT=0 | **43.66s** |
| Q6 首轮（围栏 + 枚举名） | 同上 | /m:4 | EXIT=1 | 78.96s |
| Q6 重试 | 同上 | /m:4 | EXIT=0 | **14.71s** |
| Q7 运行时增量（helpers.h 头变更） | 同上 | /m:4 | EXIT=0 | **325.10s** |

- **只构建目标**：运行时只编 `ps2EntryRunner`（连带 `ps2_runtime.lib`），未编 recomp/analyzer/test/studio；smoke 自检按单 exe 重编（9 个 harness 全部 EXIT=0）。
- **并行**：VS 路径 MSBuild `/m:4`；未用 Ninja。
- **sccache 观测**：baseline 缓存 `CMAKE_CXX_COMPILER_LAUNCHER` 指向 sccache，但 VS 生成器不把 launcher 写进 `.vcxproj`（与 round5/round6 结论一致），本轮增量实际由 MSBuild 调度 `cl.exe`，sccache 未拦截；命中率未采样。
- **Q7 325s 归因**：`gs_cpu_opt_helpers.h` 被 `gs_cpu_backend.cpp` 包含，头文件改动使该 TU 及其依赖链重编；MSVC 下未开 Unity 的单头变更会放大重编面。后续若需高频迭代 CPU 后端，建议先在 `ninja_build`（Q3 脚本）下测 sccache T0–T3 与 Unity/DisableSccache 口径。
- 计时文件：`round6_rebuild_timing_q4.txt`、`q5.txt`、`q5b.txt`、`q6b.txt`、`q7.txt`。

---

## 九、未完成 / 未达标项（如实列出）

1. **R6-D2 纹理解码槽位未接通**：B_Textured_CT32 在 `TEX_MIRROR_LAYOUT=1` 下仍 colorDiff=800（dx=0xFF000000）。缺 R8G8B8A8 Texture2D 槽位/尺寸切换/flush 时机接线；回执未给全，本轮不硬塞。下轮按第三节遗留建议落地。
2. **I_Z32_WriteTest 未走 DX 深度写**：B1 准入门控（zmask=false 或 ztst!=1 回退 CPU），zDiff=0 但 `accepted=0 fallback=1`；Z32 swizzle 主机读回口径已落地，DX 侧深度写入路径未在自检中验证。
3. **Q3 冷 Ninja 构建未实测**：`dev_build_ninja.ps1` 已落盘并解析通过；cold configure + 首编 + sccache T0–T3 命中率采样留待下轮。
4. **Q6 V2 batcher 绘制路径未自检**：子系统默认关；三条绘制路径（独立三角 VB / Sprite 静态 IB / UAV 实例化）尚未在真机对照中跑 A_Solid/B_CT32；V2 HLSL 运行时编译结果未观测。
5. **Q7 D9 present 上传 helper 未落地**：`reply_07_07r2.md` 捆绑的上层 UI 运行时 `UploadFrame` 替换 + `gs_present_upload_helper.h` 未接入；需独立 C1–C7 回归矩阵，留待下轮。
6. **Q8–Q13 续批审查与合入**：本轮已逐题审查，落地 Q10 安全子集 + Q9 独立桩文件子集，Q8/Q11/Q12/Q13 暂未合入（原因与落点见第十一节）。回执 `result` 均 ok / bodyIncomplete=False / trunc=False；`reply_11.md`/`reply_12.md`/`reply_12_neon_partial.md`/`reply_13` 同题旧版/截断版以 `_11r`/`_12r` 续问完整版为准。
7. **观察项（未改）**：`ReleaseMode.cmake` MSVC 分支固定 `/GL`+`/LTCG`，LTO 开关只控 IPO；Ninja 迭代口径下需复核是否拖慢单 TU 重编/链接。

## 十、产物与日志索引（绝对路径）

- 报告：`C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round6_impl_report.md`
- 运行时构建日志：`...\03_impl\round6_build_ps2EntryRunner.log`、`...\round6_build_ps2EntryRunner_q2.log`、`...\round6_build_ps2EntryRunner_q4.log`、`...\round6_build_ps2EntryRunner_q5.log`、`...\round6_build_ps2EntryRunner_q5b.log`、`...\round6_build_ps2EntryRunner_q6.log`、`...\round6_build_ps2EntryRunner_q6b.log`、`...\round6_build_ps2EntryRunner_q7.log`
- 计时：`...\03_impl\round6_rebuild_timing.txt`、`...\round6_rebuild_timing_q2.txt`、`...\round6_rebuild_timing_q4.txt`、`...\round6_rebuild_timing_q5.txt`、`...\round6_rebuild_timing_q5b.txt`、`...\round6_rebuild_timing_q6b.txt`、`...\round6_rebuild_timing_q7.txt`
- dx11_compare 自检：`...\03_impl\round6_selfcheck_dx11_compare_off.txt`、`...\round6_selfcheck_dx11_compare_on.txt`、`...\round6_selfcheck_dx11_compare_q2_*.txt`；续批 `...\round6b_selfcheck_dx11_compare_off.txt`、`...\round6b_selfcheck_dx11_compare_on.txt`（同名 `_stderr.txt`）
- 回归自检：`...\03_impl\round6_selfcheck_{dx11,gl3,gl1,hw,pages,vu1,compare,cpu_present}.txt`；续批 `...\round6b_selfcheck_{dx11,gl3,gl1,hw,pages,vu1,compare,cpu_present}.txt`
- Q3 脚本：`...\03_impl\dev_build_ninja.ps1`

---

## 十一、Round6 续批（Q8–Q13）审查与合入记录

### 11.1 范围与口径

- 对照 HEAD 源码与上一批已合入改动逐题审查；遵循"新路径默认关开关、关时与现状等价、保留 CPU 回退、禁止按游戏名/特定地址/图元/纹理尺寸特化"。
- 改动面大、缺自检覆盖或涉及调度/位级精确红线的题，只落地"独立新文件 / 独立开关 / 不影响既有路径"的最小安全子集；落不全的部分在本节如实登记，不硬塞、不覆盖既有功能。
- 未删除任何已有文件/代码/日志/构建产物；未 clean、未 git commit/reset/checkout；只编 `ps2EntryRunner`（连带 `ps2_runtime.lib`）。

### 11.2 Q10（DX11 环形加固 + HW_RT Resolve 围栏同步）— 已落地安全子集

**审查结论**：回执 `reply_10.md`（result ok/closed/complete，正文以 `WebChannel…COMPLETED` 收尾，结尾完整）。抽取件 API 与 HEAD 兼容（`Alloc/UnmapSlice/EnsureCreated/EndFrame/Shutdown` 签名不变），新增统计字段与诊断为纯增量；默认 `enableRingReuse=false`，未复用时每次 `DISCARD`，与 HEAD 保守口径一致。

**已合入落点（file:line）**：

| 项 | 落点 | 说明 |
|---|---|---|
| 环形缓冲头/实现加固 | `ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h`、`gs_dx11_ring.cpp`（整文件替换为抽取加固版） | 新增 `kDefaultBigRingBytes/kMin/kMax/kPrimBytes`、`ElementStride()/Alignment()/ClampBigRingBytes()/IsDeviceRemovedHr()`；stats 增 `noOverwriteCount/discardFallbackCount`；64 位回绕防溢出；StructuredBuffer 步长整除门；设备丢失粘性 `MarkLost` 上报；CB 64KiB / 其余 64MiB 上限钳位；NO_OVERWRITE 失败非设备丢失时单次降级 DISCARD 重试。 |
| HW_RT Resolve 管理器（新文件） | `ps2xRuntime/src/lib/gs/dx11/gs_dx11_hwrt_resolve.h`、`gs_dx11_hwrt_resolve.cpp` | 自包含双 EVENT 槽（`kSlotCount=2`）脏矩形/脏页/在途槽管理；`ResolveSync/ResolveAsync` 写回 hostVram；`Initialize/Shutdown/SetActiveTarget/InvalidateActiveTarget/NoteHwRtDraw/HasInFlight/HasDirtyOrInFlight/Stats`。 |
| 在途 UAV 槽剔页 | `gs_dx11_vram.h:84`、`gs_dx11_vram.cpp:229` `DiscardInFlightPages()` | 从在途异步回读槽剔除已被 HW_RT resolve 写回 hostVram_ 的页，防旧槽倒灌覆盖。 |
| 配置项 | `gs_dx11_config.h:92` `resolveTrace`；`gs_dx11_config.cpp:152` env 读取 | `PS2X_DX11_RESOLVE_TRACE`（默认 0，诊断跟踪）；Resolve 同步纪律本身不设关。 |
| 构建登记 | `CMakeLists.txt:438` `gs_dx11_hwrt_resolve.cpp` | 随 kernel/gs 目标 GLOB 与显式清单纳入编译。 |
| 后端装配（休眠） | `include/runtime/gs/dx11/gs_dx11_backend.h:108` 成员；`gs_dx11_backend.cpp:334-335` 初始化 | 仅在 `enableHwRt` 显式开启时 `make_unique` + `Initialize`；Present 路径追加 resolver `HasDirtyOrInFlight()` 判定分支（默认未装配，路径不变）。 |
| 环形映射泄漏修复 | `gs_dx11_backend.cpp` `BindAndDrawBatch` | 索引纹理/CLUT SRV 就绪校验移到 ring `Alloc` 之前，避免失败提前 return 锁死 `mapped_`；`MaybeLogStats` 补 ring 诊断计数（wrap/disc/noOw/fb/fail）。 |

**开关与默认值**：
- `enableHwRt`（env `PS2X_GS_DX11_HW_RT`，HEAD 既有，默认 **false**）：HW_RT resolver 装配总闸；默认关不装配、行为不变。
- `resolveTrace`（env `PS2X_DX11_RESOLVE_TRACE`，默认 **false**）：诊断跟踪开关。
- `enableRingReuse`（HEAD 既有，默认 **false**）：未改动；关时沿用每次 DISCARD 旧行为。
- 未按游戏名/特定地址/图元序列/纹理尺寸做任何特化。

**编译**：`round6_build_ps2EntryRunner_q10.log`，EXIT=0，**74.35s**（`round6_rebuild_timing_q10.txt`）。链接期 LNK4006/LNK4088 为 HEAD 既有 raylib/FORCE 警告，非本轮新增。

**自检（本轮）**：8 项回归全部 EXIT=0 PASS；dx11_compare 开关 0/1 对照见 11.8，与 round6b 基线一致，无新增偏差。

**本轮未合入（Q10 遗留）**：
- `ActivateHwTarget / TransitionHwRtToUav / PullAllGpuToHost` 完整函数体与 `SetActiveTarget/NoteHwRtDraw` 调用点：HEAD 当前为 UAV 光栅后端，无 RTV/DSV HW_RT 纹理池与绑定路径，抽取补丁的 FBP 切换/UAV 回退纪律缺少可绑定的目标表面；本轮未接线，resolver 默认保持干净/休眠。
- 回执 backend 六触发点（`q06–q11`）的 FBP 切换 `PushGpu`、UAV 回退解绑 RTV/DSV 等闭环，需待 HW_RT RTV/DSV 表面池落地后再并入。

### 11.3 Q9（光盘/ISO 读取层 + 启动桩表/探针）— 已落地独立桩文件子集

**审查结论**：回执 `reply_09.md`（result ok/closed/complete，82361B）。抽取新文件为自包含只读 ISO9660 层 + 配置桩注册表 + 运行期探针；默认未挂载/未开启探针时零行为变化。

**已合入落点（`ps2xRuntime/src/lib/Kernel/Stubs/`）**：
- `iso_disc.h` / `iso_disc.cpp`：最小只读 ISO9660 光盘读取层（`IsoDisc::instance()`、`mount/unmount/tryAutoMountFromEnv/searchFile/readSectors/isValidLbn/fillToc`）。
- `config_stub_registry.h` / `.cpp`：配置桩表 TOML 子集解析 + 内置符号解析 + 运行期函数表回调注册。
- `runtime_probes.h` / `.cpp`：查表命中/未命中、CD 命令与扇区读探针（默认关）。
- 编译修复：`config_stub_registry.cpp` 补 `#include "ps2_runtime.h"`（`R5900Context` 在 `ps2_stubs.h` 仅前向声明，解引用 `ctx->pc/ctx->r[2]` 需完整类型）。

**开关与默认值**：
- ISO 自动挂载 `PS2X_ISO_PATH`：未设置时 `tryAutoMountFromEnv()` 直接返回未挂载，不参与查找。
- 探针 `PS2X_STUB_PROBE` / `PS2X_CD_PROBE`：默认 **false**。
- 桩注册表 `PS2X_STUB_CONFIG`（别名 `PS2X_VM_CONFIG_PATH`）：未设置则 `configProvided=false`，不写入函数表。
- 注册表 `resolveBuiltinStub` 解析的内置桩符号来自 HEAD `CD.h` 全集；未覆盖任何既有静态重编译函数（`overrideExisting=false` 默认）。

**编译**：首轮 `round6_build_ps2EntryRunner_q9.log` EXIT=1（registry 前向声明类型问题，59.33s）；补 `ps2_runtime.h` 后 `round6_build_ps2EntryRunner_q9b.log` EXIT=0，**13.71s**（`round6_rebuild_timing_q9b.txt`）。

**本轮未合入（Q9 遗留）**：
- `CD.cpp` 落点（`q01–q04`）：`sceCdSearchFile`/统一扇区读入口 IsoDisc 挂载回退、异步 CD 状态与 `sceCdCallback` 派发（`PS2X_CD_ASYNC_MODE`/`PS2X_CD_INVOKE_CB`，默认关）；本轮未改 `CD.cpp`，避免在无真机出帧/读盘自检覆盖下动内核启动路径。
- `ps2_runtime.cpp` 启动期注册表/探针挂接（`q05`）未接入。
- `tests/iso_stub_smoke_test.cpp` 未拷贝（baseline 只编 `ps2EntryRunner`，测试目标不纳入）。

### 11.4 Q8（GLHW ABE 混合映射 + 双源 Shader 降级守卫）— 审查后暂未合入

**审查结论**：回执 `reply_08_08r.md`（20211B 完整；`reply_08.md` 为截断大稿）。26 个补丁横跨 `gs_gl_config.h/.cpp`、GL 状态追踪器、后端与一份 `.glsl`；主题为 13 组 GPU ABE 映射 + `fix>0x80` 严格回退，以及双源混合（`GL_SRC1_ALPHA`）与单源错配时的 Shader 编译失败降级守卫（防黑屏 / `GL_INVALID_OPERATION`）。

**未合入原因**：
- 属 GL 后端多段协同改动（状态追踪器双向状态、FBO 深度/纹理增量/隐藏 RC 等段 a–d 在 HEAD 已部分落地，段 e ABE 双源为新增），补丁面与 GLSL 绑定；现有 gl 自检（gl3/gl1/hw/compare）为 CPU 权威对照，无 ABE 双源像素级验收门。
- 双源混合错配在 HD4400 上易触发驱动静默/报错，未真机对照前不并入既有路径。
- 下轮建议：先补 ABE/双源专项自检（含 `GL_SRC1_ALPHA` 编译回退判定），再按段 e 单独接线；新开关 `enableGpuAbe/enableDualSourceBlend/forceCpuAbe`（env `PS2X_GL_GPU_ABE`/`PS2X_GL_DUAL_SRC_BLEND`/`PS2X_GL_ABE_FORCE_CPU`，默认关）预留口径见抽取 `gs_gl_config.h`。

### 11.5 Q11（VU1 O1/O2/O4 快速路径）— 审查后暂未合入

**审查结论**：回执 `reply_11_11r.md`（77016B 完整）。抽取头 `ps2_vu1.h` 为 HEAD 超集：O1 懒解码缓存 epoch 戳、O2 活跃位掩码、O5 解码缓存/XGKICK 缓冲后置、O4 SSE2 快速 FMAC 规范化等；`q01–q06` 为 `ps2_vu1_core.cpp` 函数级完整替换（含 24.7KB 与 13.5KB 两段），`q07/q08` 为 recomp 侧 `vu_translator.cpp` 正确性修复。

**未合入原因**：
- VU 解释器为位级精确路径，红线：FMAC sticky/红旗、CLIP 24-bit 移位历史、延迟槽、HI/LO/MULT1 语义不得被快路径近似破坏。HEAD `ps2_vu1_core.cpp` 经 grep **未引用** `GetVu1OptConfigOnce/m_flagActiveMask/tryNormalizeFmacFastSse/commitReadyPipelinesFast` 等新符号，即新快路径尚未部分落地；此时逐段补头 + 补函数体易在无 VU 数值对照自检下破坏精确基线。
- 经验盘点已记：AVX2/VU1 0% 收益、PGO -9% 等为历史否决项；本轮 SSE2 快路径亦需先在 `vu1_guards` 之外补 FMAC/sticky/CLIP 数值回归。
- 开关预留口径：`PS2X_VU1_OPT_SCHED`（O1+O2+O3 调度）、`PS2X_VU1_FAST_FMAC`（O4 快速 FMAC，Inf/NaN 回退精确路径），默认均 **false**；强制回退重放校验时压制近似 Fast FMAC。

### 11.6 Q12（EE 调度粒度 + 翻译器 miss/重翻译判定）— 审查后暂未合入

**审查结论**：回执 `reply_12_12r.md`（27207B）。`q01–q03` 为 `EeScheduler.cpp` 函数级补丁（2.5KB / 12KB / 5.7KB）+ `ee_scheduler.h`；主题为 `PS2_EE_FAST_SCHED` 快路径（检查点步长、延迟快照、无锁事件判定、定时器 deferred flush）。另有 5 个 recomp 翻译器 FILE（special/mmi/fpu/cop0/function_table_emitter）。

**风险提示（如实记录）**：`result_12_12r.txt` 中 `model=False`，响应模型可能非 Neon；落地前需逐函数与 HEAD 语义复核，不能直接按抽取件整段替换。

**未合入原因**：
- EeScheduler 负责定时器中断、事件投递、线程调度，属调度正确性红线；HEAD `ee_scheduler.h` 与 `EeScheduler.cpp` 均无 `m_perfConfig/m_snapshotDirty/m_deferredTimerCycles/hasPendingEventFast/flushPendingTimers` 等成员与方法，属头 + cpp 协同重构；无独立 EE 调度自检覆盖。
- recomp 翻译器 FILE 属离线 AOT 工具链，不编入 `ps2EntryRunner` baseline，本轮不参与编译验证。
- 开关预留口径：`PS2_EE_FAST_SCHED`（默认 0）、`PS2_EE_CHECKPOINT_STRIDE`（1..16，仅 fastSched 生效）。

### 11.7 Q13（架构 recomp 演进裁决与快路径补丁）— 审查后暂未合入

**审查结论**：回执 `reply_13.md`（29990B 完整）。两份新头：`include/runtime/recomp_native_abi.h`（阶段 0–5 原生状态/分发返回码/函数表条目 ABI，默认全关）、`ps2xRecomp/include/ps2recomp/recomp_pipeline_config.h`（`RecompTranslatorConfig` 分级与 env 读取）；`q01/q02` 为 recomp 侧 `instruction_translator.cpp`/`code_generator.cpp` 的 FAST_WRITE 去无条件 trace、未实现指令软回退解释器。

**未合入原因**：
- 两份头当前无任何运行时代码包含；recomp 侧 .cpp 补丁在离线工具链内，不编入 baseline 运行时。
- 运行时 ABI 头引用 `R5900Context/PS2Runtime` 等类型，未纳入编译验证前不落地，避免遗留未编译的休眠定义。
- 开关预留口径：`PS2X_EMIT_DISABLE_TRACE`、`PS2X_EMIT_FALLBACK_UNHANDLED`、`PS2X_RECOMP_EMIT_TIER`、`PS2X_RECOMP_PROFILE/CLOSED_LOOP/NATIVE_STATE/FAST_DISPATCH/NATIVE_VU/FAST_VU/SAFEPOINTS/SHADOW_DIFF` 等，默认均 **false**。

### 11.8 本轮编译与自检汇总

**增量编译**（只编 `ps2EntryRunner`，不 clean、不 clean）：

| 批次 | 目标 | 并行 | EXIT | 耗时 | 日志/计时 |
|---|---|---|---|---|---|
| Q10 环形+resolver+后端 | ps2EntryRunner | /m:4 | 0 | **74.35s** | `round6_build_ps2EntryRunner_q10.log` / `round6_rebuild_timing_q10.txt` |
| Q9 首轮（registry 类型问题） | ps2EntryRunner | /m:4 | 1 | 59.33s | `round6_build_ps2EntryRunner_q9.log` / `round6_rebuild_timing_q9.txt` |
| Q9 补 `ps2_runtime.h` 后 | ps2EntryRunner | /m:4 | 0 | **13.71s** | `round6_build_ps2EntryRunner_q9b.log` / `round6_rebuild_timing_q9b.txt` |

**8 项既有回归**（harness 已按新 `ps2_runtime.lib` 重链，9 个 EXE 全部 EXIT=0）：

| 自检 | 结果 | 关键数字 |
|---|---|---|
| gl3（`gl_selfcheck3`） | PASS | CASE1–5 全 PASS（PBO/混合/非零基/Strip/Sprite） |
| hw（`gl_selfcheck_hw`） | PASS | CASE1/CASE2 PASS |
| pages（`gs_pages_selfcheck`） | PASS | 漏标=0，precisePages=23426，extraPages=8113 |
| vu1（`vu1_guards_selfcheck`） | PASS | failures=0 |
| compare（`gs_compare_selfcheck`） | PASS | A/B/D diff=0/65536；C_ABE fallback=1 回退 CPU 后 diff=0 |
| cpu_present（`cpu_present_selfcheck`） | PASS | 整帧 Present 2.715ms/帧，pixel_match=PASS |
| gl1（`gl_selfcheck2`） | EXIT=0 | GL 后端 ready（HD4400 4.3.0） |
| dx11（`dx11_selfcheck`） | EXIT=0 | 设备 OK，VS/PS shader COMPILED |

**dx11_compare 开关 0/1 对照**（`PS2X_DX11_EDGE_COVERAGE`；OFF/ON 两次 EXIT=4 为 STATUS=DIFF 业务返回码，与 round6b 一致，非构建/崩溃错误）：

| 用例 | OFF（基线） | ON（基线） | 本轮 OFF | 本轮 ON |
|---|---|---|---|---|
| A_Solid | diff=253（edgeDiff=253, colorDiff=0） | diff=0 PASS | diff=253（edgeDiff=253, colorDiff=0） | **diff=0 PASS** |
| B_CT32 | diff=800 colorDiff=547 | diff=800 colorDiff=800 | diff=800 colorDiff=547 | diff=800 colorDiff=800 |
| G_CT16 | diff=1126 colorDiff=1126 | diff=1154 | diff=1126 colorDiff=1126 | diff=1154 colorDiff=1154 |
| H_CT16S | diff=1168 edgeDiff=1168 | diff=1198 | diff=1168 edgeDiff=1168 | diff=1198 edgeDiff=1198 |
| I_Z32 | zDiff=0 PASS | zDiff=0 PASS | zDiff=0 PASS | zDiff=0 PASS |

- 与 round6b 基线逐项一致：OFF 未引入新偏差；ON 下 A_Solid 仍为 0 PASS，B/G/H 残留与既有未决项（R6-D2 CT32 槽位、G/H CT16 解码口径）一致，未被本轮改动放大。
- 自检日志：`round6b_q10_selfcheck_{dx11,gl3,gl1,hw,pages,vu1,compare,cpu_present}.txt`（同名 `_stderr.txt`）；dx11_compare `round6b_q10_selfcheck_dx11_compare_{off,on}.txt`。

### 11.9 本轮未解决项（续九节遗留）

1. **Q10 HW_RT RTV/DSV 闭环未接线**：resolver 已落但休眠；`ActivateHwTarget/TransitionHwRtToUav/PullAllGpuToHost` 与 FBP 切换/UAV 回退触发点待 HW_RT 表面池落地后并入。
2. **Q9 CD.cpp / ps2_runtime 启动挂接未接入**：ISO 挂载回退、异步 CD 回调派发、桩注册表/探针启动期装配均未落地；`tests/iso_stub_smoke_test.cpp` 未纳入构建。
3. **Q8 GL ABE 双源路径待专项自检后再接线**；现有 gl 自检为 CPU 对照，无双源混合像素门。
4. **Q11 VU1 快路径待 FMAC/sticky/CLIP 数值回归后落地**；头文件与 `core.cpp` 函数体需协同补入。
5. **Q12 EeScheduler 快路径与翻译器改写待复核**（含 `model=False` 来源风险）；定时器/事件/线程调度红线需独立自检覆盖。
6. **Q13 recomp 演进 ABI/配置头与离线工具链补丁未落地**；运行时无消费方，待阶段闭环启动时再并入。
7. 沿用九节既有残留：R6-D2 CT32 解码槽位、I_Z32 DX 深度写、Q3 Ninja 冷构建实测、Q6 V2 三条绘制路径对照、Q7 D9 present helper、`ReleaseMode.cmake` `/GL`+`/LTCG` 迭代口径。

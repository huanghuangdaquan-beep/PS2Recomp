# round5-fix 送审修复报告（round7 verdict 回执）

- 分支：`feat/dx11-gs-backend`
- 上一提交：`d582a97672c7e564e924aad9bc36d66cef8303ff`（round5 impl）
- 送审裁决：`dx11_work/03_impl/agx_review/round7_verdict.md`（4 P0 + 4 P1）
- 本轮性质：按 verdict 逐条修 R7-1/2/3/4/5/6/7/8；四配置增量编译（复用 baseline_build，未 clean-first）；全量自检；新报告。**未翻任何默认开关**：`PS2X_DX11_ASYNC_PULL=0`、`PS2X_DX11_CLUT_SAMPLE=0`、`PS2X_DX11_CLUT_CSM2=0`、`PS2X_CPU_DIRTY_PRESENT=0`。诊断变体仅一次性跑测，未写入默认。
- 约束：未删除既有文件/代码/产物；旧路径保留开关；本文件为新文件，未覆盖 `round5_impl_report.md` 与 `round5_impl_selfcheck_*.txt`。自检日志统一新前缀 `round5_fix_selfcheck_*`。

## 一、逐项修复状态总览

| 裁决 | 级别 | 主题 | 状态 | 落地位置（文件:行） |
|------|------|------|------|------------------------|
| R7-1 | P0 | Present 无条件清 `gpuWroteSinceSync_`，后续 Sync 跳过排干在途槽/离屏脏页 | **已修** | `gs_dx11_backend.cpp:681-692`（Sync 排干条件）、`:723-727`（Present 条件清标记） |
| R7-2 | P0 | `BeginTransfer(dir=0)`/`UploadImage` 未先 PullGpu 就全盘 HostNewer，asyncPull=1 下 PushGpu 覆写在途显示页 | **已修** | `gs_dx11_backend.cpp:610-619`（BeginTransfer）、`:630-637`（UploadImage） |
| R7-3 | P0 | CSM1/CSM2 共用 `currentSlot_/clutEpoch_`，切回 CSM1 错采 CSM2 临时槽 | **已修** | `gs_dx11_clut_state.h`（新增 `csm1Slot_/csm1Epoch_/csm2Slot_/csm2Epoch_` + `Csm1Slot()/Csm1Epoch()`）；`gs_dx11_clut_state.cpp:257-270`（CSM1 自跟踪）、`:319`（CSM1 上传记录）、`:331-377`（CSM2 独立游标）；`gs_dx11_backend.cpp:485-490`（CSM1 绑定取自跟踪槽） |
| R7-4 | P0 | 982 像素差异：PS 侧 CT32 块级 swizzle 地址与 `GSMem::ReadCT32` 不一致 | **部分修**：swizzle 已对齐，dxOnly 归零；残留边覆盖 253 + 纹理镜像颜色差异（见第四节） | `shaders/gs_uav_common.hlsl`（新增 `kC32BlockTable/kC32ColTable/AddrC32Swizzle`）、`shaders/gs_uav_ps.hlsl:218-220`（CT32/CT24 走 swizzle） |
| R7-5 | P1 | CSM2 备忘录环形槽回绕覆写未失效 | **已修** | `gs_dx11_clut_state.cpp:213-214`（回写备忘录槽时置 `csm2MemoValid_=false`） |
| R7-6 | P1 | Submit 两处 PullGpu 漏检设备丢失；三处回拷前未 FlushPending | **已修** | `gs_dx11_backend.cpp:475-476`（CSM2 预检 Ready）、`:509-511`（CLUT 回退 Ready）、`:774-775`（ReadVram FlushPending）、`:811-812`（SnapshotVram FlushPending）；ConsumeLocalToHostBytes 入口补 `FlushPending()` |
| R7-7 | P1 | 索引纹理在途槽读竞态 | **已修（保守口径）** | `gs_dx11_vram.h/.cpp`（新增 `InFlightPages()`）；`gs_dx11_backend.cpp:495-500`（存在在途槽先 PullGpu + Ready 检查，再 EnsureIndexedTexSrv） |
| R7-8 | P1 | harness：初态全 0、未比 SnapshotVram、未区分 FALLBACK/PASS、未强制 enableCompare | **已修** | `smoke/dx11_compare_selfcheck.cpp`（非零底色预填、双路比对、分类标签、强制 `enableCompare=true`/`asyncPull=false`、无 GPU 放行退出码 3、探针统计） |

## 二、R7-1 异步排干修复细节

**问题**：`Present` 回读后无条件 `gpuWroteSinceSync_=false`；`Sync` 仅在该标记为真时 PullGpu。异步槽未收割、离屏脏页未回拷时，后续 `Sync(Finish/LocalToHost/Presentation/DebugReadback)` 会跳过排干。

**修复**（`gs_dx11_backend.cpp`）：
- Sync（`:681-692`）：`needPull = gpuWroteSinceSync_ || HasInFlightPull() || !GpuColorPages().isEmpty() || !GpuZPages().isEmpty()`；排干后仅当无在途槽且无残留脏页才清标记。
- Present（`:723-727`）：异步路径或保留离屏脏页时不清 `gpuWroteSinceSync_`；仅同步路径排干后无残留才清。

## 三、R7-2 HostNewer 前排干修复细节

**问题**：`BeginTransfer(dir=0/2)` 与 `UploadImage` 直接 `HostNewer().setAll()`，未先 PullGpu；asyncPull=1 下随后 PushGpu 用旧 hostVram_ 覆写并剔除未收割的显示页/离屏脏页。

**修复**（`gs_dx11_backend.cpp:610-619`、`:630-637`）：标全盘 hostNewer 前，若 `HasInFlightPull() || !GpuColorPages().isEmpty() || !GpuZPages().isEmpty()`，先 `PullGpu()` 并补 `device_->Ready()` 粘性丢失检查，再标脏。

## 四、R7-4 982 专项：探针定位与残留

### 4.1 探针结论（修复前）
升级 harness 后首跑（默认 env）：
- A_Solid：`cpuOnly=711 dxOnly=271 bothSame=89`，`dxOnlyBbox=[64,100..191,121]`，`cpuOnlyBbox=[100,100..139,138]`，`snapMismatch=0`。
- 信号：GPU 写出的像素落在三角外的横向窄带（x64..191, y100..121），与 PS 侧把像素写到线性占位偏移、而 CPU 参考按 PS2 块/页 swizzle 解码一致；`snapMismatch=0` 排除 ReadVram 与 SnapshotVram 读回不一致。

### 4.2 swizzle 对齐（已落地）
`gs_uav_common.hlsl` 新增与 `PixelStorageTraits<C32>::Address` 同口径的 `AddrC32Swizzle`：
- 页：`page = base/32 + (y/32)*bw + x/64`；
- 块：`blockId = BlockTableC32[(y%32)/8][(x%64)/8]`；
- 列：`colId = ColumnTable32[(y%32)%8][(x%64)%8]`；
- 槽：`slot=(block0+blockId)*64+colId`；`pixelAddr=page*2048+slot`；字节地址 `pixelAddr*4`。
- 表值逐字取自 `GSMem::BlockTableC32` / `ColumnTable32`（`ps2_gs_memory.cpp`）。
- `gs_uav_ps.hlsl:218-220`：FB PSM 为 CT32/CT24 时走 `AddrC32Swizzle`；CT16/CT16S 暂留线性占位（未移植 C16 表，见 4.5）。

### 4.3 修复后实测（默认 env，`round5_fix_selfcheck_dx11_compare.txt`，EXIT=4）

| Case | accepted | fallback | diff/65536 | cpuOnly | dxOnly | bothDiffColor | bothSame | snapMismatch |
|------|----------|----------|------------|---------|--------|---------------|----------|--------------|
| A_Solid | 1 | 0 | **253** | 253 | **0** | 0 | 547 | 0 |
| B_Textured_CT32 | 1 | 0 | **800** | 253 | **0** | 547 | 0 | 0 |
| C_T8_CLUT | 0 | 1 | 0 | 0 | 0 | 0 | 800 | 0 |
| D_ABE | 0 | 1 | 0 | 0 | 0 | 0 | 800 | 0 |
| E_xyOffset | 0 | 1 | 0 | 0 | 0 | 0 | 800 | 0 |
| F_ZWrite | 0 | 1 | 0 | 0 | 0 | 0 | 1600 | 0 |

- 关键改善：**dxOnly 全部归零**——GPU 不再往三角外写像素；swizzle 偏差已消除。
- `snapMismatch=0`：ReadVram(host) 与 SnapshotVram 一致，读回路径无偏差。

### 4.4 残留未闭合项（如实记录，本轮未改）
1. **边覆盖 253（A/C 共有）**：`cpuOnlyBbox=[114,102..138,138]`，落在三角形右斜边 v1(140,100)→v2(120,140) 与下斜边 v0(100,100)→v2(120,140) 一带。判定为 D3D 硬件栅格器与 CPU 软件栅格器的边覆盖/顶左规则差异；GPU 覆盖 547、CPU 覆盖 ~800。根因未最终定位（待下一轮对齐 PS 重心坐标/边覆盖口径，或核对 CPU 栅格器取值规则）。
2. **纹理镜像颜色 547（B）**：在 GPU 已覆盖的 547 像素上，纯色 A 颜色匹配、纹理 B 颜色不符（`bothDiffColor=547`）。判定为纹理镜像（非索引 CT32）上传/采样布局未与 CPU 采样对齐；与帧缓冲 swizzle 是两个独立问题。
3. 诊断变体：`PS2X_DX11_ASYNC_PULL=1`（`..._async.txt`）数字与默认一致，无 `lost=1`；`PS2X_DX11_CLUT_SAMPLE=1 PS2X_DX11_CLUT_CSM2=1`（`..._clut.txt`）C_T8_CLUT `accepted=1 fallback=0`，仍 253 覆盖差、**无 CLUT 独立颜色差异**（bothDiffColor=0）。

### 4.5 未移植项
- CT16/CT16S 的 C16 块/列表 swizzle 未移植到 HLSL（仍走线性占位）；当前准入层对 CT16 图元多回退 CPU，未被 GPU 像素对比覆盖。Z32 深度 swizzle 同样未移植（一期 M1 UAV 不写深度）。

## 五、R7-3/R7-5 CLUT 槽位分离与备忘录失效

### R7-3 槽位分离
- 新增独立游标 `csm1Slot_/csm1Epoch_`（CSM1）与 `csm2Slot_/csm2Epoch_`（CSM2）；`currentSlot_/clutEpoch_` 仅作 CSM1 后备。
- CSM1 `LoadClut`：命中备忘录（CLD=0/4/5）时返回 `csm1Slot_/csm1Epoch_`，不再沿用可能被 CSM2 污染的游标；上传后回写 `csm1Slot_/csm1Epoch_`。
- CSM2 `EnsureCsm2ForDraw`：推进 `csm2Slot_`，备忘录记录 `csm2Slot_/csm2Epoch_`，不占 CSM1 槽。
- 后端 Submit（`backend.cpp:485-490`）：CSM1 绑定取 `clutState_->Csm1Slot()/Csm1Epoch()`。

### R7-5 备忘录回绕失效
`UploadClutRow` 顶部（`clut_state.cpp:213-214`）：若回写槽号等于 `csm2MemoSlot_`，置 `csm2MemoValid_=false`，避免环形回绕后读到被覆写的旧行。

## 六、R7-6/R7-7 回拷前 Flush 与在途竞态

- **R7-6**：CSM2 预检（`:475-476`）、CLUT 回退（`:509-511`）PullGpu 后补 `device_->Ready()` 检查；ReadVram（`:774-775`）、SnapshotVram（`:811-812`）入口经 `const_cast` 调 `FlushPending()`；ConsumeLocalToHostBytes 入口补 `FlushPending()`。
- **R7-7**：vram 新增 `InFlightPages()`（在途槽页集并集）；Submit 索引纹理分支（`:495-500`）存在在途槽时先 `PullGpu()` + Ready 检查，再 `EnsureIndexedTexSrv`，避免读到未回收的旧 hostVram_。（保守口径：在途即排干；未做逐页集求交裁剪。）

## 七、R7-8 harness 升级

`smoke/dx11_compare_selfcheck.cpp`：
- 非零底色预填 `kBg=0xFF604020`（CPU/DX11 两侧 `ClearFramebuffer`），避免未覆盖像素全 0 无法区分；
- 同时比对 `ReadVram`(host) 与 `SnapshotVram`(snap)，统计 `snapMismatch`；
- 分类 `cpuOnly / dxOnly / bothDiffColor / bothSame` + 两类 bbox + 首差异双方原始 RGBA；
- 强制 `enableCompare=true`（回放比对口径，同步回读）、`asyncPull=false`；
- 标签区分 FALLBACK（accepted=0）/PASS/DIFF；六个用例 GPU 放行总数为 0 时退出码 3（不能当通过证据）；有放行但有差异退出码 4；全 PASS 退出码 0。

## 八、四配置增量编译与全量自检证据

### 8.1 四配置（`build_four_r5_fix.ps1`，复用 baseline_build，未清缓存）

| 配置 | DX11 | OPENGL | EXIT | 耗时(s) |
|------|------|--------|------|---------|
| A_DX11_ON_GL_OFF | ON | OFF | 0 | 237.61 |
| B_DX11_OFF_GL_ON | OFF | ON | 0 | 242.49 |
| C_DX11_ON_GL_ON | ON | ON | 0 | 270.14 |
| D_BOTH_OFF | OFF | OFF | 0 | 218.73 |

- 日志：`round5_fix_build_{A_DX11_ON_GL_OFF,B_DX11_OFF_GL_ON,C_DX11_ON_GL_ON,D_BOTH_OFF}.log`；耗时 `round5_fix_timing.txt`。
- 四配置均无 `error C`/`fatal error`/`warning C`；仅既有 raylib `LNK4006/LNK4088` 链接告警（与本轮改动无关）。
- 末尾重配并构建 C（ON/ON）一次：`round5_fix_build_C_restore.log`（EXIT=0，258.57s）；HLSL swizzle 调整后再构建 C：`round5_fix_build_C_swizzle.log`（EXIT=0），产出合并版 `ps2_runtime.lib` 供 standalone smoke 链接。

### 8.2 全量自检（退出码口径：PASS=0；compare DIFF=4；vu1 failures=0 即 PASS；无 GPU 放行=3）

| 自检 | EXIT | 结果证据（`round5_fix_selfcheck_*.txt`） |
|------|------|-------------------------------------------|
| gl_selfcheck3（gl3） | 0 | CASE5 Sprite-2v accepted=1 pixel_match=1 → STATUS PASS |
| gl_selfcheck_hw（hw） | 0 | CASE2 Mixed-Pull accepted=1 host_preserved=1 → STATUS PASS |
| gl_selfcheck2（gl1） | 0 | GL ready，renderer=Intel(R) HD Graphics 4400，version=4.3.0 - Build 20.19.15.4531 |
| gs_pages_selfcheck（pages） | 0 | rounds=4000，Fast 漏标=0；Precise=23426 页 / Fast=0.90ms 档 → STATUS PASS |
| vu1_guards_selfcheck（vu1） | 0 | failures=0 → STATUS PASS |
| gs_compare_selfcheck（compare，GL） | 0 | B_Textured/D_xyOffset accepted=1 diff=0/65536；C_ABE 回退 diff=0 → STATUS PASS |
| cpu_present_selfcheck | 0 | 30 帧 2.888 ms/帧，复用解码占 7.6%，pixel_match=PASS |
| dx11_selfcheck（dx11） | 0 | device HARDWARE 0xb100，VS/PS shader COMPILED |
| dx11_compare_selfcheck（⑤ 新建/升级） | **4** | 见第四节 4.3：A diff=253、B diff=800、C/D/E/F 回退 diff=0；gpuAccepted=2（默认） |

### 8.3 诊断变体（不写默认）
- `round5_fix_selfcheck_dx11_compare_async.txt`：`asyncPull=1`，A=253 / B=800，C/D/E/F 回退 0，无设备丢失。
- `round5_fix_selfcheck_dx11_compare_clut.txt`：`clutSample=1 csm2=1`，C accepted=1，A=253 / B=800 / C=253，无 CLUT 独立颜色差异。

## 九、未决问题（留待下一轮，本轮未擅自改栅格化/未翻默认）

1. GPU/D3D 与 CPU 软件栅格器边覆盖差 253 像素（4.4-1）：需对齐 PS 重心/边覆盖规则，或核对 CPU 栅格器取值口径。
2. 非索引 CT32 纹理镜像上传/采样布局（4.4-2）：B 用例 547 颜色不符。
3. CT16/CT16S、Z32 HLSL swizzle 未移植（4.5）。
4. ⑪ CPU 脏行 Present 读侧仍未接线（沿用上一轮结论，默认 0）；③ 纹理镜像增量、⑩ glhw ABE 本轮未做。

## 十、提交范围（明确路径）

受跟踪修改：
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h`
- `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl`
- `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl`

新增：
- `dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp`（升级 harness）
- `dx11_work/03_impl/build_four_r5_fix.ps1`
- `dx11_work/03_impl/round5_fix_timing.txt`
- `dx11_work/03_impl/round5_fix_selfcheck_{gl3,hw,gl1,pages,vu1,compare,cpu_present,dx11,dx11_compare}.txt`
- `dx11_work/03_impl/round5_fix_selfcheck_dx11_compare_async.txt`
- `dx11_work/03_impl/round5_fix_selfcheck_dx11_compare_clut.txt`
- `dx11_work/03_impl/round5_fix_report.md`（本文件）

不入库（未跟踪杂物/产物）：`01_experience/`、`02_agx/`、`agx_review/round6_*`、`*.obj`、`smoke/shaders/`、`vu1_min*`、`vu1_full_nolib*`、`compile_vu1_*.bat`、`round5_elf_*`、`round5_sccache_*`、`enable/measure_sccache.ps1`、`run_round5_compare.ps1`、`*.exe`、`*.log`、`round5_fix_build_compile_*.txt`（编译 stderr 中间产物）。

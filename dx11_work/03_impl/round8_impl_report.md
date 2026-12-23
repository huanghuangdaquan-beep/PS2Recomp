# Round8 实施报告（headless 自检脚手架 · Q2/Q3/Q1 留档挂接 · round6 遗留 · OpenGL bug 修复）

> 沿用 round6/round7 全部改动（全默认关开关，未 commit）；只增量修改，不删除已有文件/代码/日志/构建产物，不 clean、不删 CMakeCache、不 git commit/reset/checkout。
> 目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3-1333 UMA。
> 六项：1) headless PS2Runtime/VU 自检脚手架；2) Q2 留档补丁分阶段合入；3) Q3 留档接线合入 + profiling；4) Q1 留档挂接；5) round6 遗留；6) OpenGL bug 修复。

## 一、项 1：headless VU / EE 自检脚手架（已落地，两 harness 均 PASS）

> 本轮未改任何生产代码；全部为 `dx11_work/03_impl/smoke/` 新增 harness 与构建/运行 bat。
> 基线前提：`PS2Runtime` 默认构造（不 `initialize()`）即创建 `EeScheduler`/IOP 子系统，但不建窗口/音频设备；`PS2Memory` 默认构造不分配 RDRAM，`isCodeAddress` 只读代码区映射，nullptr RDRAM 安全。

### 1.1 新增文件（smoke 目录）

| 文件 | 作用 |
|---|---|
| `ee_table_selfcheck.cpp` | EE 函数表 / 调度对照自检（headless） |
| `vu_headless_selfcheck.cpp` | VU1 位级快照对照脚手架（headless） |
| `compile_ee_table.bat` | 链接 `ps2_runtime.lib` + `ps2_iop.lib` + raylib + FFmpeg import lib + d3d11/dxgi/dxguid/d3dcompiler/winmm/shell32 + GL/窗口库 |
| `compile_vu_headless.bat` | 同上（VU harness 实际未拉取 FFmpeg/音频对象） |
| `run_headless.bat` | 把 Release 目录前置到 PATH 后顺序运行两个自检 |

### 1.2 EE 函数表 / 调度对照自检（`round8_selfcheck_ee_table.txt`，EXIT=0）

固化基线口径，全部断言 OK：

| # | 断言 | 结果 |
|---|---|---|
| 1 | 表外地址 `hasFunction=false` | OK |
| 2 | 表外地址 `replaceFunction` 拒绝（返回 false） | OK |
| 3 | `lookupFunction` 未命中返回非空 missing 桩 | OK |
| 4 | `ContinueToTarget` 策略下 `ctx->pc` 留在 targetPc | OK |
| 5 | `DirectJump` 未命中 → `pc=targetPc` 返回 false | OK |
| 6 | `DirectCall` 未命中 + `SkipCallDebug` → `pc=fallthroughPc` 返回 true | OK |
| 7 | `DirectCall` 未命中 + `ContinueToTarget` → `pc=targetPc` 返回 false | OK |
| 8 | 策略回读一致；missing 计数可复位 | OK |

- 链接说明：基线空函数表桩（`g_ps2RecompiledFunctionTableBase/End/SlotCount`、`g_ps2RecompiledFunctionTable`）由离线 recomp 工具链在目标游戏源码产出，headless 自检不链接该生成单元；harness 内提供零槽位定义满足链接，语义等价于"表外地址"。未改动运行时库。
- 运行依赖：harness 链接 FFmpeg import lib，运行时需能找到 `avcodec-61/avformat-61/avutil-59/swresample-5/swscale-8.dll`（`run_headless.bat` 已把 `ps2xRuntime/Release` 前置 PATH）。直接在 smoke 目录运行 exe 会 0xC0000135（缺 DLL），属环境路径问题，非代码缺陷。

### 1.3 VU1 位级快照对照脚手架（`round8_selfcheck_headless_vu.txt`，EXIT=0）

- 机制：FNV-1a 哈希覆盖 `vf[32][4]/vi[16]/acc[4]/q/p/i/r/pc/mac/clip/status/cycles/ebit/haltAfterDelaySlot/dBit/tBit/stoppedByD/stoppedByT/top/itop/branchPending/branchTarget/branchDelay`。
- 断言：相同输入两份全新解释器快照哈希一致（确定性）；周期有界（≤65536）；PC 不越界；Q 复位 1.0。
- 本轮全零微码缓冲：若被判定保留指令则确定性提前退出，自检不假设推进条数，只要求安全退出且可复现。快照哈希 `0x8e50b4dfd6f1eeeb`，cycles=65536，pc=0。
- **待下轮补齐**：真实 VU 微码指令夹具——FMAC 累加 / sticky / 红旗 / CLIP 24-bit / 延迟槽 / Q/P/I / VI 分支回绕 / 上下校同 VF 碰撞 suppress / XGKICK 边界；逐 lane 期望值断言。守卫谓词级不变量（同 VF 抑制、分支延迟槽、CLIP+FCSET、上下校 RW 碰撞、XGKICK/分支 pending 拒绝）已由 `vu1_guards_selfcheck` 覆盖。

### 1.4 既有回归

本轮脚手架未改生产代码，`ps2_runtime.lib` 未重编；round7 末态既有 8 项回归 + dx11_compare off/on 数字沿用 `round7_impl_report.md` §3.4，未复测（无生产改动）。

## 二、项 2：Q4 recomp 架构留档补丁分阶段合入（回执已审；S2/S3 主线本轮暂缓）

回执：`reply_04_04.md`（result_04_04：closed=True/stage=True，COMPLETED）；抽取件 `code_q4/`。对照 HEAD + round6/7 未提交改动审查。

### 2.1 阶段划分（回执口径）

- **S1 地基**：`ee_recomp_config.h`/`ee_native_state.h`/`recomp_fastpath_proto.h`/`recomp_selfcheck.h` 零热路径开关、64B 对齐控制块、双域熔断底座。HEAD round7 已落地独立子集；Q4 版本为超集/重排（六份文件与 HEAD 哈希均 DIFF）。
- **S2 EE 快分派**：减少直线指令频繁写回 `ctx->pc` 的 store buffer/L1D 压力；闭合循环降 `EeScheduler` 查表开销。风险：长循环缺安全点延迟中断；漏判 `requiresExactPc` 导致 EPC 偏移。缓解：内部标签插桩、特权/陷阱/CACHE 强制物化 PC、默认关 + A/B 熔断。
- **S3 VU1 块级 native**：O1 减逐拍空管线检查；O2/O4 消直线微码块重复外部循环分派；256 槽 ≈512KB。风险：管线延迟/FMAC 粘滞/地址计算偏差致顶点静默错位。缓解：`SQ/ISW/SQI/SQD` UndoLog 编码、回滚清理残留管线、`PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 逐块回滚压力验证。
- 离线自检索 `code_q4/.../tests/recomp_headless_selfcheck.cpp`（Q4 新增），随 S2/S3 落地接入。

### 2.2 本轮裁决（未合入生产树）

- S2 EE 快分派（`q_03..q_05`）触碰 `EeScheduler` 安全点/闭合循环/PC 物化，属红线；须先过项 1 EE 调度对照自检并补 A/B 熔断后逐阶段落地。
- S3 VU1 native 槽接线（`q_06/q_07`）依赖 VU 微码块键/周期与 UndoLog 回滚；项 1 VU 位级快照夹具（FMAC 累加/sticky/红旗/CLIP/延迟槽/Q/P/I/分支回绕/碰撞 suppress/XGKICK）尚未补齐，红线未覆盖前不接。
- `function_emitter.cpp` 属离线工具链（不编入 baseline），需单独可编译验证或明确标注。
- 准入前置：项 1 EE 对照自检（已就绪）+ VU 夹具（待补）；每阶段单独默认 0 开关，关时与现状逐项一致，必须过新自检 + 既有回归。

## 三、项 3：Q3 反馈引擎接线 + profiling（Q3 回执已审；主线接线本轮暂缓，引擎 P0 保持 HEAD 现状）

回执：`reply_03_03.md` + `reply_03_03r.md` + `reply_03_03r2.md`（result_03_03r2：closed=True/stage=True，COMPLETED）；抽取件 `code_q3/`。对照 HEAD + round7 未提交改动审查。

### 3.1 现状与核验

- HEAD `recomp_feedback.h` 已声明完整引擎 API（`RecordFrameAndTick/RecordBlockHit/RecordBlockFallback/LookupPromoted/ApplyAction/RevertAction/SavePgoProfile/LoadPgoProfileAndSeed/ExportSymbolOrderFile/workerThreadMain` 等）；`recomp_feedback.cpp` 在本轮 q2 增量编译中通过，**EXIT=0**。
- 离线自检 `recomp_feedback_selfcheck.exe` 复测 **PASS（4 链路：热点发现 / 后台提升提交 / 白名单热切回退 / PGO 落盘损坏拒绝）**，日志 `round8_selfcheck_feedback.txt`。

### 3.2 本轮暂缓、下轮覆盖红线后落地（未合入生产树）

回执四处接线补丁（`code_q3/patches/q_06..q_09`）未接入主线，原因：

- **EE 分派**（`q_06`）：引入 `DispatchEeBlock/ExecuteBaselineEeBlock` 重构与 `feedbackEngine_` 值成员；HEAD `PS2Runtime` 尚未持有该成员，EE 快路径/守卫拒绝回退需先过项 1 EE 调度对照自检。
- **EeScheduler 切片预算**（`q_07`）：检查点读 `CurrentHotState().eeSliceBudget`，触碰调度主循环安全点/中断口径。
- **VU1 块 Hit/Fallback**（`q_08`）：依赖 VU 微码块键/周期来源；项 1 VU 位级快照夹具（FMAC 累加/sticky/红旗/CLIP/延迟槽/Q/P/I/分支回绕/碰撞 suppress/XGKICK）尚未补齐，红线未覆盖前不接。
- **Present 遥测 + 热切同步**（`q_09`）：`FrameTelemetrySample` 采集与白名单开关安全同步，需 GS 后端观察指针摘除顺序；compare 模式不放宽 asyncPull。
- 新增 `recomp_l3_specializer.h`（L3 按需重编原型接口）留档，未接编译/缓存路径。

### 3.3 待办（下轮）

- 补 VU 微码夹具与 EE 分派基线对照后，逐处接线（默认关、关时零额外调用/分配），跑 `recomp_feedback_selfcheck` + 新增接线 smoke。
- profiling 实测回填 `round8_profiling_feedback.txt`：热点收敛帧数；单帧采集+决策开销（目标 <200µs/帧）；后台线程占用（≤一核 10%）；缓存体积（≤2MB）；切换频率上限与防抖；A/B 对照固定种子可复现。

## 四、项 4：Q5 FFmpeg 主线挂接（回执已审；主线接线本轮暂缓，P0 文件保持 HEAD 现状）

回执：`reply_05_05.md` + `reply_05_05r.md`（result_05_05r：closed=True/stage=True，COMPLETED）；抽取件 `code_q5/`。对照 HEAD + round7 未提交改动审查。

### 4.1 回执接线方案（留档，未合入生产树）

- **MPEG 零拷贝池**（`q_01`）：`ps2_ipu.cpp` 帧输出/上传点接 `MpegZeroCopyPipeline`（4 槽 AVFrame 环形池 + SwsContext 缓存；RAW8 直通 / RGBA 一次性转换）。
- **音频 swresample**（`q_02`）：仅接在已解码、已混音 S16 PCM 重映射点；VAG 解码与 SPU2 混音保留手写；带 A/B 对照 `verifyAb`。
- **Present 遥测/截图 + recorder submit**（`q_03`）：新增 `gs_capture_hook.{h,cpp}` 全局钩子，DX11/GLHW/CPU 三后端析构/Initialize/Reset/OnDeviceLostLocked/Present 挂接；锁外提交非阻塞录像/截图；CPU 内嵌 fallback 经 `SetCaptureHookEnabled(false)` 防重复提交。
- **CMake**（`q_04`）：新增选项与 `_POST_BUILD` DLL 落点；`CopyFfmpegDlls.cmake` 强校验 + 缺失降级。
- 新增探针 `ps2_ffmpeg_runtime_probe.{h,cpp}`。

### 4.2 本轮裁决与待办

- 未合入：`q_03` 整方法包装依赖各后端现有 `PresentLocked/PresentInternal`、析构/Initialize/Reset/OnDeviceLostLocked 落点，需逐后端对齐并补 capture 离屏对照；默认关、失败回退手写、禁止特化口径不变。
- 下轮：MPEG 池取画点 → 音频 resampler 混音点 → recorder submit/截图点（Present）逐段接入；DLL 缺失降级用环境变量/只读模拟验证（不删/不改真实 DLL），不可行则静态核对记录。

## 五、项 5：round6 遗留（Q2 回执已审；仅配置门控落地，特性实现下轮对齐）

回执：`live/reply_02_02.md` + 续段 `reply_02_02r.md`（result_02_02r：closed=True/stage=True）；抽取件 `code_q2/`。对照 HEAD + round6/7 未提交改动审查。

### 5.1 本轮已落地（默认关，无默认行为变更）

| 落点 | 内容 | 开关/口径 |
|---|---|---|
| `include/runtime/gs/dx11/gs_dx11_config.h` | 新增 `enableZ32Depth` 字段 | 默认 false |
| `src/lib/gs/dx11/gs_dx11_config.cpp` | env 读取 `PS2X_DX11_Z32_DEPTH` | 未设 env 与现状逐项一致；关时走现有 CPU 回退 |

- 增量编译：`cmake --build baseline_build --target ps2EntryRunner -- /m:4`，**EXIT=0，65.04s**（`round8_build_q2.log`；既有 LNK4006/LNK4088 告警非本轮新增）。
- 复测（`round8_selfcheck_dx11_selfcheck.txt`/`gs_pages_selfcheck.txt`/`dx11_compare_selfcheck.txt`/`cpu_present_selfcheck.txt`）：DX11 device OK、VS/PS 编译通过；pages 4000 轮 mismatches=0 PASS；dx11_compare 已知 DIFF 项 G_Solid_CT16 colorDiff=1126、H_Solid_CT16S edgeDiff=1168 与基线一致，I_Z32 zDiff=0 PASS；cpu_present 3.981 ms/帧 pixel_match=PASS。未引入新回归。

### 5.2 本轮暂缓、下轮对齐后落地（未合入生产树）

- **R6-D2 CT32/CT24/CT16/CT16S 非索引解码槽位**：回执 `code_q2/ps2xRuntime/.../gs_dx11_non_indexed_tex.{h,cpp}` 依赖 `gs_dx11_pages.h` 与 `GSDx11PageSet` 页集类型，HEAD dx11 内未暴露该类型；需先对齐页集/键口径、注册 CMake 源、接通后端 PS 采样绑定与槽满淘汰，再配离屏 compare（目标 `PS2X_DX11_TEX_MIRROR_LAYOUT=1` 下 B_Textured_CT32 colorDiff→0）。
- **I_Z32/Z24 DX 深度写最小路径**：回执 `gs_dx11_depth_target.{h,cpp}` + 后端接线（`q_06` 34.8KB）未落地；需按 HD4400 能力探测 D32_FLOAT/D24S8、接通 `zte/ztst/zmask/date/datm` 与 `GetDepthState`，并补 Z 写/测通过/拒绝/zmask 关写对照用例。
- 其余遗留（待 Q6 回执）：Q6 V2 batcher 离屏对照自检；Q7 D9 UploadFrame/present helper。
- **Ninja/sccache 冷构建实测本轮未执行**：本机 PATH/VS/AppData 均未安装 `ninja.exe`/`sccache.exe`（已搜 `_deps`、VS 安装目录、AppData Local 深度 4），`dev_build_ninja.ps1` 无法冷 configure；待工具链就绪后在独立 `ninja_build` 目录跑 T0–T3（冷 configure/冷编/增量/sccache 命中）记 `round8_ninja_timing.txt`。`ReleaseMode.cmake` /GL+/LTCG 迭代口径（`PS2X_FAST_ITER` 建议 + 增量重编实测）一并待工具链。

## 六、项 6：OpenGL bug 修复（Q1 回执已审，低风险子集已落地；剩余补丁下轮逐项验证）

回执：`live/reply_01_01.md` + 续段 `reply_01_01r.md`（result_01_01r：closed=True/stage=True）；抽取件 `code_q1/`。审查基准为 HEAD 工作树 + round6/7 未提交改动，未盲抄。

### 6.1 本轮已落地（默认全关 / 纯加固，无默认行为变更）

| 编号 | 落点 | 修复 | 开关/口径 |
|---|---|---|---|
| B4-a | `include/runtime/gs/glhw/gs_gl_config.h` | 新增 `enableDualSourceBlend`/`enableFullRtHostSync`/`maxCachedTextures` 三字段 | 全默认 0；`maxCachedTextures<64` 记 0 不淘汰 |
| B4-b | `src/lib/gs/glhw/gs_gl_config.cpp` | 对应 env 读取 `PS2X_GL_DUAL_SRC_BLEND/FULL_RT_SYNC/MAX_TEX_CACHE` | 默认关；未设 env 与现状逐项一致 |
| B4-c | `src/lib/gs/glhw/gs_gl_device.h` | `GSGlScopedMakeCurrent` 去掉 `device_` 指针，新增 `Release()`；私有 `RestoreCurrentInternal` 改 `static RestoreCurrentStatic` | 析构仅静态恢复 DC/RC，不持有/解引用设备对象，消除作用域内 `OnDeviceLostLocked()->ctx_.reset()` 堆 UAF |
| B4-d | `src/lib/gs/glhw/gs_gl_device.cpp` | 同上 ctor/dtor/Release + 静态恢复；`CleanupPlatformHandles` 按 `ownerThreadId_` 线程亲和性：非创建线程改 `PostMessageW(WM_CLOSE)` | 纯加固；`RestoreCurrentStatic` 本就只读 prevDc/prevRc/changed，无成员依赖 |

### 6.2 增量编译与既有自检（本机 i3-4170 + HD4400）

- 构建：`cmake --build baseline_build --target ps2EntryRunner -- /m:4`，**EXIT=0，35.23s**（`round8_build_q1.log`；LNK4006/LNK4088 为 round7 既有告警，非本轮新增）。
- GL 自检（日志 `round8_selfcheck_gl_selfcheck3.txt`、`...gl_selfcheck2.txt`、`...gl_selfcheck_hw.txt`、`...gs_compare_selfcheck.txt`、`...dx11_compare_selfcheck.txt`、`...cpu_present_selfcheck.txt`）：

| 自检 | 结果（本轮 vs round7 基线） |
|---|---|
| gl3 case1–5（PBO/tri/nonzero-base/strip/sprite） | 全 PASS；accepted/pbo/readback_match 与基线一致 |
| gl1 单图元解码 | EXIT=0，与基线一致 |
| hw case1–2（PBO / mixed-pull） | 全 PASS，与基线一致 |
| gs_compare A_Solid / B_Textured / C_ABE / D_xyOffset | 全 PASS；A/B/D diff=0/65536，C_ABE fallback=1（与基线一致） |
| dx11_compare C_T8_CLUT / D_ABE / E_xyOffset / F_ZWrite / I_Z32 | 全 PASS；均 fallback=1，I_Z32 zDiff=0（与基线一致） |
| dx11_compare G_Solid_CT16 / H_Solid_CT16S | 仍 DIFF（colorDiff=1126 / edgeDiff=1168），round6 遗留，未在本轮范围 |
| cpu_present | 两次运行 4.479 / 3.981 ms/帧，pixel_match=PASS（基线 4.988，帧间抖动） |

### 6.3 本轮暂缓、下轮逐项验证的补丁（未合入生产树）

回执 `code_q1/patches/q_05..q_07` 为着色器/VRAM/后端整函数重写，依赖 `enableFullRtHostSync_/maxCachedTextures_/pageWriteEpoch_/StampPagesWriteEpoch/sourceFbp/ComputeFallbackPullPages/texCacheEpoch_` 等成员与键口径，需逐路径对齐 HEAD 并配离屏对照自检后再落地；本轮未改这些路径，避免在绿色基线上引入未验证重写。

- B1 纹理/CLUT swizzle；B2 调色板 CSA*16 偏移 256 环绕 + 回拷页写序号失效；B3 目标页/采样源页双 Pull；B5 单/双源 Alpha 分路输出（不再就地翻倍）；B6 以实际 bbox 高度申请 RT；B7 PBO fbp 切换/Path B 交错；B8 复用外部上下文时全量失效状态/uniform 缓存。
- 回执附离屏自检套件 `code_q1/ps2xRuntime/.../gs_gl_selfcheck_b1_b8.cpp`（6 例），随上述路径落地时一并接入并对照 HD4400 基线数字。

## 六·补、round8b 续工（二轮：回执已齐，按优先级落地）

### 6b.1 本轮已落地（默认 OFF，无默认行为变更）

| 项 | 落点 | 内容 | 开关/口径 |
|---|---|---|---|
| Q6 `PS2X_FAST_ITER` 迭代开关 | `ps2xRuntime/cmake/ReleaseMode.cmake` | 新增 `PS2X_FAST_ITER` 选项（读 env 默认 OFF）；LTO 门控改为 `PS2X_ENABLE_LTO AND NOT PS2X_FAST_ITER`；OFF 时 `/GL`/`/LTCG`/IPO 与 HEAD 基线一致；ON 时彻底移除 `/GL`/`/LTCG`/IPO，保留 `/O2`/`/Ob2`/`/Oi`/`/fp:precise` 与 CPU 基线 | 默认 OFF；`PS2X_ENABLE_LTO=OFF` 与 `FAST_ITER=ON` 均关 LTO；不触红线 |

- 增量编译：`cmake --build baseline_build --target ps2EntryRunner`，**EXIT=0，39.18s**（`round8b_build_fastiter.log`；含 CMake 重配置 33.6s；LTO 路径保持开启，与 HEAD 基线一致）。

### 6b.2 本轮复测回归（默认口径，HD4400）

日志 `round8b_selfcheck_*.txt`：

| 自检 | 结果 |
|---|---|
| gl3（case1–5） | 全 PASS，pixel_match=1，与基线一致 |
| gl1（单图元） | EXIT=0，renderer HD4400 4.3，与基线一致 |
| hw case1–2（PBO / mixed-pull） | 全 PASS，host_preserved=1 |
| gs_compare D_xyOffset | diff=0/65536 PASS |
| dx11_compare I_Z32 | zDiff=0 PASS，fallback=1；G/H 已知 DIFF（colorDiff=1126 / edgeDiff=1168）与基线一致，EXIT=4 为既有残留 |
| cpu_present | 2.390 ms/帧，pixel_match=PASS（帧间抖动） |
| recomp_feedback_selfcheck | 4 链路 PASS |
| ee_table / vu_headless | PASS（EE 8 断言；VU 4 断言，哈希 `0x8e50b4dfd6f1eeeb`） |

### 6b.3 本轮尝试但未编译通过 / 暂缓（如实记录）

- **GL B1–B8 离屏自检**：回执 `code_q1/.../gs_gl_selfcheck_b1_b8.cpp` 已复制到 `smoke/gl_b1_b8_selfcheck.cpp` + `gl_b1_b8_main.cpp` + `compile_gl_b1_b8.bat`。编译拦截在 ABI 口径不一致：HEAD `GSVertex` 为 14 字段（x,y,z,r,g,b,a,q,s,t,u,v,fog），harness 按 18 位置字段写初始化；`GSTex0Reg` 14 字段；xyoffset 类型 HEAD 名 `GSXYOffsetReg`（harness 写 `GSXyOffsetReg`）。源文件保留在 smoke 供下轮按 HEAD 结构逐字面量适配；未生成 exe/obj，未纳入生产构建。B1/B2/B3/B5/B6/B7/B8 后端整函数修复仍随 `code_q1/patches/q_06,q_07` 暂缓，待 ABI 对齐 + 离屏夹具验证后落地。
- **Q6 V2 batcher 离屏对照夹具**：`code_q6/.../dx11_batcher_v2_selfcheck.cpp` 引用 HEAD 尚不存在的 `GSDx11BatcherV2`/`gs_dx11_batcher.h` V2 接口；V2 batcher 本体属 round6 暂缓项，夹具待 V2 落地后接入。
- **Q6 present helper**：`gs_dx11_present_helper.{h,cpp}` 为独立类（呈现路径裁决 / 持久化上传纹理 / STAGING 回拷 / 主机 RGBA8 缓存）；未接入后端 `Present`，未注册 CMake 源；待配合后端 Present 分流落地并默认关验证。
- **Q2 CT32 非索引槽 + I_Z32 深度路径**：回执依赖 HEAD 未暴露的 `GSDx11PageSet`/`gs_dx11_pages.h` 页集类型；新槽 LRU/失效/后端 SRV 采样绑定与深度槽能力探测未落地，待类型对齐 + 离屏 compare 回填 B_CT32 colorDiff / I_Z32 zDiff。
- **Q3 反馈主线接线 + profiling**：`feedbackEngine_` 未加入 PS2Runtime/GS；EE 分派 LookupPromoted、EeScheduler 切片、VU1 Hit/Fallback、Present 遥测与热切同步均未接；profiling 实测（收敛帧数 / <200µs / ≤一核 10% / ≤2MB）待接线后补 `round8b_profiling_feedback.txt`。
- **Q5 FFmpeg 主线挂接**：MPEG 零拷贝池取画点、音频 swresample 混音点、recorder submit/截图 Present 点未接；DLL 探针/降级为独立新增件，待主线挂接一并验证；不改真实 DLL。
- **Q4-S2/S3**：EE 快分派 / VU1 块级 native 红线未过自检前不放开；S1 自检熔断地基为独立新文件子集，待下轮低风险落地。
- **Ninja/sccache T0–T3**：本机未安装 `ninja.exe`/`sccache.exe`，脚本与 `PS2X_FAST_ITER` 口径已就位，待工具链就绪后实测，不假装命中率。

### 6c round8c：三条 GL bug 最小局部补丁（G1/G3/G2，直接落 HEAD+round6/7/8 现状）

> 口径：先 Read HEAD 真实结构再改；不整函数重写、不复用旧 ABI harness；三条均为正确性修复（仅在跨源/尺寸变化/写回等异常分支改变行为，稳态路径与基线一致），未新增 env 开关——理由：修复目标是阻止旧页/跨源旧帧/旧深度残留倒灌，属缺陷消除而非可选快路径；CPU/精确回退路径保留。

**G1（中-高）RT→host 写回未标 hostNewer_**
- 落点：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` `ResolveRenderTargetToHost()`（ReadPixels→PBO→host resolve 成功编码后，约 1117 行）。
- 修法：写回 `EncodeRgba8RectToHostVram` 成功后，按 `fbp/fbw/psm` 与已写矩形 `(x0,y0,x0+w,y0+h)` 计算 `GSGlPageSet`，`hostNewer_.UnionWith(writtenPages)`；`gpuNewer_` 仍按原有 `rtDirtyPages` 剔除。后续纹理上传判定（`hostNewer_.Intersects(texPages)` && `uploadedEpoch < hostWriteEpoch_`，见 672/730 行）会强制按最新 host 内容重新上传，避免旧缓存 GPU 纹理倒灌。`hostWriteEpoch_` 仍在函数尾自增。
- 开关：无（严格可验证修复）。
- 核对读取侧：672/730 行纹理 needUpload 判定与 774/808 行 TBO 上传/剔除逻辑未改动，沿用现有 epoch+页集机制。

**G3（中）Present 双 PBO 未记 source fbp**
- 落点：`gs_gl_vram.h` `PresentPboSlot` 增 `sourceFbp`（默认 `0xFFFFFFFF`）；`gs_gl_vram.cpp` `SubmitAsyncPresentReadback()` 提交时记 `slot.sourceFbp = rt.key.fbp`；`TryHarvestPresentReadback()` 签名增 `uint32_t sourceFbp`，收割槽顶部若 `slot.sourceFbp != sourceFbp` 拒绝复用其像素；`gs_gl_hw_backend.cpp` 两处收割调用（非阻塞 1115 / 阻塞 1121）传 `disp.source.fbp`。
- 修法：PBO 槽记录源帧 fbp；跨源（fbp 已切换）的在途旧帧槽不再作为当前画面返回，避免跨源旧帧像素。阻塞模式本帧刚提交槽 fbp 与当前源一致；非阻塞模式源切换当帧旧槽被跳过时退回 CPU Present（不显示错误来源画面）。
- 开关：无（正确性修复）。

**G2（中）深度槽复用未清空 + 纹理尺寸固定**
- 落点：`gs_gl_vram.h` `GSGlDepthSlot` 增 `width/height`；`gs_gl_vram.cpp` `AttachDepthForZbp()`：已知 ZBP 复用分支额外校验尺寸一致；LRU 复用/新分配时若旧 `depthTex` 尺寸与当前 RT 不符，先 `DeleteTextures` 再重建并 `TexImage2D(...,nullptr)`，记录新宽高；同尺寸复用保留原纹理。
- 修法：尺寸变化走重建（新纹理内容为未定义/空深度，避免旧尺寸深度残留到新 RT）；未发现 HEAD 现有深度 `gl.Clear` 路径，故不引入额外清除调用，重建即隔离旧内容。
- 开关：无（正确性修复）。

**6c 编译**
- `round8c_build_gl_bugs.log`：增量 `--target ps2EntryRunner`，**EXIT=0，12.83s**；日志无 error / C 警告。

**6c 回归自检（`round8c_selfcheck_*.txt`，对照 round8b 基线）**
- `gl_selfcheck3`：CASE1–5 全 PASS（readback_match=1 / pixel_match=1），EXIT=0，与基线一致。
- `gl_selfcheck2`：GL backend ready，EXIT=0；`gl_selfcheck`：FBO COMPLETE、readback PASS，EXIT=0。
- `gl_selfcheck_hw`：CASE1 PureGPU-PBO / CASE2 Mixed-Pull 全 PASS，EXIT=0。
- `gs_compare_selfcheck`：A_Solid/B_Textured/C_ABE/D_xyOffset 全部 diff=0 PASS，EXIT=0。
- `cpu_present_selfcheck`：2.485 ms/帧（基线 2.390，帧间抖动），pixel_match=PASS。
- `dx11_compare_selfcheck`：数字与基线逐项一致——A_Solid edgeDiff=253/colorDiff=0；B_CT32 colorDiff=547；G_Solid_CT16 colorDiff=1126；H_CT16S edgeDiff=1168（round6 既有残留，未变）；I_Z32 zDiff=0 PASS；STATUS DIFF，EXIT=4（既有 DIFF，非本轮引入）。
- 结论：三条补丁未引入回归；GL/GS 对照基线逐项持平。

## 七、产物与日志索引（绝对路径，根 `C:\Users\nb\Desktop\ps2recomp`）

- 本报告：`dx11_work\03_impl\round8_impl_report.md`
- 项 1 自检：`round8_selfcheck_ee_table.txt`（EE 8 断言 PASS）、`round8_selfcheck_headless_vu.txt`（VU 4 断言 PASS，快照哈希 `0x8e50b4dfd6f1eeeb`）
- 项 1 harness/构建：`smoke\{ee_table_selfcheck,vu_headless_selfcheck}.cpp`、`compile_ee_table.bat`、`compile_vu_headless.bat`、`run_headless.bat`
- 本轮增量构建：`round8_build_q1.log`（EXIT=0，35.23s）、`round8_build_q2.log`（EXIT=0，65.04s）
- 既有回归自检：`round8_selfcheck_gl_selfcheck3/gl_selfcheck2/gl_selfcheck_hw/gs_compare_selfcheck/dx11_compare_selfcheck/dx11_selfcheck/gs_pages_selfcheck/cpu_present_selfcheck/feedback.txt`；round8b 复测：`round8b_selfcheck_*.txt`
- round8b 构建：`round8b_build_fastiter.log`（EXIT=0，39.18s）；GL 自检适配留档：`smoke/gl_b1_b8_selfcheck.cpp`、`gl_b1_b8_main.cpp`、`compile_gl_b1_b8.bat`（未编译通过）
- round8c 构建：`round8c_build_gl_bugs.log`（EXIT=0，12.83s）；round8c 回归：`round8c_selfcheck_gl_selfcheck3/gl_selfcheck2/gl_selfcheck/gl_selfcheck_hw/gs_compare_selfcheck/cpu_present_selfcheck/dx11_compare_selfcheck.txt`
- 抽取件（未合入生产树）：`dx11_work\02_agx\round8\code_q1\`、`code_q2\`、`code_q3\`、`code_q4\`、`code_q5\`、`code_q6\`
- round7 报告（对照基线）：`dx11_work\03_impl\round7_impl_report.md`

## 八、未落地项与下轮建议（汇总）

- **项 2（S2 EE 快分派 / S3 VU1 native）**：待 EE 调度 A/B 熔断 + VU 位级夹具补齐后逐阶段落地；`function_emitter.cpp` 离线工具链单独可编译验证。
- **项 3（反馈主线接线 + profiling）**：待 VU 夹具覆盖后接 EE 分派/调度切片/VU1 块/Present 遥测；补 `round8_profiling_feedback.txt` 实测（收敛帧数 / <200µs 帧 / ≤一核 10% 后台 / ≤2MB 缓存）。
- **项 4（FFmpeg 主线挂接）**：Q5 回执已审；待 MPEG 池取画点 / 音频 swresample 混音点 / recorder submit+截图点（Present）接入，默认关可回退手写；DLL 缺失降级只读模拟验证。
- **项 5（round6 遗留）**：CT32/CT24/CT16/CT16S 非索引槽位与 I_Z32 深度路径待页集类型对齐 + 离屏对照；V2 batcher 对照、UploadFrame/present helper 待后端接线；Ninja/sccache T0–T3 待工具链；`PS2X_FAST_ITER` 关 LTO 口径本轮已落地（默认 OFF）。
- **项 6（GL B1/B2/B3/B5/B6/B7/B8 整函数重写）**：待逐路径对齐 HEAD 成员/键口径并配离屏自检后落地；B4 UAF 加固已落地。
- 红线沿用：FMAC sticky/红旗/CLIP、延迟槽、中断、COP0、HI/LO/MULT1、上下校碰撞 suppress、VI 分支回绕、XGKICK 语义不得被快路径近似破坏；失败必须可回退精确解释器；禁止游戏名/特定地址/图元/纹理尺寸特化。

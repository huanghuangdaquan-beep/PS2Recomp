# round10 实施报告（ps2recomp，本机 i3-4170 + Intel HD4400）

口径：round6–9 改动全部保留、未提交；本轮只增量改、不删已有文件/代码/日志/产物、不 clean、不 git commit/reset/checkout；新路径默认 0 开关，保留 CPU/手写回退；不伪造 PASS，未达标如实记录。
回执状态：`dx11_work/02_agx/round10/live/` 中 reply_01 为上游 1060 瞬态拒绝（body incomplete / trunc），code_q1..q5 为空；本轮按 HEAD + round6–9 现状最小适配，未盲抄旧 ABI。

## 0. 回归基线（本轮复跑，日志 round10_reg_* / round10q5_selfcheck_*）
- vu_headless_selfcheck：PASS，failures=0（V00–V12b 128 项，oracle hash 不变）。
- ee_table_selfcheck：PASS，failures=0。
- recomp_feedback_selfcheck：PASS（4 链验证）。
- gl_selfcheck(gl1) / gl_selfcheck2 / gl_selfcheck3 / gl_selfcheck_hw / gs_compare_selfcheck / cpu_present_selfcheck：均 PASS。
- dx11_compare_selfcheck（默认关）：DIFF，gpuAccepted=4；F_ZWrite fallback=1 diff=0，I_Z32 fallback=1 zDiff=0（默认关行为与 round9 一致）。

## 1. R10-1 Z32 深度收尾（部分落地，残留未归零）
### 1.1 已落地
- DSV host 回读生命周期接线（`gs_dx11_backend.cpp`）：
  - `Sync(...)` 排干 GPU 脏页后调 `depthTarget_->ResolveDirtySlotsToHostVram()`；
  - `Present(...)` 在 hwRtResolve 同序之后调 `depthTarget_->ResolveDirtySlotsToHostVram()`。
  - 模块未就绪/粘性回退时内部直接返回 false，不影响主路径；不新增阻塞线程。
- q5 比较夹具落位编译：`smoke/gs_dx11_q5_compare_test.cpp`（include 已按 HEAD PRIVATE 目录改为 `gs_dx11_depth_target.h`），
  编译脚本 `smoke/compile_q5_compare.bat`（链接 avcodec/avformat/avutil/swscale/swresample 五库）。
  首跑 35 个 LNK2019（缺 ffmpeg 静态库），补库后链接通过。
- 增量编译：ps2_runtime 17.0s（round10q5_build_ps2_runtime.log），entryrunner 10.7s（round10q5_build_entryrunner.log），dx11_compare relink 4.9s（round10q5_build_dx11_compare.log）。

### 1.2 实测数字（`PS2X_DX11_Z32_DEPTH=1`，dx11_compare 夹具）
- I_Z32_WriteTest：accepted=1 fallback=0，edgeDiff=253，**zDiff=286**（未归零）。
- F_ZWrite：accepted=1 fallback=0，**edgeDiff=506**（cpuOnly=506，bbox=[82,96..170,154]，首差 (160,96) cpu=0x00000000 dx=0xFF604020）。
- 默认关：F_ZWrite fallback=1 diff=0；I_Z32 fallback=1 zDiff=0（回退口径未被破坏）。

### 1.3 根因自查（未闭环项）
- DSV 路径仅承接 Z24（D24_UNORM 1:1）；Z32 超 24 位尾数有损，保留 M1 UAV 整数 Z 写。当前 M1 UAV 路径不绑定 DSV，AcquireDsvSlot 槽创建/DSV 绑定仍挂在未装配的 HwRt RTV 管线，本轮未强行绑定。
- zDiff=286：HLSL 块表/列表/页地址已与 C++ `BlockTableZ32`/`ColumnTable32` 逐项核对一致；Z 顶点值 0x100000/0x200000/0x300000 在 float32 精确范围。残留差异集中在三角形边缘带，候选：VS/PS Z 重心插值打包、边缘 lane 未写被覆盖；需真机/逐像素 Z dump 进一步定位。
- F_ZWrite edgeDiff=506：zmask=false 仅改深度状态/写回，不应改变颜色覆盖；实测 bbox 比基础三角 [100,100][140,100][120,140] 更宽，dx 落到 cpu 空像素，候选：HD4400 上无 DSV 时 depthWriteEnable 的深度状态行为、PS Z 写分支 discard 口径。未改断言凑 PASS。
- 独立 q5 夹具（agx 稿）实测：A_Solid colorDiff=25699、B=25、C=215、D=136、E depthDiff=6487、F1 depthDiff=17601、F2 默认关 PASS；其 CPU 基线与既有成熟夹具（A_Solid colorDiff=0）口径不一致，仅作诊断参考，不作为回归门禁。

## 2. R10-2 Q4 FFmpeg 剩余（降级验证落地；MPEG 池/swresample 主线未深手术）
### 2.1 已落地/验证
- 缺 DLL 隔离实机验证：PATH 剔除 ffmpeg bin + `PS2X_FFMPEG_FORCE_MISSING_DLL=all`，运行 `test_ffmpeg_degrade_offline.exe`，PASS，screenshot format=png（日志 round10q45_selfcheck_ffmpeg_degrade_offline.txt）。
  未改/未删磁盘真实 DLL；探针门控：缺库时 `ipuFfmpegDecode/mpegZeroCopy/audioSwrResample/recordEnabled` 自动关闭，回退手写线性重采样参考实现，截图直存无依赖。
- 音频 swresample：`ps2_audio_resampler.cpp` + `ps2_audio_output_remapper.cpp` 已接（round9 落位），默认关、缺 swresample/失败回退手写线性；A/B 校验路径在位。

### 2.2 未落地（留档）
- MPEG 零拷贝池最小可落子集：`ps2_mpeg_frame_pool.cpp`（MpegZeroCopyPipeline 脚手架）未被 `Kernel/Stubs/MPEG.cpp` 的 convertFrame 引用；convertFrame 仍每帧 rgba vector resize。池/帧序/Flush/ClearRefBuff/Reset/Delete 清池属深手术，本轮未动。
- 音频混音点精确行号/声道/帧计数口径待真机复核；HEAD SPU2 已 48000Hz/2ch，同率同声道直通。
- 开关默认：`PS2X_MPEG_ZERO_COPY=0`、`PS2X_AUDIO_SWR_RESAMPLE=0`、`PS2X_IPU_FFMPEG_DECODE=0`、`PS2X_RECORD_MP4=0`。

## 3. R10-3 Q6 S2/S3 + D9（未落地，留档）
- S2 最小 recompiled-function 分派/查表层：HEAD `EeScheduler.cpp` 为 OS 线程调度器，无 `runSlice/lookupRecompiledFunction/invokeRecompiledFunction/runSliceBaseline`；本轮未套该线程，未新增分派表。
- S3：`ps2_vu1_core` 仍缺 `m_nativeBlockCache`/bridge/UndoLog/Stats 成员与 native 槽接线；`PS2X_VU1_NATIVE=0`。
- D9 present helper：HEAD DX11 Present 为 CPU-delegate，尚无线性 RGBA 帧源与 `presentHelper_/usePresentHelper` 配置位；`gs_dx11_present_helper.{h,cpp}` 为 round9 脚手架，未接主线。
- 既有自检未被破坏：vu_headless 128 PASS、ee_table PASS、feedback PASS（见 §0）。

## 4. R10-4 GL 余留 FAIL（根因定位；未改断言凑 PASS）
实测日志 round10q47_selfcheck_gl_b1_b8.txt（HD4400，GL 4.3）：
- B1_B2_SwizzleNonZeroFbp：diff=0xFFFFFFFF，readvram 0xFFE04020 vs 0xFF112233。
- B3_MixedRtPartialHostSync：diff=0xFFFFFFFF，redPx=0x80282800。
- B6_FlatStrip4：diff=0xFFFFFFFF。
- B5_B8_BlendAlpha：diff=2500，dstAlpha=0x40，fixR=200，**fallback=1**。
- B7_PboFbpSwitch：f2_fbp=0 f4_fbp=0，hwActive=1。
- B4_RuntimeLossNoUaf：PASS。

### 4.1 0xFFFFFFFF 哨兵根因（B1_B2/B3/B6）
- `CompareFrames` 同时断言 width/height/pixels.size() 相等。CPU `Present` 返回全宿主帧（host stride 640×512×4，`gs_cpu_backend.cpp:4627`）；GL 路径 C 双 PBO 收割返回紧矩形（clampedW×clampedH×4，`gs_gl_vram.cpp:1086`）。两者 pixels.size() 不等 → 哨兵 0xFFFFFFFF，属**夹具比较形状不一致**，先于像素正确性判定。
- 附带真实问题：B1_B2 ReadVram 取到旧纹理残留 0xFFE04020（非 RT 回读值 0xFF112233），指向非零 fbp 的 GPU→host 回拷/页集溯源未对上；B7 跨 fbp 切换后旧槽 sourceFbp 不匹配即销毁、新槽非阻塞未就绪，首帧回退 CPU（f2_fbp=0）。
- 处置：本轮未改生产 CPU/GL 后端（避免破坏 11 项通过回归）；建议下一步在夹具侧按声明 width/height 裁切宿主帧后逐像素比对，或让 GL 路径 C 回全宿主帧；ReadVram fbp 溯源与 PBO 跨源槽清理需单独 trace。
- B5_B8 双源混合：HD4400 实测 fallback=1（不支持/未放行双源混合），`PS2X_GL_DUAL_SRC_BLEND=1` 下复验仍回退；能力记录在案，保持默认 0。

## 5. R10-5 Q3 长 trace profiling 复核（落地）
见 `round10_profiling_feedback.txt`。
- 长 trace 36000 帧（含两段退化注入）：avg=4.08µs p95=4.20µs max=2298.50µs；worker idle CPU=0.00%；cache=49152B(limit 2097152)；convergence=300；switches=0 rollbacks=0；双跑哈希 0x57A7EF4DEBB5E105 一致；守卫 PASS。
- 基线 3600 帧：avg=5.37µs p95=4.20µs max=3570.50µs；哈希 0x0ED5AC82BA236A75（与 round9 一致）。
- 结论：p95/worker/缓存/收敛/切换/确定性达标；单帧 max 尖峰超 200µs 长尾未消，且缺真机游戏 trace。**暂不默认开**，保持 feedback 总闸与 fast-* 默认 0。

## 6. 开关与落点清单
| 开关 | 默认 | 落点/状态 |
|---|---|---|
| PS2X_DX11_Z32_DEPTH | 0 | depth_target 模块 + backend Sync/Present 回读接线；Z32 UAV zDiff=286、F_ZWrite edgeDiff=506 残留 |
| PS2X_MPEG_ZERO_COPY | 0 | 池脚手架在位，未接 MPEG.cpp 主线 |
| PS2X_AUDIO_SWR_RESAMPLE | 0 | resampler+remapper 已接，缺库回退手写线性 |
| PS2X_IPU_FFMPEG_DECODE | 0 | 探针门控，缺库自动关 |
| PS2X_RECORD_MP4 | 0 | Recorder 门控 |
| PS2X_VU1_NATIVE | 0 | core 成员/native 槽未接线 |
| PS2X_GL_DUAL_SRC_BLEND | 0 | HD4400 fallback=1 |
| feedback 总闸 / PS2X_RECOMP_FAST_* | 0 | profiling 六项达标，max 尖峰未消，暂不默认开 |

## 7. 未解决风险（留档，勿写成已确认）
- Z32 zDiff=286、F_ZWrite edgeDiff=506 根因未定位；需逐像素 Z/覆盖 dump + 真机对照。
- GL 夹具比较形状不一致修复、ReadVram 非零 fbp 溯源、PBO 跨 fbp 槽清理未做。
- MPEG 零拷贝池主线接入、音频混音点/声道/帧计数真机口径未复核。
- Q6 S2 分派表、S3 core 成员/bridge/UndoLog/Stats、D9 present helper 主线集成未做。
- 既有 DIFF 未处理：G_CT16 colorDiff=1126、H_CT16S edgeDiff=1168/colorDiff=0。
- 回执通道 1060 瞬态失败，code 为空；以上 Q3/Q4/Q5/Q6 细节待回执补齐后复审。

## 8. 产物绝对路径
- 报告：`C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round10_impl_report.md`
- profiling：`C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round10_profiling_feedback.txt`
- 构建日志：`...\round10q5_build_ps2_runtime.log`、`round10q5_build_entryrunner.log`、`round10q5_build_dx11_compare.log`、`round10q5_build_profiling_long.log`、`round10q5_build_q5_compare.log`
- 自检日志：`...\round10_reg_*.txt`、`round10q5_selfcheck_dx11_off.txt`、`round10q5_selfcheck_dx11_z32.txt`、`round10q5_selfcheck_q5_compare_off.txt`、`round10q47_selfcheck_gl_b1_b8.txt`、`round10q45_selfcheck_ffmpeg_degrade_offline.txt`、`round10q5_selfcheck_profiling_baseline.txt`、`round10q5_selfcheck_profiling_long.txt`
- 新增 smoke：`...\smoke\gs_dx11_q5_compare_test.cpp`、`compile_q5_compare.bat`、`recomp_feedback_profiling_long.cpp`、`compile_feedback_profiling_long.bat`（及对应 .obj/.exe）

## 9. round10b 续跑（Neon High 回执，Q1→Q4→Q3(S2→S3→D9)→Q2→Q5）

口径：按 HEAD + round6–9 现状最小适配，不盲抄；上轮已接的 DSV 脏槽回读等保留对齐；新路径默认 0 开关 + CPU/手写回退；未改断言凑 PASS。

### 9.1 Q1 Z32/F_ZWrite（已落地复测）
- 改动：`gs_uav_common.hlsl` 八个 DS 函数中间量加 `precise`；`gs_uav_ps.hlsl` 钳位阈值改 `4294967296.0f`、ds.y 精确拆解、负权重 saturate；`gs_dx11_backend.cpp` `useFullBboxQuad` 联动 `enableZ32Depth`；保留上轮 Sync/Present `ResolveDirtySlotsToHostVram`。
- 编译：ps2_runtime 首编（round10b_q1_build_ps2_runtime.log）、entryrunner（round10b_q1_build_entryrunner.log，刷新 staged shader）、dx11_compare relink（round10b_q1_build_dx11_compare.log）。
- 实测（`PS2X_DX11_Z32_DEPTH=1`，round10b_q1_selfcheck_dx11_z32.txt）：
  - F_ZWrite：accepted=1 fallback=0 **edgeDiff=0** colorDiff=0 bothSame=1600 → PASS。
  - I_Z32：accepted=1 fallback=0 edgeDiff=0 colorDiff=0 bothSame=800 **zDiff=4**（残留 4 个边界 Z 像素，未归零，如实记录）。
  - 默认关：fallback=1 diff=0/zDiff=0（回退口径未破坏）。
- 既有残留（非本轮回归）：B_Textured_CT32 colorDiff=800、G_Solid_CT16 colorDiff=1154、H_Solid_CT16S edgeDiff=1198。
- 未移植：q15 完整 DSV Acquire/Bind 闭环（仅服务 HwRt+Z24，当前 M1 UAV Z32 路径不依赖）；q01–q17 其余 backend 函数体替换未引入。

### 9.2 Q4 GL 余留 FAIL（后端补丁落地；部分用例仍 FAIL，如实留档）
- 改动（已入树）：`gs_gl_vram.h/.cpp` TryHarvest 出参 + 跨源弃槽清 width/height + 公开 DiscardPendingPresentReadbacks；`gs_gl_config.h/.cpp` 新增 `pboCrossSourceBlockingHarvest`（env `PS2X_GL_PBO_CROSS_SOURCE_SYNC`，默认 0）；`gs_gl_shaders.cpp` colclamp=0 分支 fract 改 `mod(floor(c255),256.0)/255.0` + 双源探针 stderr 打印；`gs_gl_hw_backend.cpp` Path A/B 加 Discard，Path C 加 RT 尺寸几何校验/阻塞条件/回退回填。
- 双源判定：HEAD `gs_gl_shaders.cpp:378` 已用 `0x88FC` 探针，`useDualSrcFs` 门控在位；回执 q09 独立 device 侧 helper 判定冗余，未重复引入。
- 编译：ps2_runtime 17.9s（round10b_q4_build_ps2_runtime.log）、二次 4.5s（round10b_q4_build_ps2_runtime2.log）；各 smoke relink 见 round10b_q4_build_*.log。
- 实测 HD4400 GL 4.3.0 Build 20.19.15.4531（三组：默认 / 跨源 CROSS_SRC=1 / 双源 DUAL_SRC=1）：
  - B7_PboFbpSwitch：`f2_fbp=16 f4_fbp=0 hwActive=1` **PASS**；B4_RuntimeLossNoUaf：`deviceLost=1 hwActive=0` **PASS**（三组一致）。
  - B1_B2_SwizzleNonZeroFbp：diff=65536，readvram `0xFFE04020 vs 0xFF112233` FAIL；B3_MixedRtPartialHostSync：diff=65536 redPx `0x802828FF` FAIL；B6_FlatStrip4：diff=98304 FAIL；B5_B8_BlendAlpha：diff=2500 dstAlpha=0x40 fixR=200 fallback=1 FAIL。
  - 双源探针：`MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=1 dualSource=1`（HD4400 能力支持）；B5_B8 在双源下仍 fallback=1、diff=2500。
- 关键诊断：FIRSTDIFF @(0,0) CPU=(00,00,00,FF) GL=(00,00,00,00)，GL 收割帧 alpha/RGB 全 0；B3 红三角 R=255 落到 B 通道（疑似通道序/RT 写回）。B1_B2/B3/B6 全像素失配为**既有更深层 GL PBO/RT 写回问题**（round8b 起历次日志同型 FAIL），本轮未定位根因；B5_B8 2500 为 UNORM8 ±1 LSB 混合量化偏差。
- 夹具适配：CPU Present 产 640×512 宿主缓冲（result.w/h 仅显示矩形，行步长 640），GL 收割为紧矩形；`CompareFrames` 改按声明 w×h 逐行比对并加 FIRSTDIFF 打印。
- 回归（relink 后）：gl_selfcheck(hw) PASS、selfcheck2 ready、selfcheck3 PASS、gs_compare PASS、cpu_present pixel_match PASS。
- 双源默认开结论：能力探针=1，但混合 parity 未闭合（2500 diff），**保持默认 0**。

### 9.3 Q3 S2/S3/D9（S2 落地；S3/D9 留档）
- **S2 EeFastDispatchTable（已落地）**：新文件 `ps2_runtime/include/runtime/ee_fast_dispatch_table.h`、`src/lib/ee_fast_dispatch_table.cpp`（自包含 4096 槽、代数失效、stats）；CMakeLists 在 feedback 后注册；`ps2_runtime.h` 加访问器/成员；`ps2_runtime.cpp` 门控 `PS2X_RECOMP_FAST_DISPATCH`（读 `GetEeRecompConfigOnce().fastDispatch` 且 kill-switch 未跳闸），`replaceFunction` 失效槽位、`hasFunction/lookupFunction` 先查 S2、`notifyEeCodeModified` 全表失效、`initialize` setEnabled。默认关时与 HEAD 逐项等价。
- 独立 smoke `ee_fast_dispatch_smoke.cpp`（表-only，不依赖 PS2Runtime）：`[PASS] ee_fast_dispatch_smoke`。
- 回归：ee_table_selfcheck PASS failures=0；recomp_feedback_selfcheck PASS（4 链）；vu_headless PASS failures=0（V12b hash `0x68be8e93b860bb2b`）；dx11_selfcheck device OK。
- 编译：ps2_runtime 265.3s（含 CMake 重配 + 新 TU ee_fast_dispatch_table.cpp，round10b_q3_build_ps2_runtime.log）；ee_dispatch smoke 构建成功。
- **S3 VU1 Pimpl NativeState + native 槽接线：未落地，留档**。回执 q09–q15（q14 为 15.8KB 完整 bridge/entry 接线）与 HEAD 现有方法签名/守卫对齐风险高；HEAD `ps2_vu1_core.cpp` 1724–1743 为空 native 钩子。落地前需核对 `ps2_vu1.h` 成员布局、`ps2_vu1_native_blocks.h` 类型签名、`ps2_vu1_safety_guards.h` UndoLog API（BeginRun/RecordBeforeWrite/Commit/RollbackAndReturnFalse/RecordedQwordCount/IsActive，无 Reset）。默认 `PS2X_VU1_NATIVE=0`；vu_headless 128 PASS 基线保持绿色。
- **D9 DX11 present helper：未落地，留档**。回执 q16–q23 落点 `gs_dx11_config.h`/`gs_dx11_backend.{h,cpp}`；开关 `PS2X_DX11_PRESENT_HELPER` 默认 0，关时走原 CPU-delegate。一期仅封装自检（SSE2 全不透明探测、epoch+signature 缓存复用、宽度收缩/尾行清零校验）。

### 9.4 Q2 FFmpeg 零拷贝 / 音频 swresample / 缺库降级（音频落地；MPEG 池留档）
- 音频 swresample 混音点（已落地）：以回执成品替换 HEAD `ps2_audio_resampler.h/.cpp`、`ps2_audio_stream.cpp`（HEAD 原版已备份到 `dx11_work/03_impl/backup_round10b_q2/`）；`ps2_ffmpeg_config.h` 新增 `audioHostSampleRate`（env `PS2X_AUDIO_HOST_RATE`，默认 0=48000Hz），`config.cpp` 解析。同率同声道且未开 AB 时直通 no-op；`PS2X_AUDIO_SWR_RESAMPLE=1` 走 swr，失败/熔断回退手写线性；`PS2X_AUDIO_SWR_AB_VERIFY=1` 每块对照帧计数/能量比/RMS 峰值，超阈值当块回退并熔断 `swrFallbackLocked`。
- 缺库降级离线自检：`test_ffmpeg_degrade_offline.exe` PASS，screenshot format=png（round10b_q2_selfcheck_degrade_offline.txt）。探针注入缺库时 `ipuFfmpegDecode/mpegZeroCopy/audioSwrResample/recordEnabled` 自动关闭；`recordThreads` 钳 2；截图直存无依赖。未改/未删磁盘真实 DLL。
- 编译：ps2_runtime 25.9s（round10b_q2_build_ps2_runtime.log）；degrade 编译（round10b_q2_build_compile_degrade.log）。
- **MPEG 零拷贝最小子集：未落地，留档**。回执 q02–q05（合计约 49KB 函数级替换，接 `MpegFfmpegDecoder::feed`）针对 102KB 已演进的 HEAD `Kernel/Stubs/MPEG.cpp`，本轮未盲抄；`ps2_mpeg_frame_pool.cpp` 脚手架在位但未被 MPEG stub 引用。空目录/PATH 隔离降级以探针门控（`PS2X_FFMPEG_FORCE_MISSING_DLL`）验证；静态链接 ffmpeg 时进程启动即解析导入 DLL，无法在不破坏 loader 的前提下做真实 DLL 剥离隔离。
- 默认关回归：音频开关 0 时 submit 直推 ring，与 HEAD 基线逐项一致；Q2 改动后 ee_table/vu_headless/cpu_present/gs_compare/feedback/GL 系列回归绿（见 §9.5）。

### 9.5 Q5 长 trace + 内存/槽位滞留修复（修复落地；max 尖峰未闭合）
- 修复（recomp_feedback.cpp）：
  1) 新增 `detachOwnedArtifact(rawPtr)`：淘汰/降级/代码失效摘出的产物从 `ownedArtifacts_` 移入 `retiredArtifacts_`，下一提交安全点释放；接入 RecordBlockFallback 降级、evictLruPromotedIfNeeded、NotifyCodeInvalidated 三处。
  2) 旧 epoch 高命中槽位滞留：findOrInsertEntry 驱逐条件改“staleEpoch 槽位无条件可驱逐”，不再等 hitCount 衰减到 <4。
- 只读 trace 采集器：`recomp_feedback_trace.{h,cpp}` 作为独立模块编进 ps2_runtime（CMakeLists 注册），默认关、未接热路径；`TraceFrameRecord` 48B / `TraceBlockRecord` 40B 静态断言（回执原稿帧记录多一字段致 52B，已按 48B 裁掉 gsReadbackBytes 诊断位）。
- 编译：ps2_runtime 58.7s（round10b_q5_build_ps2_runtime.log）、trace 重配 42.1s + 6.9s（round10b_q5_build_trace.log / trace2.log）；feedback selfcheck 与 long smoke relink（round10b_q5_build_compile_feedback*.log）。
- 36000 帧长 trace 实测（round10b_q5_selfcheck_long_trace.txt，墙钟 385.6s，EXIT=0）：convergence=300（≤600）；avg=5.47µs（<25）；p95=4.70µs（<200）；**max=9793.50µs（>2000，未达标）**；worker idle CPU=0.00%（<1%）；cache=49152B（limit 2097152）；switches=0 rollbacks=0；双跑哈希 `0x57A7EF4DEBB5E105` 一致；policy_guards=PASS status=PASS。详见 `round10_profiling_feedback.txt`。
- 回归（relink 后）：ee_table PASS failures=0；vu_headless PASS failures=0；feedback PASS 4 链；cpu_present pixel_match PASS；gs_compare PASS；selfcheck2 ready；selfcheck3 PASS；gl_selfcheck_hw PASS；b1_b8 B7/B4 PASS，B1_B2/B3/B6/B5_B8 维持 §9.2 已知 FAIL。
- 默认开结论：七项达标，缓存稳定 49152B 未随长跑膨胀；但 max 尖峰未压下且缺真机 trace，**保持 feedback 总闸与 `PS2X_RECOMP_FAST_DISPATCH` 等默认 0**。

### 9.6 未解决风险（汇总）
- Q1：I_Z32 残留 4 边界 Z 像素；B/G/H 既有颜色/边覆盖差异；DSV Acquire/Bind 闭环未移植。
- Q4：GL 收割帧全 0、B3 通道序/RT 写回、B1_B2 ReadVram fbp 溯源未定位；B5_B8 LSB 量化偏差；双源 parity 未闭合。
- Q3：S3 VU1 Pimpl/bridge/UndoLog/Stats/native 槽接线未做；D9 present helper 未做。
- Q2：MPEG 零拷贝池主线未接；音频混音点/声道/帧计数缺真机口径；真实 DLL 剥离隔离不可在静态链接下验证。
- Q5：单帧 max 尖峰 9793.50µs（上轮 2298.50）根因未定位；合成 trace 未覆盖真机高频 EE/VU1 占用；trace 采集器尚未挂钩 Present 帧边界。

### 9.7 本轮新增/改动源码落点
- Q1：`ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl`、`gs_uav_ps.hlsl`、`gs_dx11_backend.cpp`。
- Q4：`ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h`、`src/lib/.../gs_gl_config.cpp`、`gs_gl_vram.h/.cpp`、`gs_gl_shaders.cpp`、`gs_gl_hw_backend.cpp`。
- Q3 S2：`ps2xRuntime/include/runtime/ee_fast_dispatch_table.h`、`src/lib/ee_fast_dispatch_table.cpp`（新）、`ps2_runtime.h`、`ps2_runtime.cpp`、`CMakeLists.txt`。
- Q2：`ps2xRuntime/include/runtime/ps2_audio_resampler.h`、`src/lib/ps2_audio_resampler.cpp`、`src/lib/ps2_audio_stream.cpp`、`include/runtime/ps2_ffmpeg_config.h`、`src/lib/ps2_ffmpeg_config.cpp`；HEAD 原版备份 `dx11_work/03_impl/backup_round10b_q2/`。
- Q5：`ps2xRuntime/src/lib/recomp_feedback.cpp`、`include/runtime/recomp_feedback.h`、`include/runtime/recomp_feedback_trace.h`、`src/lib/recomp_feedback_trace.cpp`（新）、`CMakeLists.txt`。

## 9.8 round10c 定向收尾（Q5 尖峰定位 / Q1 四像素 dump / Q4 几何对齐回归 / Q3 S3 VU1 native / D9·Q2 子集）

### 9.8.1 Q5 max 尖峰 top-N 定位
- 改动：smoke `smoke/recomp_feedback_profiling_long.cpp` 加 FrameRec（frame/overhead/tick/commit/degraded/committed/stage），帧内拆 `RecordFrameAndTick(tick)` 与 `CommitReadyPromotionsOnMainThread(commit)` 两段计时并输出 top10。**引擎排空 cadence 未改**。
- 实测 36000 帧（`round10c_q5_selfcheck_long_trace.txt`，EXIT=0）：**avg=5.85µs、p95=4.70µs、max=21649.60µs**；convergence=300；promoted=12；cache=49152B（≤2MiB）；worker idle=0.00%；switches=0；rollbacks=0；hash_run1=hash_run2=`0x57A7EF4DEBB5E105` match=YES；policy_guards=PASS。
- top10 归属（tick_us / commit_us，deg=no committed=no）：#28604 late 21320.90/328.70；#31017 late 17043.60/0.30；#22244 mid 3180.60/0.30；#08820 early 2987.90/0.70；#25139 late 2892.90/0.30；#27960 late 1903.40/0.50；#26141 late 1596.60/0.40；#26107 late 1237.10/0.30；#28380 late 1063.70/0.40；#23654 mid 1018.20/0.30。
- 根因判定：尖峰全部落在 tick_us（RecordFrameAndTick 内部），commit_us 仅 0.3–328.70µs；无退化注入帧、无 committed 帧。候选：每 60 帧窗口聚合排序、每 300 帧 aging decay 扫 4096 槽、热点/驱逐扫描。“后台唤醒/提交排空抖动→排空改固定节拍（每 256 帧）”假设被实测否证，故未动 cadence。**max <2000µs 结论：未达标**；p95 未被带高（4.70µs）。

### 9.8.2 Q1 I_Z32 残留 4 像素 dump
- 改动：smoke `smoke/dx11_compare_selfcheck.cpp` 加 ZPix / CompareResult.zPix / 明细打印（`round10c_q1_selfcheck_z32_dump.txt`，EXIT=4）。三角形顶点 (100,100)(140,100)(120,140)，bbox x[100,140] y[100,140]。
- 4 像素**全部 inBbox=yes（三角形内部，非边缘/MSAA/钳位）**，两侧 ±1 LSB：
  - (120,109) cpu=`0x001DE667` dx=`0x001DE666`
  - (120,114) cpu=`0x0020E667` dx=`0x0020E666`
  - (122,123) cpu=`0x00271999` dx=`0x0027199A`
  - (127,123) cpu=`0x00291999` dx=`0x0029199A`
- 判定：CPU 定点 vs GPU float32 的 Z 插值舍入模式差异（内部 1 LSB 量化差），非覆盖 bug。未改共享精度（贸然改有改 accepted 行为风险）。同跑其余用例：A_Solid PASS、B_CT32 colorDiff=800、C/D/E fallback=1 PASS、F_ZWrite PASS、G_CT16 colorDiff=1154、H_CT16S edgeDiff=1198（既有残留）。

### 9.8.3 Q4 GL B1_B2/B3/B6 几何对齐与回归
- 复核夹具 CompareFrames 已按 Present 显示矩形 `min(a.width,b.width)×min(a.height,b.height)` 逐行比对，CPU 宿主 640 步长 vs GL 紧矩形 stride 口径已对齐；本轮未再改夹具几何。
- 三组（default / `PS2X_GL_PBO_CROSS_SOURCE_SYNC=1` / `PS2X_GL_DUAL_SRC_BLEND=1`）复测数字一致：
  - **B1_B2**: diff=65536，readvram GL=`0xFFE04020` vs CPU=`0xFF112233` → FAIL。
  - **B3**: diff=65536，redPx=`0x802828FF` → FAIL。
  - **B6**: diff=98304 → FAIL。
  - **B5_B8**: diff=2500，dstAlpha=0x40 fixR=200 fallback=1（CPU 回退）→ FAIL；探针 `0x88FC=1 dualSource=1`。20min 内未闭合根因，如实留档 fallback=1。
  - B7 PASS、B4 PASS 维持。
- 回归（relink 后，`round10c_reg_*.txt`）：gl_selfcheck PASS；gl_selfcheck2 ready；gl_selfcheck3 PASS；gl_selfcheck_hw PASS；gs_compare PASS；cpu_present pixel_match PASS。

### 9.8.4 Q3 S3 VU1 native Pimpl 落地
- 改动：
  - `ps2xRuntime/include/runtime/ps2_vu1.h`：前向声明 `Vu1NativeRunStats`；`~VU1Interpreter()`；`nativeStats()`；私有 NativeState Pimpl / `m_native` / `m_microCodeGeneration` / `m_vuData` + `hasPendingFmacOrDivOrEfuPipeline()` / `hasPendingXgkick()` / `ensureNativeState()` / `tryExecuteNativeBlock(...)`。
  - `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`：include `ps2_vu1_native_blocks.h` + `runtime/recomp_runtime_gate.h` + `<atomic>`；NativeState（块缓存 / UndoLog / Stats / inFlight / 粘性熔断）；`compileOrLookupBlock`、`ExecuteCompiledPairBridge`、`nativeStats/ensureNativeState/hasPending*/tryExecuteNativeBlock`；`run()` 内 native 槽 while 循环。
- 开关 `PS2X_VU1_NATIVE` 默认 0：off 时 `m_native=nullptr`，零 512KB 块缓存，行为不变。
- 自检：vu_headless **off** PASS failures=0（128 PASS，hash `0x68be8e93b860bb2b`，`round10c_q3_vu_headless_off.txt`）；**native1** 同跑 PASS failures=0（同 hash，`round10c_q3_vu_headless_native1.txt`）。ee_table PASS failures=0（`round10c_q3_ee_table_selfcheck.txt`）；recomp_feedback 4 链 verified（`round10c_q3_recomp_feedback_selfcheck.txt`）。
- HEAD 原版备份：`dx11_work/03_impl/backup_round10c_q3/`（ps2_vu1.h、ps2_vu1_core.cpp）。

### 9.8.5 D9 present helper / Q2 MPEG 零拷贝子集
- **D9（已落地一期封装/自检接线）**：`include/runtime/gs/dx11/gs_dx11_config.h` 加 `usePresentHelper`（env `PS2X_DX11_PRESENT_HELPER` 默认 0）；`src/lib/gs/dx11/gs_dx11_config.cpp` 加 env 解析；`include/runtime/gs/dx11/gs_dx11_backend.h` 前置声明 `GSDx11PresentHelper`/`PresentHelperStats`、`PresentHelperStats()` 声明、`std::unique_ptr` 成员 `presentHelper_`（Pimpl，避免头文件跨目录引 src 头）；`src/lib/gs/dx11/gs_dx11_backend.cpp` include present_helper.h，Reset 懒构造并 `presentHelper_->Reset()`，Present 内 helper 阶段，`PresentHelperStats()` 内联定义。默认 0 直走 CPU-delegate，零额外拷贝与行为漂移；helper 实现（SSE2 全不透明探测 / epoch+signature 复用 / 收缩列与尾行清零）HEAD 已存在。dx11_compare off 复测无新增崩溃（EXIT=4 仅既有 I_Z32 4 像素残留，`round10c_q4_dx11_compare_d9off.txt`，smoke relink errors=0）。
- **Q2 MPEG 零拷贝（未落地 decoder feed 桥接）**：HEAD 已含 `ps2_mpeg_frame_pool.{h,cpp}` 的 `MpegZeroCopyPipeline` 与配置 `mpegZeroCopy`（`PS2X_MPEG_ZERO_COPY` 默认 0），但 `Kernel/Stubs/MPEG.cpp` 的 feed 尚未接该 pipeline；本轮未动 102KB 主线逻辑，留待下一轮。

### 9.8.6 编译耗时（`round10c_build_*.log`，均 EXIT=0 / errors=0）
- ps2_runtime S3 首轮 372.5s（`round10c_build_ps2_runtime.log`）；ps2_runtime D9 初版 147.1s；D9 Pimpl 修正后 40.3s（`round10c_build_ps2_runtime_d9fix.log`）。
- smoke relink：b1_b8 9.6s；vu_headless 13.1s（final）；ee_table 12.4s（final）；feedback 35.7s（final）；dx11_compare D9 修正 15.6s（`round10c_build_dx11_compare_d9fix.log`）。

### 9.8.7 未解决项
- Q5：max 21649.60µs 未压到 2000µs 内；根因在 tick 内部排序/老化/扫描，需真机负载下复测。
- Q1：4 内部像素 ±1 LSB 舍入差，未对齐共享 Z 插值舍入精度。
- Q4：B1_B2/B3/B6 全帧失配、B5_B8 2500 LSB 未闭合；GL 收割帧全 0 / 通道序 / RT 写回溯源待续。
- Q2：MPEG decoder feed 零拷贝桥接未接。

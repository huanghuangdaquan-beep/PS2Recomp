# round10 总汇总（子代理1 审计 → 子代理2 agx 五题 → 子代理3 三轮落地实测）

工作区：`C:\Users\nb\Desktop\ps2recomp`（feat/dx11-gs-backend @ `0681ef2`，round6–10 改动全部未提交、开关默认 0）。目标机：i3-4170 2C4T + HD4400 + 12GB DDR3。未 commit/clean/删任何已有文件，HEAD 原版备份在 `03_impl\backup_round10b_q2\`、`backup_round10c_q3\`。

## 逐项结果

### 1) Z32 深度收尾 —— 大部分达成，I_Z32 仅剩 4 像素 1 LSB
- 落地：`AcquireDsvSlot`/`ResolveDirtySlotsToHostVram` 已接进 DX11 `Sync`/`Present`（`gs_dx11_backend.cpp`）；HLSL DS 函数加 `precise`、钳位常量改为 `4294967296.0f` + 权重 saturate、bbox 联动 Z32（`gs_uav_common.hlsl`/`gs_uav_ps.hlsl`）；`smoke\gs_dx11_q5_compare_test.cpp` 按 HEAD include 落位编译通过。
- 实测 `PS2X_DX11_Z32_DEPTH=1`：
  - **F_ZWrite：edgeDiff 506 → 0 PASS**（colorDiff=0，bothSame=1600）
  - **I_Z32：zDiff 286 → 4**（四像素 (120,109)/(120,114)/(122,123)/(127,123)，均 bbox 内部、±1 LSB，判定为 CPU 定点 vs GPU float32 Z 插值舍入差，未改共享精度）
- 默认关基线不变：F_ZWrite fallback=1 diff=0；I_Z32 fallback=1 zDiff=0。既有残留 B_CT32 colorDiff=800、G_CT16 1154、H_CT16S edgeDiff=1198 未动。

### 2) Q4 FFmpeg 剩余 —— 音频/降级落地，MPEG 零拷贝池未接
- 音频：以回执替 `ps2_audio_resampler.*`/`ps2_audio_stream.cpp`，`ps2_ffmpeg_config` 增 `audioHostSampleRate`（`PS2X_AUDIO_HOST_RATE`，默认 0=48000）。同率直通 no-op；`PS2X_AUDIO_SWR_RESAMPLE=1` 走 swresample，失败回退手写线性；`PS2X_AUDIO_SWR_AB_VERIFY=1` 每块 AB 对照，超阈值熔断。默认 0。
- DLL 缺失降级：`PS2X_FFMPEG_FORCE_MISSING_DLL` 门控（空目录/PATH 隔离验证，不删不改真实 DLL），探针触发缺库时 `ipuFfmpegDecode/mpegZeroCopy/audioSwrResample/recordEnabled` 自动关闭、`recordThreads` 钳 2、截图直存 png，`test_ffmpeg_degrade_offline` PASS。注：静态链接 ffmpeg 时进程启动即解析导入 DLL，无法在不破坏 loader 前提下做真实 DLL 剥离隔离。
- **未落地**：MPEG 零拷贝池 (`ps2_mpeg_frame_pool`) 未接 `Kernel/Stubs/MPEG.cpp` 的 feed/`convertFrame`（102KB 已演进主线 + 回执 q02–q05 49KB 函数级替换，未盲抄）。

### 3) Q6 S2/S3/D9 —— S2、S3、D9 全部落地（D9 一期）
- **S2 `EeFastDispatchTable`**：新 `ee_fast_dispatch_table.h/.cpp`（4096 槽、代数失效、stats），接 `ps2_runtime.cpp` 的 `replaceFunction`/`hasFunction`/`lookupFunction`/`notifyEeCodeModified`/`initialize`，门控 `PS2X_RECOMP_FAST_DISPATCH`（默认 0 等价 HEAD）。`ee_fast_dispatch_smoke` PASS，`ee_table_selfcheck` failures=0。
- **S3 VU1 native**：`ps2_vu1.h`/`ps2_vu1_core.cpp` Pimpl 补 native 成员/bridge/UndoLog/Stats，`PS2X_VU1_NATIVE` 默认 0 行为不变；`vu_headless_selfcheck` off 与 native=1 均 **V00–V12b 128 PASS / 0 FAIL**（hash `0x68be8e93b860bb2b`）。
- **D9 present helper**：`PS2X_DX11_PRESENT_HELPER` 默认 0，Present 内 helper 阶段接入；默认关 dx11_compare 无回归。
- 回归：ee_table PASS、feedback 4 链 PASS、vu_headless 128 PASS、dx11 device OK。

### 4) GL 余留 FAIL —— B7/B4 已 PASS，B1_B2/B3/B6/B5_B8 仍 FAIL（根因已定位，未改断言）
- 已 PASS：**B7**（f2_fbp=16 f4_fbp=0 hwActive=1）、**B4**（deviceLost=1 hwActive=0）。
- 仍 FAIL：B1_B2 diff=65536（readvram `0xFFE04020` vs `0xFF112233`）；B3 diff=65536（redPx `0x802828FF`）；B6 diff=98304；B5_B8 diff=2500（fallback=1，走 CPU 回退）。双源探针 `0x88FC=1 dualSource=1`（HD4400 支持），但混合 parity 差 2500 未闭合 → **保持默认 0**。
- 回归：gl_selfcheck PASS、selfcheck2 ready、selfcheck3 PASS、gl_hw PASS、gs_compare PASS、cpu_present pixel_match PASS。

### 5) Q3 长 trace 复核 —— 7 项达标，max 尖峰未闭合 → 暂不默认开
- 36000 帧 + 退化注入（`recomp_feedback_profiling_long.cpp`）：convergence=300（≤600 达标）；avg=5.85µs（<25 达标）；p95=4.70µs（<200 达标）；**max=21649.60µs（>2000 未达标）**；worker idle CPU=0.00%；cache=49152B（限 2MiB）；switches=0/rollbacks=0；双跑 hash `0x57A7EF4DEBB5E105` 一致；policy_guards=PASS。
- 尖峰定位：top10 全落 tick_us（commit_us 0.3–328.70µs），无退化帧/无 committed → 根因在 `RecordFrameAndTick` 内部，非后台唤醒；代码上 scan 仅 256/4096 项，不排除 2C4T 下主线程被抢占的墙钟抖动，待隔离环境复测。
- 修复落地（`recomp_feedback.cpp`）：`detachOwnedArtifact` 三处释放（淘汰/降级/失效）+ 旧 epoch 槽位无条件可驱逐；`recomp_feedback_trace` 只读采集器编进 ps2_runtime（默认关未挂钩）。
- 结论：**feedback 总闸与 `PS2X_FEEDBACK_*`/`PS2X_RECOMP_FAST_DISPATCH`/`PS2X_VU1_NATIVE`/`PS2X_DX11_PRESENT_HELPER` 均保持默认 0**。

### 6) 其余：CT16/CT16S 既有 DIFF 未处理（G_CT16 colorDiff 1154、H_CT16S edgeDiff 1198）。

## 编译耗时（只编受影响目标，均 EXIT=0）
S3 ps2_runtime 372.5s；D9 后续 40.3s；smoke relink b1_b8 9.6s / vu_headless 13.1s / ee_table 12.4s / feedback 35.7s / dx11_compare 15.6s；前期 Q1/Q2/Q3/Q4/Q5 各 4.5–265.3s。

## 日志索引（均 `dx11_work\03_impl\`）
`round10_impl_report.md`（§9.1–§9.8）、`round10_profiling_feedback.txt`、`round10c_q5_selfcheck_long_trace.txt`、`round10c_q1_selfcheck_z32_dump.txt`、`round10b_q4_selfcheck_b1_b8_{default,crosssrc,dualsrc}.txt`、`round10b_q*_selfcheck_*.txt`、`round10c_*`；agx 回执 `dx11_work\02_agx\round10\live\reply_0{1..5}_*.md` 与 `code_q1..q5\`。
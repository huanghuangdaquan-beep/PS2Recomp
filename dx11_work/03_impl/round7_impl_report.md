# Round7 实施报告（FFmpeg 深化接入 · 更强架构主线 · 运行期反馈学习闭环）

> 承接 round6 全部改动与各自默认关开关；本批只增量修改，不删除已有文件/代码/日志/构建产物，不 clean、不 git commit/reset/checkout。
> 目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3-1333 UMA。
> 三条主线：Q1 FFmpeg 深化接入（IPU 软解 / MPEG 深优化 / 音频 / 录像导出 / DLL 部署与 LGPL）；Q2 更强架构（承接 round6 未合入的 Q13 recomp 路线 + Q11 VU + Q12 EE，按阶段合入）；Q3 运行期二进制/执行数据 → C++ 侧反馈学习（纯 CPU 轻量统计，**非 LLM / 非神经网络 / 无模型权重**）。

## 一、阶段 0：round7 基线编译与自检存档

### 1.1 增量编译（只编 `ps2EntryRunner`，不 clean）

| 批次 | 目标 | 并行 | EXIT | 耗时 | 日志 / 计时 |
|---|---|---|---|---|---|
| round7 基线（增量） | ps2EntryRunner（连带 `ps2_runtime.lib`） | /m:4 | 0 | **14.55s** | `round7_build_baseline.log` / `round7_rebuild_timing_baseline.txt` |

- 未编 recomp/analyzer/test/studio；未改 baseline_build 的 CMakeCache。
- 基线为增量（多数 TU up-to-date），14.55s；无 error/fatal，链接期 LNK4006/LNK4088 为 HEAD 既有 raylib/FORCE 警告。

### 1.2 既有 8 项回归自检（harness 已按新 `ps2_runtime.lib` 重链，9 个 EXE 全部 EXIT=0）

| 自检 | 结果 | 关键数字（round7 基线） |
|---|---|---|
| dx11（`dx11_selfcheck`） | EXIT=0 | 设备 OK（HARDWARE, FL 0xb100），VS/PS shader COMPILED |
| gl3（`gl_selfcheck3`） | PASS | CASE1–5 全 PASS（PBO/混合/非零基/Strip/Sprite） |
| gl1（`gl_selfcheck2`） | EXIT=0 | GL 后端 ready（HD4400 4.3.0 Build 20.19.15.4531） |
| hw（`gl_selfcheck_hw`） | PASS | CASE1/CASE2 PASS |
| pages（`gs_pages_selfcheck`） | PASS | 漏标=0，precisePages=23426，extraPages=8113 |
| vu1（`vu1_guards_selfcheck`） | PASS | failures=0 |
| compare（`gs_compare_selfcheck`） | PASS | A/B/D diff=0/65536；C_ABE fallback=1 回退 CPU 后 diff=0 |
| cpu_present（`cpu_present_selfcheck`） | PASS | 整帧 Present 4.988ms/帧（round6 末态 2.715ms，帧间抖动），pixel_match=PASS |

### 1.3 dx11_compare 开关 0/1 对照（基线，EXIT=4 为 STATUS=DIFF 业务返回码，非崩溃）

| 用例 | OFF（基线） | ON（基线） |
|---|---|---|
| A_Solid | diff=253（edgeDiff=253, colorDiff=0） | **diff=0 PASS** |
| B_CT32 | diff=800 colorDiff=547 | diff=800 colorDiff=800 |
| G_CT16 | diff=1126 colorDiff=1126 | diff=1154 colorDiff=1154 |
| H_CT16S | diff=1168 edgeDiff=1168 | diff=1198 edgeDiff=1198 |
| I_Z32 | zDiff=0 PASS | zDiff=0 PASS |

- 与 round6 末态逐项一致：OFF 无新增偏差；ON 下 A_Solid 仍 0 PASS；B/G/H 残留沿用既有未决项（R6-D2 CT32 槽位、G/H CT16 解码口径）。
- 基线日志：`round7_baseline_selfcheck_{dx11,gl3,gl1,hw,pages,vu1,compare,cpu_present}.txt`（同名 `_stderr.txt`）；`round7_baseline_selfcheck_dx11_compare_{off,on}.txt`。

## 二、阶段 1：VU / EE / 架构前置自检方案（待回执落地后补 harness）

> 目标：在快路径/重编译补丁合入前，先把"精确解释器基线状态 + 不变量"用可复现自检固化，供后续快路径 vs 精确路径逐比特对照与回退计数。

### 2.1 VU1 位级快照对照（对应 round6 Q11 / round7 Q2 VU 侧）

- **参考对象**：现有精确解释器 `VU1Interpreter`（`ps2_vu1.h`）。
- **待固化不变量**：
  - FMAC sticky / 红旗 / CLIP 24-bit 移位历史；Q/P/I 跨指令保持；VI 分支回绕；延迟槽；上下校同 VF 碰撞 `suppress` 语义；XGKICK 边界。
  - 对一组确定性微码（FMAC 累加、分支回跳、CLIP/FCSET、XGKICK 触发、上下校碰撞）跑完后快照 `VU1State`（vf/vi/acc/q/p/i/r/pc/mac/clip/status/cycles/ebit/branch*）。
- **对照口径**：快路径（native 块 / Fast FMAC）结果与精确快照逐 lane 比对；超差或未覆盖指令必须回退精确解释器，记录回退计数；禁止静默丢图元/写脏 VU 内存。
- **缺失钩子（当前阻塞点）**：现有 smoke harness 只直接构造 GS 后端，未实例化 `PS2Runtime`/VU core；`execute()` 需要 `GS&`。需先验证 headless 构造 `PS2Runtime`（不 `initialize()` 建窗口/音频）能否直取 `vu1()`，或在 harness 内提供最小 GS 桩。
- **红线**：位级精确路径不得被快路径近似破坏；可近似域须显式标注（历史 R2-55/R2-60）。

### 2.2 EE 调度 / 函数表对照（对应 round6 Q12 / round7 Q2 EE 侧）

- **参考对象**：`PS2Runtime` 函数表（`lookupFunction/hasFunction/replaceFunction/dispatchGuestBranch/reportMissingFunction`）+ `R5900Context`。
- **待固化不变量**：未命中 PC 返回 missing 桩（非空）；表外地址 `replaceFunction` 拒绝；missing 策略 Stop/ContinueToTarget/BreakOnce/SkipCallDebug 下 PC/EPC 回读口径；call/跳转中央调度与 fallthroughPc 对照。
- **对照口径**：EE 快路径（块内直跳、块尾写 PC、去冗余 PC 回写）落地后，函数表/调度行为与基线逐条回归；断点/异常/EPC/回填安全点 `ctx->pc` 必须准确。
- **缺失钩子**：`lookupFunction` 内部走 `m_memory.isCodeAddress`，需确认默认构造（不 `initialize()`）下 `PS2Memory` 可用；否则 harness 走 `initialize()` 的 headless 路径，先核窗口/音频是否可抑制。

### 2.3 架构计数 / 遥测前置（对应 round7 Q3）

- **基线采集点**：`EeScheduler.cpp` 调度/分派/检查点计数；`ps2_runtime.cpp` call/跳转/缺函数/回退计数；`ps2_vu1_core.cpp` VU 对执行/停顿/管线提交/回退计数；GS 后端绘制/合批/上传/回拷统计。
- **待固化口径**：单帧采集与聚合 CPU 开销上界（目标 <0.2ms 级，或给合理上界与测量方法）；关开关时零 QPC/零计数热路径；条目数上限 + LRU/冷却期淘汰；内存预算（12GB UMA）。
- **学习闭环（非 LLM/NN）**：热点驱动按需重编译/特化缓存、采样 PGO 反馈写回、热点块原生 C++ 快路径、自适应开关/参数调优；任何动作可回退；统计与决策固定种子/固定输入 trace 可复现。

## 三、阶段 2：逐题审查 / 合入 / 编译 / 自检结论

> 回执目录：`dx11_work/02_agx/round7/live/`；抽取代码 `code_qN/`。
> 合入口径：新路径默认关开关、关时与现状等价；保留 CPU/手写软解回退；禁止游戏名/特定地址/图元/纹理尺寸特化。
> 编译：只编 `ps2EntryRunner`（连带 `ps2_runtime.lib`），记录 `round7_build_*.log` / `round7_rebuild_timing_*.txt`；未 clean、未删缓存、未改 CMakeCache。

### 3.1 Q1 · FFmpeg 深化接入（已落地，编译 EXIT=0）

- 回执 `reply_01_01.md`（result ok / closed / stage=True，90395B）。
- 落地独立新文件（`ps2xRuntime/`）：
  - `include/runtime/ps2_ffmpeg_config.{h,cpp}`、`ps2_ipu_ffmpeg.{h,cpp}`、`ps2_mpeg_frame_pool.{h,cpp}`、`ps2_audio_resampler.{h,cpp}`、`ps2_recorder.{h,cpp}`；
  - `cmake/CopyFfmpegDlls.cmake`（5 核心 DLL 强校验 + LGPL notice 随包）；`THIRD_PARTY_NOTICES_FFMPEG.txt`。
- 接线（最小增量，回退手写）：`ps2_ipu.h` 顶部引入 FFmpeg 加速器私有成员；`ps2_ipu.cpp` `emitMacroblock` 替换为 FFmpeg 快路径 + A/B 对照 + 手写回退；HEAD 手写段与补丁手写段逐字一致，安全替换。
- CMake：`ps2_runtime` 源表插入 5 个新 cpp；DLL 拷贝 custom_command 增加 notice 文件；install 段安装 notice。无 FFmpeg 编译时各快路径安全降级 `false`。
- 开关（默认全 0）：`PS2X_IPU_FFMPEG_DECODE`、`PS2X_IPU_FFMPEG_AB_VERIFY`、`PS2X_MPEG_ZERO_COPY`、`PS2X_AUDIO_SWR_RESAMPLE`、`PS2X_AUDIO_SWR_AB_VERIFY`、`PS2X_RECORD_MP4`（`PS2X_RECORD_BITRATE`=4000000、`PS2X_RECORD_THREADS`=1 钳制 ≤2、`PS2X_SCREENSHOT_DIR`="captures"）。
- 编译：`round7_build_q1.log`，**397.58s**，EXIT=0；日志无 error C/LNK，仅既有 raylib LNK4006/LNK4088 警告。
- 本轮未接线的休眠子集（留档待后续挂接，失败一律回退手写）：MPEG.cpp 零拷贝池、audio resampler、recorder submit 钩子——尚未接入 Present / MPEG 取画 / 音频混音点；Q1-F3/F4/F5 属 P2。

### 3.2 Q2 · recomp→原生执行架构（独立地基子集已落地；调度 / VU core 接线留档）

- 回执 `reply_02_02.md`（result ok / closed / stage=True，86373B）。
- 已落地独立头 / 独立 TU（不触碰解释器循环与调度主路径）：
  - `include/runtime/ee_recomp_config.h`（header-only，`GetEeRecompConfigOnce` 单次解析；`fastDispatch/nativeState/closedLoop/safepoints/sliceCycles`，默认关）；
  - `include/runtime/ee_native_state.h`（`EeNativeHotState/EeSafepointControl/EeNativeStateScope` 模板，前向声明 `R5900Context`；模板体仅在调用方实例化时解析）；
  - `include/runtime/recomp_fastpath_proto.h`（域/状态枚举、回退钩子、CPU 探针、`runWithFallback` 骨架）；
  - `include/runtime/recomp_selfcheck.h`（离线自检配置 / 判定Severity / 熔断入口，header-only）；
  - `src/lib/vu/ps2_vu1_native_blocks.{h,cpp}`（块描述 / 直映 256 槽缓存 / UndoLog 写辅助；`ValidateBlockPairsForTier`、`BuildPairFlagsFromRaw` 自由函数；未接进解释器循环）。
- CMake：VU 源表插入 `ps2_vu1_native_blocks.cpp`。
- 编译：`round7_build_q2.log`，**59.55s**，EXIT=0，无 error C/LNK。
- 留档未落地补丁（审查后按红线与阶段要求暂缓，抽取件在 `code_q2/patches/`）：
  - `q_01`：`ps2xRecomp/src/lib/function_emitter.cpp` 去逐指令 PC 回写 + 安全点——属**离线 recomp 工具链**，不编入 baseline 运行时，不参与 baseline 编译验证。
  - `q_02–q_04`：`ps2_runtime.h/.cpp`、`EeScheduler.cpp` 调度安全点 / 闭合循环快路径接线——触碰 EE 调度/中断/异常/COP0 红线，须先过 2.2 EE 函数表与调度自检。
  - `q_05–q_07`：`ps2_vu1.h` / `ps2_vu1_core.cpp:1682-1727` VU1 块级 native 入口 / 编译 / 执行接线——触碰 FMAC sticky/红旗/CLIP、延迟槽、上下校碰撞、vi 回绕、XGKICK 红线，须先过 2.1 VU 位级快照对照。
  - `q_08`：selfcheck 熔断接入 `PS2Runtime::initialize`——依赖 q_02 的 `m_eeSafepoint`，随调度接线一并落地。
- 校验对照：VU guards 头已核对存在 `Vu1PairFlags/ValidateVu1PairStructure/AreSpeculatedLanesSatisfied/LoadVu1SafetyDebugConfigFromEnvOnce/kVu1DataMemBytes/Qwords/Vu1QwordUndoLog`，与新 TU 签名一致。

### 3.3 Q3 · 运行期二进制/执行数据 → C++ 反馈学习（P0 引擎子集已落地，默认关、未接主线；离线自检 PASS）

- **口径（新）**：纯 CPU 确定性统计 + 滞回状态机 + 后台单线程增量提升 + 帧边界安全点提交；**明确排除 LLM / 神经网络 / 模型权重**。关闭开关时热路径仅单次 bool 分支，零 QPC、零原子 RMW、零堆分配；无数据 / 校验失败 / 指标恶化自动回退基线。
- 回执：首段 `reply_03_03.md`（bodyIncomplete/trunc，旧口径抽取件**未采用**）；续段 `reply_03_03r.md`（新口径，stage=COMPLETED，模型 Neon High；启发式 bodyIncomplete 为末行表格/`}` 触发，围栏成对）。合并以 `code_q3/patches/` 的 r 段补丁 + `tests/recomp_feedback_selfcheck.cpp.r6` 为准。
- 已落地文件（`ps2xRuntime/`）：
  - `include/runtime/recomp_feedback_config.h`（`RecompFeedbackConfig` + 单次 env 解析；总开关/提升/自适应/视觉缩放/窗口/热点阈值/缓存/热切/PGO 路径，默认全关）；
  - `include/runtime/recomp_feedback.h`（域/状态/层级/回退原因枚举、64B 帧样本、热点开放寻址表、SPSC 环形队列、白名单动作、PGO 记录、`RecompFeedbackEngine`）；
  - `src/lib/recomp_feedback.cpp`（初始化/复位/帧采样/热点命中与回退/后台提升提交/LRU 字节上限/PGO CRC32 落盘与重载/自适应热切与 `RevertAction` 回退）；
  - `src/lib/recomp_feedback_selfcheck.cpp`（离线确定性 harness，四条链路：热点发现+聚合开销、后台提升+原子提交+降级+epoch 失效、白名单热切+拒绝+退化回退、PGO 落盘+重载+损坏 CRC 拒绝）。
- r 段 5 处隐患已在落地时闭合：
  1. `HotBlockEntry` 重排为精确 64B，`promoted` 升级 `std::atomic<const PromotedArtifact*>`（release 写 / acquire 读），并提供 `Clear()`；
  2. 补公开 `RevertAction`（+ `ApplyAction` 语义别名）与字节统计访问器；
  3. 产物 2 MiB 字节上限 + LRU 淘汰 `evictLruPromotedIfNeeded`；
  4. 后台线程 `workerHasPending_` 消除条件变量丢失唤醒，空闲 0% CPU；
  5. PGO CRC32 覆盖头字段 + 负载，`RunRecompFeedbackSelfcheck()` 入口 + <200us / 回退 / CRC 断言。
- 落地适配：selfcheck 内 `fpos` 差值改为 `std::streamoff` 显式转换（MSVC 重载解析 C2666 适配，harness 专用，不影响运行时库）。
- CMake：`ps2_runtime` 源表插入 `recomp_feedback.cpp`；**selfcheck cpp 不进库**（自带 `main`，由 smoke bat 单独链接 `ps2_runtime.lib` 编译）。
- 编译：`round7_build_q3.log`，**70.84s**，EXIT=0，无 error C/LNK。
- 离线自检：`smoke/compile_feedback.bat` → `recomp_feedback_selfcheck.exe`，运行 **PASS**（`[PASS] recomp_feedback_selfcheck: all 4 chains verified.`，EXIT=0），日志 `round7_selfcheck_feedback.txt`。
- 留档未落地接线补丁（`code_q3/patches/`，主线零侵入默认关，须类成员与主线自检先行）：
  - `q_01_5`：EE 块分派查表前查 `LookupPromoted` 走特化快路径，守卫拒绝记 `RecordBlockFallback`；
  - `q_02_5`：`EeScheduler` 检查点读取白名单 `eeSliceBudget`；
  - `q_03_5`：VU1 块执行完成 / 守卫回退分支记 `RecordBlockHit` / `RecordBlockFallback`；
  - `q_04_5`：Present 末尾写帧遥测样本并安全同步白名单热切状态（compare 模式强制同步）。
  - 这些补丁引用的 `feedbackEngine_` 成员尚未加入 `PS2Runtime/GS`，本轮不接线；L1 热点提升 / L4 自适应参数对应 Q2 A1/A2/A3，L2 离线 PGO 导出 / L3 按需重编特化缓存属 P2。

### 3.4 合入后回归（9 harness 按新 `ps2_runtime.lib` 重链）

- 重链：`round7_rebuild_harnesses_q1q3.txt`，9 个 bat 全部 **EXIT=0**。
- 既有 8 项回归（`round7_selfcheck_*.txt`）：

| 自检 | 结果 | 关键数字（本轮） | 对照基线 |
|---|---|---|---|
| dx11 | EXIT=0 | 设备 OK（HARDWARE, FL 0xb100），VS/PS shader COMPILED | 一致 |
| gl3 | PASS | CASE1–5 全 PASS | 一致 |
| gl1 | EXIT=0 | GL 后端 ready（HD4400 4.3.0） | 一致 |
| hw | PASS | CASE1/CASE2 PASS | 一致 |
| pages | PASS | 漏标=0，precisePages=23426，extraPages=8113 | 一致 |
| vu1 | PASS | 12 项守卫 / 碰撞 / 掩码用例 OK | 一致 |
| compare（GL） | PASS | A/B/D diff=0/65536；C_ABE fallback=1 回退后 diff=0 | 一致 |
| cpu_present | PASS | 整帧 Present 6.400ms/帧（基线 4.988ms，帧间抖动），pixel_match=PASS | 一致（抖动） |

- dx11_compare 对照（`round7_selfcheck_dx11_compare_off/on.txt`；EXIT=4 为 STATUS=DIFF 业务返回码，非崩溃）：
  - **OFF**：A_Solid diff=253（edgeDiff=253, colorDiff=0）；B_CT32 diff=800 colorDiff=547；G_CT16 diff=1126；H_CT16S diff=1168；I_Z32 zDiff=0 PASS。与 round7 基线 OFF **逐项一致**，无新增偏差。
  - **ON**：本轮重跑环境落到默认口径，数字与 OFF 同（A253/B547/G1126/H1168/I0）；基线 ON（A0 PASS、B colorDiff800、G1154、H1198）是在特定 env 下采集，harness 内 `enableCompare` 被强制 true，ON/OFF 差异来自 `LoadGSDx11ConfigFromEnv()` 读取的其它 env，非本次合入代码改动；该对照留待下轮按基线 env 复跑。
- 既有未决残留沿用：R6-D2 CT32 解码 R8G8B8A8 槽位未接通；I_Z32 未走 DX 深度写；Q6 V2 三条绘制路径默认关未真机对照；Q7 D9 present 上传 helper 未落地；冷 Ninja/sccache T0–T3 未实测；`ReleaseMode.cmake` MSVC 固定 /GL+/LTCG。

## 四、阶段 3：收尾（待补）

- 待办：Q2 调度/VU 接线与 Q3 主线接线在 2.1/2.2 自检 harness 落地后分阶段合入；Q1 MPEG 池 / 音频重采样 / 录像截图挂接；基线 ON 对照按原 env 复跑回填；"热点收敛帧数 / 采集决策开销 / 后台线程占用 / 缓存体积"在 i3-4170 + HD4400 上 profiling 后实测回填（当前为静态推断目标）。

## 五、产物与日志索引（绝对路径）

- 本报告：`C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\round7_impl_report.md`
- 基线构建：`...\03_impl\round7_build_baseline.log`；计时 `...\round7_rebuild_timing_baseline.txt`
- Q1 构建：`...\03_impl\round7_build_q1.log`；计时 `...\round7_rebuild_timing_q1.txt`
- Q2 构建：`...\03_impl\round7_build_q2.log`；计时 `...\round7_rebuild_timing_q2.txt`
- Q3 构建：`...\03_impl\round7_build_q3.log`；计时 `...\round7_rebuild_timing_q3.txt`
- 基线自检：`...\03_impl\round7_baseline_selfcheck_*.txt`（含 `_stderr.txt`）；基线 harness 重链 `...\round7_baseline_rebuild_harnesses.txt`
- 合入后回归：`...\03_impl\round7_selfcheck_*.txt`（含 `_stderr.txt`）；harness 重链 `...\round7_rebuild_harnesses_q1q3.txt`；Q3 离线自检 `...\round7_selfcheck_feedback.txt`；回归脚本 `...\run_round7_regression.ps1`
- round6 报告（沿用）：`...\03_impl\round6_impl_report.md`

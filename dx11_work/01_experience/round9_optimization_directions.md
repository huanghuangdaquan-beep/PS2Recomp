# round9 方向复核与静态审计报告（子代理1，只读源码 + 增量写报告）

- 基线：`C:\Users\nb\Desktop\ps2recomp`，分支 `feat/dx11-gs-backend`，HEAD `0681ef2`；round6/7/8 未提交改动沿用，不覆盖、不删除。
- 目标机：本机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。
- 纪律：结论带 file:line 或日志行号；未实跑标「待实测」；禁止游戏名/特定地址特化；新路径默认关开关 + CPU 回退贯穿。
- 配套：`round9_coverage_check.md`、`round9_agx_questions.md`。
- 反馈/学习口径：运行时二进制/执行数据 → C++ 自适应改进，**不使用神经网络/LLM**。

---

## 第 1 项（P0，最关键）：VU 真实微码夹具补齐

### 1.1 现状（已核对证据）

- 现有夹具：`dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp`。
  - 快照哈希 `SnapshotHash` `:34-76`：打包 vf/vi/acc/q/p/i/r/pc/mac/clip/status/cycles/ebit/haltAfterDelaySlot/dBitEnabled/tBitEnabled/stoppedByD/stoppedByT/top/itop/branchPending/branchTarget/branchDelay，FNV-1a 64。
  - 执行入口 `RunZeroProgram` `:83-93`：`VU1Interpreter vu(Unit::VU1)`；`execute(code, codeSize, data, dataSize, gs, nullptr, 0, 0, 0, 65536)`；`state()` 读快照。
  - 自检结果 `round8_selfcheck_vu_headless_selfcheck.txt`：deterministic OK、cycles=65536、pc=0、Q=1.0、STATUS PASS、EXIT=0。
  - 缺口自陈 `:12-13`：真实指令族夹具（FMAC 累加、sticky、红旗、CLIP 24-bit、延迟槽、Q/P/I、VI 分支回绕、上下校同 VF 碰撞 suppress、XGKICK 边界）与逐 lane 期望值断言。

- `VU1State` 字段（`ps2_vu1.h`）：`vf[32][4]`、`vi[16]`、`acc[4]`、`q/p/i/r` 标量；`mac/clip/status` 标志；`pc/cycles/ebit/top/itop`；`haltAfterDelaySlot/dBitEnabled/tBitEnabled/stoppedByD/stoppedByT`；`branchPending/branchTarget/branchDelay`。
- 执行签名：`ps2_vu1.h:51-55` `execute(..., GS& gs, PS2Memory *memory=nullptr, startPC=0, top=0, itop=0, maxCycles=65536)`；`resume` `:57-60`；`GS *m_activeGs` `:237`。

### 1.2 指令编码口径（构造机器码用）

字段抽取宏（`ps2_vu1_detail.h:7-19`）：

| 字段 | 位域（upper 字） | 抽取 |
|---|---|---|
| op | 0–5 | `op = w & 0x3F` |
| fd | 6–10 | `FD(w) = (w >> 6) & 0x1F` |
| fs | 11–15 | `FS(w) = (w >> 11) & 0x1F` |
| ft | 16–20 | `FT(w) = (w >> 16) & 0x1F` |
| dest | 21–24 | `DEST(w) = (w >> 21) & 0xF` |
| tBit/dBit/mBit/eBit/iBit | 27/28/29/30/31 | 按位置位 |

lower 字：vfT/viT 16–20(16–19)、vfS/viS 11–15(11–14)、vfD/viD 6–10(6–9)、dest 21–24；lower 特殊操作码在 25–31（`ps2_vu1_lower.cpp:386-402`）。

已核对的操作码表（upper，`ps2_vu1_upper.cpp`）：

| 指令族 | op（upper） | 证据行 |
|---|---|---|
| ADD / SUB / MADD / MSUB / MUL | 0x28 / 0x2C / 0x29 / 0x2D / 0x2A | `:190/:210/:195/:215/:200` |
| MAX / MINI | 0x2B / 0x2F | `:205/:227` |
| FMAC MADDbc / MSUBbc（带 acc） | 0x08–0x0B / 0x0C–0x0F | `:75/:86` |
| ITOF0 / FTOI0 | special 0x10 / 0x14 | `:291/:327` |
| CLIP | special 0x1F | `:385` |
| MULq / MADDq / ADDq | 0x1C / 0x21 / 0x20 | `:130/:155/:150` |
| MULi / MADDi / ADDi | 0x1E / 0x23 / 0x22 | `:140/:165/:160` |

已核对 lower 操作码（`ps2_vu1_lower.cpp`）：

| 指令族 | op（lower） | 证据行 |
|---|---|---|
| LQ / SQ | 0x00 / 0x01 | `:84/:100` |
| ILW / ISW | 0x04 / 0x05 | `:116/:142` |
| IADDUIU / ISUBIU | 0x08 / 0x09 | `:158/:167` |
| FSEQ / FSSET | 0x14 / 0x15 | `:202/:210` |
| B / BAL / JR / JALR | 0x20 / 0x21 / 0x24 / 0x25 | `:263/:272/:284/:293` |
| IBEQ / IBNE / IBLTZ / IBGTZ / IBLEZ / IBGEZ | 0x28 / 0x29 / 0x2C / 0x2D / 0x2E / 0x2F | `:305/:319/:333/:346/:359/:372` |
| IADD / ISUB（lower special） | 0x30 / 0x31 | `:398/:402` |
| ERSQRT / ERCPR / EEXP（EFU） | 0x79 / 0x7A / 0x7E | `:729/:757/:772` |
| RSQRT（lower） | 0x3A | `:531` |

### 1.3 可直接编码的夹具清单（首批复用现有解释器落基线哈希，指令族再补手算期望值）

夹具结构：`{ tag, 初始化 vf/vi/acc/q/p/i, microcode 上下字序列, 期望快照字段, 覆盖点 }`。机器码用上面位域拼装；初始化浮点直接写 `state.vf[d][lane] = ...`。

| # | 夹具名 | 微码要点（upper/lower 对） | 预期结果（断言字段） | 覆盖点 |
|---|---|---|---|---|
| V1 | FMAC 累加三周期 | upper MADD（op 0x29）：fs=vf1, ft=vf2, fd=vf0, dest=X/Y/Z；lower 对齐 NOP（`0x8000033C`，`lower.cpp:75`）；重复 3 轮，acc 链路 | `acc[0..3]` 三轮累加值；`vf0` 对应 lane；`mac` 标志（浮点有效/溢出/非法） | FMAC 累加、acc 读写、dest lane 掩码 |
| V2 | sticky 位保持 | 先 MADD 产生溢出/非法，再 MUL（0x2A）干净结果；断言 sticky 不被干净指令清除；对比清 sticky 路径 | `mac` sticky 位；红旗（red flag）；`status` 保留位 | sticky 保持、红旗置位/保持 |
| V3 | CLIP 24-bit 移位历史 | upper CLIP（special 0x1F）：fs=vf1, fd=vf0；前置 MUL/MADD 积累 clip 历史 | `clip` 24-bit 移位历史；vf0 输出；CLIP 与 ACC 依赖 | CLIP 24-bit、移位历史、上下校依赖 |
| V4 | 延迟槽（branch delay slot） | lower B（0x20）跳转到 +2 指令；紧跟一条 ADD/MADD；断言延迟槽指令已执行后才跳转 | `branchPending/branchTarget/branchDelay`；延迟槽指令写入的 vf；PC 落到 target | 延迟槽语义、分支状态机 |
| V5 | 上下校同 VF 碰撞 suppress | 上下字写同一 fd（upper 写 vf0，lower 写 vf0）；构造同 lane 竞争 | 按解释器上下校口径断言保留哪一侧；`dBitEnabled`/`tBitEnabled`；碰撞 suppress 计数（守卫谓词，见 `vu1_guards_selfcheck`） | 上下校 RW 碰撞、同 VF 抑制 |
| V6 | VI 分支回绕 | lower IBEQ/IBNE（0x28/0x29）比较 vi0/vi1；目标地址越过微码缓冲上界；断言回绕/安全退出不越界 | `pc` 在缓冲内；`branchDelay`；cycles 有界；未越界 | VI 条件分支、回绕边界、越界保护 |
| V7 | Q/P/I 链路 | upper MULq（0x1C）、MADDq（0x21）、MULi（0x1E）、ADDi（0x22）；初始化 q/p/i | `q`/`p`/`i` 标量结果；参与乘法/加法的 lane；不污染 vf | Q/P/I 标量通道、标量与向量隔离 |
| V8 | 浮点↔整数转换 | upper ITOF0（special 0x10）、FTOI0（special 0x14）；lower IADD/ISUB（0x30/0x31）、ILW/ISW（0x04/0x05） | vi 整数结果；vf 浮点结果；截断/饱和口径；data memory 读写 | 类型转换、整数通道、data memory |
| V9 | EFU 超越函数 | lower ERSQRT（0x79）、ERCPR（0x7A）、EEXP（0x7E）；前置 vf 输入 | `p`/`q` 队列；vf 输出；精度/溢出口径；EFU 排队延迟 | EFU 排队、P/Q 写回、超越函数 |
| V10 | XGKICK 边界 | 构造触发 GS 提交的路径（VU 写码/数据经 arbiter）；headless `GS gs;` 桩不实际提交；断言 XGKICK active/pending 守卫状态与安全退出 | `branchPending`/XGKICK 守卫字段；cycles 有界；未崩溃；`m_activeGs` 非空引用 | XGKICK 边界、守卫拒绝、桩接口 |
| V11 | 零/负值/非规格化 | MADD/MUL 输入 0、负、极小非规格化；断言红旗/溢出/非法与结果口径 | `mac`/红旗/`status`；vf/acc lane | 边界浮点、非规格化、负零 |
| V12 | 图元/裁剪标志叠加 | ADD 结果 + CLIP + 条件写回；断言 dest 掩码与裁剪通道一致 | vf lane 写入；clip；dest 位；未写 lane 保持 | 裁剪、dest 掩码、通道隔离 |

### 1.4 快照哈希与逐项断言输出格式（建议）

- 每个夹具跑两份全新解释器（同输入）：先比 `SnapshotHash` 一致（确定性），再逐字段比对期望值。
- 断言粒度：VF 4 lane × 32、VI 16、ACC 4、Q/P/I/R 标量、MAC/CLIP/STATUS 位、PC、cycles、EBIT、top/itop、branchPending/Target/Delay。
- 日志行格式（沿用现有 `:27-31` 风格）：
  ```
  [vu-headless] V01_FMAC_accumulate                  OK  hash=0x.. lanes=(0.5,0.5,0.5,0.5) acc=(..) mac=..
  [vu-headless] V02_StickyKeep                       FAIL  expected mac sticky=1 actual=0
  ```
- 基线落盘：首跑以现有精确解释器为 oracle，把每夹具哈希/字段快照写入 `round9_selfcheck_vu_fixtures.txt`；后续指令族补手算期望值后，基线仅作回归对照。
- 验收：真实 `EXIT=0`；12 个夹具全 PASS；cycles 不超预算；PC 不越界；桩 GS 不触发窗口/音频。

### 1.5 风险 / 依赖 / agx 问题

- 风险：期望值若直接从解释器捕获，无法发现解释器与硬件语义偏差；V1/V3/V4/V7/V8 优先补手算口径。
- 依赖：第 2 项 S2/S3（EE 快分派、VU1 块级 native）必须等本夹具 PASS 后再合入。
- 问题：见 `round9_agx_questions.md` Q1-1 ~ Q1-5。

---

## 第 2 项（P0）：Q2 留档补丁分阶段合入（S1 地基 / S2 EE 快分派 / S3 VU1 块级 native）

### 2.1 现有地基（round7/8 已落地库，未触碰主循环）

- `include/runtime/ee_recomp_config.h`（env 单次解析：fastDispatch/nativeState/closedLoop/safepoints/sliceCycles 默认关）；`ee_native_state.h`；`recomp_fastpath_proto.h`；`recomp_selfcheck.h`；`src/lib/vu/ps2_vu1_native_blocks.{h,cpp}`（256 槽直映缓存、UndoLog 辅助、`ValidateBlockPairsForTier`/`BuildPairFlagsFromRaw`）。
- round8 `code_q4` 补丁（未合入主路径）：`q_01..q_07`，S1 函数级地基、S2 EE 快分派、S3 VU1 块级 native；夹具 `tests/recomp_headless_selfcheck.cpp`；`ps2_vu1_selfcheck.h`。

### 2.2 分阶段落点、前置自检、红线

| 阶段 | 补丁（round8 code_q4） | 落点 | 前置自检 | 红线风险 | 默认关开关 |
|---|---|---|---|---|---|
| S1 地基 | q_01/q_02（配置项与准入层） | recomp 工具链/配置头；离线构建 | 编译通过；不编 baseline 运行时 | 配置误开影响基线 | `PS2X_RECOMP_FAST_DISPATCH` 等（复用 ee_recomp_config） |
| S2 EE 快分派 | q_03（15.8KB 主体）/q_04/q_05 | `ps2_runtime.h/.cpp`、`EeScheduler.cpp` 安全点/闭合循环 | 第 1 项 EE 函数表/调度对照夹具 PASS；可注入中断/异常 | 中断/异常/COP0 变更/SMC 脏标记/强制回退必须立即退出交还调度器；闭合循环缺函数/安全点/中断必须交还；周期切片对齐 | `PS2X_RECOMP_SAFEPOINTS`、`PS2X_RECOMP_CLOSED_LOOP`、`PS2X_RECOMP_SLICE_CYCLES` |
| S3 VU1 native | q_06（1.5KB）/q_07（13.2KB） | `ps2_vu1.h`、`ps2_vu1_core.cpp` 块级入口/编译/执行 | 第 1 项 VU 位级快照夹具 PASS | FMAC sticky/红旗/CLIP/延迟槽/上下校碰撞/vi 回绕/XGKICK 任一漏守即位级错误；产物绑定代码代际；可降级 | `PS2X_VU1_NATIVE` |

### 2.3 合入顺序与回归口径

1. S1 先独立离线验证；2. S2 逐补丁默认关 + headless EE 断言 + 编译回归；3. S3 在 VU 夹具 PASS 后接入；4. selfcheck 熔断（round7 q_08 口径）收尾。
- 每一阶段单独开关、单独回归 `vu1`/`ee_table`/`pages`/`compare` 自检；红线未覆盖的补丁不进入下一阶段。
- 待实测：各阶段编译耗时、真机帧时间；当前仅静态定位。

---

## 第 3 项（P0）：Q3 反馈引擎接线

### 3.1 现状核对（证据）

- 已落地 HEAD：`include/runtime/recomp_feedback_config.h`、`recomp_feedback.h`；`src/lib/recomp_feedback.cpp`、`src/lib/recomp_feedback_selfcheck.cpp`。
- 离线自检 PASS：`round8_selfcheck_feedback.txt`「all 4 chains verified, EXIT=0」。
- **成员未接入**：`ps2_runtime.h`/`ps2_runtime.cpp` grep `feedbackEngine`/`RecompFeedbackEngine`/`LookupPromoted`/`RecordBlockHit`/`eeSliceBudget` 0 命中。
- 留档补丁（round8 code_q3，未合入）：
  - `q_02_2`（头）/`q_03_2`/`q_05_2`：PS2Runtime 值成员 `feedbackEngine_`、`l3Specializer_`、`loadedCodeImageHash64_`；`FeedbackEngine()` 访问器；`InitializeFeedbackSubsystem/ResetFeedbackSubsystem/ShutdownFeedbackSubsystem`；`GSDx11Backend::AttachFeedbackEngine`；`OnDeviceLostLocked` 粘性回退 + `NotifyDeviceLost`。
  - `q_06_3_1`：EE 分派 `DispatchEeBlock(pc, estimatedBlockCycles)`：`ComputeEeBlockFingerprint64`（FNV 物理地址 + 4 指令字）→ `LookupPromoted` → 快路径签名 `bool (*)(PS2Runtime*, uint32_t)`；命中 `RecordBlockHit`，守卫拒绝 `RecordBlockFallback`。
  - `q_07_3_2`：`EeScheduler::RunSliceCheckpoint(PS2Runtime*, defaultSliceBudget)`：`OnEmulationSafepoint()` 提交后台产物；`CurrentHotState().eeSliceBudget` 钳制 256..4096。
  - `q_08_3_3`：`PS2Vu1Core::ExecuteMicroBlock(entryPcBytes, RecompFeedbackEngine*)`：`ComputeVu1MicroHash64`（入口 + 8 指令字环形哈希）→ Hit/Fallback 记录。
  - `q_09_3_4`：`GSDx11Backend::Present`：`FrameTelemetrySample`（frameIndex/timestampUs/frameTimeMs/gsPrims/gsDraws/gsUploadBytes/gsReadbackBytes）→ `RecordFrameAndTick`；白名单热切状态同步；compare 模式强制同步。

### 3.2 所需 HEAD 侧缺口（接线前补）

1. `PS2Runtime` 增加值成员与访问器（q_02/q_03）；构造时零大块分配；`Initialize` 末尾按 env 启用子系统。
2. DX11 后端增加 `feedbackEngine_` 指针、`frameIndex_/framePrimCount_/frameDrawCount_/frameUploadBytes_/frameReadbackBytes_/lastPresentTimeUs_` 与 `runtimeSameStateBatching_/runtimeBatchMaxPrims_/runtimeRegionPresentPull_/runtimeAsyncPull_` 热切参数；`AttachFeedbackEngine` 入口；`OnDeviceLostLocked` 通知。
3. EE 分派入口：现有 `dispatchGuestBranch`（`ps2_runtime.h:342-348`）之外，补 `DispatchEeBlock` 分派查表点；守卫拒绝回退基线。
4. EeScheduler 检查点：在调度检查点（非指令中间）调 `RunSliceCheckpoint`；切片预算与周期口径对齐。
5. VU1 core：native 入口/守卫回退分支接 Hit/Fallback；块哈希口径与 `ps2_vu1_native_blocks` 一致。
6. Present 遥测：GL/DX11 后端 Present 末尾写样本；热切只动白名单参数，拒绝退化回退。

### 3.3 验收口径（目标机实测，当前全部待回填）

- 收敛帧数：热点表 N 帧内稳定（阈值 profiling 定）；
- 单帧采集 + 决策 < 200µs/帧；后台训练/重编译 ≤ 一核 10%；内存 ≤ 2MB；
- PGO 记录 CRC32 覆盖头+负载；损坏 CRC 拒绝重载；代码代际不匹配整体失效；
- 离线四链路自检保持 PASS；compare A/B/D diff=0（对照 round8 compare 基线）。
- L2 离线 PGO 导出 / L3 按需重编特化缓存（`recomp_l3_specializer.h`）：P2 方案，本轮不要求落地代码。

### 3.4 联动

- 与 FFmpeg：Q1 帧池/音频/recorder 产出的帧级统计可作为遥测上游；录像/截图不进快路径决策。
- 与 recomp 主线：EE 查表、VU1 块计数、调度切片、Present 热切与第 2 项 Q2 安全点/native 槽同一条链；顺序：成员入仓 → 离线自检 → 四处接线逐开关落地 → 本机 profiling 回填。

---

## 第 4 项（P1）：Q1 FFmpeg 挂接

### 4.1 已落地休眠接口（HEAD，主线零引用）

- `ps2_mpeg_frame_pool.h` `MpegZeroCopyPipeline`：`enabled/resetQueue/isEmpty/isFull/pushDecodedFrame/extractFrontRaw8/convertFrontToRgba32/popFront`；环形 `Slot`、`SwsCache`。
- `ps2_audio_resampler.h` `Ps2AudioResampler`：`resampleS16`（S16 参考线性对照）、`resampleS16LinearReference`；`AudioResampleAbMetrics`。
- `ps2_recorder.h` `Ps2Recorder`：`startFromEnvIfEnabled/start/stop/isRecording/submitVideoFrameRgba/submitAudioPcmS16/saveScreenshotRgba`；`RecorderStats`。
- `ps2_ffmpeg_config.h` 运行时配置；`ps2_ipu_ffmpeg.h` IPU 加速器（round7 已接 `ps2_ipu.cpp emitMacroblock` FFmpeg 快路径 + A/B 对照 + 手写回退）。
- 核对：`src/` 内仅 resampler/recorder/pool 各自 TU 自引用，MPEG.cpp/音频后端/后端 Present 无调用。

### 4.2 主线挂接点定位

**MPEG 取画（`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`）**
- 解码帧队列 `playback.decodedFrames`（`std::deque`）；`feed :94`、`flush :180`、`receiveFrames :359`、`convertFrame :389`。
- 写回 guest：GetPicture 帧路径 `writeDecodedFrameToGuest(rdram, imageAddr, frame) :2471`；空帧 `writeBlankMpegFrame :2475`；帧计数回写 `:2454`；逐宏块 Y `:2652`、Cb/Cr `:2668-2669`、RGBA `:2687-2690`、汇总 `:2709-2710`；ring-fed 出队 `:2558-2566`。
- 挂接候选：零拷贝池替换 `decodedFrames` 持有/出队拷贝；`extractFrontRaw8`/`convertFrontToRgba32` 对应两条写回路径；异常回退旧 `std::deque`。**待实测**：ring-fed 与 vsync 等待下队列水位。

**音频混音（`ps2_audio_stream.cpp`）**
- 输出提交点 `Spu2AudioOutput::submit(const int16_t*, size_t frames) :278-287`（`capture.append`、ring `push`）；播放回调 `fillHostAudio :125/:188`；目标采样率 48000（`kSpu2SampleRate :116`）。
- 挂接候选：在 PCM 转输出采样率/声道处调 `Ps2AudioResampler::resampleS16`；A/B 对照 `verifyAb`；失败回退线性参考。**待定位**：声道布局与帧计数在 submit/回调中的传递口径。

**Present / 截图**
- GL 后端 Present 收割 `gs_gl_hw_backend.cpp:1038/:1112-1116/:1121`；DX11 后端 Present 路径。
- 挂接候选：Present 成功后取本帧 RGBA → `submitVideoFrameRgba`；截图 `saveScreenshotRgba`；音频提交点 → `submitAudioPcmS16`。录像/截图默认关；编码线程 ≤2，目标机默认 1。

### 4.3 DLL 缺失降级与复测

- `cmake/CopyFfmpegDlls.cmake`：入参缺失/目录不存在 `FATAL_ERROR`；5 核心 DLL（avcodec/avformat/avutil/swresample/swscale）强校验，缺任一 `FATAL_ERROR` 并提示 `-DPS2X_ENABLE_FFMPEG=OFF`；全量 DLL 拷贝；LGPL notice 可选拷贝，失败仅 `WARNING`。
- 运行时降级：FFmpeg 不可用时 IPU 手写解码、音频线性参考、MPEG 旧队列、recorder 不启动。
- **待复测**：configure 缺 DLL 报错；`PS2X_ENABLE_FFMPEG=OFF` 不导入 FFmpeg 库；打包后 5 核心 DLL 随包；LGPL notice 落盘。

---

## 第 5 项（P1）：round6 遗留

### 5.1 R6-D2 CT32/CT24/CT16 非索引解码槽位

- 现状 HEAD：`gs_dx11_vram.h:176-177` `texBuf_` 为 **Buffer**（非 Texture2D），`texSrv_` 为 buffer SRV；无 R8G8B8A8 Texture2D 解码缓存。索引纹理走 `gs_dx11_clut_state.h:3/:53/:88-89`（R32_UINT CLUT 512×slots + R8_UINT 索引 SRV）。
- 留档实现（round8 code_q2，未拷入 HEAD）：`gs_dx11_non_indexed_tex.{h,cpp}` `GSDx11NonIndexedTex`：
  - 16 槽 + 32MiB LRU（`kCacheCapacity :34`、`kMaxCacheBytes :36`、`kMaxTexDim :37`）；
  - `EnsureTexSrv(tex0, w, h, vramWriteEpoch)` `:66-69`；键 `(tbp0, tbw, psm, w, h, uploadedEpoch)`；
  - `ComputeCoveredPages` `:57`、`InvalidateAll/InvalidatePages` `:60-62`；资源失败仅粘性关本模块回退基线/CPU，不触发整卡 OnDeviceLost。
- 对照接口（HEAD 已有，可复用）：`GSDx11PageSet`（`gs_dx11_vram.h:82/:84`）、`mirrorDirty_/mirrorNeedsFullSync_` `:188-189`、vram write epoch 口径。
- 自检残留（round8 compare）：B_CT32 diff=800，colorDiff=547（ON colorDiff=800）；A_Solid edgeDiff=253 colorDiff=0；G_CT16 1126；H_CT16S 1168。
- 建议：把 `GSDx11NonIndexedTex` 接入后端 t1 采样路径；非索引 PSM 走解码槽，失败回退 buffer SRV/CPU；`PS2X_DX11_TEX_MIRROR_LAYOUT=1` 下目标 B_CT32 colorDiff→0（待实测）。

### 5.2 I_Z32 DX 深度写

- 门控：`gs_dx11_eval.cpp:32-34` `IsSupportedZPsm` 放行 Z32/Z24；`:231-232` 非 HW_RT 路径 `!IsSupportedZPsm` 或 `!zmask || ztst!=1` 拒回 CPU。
- 现状：`gs_dx11_vram.cpp:4` 注释 M1 UAV 不写深度；写 Z 收窄 HW_RT（SV_Depth=zv/16777216.0）；后端深度状态绑定 `gs_dx11_backend.cpp:1033/:1102/:1444`；zmask 页跟踪 `:594-595`。
- 配置：`gs_dx11_config.h:104` `enableZ32Depth = false`（默认关）。
- 留档实现（round8 code_q2，未拷入 HEAD）：`gs_dx11_depth_target.{h,cpp}` `GSDx11DepthTarget`：8 槽 LRU、D24S8/D32F 能力探测、DSV/SRV 槽视图；精度边界注明 Z32 在 D32_FLOAT 超 24 位尾数有损，DSV 路径默认仅承接 Z24（`depth_target.h:6-7`）。
- 建议：HW_RT 路径补 SV_Depth 输出与深度比较/掩码生命周期；非 HW_RT 继续 CPU 回退；深度页随 zmask 跟踪。验收 I_Z32 HW 路径 zDiff=0（待实测）。

### 5.3 Q6 V2 batcher 离屏夹具适配

- HEAD 已有 `gs_dx11_batcher.h/.cpp`；类名 **`GSDx11BatcherV2`**（`batcher.h:119`），与 round8 夹具 `dx11_batcher_v2_selfcheck.cpp:231` 引用一致（round8b 报告「类名不存在」的判断需更正：HEAD 已有该类）。
- 接口：`Initialize/Shutdown/EndFrame/Ready/SupportsInstancing/Empty/Stats/PendingSources`；静态 `BuildBatchKey(batch, bm, clutSlot, clutEpoch, vramWriteEpoch)` `:138-142`；`CanMerge/Append/BuildAndUpload/ClearPending` `:144-159`；`GSDx11BatchKey` `:61-87`；提交结构 `GSDx11BatchV2Submission` `:101-117`。
- 配置开关（`gs_dx11_config.h:110-114`）：`useBatcherV2`、`useBatcherV2SpriteIb`、`useBatcherV2UavInst`、`useBatcherV2Swizzle`、`useBatcherV2MaxPrims`（默认 256，钳制 1..1024）。
- 夹具（round8 code_q6 `dx11_batcher_v2_selfcheck.cpp`）：Case 1–8 状态键/合批拆批边界/溢出回退；设置 `useBatcherV2MaxPrims=8`、SpriteIb/UavInst `:226-229`。
- 待办：把夹具拷入 smoke 并按 HEAD 接口对齐；三绘制路径（单批 `backend.cpp:920-1048`、分组 `:1065-1192`、实例化 `:1401-1485`）真机对照；HD4400 图元/帧时间待实测。

### 5.4 Q7 D9 UploadFrame / present helper

- 留档件（round8 code_q6，未落地 HEAD）：`gs_dx11_present_helper.h/.cpp` `GSDx11PresentHelper`：`ComputeDisplayPageMask`、`ResolvePresentMode`、`PresentStateKey`；模式 `ReuseLastFrame/DirectCpuVram/StagingMaskedPull`；`PrepareUploadBuffer`（直传条件、整帧 alpha==0xFF 才直传、右侧残余列/尾部清行、`PS2X_UPLOAD_OPTIMIZE=0` 全帧清零回退）。
- HEAD 后端 grep `presentHelper_`/`ResolvePresentMode` 0 命中：helper 未接入。
- 待办：以独立开关接入 Present 上传规划；对照 cpu_present 基线（round7 6.400ms/帧 pixel_match=PASS）；帧时间与像素一致性待实测。

### 5.5 Ninja / sccache 与 ReleaseMode

- `dev_build_ninja.ps1`：独立 `dx11_work/ninja_build`；开关 `-Reconfigure/-ZeroStats/-ReleaseLto/-KeepPch/-DisableUnity/-DisableSccache`；cmake 参数 Ninja/cl.exe、sccache/LTO/PCH/unity、DX11/OPENGL、recomp/analyzer/test/studio 全 OFF；仅编 ps2EntryRunner；sccache show-stats。**尚未执行冷 configure**。
- `ReleaseMode.cmake`：`PS2X_ENABLE_LTO` ON 默认；`FAST_MATH` OFF；`AVX2` OFF；`CPU_BASELINE "avx"`；Release `/O2 /Ob2 /Oi /GL /Gy /Gw /GF /Zc:inline /DNDEBUG /GS-`；链接 `/LTCG /OPT:REF /OPT:ICF`；IPO。
- 待实测：本机 ninja/sccache 是否可用；T0 冷 configure 全量 / T1 无 sccache 增量 / T2 sccache 热增量 / T3 清统计重编；命中/未命中/重编译；LTO 与 PCH/unity/sccache 相互影响；目标机基线指令集；fast-math 禁止用于 VU/EE 定点与浮点 sticky。不可用则如实记录并给安装/替代方案。

---

## 第 6 项（P0，重点）：GL B1–B8 现状审计与 ABI 适配

### 6.1 自检现状与编译错误（日志证据）

- 自检源：`smoke/gl_b1_b8_selfcheck.cpp`（356 行，6 个 Case）；入口 `gl_b1_b8_main.cpp`；构建 `compile_gl_b1_b8.bat`（cl /std:c++20，链 `ps2_runtime.lib` + OpenGL32/User32/Gdi32）。
- 编译失败日志 `round8b_build_gl_b1_b8.log`：
  - `:33` error C2065 `GSXyOffsetReg` 未声明；
  - `:99/:100` error C2397 float→uint8_t 收缩转换（r/g/b 位置）；
  - `:143-145/:286-287` error C2397 uint8_t→float 收缩转换（s/t 位置）。
- 注意：日志末尾 `EXIT=0` 不代表编译成功；上述 C2065/C2397 需清零后才算可运行。

### 6.2 HEAD 真实结构体字段（`include/runtime/gs/gs_types.h`）

**`GSVertex` `:103-118`（13 字段；任务口径称 14，以头文件为准）**

| 序 | HEAD 字段 | 类型 | 旧 harness 元素 | 最小修法 |
|---|---|---|---|---|
| 1 | x | float | el1 x float | 保留 |
| 2 | y | float | el2 y float | 保留 |
| 3 | z | double | el3 z（0u） | 0u 整型提升到 double，保留 |
| 4 | r | uint8_t | el4 旧 r float（0.0f） | 0.0f → 0u |
| 5 | g | uint8_t | el5 旧 g float（0.0f） | 0.0f → 0u |
| 6 | b | uint8_t | el6 旧 b float（1.0f） | 1.0f → 255u |
| 7 | a | uint8_t | el7 a（0u） | 保留 |
| 8 | q | float | el8 q（0u） | 0u → 0.0f |
| 9 | s | float | el9 旧 s（r u8） | u8 → float(r) |
| 10 | t | float | el10 旧 t（g u8） | u8 → float(g) |
| 11 | u | uint16_t | el11 u（255u） | 保留 |
| 12 | v | uint16_t | el12 v（128u/255u） | 保留 |
| 13 | fog | uint8_t | el13 fog（0u） | 保留 |

- 报错位置对照：`:99/:100` 对应 el4/5/6（float→u8）；`:143-145/:286-287` 对应 el9/10（u8→float）。
- 旧 harness 旧布局推断：r/g/b 为 float 颜色，q/s/t 为整型标量；HEAD 已改为 u8 颜色 + float 纹理坐标，初始化列表必须按上表逐元素改写。

**`GSTex0Reg` `:143-157`（12 字段）**：tbp0 u32、tbw u8、psm u8、tw u8、th u8、tcc u8、tfx u8、cbp u32、cpsm u8、csm u8、csa u8、cld u8。harness `:92` 12 元素初始化类型均为整型，无收缩报错；保留。

**`GSXYOffsetReg` `:159-163`**：ofx/ofy uint16_t。harness `:33` 旧名 `GSXyOffsetReg` → 改为 `GSXYOffsetReg`。

### 6.3 B1–B8 逐条现状（HEAD + round8c 修复后）

| 编号 | 主题 | HEAD 证据 | 现状 | 机理 / 最小补丁点 | 状态 |
|---|---|---|---|---|---|
| B1 | 纹理 swizzle + 非零 FBP | vram `ComputePixelOffset`；RT 键 `fbp*32` 约定（`gs_gl_pages.h:143`）；夹具 `:61-123` | 待编译运行验证 | CT32 棋盘格经 WriteVram 保证 swizzle；非零 fbp=32 回拷 `fbp*32u`（`:117-118`）；验证 page epoch 失效后重采样不命中旧缓存 | 待实测 |
| B2 | 调色板 CSA 偏移 256 环绕 + 回拷页序号失效 | `gs_gl_hw_backend.cpp:52/:57` `csaOffset=csa*16`，`(csaOffset+i)&0xFF`；clutEpoch 入批键 `gs_gl_state.cpp:237` | 部分落地 | CSA*16 偏移与 256 环绕已在后端；回拷页写序号/纹理 epoch 失效口径需夹具核对 | 待实测 |
| B3 | 同一 RT 混合 GPU 画→Host 局部写→GPU 再画，前次 GPU 像素不被覆盖 | `gs_gl_vram.cpp:1031-1051` `SyncHostDirtyToRenderTarget`；`hostNewer_/gpuNewer_`；夹具 `:128-170` | 待验证 | host 脏页相交即整 RT 上传；验证混合路径不把 GPU 已画像素回盖；双 Pull（源页/目的页）口径 | 待实测 |
| B5 | 单/双源 Alpha 分路输出，不就地翻倍；FIX>128 回退 CPU | `gs_gl_state.cpp:139-217` 仅 5 组合放行；夹具 `:208-265`（dstAlpha 保持 0x40，fallback≥1） | 待验证 | 双源能力分级（`SupportsDualSourceBlend`）；单源路径 Alpha 不就地翻倍；FIX=0xC0 必须回退；对照 CPU Oracle | 待实测 |
| B6 | 以实际 bbox 高度申请 RT（不固定 256..1024） | `gs_gl_vram.cpp:395-396` `rtWidth=max(64,fbw*64)`，`rtHeight=clamp(AlignUp(max(256,minHeight),32),256,1024)`；`:404/:419-420` | **待修** | 现状最小高度 256，未按图元 bbox 高度；小场景 RT 过深浪费显存/带宽。补丁点：`AcquireRenderTarget` 用 bbox 高算 `minHeight`，缓存键含高度；尺寸不符复用槽重建（`:509`） | 待修 |
| B7 | 双 PBO 跨 FBP 切换 + Path B 交错无错帧无 fence 泄漏 | `gs_gl_vram.cpp:887-932` 提交；`:934-1019` 收割；槽记 `sourceFbp` `:936`；不一致丢弃 `:970`；夹具 `:270-307` | 部分落地（round8c G3 已修源 fbp 校验） | 剩余：Path B（host 写回）交错时 fence/槽生命周期；跨帧源切换一致性；夹具 `f2.sourceFbp==16`、`f4.sourceFbp==0` | 待实测 |
| B8 | 复用外部上下文全量失效状态/uniform 缓存 | `gs_gl_hw_backend.cpp:34` `InvalidateAll`；`:285` `InvalidateUniformCache`；`:1274` clut stateTracker 失效；`gs_gl_device.cpp:452-456` adopted 上下文线程守卫 | 部分落地 | 剩余：外部上下文复用时，非 adopted 归属路径需全量失效 GL 状态跟踪器与 uniform 缓存；跨线程/上下文切换的失效边界 | 待修 |

### 6.4 已排除误报（沿用 round8 结论）

- `exactRtMatch` `tbp0==fbp*32u` 与 `gs_gl_pages.h:143` 块基址约定一致；
- GLSL ATST 映射与 CPU 后端 `gs_cpu_backend.cpp:359-377` 逐条一致。

### 6.5 已有 GL 自检日志基线

- `round8_selfcheck_gl_selfcheck_hw.txt`：CASE1/2 PASS；caps imageStore/persistentMap/texBarrier/sRGB/resetStatus/maxTex/maxTBO。
- `round8_selfcheck_gl_selfcheck3.txt`、`round8c_selfcheck_gl_selfcheck.txt`：gl3/gl1 路径结果。
- `compare`：C_ABE fallback=1，回退 CPU 后 diff=0（与 B5 口径一致）。

---

## 附：本轮未实测 / 待回填项

1. Q3 反馈闭环全部目标机数字（收敛帧数、<200µs/帧、后台≤一核10%、≤2MB、CRC 持久化/失效）。
2. 音频混音输出回调精确行号、声道布局与帧计数传递。
3. GL B1/B2/B3/B5/B7 夹具实跑；B6/B8 补丁点落地后复测。
4. Ninja/sccache T0–T3 冷构建与 ReleaseMode LTO 迭代口径。
5. DX11 CT32 解码槽、I_Z32 HW 深度、V2 三路径真机对照、Q7 helper 帧时间与像素一致性。
6. FFmpeg DLL 缺失降级与打包随包复测。

# round7 汇总（子代理2 → agx 回执落盘）

- 目录：`dx11_work/02_agx/round7/`（新建；未改/未删 round6 与 ps2xRuntime/ps2xRecomp 源码）
- 方法：`_common.md` 公共约束 + `body_NN.md` + `_agx_live.ps1`（pwsh 7，webchannel / Neon / effort=max），回执落 `live/reply_*.md`、`live/result_*.txt`，代码抽 `code_qN/`。
- 目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；所有新路径默认关，保留手写/精确解释器/CPU 回退；禁止游戏名/特定地址/图元/纹理尺寸特化。
- 经验文档对齐：`dx11_work/01_experience/round7_optimization_directions.md`（F1–F8 / A0–A4 / L1–L4 口径一致）。

## 一、回执状态表

| 题号 | 方向 | conversationId | reply 路径 | result 完整性字段 | 代码目录 |
|---|---|---|---|---|---|
| Q1 | FFmpeg 深化接入（IPU 软解 / MPEG 深优化 / 音频 / 录像导出 / DLL 部署与 LGPL） | c_6a57f98c18ce1797 | `live/reply_01_01.md` | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 81829B；req=r_4e2d24ccc4cf76dd / resp=rc_79f9576aeb7df920；模型 Neon High | `code_q1/` |
| Q2 | 真正 recomp→原生执行整体架构（EE 去 PC 回写/直跳/检查点/上下文瘦身、VU 块级 native、JIT vs AOT 取舍 + 自检 harness） | c_792f9751d30a8588 | `live/reply_02_02.md` | ok/closed/stage=True, bodyIncomplete=False, trunc=False, 73991B；req=r_bdc323e858087a35 / resp=rc_02aeca6e0cff99c2；模型 Neon High | `code_q2/` |
| Q3 | **新口径：二进制/运行期数据 + C++ 反馈学习（非 LLM / 非神经网络）**；热点快路径提升、PGO 反馈、自适应参数、离线自检 | c_00eb6640c677d8e6 | 首段 `live/reply_03_03.md`；续段 `live/reply_03_03r.md` | 首段 bodyIncomplete=True/trunc=True（触发续问）；续段 req=r_6e497018b575a40d / resp=rc_94342191fedf383e，36817B，stage=COMPLETED、Neon High（bodyIncomplete=True 为脚本启发式误报：末行表格行/代码块 `}` 触发，围栏闭合、章节齐全） | `code_q3/` |

- Q3 首段结果：`live/result_03_03.txt`（req=r_983ab714f527820b / resp=rc_afa1b8d699512552，67501B）；续段结果：`live/result_03_03r.txt`。
- 备注：两题续段/末段的 `bodyIncomplete/trunc` 标记来自脚本启发式（末字符为标点/`}`/表格竖线），人工核对均到 COMPLETED、围栏成对、模型 Neon High；无 Helium/Flash-Lite。

## 二、各题核心裁决要点

### Q1 · FFmpeg 深化接入
1. **IPU 软解**：libavcodec **不可整体替代** `Ps2Ipu`（BCLR/FDEC/VDEC/SETVQ/SETIQ/SETTH/PACK、BDEC RAW16 残差属 PS2 专有位流/协处理器语义，且依赖缺输入事务回滚）。合法快路径边界：`CSC` 宏块色彩转换（无 TH0/TH1 阈值且 32-bit RGBA 走 libswscale SIMD）；`IDEC` 完整 I-slice 封装送 libavcodec（完整终止码后触发，缺数据仍抛回滚，不支持/错误/A-B 超差自动回退手写）。开关 `PS2X_IPU_FFMPEG_DECODE` 默认 0。
2. **MPEG 深优化**：定位三大开销（每帧重建 SwsContext、每帧 av_frame_alloc/free + 临时 RGBA 堆缓冲、RAW8/RAW8xy 不必要 YUV→RGBA 转换）。新增 `MpegFramePool`（固定 4 槽 AVFrame 环形池 + `sws_getCachedContext` 缓存 + YUV 域直通 RAW8 打包），开关 `PS2X_MPEG_ZERO_COPY` 默认 0，失败回退现路径。
3. **音频**：SPU2/VAG/ADPCM 解码与多路混音**必须保留手写**（FFmpeg `adpcm_psx` 不支持块级动态 LSA 循环、4 点高斯插值、实时变调、ADSR/混响；手写 VAG 在 i3-4170 占比 <0.1%）；仅离线/流式样本采样率转换与声道重映射可走 libswresample，开关 `PS2X_AUDIO_SWR_RESAMPLE` 默认 0。
4. **录像/截图**：预编译包为 lgpl-amd64-shared（**不含 GPL libx264**），HD4400 不做硬编；编码器探针依次 `libopenh264 → mpeg4 → mjpeg`（音频可选内置 LGPL aac）。抓屏挂钩 GS Present 返回帧（优先零额外回拷复用 CPU 帧指针）；后台单线程编码 + 3 帧固定环形池 + 满队列丢帧背压，不阻塞 Present。开关 `PS2X_RECORD_MP4` 默认 0，`PS2X_RECORD_THREADS` 默认 1（2C4T 钳制 ≤2）。
5. **DLL 部署 / LGPL**：现有 `CopyFfmpegDlls.cmake` 仅校验 `*.dll` 非空，缺单个核心 DLL 会运行期 `0xc0000135`；补齐 5 个核心运行库强校验、随包 `THIRD_PARTY_NOTICES_FFMPEG.txt`、统一 `ps2_ffmpeg_config.{h,cpp}`（无 FFmpeg 编译时各运行期开关安全降级关闭）。LGPL 动态链接、不得静态链 GPL 组件。

### Q2 · recomp→原生执行整体架构
1. **EE 瓶颈定位**：`function_emitter.cpp:203-206` 对每条非控制流指令无条件发射 `ctx->pc=`，产生冗余 L1D 写回并制造不可消除内存副作用，阻碍寄存器提升与重排；`EeScheduler.cpp:295-306` 与 `ps2_runtime.cpp:1475-1533` 函数边界查表分派，块内直跳缺回边周期检查点；`R5900Context` 全字段逐指令内存读写，缺热状态局部镜像与边界同步协议。
2. **EE 裁决**：仅异常/陷阱、MMIO、COP0 状态写、CACHE/SYNC、跨函数调用/间接跳转、回边检查点、函数出口保留 PC 回写；纯直线 ALU/MMI/FPU 与常规 RDRAM 访存省略逐指令 PC 回写。快分派须保留周期检查点、中断/异常插入点与安全点清单；上下文瘦身给热/冷区布局与边界同步协议。开关族：`PS2X_RECOMP_FAST_DISPATCH`/`PS2X_RECOMP_NATIVE_STATE`/`PS2X_RECOMP_CLOSED_LOOP`/`PS2X_RECOMP_SAFEPOINTS`/`PS2X_RECOMP_SLICE_CYCLES`，默认 0/未设。
3. **VU1 裁决**：块级快速路径分层 O1（保留逐对精确管线，消冗余解码/读表）/ O2（无冲突无停顿直线对组批量发射）/ O4（可静态判定依赖/延迟的基本块原生执行）；守卫拒绝、reserved、冲突、异常回退解释器；接 `TryEnter → BeginRun → nativeBlock → RollbackAndReturnFalse/Commit → Leave` 闭环。FMAC sticky/红旗/CLIP/Q/P/I、vi 写后读、延迟槽/ebit/dBit/tBit、Xgkick、16KB 数据区须显式复现并可逐字段回归。开关 `PS2X_VU1_NATIVE`/`PS2X_VU1_NATIVE_TIER`/`PS2X_VU1_FORCE_FALLBACK_REPLAY`/`PS2X_VU1_UNDO_CHECK`，默认 0/未设。
4. **路线取舍**：推荐先 AOT（源码级 C++ 发射/模板）剥离运行期模拟 helper 层；运行期 JIT/IR 后端作为后续可选路线，在 2C4T、无 JIT 历史、要求可回退前提下复杂度/维护风险高。最小原型先落 EE 直线快路径或 VU1 O1；自检 harness 覆盖逐比特状态快照、调度/周期回归、回退计数、超时保护与合成 trace 双跑。

### Q3 · 运行期数据 → C++ 反馈学习（非 LLM/NN）
1. **架构**：纯 CPU 确定性统计 + 滞回状态机 + 后台单线程增量提升 + 帧边界安全点提交；**明确排除 LLM/神经网络/权重模型**。关闭开关时热路径仅单次 bool 分支，零 QPC、零原子 RMW、零堆分配；无数据/校验失败/指标恶化自动回退基线。
2. **热点判定**：`HotBlockEntry`（4096 槽开放寻址哈希 ≈256KiB），键 `(DomainTag, pcOrKey, codeEpoch)`；候选晋升需命中 ≥256 且（累计周期 ≥500000 或占比 ≥15‰）且回退率 <50‰ 且过冷却期；降级/黑名单（单窗口回退 >2 冷却 600 帧，同 epoch 降级 3 次拉黑）。
3. **PGO 闭环**：二进制头 `magic PS2PGO01`/version/codeImageHash64/CRC32，缺失/不符/校验失败丢弃回基线；编译期 PGO 仅在 `-O2`/`/O2` 下导出符号排序文件（MSVC `/ORDER:@` 或 LLD `--symbol-ordering-file`），禁止 `-O1 PGO`；分支偏置供 `[[likely]]/[[unlikely]]`；运行期按历史热点预热 Candidate（仍过守卫/冷却）。
4. **自适应白名单**：可热切项（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull/eeSliceBudget 等），互斥约束（compare 模式强制同步 asyncPull、BatcherV2 子开关依赖主开关）；必须重启项决策层直接拒绝；观察窗 120 帧内 p95 >基线×1.08 或 max >基线×1.25 或回退越界即 `RevertAction` 快照回退 + 指数退避，累计回退 3 次锁死基线。
5. **验收口径**：300–600 帧（5–10s@60fps）内热点集合变化率 <5% 且连续 3 窗无切换判收敛；采集+决策 <200us；后台线程空闲 0% CPU、产物缓存 ≤2MiB；切换 ≤6 次/3600 帧；离线合成 trace 覆盖热点发现/后台提升与回退/白名单与重启项拒绝/PGO 落盘与损坏回退四条链路。
6. **Q3 续段闭合的 5 处隐患**：`HotBlockEntry` 64B 对齐重排 + `promoted` 升级 `std::atomic<const PromotedArtifact*>`；补公开 `RevertAction`/`ApplyAction`；产物 2MiB 字节上限 + LRU 淘汰；后台线程 `workerHasPending_` 消除丢失唤醒；PGO CRC32 覆盖头+负载 + `RunRecompFeedbackSelfcheck()` 入口与 <200us/回退/CRC 断言。

## 三、给子代理3 的落点清单（合入前必读）

### Q1（code_q1/）
- 新完整文件：`ps2_ffmpeg_config.{h,cpp}`、`ps2_ipu_ffmpeg.{h,cpp}`、`ps2_mpeg_frame_pool.{h,cpp}`、`ps2_audio_resampler.{h,cpp}`、`ps2_recorder.{h,cpp}`；`cmake/CopyFfmpegDlls.cmake`（强校验）、`THIRD_PARTY_NOTICES_FFMPEG.txt`。
- 补丁落点（`patches/`，函数级/CMake 片段）：`ps2_ipu.{h,cpp}` 入口与回退钩子、`CMakeLists.txt` 链接/暂存/install 段。
- 落地顺序：先 F6 依赖健壮性（DLL 强校验 + 无 FFmpeg 降级）→ F1 MPEG 帧池零拷贝 → F2 IPU 对照快路径 → F8 媒体计时计数 → F3 音频重采样 → F4/F5 录像截图。

### Q2（code_q2/）
- 新完整文件：`ee_recomp_config.h`、`ee_native_state.h`、`recomp_fastpath_proto.h`、`recomp_selfcheck.h`、`vu/ps2_vu1_native_blocks.{h,cpp}`。
- 补丁落点（`patches/`）：`function_emitter.cpp`（去逐指令 PC 回写）、`ps2_runtime.cpp`/`EeScheduler.cpp`（调度/安全点接线）、`ps2_vu1.h`/`ps2_vu1_core.cpp:1682-1727`（VU1 守卫/native 槽接线）、selfcheck 接线。
- 阶段顺序：**A0 基线遥测 + VU/EE 数值与调度自检先行** → A1 EE 块级局部优化 → A2 EE 原生状态/轻量分派 → A3 VU 块级原生快路径 → A4 SMC 页版本/safepoint/Shadow Diff。

### Q3（code_q3/）
- 首段完整文件：`recomp_feedback_config.h`、`recomp_feedback.h`、`src/lib/recomp_feedback.cpp`、`tests/recomp_feedback_selfcheck.cpp`。
- **合并注意**：续段补丁在 `patches/`——`q_01/q_02`（头文件 64B/原子/RevertAction 字段）与 `q_03`（核心 cpp 后台线程/LRU/PGO/RevertAction 实现）须覆盖合并到首段完整文件；更新后的自检为 `tests/recomp_feedback_selfcheck.cpp.r6`（**以 .r6 为准**，覆盖首段同名文件）。
- 接线补丁（`patches/q_01..q_04`）：`ps2_runtime.cpp` EE 分派入口、`EeScheduler.cpp` 检查点、`ps2_vu1_core.cpp` VU1 回退分支、GS DX11 `Present` 帧边界采样/热切同步。
- 联动：L1 热点快路径提升对应 Q2 A1/A2/A3；L2 离线 PGO 导出；L3 按需重编译特化缓存（复用 A4 页版本校验）；L4 自适应参数白名单。

## 四、优先合入顺序（与方向文档 P0/P1/P2 对齐）

- **P0（地基，先做）**：Q1-F6 FFmpeg 依赖健壮性/回退口径；Q2-A0 基线遥测 + VU/EE 数值与调度自检地基；Q3 反馈引擎配置/开关与离线 selfcheck 入口（默认关、不接主线）。
- **P1**：Q1-F1 MPEG 零拷贝/帧池、F2 IPU 对照快路径、F7 LGPL 清单、F8 媒体计时计数；Q2-A1 EE 块级局部优化、A2 EE 原生状态/轻量分派、A3 VU 块级原生快路径；Q3-L1 热点快路径提升、L4 自适应参数。
- **P2**：Q1-F3 音频重采样、F4 录像 mp4、F5 截图导出；Q2-A4 SMC 页版本/safepoint/Shadow Diff；Q3-L2 离线 PGO 反馈、L3 按需重编译特化缓存。

## 五、未决/风险提示

- 所有收益、开销上限、收敛帧数均为静态推断目标，须在 i3-4170/HD4400 上 profiling 后实测回填；正确性以 selfcheck / 真机为准。
- Q2 承接 round6 Q11/Q12/Q13：Q12 历史回执模型存疑需逐函数复核；VU 红线（FMAC sticky/红旗/CLIP 历史/延迟槽/HI-LO）与 EE 调度定时器/事件/线程红线未过自检前不得放开快路径。
- Q3 首段 `recomp_feedback.h/.cpp` 与续段补丁为叠加关系，落地前须按本汇总“合并注意”复核头文件字段与 cpp 实现一致性。

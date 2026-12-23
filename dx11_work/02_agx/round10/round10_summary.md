# round10 回执汇总（子代理2，落盘目录 `dx11_work/02_agx/round10/`）

> 状态：**五题全部取得 Neon High 回执并抽取代码**；首轮上游持续 1060，经 `agx sync` + `agx login --cdp -y` 刷新本地会话后恢复；Q1/Q2/Q3/Q4 首轮回执截断，均用 `-Resume <convId>` 续到 closed=True。round9 及以前目录、源码树未改动；本轮只在 `round10/` 新增文件。

## 1. 题号 / 回执路径 / 完整性字段

| 题号 | 权威回执（续回合） | 首轮回执（截断留档） | convId | result 完整性 | 抽取 |
|---|---|---|---|---|---|
| Q1 Z32 深度收尾 + F_ZWrite 506 | `live/reply_01_01r.md` | `live/reply_01.md` | `c_63f376d45faed875` | ok=True cfg/model=Neon tele=True closed=True stage=True bodyIncomplete=False trunc=False bytes=51809 | `code_q1/` 24 文件 |
| Q4 GL 余留 FAIL（哨兵/PBO fbp/双源） | `live/reply_04_04r.md` | `live/reply_04.md` | `c_8c846d93965d6782` | ok=True cfg/model=Neon tele=True closed=True stage=True bodyIncomplete=False trunc=False bytes=38048 | `code_q4/` 11 文件 |
| Q3 S2 分派层 / S3 VU1 成员 / D9 helper | `live/reply_03_03r.md` | `live/reply_03.md` | `c_594891f3739e70a4` | ok=True cfg/model=Neon tele=True closed=True stage=True **bodyIncomplete=True trunc=True**（启发式标记；围栏 54 成对、尾部闭合，见 §3 备注） | `code_q3/` 28 文件 |
| Q2 FFmpeg 零拷贝池 / swresample / 降级 | `live/reply_02_02r.md` | `live/reply_02.md` | `c_455b700f751f26f0` | ok=True cfg/model=Neon tele=True closed=True stage=True bodyIncomplete=False trunc=False bytes=98022 | `code_q2/` 18 文件 |
| Q5 反馈长 trace 复核与默认开判定 | `live/reply_05.md` | — | `c_94f2f16e551ad151` | ok=True cfg/model=Neon tele=True closed=True stage=True bodyIncomplete=False trunc=False bytes=54982 | `code_q5/` 4 文件 |

- 所有权威回执人工核对「实际响应模型: Neon High」；无 Helium/1060 降级回执被抽取。
- 脚本：`_agx_live.ps1`（重试/完整性判定）；抽取：`_extract_round10.ps1`（数组参数须点-source `@(...)`）。

## 2. 各题核心裁决

### Q1（code_q1）
- **DSV 槽生命周期未闭环**：`AcquireDsvSlot`/`ResolveDirtySlotsToHostVram` 从未接入 backend 流程；补丁补 `ResolveDepthSlotsIfDirtyLocked`/`InvalidateAllVramCachesLocked`，挂到 Submit 三处回退、LoadClut/BeginTransfer/UploadImage/TextureFlush/Sync/Present/ClearFramebuffer/Consume/ReadVram/WriteVram/SnapshotVram；复用现有 fence/PullGpu 窗口；失败粘性回退 CPU，不触发整卡 OnDeviceLost。
- **zDiff=286 根因**：HLSL `dsTwoSum/dsTwoProd` 缺 `precise`，FXC 代数化简把 48-bit DS 退化为 24-bit float32；`DsToUint32` 钳位常量 `4294967295.0f` 舍入为 2^32 误判；叠加 Z32 单边覆盖截断（旧 Z 未写保留旧值）。
- **F_ZWrite edgeDiff=506 根因**：Z32 开启后图元进 DX11，但 `enableEdgeCoverage=0` 走旧 `Draw(3)` + 严格 `w<0` 丢弃，边覆盖口径与 CPU `v2` 基准 `denom/winding/kEdgeEpsilon=1e-4` 不一致；已排除 ZMSK 极性反转与 DATE/DATM 串路径。
- 开关复用 `GSDx11Config.enableZ32Depth`（`PS2X_DX11_Z32_DEPTH`，默认 0）、`enableHwRt`、`enableEdgeCoverage`；DSV 路径默认仅承接 Z24，Z32 走 M1 UAV 整数 Z；GEQUAL/GREATER 仍禁止。compare test 落位 `tests/gs_dx11_q5_compare_test.cpp`。

### Q4（code_q4）
- **0xFFFFFFFF 哨兵定性**：B1_B2/B3/B6 根因是 Present 帧尺寸/显示矩形与 CPU 侧不一致（Path C 直接返 PBO 帧触发 `CompareFrames` 宽高/像素数不等哨兵），不是未初始化/未 flush；B1_B2 另缺 `TextureFlush()`，B3 另因 `colclamp=0` 着色器 WRAP 折叠把 255 截成 0。
- **B7 f2_fbp=0**：`sourceFbp` 已正确记录；问题是跨源弃槽后非阻塞回退 CPU + Path B 未清在途 PBO fence（`DiscardPendingPresentReadbacks` 原 private 零调用）；补丁公开该方法并在 Path B 清理，按请求 fbp 重新提交再收割。
- **双源混合**：按 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)` 运行时探针 + `GL_ARB_blend_func_extended` 同名/着色器输入约束判定；不支持或编译失败回退 CPU；B5_B8 残余 2500（50×50）为 UNORM8 ±1 LSB 量化偏差，双源开关下不能完全消除时保留 CPU 回退保守口径。新路径默认 0。

### Q3（code_q3）
- **S2**：`EeFastDispatchTable`（直映 4096 槽、键 4 字节对齐 EE PC、代数失效 O(1)）落 HEAD 真实链路 `lookupFunction/hasFunction/replaceFunction/notifyEeCodeModified`、`dispatchGuestBranch`、`EeScheduler::run`；查询顺序 promoted → 新表 → 现有稠密表；未命中/守卫拒绝回退基线并 `RecordBlockFallback`；开关复用 `ee_recomp_config.h fastDispatch`（`PS2X_RECOMP_FAST_DISPATCH`，默认 0），受 `RecompRuntimeGate::eeKillSwitch` 熔断；关时热路径不查表、与 HEAD 逐项等价；EE 切片基础设施不存在，未臆造。
- **S3**：为避免与 `ps2_vu1.h` 循环 include，采用 `ps2_vu1_core.cpp` 内嵌套 Pimpl `NativeState` 承载 `m_nativeBlockCache/m_microCodeGeneration/m_vuData/m_nativeInFlight/m_undoLog/m_nativeStats/m_nativeStickyDisabled`；UndoLog 严格 HEAD `BeginRun(reserveEntries)`/`RollbackAndReturnFalse(vuMem16KB)`；守卫限纯直线块（无管线残余/分支/XGKICK/停机位/标志读/4 拍冒险）；违例/强回放 16KB 数据区+寄存器+管线状态位级无损回滚；默认 0 `PS2X_VU1_NATIVE`，失败回退精确解释器；V00–V12b 位级断言清单已附。
- **D9**：present helper 一期只做能力封装/自检，默认 0 `PS2X_DX11_PRESENT_HELPER`，关时走原 CPU-delegate；HEAD 当前无线性 RGBA 帧源，不改默认呈现。
- **备注**：`result_03_03r.txt` 标 bodyIncomplete=True/trunc=True，但抽取后大文件（`ee_fast_dispatch_table.cpp` 2844B、`ps2_runtime.cpp` 11949B、`ps2_vu1_core.cpp` 16341B、smoke 2057B）尾部均为闭合括号/`[PASS]`；impl 落点前需复核 q_13/q_15 等小片段是否为节选补丁（非完整函数）。

### Q2（code_q2）
- **MPEG 零拷贝**：`MpegFfmpegDecoder::feed` 接 `ps2_mpeg_frame_pool`，帧获取/回收/帧序/清池/异常回退旧 rgba vector 路径；`PS2X_MPEG_ZERO_COPY` 默认 0；池容量与 12GB UMA 上限已约束。
- **音频 swresample**：`ps2_audio_stream.cpp` submit/`onAudioPcmS16` 挂接，采样率/声道布局/格式(S16/FLT)/frame 计数/缓冲齐全；`PS2X_AUDIO_SWR_RESAMPLE` 默认 0；`PS2X_AUDIO_SWR_AB_VERIFY` 做 swresample vs 手写样本级/容差对照，超阈值回退手写；同率同声道直通 no-op。
- **缺 DLL 降级**：`PS2X_FFMPEG_DIR`/`PS2X_FFMPEG_DISABLE`/PATH 隔离指空目录；`ps2_ffmpeg_config` 探针路径解析/强制缺失/开关自动关闭/日志；缺库时 ipuFfmpegDecode/audioSwrResample/recordEnabled/mpegZeroCopy 关闭、recordThreads 钳 2、截图魔数自检；不改不删真实 DLL；`CopyFfmpegDlls.cmake` 变量名兼容给最小处置。
- **capture/recorder**：三后端 hook 与 submit 时机已核，补丁补帧边界/pts/帧序/截图尺寸格式（见 code_q2 q_07..q_10）。

### Q5（code_q5）
- **默认开判定：全部保持默认 0**，沿用 round9 保守开关（`PS2X_FEEDBACK_ENABLE/PROMOTION/ADAPTIVE/ALLOW_VISUAL_SCALE=0`）。
- 审计定位两处长时阻塞缺陷：`ownedArtifacts_` 只增不减（失效/淘汰未移入 retired 释放）；旧 `codeEpoch` 高命中槽位滞留（驱逐条件 `hitCount<4` 致旧 epoch 热点不立即释放槽位）。
- 长 trace smoke `tests/recomp_feedback_long_trace.cpp`（≥36000 帧，多窗口/多 RT、Zipf 冷热分布、降级→冷却→再提升、黑名单防震荡、失效重收敛、热切退化回退、多 per-game key、双跑哈希一致）；断言上限：收敛 ≤600 帧、失效后重收敛 ≤900、avg<25µs、p95<200µs、max<2000µs、worker 空闲 <1%、cache ≤2MiB。
- 真机 trace 接口 `recomp_feedback_trace.{h,cpp}`：只读、默认关、开销上限；合成 trace 不作默认开依据，长 trace 五项达标后再议分级默认开。

## 3. 给子代理3 的优先合入顺序（回执已留档，按此落地）

1. **Q1（P0）**：DSV 槽生命周期接线 → HLSL `precise`/钳位/边覆盖修正 → zDiff 286、F_ZWrite 506 复核 → compare test 落位；默认关回归须与现状一致。
2. **Q4（P1）**：Present 帧几何/显示矩形对齐 → B7 跨源 PBO 选槽与 fence 清理 → B3 COLCLAMP WRAP 修正 → 双源能力探针与 CPU 回退；逐项核对断言强度未放宽。
3. **Q3（P1，三项独立可回退）**：S2 `EeFastDispatchTable` 接入（先复核小片段完整性）→ S3 VU1 native 成员/bridge/UndoLog 接入并过 V00–V12b 位级断言 → D9 present helper 封装集成。
4. **Q2（P1）**：MPEG 零拷贝最小子集 → 音频 swresample 与 AB 对照 → 缺 DLL 空目录降级验证 → recorder/capture 参数复核。
5. **Q5（P2）**：长 trace smoke 与真机 trace 只读接口；修复两处内存/槽位滞留；默认开判定待真机复核。

## 4. 未完成 / 限制

- Q3 回执启发式完整性标记待人工复核小片段；未在本轮编译运行（无 IDE/构建命令实跑），所有断言/预期数字以回执为准，未臆造 PASS。
- 真机复核项：HD4400 双源能力、FFmpeg 缺库降级、真实游戏 trace 占用与收敛、VU1 native 位级快照、Z32 两条路径逐像素 dump。
- 未改动 round9 及以前任何文件、日志与 HEAD 源码；本轮产物全部位于 `dx11_work/02_agx/round10/`。

# round10 给 agx 的针对性问题清单（子代理1，只读源码 + 增量写报告）

口径：问题对应 `round10_optimization_directions.md` 章节；证据带 file:line；未实测项标「待实测」；默认 0 开关 + CPU 回退；禁止游戏名/地址特化。

---

## Q1（对应第 1 项 Z32）：深度格式承接口径与 286 像素差优先排查方向

1. **Z32 是否允许走 D32F DSV 承接？** `depth_target.h:4-7` 已注明 Z32 进 D32_FLOAT 超 24 位尾数有损、DSV 默认仅承接 Z24；请拍板：Z32 只走 M1 整数 UAV 路径（`gs_uav_ps.hlsl:233-251/:330-333`），DSV 路径严格限定 Z24？还是 D32F 承接 Z32 且接受尾数误差？
2. **`zbp<<5` 单位口径**：`backend.cpp:236/:1121` 在 enableZ32Depth 时把 zbp 左移 5；HLSL `AddrZBufferBytes` 接收的 zbp 单位（PS2 ZBUF 页 256B）与地址换算是否同口径？请确认左移 5 是否正确，还是应为块/字单位换算。
3. **286 像素 zDiff 优先查哪一项**：候选为 (a) Z32 swizzle 地址映射、(b) `DsToUint32` 双单精度 >24bit 截断、(c) zOld 读取/24 位掩码、(d) 对比方向/反深度。请给出排查优先级与预期对照值。
4. **F_ZWrite 506 cpuOnly 机理**：cpu=0x00000000 / dx=0xFF604020，Bbox=[82,96..170,154]。期望口径是「CPU 深度拒绝而 DX 通过」还是「边缘覆盖差异」？UAV PS 与 CPU 后端在 depth-write 谓词/zmask 极性上应以哪边为准？
5. **DSV 槽生命周期**：`AcquireDsvSlot`/`ResolveDirtySlotsToHostVram`（depth_target.cpp:381/:455）接入 Submit/Present/ReadVram 时，staging 槽是否每帧复用？跨帧异步读回 fence 生命周期是否需要新增围栏管理？

## Q2（对应第 1 项夹具落位）：tests target include 目录口径

1. `gs_dx11_depth_target.h` 物理在 `src/lib/gs/dx11/`（CMake PRIVATE，`CMakeLists.txt:456`），而 eval/backend 头在 `include/runtime/gs/dx11/`（PUBLIC，`:455`）。若 HEAD 新增 `tests/gs_dx11_q5_compare_test.cpp` 独立 target，include 目录应同时挂 `include/` 与 `src/lib/gs/dx11`，还是把 depth_target.h 迁到 include 下统一前缀？
2. 夹具 `:10` 裸 `#include "gs_dx11_depth_target.h"` 与 `:5-9` 的 `runtime/gs/...` 前缀不一致，HEAD 落位时应统一为哪种形式？

## Q3（对应第 3 项 S2）：最小新分派层与现有表/反馈引擎的边界

1. **新分派表与生成稠密表的关系**：`ps2_runtime.cpp:1227-1267` 已有 `g_ps2RecompiledFunctionTable` 稠密表；新 S2 分派层是只兜 EE 冷/候选块，还是替换稠密表？查询顺序建议为 promoted artifact → 新分派表 → 稠密表，是否认可？
2. **与 Q3 `LookupPromoted` 的衔接**：`dispatchGuestBranch:1590-1621` 已接入 promoted 快路径与守卫；新分派表命中/未命中是否继续喂 `RecordBlockHit/Fallback`？SMC 代码页写/SYNCI 失效清槽应挂 `NotifyCodeInvalidated` 还是 `markSmcDirty`（`ee_scheduler.h:287`）？
3. **安全点/闭合循环周期**：`ee_recomp_config.h:13-17` 的 fastDispatch/closedLoop/safepoints/sliceCycles 与 `checkpointDue`（`ee_scheduler.h:291`）周期如何对齐？新分派层是否允许在 EeScheduler 内新增 per-block 切片，还是严格不改造 OS 线程调度器？
4. **红线复核**：中断/异常态(EXL)/COP0/延迟槽守卫是否沿用 `:1595-1597` 现有判据；未覆盖指令回退精确解释器的谓词清单还需补哪些？

## Q4（对应第 3 项 S3）：VU1 native 成员接入与 UndoLog 回滚闭环

1. **待补成员清单**：`m_nativeBlockCache(Vu1CompiledBlockCache)`、`m_microCodeGeneration`、`m_vuData`、`m_nativeInFlight(atomic<bool>)`、`m_undoLog(Vu1QwordUndoLog)`、`m_nativeStats(Vu1NativeRunStats)`、`ExecuteCompiledPairBridge`、`hasPendingFmacOrDivOrEfuPipeline`、`hasPendingXgkick`。是否齐全，有无 HEAD 已存在而我漏判的成员？
2. **守卫谓词复用**：`hasPendingFmacOrDivOrEfuPipeline` 复用现有 `m_flagPipeline/m_fdiv/m_efu`，`hasPendingXgkick` 复用 `m_xgkick`（`ps2_vu1.h:235-242`）；是否需要独立的 in-flight 状态位？
3. **UndoLog 方法名与回滚闭环**：HEAD 口径为 `BeginRun(reserveEntries)` / `RollbackAndReturnFalse(vuMem16KB)`；违例/强回放时回滚 16KB 数据区与状态后交解释器重跑，此闭环是否与 `ExecuteVu1NativeBlockWithUndo`（native_blocks.h:259-269）语义一致？
4. **统计口径**：`Vu1NativeRunStats`（entryAttempts/declinedByGuard/declinedByConcurrency/blocksCompiled/Rejected/Committed/rollbacks/forceReplay/pairsExecutedNative）哪些需进 headless 自检断言，哪些仅遥测？

## Q5（对应第 4 项 GL）：双源混合可行性与 PBO 跨源收割

1. **HD4400 双源能力**：日志 `round9_selfcheck_gl_b1_b8.txt:2` 未列 `GL_ARB_blend_func_extended`；`gl_shaders.cpp:375-376` 以 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)≥1` 判定。请确认 HD4400 GL4.3 是否支持双源混合；若不支持，B5_B8 保留 CPU 回退 fallback=1 是否为默认口径？
2. **PBO 跨源收割**：fbp=0→16→0 三次切换，双槽流水首帧/跨源落空（`gl_vram.cpp:1052-1058` 跨源拒旧槽）。是否需要三槽、或允许「按请求 fbp 重新提交后再收割」而非直接拒旧槽？
3. **0xFFFFFFFF 哨兵定位**：`CompareFrames:76-92` 宽高/像素数不一致返回哨兵；B1_B2/B3/B6 的 GL Present 空帧，优先怀疑路径 C 收割帧尺寸 stale，还是路径 A/B 委托 cpu_->Present 维度不一致？需要补哪些日志（路径标号、harvested、outW/outH、pixels.size）才能定位？
4. **B6 RT 高度**：高 383 条纹/三角（scissor 0..383），是否存在 RT 高度按显示矩形截断、与 CPU 侧 host vram 布局不一致？

## Q6（对应第 2 项 FFmpeg / 第 5 项 Q3）：降级验证与长 trace 阈值

1. **FFmpeg 目录覆盖键**：当前无 `PS2X_FFMPEG_DIR`；真机降级验证是隔离 PATH（去 FFmpeg bin）即可，还是需要新增一个 env 指向不存在目录？缺库自动关门控清单（ipuFfmpegDecode/audioSwrResample/recordEnabled/mpegZeroCopy、recordThreads 钳 2、截图 PNG/BMP 魔数）是否完整？
2. **音频重采样落位**：swresample 挂 `submit`（`ps2_audio_stream.cpp:279`）还是宿主拉取 `fillHostAudio` `:130-138`？同率同声道直通 no-op 时，声道布局/帧计数口径以哪边为准？
3. **默认开条件阈值**：长 trace（36000 帧、≥20 热点块、promote→demote→repromote 切换、退化注入）5 项指标——<200µs/帧、≤一核 10%、≤2MB、收敛帧数稳定、双跑哈希一致——是否作为反馈引擎默认开的硬性条件？当前合成 trace（300 帧收敛、3.31µs）明确不作默认开依据，是否认可？

## 附：待实测清单（本轮静态审计未实跑）

- Z32 两条路径逐像素 dump（zOld/zv/ztst/zmask/zte/date/datm）定位 286 与 506。
- `PS2X_GL_DUAL_SRC_BLEND=1` 下 HD4400 双源能力实测。
- 真机/真实 trace 反馈引擎占用与收敛帧数复核。
- FFmpeg 缺库实机降级（env 隔离后各核心 false、截图魔数）。
- 11 项回归全量重跑（vu_headless 128 PASS、ee_table、recomp_feedback、gl3/gl1/gl2/gl_hw/gs_compare/cpu_present/dx11_compare/gl_b1_b8）。

# Q7：VU1 守卫 / CPU 脏 Present 与 AVX2 探针 / VIF1 安全分流——最小接线裁决

## 背景
以下 5 个头已落树但未接线：`ps2_vu1_safety_guards.h`、`gs_cpu_opt_helpers.h`、`gs_cpu_dirty_present.h`、`ps2_vif1_path2_guard.h`、`ps2_runtime_arbiter_guard.h`。本仓库当前 VU1 为纯解释器（无 native 翻译块），无异步 VIF1 worker。目标硬件 i3-4170（2C4T，Haswell，AVX2 可用但需 opt-in 探针）。

## 待贴源码
### VU1 守卫（round3 取码）
<<<FILE:r3code/ps2xRuntime/src/lib/vu/ps2_vu1_safety_guards.h>>>

### 仓库 VU1 核心（接线落点）
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp>>>

### CPU 脏 Present / AVX2 辅助（round3 取码）
<<<FILE:r3code/ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h>>>

<<<FILE:r3code/ps2xRuntime/src/lib/gs/gs_cpu_opt_helpers.h>>>

### 仓库 CPU 后端头（现有成员/接口）
<<<FILE:ps2xRuntime/include/runtime/gs/gs_cpu_backend.h>>>

### VIF1 安全分流（round3 取码 + 仓库现状）
<<<FILE:r3code/ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp>>>

<<<FILE:ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp>>>

## 请给裁决与最小接线补丁

### 1) VU1 guards 接到 `ps2_vu1_core.cpp`
- 对照仓库 `execute / resume / run / startXgkick / finishXgkick / commitReadyPipelines / queueStore` 等入口，列出守卫状态（`Vu1EntryGuardState`：xgkickActive/branchPending/ebit/stopRequested/haltAfterDelaySlot）应在哪些函数置位/清位；
- `ValidateVu1PairStructure` / `ComputeLowerVfWriteMaskAfterUpper` / `AreSpeculatedLanesSatisfied` / `Vu1QwordUndoLog` 在纯解释器现状下：哪些本就由解释器天然保证（无需接），哪些是为将来 native 路径预留、当前仅留接口不接；
- UndoLog 回滚闭环：若将来 native 块写 16KB VU1 内存，`RecordBeforeWrite`/`Commit`/`RollbackAndReturnFalse` 的最小接入点；当前解释器路径是否应完全不启用 UndoLog；
- 保留旧路径开关（config/env 名、默认值）；未验证路径不得改变现状行为。

### 2) CPU 后端接脏 Present 缓存 + AVX2 探针
- `m_dirtyPresent`（`GSCpuDirtyPresentCache`）：在 `SubmitNow`/几何覆盖处标脏行（`MarkFrameRowsDirty`/`MarkSinglePixelDirty`），在 `PresentFromLocalMemory`/`CaptureFrameNow` 取 `BeginPresentSlot` 得到待解码行集，只解码脏行带；给出完整接线补丁（成员初始化、Reset/InvalidateAll、帧边界）；
- `GSCpuOptConfig` / `ProbeCpuAvx2Support`（CPUID.7 EBX bit5 + OSXSAVE/AVX/XCR0）：在 CPU 后端初始化期解析一次；`enableAvx2SpanFill` 仅在探针通过且 env 开启时走 AVX2 跨度填充，基线标量路径保留；i3-4170 之外（AVX1-only/无 YMM 保存）必须回退；
- 多光栅参与者口径（`ResolveRasterParticipantsCount`，2C4T 默认 2）与现有 `RasterWorkers` 的关系；开关默认 OFF。

### 3) VIF1 `ProcessVif1DirectPayloadSafe` / FLUSH 分流是否要接
- 对照仓库 `ps2_vif1_interpreter.cpp` 现状：本仓库无异步 VIF1 worker，FLUSH 等待如何处理（自旋/同步阻塞）；`ExecuteVif1FlushCommandSafe` 的 worker-queue 回调在无 worker 时应落到什么等价语义；
- 裁决：本仓库当前是否需要接 `ProcessVif1DirectPayloadSafe` 与 FLUSH 严格分流；若需要，给最小接线（回调如何绑定到现有 VU1/GIF 同步路径）；若不需要，明确写"现状解释循环内联处理即可，守卫头预留"，并说明将来引入异步 worker 时的接入点；
- `ps2_vif1_path2_guard.h` / `ps2_runtime_arbiter_guard.h` 是否需要同批接线。

输出 `=== FILE:` 围栏；函数级补丁完整；不引入游戏特化；所有新路径默认 OFF 且可回退旧行为。

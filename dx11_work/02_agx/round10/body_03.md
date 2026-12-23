# Q3 · S2 最小 recompiled-function 分派层 + S3 VU1 核心成员补全 + D9 present helper 集成

## 现状（round9 落地报告 §15）

- S1 自检/熔断地基 `recomp_runtime_gate.h` 已落位；D9 present helper 脚手架 `gs_dx11_present_helper.{h,cpp}` 在树但**未集成**后端 Present（HEAD DX11 Present 为 CPU-delegate 路径，无线性 RGBA 帧源与 `presentHelper_`/`usePresentHelper` 配置位）。
- **S2 未落地**：HEAD `EeScheduler` 是 OS 线程调度器，源码内无 `runSlice`/`lookupRecompiledFunction`/`invokeRecompiledFunction`/`runSliceBaseline`；function_emitter 与 runtime 调度循环未接通。
- **S3 未落地**：`ps2_vu1_core.cpp` 尚无 `m_nativeBlockCache`/`m_microCodeGeneration`/`m_vuData`/`m_nativeInFlight`/`m_undoLog`/`m_nativeStats`/`ExecuteCompiledPairBridge`/`hasPendingFmacOrDivOrEfuPipeline`/`hasPendingXgkick`。
- VU1 native API 口径（HEAD `Vu1QwordUndoLog`）：`BeginRun(reserveEntries)` / `RollbackAndReturnFalse(vuMem16KB)`；旧抽取件写的 `Reset()`/`Rollback(vuData,dataSize)` 已作废，禁止照抄。

## 交付要求（先结论后完整代码；默认 0 开关；关时逐项等价；保留精确解释器回退）

### ① S2：新最小分派/查表层

给完整可编译补丁（新文件用 `=== FILE: ps2xRuntime/... ===`，函数级补丁给完整函数体）：
- 新增文件/类名；表结构（哈希表或直接映射，键为 EE 指令地址）；查找/插入/失效口径。
- 与 HEAD `ps2_runtime` 现有 call/jump/lookup 路径接入口：`lookupFunction`/`hasFunction`/`dispatchGuestBranch`/`replaceFunction`（签名以嵌入头为准）；在 EE 调度循环的接入口与回退路径。
- 默认 0 开关（HEAD `ee_recomp_config.h` 现有位 `fastDispatch`，env `PS2X_RECOMP_FAST_DISPATCH`；不得新造并存开关）；开关关时行为与现状逐项等价；与反馈引擎 `LookupPromoted` 衔接（promoted 块优先命中，未命中走基线并 `RecordBlockFallback`）。
- 配 headless 断言：空表查找回退基线、插入后命中、开关关时不查表；给编译/运行命令。
- 注意：HEAD EeScheduler 非 recompiled 分派器，不要臆造不存在的切片基础设施；分派层落点以 HEAD 实际调用链为准，缺失部分明确标注接口边界。

### ② S3：`ps2_vu1_core` 成员与签名补全 + native 槽接入

- 按嵌入 `ps2_vu1_core.cpp`/`ps2_vu1.h`/`ps2_vu1_native_blocks.{h,cpp}` 补全缺成员：`m_nativeBlockCache`、bridge 相关、UndoLog（`Vu1QwordUndoLog`）、Stats 及对应函数签名。
- 接入 native 槽（`ps2_vu1_core.cpp:1682-1699` 区域）完整补丁：默认 0 开关 `PS2X_VU1_NATIVE`；命中 native 块走 bridge，未命中/编译失败/断言不过立即回退精确解释器；UndoLog  begin/rollback 口径对齐 HEAD；必须过 V00–V12b 位级断言（夹具口径以 round9 code_q2 为准，若嵌入件缺夹具则给断言清单）。
- 失败回退精确解释器的判定条件与粘性口径；不允许在 native 路径上保留未定义行为。

### ③ D9 present helper 集成

给 HEAD DX11 当前 Present 路径集成补丁：默认 0 开关（如 `PS2X_DX11_PRESENT_HELPER`）；接入 `gs_dx11_present_helper` 脚手架；开关关时走原 CPU-delegate 路径；明确当前 HEAD 无线性 RGBA 帧源这一事实，helper 一期只做能力封装/自检，不改变默认呈现。

### ④ 自检断言与验证命令

每项给断言（名称/判定/期望数字或等价条件）、编译命令、离线 smoke 命令；说明哪些可 headless 验证、哪些待真机复核。

## 嵌入源码（核对用，禁止照抄旧 ABI）

<<<FILE:ps2xRuntime/include/ps2_runtime.h>>>
<<<FILE:ps2xRuntime/include/runtime/ee_recomp_config.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_runtime.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ee_scheduler.h>>>
<<<FILE:ps2xRuntime/src/lib/Kernel/EeScheduler.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_vu1.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp>>>
<<<FILE:dx11_work/02_agx/round9/code_q6/ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.h>>>
<<<FILE:dx11_work/02_agx/round9/code_q6/ps2xRuntime/include/runtime/recomp_runtime_gate.h>>>

# 续问（round10 Q3，承接上一条截断回复）

上一条回复在第 3 点「**D9（DX…**」处截断（仅 557 tok，未给任何代码围栏）。请**从截断点继续**，先补完第 3 点 D9 裁决，然后按下列清单给完整可编译代码（完整文件 `=== FILE: ps2xRuntime/... ===` 围栏，函数级补丁给完整函数体；不省略 include/成员；围栏成对闭合）。不要重述已给的 S2/S3 裁决结论。

### ① S2 最小分派/查表层（完整补丁 + headless 断言）
- 新增文件/类：`EeFastDispatchTable`（直映 4096 槽、键 4 字节对齐 EE PC、代数失效 O(1)）；给出头文件与实现完整内容。
- 接入 HEAD 真实链路：`PS2Runtime::lookupFunction/hasFunction/replaceFunction/notifyEeCodeModified`、`dispatchGuestBranch`、`EeScheduler::run`；查询顺序 promoted artifact → 新分派表 → 现有稠密表；未命中/守卫拒绝回退基线并 `RecordBlockFallback`；SMC 代码页写/SYNCI 失效清槽挂接点按 HEAD 现有 `NotifyCodeInvalidated`/`markSmcDirty` 口径。
- 开关复用 `ee_recomp_config.h` 现有 `fastDispatch`（env `PS2X_RECOMP_FAST_DISPATCH`，默认 0），受 `RecompRuntimeGate::eeKillSwitch` 熔断；关时热路径不查表、与 HEAD 逐项等价；中断/异常态(EXL)/COP0/延迟槽守卫沿用现有判据。
- headless 断言：空表查找回退基线、插入后命中、开关关时不查表、失效清槽；给编译/运行命令。

### ② S3 `ps2_vu1_core` 成员与签名补全 + native 槽接入
- 按你上一条裁决的嵌套 Pimpl `NativeState`（定义在 `ps2_vu1_core.cpp`，避免与 `ps2_vu1.h` 循环 include）：补 `m_nativeBlockCache`、`m_microCodeGeneration`、`m_vuData`、`m_nativeInFlight(atomic<bool>)`、`m_undoLog(Vu1QwordUndoLog)`、`m_nativeStats(Vu1NativeRunStats)`、`m_nativeStickyDisabled`，以及 `ExecuteCompiledPairBridge`、`hasPendingFmacOrDivOrEfuPipeline`、`hasPendingXgkick` 签名。
- UndoLog 严格 HEAD 口径：`BeginRun(reserveEntries)` / `RollbackAndReturnFalse(vuMem16KB)`；禁止旧 `Reset()`/`Rollback(vuData,dataSize)`。
- 接入 `ps2_vu1_core.cpp:1682-1699` 区域 native 槽：默认 0 `PS2X_VU1_NATIVE`；守卫条件（无管线残余、无分支/XGKICK/停机位/标志读、无 4 拍读写冒险）；命中走 bridge，未命中/编译失败/断言不过立即回退精确解释器；`WriteVu1DataQwordWithUndo` 保证违例/强回放 16KB 数据区+寄存器+管线状态位级无损回滚。
- 必须过 V00–V12b 位级断言；`Vu1NativeRunStats` 哪些进 headless 断言、哪些仅遥测，写明；给编译/运行命令。

### ③ D9 present helper 集成
- 在 HEAD DX11 当前 Present 路径集成 `gs_dx11_present_helper.{h,cpp}` 脚手架；默认 0 开关（如 `PS2X_DX11_PRESENT_HELPER`，env/字段/默认值/读取落点齐全）；关时走原 CPU-delegate 路径；说明当前 HEAD 无线性 RGBA 帧源，helper 一期只做能力封装/自检，不改默认呈现。

### ④ 自检断言与验证命令
每项给断言名称/判定/期望条件、编译命令、离线 smoke 命令；标明可 headless 验证项与待真机复核项。

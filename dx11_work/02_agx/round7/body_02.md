# Q2 · 更强架构（round7 主线）：从逐指令模拟 PS2 硬件语义 → 真正 recomp 到原生执行

## 背景与现状（HEAD 工作树；源码原文贴入，行号以贴入文件为准）

承接 round6 未合入的三题（回执在 `dx11_work/02_agx/round6/live/reply_13.md`、`reply_11_11r.md`、`reply_12_12r.md`，代码在 `code_q13/`、`code_q11/`、`code_q12/`；可读参考但不要照抄，本轮要给整体可落地架构）。

### EE 侧现状落点（请对照这些真实代码给补丁）
- `ps2xRecomp/src/lib/function_emitter.cpp:203-206`：每翻译一条指令都向生成代码写 `ctx->pc = 0x<addr>u;`，再 emit 指令翻译；直落 helper 读写。
- `ps2xRuntime/src/lib/Kernel/EeScheduler.cpp:295-306`：函数级查表分派 `lookupFunction(context.pc)` → 周期检查点 `checkpointDue(kGuestDispatchCycles)` → `function(m_rdram, &context, &m_runtime)`。
- `ps2xRuntime/src/lib/ps2_runtime.cpp:1475-1533`：call/跳转中央调度：PC 回写、missing function 策略、目标函数直接 `targetFn(rdram, ctx, this)`、返回后对照 fallthroughPc。
- EE 上下文 `R5900Context`（前向声明于 `include/ps2_stubs.h`，实际结构由 recompiler 生成）：GPR、pc、HI/LO、COP0、FPU/累加器/标志位；当前经每条指令的 helper 读写。
- 翻译器族：`special_translator.cpp`、`mmi_translator.cpp`/`mmi_translation_helpers.cpp`、`fpu_translator.cpp`、`cop0_translator.cpp`、`control_flow_emitter.cpp`、`function_table_emitter.cpp`、`jump_table_switch_emitter.cpp`。

### VU 侧现状落点
- `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp:1701`：`while (m_cycle < budgetEnd && !m_stopRequested)` 逐对解释循环；`commitReadyPipelines()` → 解码对 → `calculatePairReadyCycle()` → 周期模拟/停顿 → 上/下校执行。管线队列（`m_flagPipeline/m_storePipeline/m_vfWritePipeline/...`）与 ready 表（`m_vfReady/m_viReady/m_accReady`）逐拍推进。
- `ps2_vu1_core.cpp:1682-1699`：native 槽位为空占位——`IsVu1NativeEntryEnabledOnce()` + `BuildVu1EntryGuardState` + `ShouldDeclineNativeEntry`，守卫未过必须留在精确解释器；当前即使守卫通过也落入解释器循环，未接 native 块、未用 UndoLog。
- `ps2_vu1_safety_guards.h`：入口守卫、结构校验（分支倒数第二对/延迟槽/E·D·T 位/CLIP+FCSET 同对/上下校读写冲突）、同 VF 碰撞写掩码、lane 推测守卫、`Vu1QwordUndoLog` 回滚、单写者并发探测、调试开关（默认关）。
- `include/runtime/ps2_vu1.h`：`VU1State`（vf/vi/acc/q/p/i/r/pc/mac/clip/status/cycles/ebit/branch*）与全套管线结构。
- `ps2_vu1_lower.cpp`/`ps2_vu1_upper.cpp`/`ps2_vu1_detail.h`：上/下校执行与字段抽取。

### 目标与硬约束
- 目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3-1333 UMA。
- 所有新路径默认关；保留现有精确解释器/手写 CPU 回退；不按游戏名/特定 VRAM 地址/特定图元/纹理尺寸特化。
- 正确性优先：FMAC sticky、红旗、CLIP、Q/P/I、vi 分支回绕、延迟槽、上下校碰撞、Xgkick 语义必须可逐比特对照回归。

## 要回答的问题（逐条先结论后完整可编译补丁）

### ① EE 侧：去 PC 回写 / 块内直跳 / 调度检查点 / 上下文瘦身（完整补丁与安全点）
对照 `function_emitter.cpp:203-206`、`EeScheduler.cpp:295-306`、`ps2_runtime.cpp:1475-1533`、EE 上下文：
- 去每指令 PC 回写：哪些指令必须回写 PC（异常/中断/mmio/分支目标/返回），哪些直线指令可由生成代码内部 PC 直接推进；给出 emitter 层改动（不再每指令吐 `ctx->pc=`）与对应分派/回退接口。
- 块内直跳：函数内分支/循环如何在生成代码间直接跳转（免去回到中央调度查表），同时保留周期检查点（backward edge / 切片预算）与中断/异常插入点；给出 `checkpointDue` 调用边界、安全点条件、违反条件时回退到现有分派路径。
- 上下文瘦身：把 guest GPR/CP0/FPU/累加器/标志位映射到原生结构的字段布局与读写口径；列出哪些状态必须在函数边界/分派点保存恢复，哪些可作为原生局部变量缓存；给结构草案（新 header 或现有 header 增补）与访问 helper。
- 安全点清单：中断挂起、异常地址、协处理器未实现、cop0 状态写、自修改代码、缺函数、回退到解释器各自的检查位置与回退动作。
- 开关：`PS2X_RECOMP_FAST_DISPATCH`、`PS2X_RECOMP_NATIVE_STATE`、`PS2X_RECOMP_CLOSED_LOOP`、`PS2X_RECOMP_SAFEPOINTS`、`PS2X_RECOMP_SLICE_CYCLES`（字段定义/env 名/默认值/读取落点），默认 0/未设；旧分派路径零改动。

### ② VU 侧：VU1 块级 native / 快速路径（O1/O2/O4 或更强）完整补丁
对照 `ps2_vu1_core.cpp:1682-1727`、`safety_guards.h`、`ps2_vu1.h`：
- 块级快速路径分层：O1（保留逐对精确管线，仅消冗余解码/读表/分支）、O2（无冲突、无停顿的直线对组批量发射）、O4（可静态判定依赖/延迟的基本块原生执行）；每层适用条件、降级触发、与现有守卫/UndoLog 的接线（`TryEnter → BeginRun → nativeBlock(..., &undoLog) → 失败 RollbackAndReturnFalse / 成功 Commit → Leave`）。
- 哪些 VU 指令/语义在 native 路径必须显式复现：FMAC sticky 与红旗、CLIP 位、Q/P/I、vi 写后读、分支延迟槽与 `ebit/dBit/tBit`、Xgkick、内存读写与 16KB 数据区；逐类给回归口径（状态快照、逐字段对照、回退计数）。
- 快速路径与周期模拟的衔接：native 块如何记账 cycle（预算/停顿/依赖等待），如何在块边界交还给现有 `commitReadyPipelines/advanceTo`；守卫拒绝、reserved 指令、冲突时如何完整回退到解释器循环。
- 开关：`PS2X_VU1_NATIVE`、`PS2X_VU1_NATIVE_TIER`（O1/O2/O4）、`PS2X_VU1_FORCE_FALLBACK_REPLAY`、`PS2X_VU1_UNDO_CHECK`（字段/env/默认/读取落点），默认 0/未设。

### ③ 更强路线：运行期原生码生成（JIT/IR 后端） vs AOT C++ 剥离语义模拟层——取舍与最小原型
- 两条路线对照：(a) 维持 AOT（源码级 C++ 发射/模板生成），但把运行期模拟/解释 helper 层逐步剥离；(b) 引入运行期原生码生成（IR 后端 / 原生代码缓存）。在 2C4T、无 JIT 热优化历史、要求可回退的前提下，各自的收益、复杂度、移植/维护风险、调试成本；给出推荐分阶段路线。
- 最小原型：先落哪一层（EE 直线快路径 或 VU1 O1），原型接口（状态/上下文/代码块/回退钩子），不引入游戏名/地址特化；给出可编译骨架代码。
- 决策依据：静态可判定性覆盖率、自修改/异常/中断比例、热路径函数占比、内存与代码缓存预算（在 12GB UMA 上的上限口径）。

### ④ 自检 harness 设计（供子代理3 补数值与调度回归）
给出可离线、无真机依赖的 harness 结构：
- 逐比特对照：guest 状态（GPR/CP0/FPU/acc/flags；VU vf/vi/acc/q/p/i/mac/clip/status）快照在块前/块后/回退点的采样与比对规则；容差口径（精确位 vs 浮点近似边界）。
- 调度/周期回归：切片预算、检查点触发次数、中断/异常插入点、回退与降级计数；超时保护与卡死检测。
- A/B 对照：同一 guest 镜像/样本序列，基线解释器 vs 快速路径双跑；差异分类（可接受近似 / 必须回退 bug）；模型/开关失效自动回退；随机种子可复现。
- 给出 harness 头文件/接口草案（新 `include/runtime/recomp_selfcheck.h` 或等价），与现有 `ps2x_runtime.cpp` 调用点的接线位置；不依赖真实主机或特定游戏。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 或 ps2xRecomp/ 路径> ===` 围栏；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧解释器/分派路径零改动。
- 禁止游戏名/特定地址/特定图元/纹理尺寸特化；保留 CPU/精确解释器回退与能力探测。

## 现状源码 FILE 块

<<<FILE:ps2xRecomp/src/lib/function_emitter.cpp>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_safety_guards.h>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_vu1.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_detail.h>>>

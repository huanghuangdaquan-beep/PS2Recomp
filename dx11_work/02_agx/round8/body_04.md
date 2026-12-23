# Q4 · Q2（recomp 架构）留档补丁分阶段合入方案

## 背景与现状（HEAD 工作树；round7 留档代码贴入作参考，不照抄）

round7 code_q2 给出 EE/VU 快路径与自检熔断补丁，但尚未合入主线。目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。所有阶段默认关，关时与现状逐项一致；保留精确解释器/CPU 回退；禁止游戏名/特定地址/图元/纹理尺寸特化。

留档补丁清单（见参考件 patches/q_01..q_08）：
- q_01 `function_emitter.cpp`：直线指令省略逐指令 PC 回写 / 安全点 / 闭合循环 / 切片周期（`PS2X_RECOMP_FAST_DISPATCH/SAFEPOINTS/CLOSED_LOOP/SLICE_CYCLES`）。
- q_02 `ps2_runtime.h`：`hasPendingRecompSafepoint/handleRecompSafepoint/eeSafepointControl` 成员增补。
- q_03 `ps2_runtime.cpp`：`handleRecompSafepoint` 实现（中断/异常/COP 不可用/COP0 写/SMC/缺函数/强制回退判定）。
- q_04 `EeScheduler.cpp`：闭合循环 burst 快路径（保留原查表分派作默认路径）。
- q_05 `ps2_vu1.h`：VU1 native 入口/编译块成员声明。
- q_06 `ps2_vu1_core.cpp:1682-1727`：native 入口占位接守卫/管线 pending/UndoLog。
- q_07 `ps2_vu1_core.cpp` 末尾：`compileNativeBlockAtPc` 实现与档位标记。
- q_08 `ps2_runtime.cpp`：自检熔断接入（tripped 抬 `kSafepointForceFallback`）。
- 完整文件：`ee_recomp_config.h`、`ee_native_state.h`、`recomp_fastpath_proto.h`、`recomp_selfcheck.h`、`ps2_vu1_native_blocks.{h,cpp}`。

## 要回答的问题（先结论后完整补丁/方案）

### ① 按“依赖最少的独立阶段”拆分 S1/S2/S3…
- 每阶段列出：改动文件与完整函数体补丁、单独默认 0 开关名（env + 字段 + 默认值 + 读取落点）、关时与现状逐项一致的保证、必须通过的自检断言、失败回退路径。
- 依赖顺序建议由 agx 复核：S1 地基（配置/安全点结构/自检熔断骨架，不改变执行路径）→ S2 EE 快分派（去 PC 回写 + 安全点 + 闭合循环）→ S3 VU1 块级 native（O1→O2/O4）；每阶段可独立编译、独立开关、独立回退，不强制连带下一阶段。
- 明确跨阶段接口：S2 依赖 S1 的哪些结构/枚举；S3 依赖 S2 的哪些守卫/状态；去掉某阶段时其余阶段是否可编译。

### ② 自检断言口径（VU 位级快照 / EE 调度对照）
- VU：vf/vi/acc/q/p/i/mac/clip/status/cycles 在块前/块后/回退点快照逐字段对照；FMAC sticky/红旗/CLIP 历史/延迟槽/ebit-dBit-tBit 回归；UndoLog 回滚闭环；守卫拒绝计数。
- EE：GPR/CP0/FPU/acc/flags 快照对照；切片预算/检查点触发次数/中断异常插入点/缺函数回退计数；调度双跑 A/B 差异分类。
- 离线 headless 脚手架所需最小 GS 桩接口、VU 微码测试集、EE 函数表对照断言；不依赖真机或特定游戏。

### ③ 熔断与回退口径
- 自检 tripped 如何抬安全点强制回退基线；回退冷却/锁死；开关关闭后旧路径零改动；设备丢失/SMC/代码自修改的失效路径。

### ④ 交付格式
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 或 ps2xRecomp/ 路径> ===` 围栏；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 不预设加速比；收益/风险分别标注。

## 现状源码与参考件 FILE 块

<<<FILE:dx11_work/02_agx/round7/code_q2/ps2xRuntime/include/runtime/ee_recomp_config.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/ps2xRuntime/include/runtime/ee_native_state.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/ps2xRuntime/include/runtime/recomp_fastpath_proto.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/ps2xRuntime/include/runtime/recomp_selfcheck.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/patches/q_01_函数级补丁_1_ps2xRecomp_src_lib_function_.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/patches/q_02_函数级补丁_2_ps2xRuntime_src_lib_ps2_runt.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/patches/q_03_函数级补丁_2_ps2xRuntime_src_lib_ps2_runt.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/patches/q_04_函数级补丁_2_ps2xRuntime_src_lib_ps2_runt.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/patches/q_05_函数级补丁_ps2xRuntime_include_runtime_ps.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/patches/q_06_函数级补丁_ps2xRuntime_include_runtime_ps.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/patches/q_07_函数级补丁_ps2xRuntime_include_runtime_ps.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q2/patches/q_08_自检_harness_接线落点补丁.cpp>>>

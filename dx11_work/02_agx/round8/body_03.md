# Q3 · Q3 反馈学习主线接线 + profiling 口径（运行期二进制/执行数据 → C++ 快路径）

## 背景与现状（HEAD 工作树；round7 留档代码贴入作参考，不照抄）

口径：纯 CPU 确定性统计 + 滞回状态机 + 后台单线程增量提升；**排除 LLM/神经网络/模型权重**。默认关，无模型/无数据/失败回退现状；只调性能开关，不改变像素/guest 语义结果。目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。

round7 已设计（`dx11_work/02_agx/round7/code_q3/`）：
- 配置头 `recomp_feedback_config.h`：动作枚举/白名单/基线状态 `HotSwitchableState`（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull/eeSliceBudget）。
- 引擎头 `recomp_feedback.h`：`HotBlockEntry`（64B/4096 槽 ≈256KiB，promoted 原子指针）、`RecompFeedbackEngine`（RecordFrameAndTick/RecordBlockHit/RecordBlockFallback/LookupPromoted/ApplyAction/RevertAction/SavePgoProfile/LoadPgoProfileAndSeed/Reset/NotifyCodeInvalidated）。
- 实现 `recomp_feedback.cpp`：热点表/后台 worker 线程闭环/LRU 淘汰/PGO 二进制（magic/version/codeImageHash64/CRC32）/自适应策略与退化回退。
- 自检 `tests/recomp_feedback_selfcheck.cpp`：合成 trace 四链路（热点发现/提升回退/白名单与重启项拒绝/PGO 落盘与损坏回退）。
- 四处接线补丁（仅片段，未接进主线）：EE 分派 `LookupPromoted`、EeScheduler `eeSliceBudget`、VU1 Hit/Fallback、Present 遥测 + 热切同步。

## 要回答的问题（先结论后完整可编译补丁）

### ① feedbackEngine_ 最小侵入挂接
- 确定引擎实例归属：`PS2Runtime`（EE/VU 侧）与 GS DX11 后端（Present 遥测/热切）各自持有一个，还是单一引擎由两侧引用；给出最小侵入方案（成员声明、构造/Reset/Shutdown/设备丢失路径、线程归属）。
- 默认关 no-op：开关关闭时热路径只做单次 bool 读，不启后台线程、不分配热点表、不写 PGO；与现状逐项一致。
- 给 `PS2Runtime`/后端头文件成员增量与 cpp 初始化/销毁完整函数体；引擎 `IsEnabled()` 的读取落点（env 名 + 字段定义 + 默认值）。

### ② 四处接线完整函数体（把 round7 片段补成可编译完整函数）
1. **EE 分派**：块分派查表/慢路径之前 `LookupPromoted`；命中走已提交特化快路径，守卫拒绝/失败 `RecordBlockFallback(GuardReject)` 落回基线；记录命中 `RecordBlockHit`；给完整分派函数体与快路径函数签名（`bool(*)(PS2Runtime*, uint32_t)`），说明块 hash/周期来源。
2. **EeScheduler 切片预算**：检查点从主线程安全点读 `CurrentHotState().eeSliceBudget`；关时用默认切片预算；热切失败回退。
3. **VU1 块**：微码块完成与守卫/UndoLog 回退分支记 Hit/Fallback；给完整上下文（vuBlockKey/vuBlockHash64/vuCycles 来源）。
4. **Present 遥测 + 热切同步**：帧完成后填 `FrameTelemetrySample`（frameIndex/timestampUs/frameTimeMs/prims/draws/uploadBytes/readbackBytes/fallbackCount/backendChoice）调 `RecordFrameAndTick`；帧边界安全同步白名单开关（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull）；compare 模式下 asyncPull 已由控制器禁用，不重复放宽。
- 每处接线标明落点（文件、函数、插入位置）；不省略 include/成员/注释；关开关时这些路径不产生额外调用。

### ③ 可测 profiling 方案（离线、无真机依赖）
- 用现有 smoke harness / 合成 trace 输出：收敛帧数（第 N 帧/秒内稳定收益或收敛曲线）、单帧采集+决策开销 µs（目标 <0.2ms/帧，给测量方法与上界）、后台线程占用（目标 ≤一核 10%）、缓存/产物体积（目标 ≤2MB）、决策切换频率上限与防抖。
- A/B 对照：同一镜像/合成 trace 基线 vs 自适应双跑；差异分类（可接受性能差异 / 必须回退 bug）；统计可复现（固定种子、固定输入、关闭随机扰动）。
- 给 profiling 采样接口/日志字段草案；离线 selfcheck 如何跑上述指标并判通过/失败。

### ④ L2 离线 PGO 导出格式与使用方式
- 复用 round7 PGO 二进制 schema（magic/version/codeImageHash64/CRC32/负载：热点块键、频次、周期、分支方向、覆盖块）；给落盘路径/env 名、损坏/缺失/哈希不符的回退口径。
- 编译期 PGO：在 `-O2`/`/O2` 下导出符号排序文件（MSVC `/ORDER:@` 或 LLD `--symbol-ordering-file`）；禁止 `-O1 PGO`；分支偏置供 `[[likely]]/[[unlikely]]`。
- 运行期 PGO：按历史热点预热 Candidate（仍过守卫/冷却/回退计数）；说明 PGO 数据如何被引擎 `LoadPgoProfileAndSeed` 读取与失效。

### ⑤ L3 按需重编（运行期生成/缓存特化 C++ 快路径或等价原生块）
- 设计（可 P2 但需完整方案）：热点块何时触发按需提升、产物形态（AOT 模板特化 / 原生块描述符 + 执行桩）、缓存键与失效（代码自修改/镜像变化/设置变更）、容量与 LRU、后台线程生成与主线程安全点提交、失败/守卫拒绝回退。
- 与 Q2 recomp 架构主线（EE 快路径、VU1 O1/O2/O4）的衔接：复用其守卫/UndoLog/上下文瘦身，不重复造语义层；在 2C4T/12GB UMA 上的内存与代码缓存预算口径。
- 明确哪些必须重启不得热切；给最小原型接口草案（不接游戏名/地址特化）。

### ⑥ 交付格式
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点，给完整函数体/完整替换片段，不省略 include/成员/常量/注释。
- 新配置项给字段定义、env 名、默认值、读取落点；新路径默认关，旧路径零改动；保留 CPU/现状回退与能力探测。

## 现状源码与参考件 FILE 块

<<<FILE:dx11_work/02_agx/round7/code_q3/ps2xRuntime/include/runtime/recomp_feedback_config.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q3/ps2xRuntime/include/runtime/recomp_feedback.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q3/ps2xRuntime/src/lib/recomp_feedback.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q3/ps2xRuntime/tests/recomp_feedback_selfcheck.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q3/patches/q_01_5_函数级接线补丁_主线零侵入_默认关闭零开销.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q3/patches/q_02_5_函数级接线补丁_主线零侵入_默认关闭零开销.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q3/patches/q_03_5_函数级接线补丁_主线零侵入_默认关闭零开销.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q3/patches/q_04_5_函数级接线补丁_主线零侵入_默认关闭零开销.cpp>>>

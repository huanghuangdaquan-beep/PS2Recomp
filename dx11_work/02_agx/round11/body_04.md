# Round11 Q4 · 反馈引擎 `RecordFrameAndTick` max 尖峰 21.6ms：扫描/增量化审查与隔离复测

## 实测现象（长 trace 36000 帧）

- top10 单帧耗时全部落在 **tick 开销**（`RecordFrameAndTick` 内时间），没有 committed 或退化注入帧。
- 聚合：avg **5.85µs**、p95 **4.70µs**（注意 avg 高于 p95，说明存在少量长尾）；max **21.6ms**。
- 目标机 i3-4170 2C4T，HD4400/UMA，需区分：**引擎自身算法开销**、锁竞争/线程抢占/调度抖动、Windows 计时与电源/热节流、GPU Present 阻塞被错误计入帧 tick。

## 必须回答（先结论，再补丁/复测方案）

1. 逐行审查 `recomp_feedback.cpp:269-358`（`RecordFrameAndTick`/tick 主路径）及 `evaluateHotCandidates`、`applyAgingDecay`、`evaluateAdaptivePolicy`（以实际函数/行为准）：
   - 是否存在每帧全表 O(n) 扫描、map/vector 排序/拷贝、`std::function`/堆分配、锁内执行 I/O 或 GPU 同步、日志格式化、定时器/睡眠、容器扩容与 rehash；
   - 老化/衰减/候选评估是否可改为增量（时间戳惰性衰减、最小堆/桶/有序统计、脏标记、批量/异步/双缓冲），给复杂度与最坏耗时对比，不预设加速倍数；
   - 若 21.6ms 更像 OS 抢占/中断/同步等待，给**可证伪的隔离测量**（线程亲和、独立高优先级测试线程、`QueryThreadCycleTime`/`QPC`、排除 GPU/音频/磁盘、CPU 频率与温度、多轮统计、perf/ETW 或最小内嵌探针），不要仅凭 avg/p95 就声称算法问题。
2. 给可直接落盘的**最小增量改造**（默认 0 或严格修复开关；env 名/字段/默认值/读取落点齐全）：
   - 热路径只做 O(1) 计数与时间戳更新；重评估/老化/提交移到低优先级或可跳过的批处理，并保留正确性（epoch、收敛、promotion/demotion/rollback、反馈开关默认关）；
   - 明确哪些状态必须在锁内、哪些可无锁/单写者；不得引入数据竞争或改变双跑哈希语义；
   - 若判断当前算法已经是增量、长尾来自外部，给“不改算法”的证据与必要的计时边界修复（例如把 GPU 等待/ Present 从 feedback tick 中分离）。
3. 隔离复测与验收口径：
   - 固定帧数（≥36000）、固定注入/不注入两套、多轮（建议 ≥5 轮）、同机器同电源策略；报告 min/avg/p50/p95/p99/max、max 出现帧号与当时状态、worker CPU、缓存字节、收敛帧、双跑哈希；
   - 建议阈值（需说明依据，非承诺）：默认关闭时零行为变化；开启后 p99 与 max 不出现异常长尾，例如 max 远低于 1 帧预算且无新增分配/锁等待；若无法在本机证明，标待真机/ETW 复核。
4. 自检/单元测试：对老化、epoch 失效、promotion 提交、退化回退、并发 tick 的确定性测试；给编译运行命令。

## 前情

round10 Q5 已给 ≥36000 帧长 trace smoke、真机只读 trace 接口与默认全关裁决；本轮新数据说明 avg 5.85µs/p95 4.70µs 与 21.6ms 长尾需要单独归因。可复用 `recomp_feedback_long_trace.cpp` 增加 per-frame 阶段埋点（只在开关开启时采集，默认零开销）。

## 子代理1 审计补充（最新）

- `tickUs` 计时窗口内还包含约 **16 次 `Lookup`/`RecordHit`**；因此排查时不要只看 `evaluateHotCandidates`/老化函数，应把这 16 次查询与命中记录的哈希/锁/容器访问一起分段计时。
- 21.6ms 尖峰**不对应 60/300 帧的收敛边界**，不能用“周期性重评估/提交”单一解释；需在同一帧内区分：反馈引擎 CPU、EE/VU 模拟、GPU/Present 等待、OS 调度与线程抢占。
- 当前真实 Runtime 很可能以 **`builder=nullptr` 初始化、后台 worker 不启动**；因此“worker 0%/异步提交”的结论不能直接外推到真机。复测需显式记录 worker 是否启动、实际线程数、线程亲和性、CPU 时间（线程级 `GetThreadTimes`/`QueryThreadCycleTime`）与墙钟 QPC，并增加绑核/关 worker 的对照。
- 若增量改造会改变 tick 内锁范围或触发后台构建，必须保证默认关时无额外线程/分配；开启时给出可关闭的异步/批处理边界。

## 嵌入源码

<<<FILE:ps2xRuntime/src/lib/recomp_feedback.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/recomp_feedback.h>>>
<<<FILE:ps2xRuntime/include/runtime/recomp_feedback_config.h>>>
<<<FILE:dx11_work/02_agx/round10/code_q5/ps2xRuntime/tests/recomp_feedback_long_trace.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q5/ps2xRuntime/include/runtime/recomp_feedback_trace.h>>>
<<<FILE:dx11_work/02_agx/round10/code_q5/ps2xRuntime/src/lib/recomp_feedback_trace.cpp>>>

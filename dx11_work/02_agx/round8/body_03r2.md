# Q3 二次续问（承接 c_20961a09907ece58）：补完 cpp 剩余方法 + 四处接线 + profiling/PGO/L3

上一轮 `recomp_feedback.h` 已完整，`recomp_feedback.cpp` 在 `ApplyAction`/`isAction` 处截断；后续四处接线、profiling、L2 PGO、L3 设计尚未交付。请继续，**避免重复已给的头文件与配置段**，新代码用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏或函数级补丁，给完整函数体/完整替换片段，不省略 include/成员/注释。

1. **补完 `recomp_feedback.cpp` 剩余方法**：`ApplyAction/TryApplyHotSwitch/RevertAction`、`RecordFrameAndTick/LastWindowAggregate`、`RecordBlockHit/RecordBlockFallback/LookupPromoted`、`enqueuePromotionRequest/workerThreadMain/CommitReadyPromotionsOnMainThread`、`evictLruPromotedIfNeeded`、`SavePgoProfile/LoadPgoProfileAndSeed`、`CaptureProfilingSnapshot`、`Reset/NotifyCodeInvalidated`。默认关懒分配；线程安全点交接；LRU 字节淘汰；退化回退。
2. **四处接线完整函数体**（标明落点文件/函数/插入位置）：EE 分派 LookupPromoted 命中/回退；EeScheduler 切片预算；VU1 Hit/Fallback；Present 遥测 + 白名单热切同步。关开关时零额外调用/分配。
3. **PS2Runtime 成员挂接**：`feedbackEngine_` 值成员声明、Initialize/Reset/Shutdown/设备丢失；GS 后端观察指针 `AttachFeedbackEngine` 摘除顺序；env 读取落点。
4. **离线 profiling**：`ProfilingSnapshot` 字段采集口径（收敛帧数、单帧采集+决策 µs、后台线程单核占用 ≤10%、产物 ≤2MB、切换频率）；合成 trace/smoke 断言判据；A/B 可复现口径。
5. **L2 PGO**：二进制头 48B（magic/version/codeImageHash64/CRC32）与负载；落盘/读取/失效回退；符号排序文件导出（MSVC `/ORDER:@` / LLD `--symbol-ordering-file`）与分支偏置；运行期预热 Candidate。
6. **L3 按需重编设计**：触发提升条件、产物形态（AOT 模板特化/原生块描述符+执行桩）、缓存键与失效、LRU 容量、后台生成与主线程安全点提交、失败回退；与 EE/VU1 守卫/UndoLog 衔接；2C4T/12GB UMA 预算；必须重启不得热切清单；最小原型接口草案。
7. 已实现部分标注「已实现，无需改动」；末尾给完整开关/env 清单（名称、默认值、读取落点、回退动作）。

约束：纯 CPU 确定性统计，排除 LLM/神经网络；默认关、失败回退现状；只调性能开关不改像素/语义；目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。

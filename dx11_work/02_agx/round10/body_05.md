# Q5 · 反馈引擎更长/真实 trace 复核与默认开判定

## 现状（round9 实测，见嵌入 feedback.txt）

profiling smoke 本机：3600 帧 / 收敛 300 / avg 3.31µs / p95 4.30µs / max 120.70µs / worker 0% / cache 49152B；promoted=12；双跑哈希一致 `0x0ED5AC82BA236A75`。真机游戏 trace 待复核。

## 交付要求（先结论后完整代码；默认关；只读采集；开销上限明确）

### ① 扩展 profiling smoke 完整代码

基于 round9 `recomp_feedback_profiling.cpp` 给完整可编译版（`=== FILE: ps2xRuntime/tests/recomp_feedback_long_trace.cpp ===` 或 smoke 落位路径，按 HEAD 测试目录惯例）：
- 帧数 ≥36000；多窗口/多渲染目标；动作切换与退化注入（热点块失效、重新 promoted、回退计数）；真实感热点分布（少数热块占多数执行，冷块低命中）；多 per-game key 隔离。
- 断言指标与判定：收敛帧数上限；avg/p95/max 单帧开销上限；worker CPU% 上限；cache 字节上限；双跑确定性（哈希一致）；promoted/fallback 计数合理性。给出阈值依据（i3-4170/HD4400/12GB UMA 口径），不预设加速比。
- 退化注入后能否重新收敛、失效块是否被正确淘汰；断言失败时输出可诊断字段。

### ② 真实游戏 trace 采集接口

- 只读采集、默认关、开销上限（单帧/累计 CPU 与内存上限，超限自动降级停止）；采集哪些字段（块地址/命中/回退/帧开销/缓存占用），不落敏感信息。
- 接口接入点（现有 Present 帧遥测、EE/VU1 钩子口径）；导出格式与开关；真机复核步骤与对照基线。

### ③ 默认开条件判定

- 基于长 trace 与真机 trace 结果，逐项判断反馈引擎哪些部分具备默认开条件、哪些仍默认 0；给保守开关建议（分级：纯遥测/记录、promoted 命中、回退熔断），默认行为与 round9 保守口径一致。
- 说明尚缺的真机复核项与复核通过前的禁止动作。

## 嵌入源码（核对用，禁止照抄旧 ABI）

<<<FILE:dx11_work/02_agx/round9/code_q3/smoke/recomp_feedback_profiling.cpp>>>
<<<FILE:dx11_work/03_impl/round9_profiling_feedback.txt>>>
<<<FILE:ps2xRuntime/include/runtime/recomp_feedback.h>>>
<<<FILE:ps2xRuntime/src/lib/recomp_feedback.cpp>>>

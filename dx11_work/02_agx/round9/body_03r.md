# Q3 续跑（截断续写，closed=False）

上一条回复在「接线 3：VU1 块 hit/fallback 计数」函数中段截断（围栏 17 奇数、正文停在「区分 ①快路径命中 ②…」）。请从断点继续，**不要重发已给的①成员挂接、接线 1 EE 分派、接线 2 EeScheduler 检查点**。

## 续写顺序

1. **补完接线 3（VU1）**：把截断的 VU1 块入口函数写完——三类计数落点（快路径命中 `RecordBlockHit` / 守卫拒绝 `RecordBlockFallback` / 回退精确解释器），代码代次刷新（`NotifyCodeInvalidated`）对接现有管线状态；完整函数体，围栏闭合。
2. **接线 4：Present 帧遥测采样 + 白名单热切**（`gs_dx11_backend.cpp`）：帧边界 `FlushPending`/`PullGpu` 后 `RecordFrameAndTick`；`mtx_` 保护下白名单项（sameStateBatching / batchMaxPrims / regionPresentPull / asyncPull / eeSliceBudget 等）热切同步回 `config_` 与 `EeScheduler`；互斥约束（compare 模式强制 asyncPull=false；V2 batcher 子开关依赖主开关）；必须重启项由决策层直接拒绝。给完整函数级补丁。
3. **③ profiling 合成 trace smoke**：用 `=== FILE: dx11_work/03_impl/smoke/recomp_feedback_profiling.cpp ===` 给完整可编译文件——合成帧序列/合成热点块 trace（不接真实游戏）；指标：热点收敛帧数、每帧采集+决策 µs、后台线程占用 %、缓存字节数、切换次数/窗口；固定合成 trace 双跑快照哈希一致；无窗口/音频可运行；打印 PASS/FAIL 与 hash；给编译 bat 是否需改动的说明。
4. **④ L2/L3 设计（P2）**：L2 离线 PGO 导出格式（magic/version/codeImageHash64/CRC32、符号排序文件、损坏丢弃回基线）；L3 按需重编口径（默认零 JIT、可选 `PS2X_FEEDBACK_L3_NATIVE=0`、守卫与回退）。可给完整设计，不强制代码。

## 口径复述

- 二进制/运行期数据 → C++ 反馈学习，**明确排除 LLM/神经网络/模型权重**。
- 总闸关闭时热路径仅单次 bool 分支：零 QPC、零原子 RMW、零堆分配；无数据/校验失败/指标恶化自动回退基线。
- 目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；不预设加速比；禁止游戏名/特定 VRAM 地址/图元/纹理尺寸特化。

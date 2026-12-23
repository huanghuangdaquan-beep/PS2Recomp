# Q3 · 反馈引擎 4 处主线接线（对齐当前树）+ profiling 合成 trace smoke

## 背景与约束

口径：**二进制/运行期数据 → C++ 反馈学习**，明确排除 LLM/神经网络/模型权重。目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；新路径默认 0 开关，关闭时热路径仅单次 bool 分支、零 QPC/零原子 RMW/零堆分配；无数据/校验失败/指标恶化自动回退基线，保留 CPU/手写回退。禁止游戏名/特定 VRAM 地址/图元/纹理尺寸特化。

参考件（可读，不要修改）：round8 `dx11_work/02_agx/round8/code_q3/`（`recomp_feedback.h/.cpp`、`recomp_l3_specializer.h`、patches q_02..q_09：EE 分派、EeScheduler 切片、VU1 Hit/Fallback、Present 遥测热切）。本轮要求把这些接线按 HEAD 当前树精确落位，而不是照搬旧补丁。

## 要交付的内容

### ① `feedbackEngine_` 成员挂接方式

- 说明 `feedbackEngine_` 是放在 `PS2Runtime`（`src/lib/ps2_runtime.cpp`/对应头）还是 GS 后端；若不需要指针成员（例如引擎以静态/线程局部单例存在），明确给出等价最小侵入方案。
- 给：成员/单例定义、初始化落点（总闸关闭即 no-op）、关闭/销毁顺序（先停后台线程、再释放缓存）、配置项读取落点（env 名 + 字段 + 默认值）。
- 头文件 include 前向声明顺序；不得在热路径构造/析构引擎。

### ② 4 处接线完整函数级补丁（完整函数体，不省略）

1. **EE 块分派前**：查 `LookupPromoted` 命中→走快路径；未命中/回退→`RecordBlockFallback`；守卫不满足时回退基线路径。给分派函数完整补丁与失败回退边界。
2. **EeScheduler 检查点**：检查点读取 `eeSliceBudget`；预算耗尽/中断/异常/COP0 变更/SMC 脏标记时立即退出交还调度器；核对 `EeScheduler.cpp` 现有安全点与闭合循环口径。
3. **VU1 块 hit/fallback 计数**：VU1 块命中快路径、守卫拒绝、回退精确解释器三类计数落点；与 `ps2_vu1_core.cpp` 现有管线状态对接。
4. **Present 帧遥测采样 + 白名单热切同步**：帧边界采样（热点表/自适应参数/回退计数），后台线程异步评估；白名单项（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull/eeSliceBudget 等）热切同步到前端；互斥约束（compare 模式强制同步 asyncPull、V2 batcher 子开关依赖主开关）；必须重启项决策层直接拒绝。

### ③ profiling 实测方案 + 可编译合成 trace smoke

给 `=== FILE: dx11_work/03_impl/smoke/recomp_feedback_profiling.cpp ===`（或明确 patch 落点）：
- 输入合成帧序列（合成热点块/合成 trace，不接真实游戏）；
- 输出指标：热点收敛帧数（连续窗口热点集合变化率 <5% 且无切换）、每帧采集+决策耗时 µs、后台线程占用 %、缓存字节数、切换次数/窗口；
- 静态目标（待实测回填）：采集+决策 <200µs/帧；后台线程空闲 0% CPU；产物缓存 ≤2MiB；切换 ≤6 次/3600 帧；
- 离线可复现：固定合成 trace 双跑快照哈希一致；无窗口/音频可运行；打印 PASS/FAIL 与最终 hash；给编译 bat 是否需要改动的说明。

### ④ 附加设计（P2，可给完整设计不强制代码）

- L2 离线 PGO 导出格式/喂法（二进制头 magic/version/codeImageHash64/CRC32；符号排序文件；损坏/不符丢弃回基线）；
- L3 按需重编：运行期生成/缓存特化 C++ 快路径或等价原生块；默认零 JIT，可选 `PS2X_FEEDBACK_L3_NATIVE=0`；守卫与回退口径。

## 嵌入源码（核对用，禁止照抄）

<<<FILE:ps2xRuntime/include/runtime/recomp_feedback.h>>>
<<<FILE:ps2xRuntime/include/runtime/recomp_feedback_config.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_runtime.cpp>>>
<<<FILE:ps2xRuntime/src/lib/Kernel/EeScheduler.cpp>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>

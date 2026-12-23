# round8 方向复核与静态审计报告（子代理1，只读源码 + 增量写报告）

- 基线：项目根 `C:\Users\nb\Desktop\ps2recomp`，分支 `feat/dx11-gs-backend`，HEAD `0681ef2`；round6/round7 留下的未提交改动（全默认关开关）沿用，不覆盖、不删除。
- 目标机：本机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。
- 纪律：结论带 file:line 或日志行号；未实跑一律标「待实测」；禁止游戏名/特定地址特化；所有新路径默认关开关 + CPU 回退贯穿。
- 本报告配套：`round8_coverage_check.md`（覆盖表）、`round8_agx_questions.md`（给子代理2 的优先级 Q 列表）。
- 复用事实来源：`dx11_work/03_impl/round7_impl_report.md`、`dx11_work/02_agx/round7/round7_summary.md`、round7 各自检日志。

> 口径说明：round8 第 3 项（反馈/学习）指的是**游戏运行时二进制/执行数据 + C++ 层面的学习**（热点计数、边频次、调用图、帧时间分布等），据此自适应改进 C++ 侧重编译产物与运行时路径；**不使用任何神经网络 / LLM**。

---

## 第 1 项（P0）：headless PS2Runtime / VU 自检脚手架

### 1.1 现状盘点（已核对证据）

**GS 抽象基类（`ps2xRuntime/include/runtime/gs/`）**

- `gs_backend.h:8` `class GSRasterBackend`，纯虚方法 14 个，headless 桩必须全部实现：
  - `Initialize(uint8_t*, uint32_t)` `:13`；`Reset()` `:14`；`Submit(const GSPrimitiveBatch&)` `:16`；`LoadClut(const GSTex0Reg&, const GSTexClutReg&)` `:17`；
  - `BeginTransfer(const GSTransferCommand&)` `:19`；`UploadImage(const uint8_t*, uint32_t)` `:20`；`Flush()` `:22`；`TextureFlush()` `:23`；`Sync(GSSyncReason)` `:24`；`Present(const GSPresentationRequest&)` `:25`；
  - `ClearFramebuffer(const GSContext&, uint32_t)` `:27`；`ConsumeLocalToHostBytes(uint8_t*, uint32_t)` `:28`；
  - `ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y)` `:30`；`WriteVram(...)` `:31`；`SnapshotVram(std::vector<uint8_t>&)` `:32`；`GetTransferSnapshot()` `:33`。
- `gs_frontend.h:99` `class GS`：`GS()` `:102`（默认构造可脱离窗口/音频）；`init(uint8_t*, uint32_t, GSRegisters*)` `:105`（**脚手架不调用**）；`setRasterBackend(std::unique_ptr<GSRasterBackend>)` `:107`；成员 `m_backend` `:244`。

**PS2Runtime 构造 / initialize 依赖**

- `ps2_runtime.h:285-286` `PS2Runtime()` / `~PS2Runtime()`；`:288` `bool initialize(const char* title = "PS2 Game")`。
- 关键成员（值持有，构造时即存在，无需 initialize）：`m_memory` `:494`（`PS2Memory`）；`m_vu0` `:503`、`m_vu1` `:504`（`VU1Interpreter`，构造时绑定 Unit）；`m_gs`（`gs()` 访问器 `:445`）；`m_gifArbiter` `:447`；`m_audioBackend` `:454`；`m_padBackend` `:456`；`m_romDevice` `:458`；`m_vfs` `:460`。
- 函数表接口：`replaceFunction(uint32_t, RecompiledFunction)` `:337`；`registerFunction` `:339`；`lookupFunction(uint32_t)` `:340`；`hasFunction(uint32_t) const` `:341`；`dispatchGuestBranch(uint8_t*, R5900Context*, uint32_t target, uint32_t source, uint32_t fallthrough, GuestBranchKind, const char*)` `:342-348`；`RecompiledFunction = void (*)(uint8_t*, R5900Context*, PS2Runtime*)` `:311`。
- `PS2Memory::isCodeAddress(uint32_t)` `ps2_memory.h:365`：lookupFunction 命中/分派前用于判定地址是否在代码段；headless EE 夹具应在受控 rdram 布局上调用，避免越界判真。

**VU1Interpreter::execute 签名与所需 GS 接口**

- `ps2_vu1.h:51-55`：
  ```
  void execute(uint8_t *vuCode, uint32_t codeSize,
               uint8_t *vuData, uint32_t dataSize,
               GS &gs, PS2Memory *memory = nullptr,
               uint32_t startPC = 0, uint32_t top = 0, uint32_t itop = 0,
               uint32_t maxCycles = 65536);
  ```
- `resume(...)` `:57-60` 同构；内部 `run(...)` `:243-245`；成员 `GS *m_activeGs` `:237`。
- GS 仅在 XGKICK / 越界写回等路径被回调；纯算术/标志位夹具可不触发 GS 提交，因此 `GS gs;` 默认构造即可传引用（现状 `vu_headless_selfcheck.cpp:101` 已这么做）。

**现有 smoke 构建方式（`dx11_work/03_impl/smoke/`）**

- 独立 cl.exe 命令行编译，链接 `dx11_work/baseline_build/ps2xRuntime/Release/ps2_runtime.lib`；无 vcxproj/cmake 参与。
- 已有：`vu_headless_selfcheck.cpp`（+ `compile_vu_headless.bat`）、`ee_table_selfcheck.cpp`（+ `compile_ee_table.bat`）、`vu1_guards_selfcheck.cpp`（+ `compile_vu1.bat`）；GL/DX11 对照、pages、feedback 自检同目录。
- 已有自检覆盖：VU 全零微码双跑快照哈希一致、周期有界、PC 不越界、Q 复位 1.0（`vu_headless_selfcheck.cpp:103-118`）；EE 函数表未命中/缺失桩/三类分支策略回写（`ee_table_selfcheck.cpp:41-75`）。

### 1.2 缺口（本轮需固化/补齐）

| # | 缺口 | 证据 | 建议改动面 | 验收口径 |
|---|---|---|---|---|
| 1-1 | 缺一个可复用的最小 GS 桩：实现 14 个纯虚，默认无动作，`ReadVram/WriteVram/SnapshotVram` 走 host vram 直通，`Submit/LoadClut/BeginTransfer/UploadImage/Flush/TextureFlush/Sync/Present/ClearFramebuffer/ConsumeLocalToHostBytes/GetTransferSnapshot` 记计数或返回空 | `gs_backend.h:13-33` | 新增 `gs_headless_stub.{h,cpp}`（smoke 目录，不进产品库）；桩内可挂 `GSDebugHistory` 只读快照 | 桩可被 `GS::setRasterBackend` 接收；不调 `GS::init`；VU/EE 夹具跑通不崩溃 |
| 1-2 | VU 位级快照夹具仅有全零程序；缺 FMAC 累加、sticky/红旗、CLIP 24-bit、延迟槽、Q/P/I、VI 分支回绕、上下校同 VF 碰撞、XGKICK 边界的确定性夹具与逐 lane 期望值 | `vu_headless_selfcheck.cpp:12-13` 自陈待补；守卫谓词级不变量已在 `vu1_guards_selfcheck.cpp` | 在桩之上加夹具表：每条微码 + 初始 vf/vi/acc/q/p + 期望快照；快照哈希外补逐字段比对（VF 4 lane、VI 16、mac/clip/status、cycles、top/itop） | 每条夹具双跑哈希一致；期望值断言 PASS；保留指令/越界必须安全退出且不超 `maxCycles` |
| 1-3 | EE 函数表/调度对照缺：表内地址 `replaceFunction` 成功后 `lookupFunction` 可取回、回调拿得到 `PS2Runtime*`、rdram 指针贯通；缺 SMC 脏标记/中断路径在 headless 下的拒绝语义（配合第 2 项 q_02/q_03 安全点前置） | `ee_table_selfcheck.cpp:41-75` 仅覆盖未命中策略 | 补表内注册-回读-回调用例；为安全点/闭合循环路径准备可注入中断/异常的最小钩子 | 注册/回读一致；回调上下文非空；策略回读一致（现状 `:73` 已覆盖） |
| 1-4 | 缺 headless 构造路径说明文档：`PS2Runtime rt;` 不调 `initialize()` 的可用面/不可用面边界（音频/IO/ROM/VFS/IOP/调度线程），避免后续夹具误触窗口或子系统 | `ps2_runtime.h:288` `initialize`；成员 `:454-460` | 在 smoke 目录加 `HEADLESS_SCOPE.md`，列可直接调用的方法与必须 initialize 的方法 | 文档与头文件签名逐条对应，引用行号 |

### 1.3 风险 / 红线

- 不得为跑通夹具去调用 `PS2Runtime::initialize` 里的窗口/音频/文件子系统；headless 路径必须可在无显示环境退出。
- VU 夹具期望值必须来自解释器自身两份复跑（确定性）+ 公开指令语义；禁止把特定游戏微码固化为期望值。
- 桩对 `Submit` 不得静默吞掉本该回退 CPU 的图元；计数可在自检里断言，运行时不影响路径选择。

### 1.4 默认关开关 / 依赖 / agx 问题

- 开关：本轮脚手架本身不新增运行时开关；夹具编译产物独立于 Release 库。
- 依赖：第 2 项 q_02/q_03（调度安全点）与 q_05–q_07（VU native 槽）必须等 1-2/1-3 夹具落地后再合入。
- 给 agx：见 `round8_agx_questions.md` Q1-1 ~ Q1-4。

---

## 第 2 项（P0）：Q2 留档补丁分阶段合入（`code_q2/patches/q_01..q_08`）

### 2.1 逐条落点、前置自检、红线风险（按建议合入顺序）

| 阶段 | 补丁 | 落点（补丁自述） | 前置自检 | 红线风险 | 建议开关（默认 0） |
|---|---|---|---|---|---|
| S1 | `q_01` | `ps2xRecomp/src/lib/function_emitter.cpp` 替换 14-235 行：去逐指令 PC 回写、安全点发射、闭合循环、切片周期 | recomp 工具链离线构建通过；不编 baseline 运行时 | 触碰重编译代码生成；PC 回写缺失会导致调度/异常/分支返回错误；`emitSafepoints`/`closedLoop` 必须独立可关 | `PS2X_RECOMP_FAST_DISPATCH`、`PS2X_RECOMP_SAFEPOINTS`、`PS2X_RECOMP_CLOSED_LOOP`、`PS2X_RECOMP_SLICE_CYCLES`（补丁头 :5-8） |
| S2 | `q_02` | `ps2_runtime.h` 增补：`hasPendingRecompSafepoint()`、`handleRecompSafepoint(...)`、`eeSafepointControl()` 等公共接口；引用 `ee_native_state.h`/`ee_recomp_config.h` | 第 1 项 EE 函数表/调度对照夹具 PASS；`ee_native_state.h`/`ee_recomp_config.h` 已在库（round7 已落地） | 中断/异常/COP0 变更/SMC 脏标记/强制回退必须立刻退出交还调度器（`q_03` 实现注释）；安全点误判会丢中断或跑飞 | `PS2X_RECOMP_SAFEPOINTS` |
| S3 | `q_03` | `ps2_runtime.cpp` 中央调度 1475-1533 后新增 `handleRecompSafepoint` 实现：读 pendingFlags，紧急事件立即 return 交调度 | S2 接口编译通过；EE headless 夹具可注入中断/异常 | 同上；`accumulatedCycles` 口径与调度器切片必须对齐；禁止在指令中间插安全点 | `PS2X_RECOMP_SAFEPOINTS`、`PS2X_RECOMP_CLOSED_LOOP` |
| S4 | `q_04` | `Kernel/EeScheduler.cpp` 围绕 295-306 增补闭合循环快路径：连续最多 8 次相邻/尾调用，直到周期检查点/缺函数/安全点；原逻辑保留为默认路径 | S3 落地；调度器切片周期自检 | 闭合循环绕过表头开销，缺函数/安全点/中断处理不当会长期不交还；burst 上限与周期检查点必须硬约束 | `PS2X_RECOMP_CLOSED_LOOP`、`PS2X_RECOMP_SLICE_CYCLES` |
| S5 | `q_05` | `ps2_vu1.h` private 尾部增补：`tryExecuteNativeBlock(...)`、`compileNativeBlockAtPc(...)` 等 native 快路径状态与签名 | 第 1 项 VU 位级快照夹具 PASS | 仅 VU1 激活；入口守卫必须覆盖活跃管线/XGKICK/分支/E-bit/停机标志/延迟槽（`q_06` 守卫状态） | `PS2X_VU1_NATIVE` |
| S6 | `q_06` | `ps2_vu1_core.cpp` 替换 1682-1727 native 入口占位：构建 `Vu1EntryGuardState`，守卫拒绝留在精确解释器；失败计数 `m_nativeStats.entryAttempts` | S5 编译通过；VU 逐 lane 对照夹具 | FMAC sticky/红旗/CLIP/延迟槽/上下校碰撞/vi 回绕/XGKICK 任一漏守即位级错误；必须可回退到解释器 | `PS2X_VU1_NATIVE` |
| S7 | `q_07` | `ps2_vu1_core.cpp` 文件末尾 namespace 外新增 `compileNativeBlockAtPc` 等成员实现：块描述、`codeGeneration`、编译层级 `Vu1CompiledBlock` | S6 守卫路径跑通；`ps2_vu1_native_blocks.{h,cpp}` 已在库（round7 落地，CMake VU 源表已含） | 编译产物必须绑定代码代际（SMC/自修改失效）；层级提升需可降级 | `PS2X_VU1_NATIVE` |
| S8 | `q_08` | `ps2_runtime.cpp` `initialize` 末尾接入离线自检熔断：`SelfCheckKillSwitch` 熔断后抬升安全点强制回退 | q_02 `m_eeSafepoint` 就位；`recomp_selfcheck.h` 已在库 | 熔断只允许回退基线，不得改变正常运行行为；自检配置默认关 | 复用 `recomp_selfcheck` 配置（默认 enabled=false） |

### 2.2 当前 HEAD + round6/7 源码核对结论

- round7 已落地独立头/TU（未触碰解释器循环与调度主路径）：`ee_recomp_config.h`、`ee_native_state.h`、`recomp_fastpath_proto.h`、`recomp_selfcheck.h`、`vu/ps2_vu1_native_blocks.{h,cpp}`（证据：`round7_impl_report.md` Q2 节）。
- **未落地**：`ps2_runtime.h/.cpp` 与 `EeScheduler.cpp` 的安全点/闭合循环接线；`ps2_vu1.h`/`ps2_vu1_core.cpp` native 槽接线；`initialize` 熔断接线。
- 红线清单（合入前必须逐条有自检覆盖）：EE 侧——中断、异常、COP0 变更、SMC 脏标记、缺失函数策略、调度切片周期；VU 侧——活跃管线、XGKICK、分支 pending、E-bit、停机/延迟槽、上下校同 VF 碰撞、vi 回绕、CLIP 24-bit、sticky/红旗。

### 2.3 合入顺序建议

S1（离线工具链，可先独立验证）→ S2→S3→S4（EE 调度链，逐阶段默认关 + CPU 回退）→ S5→S6→S7（VU native 链）→ S8（熔断收尾）。每一阶段单独开关、单独回归 `vu1`/`ee_table`/`pages`/`compare` 自检；任何红线未覆盖的补丁不进入下一阶段。

---

## 第 3 项（P0）：Q3 反馈闭环留档接线合入

### 3.1 现状核对（证据）

- 已落地库（round7）：`recomp_feedback_config.h`（`RecompFeedbackConfig` 单次 env 解析，总开关/提升/自适应/视觉缩放/窗口/热点阈值/缓存/热切/PGO 路径默认全关）；`recomp_feedback.h`（域/状态/层级/回退原因枚举、64B 帧样本、热点开放寻址表、SPSC 环形队列、白名单动作、PGO 记录、`RecompFeedbackEngine`）；`src/lib/recomp_feedback.cpp`；`src/lib/recomp_feedback_selfcheck.cpp`（四链路离线 harness）。
- 离线自检 PASS：`round7_selfcheck_feedback.txt`「all 4 chains verified, EXIT=0」；r 段已闭合：HotBlockEntry 精确 64B、promoted 升级 `std::atomic<const PromotedArtifact*>`（release 写/acquire 读）+ Clear()、公开 RevertAction、产物 2MiB 上限 + LRU、后台线程 `workerHasPending_` 消除丢失唤醒、PGO CRC32 覆盖头+负载。
- **成员尚未接入**：全仓 grep `feedbackEngine`/`RecompFeedbackEngine` 在 `ps2_runtime.h`、`ps2_runtime.cpp` 中 **0 命中**；`LookupPromoted`/`RecordBlockHit`/`RecordBlockFallback`/`RecordFrameAndTick`/`eeSliceBudget` 目前只在 feedback 库与离线自检内调用。

### 3.2 四条接线补丁（`code_q3/patches/`）

| 补丁 | 插入位置 | 接线内容 | 前置 / 红线 |
|---|---|---|---|
| `q_01_5` | EE 块分派函数进入慢路径/查表之前 | 查 `feedbackEngine_.LookupPromoted(EeBasicBlock, pc, blockHash64)`；命中走特化快路径，成功 `RecordBlockHit`，守卫拒绝 `RecordBlockFallback(GuardReject)` 并落回基线 | 依赖 `feedbackEngine_` 成员入 `PS2Runtime`；快路径签名 `bool (*)(PS2Runtime*, uint32_t)`；守卫拒绝必须可回退 |
| `q_02_5` | `EeScheduler` 每次调度检查点（非指令中间） | 切片预算读白名单 `CurrentHotState().eeSliceBudget`（默认 `eeSliceBudgetDefault=1024`，钳制 256..4096，`recomp_feedback.cpp:133`） | 与第 2 项 S3/S4 调度链对齐；只读主线程安全点状态 |
| `q_03_5` | VU1 微程序块执行完成 / 守卫回退分支 | 回退 `RecordBlockFallback(Vu1MicroBlock, ...)`；成功 `RecordBlockHit(...)` | 依赖第 2 项 S5–S7 native 槽；域/key/哈希口径与 native_blocks 一致 |
| `q_04_5` | `Present()` 末尾（GL 后端 `gs_gl_hw_backend.cpp:1038`，Present 收割后；DX11 后端 Present 同口径） | 写 `FrameTelemetrySample`（frameIndex/timestampUs/frameTimeMs/gsPrims/gsDraws/uploadBytes/readbackBytes/fallbackCount/backendChoice）→ `RecordFrameAndTick`；按 `CurrentHotState` 同步白名单热切状态（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull）；compare 模式强制同步 | GS 后端帧计数器/帧时间戳成员尚缺（`:1135-1136` 仅有墙钟占位）；`feedbackEngine_` 在 GS 侧以指针持有；热切只动白名单参数，拒绝退化回退 |

### 3.3 数据结构与反馈路径（静态口径，待目标机实测回填）

**数据结构（已在库）**
- 热点计数表：开放寻址，`HotBlockEntry` 64B；域 `EeBasicBlock`/`Vu1MicroBlock`；key = pc/块号 + 代码代际哈希；命中次数/周期/最近命中/老化衰减（`recomp_feedback.cpp:360-521`）。
- 边频次 / 调用图：当前库以块级 Hit/Fallback 记录为主；**边频次表（跳转/调用边频次）未独立成表**，列为 P2 缺口。
- 帧时间分布：64B `FrameTelemetrySample`，帧索引、时间戳、帧时长、图元/绘制/上传/回读字节、回退计数、后端选择。
- 采样与聚合开销上限（设计值，**待实测**）：单帧采集 + 决策 ≤ 0.2ms；后台线程 ≤ 一核 10%；统计/产物内存 ≤ 2MB；增量学习后台线程完成、不卡帧；统计与产物本地持久化，默认关、可回退；代码代际变更时 PGO/缓存按 CRC + 代际失效。

**四类反馈路径（数据 → C++ 改进）**
1. **热点快路径提升**：热点基本块/函数/VU 块提升到预生成或增量生成的原生 C++ 快路径；低命中块留原路径；守卫拒绝回退并记 fallback。
2. **PGO / 反馈编译**：运行时计数写回 → 指导 C++ 编译选项/代码布局/分支布局或运行时路径选择；L2 离线 PGO 导出为方案/可做项。
3. **按需重编译 / 特化缓存**：L3 按需重编特化缓存，按热点请求生成/切换更快 C++ 快路径；产物 2MiB 上限 + LRU + 代际失效。
4. **自适应开关 / 参数调优**：基于运行时统计自动选择合批/呈现模式/预取/调度步长等白名单安全热切；不在白名单内的改动拒绝并退化。

### 3.4 验收口径（目标机 i3-4170 + HD4400，**全部待实测回填**）

- 收敛帧数：热点表在 N 帧内稳定收敛（阈值由 profiling 定）；
- 单帧采集 + 决策开销 < 0.2ms/帧；
- 后台训练/重编译 CPU ≤ 一核 10%；内存 ≤ 2MB；
- 持久化格式：PGO 记录含 CRC32（覆盖头+负载），损坏 CRC 拒绝重载；代码代际不匹配整体失效；
- 离线四链路自检保持 PASS；compare 模式 A/B/D diff=0（对照 round7 `compare` 基线）。

### 3.5 与 FFmpeg 接入、recomp 架构主线的联动

- 联动点：Q1 帧池/音频/recorder 钩子在 Present/取画/混音点产出的帧级统计，可作为 `FrameTelemetrySample` 的上游；录像/截图路径不进入反馈快路径决策。
- 架构主线：EE 分派查表（`LookupPromoted`）、VU1 块 Hit/Fallback、调度切片 `eeSliceBudget`、Present 帧遥测与热切同步，与第 2 项 Q2 安全点/native 槽是同一条 recomp 主线；接线顺序：先成员入仓 → 离线自检 → 四条接线逐开关落地 → 目标机 profiling 回填。
- L2 离线 PGO 导出 / L3 按需重编特化缓存：P2 方案，本轮不要求落地代码。

---

## 第 4 项（P1）：Q1 留档挂接（MPEG 零拷贝池 / 音频 swresample / recorder 钩子与截图点）

### 4.1 已落地接口签名（round7，独立文件，零主线引用）

- `include/runtime/ps2_mpeg_frame_pool.h:26` `class MpegZeroCopyPipeline`：`enabled()` `:38`；`resetQueue()` `:41`；`isEmpty()` `:44`/`isFull()` `:45`；`pushDecodedFrame(AVFrame*, int64_t pts, int64_t dts)` `:49`；`extractFrontRaw8(uint8_t*, size_t, uint32_t startMbX, uint32_t startMbY, uint32_t mbW, uint32_t mbH)` `:56`；`convertFrontToRgba32(uint8_t*, int stride, int w, int h, uint8_t fixedAlpha=0x80)` `:61`；`popFront()` `:65`；环形槽 `Slot` `:70`；`SwsCache` `:78`。开关 `PS2X_MPEG_ZERO_COPY`（默认 0）；不支持像素格式/边界异常返回 false 由调用方回退旧路径。
- `include/runtime/ps2_audio_resampler.h:18` `class Ps2AudioResampler`：静态 `resampleS16(const std::vector<int16_t>& srcPcm, uint32_t srcRate, uint32_t srcChannels, uint32_t dstRate, uint32_t dstChannels, ...)` `:23`；`resampleS16LinearReference(...)` `:29`；A/B 指标 `AudioResampleAbMetrics` `:9`。开关 `PS2X_AUDIO_SWR_RESAMPLE`、`PS2X_AUDIO_SWR_AB_VERIFY`（默认 0）。
- `include/runtime/ps2_recorder.h:27` `class Ps2Recorder`：`startFromEnvIfEnabled(int w, int h, int fps=60, uint32_t audioSampleRate=0, uint32_t audioChannels=0)` `:37`；`start(path, w, h, fps, ...)` `:41`；`stop()` `:43`；`isRecording()` `:48`；`submitVideoFrameRgba(const uint8_t*, int w, int h, int stride)` `:51`；`submitAudioPcmS16(const int16_t*, size_t frameCount)` `:54`；`saveScreenshotRgba(path, const uint8_t*, int w, int h, int stride)` `:57`；统计 `RecorderStats` `:15`。开关 `PS2X_RECORD_MP4`（默认关）；`PS2X_RECORD_BITRATE=4000000`；`PS2X_RECORD_THREADS=1`（钳制 ≤2）；`PS2X_SCREENSHOT_DIR="captures"`。
- FFmpeg 运行时配置：`ps2_ffmpeg_config.h:12` `FfmpegRuntimeConfig`（ipuFfmpegDecode/AbVerify/mpegZeroCopy/audioSwrResample/audioSwrAbVerify/recordEnabled/码率/线程数/截图目录）；`reloadFfmpegRuntimeConfig()` `:42`。IPU 加速器 `ps2_ipu_ffmpeg.h:21` `Ps2IpuFfmpegAccel`（`convertMacroblockRgba32` `:32`、`verifyMacroblockAb` `:37`、`resetStats` `:40`）——round7 已在 `ps2_ipu.cpp emitMacroblock` 接 FFmpeg 快路径 + A/B 对照 + 手写回退。

### 4.2 主线取画 / 混音 / Present 挂接点定位

**MPEG（`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`）**
- 解码帧队列：`playback.decodedFrames`（`std::deque<MpegDecodedFrame>`）；`feed` `:94`、`flush` `:180`、`receiveFrames` `:359`、`convertFrame` `:389`。
- 主线取画/写回 guest：
  - GetPicture 帧路径：`writeDecodedFrameToGuest(rdram, imageAddr, frame)` `:2471`；空帧 `writeBlankMpegFrame(...)` `:2475`；帧计数回写 `mpegGuestWrite32(rdram, mpegAddr+0x08, frameCount)` `:2454`。
  - 原始 8/Y/Cb/Cr 逐宏块路径：`validFrame` 判定 `:2617`；Y 面 `:2652`；Cb/Cr `:2668-2669`；RGBA 逐像素 `:2687-2690`；汇总 `:2709-2710`；ring-fed 出队 `:2558-2566`。
- 零拷贝池挂接候选：用 `MpegZeroCopyPipeline` 替换 `decodedFrames` 的 RGBA/原始面持有与出队拷贝；`extractFrontRaw8`/`convertFrontToRgba32` 对应上述两条写回路径；异常时回退当前 `std::deque` 路径。**待实测**：ring-fed 与 vsync 等待路径下的队列水位。

**音频混音点（待子代理2 定位精确行号）**
- 现状文件：`ps2_audio.cpp`（VAG 解码入 `sample.pcm`，`:103/:121`；BGM 判定 `:225`；WAV 导出 `:297`）、`ps2_audio_stream.cpp`（输出流回调，**待定位 submit/mix 行号**）、`ps2_audio_vag.cpp`。
- swresample 挂接候选：在 PCM 从 PS2 采样率转输出采样率的混音/提交点调 `Ps2AudioResampler::resampleS16`；A/B 对照 `verifyAb`；失败回退线性参考路径。**待定位**：输出回调里样本帧计数与声道布局。

**Present / 截图点**
- GL 后端 Present 收割：`glhw/gs_gl_hw_backend.cpp`（Present 末尾收割 PBO、帧计数；`q_04_5` 接线位置）；DX11 后端 `gs_dx11_backend.cpp` Present 路径。
- recorder 挂接候选：Present 成功后取本帧 RGBA → `submitVideoFrameRgba`；截图走 `saveScreenshotRgba`；音频提交点 → `submitAudioPcmS16`。录像/截图开关默认关；编码线程 ≤2，目标机默认 1。

### 4.3 CopyFfmpegDlls.cmake 改动 diff 与 DLL 缺失降级

- 现状 `ps2xRuntime/cmake/CopyFfmpegDlls.cmake`：
  - 入参 `source_dir`/`dest_dir` 缺失或目录不存在 → `FATAL_ERROR`（`:1-16`）；
  - 强校验 5 个核心 DLL 前缀：`avcodec`/`avformat`/`avutil`/`swresample`/`swscale`（`:19-37`），缺任一组件 `FATAL_ERROR` 并提示 `-DPS2X_ENABLE_FFMPEG=OFF`；
  - 拷贝目录全部运行时 DLL（含 openh264/zlib 附属）`file(GLOB *.dll)` `:40-55`；LGPL notice 可选拷贝，失败仅 `WARNING` `:58-71`。
- 运行时降级口径：`ps2_ffmpeg_config` 各开关默认 false；FFmpeg 不可用时 IPU 走手写解码、音频走线性参考、MPEG 走旧 `std::deque`、recorder 不启动（对应 `enabled()`/`isRecording()` 与 `verifyAb` 回退）。
- **待复测**：configure 时 DLL 缺失的报错路径；`PS2X_ENABLE_FFMPEG=OFF` 下构建是否完全不引用 FFmpeg 导入库；打包后 5 核心 DLL 是否随包；LGPL notice 落盘。

---

## 第 5 项（P1）：round6 遗留项盘点

### 5.1 R6-D2 CT32 非索引纹理解码 Texture2D 槽位

- 现状（DX11）：CLUT 状态 `gs_dx11_clut_state.h:3`（512×clutSlots R32_UINT 环形 CLUT + shadow）；索引纹理 SRV 槽 `EnsureIndexedTexSrv(...)` `:53`（R8_UINT 索引）；非索引纹理绑 `vram_->TexSrv()`（buffer SRV，`gs_dx11_backend.cpp:1022/:1089/:1430`），PS 内直接解码 VRAM 原始位。
- 自检残留：`dx11_compare` B_CT32 diff=800，colorDiff=547（ON 时 colorDiff=800）；A_Solid OFF diff=253（edgeDiff=253, colorDiff=0）；G_CT16 1126；H_CT16S 1168（round7 compare 日志）。
- 建议改动面：仿 `gs_dx11_clut_state` 建一套 R8G8B8A8 Texture2D + SRV 缓存，按 `(tbp0, tbw, psm, w, h, vramWriteEpoch)` 键缓存解码后纹理；CT32/CT24/CT16/CT16S 非索引采样走该槽；host 写回 epoch 失效；失败回退 buffer SRV/CPU。开关建议 `PS2X_DX11_DECODED_TEX_CACHE`（默认 0）。
- 验收：B_Textured_CT32 开关开时 colorDiff 降 0（待实测）；不影响索引 CLUT 路径。
- 证据：`gs_dx11_eval.cpp:37-53` 纹理 PSM/索引 PSM 白名单；`gs_dx11_vram.cpp:688-693` swizzle 口径；`gs_dx11_backend.cpp:1019-1026` SRV 绑定槽位。

### 5.2 I_Z32 为何走 CPU 回退

- 门控：`gs_dx11_eval.cpp:32-34` `IsSupportedZPsm` 放行 Z32/Z24；但 `:231-232` 非 HW_RT 路径下 `!IsSupportedZPsm` 或 `!zmask || ztst!=1` 拒回 CPU。
- 深度写现状：`gs_dx11_vram.cpp:4` 注释「M1 UAV 路径不写深度（PS 只写颜色 UAV）；写 Z 收窄到二期 HW_RT（SV_Depth=float(zv)/16777216.0）」；后端深度状态绑定 `gs_dx11_backend.cpp:1033/:1102/:1444`（`GetDepthState(mapDepthFunc(ztst), !zmask)`）。
- 自检：I_Z32 zDiff=0 PASS（靠 CPU 回退）；GL 侧深度测试默认关（见第 6 项 G8）。
- 建议改动面：HW_RT 路径补齐 SV_Depth 输出与深度比较/掩码生命周期；非 HW_RT 路径继续 CPU 回退；深度页随 zmask 跟踪（现状 `gs_dx11_backend.cpp:594-595` 已跟踪 zmask 页）。开关默认关；验收 I_Z32 在 HW 路径 zDiff=0（待实测）。

### 5.3 Q6 V2 batcher 三条绘制路径真机对照

- 三条路径（`gs_dx11_backend.cpp`）：单批绘制 `:920-1048`；同状态分组绘制 `:1065-1192`；实例化绘制 `:1401-1485`；批键 `GSDx11BatcherV2::BuildBatchKey` `:554`。
- 现状：三条路径默认关，未做真机对照（round7 遗留）。自检已有 `dx11_compare_selfcheck.cpp` A/B/D 路径与 CPU Oracle 对照框架。
- 建议改动面：按路径开关逐条跑 compare 夹具，记录 diff/edgeDiff/colorDiff 与回退计数；路径间状态绑定（SRV/Blend/Depth/UAV）解绑口径核对（`:1045-1048/:1189-1192/:1483-1485`）。**待实测**：HD4400 上三条路径图元/帧时间。

### 5.4 Q7 D9 UploadFrame / present helper 抽取件

- 抽取件：`code_q7/fragments/ps2xRuntime/src/lib/gs/gs_present_upload_helper.h`，namespace `ps2x::gs::present`；`UploadFramePlanState/Input/Result`；`PrepareUploadBuffer` `:77-204`：直传条件 `:102-104`；整帧 alpha==0xFF 才直传 `:107-117`；宽度收缩清右侧残余列 `:139-148`；尾部清行 `:183-190`；`PS2X_UPLOAD_OPTIMIZE=0` 回退全帧清零 + 逐行拷。
- 现状：helper 未落地到后端 Present/UploadFrame 路径。建议先以独立开关接入 Present 上传规划，对照 cpu_present 整帧 Present 基线（round7 `cpu_present`：6.400ms/帧，pixel_match=PASS）。**待实测**：helper 路径帧时间与像素一致性。

### 5.5 Ninja / sccache T0–T3 冷构建实测

- 现状脚本：`dx11_work/03_impl/dev_build_ninja.ps1`（5918B），独立 `dx11_work/ninja_build` 目录；开关 `-Reconfigure/-ZeroStats/-ReleaseLto/-KeepPch/-DisableUnity/-DisableSccache`；cmake 参数 `:66-102`（Ninja、cl.exe、`PS2X_ENABLE_SCCACHE/LTO/RUNNER_PCH/UNITY`、DX11/OPENGL、recomp/analyzer/test/studio 全 OFF）；仅编 `ps2EntryRunner`；`sccache show-stats` `:122-125`。**尚未执行过冷 configure**。
- 待实测口径（T0–T3）：T0 冷 configure + 全量编译；T1 无 sccache 增量；T2 sccache 热增量；T3 清空统计后重编；分别记录 configure/编译/链接耗时、sccache 命中/未命中/重编译；对照 MSBuild 基线（round7 基线增量 14.55s）。

### 5.6 ReleaseMode.cmake /GL+ /LTCG 迭代口径

- 现状 `ps2xRuntime/cmake/ReleaseMode.cmake`：`PS2X_ENABLE_LTO` ON 默认 `:3`；`PS2X_FAST_MATH` OFF `:9`；`PS2X_AVX2` OFF `:16`；`PS2X_CPU_BASELINE "avx"` `:17`；Release 选项 `/O2 /Ob2 /Oi /GL /Gy /Gw /GF /Zc:inline /DNDEBUG /GS-` `:39-51`；链接 `/LTCG /OPT:REF /OPT:ICF` `:65-69`；IPO `:75-83`。
- 待办：迭代口径核对——LTO 与 PCH/unity/sccache 的相互影响；目标机基线指令集（无 AVX-512，`avx` baseline 是否合适）；`/GL` 全程序优化对增量迭代耗时的拖累；fast-math 禁止用于 VU/EE 定点与浮点 sticky 口径。**待实测**：LTO 开/关迭代编译与运行正确性。

---

## 第 6 项（P0，本轮重点）：OpenGL 渲染后端 bug 静态审计

### 6.1 审计范围与已有自检日志

- 目录：`ps2xRuntime/src/lib/gs/glhw/`（`gs_gl_vram.{h,cpp}`、`gs_gl_state.{h,cpp}`、`gs_gl_shaders.cpp`、`gs_gl_ring.{h,cpp}`、`gs_gl_device.{h,cpp}`、`gs_gl_config.{h,cpp}` 等）；共享/旧路径：`src/lib/gs/gl/`（`gs_gl_backend.cpp`、`gs_gl_context.cpp`）；GLSL 330/430 双路径选择 `gs_gl_shaders.cpp:355-365`，kill-switch `PS2X_GL_FORCE_GLSL330` `:357-363`。
- 已有日志：`round7_selfcheck_gl3.txt`（CASE1–5 PASS）；`round7_selfcheck_gl1.txt`（HD4400 4.3.0 Build 20.19.15.4531）；`round7_selfcheck_hw.txt`（CASE1/2 PASS；caps imageStore=1 persistentMap=1 texBarrier=1 sRGB=1 resetStatus=1 maxTex=16384 maxTBO=134217728）；`round7_selfcheck_compare.txt`（C_ABE fallback=1，回退 CPU 后 diff=0）。
- 已复核排除项（**非 bug**，避免误报）：
  - `exactRtMatch` 的 `tbp0 == fbp*32u` 公式与 `gs_gl_pages.h:143`「fbp*32 块基址」约定一致；
  - GLSL alpha test ATST 映射与 CPU 后端 `gs_cpu_backend.cpp:359-377` 逐条一致。

### 6.2 候选 bug 清单（按严重度排序；除注明外均「待实测/待自检验证」）

#### G1（中-高）RT→host 写回后未把脏页并入 `hostNewer_`，纹理缓存可能沿用陈旧解码
- **证据**：`gs_gl_vram.cpp:1053-1122` `ResolveRenderTargetToHost` → `EncodeRgba8RectToHostVram`（`:1262-1308`）写 `hostVram_`；收尾仅 `gpuNewer_.Subtract(rt.rtDirtyPages)`（`:1118`）+ 清 rtDirty（`:1119`），**未** `hostNewer_.UnionWith(rectPages)`。
- **触发条件**：RT 内容被 GPU 写回 host（CPU 读回/回退路径）后，同区域再次作为纹理采样；旧纹理条目 `uploadedEpoch < hostWriteEpoch_` 成立，但 `hostNewer_.Intersects(texPages)` 不成立 → 跳过重传（条件 `:672` 调色板路径、`:730` 直接色路径）。
- **预期 vs 实际**：预期纹理取到 host 最新解码；实际可能沿用旧解码像素。
- **建议修法**：resolve 写回后把 dirty rect 页集并入 `hostNewer_`；或放宽 needUpload 仅看 epoch 代际。行为修复属严格口径；可先加 `PS2X_GL_HOST_FRESH_MARK` 调试开关对照。
- **验收**：构造「RT 绘制 → 写回 host → 同区域纹理采样」夹具，对照 CPU Oracle 像素一致（待实测）。

#### G2（中）深度槽复用保留旧 Z 值；无显式清空，且纹理尺寸固定
- **证据**：`gs_gl_vram.cpp:489-504` 超 4 槽复用最久未用深度纹理；`:506-523` 复用路径仅重绑旧 `depthTex`，未 `glClear` 深度；`TexImage2D` 尺寸在首次创建时按 `rt.width/rt.height` 写入（`:519-521`），复用槽不随 RT 尺寸重建。
- **触发条件**：多个 ZBP 轮换导致深度槽被复用；复用前的旧 Z 残留进入本次深度测试；RT 尺寸变化时复用纹理可能尺寸不符。
- **预期 vs 实际**：预期新深度槽内容确定（清空或按 PS2 清屏语义）；实际可能残留上一 RT 的深度，导致片元错误通过/淘汰。
- **建议修法**：复用槽时清深度缓冲；尺寸不一致时重建深度纹理；清屏路径与 PS2 `ztst/zmask` 语义对齐。开关默认关；深度路径整体仍在回退/实验口径（对照 G8）。
- **验收**：双 RT 轮换 + 深度遮挡夹具，深度结果与 CPU Oracle 一致（待实测）。

#### G3（中）Present 双 PBO 跨帧 / 跨源 RT 可能收割到旧帧像素
- **证据**：`gs_gl_hw_backend.cpp:1038` `Present`；`:1112-1116` 先非阻塞收割上一帧 PBO（`TryHarvestPresentReadback(false,...)`）再 `SubmitAsyncPresentReadback`；`:1121` 阻塞收割；`:1128-1129` 写 `frame.displayFbp/sourceFbp`；`:1147` 注释「非阻塞首帧允许回退旧帧」。`gs_gl_vram.cpp:887-932` `SubmitAsyncPresentReadback`（旧槽 fence 先删 `:900-904`；`ReadPixels` `:918`；`FenceSync` `:925`；`Flush` `:927`；翻转 `:929`）；`:934-1019` `TryHarvestPresentReadback` 非阻塞先旧槽 `:1012-1016` 再新槽 `:1017-1018`，阻塞 `:997-1008` 清旧槽 fence。槽内仅记录 width/height（`:991-992`），**不记录 source fbp**；`displayFbp/sourceFbp` 取自 disp 解析（`:979/:985/:997`），未与 PBO 源校验一致。
- **触发条件**：两帧间显示源 fbp 切换；旧槽 ReadPixels 属于上一个 RT，被当作本帧收割。
- **预期 vs 实际**：预期收割像素与当前显示源一致；实际可能混入旧帧/旧 RT 像素。非阻塞首帧拿到上一帧是已知口径（后端注释），跨源不一致则是隐患。
- **建议修法**：槽内记录 source fbp/尺寸；收割时校验源一致，不一致丢弃；非阻塞首帧策略保留并标注。
- **验收**：双 fbp 交替 Present 夹具，收割像素帧号/源一致（待实测）。

#### G4（中）owning GL 上下文跨线程使用无守卫
- **证据**：`gs_gl_device.cpp:452-456` 仅对 adopted 外部上下文（`!ownsContext_`）校验 `currentThreadId == ownerThreadId_`；owning 上下文可在任意线程 `wglMakeCurrent`（`:460`）。`ownerThreadId_` 成员存在（`gs_gl_device.h:353`），但 owning 路径未比对。
- **触发条件**：运行时在帧间切换渲染线程，或回调落到非创建线程。
- **预期 vs 实际**：预期跨线程访问被判设备丢失并回退；实际 owning 上下文无守卫，可能在错误线程绑定/使用 GL 对象。
- **建议修法**：owning 上下文同样校验 `currentThreadId == ownerThreadId_`，不符则 `MarkDeviceLost`；或固定渲染线程并在后端断言。
- **验收**：待确认 runtime 是否单线程回调；若多线程，补跨线程自检（待实测）。

#### G5（低-中）旧 GL 后端固定 2048 FBO + 阻塞 ReadPixels，无 PBO/fence
- **证据**：`gl/gs_gl_backend.cpp:33` `kFboSize=2048`；`:417-418` 离屏 FBO + Viewport(0,0,kFboSize,kFboSize)；`:429-439` 脏区阻塞 `ReadPixels`（注释自陈 PBO/Fence 异步收割未做）；`:436` 读取行序按 GL 原点左下翻转。
- **触发条件**：走旧 `gl/` 后端路径时，Present 每帧阻塞读回；理论上 RT 宽/高超 2048 被裁（PS2 上限 640，实际不触发，但口径不严谨）。
- **预期 vs 实际**：预期异步收割、不阻塞帧线程；实际阻塞读回影响帧时间；FBO 尺寸固定未按目标分辨率。
- **建议修法**：评估旧后端是否并入 glhw 路径；保留则补 PBO/fence 与按分辨率 FBO；文档标注限制。
- **验收**：待实测旧后端 Present 帧时间与像素一致性。

#### G6（低）自采样隔离副本每帧建/删 FBO（性能项，无功能错误）
- **证据**：`gs_gl_vram.cpp:618-643` 无 TextureBarrier 时，自采样用 `selfSampleCopyTex` 副本；`copyFbo` 每次 `GenFramebuffers`（`:632`）/`DeleteFramebuffers`（`:643`）。
- **建议修法**：FBO 随副本纹理复用一份，避免每帧 Gen/Delete。
- **验收**：自采样夹具帧时间下降（待实测）。

#### G7（低，待验证）调色板线性滤波在索引域插值，未按 PS2 颜色域口径
- **证据**：`gs_gl_shaders.cpp:138-146` paletted 路径对 R8 索引 texel 双线性 mix 后再查 CLUT。
- **待核**：PS2 T4/T8 线性滤波通常在 CLUT 颜色项域插值；当前索引域插值可能产生混合色索引。需对照 CPU 后端纹理采样口径（`gs_cpu_backend` / `ps2_gs_psmt4/psmt8`）确认。
- **建议修法**：若确认应为颜色域插值，改在 CLUT 项域线性混合；不确定前保持现状并标记。
- **验收**：CLUT 渐变纹理对照 CPU Oracle（待实测）。

#### G8（低-中，功能未闭环）GL 深度测试默认关闭，Z 路径未硬件放开
- **证据**：`gs_gl_config.cpp:125` `enableDepthTest` 默认 false；`gs_gl_state.cpp:383` 深度门控（`!zmask || (zte && ztst!=1)` 拒）；`gs_gl_hw_backend.cpp:862-865` 非深度路径 `SetDepthDisabled`（Disable DepthTest + DepthMask 0）；clear 路径 `:1268` 设 DepthMask(1) 但未见 `Enable(kDepthTest)` 调用。
- **现状**：I_Z32 在 GL 侧同样未走硬件深度；compare C_ABE 靠 CPU 回退。
- **建议修法**：补齐 DepthTest enable/DepthFunc/DepthMask 生命周期与 SV/深度值口径，默认关；与 DX11 I_Z32 遗留（5.2）同批规划。
- **验收**：深度遮挡夹具 GL 路径 zDiff=0（待实测）。

### 6.3 GL 已确认的回退/拒止口径（非 bug，记录边界）

- 混合：仅 5 组合放行，其余 `Unsupported` → CPU 回退（`gs_gl_state.cpp:152/:164/:176/:189/:202`，`MapGsAlphaBlend` `:139-217`）；compare C_ABE fallback=1 符合预期。
- 拒止图元/状态：scanmsk/dthe/pabe/fba/aa1 拒（`:360`）；date 拒（`:368`）；ate 且 afail!=0 拒（`:374`）；纹理 PSM 白名单（`:401-405`）；wms/wmt>1 拒（`:413`）；帧 PSM 仅 CT32/CT24（`:348`）。
- 裁剪/xyoffset：xyoffset /16（`:344-345`）；scissor bbox floor/ceil（`:435-454`）。
- 环缓冲：`kNumSegments=4`（`gs_gl_ring.h:76`）；容量 clamp 2–16MiB（`gs_gl_ring.cpp:54-57`）；persistent map opt-in（`:89-107`）；映射失败降级 SubData（`:296-302`）；等待超时 500ms（`gs_gl_ring.cpp:9`）。

### 6.4 给 agx 的 GL 针对性问题

见 `round8_agx_questions.md` Q6-1 ~ Q6-8（对应 G1–G8）。

---

## 附：本轮未实测 / 待回填项汇总

1. Q3 反馈闭环全部目标机数字：收敛帧数、单帧 <0.2ms、后台 ≤一核 10%、内存 ≤2MB、持久化/CRC 失效——静态推断目标，回填前标待实测。
2. 音频混音输出回调精确行号、样本帧计数与声道布局。
3. GL G1–G8 全部需夹具/实跑验证；未实跑前不得写成已确认故障。
4. Ninja/sccache T0–T3 冷构建、ReleaseMode LTO 迭代口径。
5. DX11 CT32 解码槽、I_Z32 HW 深度、Q6 三路径真机对照、Q7 helper 帧时间与像素一致性。
6. CopyFfmpegDlls.cmake 缺失降级与打包随包复测。

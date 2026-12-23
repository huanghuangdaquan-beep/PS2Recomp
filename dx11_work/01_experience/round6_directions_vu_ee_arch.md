# round6 新增方向：VU 解析/性能 · EE 性能 · 架构模拟 vs 真 recomp（静态证据报告）

- 基线：分支 `feat/dx11-gs-backend`，HEAD `0681ef2`；复核时间 2026-12-22。
- 口径：只读源码静态盘点，未跑游戏/未实测计时；所有收益标“待实测”。历史资料引用均带 `dx11_work/01_experience/*.md` 行号。
- 范围：`ps2xRecomp/src/lib/vu_translator.cpp`、`ps2xRuntime/src/lib/vu/*`、`ps2xRuntime/src/lib/Kernel/Stubs/VU.cpp`、`ps2xRuntime/include/runtime/ee_scheduler.h`、`ps2xRuntime/src/lib/Kernel/EeScheduler.cpp`、`ps2xRecomp/src/lib/{special,regimm,mmi,mmi_translation_helpers,fpu,cop0,vu}_translator*.cpp`、`ps2_runtime.cpp/.h`。
- 不重复：已在 `round6_optimization_directions.md` D1–D14、`round6_verdict.md` R6-1..R6-10、`round2_incremental_digest.md` R2-1..R2-60 记账的条目，下文标注“已出现”，不展开为新方向。

---

## 一、VU 解析与 VU 性能

### 1.1 现有代码结构与调用链（file:line）

**入口（EE 线程内同步调用，非独立线程）**

- VU1 MSCAL 启动：`ps2_runtime.cpp:789-801`，`setVu1MscalCallback` 内 `m_vu1.execute(...)`；VU1 MSCNT 续跑：`:817-819` `m_vu1.resume(...)`。
- VU0 宏模式：`ps2_runtime.cpp:1562-1567` `m_vu0.execute(...)`；`vu0StartMicroprogram` 走 `:1571-1575`。
- 两个 VU 共用同一类 `VU1Interpreter`（`ps2_vu1.h:38-47`，`Unit` 区分 VU0/VU1）。

**解释循环（逐指令对分派 + 管线周期模拟）**

- 主循环：`ps2_vu1_core.cpp:1666-1909` `run(...)`；`while (m_cycle < budgetEnd && !m_stopRequested)` `:1701`。
- 每对指令：解码 `:1707` `getDecodedInstructionPairForPc`；保留/恢复 VF/ACC 旧值 `:1751-1756`、`:1798-1825`；上半部执行 `:1760/:1772/:1786` `execUpper`，下半部 `:1779/:1793` `execLower`。
- 分派开关：`ps2_vu1_upper.cpp:24-51`（upper op 位 `:31`，switch `:51`）；`ps2_vu1_lower.cpp:72-83`（lower opHi `:78`，switch `:82`）。
- 管线就绪/推进：`ps2_vu1_core.cpp:1703` `commitReadyPipelines`；`:1714` `calculatePairReadyCycle`；`:1719-1723` `advanceTo`；`:983-1027` `advanceOneCycle/advanceTo`；队列结构 `ps2_vu1.h:120-219`（flag/EFU/store/VF/VI/ACC/xgkick 流水线槽位）。
- 解码缓存：`ps2_vu1.h:201` `kMaxDecodedPairs = 0x4000u/8u`（2048 对）；`:205` `std::array<DecodedInstructionPair, 2048>`；重建 `ps2_vu1_core.cpp:1582`；缓存失效判定 `:1603-1611`。
- 守卫（结构校验 + 入口拒绝）：`ps2_vu1_safety_guards.h:27-34` `ShouldDeclineNativeEntry`；`:60-70` `ValidateVu1PairStructure`；native 槽在 `ps2_vu1_core.cpp:1682-1699`（**空占位，注释列出未来顺序**）。

**Recomp 侧 VU 相关（注意：不是 VU 微码翻译）**

- `vu_translator.cpp:19` `translate(const Instruction&)` 只处理 EE COP2（VCF2/CFC2/VF 搬运、VI/CR 读写），产出 C++ 语句；`ps2xRuntime` 内 VU 微码执行不经此路径。
- `Kernel/Stubs/VU.cpp`（40.7KB）是 syscall 辅助矩阵/三角/开方工具（`cos/sin/sqrt`，`:123-124,:258,:748,:848-849`），不是微码解释器。

### 1.2 具体缺陷 / 瓶颈证据

1. **逐对指令解释 + 管线周期模拟，无块级编译**：主循环每对都走解码缓存查找、就绪周期重算、保存/恢复多个 VF/ACC 向量、排队写回（`core.cpp:1701-1835`）。管线模型在 host 上按周期推进（`core.cpp:993-1027`），而非直接算结果。
2. **上半部每对重复归一化三个 4 通道向量**：`upper.cpp:37-42` 对 `vs/vt/acc` 各 4 lane 调 `normalizeOperand`；每对指令一次，热循环内重复。
3. **旧值保存/恢复 memcpy 密集**：`core.cpp:1751-1756`（oldUpperVf/oldLowerVf/oldAcc）、`:1798-1825`（new 拷贝 + 队列写回），每对指令若干次 16B/16B/16B 拷贝。
4. **精确路径用 long double 中间量**：`core.cpp:288-289` `long double q/i`；`calculateFmacExactResult` `:264`；与 Fast 近似路径并存。历史记录：FMA 融合曾致 1 ulp 发散、80 次启动后状态发散（`experience_digest_v2.md:72`）。
5. **入口/守卫框架已备，native 执行体缺失**：守卫谓词、结构校验、拒绝口径在 `safety_guards.h` 齐备，但 `core.cpp:1694-1698` 守卫通过后无 native 块可接，恒落回解释器。
6. **VU1 作业同步阻塞 EE 线程**：回调内 `execute/resume` 跑到 `maxCycles` 或 halt 才返回（`ps2_runtime.cpp:799-801,817-819`）；历史线程模型结论见 `round2_incremental_digest.md:28`（R2-8，VU1 重叠 GS、队列 4MB 有界）。

### 1.3 可优化方向（每条：做法 / 文件 / 预期收益 / 风险 / 开关回退 / 是否重复）

- **V-1 热 VU 块级编译缓存（AOT 或运行期轻量 IR）**
  - 做法：对结构校验通过（`safety_guards.h:60`）、无分支/延迟槽/hazard 的连续指令对，编译成一段可重复执行的 native 函数体；入口仅传 VF/VI/ACC/Q/P/I 指针与数据内存。
  - 文件：`ps2_vu1_core.cpp`、`ps2_vu1_lower.cpp`、`ps2_vu1_upper.cpp`、`ps2_vu1_safety_guards.h`；新增块缓存层。
  - 收益：消除每对解码/就绪周期重算/重复归一化的解释开销（量级待实测，历史快引擎/解释器差距约 10–20×，见 `round2_incremental_digest.md:138` R2-51）。
  - 风险：管线延迟/红旗/Q/P 依赖在块内的等价性须证明；结构不支持的块必须留解释器（`:140` R2-52 口径）。
  - 开关/回退：`PS2X_VU1_NATIVE`（现状已存在，`core.cpp:29-39`）默认 OFF；关闭即纯解释器。
  - 重复：部分已出现（R2-51/52/53/58）；本树落地状态为**守卫在、执行体空**。
- **V-2 消除每对 VF/ACC 旧值保存恢复的冗余拷贝**
  - 做法：先量化每对指令实际写回寄存器；未写通道免拷贝；队列写回改按通道掩码合并。
  - 文件：`ps2_vu1_core.cpp:1745-1825`。
  - 收益：减少 16B memcpy 次数与栈读写（待实测）。
  - 风险：hazard 语义（同对 upper/lower 写同一 VF，`suppressedLowerVf`，`:1743`）不能破坏；须保留解释器对照。
  - 开关：内部优化，随 V-1 开关一起回退。
  - 重复：未在 D1–D14 单列。
- **V-3 上半部操作数归一化按需化**
  - 做法：`normalizeOperand` 仅在指令确实读非规格化/需钳位时调用；向量先按 lane 判定，跳过干净 lane。
  - 文件：`ps2_vu1_upper.cpp:37-47`。
  - 收益：热路径少一批标量判断（待实测）。
  - 风险：Fast VU 近似边界（`round2_incremental_digest.md:156` R2-60）不得被破坏；位级用例须回归。
  - 开关：内部，可由 `PS2X_CPU_FAST_VU` 类口径控制（现状未定义，需新建）。
- **V-4 VU 管线模型瘦身为结果延迟表**
  - 做法：把周期推进/槽位排队从“每对模拟一次管线状态”改为登记写回周期 + 读前就绪检查；Q/P/EFU/FDIV 延迟查表。
  - 文件：`ps2_vu1_core.cpp:786-1027`、`ps2_vu1.h:120-219`。
  - 收益：降低每对的管线簿记（待实测）。
  - 风险：延迟/红旗/sticky 位时序必须与精确模型一致；回归面大。
  - 开关：随 V-1 OFF 回退解释器。
- **V-5 VU1 作业与 GS 提交解耦（线程模型复核）**
  - 做法：核对 MSCAL/MSCNT 回调是否把 XGKICK→GS 前端同步压在 VU1 窗口；历史称占 12–15%（`round2_incremental_digest.md:28`）。
  - 文件：`ps2_runtime.cpp:785-823`、GS arbiter。
  - 收益：VU1 窗口让出（待实测）。
  - 风险：VU 程序跨程序状态依赖，不可随意跨线程拆分（R2-8 已记）。
  - 开关：调试口径，不影响默认串行语义。
  - 重复：已出现 R2-8。

### 1.4 给子代理2 向 agx 重点确认的问题（VU）

1. VU 微码块级编译的合法边界：哪些管线延迟/红旗/Q/P/EFU 依赖可以在块内静态消解，哪些指令对必须留在精确解释器？结构校验白名单是否够用？
2. 入口 lane 推测与 despeculate 口径（历史 R2-58）在本树守卫框架下如何映射：known-lanes 摘要、失败重编 vf00-only 入口的键与回滚点应放在哪一层？
3. `long double` 精确 FMAC 路径与 native 块的位级等价口径：Fast VU 可近似的输入域边界（非规格化/Inf/NaN）如何界定？
4. VU1 阻塞在 EE 线程回调内是否为有意设计；在 i3-4170 2C4T 上，保持串行 vs 拆 VU 工作线程的正确性与性能取舍？
5. 同对 upper/lower 写同一 VF 的 `suppress` 语义（解释器保留 upper 结果）在块级编译里如何静态判定？

---

## 二、EE 性能

### 2.1 现有代码结构与调用链（file:line）

**调度与分派**

- 调度主循环：`EeScheduler.cpp:157-333` `run()`；选就绪线程 `:172` `selectReady`；查函数 `:295` `lookupFunction(context.pc)`；调用 `:306` `function(m_rdram, &context, &m_runtime)`；抢占检查 `:297` `checkpointDue(kGuestDispatchCycles)`。
- 缺函数：`:276-293` `hasFunction` 失败 → `reportMissingFunction`；策略 `ps2_runtime.cpp:1289-1297`。
- 函数表：`ps2_runtime.cpp:1190-1205` 稠密表槽位计算（`offset>>2`）；`:1229-1233` `hasFunction`；`:1254-1287` `lookupFunction`（未命中返回 missing 闭包 `:1275-1286`）。
- 跨函数转移：`ps2_runtime.cpp:1475-1533`；非 call 只置 `ctx->pc` 回中央调度（`:1493-1494`）；call 直接嵌套调用 `targetFn`（`:1519-1521`）。

**AOT 翻译/发射模型**

- 每 ELF 函数发射一个 C++ 函数：`function_emitter.cpp:86` `void <name>(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime)`；函数体 `:34-237`。
- 每指令发射：`function_emitter.cpp:203-206` 先 `ctx->pc = <addr>u;` 再一条翻译语句；resume 入口 `switch(ctx->pc)` + goto label `:93-99`；内部目标 label `:113-117`。
- 翻译器全部以 `std::string` 返回 C++ 源码行：`vu_translator.cpp:19`、`special_translator.cpp:19-28`、`instruction_translator.cpp:123`、`code_generator.cpp:226-264`；unhandled 落点 `emitUnhandledInstruction`（`code_generator.cpp:282`）。
- 入口：`ps2xRecomp/runner/main.cpp:26-43`，离线 `PS2Recompiler` → `recompile()` → `generateOutput()`，即**离线静态生成 C++ 源，再由 MSVC 二次编译**；运行期无 JIT 编译器（本树未发现内存内 codegen 路径）。

**上下文与内存访问**

- 上下文：`ps2_runtime.h:61-103` `R5900Context`；32×128-bit GPR `:64`；VU0 寄存器内联 `:74-103`。
- 内存宏：`ps2_runtime_macros.h:558-568` FAST_READ/WRITE；`WRITE8/16/32/64/128` `:600-664`；trace 落点 `ps2_runtime.h:240-256` 为空 inline no-op（发布期零成本，`:255` TODO 删除）。
- 调度常量：`ee_scheduler.h:267` `kGeneratedCheckpointCycles=32`、`:268` `kGuestDispatchCycles=8`、`:269` `kDefaultTimeSliceCycles=65536`；调试发布计数 `EeScheduler.cpp:220-229`。

**EE 解释器兜底：不存在。** `ps2xRuntime/src/lib` 仅 `gs/Kernel/vu` 三个目录；未发现 EE 逐指令 decode/execute 循环；缺函数只能走 missing 策略（`ps2_runtime.cpp:1275-1287,1304-1314`）。

### 2.2 具体缺陷 / 瓶颈证据

1. **每指令写一次 `ctx->pc`**：`function_emitter.cpp:203-206` 每条指令都发射 PC 回写；函数内连续基本块之间 PC 反复落存，跨函数转移才真正需要。
2. **函数级粒度分派**：函数返回后回到 `EeScheduler` 循环重新 `lookupFunction`（`EeScheduler.cpp:295-306`）；直线 call 链靠嵌套调用（`ps2_runtime.cpp:1519-1521`），但 fallthrough/jump 仍回中央调度。
3. **生成代码携带注释/调试面**：`function_emitter.cpp:119-128` 按 `m_emitInstructionComments` 发射反汇编注释；release 路径应可剥离。
4. **上下文材料化偏重**：GPR 为 128-bit 数组（`ps2_runtime.h:64`），叠加内联 VU0 寄存器族；翻译器经 `GPR_U32/SET_GPR_U32` 宏访问（`special_translator.cpp:28-38`），每条访存都过宏换算。
5. **调度周期/记账粒度**：`kGuestDispatchCycles=8`、`kGeneratedCheckpointCycles=32`（`ee_scheduler.h:267-268`），短函数/频繁检查点带来调度簿记；历史 IOP 批处理口径见 `:270-273`。
6. **未覆盖指令走 unhandled 注释**：各翻译器 `default` 分支 `emitUnhandledInstruction`（`special_translator.cpp:185`、`vu_translator.cpp:391-395`、`fpu_translator.cpp:133-144`、`cop0_translator.cpp:159-163`、`mmi_translator.cpp:136`）；运行期表现为 missing/未实现路径。

### 2.3 可优化方向

- **E-1 剥离生成代码的每指令 PC 回写**
  - 做法：基本块内只在块尾/转移点写 PC；块内指令省略 `ctx->pc=`；保留 resume 入口 switch。
  - 文件：`function_emitter.cpp:108-214`。
  - 收益：减少生成函数内存储写（待实测）。
  - 风险：断点/异常/EPC 回读口径依赖 PC；须保证 `ctx->pc` 在安全点准确。
  - 开关：`PS2X_EE_EMIT_PC_PER_INST`（默认 OFF 剥离），回退即现状。
  - 重复：未在 D1–D14 单列。
- **E-2 基本块内联缓存（函数内直跳，减少中央调度往返）**
  - 做法：函数内顺序块直接落到下一 label；非转移 fallthrough 不回调度；仅 call/间接跳转/异常点过中央调度。
  - 文件：`function_emitter.cpp`、`control_flow_emitter.cpp:123,537`、`ps2_runtime.cpp:1475-1533`。
  - 收益：降低调度循环往返（待实测）。
  - 风险：delay slot/branch 语义、嵌套调用栈边界；历史待核项 `dispatchGuestBranch`（`round2_incremental_digest.md:132` R2-50）。
  - 开关：`PS2X_EE_BLOCK_INLINE` 默认 OFF。
- **E-3 发布构建剥离注释与调试发射**
  - 做法：`m_emitInstructionComments` 在 Release 固定 false；trace/日志宏仅在 `PS2_FUNCTION_LOG_TRACKER` 下编译（对照 `function_emitter.cpp:52-54`）。
  - 文件：`code_generator.cpp`、`function_emitter.cpp`、`ps2_runtime_macros.h`。
  - 收益：减小生成源体积/编译期与代码尺寸（待实测）。
  - 风险：调试构建仍需完整注释。
  - 开关：构建期宏，无运行期回退问题。
  - 重复：未单列。
- **E-4 寄存器文件访问瘦身**
  - 做法：评估 GPR 存储从 128-bit 收窄到实际宽度（64/32-bit 槽位 + 高位旁路）；宏内联化减少换算层。
  - 文件：`ps2_runtime.h:61-103`、`ps2_runtime_macros.h` GPR 宏。
  - 收益：上下文缓存占用/访存减少（待实测）。
  - 风险：R5900 64/128-bit 写回高位语义、HI/LO/MULT1 寄存器一致性。
  - 开关：内部重构，分提交回退。
- **E-5 调度检查点/记账参数复核**
  - 做法：量化 `kGuestDispatchCycles`/`kGeneratedCheckpointCycles` 与时间片在热路径的簿记占比；按线程类型分级。
  - 文件：`ee_scheduler.h:267-273`、`EeScheduler.cpp:297,364-419`。
  - 收益：减少调度空转（待实测）。
  - 风险：抢占/中断响应延迟不得变差。
  - 开关：常量口径调整，可配置化。
- **E-6 补齐 unhandled 指令覆盖清单**
  - 做法：统计各翻译器 default 分支命中的 opcode/function，按 guest 实测缺失表排序补齐；未覆盖项显式回退而非注释空转。
  - 文件：`special/regimm/mmi/fpu/cop0/vu_translator*.cpp`。
  - 收益：减少 missing-function 回退（待实测）。
  - 风险：新翻译指令须位级回归。
  - 开关：内部。

### 2.4 给 agx 重点确认的问题（EE）

1. 函数级 C++ 发射 vs 块级直出：在本项目目标（i3-4170/HD4400 UMA）下，主要瓶颈是翻译生成代码质量还是调度/上下文开销？优先级如何排？
2. 每指令 PC 回写哪些场景是正确性必需（异常 EPC、断点、missing 回填、resume）？块内省略 PC 的安全点清单？
3. call 嵌套直接调用 vs 回中央调度的正确性边界：栈深度、中断抢占、return 路径在哪一层必须经过调度器？
4. GPR 收窄/上下文布局优化是否可行；R5900 高位写回与 VU0 内联寄存器族有哪些必须保留的语义约束？
5. 缺失函数策略：guest 代码区在什么前提下必须提供解释器/兜底，而不是仅记 missing 日志？

---

## 三、架构根本问题：当前是“模拟/解释”还是“真 recomp”

### 3.1 逐环节判定（运行期模拟/解释/分派证据）

| 环节 | 现状判定 | 证据 file:line |
|---|---|---|
| EE 指令执行 | **AOT 静态翻译为 C++ 函数**，非运行期解释；但生成函数内仍是逐指令语句序列，且保留 PC 分派/状态机 | `function_emitter.cpp:86,203-206,93-99`；`code_generator.cpp:226-264` |
| EE 调度 | **运行期模拟线程/调度**：就绪队列、时间片、抢占检查、周期记账、事件唤醒 | `EeScheduler.cpp:172-199,297-331`；`ee_scheduler.h:267-273` |
| EE 缺指令/缺函数 | **无 EE 解释器兜底**；unhandled → missing 策略 | `ps2_runtime.cpp:1275-1287,1304-1314`；各 translator default 分支 |
| EE 内存访问 | 经 host 内存宏 + `PS2Memory`/特殊地址分流；trace 为空 no-op | `ps2_runtime_macros.h:558-664`；`ps2_runtime.h:240-256` |
| VU0/VU1 微码 | **纯逐指令对解释器**：解码缓存 + 管线周期模拟 + 排队写回；无块级编译、无 native 执行体 | `ps2_vu1_core.cpp:1666-1909`；`ps2_vu1.h:201-225`；native 槽空 `core.cpp:1682-1699` |
| VU 寄存器/管线 | host 结构体模拟寄存器文件与 FMAC/FDIV/EFU/LSU/IALU/分支/XGKICK 槽位 | `ps2_vu1.h:120-192`；`core.cpp:786,1030` |
| 代码生成方式 | 离线 AOT：ELF → C++ 源 → MSVC 二次编译；**无运行期 JIT/内存内 codegen** | `ps2xRecomp/runner/main.cpp:26-43`；`ps2_recompiler.cpp:105-108` 输出 `#include` 源 |

**结论（静态判断）**：当前 EE 侧是“**静态源码移植（AOT C++）+ 运行期调度模拟**”的混合体，不是把 PS2 代码直接编译成原生机器码执行；VU 侧仍是完整解释器。所谓“recomp”目前产出的是 C++ 文本，再交给宿主编译器编译，运行期仍保留 PC 分派、线程调度、管线周期三类模拟层。

### 3.2 从“模拟”到“真 recomp → 原生执行”分阶段路线

> 每阶段可独立验证、独立回退；默认开关 OFF，不改变现有默认行为。

**阶段 S0 — 基线量化（不改变语义）**
- 产物：EE 函数/基本块/VU 微码的指令数、分派次数、调度占比、内存访存分布 profile；标注待实测。
- 做法：在调度循环、函数调用点、VU 主循环加只读计数；先出基线再谈优化。
- 风险：低；开关：`PS2X_PROFILE_*`。
- agx 拍板：性能口径（帧时间 p95/p99，对照 `round2_incremental_digest.md:26` R2-6）以哪套指标为准。

**阶段 S1 — EE 块级优化（仍走 C++ 发射，去分派/去冗余 PC）**
- 产物：E-1/E-2/E-3 落地后的生成函数：块内直跳、块尾写 PC、注释剥离。
- 验证：自检 pixel_match 与指令覆盖回归；热函数生成源对比。
- 风险：delay slot/异常/断点 PC 口径；回退开关 `PS2X_EE_BLOCK_INLINE`。
- agx 拍板：块内省略 PC 的允许场景与安全点。

**阶段 S2 — VU 块级 native 编译（解释器旁挂快路径）**
- 产物：结构校验通过的 VU 块编译为原生函数体；守卫不通过/结构不支持 → 回精确解释器；UndoLog 回滚口径（历史 R2-57，`round2_incremental_digest.md:150`）。
- 验证：VU 自检逐比特/对照；失败块自动回退计数。
- 风险：管线延迟/红旗/lane 推测等价性；入口 lane 推测与 despeculate（R2-58）。
- 开关：`PS2X_VU1_NATIVE`（现状已占位）。
- agx 拍板：块边界、可近似域（Fast VU，R2-60）、回滚粒度。

**阶段 S3 — 脱离 C++ 文本的代码生成路径（可选高风险）**
- 产物：IR 中间表示 → 直接生成原生码（内存内 codegen 或后端 IR 编译），跳过“生成 C++ 再 MSVC 编译”的二次翻译。
- 前置：S1/S2 稳定；先在单函数/单块做原型。
- 风险：最大——寄存器分配、异常点、内存模型、可维护性；本项目当前工具链无现成 JIT 后端。
- 开关：`PS2X_NATIVE_CODEGEN` 默认 OFF；回退到 AOT C++ 路径。
- agx 拍板：是否值得投入 JIT 路线；AOT 静态移植与运行期 JIT 的长期定位。

**阶段 S4 — 调度/上下文瘦身（贯穿 S1–S3）**
- 产物：检查点分级、上下文布局优化、访存宏内联；与 E-4/E-5 对应。
- 风险：抢占/中断/寄存器语义；逐项回归。

### 3.3 路线上必须保留的红线（静态盘点）

- 位级精确路径（FMAC sticky/红旗/CLIP、延迟槽、中断、COP0 状态）不得被快路径近似破坏；可近似域须显式标注（历史 R2-55/R2-60）。
- 任何 native/快路径失败必须可回退到精确解释器，不得静默丢图元或写脏 VU 内存（守卫 `safety_guards.h:27-34` 既有口径）。
- 不按游戏名/特定地址特化；优化对通用 guest 代码生效。
- 历史已否决项不重复造轮子：AVX2 对 VU1 生成代码 0% 收益、PGO -9%、`-O1` 等（`experience_digest_v2.md:74`；`round2_incremental_digest.md:22,28` R2-4/R2-7）。

### 3.4 给 agx 的架构级问题

1. 项目长期定位：继续 AOT 静态 C++ 移植 + 调度模拟，还是要引入运行期原生码生成（JIT/IR 后端）？两条路线在 i3-4170/HD4400 口径下的预期收益与成本？
2. 哪些语义必须逐比特保留（红旗/CLIP/HI-LO/延迟槽/中断/EPC），哪些允许 Fast 近似？近似边界如何验收？
3. EE 调度模拟层（线程/时间片/检查点/事件）哪些是 PS2 硬件语义必需，哪些可在原生路径上消除？
4. VU 快路径与解释器的双轨验收：对照用例、回退计数、状态一致性门槛应如何定？
5. 当前 AOT 生成 C++ 的主要代价（二次编译体积、PC 分派、上下文材料化）中，哪一项最值得先投入？

---

## 四、历史资料对照（避免重复排查）

- `experience_digest_v2.md:72`：FMA 融合 1 ulp 发散、VU `#pragma float_control(precise)`。
- `experience_digest_v2.md:74`：AVX2/VU1 0% 收益、PGO -9%、FSR1/帧延迟负收益。
- `experience_digest_v2.md:129`：上游口径“本树未含 VU1/EE 重编译器主体”——本树 recomp 目录含 EE R5900 翻译器与 AOT C++ 发射，但无 VU 微码 native 块、无运行期 JIT，与该记录需按本树源码再核。
- `round2_incremental_digest.md:14` R2-1：VU1/CPU 单核墙；`:28` R2-8：VU1/GS 线程模型；`:138` R2-51：三降级路径（AOT C++ → 块 JIT → 精确解释器）；`:140` R2-52：结构不支持留 exact；`:142` R2-53：入口守卫；`:144` R2-54：结构翻译检查；`:146` R2-55：有意丢弃状态；`:150` R2-57：UndoLog 纪律；`:152` R2-58：入口 lane 推测；`:156` R2-60：Fast VU 语义边界；`:126` R2-47：EE 自旋退化睡眠；`:132` R2-50：`dispatchGuestBranch` 跳转语义待核。
- 本轮未实测：所有“收益/占比/差距”数字均待 profiling 后回填。

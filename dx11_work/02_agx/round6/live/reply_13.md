生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 规划 PS2 硬件语义向原生代码执行的演进路径
[Agent 状态] 评估现有指令模拟器执行开销与瓶颈
[思考] 整理你的 C20 PS2 静态重编译代码文件
模型输出:
**总体架构裁决**：当前 `ps2xRecomp` + `ps2xRuntime` 本质上是**"AOT 展开的逐指令语义模拟器"**，而非真正的原生重编译执行引擎。虽然它把 R5900 指令翻译成了 C++ 函数，但受制于四重结构性瓶颈——**(1) 零售 stripped ELF 缺少静态函数表闭环导致 `missing-target` 阻塞；(2) 每条指令通过 `ctx` 指针经宏读写 128-bit 寄存器文件且夹杂 `ps2TraceGuestWrite` / `READ*` / `WRITE*` 障碍，导致编译器无法做寄存器提升；(3) `EeScheduler` 以 `32` 周期极细粒度轮询 `checkpointDue()` 并使用 C++ 异常 `EeDispatcherTransfer` 做控制权切换；(4) VU1 与未翻译路径停留在逐微指令解释**——在 i3-4170（Haswell 2C4T，DDR3-1333 UMA 20.8 GB/s）上，CPU 前端译码、L1D 转发停顿与分支/异常开销占用了绝大部分帧时间。

**硬件分级落地策略**：
- **i3-4170 立即落地且高 ROI（阶段 0 → 阶段 3）**：基线采样 → 静态函数表与 miss 回填闭环 → EE 热状态原生布局与基本块级本地寄存器提升（消去每指令 `ctx` 往返与无条件 trace）→ 热函数级原生编译与轻量返回码分发（替代热路径 C++ 异常）。全程基于 x86-64-v2 基线（SSE4.2），AVX2 仅作 CPUID.7 EBX bit5 opt-in。
- **需严格边界控制或后续工程支撑（阶段 4 → 阶段 5）**：VU0/VU1 微程序静态/缓存原生翻译（受 CLIP/MAC/STAT 标志位与双缓冲时序约束）以及异步中断/SMC 页保护/系统调用 safepoint 一致性验证。
- **明确不在弱机提前做的低 ROI 方向**：引入重型动态 JIT（LLVM/独立 x86-64 后端）、全量跨函数全局寄存器分配、周期级流水线精确模拟，以及已被证伪的方向（如 VU1 `preserve_none`、`-O1 PGO`、空闲自旋改睡眠）。

---

## ① 现状架构诊断

### 1.1 逐层"逐指令模拟"开销分布

1. **调度与控制流层（`ps2xRuntime/include/runtime/ee_scheduler.h`、`EeScheduler.cpp`）**
   - **高频检查点**：`kGeneratedCheckpointCycles = 32u` 意味着平均每 10–30 条 guest 指令就触发一次 `checkpointDue()`，涉及 `m_checkpointPending` / `m_nextDeadlineCycle` 原子检查与周期累加。即使 IOP 已按 `kIopBatchEeCycles = 2048ull` 批处理，EE 侧检查点仍过于密集。
   - **异常即跳转（`EeDispatcherTransfer`）**：`ee_scheduler.h` 明确用抛出 `EeDispatcherTransfer` 充当 `longjmp`。在 Windows x64 上，C++ 异常触发 SEH 栈展开，单次切换开销高达数千周期；更严重的是，每个被编译的 guest 函数被迫保留完整 `.pdata`/`.xdata` 展开表并在可能抛出检查点前将所有寄存器写回内存，严重挤占 Haswell 的 32KB L1I。
   - **上下文间接寻址**：`GuestThread::activeContext()` 每次按 `invocations.empty()` 分支选择 `context` 或 `invocations.back().context`，增加分发路径分支压力。

2. **状态读写层（`instruction_translator.cpp` 的 `GPR_*` / `SET_GPR_*` / `ctx->f` / `ctx->vu0_vf`）**
   - **指针别名阻止寄存器提升**：翻译出的每条语句直接操作 `ctx` 指针（如 `SET_GPR_S32(ctx, rt, ADD32(GPR_U32(ctx, rs), imm))`）。由于 `rdram`、`ctx`、`runtime` 之间缺乏无别名保证，且穿插 `READ*`/`WRITE*`/`ps2TraceGuestWrite`/`runtime->Load*` 等外部调用，C++ 编译器被迫在几乎每条 guest 指令前后都从内存加载/写回 `ctx->r[...]`，无法将高频 guest GPR 驻留在 Haswell 的 16 个 x86-64 GPR 中。
   - **128-bit 向量与 32/64-bit 标量混写停顿**：R5900 GPR 为 128-bit，但 90% 以上的 EE 标量指令只读写低 32/64 位。当 `SET_GPR_S32`/`SET_GPR_U64` 与 `GPR_VEC` 交替访问同一寄存器槽位时，Haswell 上极易触发 Store-to-Load Forwarding 失败（约 12–15 周期惩罚）与 XMM↔GPR 跨域传输延迟。

3. **访存与追踪层（`instruction_translator.cpp`）**
   - **无条件写追踪**：`genFastWrite()` 即便在 `memoryHint.hasAddress` 为真（已静态解析为普通 RDRAM 地址）时，仍无条件发射 `ps2TraceGuestWrite(...)`；128-bit 写入甚至额外发射两次 `PS2_EXTRACT_EPI64` 拆出 `_lo`/`_hi` 仅用于 trace 参数。
   - **动态地址全量检查**：`memoryHint.hasAddress` 为假时走 `READ*`/`WRITE*`，每条 load/store 都要做地址段判定（RDRAM / Scratchpad / MMIO / 镜像掩码）。`effectiveMemoryHintFor()` 留有 `// TODO disable for now` 注释，说明静态地址推导尚不稳健。

4. **翻译发射层（`code_generator.cpp` 及各 `*Translator`）**
   - **纯逐指令无状态拼接**：`CodeGenerator::translateInstruction()` 每次临时构造 `InstructionTranslator(*this)`（以及 `SpecialTranslator` 等），没有基本块级 IR、没有活性分析（liveness）、没有常量折叠或冗余符号扩展消除。
   - **异常与未处理指令退化**：`OPCODE_ADDI`/`DADDI` 每次都生成溢出判定分支与 `runtime->SignalException`；`emitUnhandledInstruction()` 直接发射 `throw std::runtime_error(...)`，遇到未实现指令直接崩溃，缺少优雅回退解释器的机制。

5. **覆盖现状划分（已翻译但仍模拟 vs 根本未翻译）**
   - **已覆盖但仍走模拟语义**：EE 标量 ALU/访存/分支、FPU（`LWC1`/`SWC1` 走 `std::memcpy`）、MMI、COP0、VU0 宏指令（全部经 `ctx` 内存往返与 helper 宏）；非对齐访存（`LWL`/`LWR`/`LDL`/`LDR`/`SWL`/`SWR`）每次做掩码移位拼接；`LL`/`SC` 显式维护 `ctx->llbit`/`ctx->lladdr`。
   - **根本未翻译 / 停留在解释器**：零售 stripped ELF 中未被 `.symtab` 或静态递归下降发现的函数（运行时命中 `missing-target`）；间接跳转表（`jr $reg`）中未在 config 预填的目标；动态加载的覆盖段（overlay）与自修改代码（SMC）；VU1 微程序（`ps2_vu1_core.cpp` 逐微指令解释执行）。

### 1.2 与"真正静态重编译 → 原生执行"的差距清单

| 维度 | 现状（HEAD） | 目标（原生执行） | 核心差距 |
| :--- | :--- | :--- | :--- |
| 函数边界识别 | 依赖 ELF 符号表与手工 config | 入口+导出+线性扫描/序言启发式+调用图+运行期 miss 回填 | stripped ELF 无闭环，大量 `missing-target` |
| 跨函数与间接跳转 | 查静态表，miss 即停机/告警 | 静态表 + 动态分发缓存（IC）+ 解释器无缝兜底 + 离线重编译回填 | 缺少统一函数表条目 ABI 与回填工作流 |
| 状态原生布局 | 单一庞大 `R5900Context`，无冷热分层 | 热区（低 64-bit GPR / PC / 周期计数 / FPR）缓存行对齐，冷区（高 64-bit / CP0 / LL）分离 | L1D 缓存行污染 + 128-bit 转发停顿 |
| 寄存器映射 | 每指令读写 `ctx->r[i]` | 基本块/函数级本地 shadow 寄存器 + 活性分析惰性写回 | 编译器受指针别名束缚无法寄存器分配 |
| 异常/中断/异步点 | 每 32 周期检查 + `throw EeDispatcherTransfer` | 基本块回边/函数尾 safepoint + 轻量状态码返回，周期预算下沉 | SEH 展开开销大、阻止内联与寄存器驻留 |
| 自修改代码（SMC） | 无系统化页校验 | RDRAM 代码页版本号/写屏障检测，失效即退回解释器或重译 | 覆盖段/解压代码会执行陈旧原生代码 |
| 库与系统调用边界 | 直接穿透进 runtime helper | 显式 ABI 边界：仅在 SYSCALL/HLE 入口同步活跃寄存器，其余保持原生 | 每次 helper 调用都像全量上下文屏障 |

---

## ② 分阶段落地路线

所有阶段均遵循**默认关闭、双路径并存、随时可回退到现有解释/模拟路径**的红线。

### 阶段 0：现状基线存档（只观测、不改行为）
- **目标**：量化当前热路径开销（调度循环、检查点、访存宏、trace、VU1 解释、missing-target 分布），建立无回归验证基线。
- **可验证产物 / 接口**：`RecompBaselineMetrics` 计数结构与 JSON/CSV 导出报告；`MissingTargetRecord` 离线落盘日志（记录来源 PC、目标 PC、调用次数、前序指令特征，不做任何游戏名/地址特化）。
- **补丁落点**：`ps2xRuntime/include/runtime/recomp_native_abi.h`（新增指标结构）、`ps2xRuntime/src/lib/ee_scheduler.cpp`（在 `run()`、`checkpointDue()`、`EeDispatcherTransfer` 捕获处打点）、`ps2xRuntime/src/lib/ps2_runtime.cpp`（在函数表查找 miss 处记录）、`ps2xRuntime/src/lib/ps2_vu1_core.cpp`（记录 VU1 微程序 PC 热点与微指令执行总数）。
- **最小可验证补丁与前置依赖**：无前置依赖。先加 `PS2X_RECOMP_PROFILE=1` 控制的原子计数与退出转储，跑通 1 次标准启动/场景即可拿到完整热点占比。
- **验收口径**：开关关闭时帧时间与指令序列零变化（误差 `< 0.5%`）；开启时输出完整热点占比表与按频次排序的 `missing-target` 清单。
- **回退方式**：`RecompNativeConfig::enableProfile = false` / `PS2X_RECOMP_PROFILE=0`（默认 `0`）。
- **i3-4170 / HD4400 预期收益与风险**：收益为定位真实瓶颈（避免盲改）；风险为若每指令打点会扭曲微架构时序，因此只允许在函数入口/调度器切换/VU1 kick 边界采样。

### 阶段 1：函数边界与静态函数表闭环
- **目标**：解决零售 stripped ELF 无符号表导致的 `missing-target` 阻塞，形成"静态发现 → 运行期 miss 采集 + 解释器兜底 → 离线增量重编译回填"的通用闭环。
- **可验证产物 / 接口**：
  - 静态发现器：基于 ELF 入口点、`JAL`/尾调用目标、`addiu $sp, $sp, -N` + `sd/sq $ra` 通用序言扫描、以及只读段跳转表模式（`sltiu` + `sll` + `lw` + `jr`）自动提取候选函数与 `JumpTable`。
  - 统一 `RecompFunctionEntry` 静态表（按 guest 地址有序数组 + 开放寻址哈希缓存）。
  - 运行期 miss 解释器回退：当 `lookup(pc)` 未命中且开启闭环模式时，记录 `MissingTargetRecord` 并自动转入 EE 解释器执行至返回或命中下一个已编译函数，而不是直接失败。
- **补丁落点**：`ps2xRecomp/src/lib/ps2_recompiler.cpp`（新增通用序言/调用图分析 pass）、`ps2xRecomp/src/lib/code_generator.cpp`（`emitUnhandledInstruction` 支持解释器回退发射）、`ps2xRecomp/src/lib/Emitters/function_table_emitter.cpp`（输出 `RecompFunctionEntry` 表）、`ps2xRuntime/src/lib/ps2_runtime.cpp`（miss 捕获与解释器桥接）。
- **最小可验证补丁与前置依赖**：依赖阶段 0 的 `MissingTargetRecord`。先落"离线 miss 日志导入 `ps2xRecomp` 作为额外种子地址 + `emitUnhandledInstruction` 软回退"，即可在不手写地址表的前提下打通二次重编译。
- **验收口径**：二次重编译后同一运行路径的 `missing-target` 命中次数下降 `>= 95%`；任何未知目标均能通过解释器无崩溃推进。
- **回退方式**：`RecompNativeConfig::enableClosedLoopTable = false` / `PS2X_RECOMP_CLOSED_LOOP=0`（默认 `0`，沿用旧表与旧报错）。
- **i3-4170 / HD4400 预期收益与风险**：
  - 收益：从"无法跑通/频繁回退"变为稳定执行静态编译代码，消除大量解释器退化。
  - 风险：数据段误判为代码导致错误翻译。防护：只扫描可执行段（`PF_X`），校验指令合法性密度，遇到非法编码立即终止当前候选函数并标记为解释器执行。
  - 弱机不必提前做：复杂的跨过程指针流全程序别名分析（离线编译耗时过长，先用通用序言+运行期种子回填性价比最高）。

### 阶段 2：EE 状态原生映射与去模拟化发射
- **目标**：消除"每条指令通过 `ctx` 指针读写 128-bit 寄存器 + 无条件 trace + 冗余辅助调用"的模拟开销，让编译器能将热点 guest 寄存器提升到 x86-64 原生寄存器。
- **可验证产物 / 接口**：
  - `EeNativeState`（冷热分离：低 64-bit `gpr_lo[32]` 与高 64-bit `gpr_hi[32]` 分离存储，64 字节对齐，标量指令仅操作 `uint64_t`/`int32_t`，MMI/LQ/SQ 按需同步高低 64-bit）。
  - 翻译器新增基本块级本地寄存器缓存（shadow locals）：在块入口将本块用到的活跃 GPR 载入局部 `uint64_t rN`，块内全原生 C++ 运算，仅在块出口/helper 边界写回脏寄存器。
  - `genFastWrite` 受开关控制去除非调试构建的 `ps2TraceGuestWrite` 与 128-bit 拆 lane 开销；`rdram` 基址作为 `__restrict` 局部指针传入，普通 RDRAM 访问改用单次位掩码 `addr & 0x01FFFFFFu`（仅当静态证明非 MMIO/非 Scratchpad，否则走慢路径检查）。
- **补丁落点**：`ps2xRuntime/include/runtime/recomp_native_abi.h`（`EeNativeState` 与 `syncFromR5900`/`syncToR5900`）、`ps2xRecomp/include/ps2recomp/recomp_pipeline_config.h`（发射配置）、`ps2xRecomp/src/lib/instruction_translator.cpp`（`genFastWrite` 去无条件 trace、原生标量运算发射）、`ps2xRecomp/src/lib/Emitters/function_emitter.cpp`（基本块级局部 shadow 寄存器加载与脏写回）。
- **最小可验证补丁与前置依赖**：可独立于阶段 1 率先验证。最小补丁为：**补丁 1（关闭热路径 `ps2TraceGuestWrite`）+ 函数内 `uint8_t * __restrict rdram_base` 局部化**，立即可测 L1D 与指令数下降。
- **验收口径**：与旧路径在相同输入序列下逐帧/逐关键点 `R5900Context` 寄存器与 RDRAM 哈希完全一致；单函数生成的 x86-64 汇编中，基本块内部对 `ctx` 的内存读写次数下降 `>= 60%`。
- **回退方式**：`RecompNativeConfig::enableNativeState = false` / `PS2X_RECOMP_NATIVE_STATE=0`；翻译器端 `PS2X_EMIT_DISABLE_TRACE=0`（默认保留旧行为）。
- **i3-4170 / HD4400 预期收益与风险**：
  - 收益：**i3-4170 上单阶段最高 ROI**，预计 EE CPU 密集型帧时间降低 **30%–50%**（DDR3-1333 UMA 带宽宝贵，减少 L1D/内存写回直接释放核显与 CPU 共享带宽）。
  - 风险：高 64-bit 与低 64-bit 视图不同步（例如 `LQ` 写入 128-bit 后紧跟标量读，或标量写后紧跟 `SQ`/`MMI`）。防护：在块级维护 `dirty_hi_mask` 位图，凡 128-bit 指令前后自动做高低位合流，且保持与 `R5900Context` 的逐指令对照测试模式（Shadow Diff）。
  - 弱机不必提前做：强制 AVX2 256-bit 打包多个 GPR（i3-4170 虽支持 AVX2，但 256-bit 频降与跨域开销在标量 EE 代码上反而是负优化，坚持 x86-64-v2 + SSE4.2）。

### 阶段 3：热路径函数级原生编译与轻量分发
- **目标**：消除 `EeDispatcherTransfer` 异常开销与过密的 32 周期检查点，建立函数级惰性上下文保存/恢复与无异常返回码分发机制。
- **可验证产物 / 接口**：
  - 新函数签名：`EeDispatchStatus fn(EeNativeState * __restrict state, uint8_t * __restrict rdram, PS2Runtime *runtime)`，返回 `EeDispatchStatus`（`Continue` / `Yield` / `IndirectJump` / `Syscall` / `FallbackInterpreter` / `Exception`），取代热路径 `throw EeDispatcherTransfer{}`。
  - **检查点下沉**：将 `checkpointDue()` 从每 32 周期改为**仅在函数循环回边（back-edge）与函数调用前**检查，且先扣减 `state->cyclesRemaining` 局部递减计数器（单条 `sub + jle`），仅当归零（默认预算 `512`–`2048` 周期，对齐 `kIopBatchEeCycles`）才进入 `EeScheduler` 慢路径。
  - **惰性上下文保存与延迟槽精确化**：仅在返回非 `Continue` 或调用可能触发调度的 SYSCALL 时，才把本地 shadow 寄存器刷回 `EeNativeState`；延迟槽指令在分支条件求值后、跳转前以临时变量保存分支判定结果，避免延迟槽改写比较源寄存器导致语义错误；`$ra` 写入严格遵循链接地址 `pc + 8`；整数溢出（`ADDI`/`ADD`/`SUB`）保留精确判定但标记 `[[unlikely]]`。
- **补丁落点**：`ps2xRecomp/src/lib/Emitters/function_emitter.cpp`、`ps2xRecomp/src/lib/Emitters/control_flow_emitter.cpp`、`ps2xRuntime/include/runtime/ee_scheduler.h`、`ps2xRuntime/src/lib/ee_scheduler.cpp`（主循环支持无异常 `EeDispatchStatus` 分发，同时保留 `try/catch (const EeDispatcherTransfer &)` 兼容旧函数）。
- **最小可验证补丁与前置依赖**：依赖阶段 2 的 `EeNativeState`。先在 `EeScheduler::run()` 外层增加 `EeDispatchStatus` 分发分支，并把新签名仅应用于阶段 0 统计出的 Top-N 无异常热叶子函数验证。
- **验收口径**：热路径 `EeDispatcherTransfer` 抛出次数下降 `>= 90%`；线程抢占、VSync 回调、Alarm 与信号量唤醒行为与旧调度器一致；双路径对比无死锁/时序漂移。
- **回退方式**：`RecompNativeConfig::enableFastDispatch = false` / `PS2X_RECOMP_FAST_DISPATCH=0`（默认 `0`，走旧 `EeDispatcherTransfer` 路径）。
- **i3-4170 / HD4400 预期收益与风险**：
  - 收益：进一步降低 EE 调度与控制流开销 **15%–30%**，同时显著缩小生成二进制体积（减少 `.pdata`/`.xdata` 与冷展开路径），提升 Haswell L1I 命中率。
  - 风险：检查点粒度从 32 周期放宽到 512–2048 周期，可能导致对紧耦合 DMA/INTC 轮询敏感的循环延迟响应。防护：MMIO 读循环（`inst.isMmio`）强制保留小粒度周期扣除与 safepoint。
  - 弱机不必提前做：跨函数尾调用直接汇编跳板（x64 Windows ABI 下强行跨函数汇编跳转易破坏栈对齐与调试体验，保持 C++ 尾调用/小步 trampoline 即可）。

### 阶段 4：VU 子系统原生映射与编译（VU0 / VU1）
- **目标**：打破 `ps2_vu1_core.cpp` 逐微指令解释瓶颈，将 VU0/VU1 向量状态原生映射到 16 字节对齐 SSE 寄存器数组，并对热微程序块实施静态/缓存原生翻译（微程序指令流 → 原生函数/SSE 批处理）。
- **可验证产物 / 接口**：
  - `VuNativeState`：`alignas(16) __m128 vf[32]`、`alignas(16) __m128 acc`、`uint16_t vi[16]`、独立标志寄存器（`mac_flags`、`status_flags`、`clip_flags`）及双缓冲 `xgkick` 状态。
  - `VuCompilePolicy`：按微程序哈希（基于 VU1 MicroMem 内容哈希，非地址硬编码）缓存翻译后的微程序块；**严格区分精确模式与 Fast VU 近似边界**：
    - **可安全原生化（SSE4.2 基线）**：`ADD`/`SUB`/`MUL`/`MADD`/`MSUB` 向量运算、`LQ`/`SQ`、循环内无标志读取的 `MAC`/`STAT` 惰性计算（死标志消除：若后续微指令在下次覆盖前不读 `MAC`/`STAT`，跳过标志更新）。
    - **Fast VU 近似边界（默认关，仅显式 opt-in）**：忽略非规范化数（denormal）与部分 NaN/溢出钳位差异；**严禁默认省略 `CLIP` 标志**——凡微程序包含 `CLIP` + `FCAND`/`FCOR`/`FCSET`/`FCGET` 指令链，必须完整维护 24-bit `clip_flags` 移位历史，不得简化。
- **补丁落点**：`ps2xRuntime/include/runtime/recomp_native_abi.h`（`VuNativeState` / `VuCompilePolicy`）、`ps2xRecomp/src/lib/Translators/vu_translator.cpp`（VU0 宏指令直接发射 SSE 原生运算）、`ps2xRuntime/src/lib/ps2_vu1_core.cpp`（引入微程序块哈希缓存与原生执行入口，未命中或含复杂自修改微码时回退现有解释循环）。
- **最小可验证补丁与前置依赖**：VU0 宏指令原生化可与阶段 2 同步；VU1 微程序块翻译依赖阶段 0 的 VU1 热点统计与阶段 2 的内存对齐规范。先做"VU1 微程序热点哈希识别 + 死 MAC/STAT 标志消除的块级原生执行"，不做 Fast VU 近似。
- **验收口径**：与现有 `ps2_vu1_core.cpp` 逐 XGKICK 提交的 GIF 包字节级一致（精确模式下零差异；Fast VU 模式下几何坐标误差 `< 1e-4` 且无裁剪爆面）。
- **回退方式**：`RecompNativeConfig::enableNativeVu = false` / `PS2X_RECOMP_NATIVE_VU=0`；`RecompNativeConfig::enableFastVuApprox = false` / `PS2X_RECOMP_FAST_VU=0`（默认均 `0`）。
- **i3-4170 / HD4400 预期收益与风险**：
  - 收益：对重度依赖 VU1 顶点变换/蒙皮的场景，CPU 端 VU1 耗时可降低 **40%–70%**（SSE 4-wide `float` 与 VU 128-bit `vf` 1:1 对应，极契合 Haswell 双 128-bit FMA/SSE 吞吐，且不触碰被证伪的 `preserve_none`）。
  - 风险：VU1 上/下微指令（Upper/Lower）存在 1 周期寄存器读后写（pipeline stall / 同周期读写旧值）与延迟槽语义，翻译时若未缓存源操作数会导致矩阵乘法错乱。防护：每对 Upper+Lower 微指令统一先读入临时 `__m128` 源变量，再统一写回目标 `vf`/`vi`。
  - 弱机不必提前做：将 VU1 卸载到 Compute Shader（HD4400 带宽与 GL4.3/DX11 驱动同步开销远大于 i3-4170 本地 SSE 执行，且会与 GS 抢占 20.8 GB/s UMA 带宽）。

### 阶段 5：异步/中断/异常/SMC/系统调用原生插入点与一致性校验
- **目标**：补齐完整硬件语义闭环，确保原生编译代码在覆盖段解压（SMC）、异步中断（VBlank/DMAC/Alarm）、浮点/整数异常与 HLE/SYSCALL 边界下绝不静默出错。
- **可验证产物 / 接口**：
  - **SMC 页版本号机制**：将 32MB RDRAM 按 4KB 划分为 8192 页，维护 `uint32_t codePageVersion[8192]` 与 `uint8_t codePageHasNative[8192]`。静态编译函数注册时标记其覆盖的页；任何写向已标记代码页的 `Store`/DMA 传输递增版本号；原生函数入口仅做单次 `if (state->codePageVersion[page] != expectedVer) [[unlikely]] return EeDispatchStatus::FallbackInterpreter;` 检查。
  - **统一 Safepoint**：在循环回边、SYSCALL 入口、MMIO 访问后插入统一 safepoint 检查 `if (state->cyclesRemaining <= 0 || state->asyncFlags != 0)`，将本地寄存器刷回 `EeNativeState` 后交还 `EeScheduler` 处理中断/Alarm/抢占。
  - **Shadow Diff 一致性校验器**：调试开关下按固定步长将原生执行结果与旧解释器路径比对 GPR/FPR/PC/内存校验和，发现首个分歧点立即转储并自动把该函数降级到解释器。
- **补丁落点**：`ps2xRuntime/include/runtime/recomp_native_abi.h`（SMC 页表与 safepoint 标志）、`ps2xRuntime/src/lib/ee_scheduler.cpp`（异步事件置位 `asyncFlags`）、`ps2xRuntime/src/lib/ps2_runtime.cpp`（DMA/Store 写代码页递增版本号 + 自动降级逻辑）。
- **最小可验证补丁与前置依赖**：依赖阶段 1–4 全部落地。先上 SMC 页版本号检查（仅 8KB/32KB 极小数组，完全驻留 Haswell L1D/L2）与单函数自动降级机制。
- **验收口径**：构造自修改代码/覆盖段覆写测试用例，写后首次跳入该地址 100% 命中版本失配并安全回退解释器；开启 Shadow Diff 跑完标准测试序列零未捕获分歧。
- **回退方式**：`RecompNativeConfig::enableSafepoints = false` / `PS2X_RECOMP_SAFEPOINTS=0`、`PS2X_RECOMP_SHADOW_DIFF=0`（默认均 `0`）。
- **i3-4170 / HD4400 预期收益与风险**：
  - 收益：保障长期稳定性与跨游戏通用性，彻底杜绝"为了修某个覆盖段去硬编码地址"的违规做法。
  - 风险：使用 Windows `VirtualProtect` 做页保护陷阱（SEH `PAGE_READONLY`）在 DMA 频繁写邻近数据页时会引发高昂内核态异常开销。**在 i3-4170 上应优先采用用户态页版本号数组（软件写屏障仅对非局部栈写入生效），而非高频内核页故障**。

---

## ③ 接口与回退口径

### 3.1 阶段间共用接口与配置定义（完整头文件）

=== FILE: ps2xRuntime/include/runtime/recomp_native_abi.h ===
```h
#pragma once

#include "ps2_runtime.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <immintrin.h>

namespace ps2runtime
{
    // RDRAM 总容量 32MB，按 4KB 分页用于阶段 5 的用户态 SMC 页版本追踪
    static constexpr uint32_t kRdramSizeBytes = 32u * 1024u * 1024u;
    static constexpr uint32_t kSmcPageShift = 12u;
    static constexpr uint32_t kSmcPageSize = 1u << kSmcPageShift;
    static constexpr uint32_t kSmcPageCount = kRdramSizeBytes >> kSmcPageShift;

    // 阶段 0~5 统一功能开关：所有新路径默认关闭，确保默认行为与现有保守口径完全一致
    struct RecompNativeConfig
    {
        // 阶段 0：开启热路径与 missing-target 基线统计（env: PS2X_RECOMP_PROFILE，默认 0）
        bool enableProfile = false;
        // 阶段 1：开启静态函数表闭环与 miss 自动回退解释器（env: PS2X_RECOMP_CLOSED_LOOP，默认 0）
        bool enableClosedLoopTable = false;
        // 阶段 2：开启 EE 原生状态布局与基本块级本地寄存器提升（env: PS2X_RECOMP_NATIVE_STATE，默认 0）
        bool enableNativeState = false;
        // 阶段 3：开启无异常 EeDispatchStatus 快速分发（env: PS2X_RECOMP_FAST_DISPATCH，默认 0）
        bool enableFastDispatch = false;
        // 阶段 4：开启 VU0/VU1 原生 SSE 映射与微程序块缓存（env: PS2X_RECOMP_NATIVE_VU，默认 0）
        bool enableNativeVu = false;
        // 阶段 4：开启 Fast VU 近似（仅显式 opt-in，仍强制保留 CLIP 标志）（env: PS2X_RECOMP_FAST_VU，默认 0）
        bool enableFastVuApprox = false;
        // 阶段 5：开启 SMC 页版本检查与异步 safepoint（env: PS2X_RECOMP_SAFEPOINTS，默认 0）
        bool enableSafepoints = false;
        // 阶段 5：开启原生路径 vs 旧路径 Shadow Diff 校验（env: PS2X_RECOMP_SHADOW_DIFF，默认 0）
        bool enableShadowDiff = false;
        // 阶段 3：单次原生切片周期预算，默认与 EeScheduler::kIopBatchEeCycles 对齐（env: PS2X_RECOMP_SLICE_CYCLES，默认 2048）
        int32_t nativeSliceCycles = 2048;
        // 硬件能力探针：仅当 CPUID.7 EBX bit5 支持且显式允许时启用 AVX2（env: PS2X_RECOMP_ALLOW_AVX2，默认 0）
        bool allowAvx2OptIn = false;
    };

    inline bool ReadEnvFlag(const char *name, bool defaultValue) noexcept
    {
        const char *val = std::getenv(name);
        if (!val || val[0] == '\0')
        {
            return defaultValue;
        }
        return (val[0] == '1' || val[0] == 't' || val[0] == 'T' || val[0] == 'y' || val[0] == 'Y');
    }

    inline int32_t ReadEnvInt32(const char *name, int32_t defaultValue, int32_t minValue, int32_t maxValue) noexcept
    {
        const char *val = std::getenv(name);
        if (!val || val[0] == '\0')
        {
            return defaultValue;
        }
        char *endPtr = nullptr;
        const long parsed = std::strtol(val, &endPtr, 10);
        if (endPtr == val)
        {
            return defaultValue;
        }
        if (parsed < minValue)
        {
            return minValue;
        }
        if (parsed > maxValue)
        {
            return maxValue;
        }
        return static_cast<int32_t>(parsed);
    }

    // 运行时统一读取落点：在 PS2Runtime 初始化阶段调用一次并缓存，避免热路径访问 getenv
    inline RecompNativeConfig LoadRecompNativeConfigFromEnv() noexcept
    {
        RecompNativeConfig cfg{};
        cfg.enableProfile = ReadEnvFlag("PS2X_RECOMP_PROFILE", false);
        cfg.enableClosedLoopTable = ReadEnvFlag("PS2X_RECOMP_CLOSED_LOOP", false);
        cfg.enableNativeState = ReadEnvFlag("PS2X_RECOMP_NATIVE_STATE", false);
        cfg.enableFastDispatch = ReadEnvFlag("PS2X_RECOMP_FAST_DISPATCH", false);
        cfg.enableNativeVu = ReadEnvFlag("PS2X_RECOMP_NATIVE_VU", false);
        cfg.enableFastVuApprox = ReadEnvFlag("PS2X_RECOMP_FAST_VU", false);
        cfg.enableSafepoints = ReadEnvFlag("PS2X_RECOMP_SAFEPOINTS", false);
        cfg.enableShadowDiff = ReadEnvFlag("PS2X_RECOMP_SHADOW_DIFF", false);
        cfg.nativeSliceCycles = ReadEnvInt32("PS2X_RECOMP_SLICE_CYCLES", 2048, 32, 65536);
        cfg.allowAvx2OptIn = ReadEnvFlag("PS2X_RECOMP_ALLOW_AVX2", false);
        return cfg;
    }

    // 阶段 3：替代热路径 EeDispatcherTransfer 异常的轻量分发返回码
    enum class EeDispatchStatus : uint8_t
    {
        Continue = 0,            // 正常返回调用者，无需调度切换
        Yield = 1,               // 时间片耗尽或异步中断挂起，返回 EeScheduler 慢路径
        IndirectJump = 2,        // 需要通过运行时分发目标 state->pc
        Syscall = 3,             // 触发 SYSCALL / HLE 边界
        FallbackInterpreter = 4, // SMC 失效、未实现指令或校验分歧，退回解释器执行
        Exception = 5,           // 精确整数溢出/地址异常等，交由运行时异常处理
        Halt = 6,                // 收到停止请求
    };

    // 异步 safepoint 标志位（阶段 5）
    enum EeAsyncFlag : uint32_t
    {
        kAsyncNone = 0u,
        kAsyncIrqPending = 1u << 0,
        kAsyncPreemptRequested = 1u << 1,
        kAsyncStopRequested = 1u << 2,
        kAsyncSmcInvalidated = 1u << 3,
    };

    // 阶段 2：EE 热/冷分离的原生状态布局（64 字节缓存行对齐，减少 Haswell L1D 跨行与转发停顿）
    struct alignas(64) EeNativeState
    {
        // 热区 1：32 个 GPR 的低 64 位，供绝大多数标量整数/地址运算直接访问，避免 128-bit 拆装
        alignas(64) uint64_t gprLo[32]{};
        // 热区 2：控制流、周期预算与异步 safepoint 标志（紧邻 GPR 放在同一邻近缓存行）
        uint32_t pc = 0;
        int32_t cyclesRemaining = 0;
        uint32_t asyncFlags = kAsyncNone;
        uint32_t pendingExceptionCode = 0;
        uint64_t hiLo[2]{};   // LO / HI 低 64 位
        uint64_t hiLo1[2]{};  // LO1 / HI1（R5900 双乘加流水线）
        uint32_t sa = 0;      // MMI 移位量寄存器
        uint32_t fcr31 = 0;   // FPU 控制/状态寄存器

        // 热区 3：32 个单精度 FPU 寄存器（4 字节连续，适配标量 SSE）
        alignas(64) float fpr[32]{};
        float fpuAcc = 0.0f;

        // 冷区：128-bit GPR 高 64 位（仅 LQ/SQ/MMI 访问；bit i 为 1 表示高 64 位与 gprLo[i] 已同步）
        alignas(64) uint64_t gprHi[32]{};
        uint32_t gprHiValidMask = 0xFFFFFFFFu;
        uint32_t llbit = 0;
        uint32_t lladdr = 0;
        uint32_t reserved0 = 0;

        // 指向外部共享的 SMC 页版本数组（只读指针，长度 kSmcPageCount）
        const uint32_t *codePageVersions = nullptr;
        // 回指既有 R5900Context，用于慢路径/SYSCALL/解释器回退时的双向同步
        R5900Context *legacyCtx = nullptr;
    };

    // 阶段 4：VU0/VU1 原生 SSE 状态布局与编译策略
    struct alignas(64) VuNativeState
    {
        alignas(16) __m128 vf[32]{};
        alignas(16) __m128 acc{};
        uint16_t vi[16]{};
        float q = 1.0f;
        float p = 0.0f;
        float i = 0.0f;
        float r = 1.0f;
        uint32_t macFlags = 0;
        uint32_t statusFlags = 0;
        // 严格保留 24-bit CLIP 移位历史，Fast VU 亦不得省略
        uint32_t clipFlags = 0;
        uint32_t microPc = 0;
        uint32_t xgkickAddr = 0;
        uint8_t running = 0;
        uint8_t pad[3]{};
    };

    struct VuCompilePolicy
    {
        bool enableNativeMicroBlocks = false;
        bool enableDeadMacStatusElision = true;  // 仅当后续无读取时省略 MAC/STAT 更新
        bool enableFastVuApprox = false;         // 默认关：允许放宽非规范化数/溢出钳位
        bool forceExactClipFlags = true;         // 红线：始终精确维护 24-bit CLIP 标志
        uint32_t minKickHotThreshold = 4u;       // 同一微程序哈希被执行达到阈值后再缓存编译
    };

    // 原生编译函数统一入口签名（阶段 3）
    using RecompNativeFn = EeDispatchStatus (*)(EeNativeState * __restrict state,
                                                uint8_t * __restrict rdram,
                                                PS2Runtime *runtime);

    // 阶段 1/3/5 共用函数表条目
    enum class RecompFnTier : uint8_t
    {
        LegacySimulated = 0, // 现有 ps2xRecomp 生成函数（走 R5900Context）
        NativeEe = 1,        // 阶段 2/3 原生状态 + 无异常返回码函数
        InterpreterOnly = 2, // 因 SMC/校验失败/非法指令被永久或临时降级到解释器
    };

    struct RecompFunctionEntry
    {
        uint32_t guestEntry = 0;         // guest 虚拟起始地址
        uint32_t guestSizeBytes = 0;     // 静态估计函数字节长度
        uint32_t startSmcPage = 0;       // 起始 SMC 页号 (guestEntry >> 12)
        uint32_t expectedPageVersion = 0;// 编译期/注册期记录的页版本号
        RecompFnTier tier = RecompFnTier::LegacySimulated;
        uint8_t hasMmioLoop = 0;         // 是否包含 MMIO 轮询（是则缩小检查点步长）
        uint8_t reserved[2]{};
        RecompNativeFn nativeEntry = nullptr;
        void *legacyEntry = nullptr;     // 兼容现有函数表指针，零改动旧路径
        uint64_t callCount = 0;          // 阶段 0/3 热点统计
    };

    // 阶段 0：基线遥测与 missing-target 记录
    struct MissingTargetRecord
    {
        uint32_t callerPc = 0;
        uint32_t targetPc = 0;
        uint32_t hitCount = 0;
        uint32_t reasonFlags = 0; // bit0: indirect jr, bit1: jalr, bit2: unmapped overlay
    };

    struct RecompBaselineMetrics
    {
        std::atomic<uint64_t> eeCheckpoints{0};
        std::atomic<uint64_t> eeDispatcherThrows{0};
        std::atomic<uint64_t> eeFastDispatches{0};
        std::atomic<uint64_t> missingTargetHits{0};
        std::atomic<uint64_t> interpreterFallbacks{0};
        std::atomic<uint64_t> smcInvalidations{0};
        std::atomic<uint64_t> vu1MicroInstructions{0};
        std::atomic<uint64_t> vu1NativeBlockHits{0};
    };
} // namespace ps2runtime
```

=== FILE: ps2xRecomp/include/ps2recomp/recomp_pipeline_config.h ===
```h
#pragma once

#include <cstdint>
#include <cstdlib>

namespace ps2recomp
{
    // 翻译器代码生成分级（默认 Legacy，保证现有输出逐字节兼容）
    enum class RecompEmitTier : uint8_t
    {
        LegacyPerInstruction = 0, // 现状：逐指令 ctx 宏 + 无条件 trace + throw
        NativeBlockLocal = 1,     // 阶段 2：去无条件 trace + 基本块局部 shadow 寄存器
        NativeFastDispatch = 2,   // 阶段 3：EeNativeState + EeDispatchStatus 无异常分发
    };

    struct RecompTranslatorConfig
    {
        // 代码生成级别（env: PS2X_RECOMP_EMIT_TIER，默认 0 = LegacyPerInstruction）
        RecompEmitTier emitTier = RecompEmitTier::LegacyPerInstruction;
        // 是否在 FAST_WRITE 路径省略 ps2TraceGuestWrite（env: PS2X_EMIT_DISABLE_TRACE，默认 0 = 保留旧行为）
        bool disableFastWriteTrace = false;
        // 未实现指令是否发射软回退解释器而非 throw std::runtime_error（env: PS2X_EMIT_FALLBACK_UNHANDLED，默认 0）
        bool fallbackUnhandledToInterpreter = false;
        // 是否启用通用序言/调用图静态函数发现补全（env: PS2X_RECOMP_AUTO_DISCOVER_FUNCS，默认 0）
        bool enableAutoFunctionDiscovery = false;
    };

    inline bool ReadTranslatorEnvFlag(const char *name, bool defaultValue) noexcept
    {
        const char *val = std::getenv(name);
        if (!val || val[0] == '\0')
        {
            return defaultValue;
        }
        return (val[0] == '1' || val[0] == 't' || val[0] == 'T' || val[0] == 'y' || val[0] == 'Y');
    }

    // 翻译器侧配置读取落点：在 CodeGenerator / PS2Recompiler 初始化时加载一次
    inline RecompTranslatorConfig LoadRecompTranslatorConfigFromEnv() noexcept
    {
        RecompTranslatorConfig cfg{};
        const char *tierEnv = std::getenv("PS2X_RECOMP_EMIT_TIER");
        if (tierEnv && tierEnv[0] != '\0')
        {
            const int parsed = std::atoi(tierEnv);
            if (parsed == 1)
            {
                cfg.emitTier = RecompEmitTier::NativeBlockLocal;
            }
            else if (parsed >= 2)
            {
                cfg.emitTier = RecompEmitTier::NativeFastDispatch;
            }
        }
        cfg.disableFastWriteTrace = ReadTranslatorEnvFlag("PS2X_EMIT_DISABLE_TRACE", false);
        cfg.fallbackUnhandledToInterpreter = ReadTranslatorEnvFlag("PS2X_EMIT_FALLBACK_UNHANDLED", false);
        cfg.enableAutoFunctionDiscovery = ReadTranslatorEnvFlag("PS2X_RECOMP_AUTO_DISCOVER_FUNCS", false);
        return cfg;
    }
} // namespace ps2recomp
```

### 3.2 最小可验证函数级补丁（严格对齐现状源码签名）

#### 补丁 1（阶段 2 最小增量）：消除 `FAST_WRITE` 热路径无条件 trace 与 128-bit 拆 lane 开销
- **落点**：`ps2xRecomp/src/lib/instruction_translator.cpp`，匿名命名空间内的 `genFastWrite` 函数（替换原完整函数体；在文件顶部 `#include "ps2recomp/recomp_pipeline_config.h"`）。
- **配置与默认值**：`PS2X_EMIT_DISABLE_TRACE` 默认 `0`（保持现有 `ps2TraceGuestWrite` 行为）；置 `1` 后仅发射 `FAST_WRITE*`。

```cpp
// 落点：ps2xRecomp/src/lib/instruction_translator.cpp -> 匿名命名空间 genFastWrite（完整替换）
std::string genFastWrite(int width, uint32_t address, const std::string &val)
{
    // 静态缓存环境变量，避免每条写指令重复调用 getenv
    static const bool kDisableTrace = LoadRecompTranslatorConfigFromEnv().disableFastWriteTrace;
    const std::string addr = addressLiteral(address);

    if (width == 128)
    {
        if (kDisableTrace)
        {
            // 原生热路径：省去两次 PS2_EXTRACT_EPI64 跨寄存器提取与外部 trace 函数调用障碍
            return fmt::format("FAST_WRITE128({}, ({}))", addr, val);
        }
        return fmt::format(
            "do {{ __m128i _value = ({}); "
            "const uint64_t _lo = static_cast<uint64_t>(PS2_EXTRACT_EPI64_0(_value)); "
            "const uint64_t _hi = static_cast<uint64_t>(PS2_EXTRACT_EPI64_1(_value)); "
            "ps2TraceGuestWrite(rdram, {}, 16u, _lo, _hi, \"WRITE128\", ctx); "
            "FAST_WRITE128({}, _value); }} while (0)",
            val, addr, addr);
    }

    const std::string valueType = memoryValueType(width);
    if (kDisableTrace)
    {
        // 原生热路径：直接发射定宽写，允许编译器在基本块内保留寄存器值
        return fmt::format("FAST_WRITE{}({}, static_cast<{}>({}))", width, addr, valueType, val);
    }
    return fmt::format(
        "do {{ {} _value = static_cast<{}>({}); "
        "ps2TraceGuestWrite(rdram, {}, {}u, _value, 0u, \"WRITE{}\", ctx); "
        "FAST_WRITE{}({}, _value); }} while (0)",
        valueType, valueType, val, addr, memoryAccessSize(width), width, width, addr);
}
```

#### 补丁 2（阶段 1 最小增量）：未实现指令软回退解释器，避免硬崩溃阻塞闭环
- **落点**：`ps2xRecomp/src/lib/code_generator.cpp`，`CodeGenerator::emitUnhandledInstruction`（替换原完整函数体；在文件顶部 `#include "ps2recomp/recomp_pipeline_config.h"`）。
- **配置与默认值**：`PS2X_EMIT_FALLBACK_UNHANDLED` 默认 `0`（保持原 `throw std::runtime_error`）；置 `1` 后改为调用运行时解释器单步回退。

```cpp
// 落点：ps2xRecomp/src/lib/code_generator.cpp -> CodeGenerator::emitUnhandledInstruction（完整替换）
std::string CodeGenerator::emitUnhandledInstruction(const Instruction &inst, const std::string &message)
{
    if (m_reporter)
    {
        m_reporter->recordUnhandledInstruction(m_currentFunctionName, inst.address, inst.raw, message);
    }

    // 默认关：保持旧路径行为，避免在未接入解释器桥接时静默吞掉异常
    static const bool kFallbackUnhandled = LoadRecompTranslatorConfigFromEnv().fallbackUnhandledToInterpreter;
    if (kFallbackUnhandled)
    {
        // 将当前 PC 同步给运行时并交由单步解释器兜底，完成后继续执行下一条指令
        return fmt::format(
            "{{ ctx->pc = 0x{:X}u; runtime->ExecuteInterpreterStep(rdram, ctx, 0x{:08X}u); }}",
            inst.address, inst.raw);
    }

    return fmt::format("throw std::runtime_error(\"{} at 0x{:X} raw=0x{:08X}\");", message, inst.address, inst.raw);
}
```

### 3.3 风险清单、检测手段与回退判据

| 风险类别 | 典型诱因 | 运行期/离线检测手段 | 自动/人工回退判据 |
| :--- | :--- | :--- | :--- |
| **1. 翻译正确性** | 128-bit 高低位不同步、延迟槽改写源寄存器、FPU/VU1 流水线读后写顺序错乱 | 阶段 5 `PS2X_RECOMP_SHADOW_DIFF=1` 按步长比对 GPR/FPR/PC/XGKICK 哈希；VU1 逐包比对 | 首次检测到任意寄存器或 XGKICK 包哈希失配，自动将该函数 `RecompFunctionEntry::tier` 降级为 `InterpreterOnly` 并落盘 PC；全局可通过 `PS2X_RECOMP_NATIVE_STATE=0` / `PS2X_RECOMP_NATIVE_VU=0` 一键回退 |
| **2. 时序与中断语义** | 检查点从 32 周期放宽后，紧耦合 MMIO/VSync/DMAC 轮询延迟响应或线程饿死 | 监控 VSync 回调抖动、线程就绪队列最大等待周期、`hasMmioLoop` 静态标记 | 若某函数含 `inst.isMmio` 循环则强制缩小检查点步长；若出现主循环超阈值无进展（watchdog 触发），自动关闭 `PS2X_RECOMP_FAST_DISPATCH` 回退旧 32 周期调度 |
| **3. 自修改代码（SMC）** | 动态解压代码、覆盖段（overlay）覆写已编译地址、运行时打补丁 | 4KB 页版本号数组 `codePageVersions[page]`；函数入口与跨页跳转比对 `expectedPageVersion` | 版本号不等立即返回 `EeDispatchStatus::FallbackInterpreter`，递增 `smcInvalidations`，将该页对应条目标记为 `InterpreterOnly` 直至离线/动态重译 |
| **4. 未识别函数** | stripped ELF 缺少 `.symtab`、计算型函数指针表（虚表/状态机）、非标准序言 | 运行期 `lookup(pc)` 未命中记录 `MissingTargetRecord`（caller PC、target PC、频次） | 运行期绝不硬崩：未命中即走解释器执行至下个已知入口；同时导出通用 miss 清单供阶段 1 离线补全静态函数表 |
| **5. 跨模块调用** | EE 调覆盖段/动态加载模块、SYSCALL/HLE 穿透修改寄存器、VU0/VU1 跨核同步 | 统一 ABI 边界：所有 SYSCALL/HLE/未知间接跳转前强制刷新本地脏寄存器回 `EeNativeState` 并同步 `legacyCtx` | 凡跨越未验证边界（未知 `jalr`、未注册模块地址段、外部回调 `GuestInvocation`），强制退回 `LegacySimulated` 或解释器分发路径 |

如果下一步需要直接动工，我们可以先从**阶段 0 + 阶段 2 的最小增量**（`EeScheduler` 热点计数、`missing-target` 落盘与 `genFastWrite` 去无条件 trace）切入，或者先围绕你当前仓库的 `function_emitter.cpp` / `ee_scheduler.cpp` 原文细化基本块级 shadow 寄存器发射补丁。你想先推进哪一块？
WebChannel 会话已建立并关闭 (SID=Z4y1mh...BHfw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_a732618c57e56f06 requestId=r_6010703f7dcbe582 responseId=rc_18e0f115bad0109d
生成遥测: 出 11.3K tok · 解码 111.1 t/s (峰值 191) · 端到端 74.2 t/s · 首字 44.7s · 总 151.9s

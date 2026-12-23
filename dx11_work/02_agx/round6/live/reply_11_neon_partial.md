生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 排查 VU 解析正确性并规划性能优化路径
[Agent 状态] 排查 VU 微指令解码与标志位逻辑 bug
[思考] 梳理源码逻辑以编写补丁程序
模型输出:
### 结论总览（定位到的实锤缺陷与优化裁决）

基于贴入的 6 个 HEAD 源码文件，排查结论分为**已实锤缺陷（可直接修复）**、**未贴入文件核查边界**与**性能优化裁决**三类：

1. **已实锤正确性 Bug（6 处）**：
   - **`ps2xRecomp/src/lib/vu_translator.cpp` — `VU0_S2_VCLIPw` 双重错误**：未对 `ft.w` 取绝对值（`ft.w < 0` 时正负裁剪面全反），且 6 个标志位 `+X/-X/+Y/-Y/+Z/-Z` 的 `gt_mask`/`lt_mask` 全部颠倒（PS2 规范 bit0=`+X`、bit1=`-X`，源码写反成 bit0=`-X`、bit1=`+X`）。
   - **`ps2xRecomp/src/lib/vu_translator.cpp` — `VF0` 写入未拦截与 `CFC2`/`CTC2` 细节偏差**：`COP2_QMTC2`、`VU0_S2_VABS`、`VU0_S2_VMOVE`、`VU0_S2_VMR32` 均未拦截对 `VF0`（`rd==0` 或 `rt==0`）的写入；`COP2_CFC2` 读 `VI0..VI15` 做零扩展而非 16 位有符号扩展；`COP2_CTC2` 写 `VU0_CR_R` 未强制保持 `0x3F800000` 指数域；写 `VU0_CR_FBRST` 仅掩码保留 DE/TE，未触发 FB/RS 副作用。
   - **`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp` — 同周期 Upper/Lower 写同一 VF 寄存器被整寄存器吞掉**：`decodeInstructionPair()` 将 `suppressedLowerVf = upperWriteReg` 后，`run()` 与 `markPairWrites()` 直接丢弃 Lower 的全部写入分量；与 PS2 硬件及 `ps2_vu1_safety_guards.h` 中 R2-59（仅抑制重叠 lane、保留非重叠 lane）相违背。
   - **`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp` — `normalizeFmacExactResult()` 在正常区间不回写 `value`**：当乘加中间结果在 `float` 下溢出为 `±Inf`/`NaN`、但 `long double` 精确结果落回有限区间时，函数既不置 `O` 标志也不写回 `value`，导致 `Inf`/`NaN` 写入 `VF`/`ACC`；同时 PS2 FMAC 中间乘积按 24-bit 尾数钳位截断，而非无限精度 FMA。
   - **`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp` — `m_viBranchBackupValid` 在分支对发生停顿时过期未失效**：若分支所在的指令对因 Upper FMAC/FDIV/XGKICK 发生 ≥1 周期停顿，`advanceTo()` 推进周期后 `m_viBranchBackupValid` 仍为 `true`，导致 `readBranchVi()` 误读多周期前的旧 VI 值。
   - **`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp` — `queueFsset()` 误杀同周期 Upper FMAC 当前标志位**：`queueFsset` 将同周期项 `writesStatus = false`，同时抹掉了当前 Z/S/U/O（bits 3..0），而 PS2 硬件 `FSSET` 仅覆盖 sticky 位（bits 11..6）。

2. **性能裁决（i3-4170 2C4T / Haswell / 基线 x86-64-v2）**：
   - 当前 VU1 解释器最大热点不在浮点算力本身，而在**每周期调度开销与三倍重复解码/计算**：`commitReadyPipelines()` 每周期被调用两次（共扫 102 个管线槽位）、`getDecodedInstructionPairForPc()` 按值拷贝 ~80B 结构体且一次全量解码 2048 对、`normalizeFmacResult` + `calculateFmacProductSticky` 对每条 FMAC 重复解码并重算 2 遍 `long double`。
   - **不向上堆砌 AVX2 256-bit 宽度**（VU 寄存器天然 4×float=128-bit，且 CLIP/标志位强依赖 4-lane 掩码与标量顺序）；优先做数据布局、活跃管线位掩码、懒解码引用缓存、预计算调度字段与 SSE2/SSE4.1 128-bit 规范化，全部置于默认关闭的 runtime 开关（`PS2X_VU1_OPT_SCHED` / `PS2X_VU1_FAST_FMAC`）之后。

---

## ① VU 解析/翻译正确性排查

### 1.1 VU 微指令分类排查（对照贴入源码）

| 类别 | 常见 Bug 风险 | 贴入源码现状判定 |
|---|---|---|
| **解码器与特殊表** | Special1 (`op<0x3C`) 与 Special2 (`op>=0x3C`) 位拼装错位；VU0/VU1 专属指令越界 | **基本正确**：`vu_translator.cpp` 与 `ps2_vu1_core.cpp` 的 Special2 拼装均正确（`((raw>>6)&0x1F)<<2 \| (raw&3)` 与 `(upper&3) \| ((upper>>4)&0x7C)` 等价）；`decodeLowerUsage` 正确对 VU0 拦截了 `0x64`(MFP)、`0x6C`(XGKICK)、`0x70..0x7E`(EFU)、`0x7B`(WAITP)。**存疑**：`decodeUpperUsage` 放行了 `special == 0x30`（`0x30` 是 Lower `MOVE`，非合法 Upper 指令）。 |
| **操作数与立即数解码** | `IMM11` / `IMM15` 符号扩展、`dest` 4-bit 顺序（bit3=X..bit0=W）与 SSE lane 顺序（lane0=X..lane3=W）错位 | **正确**：`ps2_vu1_detail.h` 的 `IMM11`/`IMM15` 移位符号扩展正确；`vu_translator.cpp` 中 `_mm_set_epi32(W, Z, Y, X)` 与 `laneForComponent(c) = 1 << (3 - c)` 对齐正确；`VMR32` 的 `_MM_SHUFFLE(0,3,2,1)` 旋转方向 `(y,z,w,x)` 正确。 |
| **VF0 / VI0 常量保护** | 指令写 `VF0`/`VI0` 破坏 `(0,0,0,1)` 或 `0` | **Recomp 侧实锤 Bug**：`vu_translator.cpp` 中 `COP2_QMTC2`、`VABS`、`VMOVE`、`VMR32` 均未检查目标寄存器为 0。**Runtime 侧正确**：`run()` 在 `execUpper` 后与每周期末均复位 `vf[0]=(0,0,0,1)` 与 `vi[0]=0`。 |
| **同周期 Upper/Lower 冲突** | Upper/Lower 同写同一 VF、或 Lower 读 Upper 同周期写的 VF | **Runtime 侧实锤 Bug**：`decodeInstructionPair` 正确识别了 `upperVfShadowReg`（Lower 读旧值），但同写同一 VF 时 `suppressedLowerVf` 整寄存器丢弃了 Lower 写入，未按 R2-59 保留非重叠 lane。 |
| **标志位（MAC/Status/CLIP）** | 4 周期延迟、sticky 累加、乘加中间乘积 sticky、`FSSET`/`FCSET` 优先级、`VCLIPw` 符号与位序 | **双重实锤 Bug**：① `vu_translator.cpp` 的 `VCLIPw` 缺 `fabs(ft.w)` 且 `+`/`-` 位全反；② `ps2_vu1_core.cpp` 的 `queueFsset` 误清同周期 Upper 的当前标志位（bits 3..0）。**正确部分**：`updateFmacFlags` 的 4 周期管线、`m_workingClip` 连续移位与 `FCSET` 覆写同周期 `CLIP`、`m_fdiv` 的 D/I 标志写入逻辑正确。 |
| **分支与跳转回绕** | 延迟槽 1 周期、PC 回绕掩码（VU0 `0x0FFF` / VU1 `0x3FFF`）、分支前 1 周期 VI 写旁路（读取旧 VI）、延迟槽内再分支 | **Runtime 侧实锤 Bug**：`m_viBranchBackupValid` 未绑定有效周期，分支对发生停顿时会读到过期旧 VI 值。**存疑**：`branchPending` 未拒绝延迟槽内二次分支（解释器会直接覆盖 `branchTarget`），且 `branchTarget & microAddressMask()` 在测试传入 `codeSize < 16KB` 时可能越界退出循环。 |
| **MADD/乘加与浮点规范化** | 非规格化数 FTZ、溢出钳位 `±FLT_MAX`、向零舍入（RTZ）、中间乘积截断 | **Runtime 侧实锤 Bug**：`normalizeFmacExactResult` 在正常区间不回写 `value` 且 `long double` 未按 PS2 中间乘积钳位；`execUpper` 依赖 `std::fesetround(FE_TOWARDZERO)`，但未对中间乘积做显式 `normalizeOperand`/钳位。 |
| **特殊指令（OPMSUB/OPMULA/MAX/MINI/ABS/EFU）** | 叉积 `OPMULA`/`OPMSUB` 读 lane 掩码、`MAX`/`MINI` 负零与不改 MAC 标志、`VABS` 不改标志 | **Runtime 侧边界疑点**：`decodeUpperUsage` 对 `OPMSUB`(`0x2E`) 与 `OPMULA`(`special 0x2E`) 读取 `fs` 时传 `dest` 而非 `0xEu`（若 `dest` 非 `xyz` 全集，swizzle 后的 `fs` 分量可能漏计 RAW 停顿）。`VABS` 在 `vu_translator.cpp` 未对非规格化数 FTZ。 |

> **未贴入文件核查清单**（以下文件未在本次输入中提供，落地前需按同口径逐项对照）：
> - `ps2xRuntime/src/lib/vu/ps2_vu1_upper.cpp`：核查 `MAX`/`MINI` 是否按符号位比较（PS2 将 `-0.0 < +0.0` 视为数值比较且不更新 MAC/Status）、`ITOF`/`FTOI` 饱和与截断方向、`OPMULA`/`OPMSUB` 写入掩码是否强制忽略 `w`。
> - `ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp`：核查 `LQ`/`SQ`/`LQI`/`SQI`/`LQD`/`SQD`/`ILW`/`ISW` 的地址回绕掩码（VU1 `& 0x3FF0`、VU0 `& 0x0FF0`）与 `SQ` 延迟写入是否全部走 `queueStore`；核查 `DIV`/`SQRT`/`RSQRT` 除零与负开方的 `D`/`I` 标志位及结果钳位（`±FLT_MAX`）；核查分支指令是否统一走 `readBranchVi()`。
> - `ps2xRecomp/src/lib/vu_translation_helpers.cpp`：核查所有 `translateVU_*` 是否拦截 `fd==0`/`ft==0`、是否更新 `vu0_mac_flags`/`vu0_status`、以及 `VCALLMS`/`VCALLMSR` 如何把 `ctx->vu0_vf/vi/acc/q/r/i/status/mac/clip` 同步到微程序执行器。

### 1.2 VU0 / VU1 上下校分离与 VIF/DMAC 接口落点

- **上下文分离现状**：
  - **VU0 Macro 模式（EE COP2）**：状态驻留在重编译 EE 上下文 `ctx`（`ctx->vu0_vf[32]`、`ctx->vi[16]`、`ctx->vu0_status`/`vu0_mac_flags`/`vu0_clip_flags`/`vu0_r`/`vu0_i`/`vu0_q`/`vu0_tpc`/`vu0_cmsar0`/`vu0_fbrst`/`vu0_vpu_stat`/`vu0_cmsar1`）。
  - **VU0/VU1 Micro 模式**：由 `VU1Interpreter(Unit::VU0)` 与 `VU1Interpreter(Unit::VU1)` 各自持有独立的 `VU1State` 与调度管线，`microAddressMask()` 已按 `Unit` 区分 `0x0FFF`（4KB）与 `0x3FFF`（16KB），EFU/XGKICK/MFP 也在 `Unit::VU0` 下标记为 reserved。
  - **关键风险点（双份 VU0 状态同步）**：Macro 模式写 `ctx->vu0_*`，而 Micro 模式运行在 `VU1Interpreter(Unit::VU0)::m_state`。`Kernel/Stubs/VU.cpp` 及 `translateVU_VCALLMS`/`VCALLMSR`（未贴入）必须在**进入微程序前**将 `ctx->vu0_*` 完整拷贝进 `VU1Interpreter(Unit::VU0)`（含 `vf/vi/acc/q/r/i/mac/clip/status/dBitEnabled/tBitEnabled`），并在**微程序结束或 `VPU_STAT` 同步时**完整回写 `ctx->vu0_*`；漏同步任意控制寄存器（尤其是 `acc`、`clip`、`status`、`r`、`q`）都会造成 VU0 混用模式静默错算。
- **VIF → VU / DMAC / GIF 接口落点**：
  - `ps2_vu1_core.cpp` 中，VIF 状态通过 `execute(..., startPC, top, itop, maxCycles)` 与 `resume(..., top, itop, maxCycles)` 传入 `m_state.top` / `m_state.itop`（供 `XTOP`/`XITOP` 读取），VU 代码变更通过 `memory->getVU1CodeGeneration()` / `getVU0CodeGeneration()` 触发解码缓存失效。
  - VU1 → GS 通过 `XGKICK` → `progressXgkick()`（每 2 周期搬运 1 qword，动态解析 GIFtag 的 `NLOOP`/`NREG`/`FLG`/`EOP`）→ `finishXgkick()` → `m_activeMemory->submitGifPacket(GifPathId::Path1, ...)`。
  - **核查重点（`Kernel/Stubs/VU.cpp` 与 `ps2_vif1_interpreter.cpp`）**：VIF `MSCAL`/`MSCALF`/`MSCNT` 触发 `execute()`/`resume()` 时必须保证前序 `UNPACK` 已写入 `vuData` 且 `TOP`/`ITOP` 已按双缓冲（`BASE`/`OFFSET`）翻转；当 `stoppedByD`/`stoppedByT` 置位时，需反映到 `VPU_STAT` 并由 `MSCNT` 调用 `resume()` 继续。

### 1.3 延迟槽、标志位时序与必须回退精确路径的情形

- **现有流水近似模型**：
  - `VU1Interpreter` 采用**发射前停顿 + 提交队列**近似 PS2 流水线：FMAC/LSU 读寄存器结果延迟 4 周期（`kFmacLatency=4`）、ACC 对下条 Upper 前递 1 周期（`kAccForwardLatency=1`）、Store 延迟 1 周期可见、FDIV 7/13 周期、EFU 11~54 周期（吞吐比可见早 1 周期）、XGKICK 2 周期/qword、标志位（MAC/Status/CLIP）延迟 4 周期写入 `m_state`。
  - **可读性边界**：FMAC 写标志位后第 4 周期才对 `FSAND`/`FMAND`/`FCAND` 可见；`I`-bit 立即数当周期立即可见；`Q`/`P` 不自动停顿，未插 `WAITQ`/`WAITP` 时读旧值。
- **必须回退精确解释器的情形**（与 `ps2_vu1_safety_guards.h` 严格对齐）：
  1. **入口守卫触发（E.12 `ShouldDeclineNativeEntry`）**：`xgkickActive`、`branchPending`、`ebit`、`stopRequested`、`haltAfterDelaySlot` 任一为真，或 `pipelinesPending()` 非空。
  2. **结构校验拒绝（R2-52 `ValidateVu1PairStructure`）**：延迟槽内分支（`BranchInDelaySlot`）、分支不在块倒数第二对（`BranchNotPenultimatePair`）、分支对携带 E/D/T 位（`BranchWithEdtBit`）、同对出现 `CLIP`+`FCSET`（`ClipAndFcsetSamePair`）、存在跨 Upper/Lower 读写冒险（`UpperLowerReadWriteHazard`）、或含未支持指令/标志读取。
  3. **推测失败或并发冲突（R2-58 / E.12）**：`AreSpeculatedLanesSatisfied(reqMask, knownMask) == false`、`Vu1Mem16KBConcurrencyGuard::TryEnter` 失败、或 `Vu1QwordUndoLog` 触发中途 bailout（必须逆序回滚 16KB `vuData` 后重跑精确解释器）。
  4. **标志位精确依赖**：程序读取 `Status` sticky 溢出/下溢（尤其是乘加中间乘积 sticky）或依赖非规格化/极值边界的 `MAC`/`CLIP` 4 周期精确窗口时，不得走 Fast FMAC 近似路径。

---

## ② VU 性能瓶颈分析与可落地优化

### 2.1 最热循环与重复开销定位

在 `VU1Interpreter::run()` 单周期主循环中，热点集中于 5 处：
1. **管线全量线性扫描（每周期 ×2）**：`run()` 顶部调一次 `commitReadyPipelines()`，循环底部 `advanceOneCycle()` 又调一次；每次遍历 7 个固定数组共 51 槽（102 次槽位检查/周期），绝大多数周期内 80%+ 槽位为 `valid == false`。
2. **FMAC 三倍重复解码与算术**：每条 FMAC 在 `execUpper()` 算一遍 `float`，随后 `applyFmacDest()` → `normalizeFmacResult()` → `calculateFmacExactResult()` 再解码一遍 `m_currentUpperInstruction` 并用 `long double` 重算一遍，乘加类指令还在 `calculateFmacProductSticky()` 里第三次解码并重算乘积。
3. **解码缓存按值拷贝 + 全量预解码**：`getDecodedInstructionPairForPc()` 每周期按值拷贝 ~80B 的 `DecodedInstructionPair`；且每次 VIF 上传微程序变更 `generation` 时，`rebuildDecodedCodeCache()` 一次性解码全部 2048 对（16KB），即使实际只执行其中几十对。
4. **调度循环里的冗余寄存器扫描**：`calculatePairReadyCycle()` 对 Upper（永不读 VI）也循环 15 次检查 `viRead`；`run()` 和 `markPairWrites()` 在 `viWrite == 0` 时也跑 15 次循环。
5. **VF 写回的 4 次 `memcpy` + 队列往返**：每次有 VF 写入，先备份 `oldVf`、`execUpper` 写入 `m_state.vf`、再拷出 `newVf`、恢复 `oldVf`、入队 `m_vfWritePipeline`，4 周期后再拷回 `m_state.vf`。

### 2.2 可落地优化方案（适配 i3-4170 Haswell / x86-64-v2 基线）

| 优化项 | 具体做法 | 向量化/硬件边界 | 收益口径（i3-4170 采样） | 风险与规避 |
|---|---|---|---|---|
| **O1. 懒解码 + 引用返回 + 预计算字段** | `m_decodedCodeCache` 改为按需（lazy）按 PC 解码（每槽记录 `generation`），返回 `const DecodedInstructionPair &`；解码时预计算 `viWriteReg`（免除循环找 bit）与 `lowerEffectiveVfLanes`（按 R2-59 掩码）。 | 纯标量/缓存友好，x86-64-v2 通用，降 L1D 带宽占用。 | 采样 `VU1Interpreter::run` 与 `rebuildDecodedCodeCache` 的独占 CPU 时间及微程序切换延迟。 | 无近似误差；需在 `reset()`/指针或 `codeSize` 变化时清缓存。 |
| **O2. 活跃管线位掩码 + 去除重复提交** | 为 6 个管线数组维护 `uint8_t`/`uint16_t` 活跃位掩码；`commitReadyPipelines()` 仅通过 `std::countr_zero` 遍历置位槽位；`run()` 顶部仅在进入循环前调用一次，循环体内由 `advanceOneCycle()` 保证边界提交。 | x86-64-v2（`std::countr_zero` 在 Haswell 可编译为 `tzcnt`/`bsf`）。 | 采样 `commitReadyPipelines`、`calculatePairReadyCycle`、`pipelinesPending` 占比下降幅度。 | **风险**：若某路径绕过 `queue*` 直接改槽位会与位掩码脱节；所有增删必须统一走封装函数并在 `resetScheduler()` 清零掩码。 |
| **O3. 调度 `viRead`/`viWrite` 位扫描** | `calculatePairReadyCycle()` 跳过 Upper 的 `viRead`；对 Lower 的 `viRead`/`viWrite` 用 `while (mask) { reg = std::countr_zero(mask); mask &= mask - 1; }`。 | x86-64-v2 通用。 | 采样 `calculatePairReadyCycle` / `markPairWrites` 指令数与分支预测失误率。 | 零精度风险。 |
| **O4. Fast FMAC 路径（SSE2/SSE4.1 128-bit，默认关）** |
WebChannel 会话已建立并关闭 (SID=Fu8yiu...cltA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_dfba34bad5cb09e9 requestId=r_f8cebc9f04227716 responseId=rc_1fb877425214c8c1
生成遥测: 出 4.6K tok · 解码 27.1 t/s (峰值 140) · 端到端 15.6 t/s · 首字 106.9s · 总 292.6s

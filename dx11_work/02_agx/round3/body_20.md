# 本轮交付：P2 排查结论 —— VU1 微码/上下通路 bug 根因假设与补丁建议（结合当前仓库源码）

请先阅读：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`、`ps2_vu1_upper.cpp`、`ps2_vu1_lower.cpp`、`ps2_vu1_detail.h`，以及 `ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp`、`Kernel/Stubs/DMA.cpp`、`Kernel/Stubs/EeScheduler.cpp`、`ps2_runtime.cpp`。

## 已核实经验条目（作为排查输入，结论需对照源码复核）

### 三降级路径（R2-51）
- 录制 AOT 生成 C++ → 未覆盖块进程内 x64 JIT（10–65µs/块，约 14× 精确引擎，指令数 0.99× AOT）→ 精确解释器（慢 10–20×）。微码运行时才上传到 4KB 微内存，安装时看不到全部；入口白名单 0x0008（主调度器）/0x0040（一次性初始化），其余 `s_fbPc=0xF001`；0x0040 一个 handler 后 END，100% idle 是设计使然。

### 结构不支持必须留精确引擎（R2-52..55）
- 记 `State::failed`，不得强推 native；JIT 首访延迟十几到几十微秒/块，几十块同时进就是几毫秒瞬时卡顿。
- 入口守卫（decline(0) 回退解释器）：`m_xgkick.active || st.branchPending || st.ebit || m_stopRequested || st.haltAfterDelaySlot` 任一成立即回退；Level B 内核（lbFull/lbCopy/lbVert/lbLoop/lb8）同构守卫。
- 翻译结构检查（不支持即留精确引擎）：branch 非倒数第二对、branch 在 delay slot、branch+E/D/T、CLIP+FCSET 同对、`h1+(h2|h3)` 上下位读写 hazard。MAC 写者 ADD/SUB/MADD/MSUB/MUL DEST≠0（macW），CLIP/FCSET（clipW）；flag 读 FlagSrc 按周期差可见性判断。
- 有意丢弃的状态：MAC/STATUS/flags/cycles/exit 寄存器在功能引擎有意丢弃；CLIP 位只有 SSE 标量实现，AVX2 不计算 CLIP 标志；`execFmacFast` 只更新 FMAC 结果与 MAC/status，不碰 FlgRing、`vu0_clip_flags`、`vu0_q`、`vu0_r`、`vi`、cycle 计数；影响 clip/vi 的指令未在白名单内即 `return false` 回退。

### 双缓冲 / XTOP / ITOP（R2-56）
- 双缓冲翻转对应物是 VU 内存 1023 槽交换 + XTOP（rigid epilogue ILW vi6/vi7 from 1023 → `stqi(1023)` → `kick(vi7)` → `R.vi[12]=top`）；ITOP 在功能引擎被显式忽略（`(void)itop;`），真实 ITOP 更新/双缓冲语义在 `ps2_vif1_interpreter.cpp`。

### 回退 undo log 纪律（R2-57）
- 每步记录被改写 qword 原值，失败回滚全部副作用并 `return false` 退解释器；`LAZY_UNDO` 未实现——快照必须在第一次 VU 写之前；须确认 run 期间无其他线程写同一 16KB（VIF1 worker 串行化/DMA 顺序）；调用方恢复/998 槽缩放回写须兼容；基线 fallback=0 懒恢复零覆盖，须强制 fallback+replay 对照。

### 入口 lane 推测（R2-58）
- JIT 编译时以 `cleanLanes(vu.m_state)` 为入口假设，代码依赖的 lane 成 `VU1NativeLanes::req`；`runNative` 与 `chain()` 每次入口对 req vs known 查（known 来自每块 gen/keep 摘要，绝不能声称不干净）；失败 `vu1x::despeculate(fn)` 同 key 重编 vf00-only 入口 req=0 重建 slot；推测 ld 仅在 ldn 会给同位时用，MADD/MSUB 向量操作数全 4 lane。

### 已修 VU1 bug（R2-59，避免回归）
- registry UAF（改原位更新）；同对 upper/lower 写同一 VF 寄存器——exact engine 保留 upper 结果，lower 写丢弃（`suppress_vf`）；MAXi/MINIi 未 clamp、I 原始读不干净。

### Fast VU 语义边界（R2-60）
- 跳过操作数 Inf/NaN 归一化与 MADD/MSUB 宽位溢出检查，clamp 仍生效；4000 条记录中 23 条（0.56%）与精确引擎不同，且均为非规格化输入；Fast VU 是语义近似，非逐比特。chain 40–58% 与 XGKICK 12–15% 不受 Fast VU 影响。

### 遗留待核（R2-61，不得当已正确）
- ESIN 未见显式角度约化（mod 2π / 象限折叠），大角度输入多项式误差放大；多项式系数为 host 浮点近似，未对照真机 EFU 定点微码表；`vu1_native_hand.inc` 与解释器/`vu1_hot_ops.h` 逐算子一致性未复核；VU0 fast 路径未逐指令对照；状态位 sticky bit 未建模；无 unwind 表；RWX 1GB。

### 生成器同步纪律（R2-62）
- `vu1n_gen.py` 语义改动必须同次移植到 `vu1x::translate`，fuzz 捕漏移植；JIT 输出与生成器 C++ 位级等价是被信任的前提。

### VU1 当前不是主墙（R2-63/64）
- DX11 软件光栅/绘制墙占帧时间约 88%；重负载战斗瓶颈在 VU1 CPU 时，VIF1 大包 2.5–2.9MB 需约 20ms CPU，帧 1.8+20≈21.6ms；60fps 需降 VU1 约 30% 或 EE/VU1 重叠（提前 FINISH 有呈现半成品帧风险）。VU0 fast 回退闭环：分类器未覆盖指令由 `return false` 拦截，不进入 fast 执行器，无静默跳过；fast 开关 `PS2X_VU0_FAST`，校验开关 `PS2X_VU0_FAST_CHECK`。

## 请输出

1. **源码定位核对**：在 VU1 三文件与 VIF1/DMA/Scheduler 里逐条核对入口守卫、翻译结构检查、丢弃状态、XTOP/ITOP 处理、UndoLog 快照时机、lane 推测/despeculate、Fast VU 边界是否与当前代码一致；一致/不一致分别指出文件与函数（行号可附）。
2. **bug 根因假设排序**：结合 VU1 状态错乱/回退暴涨/卡死症状，给候选根因假设，每条给证据、反证、最小复现；区分"快引擎受害者"与"上游 VIF1 入口根因"。
3. **补丁建议**：可落地项给函数级 diff 或完整函数；不可落地项说明原因与边界；红线（第 E.12）：结构不支持留精确引擎、入口守卫 decline(0)、UndoLog 全量回滚后 `return false`、快照在第一次 VU 写之前。
4. **待核清单**：列出 R2-61 遗留项在本仓库的核对结果；未编译/未运行验证标「待实测」；不编造逐比特等价、实测结果或修复后数字。

## 约束复述

- 不改 `ps2xRuntime/` 既有源码做结论依据；新改动默认开关为 0/关；Fast VU 是近似非逐比特，对比基线必须 fallback+replay。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不确定项单列「未验证 / 风险」。

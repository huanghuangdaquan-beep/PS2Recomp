生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 搜寻线上资料以取得ps2_vu1_core档案
模型输出:
> **环境与证据声明（遵守第 E.17 条）**：当前会话沙箱中**未挂载或提供**目标仓库 `C:\Users\nb\Desktop\ps2recomp`（HEAD=`ad1f68c`）的上述 8 个源文件（`ps2_vu1_core.cpp`、`ps2_vu1_upper.cpp`、`ps2_vu1_lower.cpp`、`ps2_vu1_detail.h`、`ps2_vif1_interpreter.cpp`、`DMA.cpp`、`EeScheduler.cpp`、`ps2_runtime.cpp`）。因此**不编造行号、不臆断 HEAD 一致性、不声称逐比特等价**；下文第 1 节与第 4 节对仓库现状均如实标注 **「资料中未见，需自行验证」**，并给出本地源码复核判据与可落地的通用安全防线补丁。

---

### 1. 源码定位核对表（待在本地 HEAD=`ad1f68c` 逐条复核）

| 核对项 | 目标文件 | 目标符号 / 逻辑（来自已核实输入） | 当前 HEAD 状态 | 本地复核判据 |
| --- | --- | --- | --- | --- |
| **1. 入口守卫（E.12）** | `src/lib/vu/ps2_vu1_core.cpp` / `ps2_vu1_detail.h` | `m_xgkick.active`、`st.branchPending`、`st.ebit`、`m_stopRequested`、`st.haltAfterDelaySlot`；Level B 内核（`lbFull/lbCopy/lbVert/lbLoop/lb8`） | **资料中未见，需自行验证** | 核对 5 项条件任一成立是否立即 `decline(0)` 回退精确解释器，且 Level B 内核与主入口守卫完全同构 |
| **2. 翻译结构检查** | `src/lib/vu/ps2_vu1_core.cpp` / `upper` / `lower` | `State::failed`；branch 位置/delay slot/E·D·T、`CLIP+FCSET` 同对、`h1+(h2\|h3)` hazard、`macW/clipW/FlagSrc` | **资料中未见，需自行验证** | 核对不支持结构是否严格标记 `State::failed` 留在精确引擎，无强推 native 分支；同对 upper/lower 写同一 VF 时是否保留 upper、抑制 lower（`suppress_vf`） |
| **3. 有意丢弃状态与白名单** | `src/lib/vu/ps2_vu1_upper.cpp` / `lower.cpp` | `execFmacFast`、MAC/STATUS/CLIP/Q/R/VI/cycles | **资料中未见，需自行验证** | 核对影响 `clip/vi/Q/R` 的指令未在白名单内时是否严格 `return false` 回退；AVX2 路径是否未伪造 CLIP 位 |
| **4. XTOP / ITOP 双缓冲** | `src/lib/vu/ps2_vu1_core.cpp` + `src/lib/ps2_vif1_interpreter.cpp` | `XTOP`、`ITOP`（`(void)itop;`） | **资料中未见，需自行验证** | 核对真实 `ITOP` 更新与双缓冲翻转是否在 `ps2_vif1_interpreter.cpp` 完成，快引擎中 `XTOP` 读取的是当前有效缓冲槽 |
| **5. UndoLog 快照时机与 16KB 单写者** | `src/lib/vu/ps2_vu1_core.cpp` + `ps2_runtime.cpp` + `DMA.cpp` | `UndoLog` 写前记录、失败全量回滚、`return false` | **资料中未见，需自行验证** | 核对快照是否严格在**第一次 VU 写之前**；失败路径是否逆序恢复全部被改写 qword 后才 `return false`；`run` 期间无其他线程（VIF1 worker / DMA）并发写同一 16 KB |
| **6. 入口 lane 推测 / despeculate** | `src/lib/vu/ps2_vu1_core.cpp` / `ps2_vu1_detail.h` | `VU1NativeLanes::req`、`cleanLanes`、`runNative`、`chain()`、`vu1x::despeculate` | **资料中未见，需自行验证** | 核对 `known` 摘要是否绝不虚报干净、每次入口/chain 均校验 `req` vs `known`、失配时按同 key 重编 `req=0`（vf00-only）重建 slot |
| **7. Fast VU 语义边界与开关** | `src/lib/vu/ps2_vu1_upper.cpp` / `lower.cpp` | `PS2X_VU0_FAST`、`PS2X_VU0_FAST_CHECK`、Inf/NaN 与 MADD/MSUB clamp | **资料中未见，需自行验证** | 核对默认开关为 OFF；未覆盖指令经 `return false` 拦截无静默跳过；`MAXi/MINIi` 已 clamp、`I` 读取干净（防 R2-59 回归） |

---

### 2. VU1 状态错乱 / 回退暴涨 / 卡死根因假设排序

| 排序 | 根因假设 | 归属定性 | 证据（来自已核实输入） | 反证 / 排除判据 | 最小复现与对照方法 |
| --- | --- | --- | --- | --- | --- |
| **H1（首要）** | **上游 VIF1 入口误吞指令流污染 VU1 数据内存（R2-36..42）** | **上游 VIF1 根因（VU1 快引擎仅为受害者 / 下游报警器）** | `PS2X_VU1_FUNC=0` 关掉快引擎走纯解释器**仍然卡死**；`PS2X_VIF1_ASYNC=0` 不触发；仅异步 VIF1 路径下出现 `fallback` 暴涨（191→639→1087→1535） | 若 `PS2X_VU1_FUNC=0` **完全正常**而 `=1` 出现错乱/卡死，则排除 H1，转向 H2–H5 | 固定场景下做 2×2 矩阵：`(PS2X_VIF1_ASYNC=0/1) × (PS2X_VU1_FUNC=0/1)`，配合独立 `PS2X_VIF1_TRACE_RING=1`（不触发 `s_vuAnyProbe`） |
| **H2（VU1 自身首要）** | **上下通路写冲突 / hazard 漏判（`suppress_vf`、`h1+(h2\|h3)`、flag 周期差）** | **VU1 微码翻译/执行 bug** | 同对 upper/lower 写同一 VF 必须 upper 胜出、lower 丢弃（R2-59）；`vu1n_gen.py` 与 `vu1x::translate` 若不同步（R2-62）会引入单边语义漂移 | 在相同 VU1 输入快照上，对比精确解释器与原生/JIT 单块输出：若逐块输出完全一致，则排除 H2 | 抓取首次异常块输入，强制走精确解释器 vs 原生块做单块输出 diff |
| **H3（VU1 回退灾难）** | **UndoLog 漏记 / 快照晚于首次写 / 16KB 并发写竞争（R2-57 / E.12）** | **VU1 回退与并发纪律 bug** | 基线 `fallback=0` 时懒恢复/回滚逻辑零覆盖，一旦触发真实 fallback，漏回滚任意 qword 就会让退回解释器的状态被半写脏数据污染 | 强制开启 fallback+replay（每块故意回滚后由解释器重跑）并与纯解释器逐帧比对：若结果一致，则排除 UndoLog 漏回滚 | 使用下方补丁中的 `PS2X_VU1_FORCE_FALLBACK_REPLAY=1`（默认 OFF）+ `PS2X_VU1_UNDO_CHECK=1`（默认 OFF）跑回归 |
| **H4（VU1 入口与推测）** | **入口守卫漏检或 `known` lane 摘要虚报（R2-52 / R2-58）** | **VU1 调度/JIT 推测 bug** | `xgkick.active / branchPending / ebit` 期间误入快引擎会破坏挂起状态；`known` 虚报干净会跳过 `despeculate` 直接读取未初始化/非规范 lane | 禁用 lane 推测（强制 `req=0`）或全量入口校验后异常消失，即坐实 H4 | 在入口加入守卫断言与 `req=0` 对照开关 |
| **H5（语义近似边界）** | **Fast VU 非规格化近似（0.56%）或 EFU `ESIN` 缺角度约化（R2-60 / R2-61）** | **已知近似边界（通常致画面/数值偏移，非卡死主因）** | 4000 条样本中 23 条（0.56%）非规格化输入与精确引擎不同；`ESIN` 缺显式 mod 2π 约化与定点系数表 | 关掉 Fast VU（`PS2X_VU0_FAST=0` / 走精确引擎）后画面偏移消失而同步不卡死，即命中 H5 | 开关 `PS2X_VU0_FAST` + `PS2X_VU0_FAST_CHECK` 对照 |

---

### 3. 补丁建议（通用、游戏无关，严格遵守第 E.12 条红线）

> **可落地项 vs 不可落地项边界**：
> - **可落地（下文给出完整代码）**：通用的入口守卫（5 条件 `decline(0)`）、上下通路同 VF 写抑制掩码（`suppress_vf`）与翻译结构检查、写前 `UndoLog` 完整记录与逆序回滚、`req/known` lane 校验，以及默认 OFF 的 `PS2X_VU1_FORCE_FALLBACK_REPLAY` / `PS2X_VU1_UNDO_CHECK` 验证钩子。
> - **不可在无源码时盲改（需本地核对后再改）**：`vu1n_gen.py` 与 `vu1x::translate` 的同步修改（R2-62 要求生成器与 JIT 发射器同次移植并用 fuzz 校验）、`vu1_native_hand.inc` 逐算子修订、EFU `ESIN` 定点微码系数表、x64 JIT unwind 表与 RWX 1GB 内存权限拆分（需在读取实际 JIT 分配器后实施）。

=== FILE: src/lib/vu/ps2_vu1_safety_guards.h ===
```cpp
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace ps2x::vu1
{

static constexpr uint32_t kVu1DataMemBytes = 16u * 1024u;
static constexpr uint32_t kVu1DataMemQwords = kVu1DataMemBytes / 16u; // 1024 qwords

// E.12 Entry Guard: ANY active condition MUST decline(0) and stay in exact interpreter.
// Shared identically between main native entry and Level B kernels (lbFull/lbCopy/lbVert/lbLoop/lb8).
struct Vu1EntryGuardState
{
    bool xgkickActive = false;
    bool branchPending = false;
    bool ebit = false;
    bool stopRequested = false;
    bool haltAfterDelaySlot = false;
};

inline bool ShouldDeclineNativeEntry(const Vu1EntryGuardState &st) noexcept
{
    return st.xgkickActive ||
           st.branchPending ||
           st.ebit ||
           st.stopRequested ||
           st.haltAfterDelaySlot;
}

// Structural translation check (R2-52 / E.12):
// Any unsupported structural pattern MUST mark State::failed and remain in exact interpreter.
enum class Vu1TranslateRejectReason : uint8_t
{
    Supported = 0,
    BranchNotPenultimatePair,
    BranchInDelaySlot,
    BranchWithEdtBit,
    ClipAndFcsetSamePair,
    UpperLowerReadWriteHazard,
    UnsupportedOpcodeOrFlagRead,
};

struct Vu1PairFlags
{
    bool isBranch = false;
    bool hasEBit = false;
    bool hasDBit = false;
    bool hasTBit = false;
    bool writesClip = false;   // upper CLIP
    bool writesFcset = false;  // lower FCSET
    bool hasRwHazard = false;  // h1 + (h2 | h3) upper/lower hazard
};

inline Vu1TranslateRejectReason ValidateVu1PairStructure(const Vu1PairFlags &pair,
                                                         uint32_t pairIndex,
                                                         uint32_t totalPairs,
                                                         bool prevWasBranch) noexcept
{
    if (pair.isBranch)
    {
        if (prevWasBranch)
            return Vu1TranslateRejectReason::BranchInDelaySlot;
        if (totalPairs < 2u || pairIndex + 2u != totalPairs)
            return Vu1TranslateRejectReason::BranchNotPenultimatePair;
        if (pair.hasEBit || pair.hasDBit || pair.hasTBit)
            return Vu1TranslateRejectReason::BranchWithEdtBit;
    }
    if (pair.writesClip && pair.writesFcset)
        return Vu1TranslateRejectReason::ClipAndFcsetSamePair;
    if (pair.hasRwHazard)
        return Vu1TranslateRejectReason::UpperLowerReadWriteHazard;
    return Vu1TranslateRejectReason::Supported;
}

// R2-59 Exact PS2 upper/lower same-VF collision rule (suppress_vf):
// When upper and lower write the same VF register (reg != 0) in the same instruction pair,
// upper result wins on overlapping XYZW lanes and lower write to colliding lanes is suppressed.
// Returns the effective 4-bit XYZW write mask remaining for the lower instruction.
inline uint8_t ComputeLowerVfWriteMaskAfterUpper(uint8_t upperDstVf,
                                                 uint8_t upperDestMask4,
                                                 uint8_t lowerDstVf,
                                                 uint8_t lowerDestMask4) noexcept
{
    if (lowerDstVf == 0u)
        return 0u; // VF00 is hardwired (0,0,0,1), never writable.
    if (upperDstVf != 0u && upperDstVf == lowerDstVf)
        return static_cast<uint8_t>(lowerDestMask4 & ~upperDestMask4 & 0xFu);
    return static_cast<uint8_t>(lowerDestMask4 & 0xFu);
}

// R2-58 Lane speculation guard: checks whether all required clean lanes are proven known.
// If false, caller MUST invoke despeculate (rebuild slot with req=0 / vf00-only) before running.
inline bool AreSpeculatedLanesSatisfied(uint64_t reqMask, uint64_t knownMask) noexcept
{
    return (reqMask & ~knownMask) == 0ull;
}

// E.12 / R2-57 UndoLog:
// - Snapshots original 16-byte qword strictly BEFORE first VU write to each address.
// - On failure, rolls back ALL modified qwords in reverse order and returns false to interpreter.
// - Never implements lazy undo (which leaves partial writes if a failure occurs before snapshot).
class Vu1Q
WebChannel 会话已建立并关闭 (SID=xElHsg...0Low)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_dfa4088a46a53fd7 responseId=rc_8bc12387b33400f8
生成遥测: 出 3.2K tok · 解码 14.0 t/s (峰值 502) · 端到端 11.0 t/s · 首字 22.9s · 总 292.1s

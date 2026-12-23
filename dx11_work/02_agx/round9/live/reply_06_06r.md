生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完善 VU1 原生逻辑与 DX11 批处理测试
[Agent 状态] 补完 VU1 标志位处理逻辑
[Agent 状态] 编写 DX11 批处理离屏对照测试
[Agent 状态] 实现 D11 呈现辅助与构建配置
[思考] 继续从断点处接着Neon High回复
模型输出:
### 1. 补完 S3 VU1 块级 Native（接续 `ApplyVu1FmacStickyFlags` 至闭环落点）

先给出从 `ApplyVu1FmacStickyFlags` 起至文件末尾的 `ps2_vu1_native_blocks.h` 完整接续片段（可直接拼接到前文 `ApplyVu1Clip24Bit` 之后闭合 `namespace ps2x::vu1`），再给出完整 `ps2_vu1_native_blocks.cpp` 与 `ps2_vu1_core.cpp` 主循环接线。

```h
// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.h（紧接 ApplyVu1Clip24Bit 之后替换至文件末尾）

// FMAC 标志与 sticky 红旗更新：
// - mac[15:0]：逐 lane 记录 Z(0..3) / S(4..7) / U(8..11) / O(12..15)
// - status[5:0]：瞬时标志（bit0=Z, bit1=S, bit2=U, bit3=O, bit4=I, bit5=D）
// - status[11:6]：sticky 红旗（只置位不自动清除，仅由 FSSET 指令显式清零）
inline void ApplyVu1FmacStickyFlags(VU1State &state, uint16_t macFlags16) noexcept
{
    state.mac = macFlags16;
    uint32_t instant4 = 0u;
    if ((macFlags16 & 0x000Fu) != 0u) instant4 |= (1u << 0u); // Z (Zero)
    if ((macFlags16 & 0x00F0u) != 0u) instant4 |= (1u << 1u); // S (Sign)
    if ((macFlags16 & 0x0F00u) != 0u) instant4 |= (1u << 2u); // U (Underflow)
    if ((macFlags16 & 0xF000u) != 0u) instant4 |= (1u << 3u); // O (Overflow)
    // 瞬时位仅覆盖 Z/S/U/O 四位，保留 FDIV 的 I/D 位（bit4..5）；sticky 红旗做按位或累积
    state.status = (state.status & ~0x0Fu) | instant4 | ((instant4 << 6u) & 0x03C0u);
}

// 16KB VU1 数据区写入前 UndoLog 记录辅助函数（O1/O2/O4 内存写路径统一入口）
inline void WriteVu1DataQwordWithUndo(uint8_t *vuData,
                                      uint32_t dataSize,
                                      uint32_t qwordIndex,
                                      const uint32_t words[4],
                                      uint8_t laneMask,
                                      Vu1QwordUndoLog &undoLog) noexcept
{
    if (!vuData || dataSize < kVu1DataMemBytes || laneMask == 0u)
        return;
    const uint32_t wrappedIdx = qwordIndex & (kVu1DataMemQwords - 1u);
    // 严格在覆盖前保存原始 16 字节，保证中途违例或强回放时可无损还原
    undoLog.RecordBeforeWrite(vuData, wrappedIdx);
    uint32_t *dst = reinterpret_cast<uint32_t *>(vuData + static_cast<size_t>(wrappedIdx) * 16u);
    for (uint32_t lane = 0u; lane < 4u; ++lane)
    {
        if ((laneMask & (1u << lane)) != 0u)
            dst[lane] = words[lane];
    }
}

// 精确解码下校存储指令（SQ / ISW / SQI / SQD）并计算 16KB qword 索引
Vu1LowerStoreDesc DecodeVu1LowerStoreOp(uint32_t lower, bool iBit) noexcept;
uint32_t ComputeAndApplyLowerStoreQwordIndex(VU1State &state, const Vu1LowerStoreDesc &desc) noexcept;

// 块级 O1/O2/O4 静态结构验证与对标志构建
Vu1TranslateRejectReason ValidateBlockPairsForTier(
    Vu1CompiledBlock &block,
    const std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> &flags,
    Vu1NativeTier targetTier) noexcept;

Vu1PairFlags BuildPairFlagsFromRaw(uint32_t upper,
                                   uint32_t lower,
                                   bool iBit,
                                   bool eBit,
                                   bool dBit,
                                   bool tBit,
                                   bool writesClip,
                                   bool hasRwHazard,
                                   bool &outWritesDataMem) noexcept;

// 单对执行回调：对支持指令执行原生语义并通过 undoLog 落盘，遇未覆盖指令返回 false 触发回滚
using Vu1ExecutePairFn = bool (*)(VU1State &state,
                                  uint8_t *vuData,
                                  uint32_t dataSize,
                                  const Vu1CompiledPairDesc &pair,
                                  Vu1QwordUndoLog &undoLog,
                                  void *userCtx);

enum class Vu1BlockExecOutcome : uint8_t
{
    DeclinedByGuard = 0u,    // 入口守卫拒绝，零副作用，直接交精确解释器
    Committed = 1u,          // 整块完整提交
    RolledBackFallback = 2u, // 执行期违例或强回放，已精确回滚 16KB 数据区与状态，交精确解释器重跑
};

Vu1BlockExecOutcome ExecuteVu1NativeBlockWithUndo(VU1State &state,
                                                  uint8_t *vuData,
                                                  uint32_t dataSize,
                                                  const Vu1CompiledBlock &block,
                                                  const Vu1NativeConfig &cfg,
                                                  bool hasActivePipelineOrXgkick,
                                                  std::atomic<bool> &inFlightGuard,
                                                  Vu1QwordUndoLog &undoLog,
                                                  Vu1NativeRunStats &stats,
                                                  Vu1ExecutePairFn pairExecFn,
                                                  void *userCtx) noexcept;

} // namespace ps2x::vu1
```

=== FILE: ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp ===
```cpp
#include "ps2_vu1_native_blocks.h"
#include "ps2_vu1_detail.h"

#include <algorithm>
#include <cmath>

namespace ps2x::vu1
{

namespace
{

// 11-bit 有符号立即数符号扩展（用于 SQ / ISW 偏移计算）
int16_t signExtend11(uint32_t raw) noexcept
{
    const uint32_t v = raw & 0x7FFu;
    return (v & 0x400u) != 0u ? static_cast<int16_t>(v | 0xF800u) : static_cast<int16_t>(v);
}

// 检测下校指令是否为 FCSET（与上校 CLIP 同对时必须拒绝，避免同拍覆盖顺序分叉）
bool isLowerFcset(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    return ((lower >> 25u) & 0x7Fu) == 0x1Cu;
}

// 检测下校指令是否为分支/跳转类
bool isLowerBranch(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    // B(0x20), BAL(0x21), JR(0x24), JALR(0x25), IBEQ(0x28), IBNE(0x29), IBLTZ..IBGEZ(0x2C..0x2F)
    return op == 0x20u || op == 0x21u || op == 0x24u || op == 0x25u ||
           op == 0x28u || op == 0x29u || (op >= 0x2Cu && op <= 0x2Fu);
}

// 检测下校指令是否为 XGKICK（带外部 GIF 副作用，块内禁止投机执行，直接拒收交精确解释器）
bool isLowerXgkick(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    if (op != 0x40u)
        return false;
    const uint32_t lo6 = lower & 0x3Fu;
    const uint32_t hi5 = (lower >> 6u) & 0x1Fu;
    // XGKICK 编码：op=0x40, [10:0]=0x6FC (lo6=0x3C, hi5=0x1B)
    return lo6 == 0x3Cu && hi5 == 0x1Bu;
}

} // namespace

// 按 PS2 VU1 下校真实编码解析存储指令：SQ / ISW / SQI / SQD
Vu1LowerStoreDesc DecodeVu1LowerStoreOp(uint32_t lower, bool iBit) noexcept
{
    Vu1LowerStoreDesc desc{};
    if (iBit)
        return desc; // I-bit 置位时下校 32-bit 为立即数 I，不执行下校指令

    const uint32_t op = (lower >> 25u) & 0x7Fu;
    const uint32_t destField = (lower >> 21u) & 0xFu;
    const uint8_t it = static_cast<uint8_t>((lower >> 16u) & 0xFu);
    const uint8_t is = static_cast<uint8_t>((lower >> 11u) & 0xFu);
    const uint8_t fs = static_cast<uint8_t>((lower >> 11u) & 0x1Fu);

    if (op == 0x41u)
    {
        // SQ fs, imm11(it)：基址为 vi[it]，偏移为有符号 11-bit
        desc.kind = Vu1LowerStoreKind::Sq;
        desc.baseViReg = it;
        desc.srcReg = fs;
        desc.laneMask4 = VuDestFieldToLaneMask(destField);
        desc.imm11 = signExtend11(lower);
    }
    else if (op == 0x45u)
    {
        // ISW it, imm11(is)：基址为 vi[is]，源寄存器为 vi[it]
        desc.kind = Vu1LowerStoreKind::Isw;
        desc.baseViReg = is;
        desc.srcReg = it;
        desc.laneMask4 = VuDestFieldToLaneMask(destField);
        desc.imm11 = signExtend11(lower);
    }
    else if (op == 0x40u)
    {
        const uint32_t lo6 = lower & 0x3Fu;
        if (lo6 == 0x35u)
        {
            // SQI fs, (it++)：先按当前 vi[it] 写，再 16-bit 回绕递增 vi[it]
            desc.kind = Vu1LowerStoreKind::Sqi;
            desc.baseViReg = it;
            desc.srcReg = fs;
            desc.laneMask4 = VuDestFieldToLaneMask(destField);
        }
        else if (lo6 == 0x37u)
        {
            // SQD fs, (--it)：先 16-bit 回绕递减 vi[it]，再按更新后地址写
            desc.kind = Vu1LowerStoreKind::Sqd;
            desc.baseViReg = it;
            desc.srcReg = fs;
            desc.laneMask4 = VuDestFieldToLaneMask(destField);
        }
    }
    return desc;
}

// 计算 16KB VU1 数据区真实 qword 索引（0..1023），同步执行 SQI/SQD 的 vi 16-bit 回绕
uint32_t ComputeAndApplyLowerStoreQwordIndex(VU1State &state, const Vu1LowerStoreDesc &desc) noexcept
{
    const uint16_t baseVal = (desc.baseViReg < 16u) ? state.vi[desc.baseViReg] : 0u;
    switch (desc.kind)
    {
    case Vu1LowerStoreKind::Sq:
    case Vu1LowerStoreKind::Isw:
    {
        const int32_t effective = static_cast<int32_t>(baseVal) + static_cast<int32_t>(desc.imm11);
        return static_cast<uint32_t>(effective) & (kVu1DataMemQwords - 1u);
    }
    case Vu1LowerStoreKind::Sqi:
    {
        const uint32_t qwordIdx = static_cast<uint32_t>(baseVal) & (kVu1DataMemQwords - 1u);
        WriteVu1Vi16Wrapped(state, desc.baseViReg, static_cast<uint32_t>(baseVal) + 1u);
        return qwordIdx;
    }
    case Vu1LowerStoreKind::Sqd:
    {
        const uint16_t decVal = static_cast<uint16_t>(baseVal - 1u);
        WriteVu1Vi16Wrapped(state, desc.baseViReg, decVal);
        return static_cast<uint32_t>(decVal) & (kVu1DataMemQwords - 1u);
    }
    case Vu1LowerStoreKind::None:
    default:
        return 0u;
    }
}

// O1 -> O2/O4 静态结构与守卫验证（不满足条件一律拒收并回退精确解释器）
Vu1TranslateRejectReason ValidateBlockPairsForTier(
    Vu1CompiledBlock &block,
    const std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> &flags,
    Vu1NativeTier targetTier) noexcept
{
    if (block.pairCount == 0u || block.pairCount > Vu1CompiledBlock::kMaxPairsPerBlock)
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;

    bool prevWasBranch = false;
    for (uint32_t idx = 0u; idx < block.pairCount; ++idx)
    {
        const Vu1PairFlags &pf = flags[idx];
        const Vu1CompiledPairDesc &pair = block.pairs[idx];

        // 含 XGKICK 的块具备不可回滚外部 GIF 副作用，严格拒绝原生批处理
        if (isLowerXgkick(pair.lower, pair.iBit))
            return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;

        // O1/O2 仅允许纯直线无分支块；O4 仅允许标准倒数第二对分支 + 合法延迟槽
        if (targetTier != Vu1NativeTier::O4 && pf.isBranch)
            return Vu1TranslateRejectReason::BranchNotPenultimatePair;

        // 任何 E-bit / D-bit / T-bit 停机延迟槽、CLIP+FCSET 同对、读写冲突由统一守卫裁决
        const Vu1TranslateRejectReason reason =
            ValidateVu1PairStructure(pf, idx, block.pairCount, prevWasBranch);
        if (reason != Vu1TranslateRejectReason::Supported)
            return reason;

        prevWasBranch = pf.isBranch;
    }

    // O4 额外校验 lane 推测守卫：任一依赖 lane 未证实 clean 则拒绝
    if (targetTier == Vu1NativeTier::O4 &&
        !AreSpeculatedLanesSatisfied(block.reqCleanLaneMask, block.knownCleanLaneMask))
    {
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
    }

    return Vu1TranslateRejectReason::Supported;
}

// 构建单对静态标志与数据区写标记
Vu1PairFlags BuildPairFlagsFromRaw(uint32_t upper,
                                   uint32_t lower,
                                   bool iBit,
                                   bool eBit,
                                   bool dBit,
                                   bool tBit,
                                   bool writesClip,
                                   bool hasRwHazard,
                                   bool &outWritesDataMem) noexcept
{
    Vu1PairFlags pf{};
    pf.isBranch = isLowerBranch(lower, iBit);
    pf.hasEBit = eBit;
    pf.hasDBit = dBit;
    pf.hasTBit = tBit;
    pf.writesClip = writesClip;
    pf.writesFcset = isLowerFcset(lower, iBit);
    pf.hasRwHazard = hasRwHazard;
    const Vu1LowerStoreDesc storeDesc = DecodeVu1LowerStoreOp(lower, iBit);
    outWritesDataMem = (storeDesc.kind != Vu1LowerStoreKind::None);
    (void)upper;
    return pf;
}

// 完整 UndoLog 闭环执行器：入口守卫 -> 入口快照 -> 逐对原生执行 -> 违例/强回放精确回滚
Vu1BlockExecOutcome ExecuteVu1NativeBlockWithUndo(VU1State &state,
                                                  uint8_t *vuData,
                                                  uint32_t dataSize,
                                                  const Vu1CompiledBlock &block,
                                                  const Vu1NativeConfig &cfg,
                                                  bool hasActivePipelineOrXgkick,
                                                  std::atomic<bool> &inFlightGuard,
                                                  Vu1QwordUndoLog &undoLog,
                                                  Vu1NativeRunStats &stats,
                                                  Vu1ExecutePairFn pairExecFn,
                                                  void *userCtx) noexcept
{
    ++stats.entryAttempts;

    // 1) 入口守卫：活跃管线/XGKICK、挂起分支、E-bit/停机延迟槽、块无效均零副作用拒绝
    if (!block.valid || block.pairCount == 0u || pairExecFn == nullptr ||
        hasActivePipelineOrXgkick || state.branchPending || state.ebit)
    {
        ++stats.entryDeclinedByGuard;
        return Vu1BlockExecOutcome::DeclinedByGuard;
    }

    // 2) 非阻塞并发重入守卫，防止重入污染共享 UndoLog
    bool expected = false;
    if (!inFlightGuard.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
    {
        ++stats.entryDeclinedByConcurrency;
        return Vu1BlockExecOutcome::DeclinedByGuard;
    }

    // 3) 保存入口完整 VU1State 快照并重置 UndoLog（O(1) 计数清零，无堆分配）
    const VU1State entrySnapshot = state;
    undoLog.Reset();

    bool ok = true;
    for (uint32_t i = 0u; i < block.pairCount; ++i)
    {
        const Vu1CompiledPairDesc &pair = block.pairs[i];
        // 遇到未覆盖指令、动态冲突或外部副作用，pairExecFn 返回 false，立刻中止并进入回滚
        if (!pairExecFn(state, vuData, dataSize, pair, undoLog, userCtx))
        {
            ok = false;
            break;
        }
        ++stats.pairsExecutedNative;
    }

    // 4) 违例或调试开关 PS2X_VU1_FORCE_FALLBACK_REPLAY=1：精确回滚 16KB 数据区与全部寄存器
    if (!ok || cfg.safety.forceFallbackReplay)
    {
        undoLog.Rollback(vuData, dataSize);
        state = entrySnapshot;
        ++stats.rollbacksTriggered;
        if (cfg.safety.forceFallbackReplay)
            ++stats.forceReplayRollbacks;
        inFlightGuard.store(false, std::memory_order_release);
        return Vu1BlockExecOutcome::RolledBackFallback;
    }

    ++stats.blocksCommitted;
    inFlightGuard.store(false, std::memory_order_release);
    return Vu1BlockExecOutcome::Committed;
}

} // namespace ps2x::vu1
```

#### `ps2_vu1_core.cpp` 主循环接线与守卫回退口径

- **落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp` -> `VU1Core::runCycles(...)` 主循环顶部（现有纯解释器分支之前）。
- **回退口径**：
  - `PS2X_VU1_NATIVE=0`（默认）或全局 `vu1KillSwitch` 跳闸：直接跳过原生槽，100% 走现有精确解释器。
  - 入口守卫拒绝（活跃 FMAC/FDIV/EFU 管线、挂起 XGKICK、挂起分支、E-bit/停机延迟槽、并发重入）：零状态修改，落入精确解释器。
  - 执行期遇未覆盖指令、上下校冲突、不可回滚副作用或 `PS2X_VU1_FORCE_FALLBACK_REPLAY=1`：先 `undoLog.Rollback(m_vuData, kVu1DataMemBytes)` 还原 16KB 数据区，再恢复入口 `VU1State` 快照，随后落入精确解释器重跑该 PC。

```cpp
// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp :: VU1Core::runCycles(...) 循环体顶部
#include "ps2_vu1_native_blocks.h"
#include "runtime/recomp_runtime_gate.h"

{
    const auto &vuCfg = ps2x::vu1::GetVu1NativeConfigOnce();
    auto &recompGate = ps2x::runtime::GetGlobalRecompGate();
    if (vuCfg.enabled && recompGate.isVu1FastPathAllowed())
    {
        const bool hasActivePipeOrKick = hasPendingFmacOrDivOrEfuPipeline() || hasPendingXgkick();
        if (auto *blk = m_nativeBlockCache.lookup(m_state.pc, m_microCodeGeneration, vuCfg.tier))
        {
            const auto outcome = ps2x::vu1::ExecuteVu1NativeBlockWithUndo(
                m_state, m_vuData, kVu1DataMemBytes, *blk, vuCfg,
                hasActivePipeOrKick, m_nativeInFlight, m_undoLog, m_nativeStats,
                &VU1Core::ExecuteCompiledPairBridge, this);
            if (outcome == ps2x::vu1::Vu1BlockExecOutcome::Committed)
            {
                // 整块已精确提交，跳过本轮逐拍解释分发
                continue;
            }
            // DeclinedByGuard / RolledBackFallback：无条件落入下方现有精确解释器
        }
    }
}
```

---

### 2. ② 残留补齐

#### 2.1 V2 Batcher 离屏对照夹具（无窗口直连 `GSDx11BatcherV2` 三路径 + 三铁律）

=== FILE: ps2xRuntime/tests/gs_dx11_batcher_v2_offscreen_test.cpp ===
```cpp
#include "gs_dx11_batcher.h"
#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <wrl/client.h>

namespace
{

uint32_t PackRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) | (static_cast<uint32_t>(a) << 24u);
}

// 无窗口离屏 GPU 读回辅助：将 DYNAMIC 缓冲拷入 STAGING 缓冲后逐字节核对
template <typename T>
bool ReadbackBuffer(ID3D11Device *dev,
                    ID3D11DeviceContext *ctx,
                    ID3D11Buffer *srcBuf,
                    uint32_t firstElem,
                    uint32_t elemCount,
                    std::vector<T> &out) noexcept
{
    if (!dev || !ctx || !srcBuf || elemCount == 0u)
        return false;

    const uint32_t byteSize = elemCount * static_cast<uint32_t>(sizeof(T));
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = byteSize;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    Microsoft::WRL::ComPtr<ID3D11Buffer> staging;
    if (FAILED(dev->CreateBuffer(&desc, nullptr, staging.GetAddressOf())))
        return false;

    D3D11_BOX srcBox{};
    srcBox.left = firstElem * static_cast<uint32_t>(sizeof(T));
    srcBox.right = srcBox.left + byteSize;
    srcBox.top = 0u;
    srcBox.bottom = 1u;
    srcBox.front = 0u;
    srcBox.back = 1u;
    ctx->CopySubresourceRegion(staging.Get(), 0u, 0u, 0u, 0u, srcBuf, 0u, &srcBox);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)))
        return false;
    out.resize(elemCount);
    std::memcpy(out.data(), mapped.pData, byteSize);
    ctx->Unmap(staging.Get(), 0u);
    return true;
}

// 合成通用图元批次（不依赖任何游戏名、特定地址或特定纹理尺寸）
GSPrimitiveBatch MakeSyntheticBatch(uint8_t primType,
                                    bool iip,
                                    bool tme,
                                    float x0,
                                    float y0,
                                    float w,
                                    float h,
                                    uint8_t r,
                                    uint8_t g,
                                    uint8_t b,
                                    uint8_t a,
                                    double z) noexcept
{
    GSPrimitiveBatch batch{};
    batch.state.context.frame.fbp = 0x10u;
    batch.state.context.frame.fbw = 10u; // 640px
    batch.state.context.frame.psm = 0u;  // PSMCT32
    batch.state.context.frame.fbmsk = 0u;
    batch.state.context.zbuf.zbp = 0x20u;
    batch.state.context.zbuf.psm = 0u;
    batch.state.context.zbuf.zmask = false;
    batch.state.context.scissor.x0 = 0u;
    batch.state.context.scissor.y0 = 0u;
    batch.state.context.scissor.x1 = 639u;
    batch.state.context.scissor.y1 = 447u;
    batch.state.prim.type = primType;
    batch.state.prim.iip = iip;
    batch.state.prim.tme = tme;

    if (tme)
    {
        batch.state.context.tex0.tbp0 = 0x100u;
        batch.state.context.tex0.tbw = 4u;
        batch.state.context.tex0.psm = 0x13u; // PSMT8 (CLUT 索引纹理)
        batch.state.context.tex0.tw = 8u;
        batch.state.context.tex0.th = 8u;
        batch.state.textureWidth = 256u;
        batch.state.textureHeight = 256u;
    }

    auto fillV = [&](GSVertex &v, float px, float py, uint8_t cr, uint8_t cg, uint8_t cb, uint8_t ca, double vz) {
        v.x = px; v.y = py; v.z = vz;
        v.r = cr; v.g = cg; v.b = cb; v.a = ca;
        v.q = 1.0f; v.s = px / 256.0f; v.t = py / 256.0f;
        v.u = static_cast<int32_t>(px); v.v = static_cast<int32_t>(py);
    };

    if (primType == GS_PRIM_SPRITE)
    {
        batch.vertexCount = 2u;
        fillV(batch.vertices[0], x0, y0, 10u, 20u, 30u, 40u, z * 0.5);
        // PS2 Sprite 规范：颜色与深度统一继承尾顶点 v1
        fillV(batch.vertices[1], x0 + w, y0 + h, r, g, b, a, z);
    }
    else
    {
        batch.vertexCount = 3u;
        fillV(batch.vertices[0], x0, y0, 11u, 22u, 33u, 44u, z);
        fillV(batch.vertices[1], x0 + w, y0, 55u, 66u, 77u, 88u, z);
        fillV(batch.vertices[2], x0, y0 + h, r, g, b, a, z);
    }
    return batch;
}

GSDx11Bbox MakeBox(int32_t x0, int32_t y0, int32_t x1, int32_t y1) noexcept
{
    GSDx11Bbox b{};
    b.valid = true;
    b.minX = x0; b.minY = y0; b.maxX = x1; b.maxY = y1;
    return b;
}

} // namespace

int main()
{
    // 无窗口创建 DX11 离屏设备（硬件优先，自动回退 WARP）
    GSDx11Device device{};
    GSDx11Config initCfg{};
    if (!device.Initialize(initCfg))
    {
        std::fprintf(stderr, "[FAIL] Offscreen GSDx11Device::Initialize failed\n");
        return 1;
    }

    ID3D11Device *dev = device.Device();
    ID3D11DeviceContext *ctx = device.Context();
    GSDx11BlendMapping defaultBm{};
    defaultBm.supported = true;

    // -------------------------------------------------------------------------
    // 路径 1：常规直传顶点流（VB）+ R6-1 fbp/zbp << 5 块号校验
    // -------------------------------------------------------------------------
    {
        GSDx11Config cfg{};
        cfg.useBatcherV2MaxPrims = 64u;
        cfg.useBatcherV2SpriteIb = false;
        cfg.useBatcherV2UavInst = false;

        GSDx11BatcherV2 batcher{};
        if (!batcher.Initialize(device, cfg))
            return 2;

        const auto b0 = MakeSyntheticBatch(GS_PRIM_TRIANGLE, false, false, 10.0f, 10.0f, 20.0f, 20.0f, 200u, 100u, 50u, 255u, 1024.25);
        const auto b1 = MakeSyntheticBatch(GS_PRIM_TRIANGLE, false, false, 40.0f, 10.0f, 20.0f, 20.0f, 10u, 20u, 30u, 255u, 2048.50);
        const auto k0 = GSDx11BatcherV2::BuildBatchKey(b0, defaultBm, 0u, 1u, 1ull);
        const auto k1 = GSDx11BatcherV2::BuildBatchKey(b1, defaultBm, 0u, 1u, 1ull);

        batcher.Append(b0, k0, defaultBm, MakeBox(10, 10, 30, 30));
        if (!batcher.CanMerge(b1, k1, MakeBox(40, 10, 60, 30), true))
            return 3;
        batcher.Append(b1, k1, defaultBm, MakeBox(40, 10, 60, 30));

        GSDx11BatchV2Submission sub{};
        if (!batcher.BuildAndUpload(device, cfg, false, sub) ||
            sub.indexedSprite || sub.uavInstanced || sub.primCount != 2u || sub.vertexCount != 6u)
            return 4;

        std::vector<GSDx11BatchVertexV2> verts;
        std::vector<GSDx11BatchCbV2> cbs;
        if (!ReadbackBuffer(dev, ctx, sub.vb, sub.startVertex, sub.vertexCount, verts) ||
            !ReadbackBuffer(dev, ctx, sub.batchCb, 0u, 1u, cbs))
            return 5;

        const uint32_t expCol0 = PackRgba(200u, 100u, 50u, 255u);
        const uint32_t expCol1 = PackRgba(10u, 20u, 30u, 255u);
        if (verts[0].colorRgba != expCol0 || verts[2].colorRgba != expCol0 ||
            verts[3].colorRgba != expCol1 || verts[5].colorRgba != expCol1 ||
            cbs[0].fbInfo[0] != (0x10u << 5u) || cbs[0].zInfo[0] != (0x20u << 5u))
            return 6;

        batcher.ClearPending();
        batcher.EndFrame();
    }

    // -------------------------------------------------------------------------
    // 路径 2：Sprite 静态索引缓冲（IB）+ CLUT 纹理常量（texCb）
    // -------------------------------------------------------------------------
    {
        GSDx11Config cfg{};
        cfg.useBatcherV2MaxPrims = 64u;
        cfg.useBatcherV2SpriteIb = true;
        cfg.useBatcherV2UavInst = false;

        GSDx11BatcherV2 batcher{};
        if (!batcher.Initialize(device, cfg))
            return 10;

        const auto s0 = MakeSyntheticBatch(GS_PRIM_SPRITE, false, true, 0.0f, 0.0f, 32.0f, 16.0f, 0xAAu, 0xBBu, 0xCCu, 0xFFu, 500.0);
        const auto s1 = MakeSyntheticBatch(GS_PRIM_SPRITE, false, true, 64.0f, 0.0f, 32.0f, 16.0f, 0x11u, 0x22u, 0x33u, 0xFFu, 600.0);
        const auto ks0 = GSDx11BatcherV2::BuildBatchKey(s0, defaultBm, 5u, 7u, 2ull);
        const auto ks1 = GSDx11BatcherV2::BuildBatchKey(s1, defaultBm, 5u, 7u, 2ull);

        batcher.Append(s0, ks0, defaultBm, MakeBox(0, 0, 32, 16));
        if (!batcher.CanMerge(s1, ks1, MakeBox(64, 0, 96, 16), true))
            return 11;
        batcher.Append(s1, ks1, defaultBm, MakeBox(64, 0, 96, 16));

        GSDx11BatchV2Submission sub{};
        if (!batcher.BuildAndUpload(device, cfg, true, sub) ||
            !sub.indexedSprite || sub.uavInstanced || sub.ib == nullptr ||
            sub.primCount != 2u || sub.vertexCount != 8u || batcher.Stats().spriteIbDraws != 1ull)
            return 12;

        std::vector<GSDx11BatchVertexV2> verts;
        std::vector<GSDx11BatchCbV2> cbs;
        if (!ReadbackBuffer(dev, ctx, sub.vb, sub.startVertex, sub.vertexCount, verts) ||
            !ReadbackBuffer(dev, ctx, sub.batchCb, 0u, 1u, cbs))
            return 13;

        const uint32_t expS0 = PackRgba(0xAAu, 0xBBu, 0xCCu, 0xFFu);
        for (size_t i = 0; i < 4; ++i)
        {
            if (verts[i].colorRgba != expS0)
                return 14;
        }
        // 验证 CLUT 槽号与 USE_IDXTEX(bit1) 标志精确写入 b0
        if (cbs[0].flags[1] != 5u || (cbs[0].flags[2] & 2u) == 0u)
            return 15;
    }

    // -------------------------------------------------------------------------
    // 路径 3：UAV Instanced + 三大保守拆批铁律验证
    // -------------------------------------------------------------------------
    {
        GSDx11Config cfg{};
        cfg.useBatcherV2MaxPrims = 64u;
        cfg.useBatcherV2SpriteIb = false;
        cfg.useBatcherV2UavInst = true;

        GSDx11BatcherV2 batcher{};
        if (!batcher.Initialize(device, cfg))
            return 20;

        const auto t0 = MakeSyntheticBatch(GS_PRIM_TRIANGLE, true, true, 0.0f, 0.0f, 16.0f, 16.0f, 100u, 150u, 200u, 255u, 100.0);
        const auto t1 = MakeSyntheticBatch(GS_PRIM_TRIANGLE, true, true, 32.0f, 0.0f, 16.0f, 16.0f, 100u, 150u, 200u, 255u, 100.0);
        const auto tOverlap = MakeSyntheticBatch(GS_PRIM_TRIANGLE, true, true, 8.0f, 8.0f, 16.0f, 16.0f, 100u, 150u, 200u, 255u, 100.0);

        const auto kt0 = GSDx11BatcherV2::BuildBatchKey(t0, defaultBm, 2u, 10u, 5ull);
        const auto kt1 = GSDx11BatcherV2::BuildBatchKey(t1, defaultBm, 2u, 10u, 5ull);
        const auto ktDiffClutSlot = GSDx11BatcherV2::BuildBatchKey(t1, defaultBm, 3u, 10u, 5ull);
        const auto ktDiffClutEpoch = GSDx11BatcherV2::BuildBatchKey(t1, defaultBm, 2u, 11u, 5ull);

        batcher.Append(t0, kt0, defaultBm, MakeBox(0, 0, 16, 16));

        // 铁律 1：严禁跨 CLUT 合批（clutSlot 或 clutEpoch 任一不同必须拆批）
        if (batcher.CanMerge(t1, ktDiffClutSlot, MakeBox(32, 0, 48, 16), true) ||
            batcher.CanMerge(t1, ktDiffClutEpoch, MakeBox(32, 0, 48, 16), true) ||
            batcher.Stats().stateSplits != 2ull)
        {
            std::fprintf(stderr, "[FAIL] Rule1 violated: cross-CLUT must split\n");
            return 21;
        }

        // 铁律 2：缺字段 key（fbw==0 或 tme==1 且 tbw==0 -> keyComplete==0）强制保守拆批
        auto tIncomplete = t1;
        tIncomplete.state.context.frame.fbw = 0u;
        const auto kInc = GSDx11BatcherV2::BuildBatchKey(tIncomplete, defaultBm, 2u, 10u, 5ull);
        if (kInc.keyComplete != 0u ||
            batcher.CanMerge(tIncomplete, kInc, MakeBox(64, 0, 80, 16), true) ||
            batcher.Stats().incompleteKeySplits != 1ull)
        {
            std::fprintf(stderr, "[FAIL] Rule2 violated: incomplete key must split\n");
            return 22;
        }

        // 铁律 3：UAV BBox 重叠必须拆批（allowUavOverlap == false）
        if (batcher.CanMerge(tOverlap, kt0, MakeBox(8, 8, 24, 24), false) ||
            batcher.Stats().uavOverlapSplits != 1ull)
        {
            std::fprintf(stderr, "[FAIL] Rule3 violated: UAV overlapping bbox must split\n");
            return 23;
        }

        // 正常同 CLUT 无重叠合批
        if (!batcher.CanMerge(t1, kt1, MakeBox(32, 0, 48, 16), false))
            return 24;
        batcher.Append(t1, kt1, defaultBm, MakeBox(32, 0, 48, 16));

        GSDx11BatchV2Submission sub{};
        if (!batcher.BuildAndUpload(device, cfg, true, sub))
            return 25;

        if (batcher.SupportsInstancing())
        {
            if (!sub.uavInstanced || sub.instSrv == nullptr || sub.ib == nullptr ||
                sub.primCount != 2u || batcher.Stats().instancedDraws != 1ull)
                return 26;

            std::vector<GSDx11BatchCbV2> cbs;
            if (!ReadbackBuffer(dev, ctx, sub.batchCb, 0u, 1u, cbs) ||
                cbs[0].flags[1] != 2u || cbs[0].flags[3] != sub.baseInstance)
                return 27;
        }
    }

    std::printf("[PASS] gs_dx11_batcher_v2_offscreen_test: 3 draw paths & 3 split rules verified.\n");
    return 0;
}
```

#### 2.2 D9 Present Helper 落地（防重复拷贝 + 整帧 `alpha==0xFF` 直传 + 残余列/尾行清理）

- **新配置项**（落点：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`）：
  - 字段：`bool usePresentHelper = false;`
  - 环境变量：`PS2X_DX11_PRESENT_HELPER=0`（默认关闭，关时走原 `Present` 旧路径）。

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.h ===
```h
#pragma once

#include <cstdint>
#include <vector>

namespace ps2x::gs::dx11
{

enum class PresentPathTaken : uint8_t
{
    DirectZeroCopy = 0u,  // 整帧 alpha==0xFF 且布局无残余区，零拷贝直传
    ReusedCached = 1u,    // 同一 vramWriteEpoch + displaySignature，跳过重复回拷
    StagedConverted = 2u, // 经 staging 补全 alpha 并清理收缩残余列/尾行
};

struct PresentFrameInput
{
    const uint32_t *srcPixels = nullptr; // 已解 swizzle 的源 RGBA8888 指针
    uint32_t width = 0u;                 // 本帧有效宽度（像素）
    uint32_t height = 0u;                // 本帧有效高度（像素）
    uint32_t srcStridePixels = 0u;       // 源行步长（像素）
    uint32_t surfaceWidth = 0u;          // 目标画布总宽（像素，>= width）
    uint32_t surfaceHeight = 0u;         // 目标画布总高（像素，>= height）
    uint64_t vramWriteEpoch = 0ull;      // VRAM 写入代数（防重复拷贝键）
    uint64_t displaySignature = 0ull;    // 显示寄存器签名（防重复拷贝键）
    bool isLinearRgba32 = false;         // 仅线性 PSMCT32 才允许评估直传
};

struct PresentFrameResult
{
    const uint8_t *pixels = nullptr;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t strideBytes = 0u;
    PresentPathTaken path = PresentPathTaken::StagedConverted;
};

struct PresentHelperStats
{
    uint64_t directPasses = 0ull;
    uint64_t cachedReuses = 0ull;
    uint64_t stagedCopies = 0ull;
    uint64_t widthShrinkClears = 0ull;
    uint64_t tailRowClears = 0ull;
};

class GSDx11PresentHelper
{
public:
    GSDx11PresentHelper() noexcept = default;

    void Reset() noexcept;

    // 探测整帧 alpha 是否全为 0xFF（x86-64-v2 基线 SSE2 加速，无 AVX2/AVX-512 依赖）
    static bool IsFrameAlphaAllOpaque(const uint32_t *pixels,
                                      uint32_t width,
                                      uint32_t height,
                                      uint32_t stridePixels) noexcept;

    PresentFrameResult PreparePresent(const PresentFrameInput &in) noexcept;
    const PresentHelperStats &Stats() const noexcept { return m_stats; }

private:
    std::vector<uint32_t> m_staging{};
    uint32_t m_stagingStridePixels = 0u;
    uint32_t m_stagingHeight = 0u;
    uint32_t m_prevValidWidth = 0u;
    uint32_t m_prevValidHeight = 0u;
    uint64_t m_lastEpoch = 0ull;
    uint64_t m_lastDisplaySig = 0ull;
    bool m_hasValidStaging = false;
    PresentHelperStats m_stats{};
};

} // namespace ps2x::gs::dx11
```

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_present_helper.cpp ===
```cpp
#include "gs_dx11_present_helper.h"

#include <algorithm>
#include <cstring>

#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86_FP)
#include <emmintrin.h> // x86-64-v2 基线保证 SSE2 可用
#define PS2X_PRESENT_HAS_SSE2 1
#else
#define PS2X_PRESENT_HAS_SSE2 0
#endif

namespace ps2x::gs::dx11
{

namespace
{
constexpr uint32_t kOpaqueBlackRgba = 0xFF000000u;
} // namespace

void GSDx11PresentHelper::Reset() noexcept
{
    m_stagingStridePixels = 0u;
    m_stagingHeight = 0u;
    m_prevValidWidth = 0u;
    m_prevValidHeight = 0u;
    m_lastEpoch = 0ull;
    m_lastDisplaySig = 0ull;
    m_hasValidStaging = false;
}

bool GSDx11PresentHelper::IsFrameAlphaAllOpaque(const uint32_t *pixels,
                                                uint32_t width,
                                                uint32_t height,
                                                uint32_t stridePixels) noexcept
{
    if (!pixels || width == 0u || height == 0u || stridePixels < width)
        return false;

    uint32_t accAlpha = 0xFF000000u;
    for (uint32_t y = 0u; y < height; ++y)
    {
        const uint32_t *row = pixels + static_cast<size_t>(y) * stridePixels;
        uint32_t x = 0u;

#if PS2X_PRESENT_HAS_SSE2
        // 每拍 4 像素按位与归约，只要出现任意 alpha != 0xFF 立刻短路返回，节省 DDR3 UMA 带宽
        __m128i vAcc = _mm_set1_epi32(static_cast<int>(0xFF000000u));
        for (; x + 4u <= width; x += 4u)
        {
            const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(row + x));
            vAcc = _mm_and_si128(vAcc, v);
        }
        alignas(16) uint32_t lanes[4];
        _mm_store_si128(reinterpret_cast<__m128i *>(lanes), vAcc);
        accAlpha &= lanes[0] & lanes[1] & lanes[2] & lanes[3];
        if ((accAlpha & 0xFF000000u) != 0xFF000000u)
            return false;
#endif

        for (; x < width; ++x)
        {
            accAlpha &= row[x];
        }
        if ((accAlpha & 0xFF000000u) != 0xFF000000u)
            return false;
    }
    return true;
}

PresentFrameResult GSDx11PresentHelper::PreparePresent(const PresentFrameInput &in) noexcept
{
    PresentFrameResult out{};
    if (!in.srcPixels || in.width == 0u || in.height == 0u)
        return out;

    const uint32_t outW = std::max(in.surfaceWidth, in.width);
    const uint32_t outH = std::max(in.surfaceHeight, in.height);
    const uint32_t srcStride = std::max(in.srcStridePixels, in.width);

    // 1) 防重复拷贝：同一 VRAM 写入代数与显示签名，直接复用已落盘 staging
    if (m_hasValidStaging &&
        in.vramWriteEpoch == m_lastEpoch &&
        in.displaySignature == m_lastDisplaySig &&
        m_stagingStridePixels == outW &&
        m_stagingHeight == outH)
    {
        ++m_stats.cachedReuses;
        out.pixels = reinterpret_cast<const uint8_t *>(m_staging.data());
        out.width = outW;
        out.height = outH;
        out.strideBytes = outW * 4u;
        out.path = PresentPathTaken::ReusedCached;
        return out;
    }

    // 2) 直传分流：仅线性 RGBA32、无 stride/几何残余、且整帧 alpha==0xFF 才允许直传
    const bool noResidualGeometry = (in.width == outW) && (in.height == outH) && (srcStride == outW);
    if (in.isLinearRgba32 && noResidualGeometry &&
        IsFrameAlphaAllOpaque(in.srcPixels, in.width, in.height, srcStride))
    {
        ++m_stats.directPasses;
        m_prevValidWidth = in.width;
        m_prevValidHeight = in.height;
        m_lastEpoch = in.vramWriteEpoch;
        m_lastDisplaySig = in.displaySignature;
        m_hasValidStaging = false;

        out.pixels = reinterpret_cast<const uint8_t *>(in.srcPixels);
        out.width = outW;
        out.height = outH;
        out.strideBytes = outW * 4u;
        out.path = PresentPathTaken::DirectZeroCopy;
        return out;
    }

    // 3) Staging 回拷：复用缓冲（避免每帧反复分配），强制补齐 alpha=0xFF，清理残余列/尾行
    const size_t needPixels = static_cast<size_t>(outW) * outH;
    const bool geometryChanged = (m_stagingStridePixels != outW || m_stagingHeight != outH);
    if (m_staging.size() < needPixels)
    {
        m_staging.resize(needPixels, kOpaqueBlackRgba);
    }
    else if (geometryChanged)
    {
        std::fill_n(m_staging.data(), needPixels, kOpaqueBlackRgba);
    }

    const uint32_t clearRightEnd = std::min(outW, std::max(m_prevValidWidth, outW));
    const bool needWidthShrinkClear = (in.width < clearRightEnd);

    for (uint32_t y = 0u; y < in.height; ++y)
    {
        const uint32_t *srcRow = in.srcPixels + static_cast<size_t>(y) * srcStride;
        uint32_t *dstRow = m_staging.data() + static_cast<size_t>(y) * outW;

        for (uint32_t x = 0u; x < in.width; ++x)
        {
            dstRow[x] = srcRow[x] | kOpaqueBlackRgba;
        }
        // 宽度收缩清残余列：[in.width, clearRightEnd)
        if (needWidthShrinkClear)
        {
            std::fill(dstRow + in.width, dstRow + clearRightEnd, kOpaqueBlackRgba);
        }
    }
    if (needWidthShrinkClear)
    {
        ++m_stats.widthShrinkClears;
    }

    // 尾部清行：高度收缩或画布高于有效高度时清理 [in.height, clearBottomEnd)
    const uint32_t clearBottomEnd = std::min(outH, std::max(m_prevValidHeight, outH));
    if (in.height < clearBottomEnd)
    {
        for (uint32_t y = in.height; y < clearBottomEnd; ++y)
        {
            uint32_t *dstRow = m_staging.data() + static_cast<size_t>(y) * outW;
            std::fill(dstRow, dstRow + outW, kOpaqueBlackRgba);
        }
        ++m_stats.tailRowClears;
    }

    m_stagingStridePixels = outW;
    m_stagingHeight = outH;
    m_prevValidWidth = in.width;
    m_prevValidHeight = in.height;
    m_lastEpoch = in.vramWriteEpoch;
    m_lastDisplaySig = in.displaySignature;
    m_hasValidStaging = true;
    ++m_stats.stagedCopies;

    out.pixels = reinterpret_cast<const uint8_t *>(m_staging.data());
    out.width = outW;
    out.height = outH;
    out.strideBytes = outW * 4u;
    out.path = PresentPathTaken::StagedConverted;
    return out;
}

} // namespace ps2x::gs::dx11
```

- **`GSDx11Backend::Present` 接入落点**（`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`，保持现有 `mtx_` 锁序与粘性 `deviceLost_` 回退不变）：

```cpp
// 落点：ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp :: GSDx11Backend::Present
// 插入位置：完成显示帧线性 RGBA 源准备后、回填 PresentationFrame 返回前
if (config_.usePresentHelper && !deviceLost_)
{
    ps2x::gs::dx11::PresentFrameInput pin{};
    pin.srcPixels = reinterpret_cast<const uint32_t *>(linearRgbaSrcPtr);
    pin.width = dispWidth;
    pin.height = dispHeight;
    pin.srcStridePixels = dispStridePixels;
    pin.surfaceWidth = surfaceWidth;
    pin.surfaceHeight = surfaceHeight;
    pin.vramWriteEpoch = vramWriteEpoch_;
    pin.displaySignature = ComputeDisplayRegSignature(request);
    pin.isLinearRgba32 = (dispPsm == 0u); // 仅 PSMCT32 线性帧参与直传评估

    const auto pres = presentHelper_.PreparePresent(pin);
    if (pres.pixels != nullptr)
    {
        frame.pixels = pres.pixels;
        frame.width = pres.width;
        frame.height = pres.height;
        frame.strideBytes = pres.strideBytes;
        return frame;
    }
}
```

#### 2.3 `PS2X_FAST_ITER` + Ninja/sccache 核对与 T0–T3 采样口径

- **`ReleaseMode.cmake` 核对**：`PS2X_FAST_ITER` 默认 `OFF`，发布基线不受任何影响；`ON` 时移除 `/GL`、`/LTCG`、`INTERPROCEDURAL_OPTIMIZATION_RELEASE`，保留 `/O2 /Ob2 /Oi /Gy /Gw /GF /Zc:inline /DNDEBUG /GS- /fp:precise`（保护 VU1 位精确浮点）。
- **`dev_build_ninja.ps1` 增补接线**（落点：`dx11_work/03_impl/dev_build_ninja.ps1` 第 60–90 行，显式透传 `-DPS2X_FAST_ITER`）：

```powershell
# 落点：dx11_work/03_impl/dev_build_ninja.ps1（替换 $ltoFlag 与 $cfgArgs 构造段）
    $ltoFlag      = if ($ReleaseLto)   { "ON" }  else { "OFF" }
    $fastIterFlag = if ($ReleaseLto)   { "OFF" } else { "ON" }
    $pchFlag      = if ($useSccache -and -not $KeepPch) { "OFF" } else { "ON" }
    $unityFlag    = if ($DisableUnity) { "OFF" } else { "ON" }
    $scFlag       = if ($useSccache)   { "ON" }  else { "OFF" }

    $cfgArgs = @(
        "-S", $root,
        "-B", $build,
        "-G", "Ninja",
        "-DCMAKE_MAKE_PROGRAM=$($ninjaCmd.Source)",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=cl.exe",
        "-DCMAKE_CXX_COMPILER=cl.exe",
        "-DCMAKE_POLICY_DEFAULT_CMP0141=NEW",
        "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded",
        "-DPS2X_FAST_ITER=$fastIterFlag",
        "-DPS2X_ENABLE_SCCACHE=$scFlag",
        "-DPS2X_ENABLE_LTO=$ltoFlag",
        "-DPS2X_ENABLE_RUNNER_PCH=$pchFlag",
        "-DPS2X_ENABLE_RUNNER_UNITY_BUILD=$unityFlag",
        "-DPS2X_RUNNER_UNITY_BUILD_BATCH_SIZE=$UnityBatchSize",
        "-DPS2X_ENABLE_DX11=$Dx11",
        "-DPS2X_ENABLE_OPENGL=$OpenGL",
        "-DPS2X_BUILD_RECOMP=OFF",
        "-DPS2X_BUILD_ANALYZER=OFF",
        "-DPS2X_BUILD_TEST=OFF",
        "-DPS2X_BUILD_STUDIO=OFF"
    )
```

- **T0–T3 采样口径（只定操作与结构判据，不预设加速比）**：
  - **T0（冷构建）**：清理 `dx11_work\ninja_build`，执行 `.\dev_build_ninja.ps1 -Reconfigure -ZeroStats -Jobs 4`。核验 `EXIT=0`、编译命令无 `/GL` `/LTCG` 且含 `/O2 /Ob2 /fp:precise`、`sccache --show-stats` 中 `Non-cacheable == 0`、`Compile requests > 0`。
  - **T1（noop 空构建）**：不改任何源码直接执行 `.\dev_build_ninja.ps1 -ZeroStats -Jobs 4`。核验 Ninja 输出 `no work to do`、`Compile requests == 0`、`EXIT=0`。
  - **T2（单文件 touch 增量）**：仅修改 1 个 `.cpp`（例如在 `gs_dx11_batcher.cpp` 末尾加空注释）后执行 `.\dev_build_ninja.ps1 -ZeroStats -Jobs 4`。核验 `Non-cacheable == 0`、`Cache misses <= 2`（仅改动翻译单元或其所在 Unity 批）、产物通过离屏冒烟测试。
  - **T3（二轮 noop 校验）**：T2 后不改文件再执行 `.\dev_build_ninja.ps1 -ZeroStats -Jobs 4`。核验 `no work to do`、`EXIT=0`；发布构建回归时加 `-ReleaseLto` 验证 `LTO=ON, FAST_ITER=OFF` 恢复基线。

---

### 3. S1 → S2 → S3 合入顺序表

| 阶段 | 前置条件 | 独立默认 0 开关 | 自检 / 熔断骨架落点 | 可回退点与回退动作 | 禁改红线 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **S1 地基** | 无（仅头文件与门控成员接线） | `PS2X_RECOMP_SELFCHECK=0` | `recomp_runtime_gate.h` + `PS2Runtime::initialize()` 末尾；`EeSafepointControl` + `SelfCheckKillSwitch` | 设为 `0` 即零执行路径触碰；自检失败自动 `tripEeFastPath()` + `tripVu1FastPath()` | 禁止改动任何 EE/VU1 执行循环与解释器语义 |
| **S2 EE 快分派** | S1 已合入且 `CompareEeSnapshots` 断言全绿；`function_emitter.cpp` 离线编译通过且关开关字节 diff 为空 | `PS2X_RECOMP_FAST_DISPATCH=0`、`PS2X_RECOMP_SAFEPOINTS=0`、`PS2X_RECOMP_CLOSED_LOOP=0`、`PS2X_RECOMP_NATIVE_STATE=0` | `function_emitter.cpp`（去直线 PC 回写 + 回边安全点）+ `EeScheduler::runSlice` + SMC 写入点 `notifyCodeModified()` | 任一开关置 `0` 或触发 `tripEeFastPath()` 立刻退出闭合循环并切回 `runSliceBaseline` | 禁止在指令或延迟槽中间插安全点；禁止删除/改写 `runSliceBaseline` |
| **S3 VU1 块级 Native** | S1 已合入且 `CompareVu1Snapshots` / `vu1_guards_selfcheck` 全绿 | `PS2X_VU1_NATIVE=0`、`PS2X_VU1_NATIVE_TIER=O1`、`PS2X_VU1_FORCE_FALLBACK_REPLAY=0`、`PS2X_VU1_UNDO_CHECK=0` | `ps2_vu1_native_blocks.{h,cpp}`（真实下校编码解算 + `UndoLog` 闭环）+ `ps2_vu1_core.cpp` 主循环入口槽 | `PS2X_VU1_NATIVE=0` 或 `tripVu1FastPath()` 永久关闭原生块；运行期违例当拍 `undoLog.Rollback` + 恢复入口 `VU1State` 交回精确解释器 | 禁止改动现有纯解释器基线；禁止绕过活跃管线/XGKICK/E-bit 守卫；禁止使用已证伪的 `preserve_none` 或硬编码游戏/地址特化 |
WebChannel 会话已建立并关闭 (SID=91fvAW...cPpg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_3302e0239b9cb50b requestId=r_ccb90b300d4f92c0 responseId=rc_e4914e2171e4e5b4
生成遥测: 出 12.9K tok · 解码 155.7 t/s (峰值 202) · 端到端 122.7 t/s · 首字 14.9s · 总 104.7s

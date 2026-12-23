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
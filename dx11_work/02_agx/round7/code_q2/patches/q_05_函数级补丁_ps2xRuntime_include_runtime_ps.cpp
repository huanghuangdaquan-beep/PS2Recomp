// === PATCH TARGET A: ps2xRuntime/include/runtime/ps2_vu1.h (在 VU1Interpreter private: 尾部增补) ===
    // 以下为 VU1 块级 native 快速路径状态（默认 PS2X_VU1_NATIVE=0 时不激活，零行为变更）
    bool tryExecuteNativeBlock(uint8_t *vuCode,
                               uint32_t codeSize,
                               uint8_t *vuData,
                               uint32_t dataSize,
                               GS &gs,
                               PS2Memory *memory,
                               uint64_t budgetEnd,
                               ps2x::vu1::Vu1QwordUndoLog &undoLog);

    bool compileNativeBlockAtPc(uint8_t *vuCode,
                                uint32_t codeSize,
                                PS2Memory *memory,
                                uint32_t startPc,
                                ps2x::vu1::Vu1NativeTier targetTier,
                                ps2x::vu1::Vu1CompiledBlock &outBlock);

    ps2x::vu1::Vu1CompiledBlockCache m_nativeBlockCache{};
    ps2x::vu1::Vu1QwordUndoLog m_undoLog{};
    ps2x::vu1::Vu1Mem16KBConcurrencyGuard m_memConcurrencyGuard{};
    ps2x::vu1::Vu1NativeRunStats m_nativeStats{};
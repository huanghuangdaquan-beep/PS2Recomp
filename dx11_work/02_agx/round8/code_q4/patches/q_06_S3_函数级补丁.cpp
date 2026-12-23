// === 插入位置 1：ps2xRuntime/include/runtime/ps2_vu1.h 顶部 include ===
#include "vu/ps2_vu1_native_blocks.h" // 若构建路径从 src/lib/vu 引用，则改为对应相对/包含路径

// === 插入位置 2：class VU1Interpreter public: 区域 ===
    inline const ps2x::vu1::Vu1NativeRunStats &nativeRunStats() const noexcept
    {
        return m_nativeStats;
    }

    inline void invalidateNativeBlockCache() noexcept
    {
        m_nativeBlockCache.invalidateAll();
    }

// === 插入位置 3：class VU1Interpreter private: 区域尾部 ===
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
#pragma once

#include "ps2_vu1_safety_guards.h"
#include "runtime/ps2_vu1.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ps2x::vu1
{

enum class Vu1NativeTier : uint8_t
{
    Off = 0u,
    O1  = 1u, // 消除逐拍空管线检查与冗余外部分发，允许块内 advanceTo
    O2  = 2u, // 无分支、无动态停顿直线对组批量发射
    O4  = 4u, // 静态依赖与倒数第二对分支+延迟槽基本块原生执行
};

struct Vu1NativeConfig
{
    bool enabled = false;                   // PS2X_VU1_NATIVE=1（默认 0）
    Vu1NativeTier tier = Vu1NativeTier::O1; // PS2X_VU1_NATIVE_TIER=O1|O2|O4（默认 O1）
    Vu1SafetyDebugConfig safety{};          // PS2X_VU1_FORCE_FALLBACK_REPLAY / PS2X_VU1_UNDO_CHECK
};

inline const Vu1NativeConfig &GetVu1NativeConfigOnce() noexcept
{
    static const Vu1NativeConfig kCfg = []() noexcept {
        Vu1NativeConfig cfg{};
        const char *en = std::getenv("PS2X_VU1_NATIVE");
        cfg.enabled = en != nullptr &&
                      (std::strcmp(en, "1") == 0 || std::strcmp(en, "true") == 0 ||
                       std::strcmp(en, "TRUE") == 0 || std::strcmp(en, "on") == 0);

        const char *tierRaw = std::getenv("PS2X_VU1_NATIVE_TIER");
        if (tierRaw != nullptr)
        {
            if (std::strcmp(tierRaw, "O4") == 0 || std::strcmp(tierRaw, "o4") == 0 || std::strcmp(tierRaw, "4") == 0)
                cfg.tier = Vu1NativeTier::O4;
            else if (std::strcmp(tierRaw, "O2") == 0 || std::strcmp(tierRaw, "o2") == 0 || std::strcmp(tierRaw, "2") == 0)
                cfg.tier = Vu1NativeTier::O2;
            else
                cfg.tier = Vu1NativeTier::O1;
        }
        cfg.safety = LoadVu1SafetyDebugConfigFromEnvOnce();
        return cfg;
    }();
    return kCfg;
}

// 下校写 16KB VU1 数据内存的精确类型（用于 UndoLog 正确计算写前目标 qword）
enum class Vu1LowerStoreKind : uint8_t
{
    None = 0u,
    SqOrIsw = 1u, // SQ(0x41) / ISW(0x45)：地址 = (vi[it] + imm11) & 0x3FF
    Sqi = 2u,     // SQI(0x40, lo6=0x35)：地址 = vi[it] & 0x3FF（后递增）
    Sqd = 3u,     // SQD(0x40, lo6=0x37)：地址 = (vi[it] - 1) & 0x3FF（预递减）
};

// 单个基本块内单条指令对的静态预编译描述
struct Vu1CompiledPairDesc
{
    uint32_t pc = 0u;
    uint32_t lower = 0u;
    uint32_t upper = 0u;
    uint8_t upperDstVf = 0u;
    uint8_t upperDestMask4 = 0u;
    uint8_t lowerDstVf = 0u;
    uint8_t effectiveLowerVfMask4 = 0u; // 同 VF 碰撞：上校优先，下校仅保留不重叠 lane
    uint8_t staticStallCycles = 0u;     // O4 静态依赖停顿拍数
    Vu1LowerStoreKind storeKind = Vu1LowerStoreKind::None;
    bool iBit = false;
    bool eBit = false;
    bool dBit = false;
    bool tBit = false;
    bool isBranch = false;
};

// 静态预编译块结构（固定上限 64 对，零堆分配，控 12GB DDR3 UMA 内存占用）
struct Vu1CompiledBlock
{
    static constexpr uint32_t kMaxPairsPerBlock = 64u;

    uint32_t startPc = 0u;
    uint32_t pairCount = 0u;
    uint32_t totalCycles = 0u;
    uint64_t codeGeneration = 0ull;
    uint64_t reqCleanLaneMask = 0ull;   // O4 推测依赖的 clean lane 掩码
    uint64_t knownCleanLaneMask = 0ull; // 块入口验证通过的 clean lane 掩码
    Vu1NativeTier compiledTier = Vu1NativeTier::Off;
    Vu1TranslateRejectReason rejectReason = Vu1TranslateRejectReason::Supported;
    bool valid = false;
    bool endsWithBranch = false;
    std::array<Vu1CompiledPairDesc, kMaxPairsPerBlock> pairs{};
};

// 快路径执行统计（供自检 harness 与守卫拒绝率断言读取）
struct Vu1NativeRunStats
{
    uint64_t entryAttempts = 0ull;
    uint64_t entryDeclinedByGuard = 0ull;
    uint64_t entryDeclinedByConcurrency = 0ull;
    uint64_t entryDeclinedByKillSwitch = 0ull;
    uint64_t blocksCompiled = 0ull;
    uint64_t blocksRejected = 0ull;
    uint64_t blocksCommitted = 0ull;
    uint64_t rollbacksTriggered = 0ull;
    uint64_t forceReplayRollbacks = 0ull;
    uint64_t pairsExecutedNative = 0ull;
};

// 轻量块缓存（直映 256 槽，按 startPc >> 3 索引，总内存约 ~512KB）
class Vu1CompiledBlockCache
{
public:
    static constexpr size_t kSlotCount = 256u;

    Vu1CompiledBlock *lookup(uint32_t startPc, uint64_t codeGen, Vu1NativeTier maxTier) noexcept
    {
        Vu1CompiledBlock &slot = m_slots[(startPc >> 3u) & (kSlotCount - 1u)];
        if (slot.valid &&
            slot.startPc == startPc &&
            slot.codeGeneration == codeGen &&
            static_cast<uint8_t>(slot.compiledTier) <= static_cast<uint8_t>(maxTier))
        {
            return &slot;
        }
        return nullptr;
    }

    Vu1CompiledBlock &allocateSlot(uint32_t startPc) noexcept
    {
        Vu1CompiledBlock &slot = m_slots[(startPc >> 3u) & (kSlotCount - 1u)];
        slot = Vu1CompiledBlock{};
        slot.startPc = startPc;
        return slot;
    }

    void invalidateAll() noexcept
    {
        for (auto &slot : m_slots)
            slot.valid = false;
    }

private:
    std::array<Vu1CompiledBlock, kSlotCount> m_slots{};
};

// 外部实现接口声明（定义在 ps2_vu1_native_blocks.cpp）
Vu1LowerStoreKind ClassifyLowerDataStore(uint32_t lower, bool iBit) noexcept;
uint32_t ComputeLowerDataStoreQwordIndex(uint32_t lower,
                                         Vu1LowerStoreKind kind,
                                         const VU1State &state) noexcept;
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
                                   Vu1LowerStoreKind &outStoreKind) noexcept;

} // namespace ps2x::vu1
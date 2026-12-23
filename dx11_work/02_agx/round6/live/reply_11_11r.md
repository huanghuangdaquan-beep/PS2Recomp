生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补齐 VU 解析优化与核心路径性能提升方案
[Agent 状态] 完善 O4 快速 FMAC 路径逻辑
[Agent 状态] 实现 O1 懒解码缓存与 O2 活跃掩码逻辑
[Agent 状态] 配置开关与回退机制并给出代码补丁
[思考] 整理您提供的内容以续写后续进展
模型输出:
### 1. 续完优化方案（O4–O5）

| 优化项 | 具体做法 | 向量化 / 硬件边界 | 收益口径（i3-4170 采样，不预设数字） | 风险与规避 |
|---|---|---|---|---|
| **O4. Fast FMAC 路径（默认关）** | 开启 `PS2X_VU1_FAST_FMAC=1` 时，对 `execUpper` 产出的 4×float 直接走 SSE2 128-bit 快速规范化（一次性完成 4-lane 非规格化 FTZ 与 0/负号提取），跳过 `calculateFmacExactResult()` 的 `long double` 重复解码与重算，并跳过 `calculateFmacProductSticky()`。**严禁向上堆砌 AVX2 256-bit**（VU 寄存器天然 4×float=128-bit，宽化只会引入跨指令打包与串行化开销）；**CLIP 位与 MAC/Status 旗标组装不在向量化内直接写入状态寄存器**（CLIP 保持现有标量/SSE 单指令逻辑，标志位仍经 4 周期 `m_flagPipeline` 标量组装提交）；一旦任一有效 lane 检出 `exponent == 0xFF`（`Inf`/`NaN`）或非 SSE2 平台，立即单指令回退标量精确路径（`calculateFmacExactResult` + `normalizeFmacExactResult`）。 | 基线 x86-64-v2（SSE2 必有，无需 AVX2 探针）；非 SSE2 编译目标自动回退标量 `normalizeResult`；`VU1State::vf` / `acc` 16B 对齐。 | 在 i3-4170 上采样 `applyFmacDest` / `applyFmacDestAcc` / `normalizeFmacResult` / `calculateFmacProductSticky` 合计占 `VU1Interpreter::run` 独占时间的比例变化。 | **近似风险**：极少数依赖“中间乘积溢出为 `±Inf` 但与 `ACC` 相加后落回有限值”的乘加 sticky `O`/`U` 位，或 `float` 1 ULP 舍入边界可能与精确路径存在偏差；默认关闭（`0`），`PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 时强制压制回精确路径。 |
| **O5. 数据布局与热点内联** | ① `VU1State::vf[32][4]` 与 `acc[4]` 加 `alignas(16)`；② 将 64KB `XgkickPipeline m_xgkick` 与 2048 槽 `m_decodedCodeCache` 移至 `VU1Interpreter` 类尾部，使 `m_state`、活跃位掩码与热调度数组紧邻共处同一 L1D 热区；③ `laneForComponent`、`normalizeOperand` 保持同 TU 内联；④ `run()` 内将 `decoded` 改为 `const DecodedInstructionPair &` 消除每周期 ~80B 按值拷贝。 | 纯 C++20 / x86-64-v2 通用，适配 Haswell 32KB L1D 与 20.8GB/s DDR3-1333 UMA 带宽约束。 | 在 i3-4170 上采样 `VU1Interpreter::run` 的 `L1-dcache-load-misses`、IPC 以及微程序频繁切换场景的帧耗时抖动。 | 零精度风险；仅调整类私有成员布局，不改变任何公共 ABI。 |

---

### 2. 落地代码补丁（O1 / O2 / O3 / O4 + 实锤正确性修复）

#### 补丁 A：`ps2xRuntime/include/runtime/ps2_vu1.h`（完整文件）

**说明**：对外公共签名零改动；新增 `alignas(16)`、`InstructionUsage::viWriteReg`、`DecodedInstructionPair::lowerEffectiveVfLanes`（R2-59）、活跃管线位掩码、懒解码 epoch 戳数组、`m_viBranchBackupExpireCycle`，并将 64KB `m_xgkick` 后置。

=== FILE: ps2xRuntime/include/runtime/ps2_vu1.h ===
```h
#ifndef PS2_VU1_H
#define PS2_VU1_H

#include <array>
#include <cstdint>

class GS;
class PS2Memory;

struct VU1State
{
    // 16 字节对齐便于 O4 SSE2 128-bit 访存，完全兼容既有下标访问
    alignas(16) float vf[32][4];
    int32_t vi[16];
    alignas(16) float acc[4];
    float q;
    float p;
    float i;
    uint32_t r;
    uint32_t pc;
    uint32_t mac;
    uint32_t clip;
    uint32_t status;
    uint64_t cycles;
    bool ebit;
    bool haltAfterDelaySlot;
    bool dBitEnabled;
    bool tBitEnabled;
    bool stoppedByD;
    bool stoppedByT;
    uint32_t top;  // VIF TOP visible to XTOP
    uint32_t itop; // VIF ITOP visible to XITOP

    bool branchPending;
    uint32_t branchTarget;
    uint32_t branchDelay;
};

class VU1Interpreter
{
public:
    enum class Unit : uint8_t
    {
        VU0,
        VU1
    };

    explicit VU1Interpreter(Unit unit = Unit::VU1);

    void reset();

    void execute(uint8_t *vuCode, uint32_t codeSize,
                 uint8_t *vuData, uint32_t dataSize,
                 GS &gs, PS2Memory *memory = nullptr,
                 uint32_t startPC = 0, uint32_t top = 0, uint32_t itop = 0,
                 uint32_t maxCycles = 65536);

    void resume(uint8_t *vuCode, uint32_t codeSize,
                uint8_t *vuData, uint32_t dataSize,
                GS &gs, PS2Memory *memory = nullptr,
                uint32_t top = 0, uint32_t itop = 0, uint32_t maxCycles = 65536);

    VU1State &state() { return m_state; }
    const VU1State &state() const { return m_state; }

private:
    enum Pipeline : uint8_t
    {
        PipelineNone = 0,
        PipelineFmac,
        PipelineLsu,
        PipelineFdiv,
        PipelineEfu,
        PipelineIalu,
        PipelineBranch,
        PipelineXgkick
    };

    struct VfAccess
    {
        uint8_t reg = 0;
        uint8_t lanes = 0;
    };

    struct InstructionUsage
    {
        std::array<VfAccess, 2> vfRead{};
        VfAccess vfWrite{};
        uint8_t vfReadCount = 0;
        uint16_t viRead = 0;
        uint16_t viWrite = 0;
        uint8_t viWriteReg = 0; // O1/O3：解码期预计算唯一写入 VI 编号，消除主循环 15 次遍历
        uint8_t accRead = 0;
        uint8_t accWrite = 0;
        uint8_t latency = 0;
        uint8_t vfLatency = 0;
        uint8_t viLatency = 0;
        Pipeline pipeline = PipelineNone;
        bool waitQ = false;
        bool waitP = false;
        bool readsClip = false;
        bool writesClip = false;
        bool delaysNextBranchRead = false;
        bool reserved = false;
    };

    struct DecodedInstructionPair
    {
        uint32_t lower = 0;
        uint32_t upper = 0;
        InstructionUsage lowerUsage{};
        InstructionUsage upperUsage{};
        bool iBit = false;
        bool eBit = false;
        bool mBit = false;
        bool dBit = false;
        bool tBit = false;
        uint8_t upperVfShadowReg = 0;
        uint8_t suppressedLowerVf = 0;      // 保留旧字段供默认关闭路径零改动对照
        uint8_t lowerEffectiveVfLanes = 0;  // R2-59：同写同一 VF 时仅抑制重叠 lane，保留非重叠 lane
    };

    struct FlagPipelineEntry
    {
        uint64_t readyCycle = 0;
        uint64_t issueCycle = 0;
        uint32_t mac = 0;
        uint32_t status = 0;
        uint32_t extraSticky = 0;
        uint32_t clip = 0;
        bool valid = false;
        bool writesMac = false;
        bool writesStatus = false;
        bool writesSticky = false;
        bool writesClip = false;
    };

    struct ScalarPipelineEntry
    {
        uint64_t readyCycle = 0;
        float value = 0.0f;
        uint32_t statusDi = 0;
        bool valid = false;
    };

    struct PendingStore
    {
        uint64_t readyCycle = 0;
        uint32_t address = 0;
        std::array<uint32_t, 4> words{};
        uint8_t laneMask = 0;
        bool valid = false;
    };

    struct PendingVfWrite
    {
        uint64_t readyCycle = 0;
        uint64_t sequence = 0;
        std::array<float, 4> value{};
        uint8_t reg = 0;
        uint8_t laneMask = 0;
        bool valid = false;
    };

    struct PendingViWrite
    {
        uint64_t readyCycle = 0;
        uint64_t sequence = 0;
        int32_t value = 0;
        uint8_t reg = 0;
        bool valid = false;
    };

    struct PendingAccWrite
    {
        uint64_t readyCycle = 0;
        uint64_t sequence = 0;
        std::array<float, 4> value{};
        uint8_t laneMask = 0;
        bool valid = false;
    };

    struct XgkickPipeline
    {
        static constexpr uint32_t kBufferSize = 0x10000u;
        std::array<uint8_t, kBufferSize> packet{};
        uint32_t sourceAddress = 0;
        uint32_t totalBytes = 0;
        uint32_t copiedBytes = 0;
        uint32_t currentTagEnd = 0;
        uint32_t cycleCredit = 0;
        uint64_t issueCycle = 0;
        bool active = false;
        bool currentTagEop = false;
    };

    static constexpr uint32_t kFmacLatency = 4u;
    static constexpr uint32_t kAccForwardLatency = 1u;
    static constexpr uint32_t kMaxFlagEntries = 8u;
    static constexpr uint32_t kMaxPendingStores = 8u;
    static constexpr uint32_t kMaxPendingVfWrites = 16u;
    static constexpr uint32_t kMaxPendingViWrites = 8u;
    static constexpr uint32_t kMaxPendingAccWrites = 8u;
    static constexpr uint32_t kMaxDecodedPairs = 0x4000u / 8u;

    Unit m_unit;
    VU1State m_state;

    // O2：管线活跃位掩码（与各管线数组 valid 位严格同步维护，PS2X_VU1_OPT_SCHED=1 时启用位扫描）
    uint8_t m_flagActiveMask = 0;
    uint8_t m_efuActiveMask = 0;
    uint8_t m_storeActiveMask = 0;
    uint16_t m_vfWriteActiveMask = 0;
    uint8_t m_viWriteActiveMask = 0;
    uint8_t m_accWriteActiveMask = 0;

    std::array<FlagPipelineEntry, kMaxFlagEntries> m_flagPipeline{};
    ScalarPipelineEntry m_fdiv{};
    std::array<ScalarPipelineEntry, 2> m_efu{};
    std::array<PendingStore, kMaxPendingStores> m_storePipeline{};
    std::array<PendingVfWrite, kMaxPendingVfWrites> m_vfWritePipeline{};
    std::array<PendingViWrite, kMaxPendingViWrites> m_viWritePipeline{};
    std::array<PendingAccWrite, kMaxPendingAccWrites> m_accWritePipeline{};
    std::array<std::array<uint64_t, 4>, 32> m_vfReady{};
    std::array<uint64_t, 16> m_viReady{};
    std::array<uint64_t, 4> m_accReady{};
    std::array<std::array<uint64_t, 4>, 32> m_vfLatestWrite{};
    std::array<uint64_t, 16> m_viLatestWrite{};
    std::array<uint64_t, 4> m_accLatestWrite{};

    uint64_t m_cycle = 0;
    uint64_t m_nextWriteSequence = 0;
    uint64_t m_efuResourceReady = 0;
    uint32_t m_workingClip = 0;
    uint32_t m_currentUpperInstruction = 0;
    int32_t m_viBranchBackupValue = 0;
    uint64_t m_viBranchBackupExpireCycle = 0; // 分支读旧 VI 仅限紧邻下一周期有效，停顿后失效
    uint8_t m_viBranchBackupReg = 0;
    bool m_viBranchBackupValid = false;
    uint8_t *m_activeVuData = nullptr;
    uint32_t m_activeVuDataSize = 0;
    GS *m_activeGs = nullptr;
    PS2Memory *m_activeMemory = nullptr;
    bool m_stopRequested = false;
    bool m_pendingHaltD = false;
    bool m_pendingHaltT = false;

    // O5：大体积解码缓存与 64KB XGKICK 缓冲后置，提升热状态 L1D 局部性
    std::array<DecodedInstructionPair, kMaxDecodedPairs> m_decodedCodeCache{};
    std::array<uint64_t, kMaxDecodedPairs> m_decodedPairStamp{}; // O1：懒解码槽位 epoch 戳
    uint64_t m_decodedCacheEpoch = 0;
    const uint8_t *m_cachedVuCode = nullptr;
    const PS2Memory *m_cachedMemory = nullptr;
    uint32_t m_cachedCodeSize = 0;
    uint64_t m_cachedCodeGeneration = 0;
    bool m_decodedCodeCacheValid = false;
    XgkickPipeline m_xgkick{};

    void run(uint8_t *vuCode, uint32_t codeSize,
             uint8_t *vuData, uint32_t dataSize,
             GS &gs, PS2Memory *memory, uint32_t maxCycles);

    InstructionUsage decodeUpperUsage(uint32_t upper) const;
    InstructionUsage decodeLowerUsage(uint32_t lower) const;
    static void addVfRead(InstructionUsage &usage, uint8_t reg, uint8_t lanes);
    static void addVfWrite(InstructionUsage &usage, uint8_t reg, uint8_t lanes);
    static uint8_t vfReadLanes(const InstructionUsage &usage, uint8_t reg);
    DecodedInstructionPair decodeInstructionPair(const uint8_t *vuCode, uint32_t pc) const;
    const DecodedInstructionPair &getDecodedInstructionPairForPc(
        const uint8_t *vuCode, uint32_t codeSize, PS2Memory *memory, uint32_t pc,
        DecodedInstructionPair &scratch);
    void rebuildDecodedCodeCache(const uint8_t *vuCode, uint32_t codeSize, const PS2Memory *memory, uint64_t generation);

    void execUpper(uint32_t instr);
    void execLower(uint32_t instr, uint8_t *vuData, uint32_t dataSize, GS &gs, PS2Memory *memory, uint32_t upperInstr);

    void applyDest(float *dst, const float *result, uint8_t dest);
    void applyDestAcc(const float *result, uint8_t dest);
    void applyFmacDest(float *dst, float *result, uint8_t dest);
    void applyFmacDestAcc(float *result, uint8_t dest);
    void normalizeFmacResult(float *result, uint8_t dest, uint8_t laneFlags[4]);
    bool tryNormalizeFmacFastSse(float *result, uint8_t dest, uint8_t laneFlags[4]) const;
    bool calculateFmacExactResult(uint32_t component, long double &result) const;
    uint8_t normalizeFmacExactResult(float &value, long double exactResult) const;
    uint32_t calculateFmacProductSticky(uint8_t dest) const;
    void updateFmacFlags(const uint8_t laneFlags[4], uint8_t dest, uint32_t extraSticky);
    void queueFsset(uint16_t immediate);
    void queueClip(uint32_t clip);
    void queueFcset(uint32_t clip);
    void queueQ(float value, uint32_t latency, uint32_t statusDi);
    void queueP(float value, uint32_t latency);
    void queueStore(uint32_t address, const uint32_t words[4], uint8_t laneMask);
    void queueVfWrite(uint8_t reg, uint8_t laneMask, const float value[4], uint32_t latency);
    void queueViWrite(uint8_t reg, int32_t value, uint32_t latency);
    void queueAccWrite(uint8_t laneMask, const float value[4], uint32_t latency);
    void startXgkick(uint32_t qwordAddress);

    void resetScheduler();
    void commitReadyPipelines();
    void commitReadyPipelinesFast();
    void advanceOneCycle();
    void advanceTo(uint64_t targetCycle);
    void flushPipelines();
    void progressXgkick();
    void finishXgkick();
    uint64_t calculatePairReadyCycle(const DecodedInstructionPair &decoded) const;
    void markPairWrites(const DecodedInstructionPair &decoded);
    bool pipelinesPending() const;

    float normalizeOperand(float value) const;
    float normalizeResult(float value, uint32_t &laneFlags) const;
    uint32_t microAddressMask() const;
    int32_t readBranchVi(uint8_t reg) const;
    void recordViWriteForBranch(uint8_t reg, int32_t oldValue);
    void reportReservedInstruction(bool upper, uint32_t instruction);
    float broadcast(const float *vf, uint8_t bc);
};

#endif
```

---

#### 补丁 B：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（函数级完整替换补丁）

**落点说明**：
1. 顶部 `#include` 区块补充 `<bit>` 与 SSE2 条件头文件 `<emmintrin.h>`。
2. 匿名命名空间内，紧接 `GetVu1SafetyDebugConfigOnce()` 之后插入 `Vu1OptConfig` 与 `GetVu1OptConfigOnce()`（默认全 0）。
3. 按下方完整函数体逐一替换对应函数（默认 `PS2X_VU1_OPT_SCHED=0`、`PS2X_VU1_FAST_FMAC=0` 时保持旧路径行为零改动）。

```cpp
// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [插入 1] 文件顶部 #include 区块（紧接 #include <algorithm> 之后）

#include <bit>
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define PS2X_VU1_HAS_SSE2 1
#else
#define PS2X_VU1_HAS_SSE2 0
#endif
```

```cpp
// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [插入 2] 匿名命名空间内，紧接 GetVu1SafetyDebugConfigOnce() 之后

    // VU1 解释器优化开关（默认全 OFF，进程内只解析一次，禁止热路径 getenv）
    struct Vu1OptConfig
    {
        bool optSched = false; // PS2X_VU1_OPT_SCHED=1：启用 O1 懒解码引用缓存 + O2 活跃位掩码 + O3 位扫描调度
        bool fastFmac = false; // PS2X_VU1_FAST_FMAC=1：启用 O4 SSE2 128-bit 快速 FMAC 规范化（Inf/NaN 回退精确路径）
    };

    const Vu1OptConfig &GetVu1OptConfigOnce() noexcept
    {
        static const Vu1OptConfig cfg = []() noexcept -> Vu1OptConfig
        {
            auto parseBool = [](const char *name) noexcept -> bool
            {
                const char *raw = std::getenv(name);
                return raw != nullptr &&
                       (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
                        std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0);
            };
            Vu1OptConfig c{};
            c.optSched = parseBool("PS2X_VU1_OPT_SCHED");
            // 若开启强制回退重放校验，压制近似 Fast FMAC 以确保精确基线对照无污染
            const auto &safetyCfg = GetVu1SafetyDebugConfigOnce();
            c.fastFmac = !safetyCfg.forceFallbackReplay && parseBool("PS2X_VU1_FAST_FMAC");
            return c;
        }();
        return cfg;
    }
```

```cpp
// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [替换 1] 替换 resetScheduler / readBranchVi / recordViWriteForBranch

void VU1Interpreter::resetScheduler()
{
    m_flagActiveMask = 0;
    m_efuActiveMask = 0;
    m_storeActiveMask = 0;
    m_vfWriteActiveMask = 0;
    m_viWriteActiveMask = 0;
    m_accWriteActiveMask = 0;
    m_flagPipeline = {};
    m_fdiv = {};
    m_efu = {};
    m_storePipeline = {};
    m_vfWritePipeline = {};
    m_viWritePipeline = {};
    m_accWritePipeline = {};
    m_xgkick = {};
    m_vfReady = {};
    m_viReady = {};
    m_accReady = {};
    m_vfLatestWrite = {};
    m_viLatestWrite = {};
    m_accLatestWrite = {};
    m_nextWriteSequence = 0;
    m_efuResourceReady = 0;
    m_workingClip = m_state.clip;
    m_viBranchBackupValue = 0;
    m_viBranchBackupExpireCycle = 0;
    m_viBranchBackupReg = 0;
    m_viBranchBackupValid = false;
    m_stopRequested = false;
    m_pendingHaltD = false;
    m_pendingHaltT = false;
}

int32_t VU1Interpreter::readBranchVi(uint8_t reg) const
{
    if (reg == 0u)
        return 0;
    // 仅当分支在紧邻上一条 IALU 写入后的下一周期无停顿发射时返回旧 VI；
    // 若分支所在指令对发生过停顿（m_cycle > m_viBranchBackupExpireCycle），自动失效改读当前状态。
    if (m_viBranchBackupValid &&
        m_viBranchBackupReg == reg &&
        m_cycle <= m_viBranchBackupExpireCycle)
    {
        return m_viBranchBackupValue;
    }
    return m_state.vi[reg];
}

void VU1Interpreter::recordViWriteForBranch(uint8_t reg, int32_t oldValue)
{
    if (reg == 0u)
        return;
    m_viBranchBackupValue = oldValue;
    m_viBranchBackupReg = reg;
    m_viBranchBackupExpireCycle = m_cycle + 1u;
    m_viBranchBackupValid = true;
}
```

```cpp
// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [替换 2] 替换 normalizeFmacResult / normalizeFmacExactResult / applyFmacDest / applyFmacDestAcc，
//          并新增 tryNormalizeFmacFastSse（O4 SSE2 128-bit，默认关，Inf/NaN 自动回退标量精确路径）

bool VU1Interpreter::tryNormalizeFmacFastSse(float *result, uint8_t dest,
                                             uint8_t laneFlags[4]) const
{
#if PS2X_VU1_HAS_SSE2
    const __m128i raw = _mm_loadu_si128(reinterpret_cast<const __m128i *>(result));
    const __m128i absMask = _mm_set1_epi32(0x7FFFFFFF);
    const __m128i signMask = _mm_set1_epi32(static_cast<int32_t>(0x80000000u));
    const __m128i expMask = _mm_set1_epi32(0x7F800000);
    const __m128i zero = _mm_setzero_si128();

    const __m128i mag = _mm_and_si128(raw, absMask);
    const __m128i exp = _mm_and_si128(raw, expMask);

    // 任一有效写入 lane 出现 Inf/NaN（exp == 0x7F800000）时直接返回 false，回退精确路径钳位与置 O 位
    const int infNanMask = _mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(exp, expMask)));
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((dest & laneForComponent(component)) != 0u && ((infNanMask >> component) & 1) != 0)
            return false;
    }

    const __m128i isZeroMag = _mm_cmpeq_epi32(mag, zero);
    const __m128i isZeroExp = _mm_cmpeq_epi32(exp, zero);
    // 非规格化数（exp == 0 且 mag != 0）按 PS2 FTZ 规则冲刷为带符号零，并置 Z+U(0x5)
    const __m128i isDenorm = _mm_andnot_si128(isZeroMag, isZeroExp);
    const __m128i signBits = _mm_and_si128(raw, signMask);
    const __m128i flushed = _mm_or_si128(_mm_and_si128(isDenorm, signBits),
                                         _mm_andnot_si128(isDenorm, raw));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(result), flushed);

    const int signMovemask = _mm_movemask_ps(_mm_castsi128_ps(raw));
    const int zeroMovemask = _mm_movemask_ps(_mm_castsi128_ps(isZeroMag));
    const int denormMovemask = _mm_movemask_ps(_mm_castsi128_ps(isDenorm));

    // CLIP 位与 MAC/Status 状态更新不在此向量函数内执行，仅返回 4-lane 标志供既有标量管线入队
    for (uint32_t component = 0; component < 4u; ++component)
    {
        laneFlags[component] = 0u;
        if ((dest & laneForComponent(component)) == 0u)
            continue;
        uint8_t f = ((signMovemask >> component) & 1) != 0 ? 0x2u : 0u;
        if (((zeroMovemask >> component) & 1) != 0)
            f |= 0x1u;
        else if (((denormMovemask >> component) & 1) != 0)
            f |= 0x5u;
        laneFlags[component] = f;
    }
    return true;
#else
    (void)result;
    (void)dest;
    (void)laneFlags;
    return false;
#endif
}

void VU1Interpreter::normalizeFmacResult(float *result, uint8_t dest,
                                         uint8_t laneFlags[4])
{
    if (GetVu1OptConfigOnce().fastFmac &&
        tryNormalizeFmacFastSse(result, dest, laneFlags))
    {
        return;
    }

    for (uint32_t component = 0; component < 4u; ++component)
    {
        laneFlags[component] = 0u;
        if ((dest & laneForComponent(component)) == 0u)
            continue;

        long double exactResult = 0.0L;
        if (calculateFmacExactResult(component, exactResult))
        {
            laneFlags[component] = normalizeFmacExactResult(result[component], exactResult);
            continue;
        }

        uint32_t flags = 0u;
        result[component] = normalizeResult(result[component], flags);
        laneFlags[component] = static_cast<uint8_t>(flags);
    }
}

uint8_t VU1Interpreter::normalizeFmacExactResult(float &value,
                                                  long double exactResult) const
{
    const bool negative = std::signbit(exactResult);
    const long double magnitude = std::fabs(exactResult);
    const long double maximum = static_cast<long double>(std::numeric_limits<float>::max());
    const long double minimum = static_cast<long double>(std::numeric_limits<float>::min());
    uint8_t flags = negative ? 0x2u : 0u;

    uint32_t bits = negative ? 0x80000000u : 0u;
    if (magnitude == 0.0L)
    {
        flags |= 0x1u;
        std::memcpy(&value, &bits, sizeof(value));
    }
    else if (magnitude > maximum)
    {
        flags |= 0x8u;
        bits |= 0x7F7FFFFFu;
        std::memcpy(&value, &bits, sizeof(value));
    }
    else if (magnitude < minimum)
    {
        flags |= 0x5u;
        std::memcpy(&value, &bits, sizeof(value));
    }
    else
    {
        // 修复原实现在有限正常区间不回写 value，避免 execUpper 中间 float 溢出产生的 Inf/NaN 残留
        value = static_cast<float>(exactResult);
    }

    return flags;
}

void VU1Interpreter::applyFmacDest(float *dst, float *result, uint8_t dest)
{
    uint8_t laneFlags[4]{};
    normalizeFmacResult(result, dest, laneFlags);
    const uint32_t extraSticky = GetVu1OptConfigOnce().fastFmac ? 0u : calculateFmacProductSticky(dest);
    updateFmacFlags(laneFlags, dest, extraSticky);
    applyDest(dst, result, dest);
}

void VU1Interpreter::applyFmacDestAcc(float *result, uint8_t dest)
{
    uint8_t laneFlags[4]{};
    normalizeFmacResult(result, dest, laneFlags);
    const uint32_t extraSticky = GetVu1OptConfigOnce().fastFmac ? 0u : calculateFmacProductSticky(dest);
    updateFmacFlags(laneFlags, dest, extraSticky);
    applyDestAcc(result, dest);
}
```

```cpp
// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [替换 3] 管线入队、O2 活跃位掩码提交、O3 位扫描调度（PS2X_VU1_OPT_SCHED=0 时走旧线性扫描路径，零改动）

void VU1Interpreter::updateFmacFlags(const uint8_t laneFlags[4], uint8_t dest,
                                     uint32_t extraSticky)
{
    if (dest == 0u)
        return;

    uint32_t mac = 0u;
    uint32_t status = 0u;
    for (uint32_t component = 0; component < 4u; ++component)
    {
        const uint8_t lane = laneForComponent(component);
        if ((dest & lane) == 0u)
            continue;

        const uint32_t flags = laneFlags[component];
        if ((flags & 0x1u) != 0u)
            mac |= lane;
        if ((flags & 0x2u) != 0u)
            mac |= static_cast<uint32_t>(lane) << 4;
        if ((flags & 0x4u) != 0u)
            mac |= static_cast<uint32_t>(lane) << 8;
        if ((flags & 0x8u) != 0u)
            mac |= static_cast<uint32_t>(lane) << 12;
        status |= flags;
    }

    const uint8_t freeMask = static_cast<uint8_t>(~m_flagActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(true, 0xFFFFFFFFu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_flagActiveMask |= static_cast<uint8_t>(1u << slot);
    FlagPipelineEntry &entry = m_flagPipeline[slot];
    entry = {};
    entry.valid = true;
    entry.issueCycle = m_cycle;
    entry.readyCycle = m_cycle + kFmacLatency;
    entry.mac = mac;
    entry.status = status;
    entry.extraSticky = extraSticky;
    entry.writesMac = true;
    entry.writesStatus = true;
}

void VU1Interpreter::queueFsset(uint16_t immediate)
{
    // PS2 规范：FSSET 仅覆写 sticky 位（bits 11..6），同周期 Upper FMAC 的当前 Z/S/U/O（bits 3..0）仍应保留。
    uint8_t active = m_flagActiveMask;
    while (active != 0u)
    {
        const uint32_t idx = static_cast<uint32_t>(std::countr_zero(active));
        active &= static_cast<uint8_t>(active - 1u);
        FlagPipelineEntry &entry = m_flagPipeline[idx];
        if (entry.valid && entry.issueCycle == m_cycle)
            entry.extraSticky = 0u;
    }

    const uint8_t freeMask = static_cast<uint8_t>(~m_flagActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFFEu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_flagActiveMask |= static_cast<uint8_t>(1u << slot);
    FlagPipelineEntry &entry = m_flagPipeline[slot];
    entry = {};
    entry.valid = true;
    entry.issueCycle = m_cycle;
    entry.readyCycle = m_cycle + kFmacLatency;
    entry.status = static_cast<uint32_t>(immediate) & 0xFC0u;
    entry.writesSticky = true;
}

void VU1Interpreter::queueClip(uint32_t clip)
{
    m_workingClip = ((m_workingClip << 6) | (clip & 0x3Fu)) & 0xFFFFFFu;
    const uint8_t freeMask = static_cast<uint8_t>(~m_flagActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(true, 0xFFFFFFFDu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_flagActiveMask |= static_cast<uint8_t>(1u << slot);
    FlagPipelineEntry &entry = m_flagPipeline[slot];
    entry = {};
    entry.valid = true;
    entry.issueCycle = m_cycle;
    entry.readyCycle = m_cycle + kFmacLatency;
    entry.clip = m_workingClip;
    entry.writesClip = true;
}

void VU1Interpreter::queueFcset(uint32_t clip)
{
    m_workingClip = clip & 0xFFFFFFu;
    uint8_t active = m_flagActiveMask;
    while (active != 0u)
    {
        const uint32_t idx = static_cast<uint32_t>(std::countr_zero(active));
        active &= static_cast<uint8_t>(active - 1u);
        FlagPipelineEntry &entry = m_flagPipeline[idx];
        if (entry.valid && entry.issueCycle == m_cycle)
            entry.writesClip = false;
    }
    const uint8_t freeMask = static_cast<uint8_t>(~m_flagActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFFAu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_flagActiveMask |= static_cast<uint8_t>(1u << slot);
    FlagPipelineEntry &entry = m_flagPipeline[slot];
    entry = {};
    entry.valid = true;
    entry.issueCycle = m_cycle;
    entry.readyCycle = m_cycle + kFmacLatency;
    entry.clip = m_workingClip;
    entry.writesClip = true;
}

void VU1Interpreter::queueP(float value, uint32_t latency)
{
    uint32_t ignoredFlags = 0u;
    value = normalizeResult(value, ignoredFlags);
    const uint8_t freeMask = static_cast<uint8_t>((~m_efuActiveMask) & 0x3u);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFF9u);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_efuActiveMask |= static_cast<uint8_t>(1u << slot);
    ScalarPipelineEntry &entry = m_efu[slot];
    entry.valid = true;
    entry.readyCycle = m_cycle + latency;
    entry.value = value;
    m_efuResourceReady = m_cycle + (latency > 0u ? latency - 1u : 0u);
}

void VU1Interpreter::queueStore(uint32_t address, const uint32_t words[4], uint8_t laneMask)
{
    const uint8_t freeMask = static_cast<uint8_t>(~m_storeActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFFCu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_storeActiveMask |= static_cast<uint8_t>(1u << slot);
    PendingStore &store = m_storePipeline[slot];
    store.valid = true;
    store.readyCycle = m_cycle + 1u;
    store.address = address;
    store.laneMask = laneMask;
    std::copy(words, words + 4, store.words.begin());
}

void VU1Interpreter::queueVfWrite(uint8_t reg, uint8_t laneMask,
                                  const float value[4], uint32_t latency)
{
    if (reg == 0u || laneMask == 0u)
        return;
    const uint16_t freeMask = static_cast<uint16_t>(~m_vfWriteActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFF7u);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_vfWriteActiveMask |= static_cast<uint16_t>(1u << slot);
    PendingVfWrite &write = m_vfWritePipeline[slot];
    write = {};
    write.valid = true;
    write.readyCycle = m_cycle + latency;
    write.sequence = ++m_nextWriteSequence;
    write.reg = reg;
    write.laneMask = laneMask;
    std::copy(value, value + 4, write.value.begin());
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((laneMask & laneForComponent(component)) != 0u)
            m_vfLatestWrite[reg][component] = write.sequence;
    }
}

void VU1Interpreter::queueViWrite(uint8_t reg, int32_t value, uint32_t latency)
{
    if (reg == 0u)
        return;
    const uint8_t freeMask = static_cast<uint8_t>(~m_viWriteActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFF6u);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_viWriteActiveMask |= static_cast<uint8_t>(1u << slot);
    PendingViWrite &write = m_viWritePipeline[slot];
    write = {};
    write.valid = true;
    write.readyCycle = m_cycle + latency;
    write.sequence = ++m_nextWriteSequence;
    write.reg = reg;
    write.value = value;
    m_viLatestWrite[reg] = write.sequence;
}

void VU1Interpreter::queueAccWrite(uint8_t laneMask, const float value[4], uint32_t latency)
{
    if (laneMask == 0u)
        return;
    const uint8_t freeMask = static_cast<uint8_t>(~m_accWriteActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(true, 0xFFFFFFF5u);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_accWriteActiveMask |= static_cast<uint8_t>(1u << slot);
    PendingAccWrite &write = m_accWritePipeline[slot];
    write = {};
    write.valid = true;
    write.readyCycle = m_cycle + latency;
    write.sequence = ++m_nextWriteSequence;
    write.laneMask = laneMask;
    std::copy(value, value + 4, write.value.begin());
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((laneMask & laneForComponent(component)) != 0u)
            m_accLatestWrite[component] = write.sequence;
    }
}

void VU1Interpreter::commitReadyPipelinesFast()
{
    // O2：仅遍历活跃位掩码，空队列 0 次槽位访问；writesSticky 后置提交确保 FSSET 覆写同周期 sticky 位
    if (m_flagActiveMask != 0u)
    {
        uint8_t stickyDeferred = 0u;
        uint8_t mask = m_flagActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            FlagPipelineEntry &entry = m_flagPipeline[idx];
            if (!entry.valid || entry.readyCycle > m_cycle)
                continue;
            if (entry.writesSticky)
            {
                stickyDeferred |= static_cast<uint8_t>(1u << idx);
                continue;
            }
            if (entry.writesMac)
                m_state.mac = entry.mac;
            if (entry.writesStatus)
            {
                const uint32_t current = entry.status & 0xFu;
                m_state.status = (m_state.status & 0xFF0u) | current | ((current | entry.extraSticky) << 6);
            }
            if (entry.writesClip)
                m_state.clip = entry.clip;
            entry = {};
            m_flagActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
        while (stickyDeferred != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(stickyDeferred));
            stickyDeferred &= static_cast<uint8_t>(stickyDeferred - 1u);
            FlagPipelineEntry &entry = m_flagPipeline[idx];
            m_state.status = (m_state.status & 0x03Fu) | (entry.status & 0xFC0u);
            entry = {};
            m_flagActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }

    if (m_fdiv.valid && m_fdiv.readyCycle <= m_cycle)
    {
        m_state.q = m_fdiv.value;
        const uint32_t currentDi = m_fdiv.statusDi & 0x30u;
        m_state.status = (m_state.status & 0xFCFu) | currentDi | (currentDi << 6);
        m_fdiv = {};
    }

    if (m_efuActiveMask != 0u)
    {
        uint8_t mask = m_efuActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            ScalarPipelineEntry &entry = m_efu[idx];
            if (entry.valid && entry.readyCycle <= m_cycle)
            {
                m_state.p = entry.value;
                entry = {};
                m_efuActiveMask &= static_cast<uint8_t>(~(1u << idx));
            }
        }
    }

    if (m_storeActiveMask != 0u)
    {
        uint8_t mask = m_storeActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            PendingStore &store = m_storePipeline[idx];
            if (!store.valid || store.readyCycle > m_cycle)
                continue;
            if (m_activeVuData && store.address + 16u <= m_activeVuDataSize)
            {
                uint32_t oldWords[4]{};
                std::memcpy(oldWords, m_activeVuData + store.address, sizeof(oldWords));
                for (uint32_t component = 0; component < 4u; ++component)
                {
                    if ((store.laneMask & laneForComponent(component)) != 0u)
                        oldWords[component] = store.words[component];
                }
                std::memcpy(m_activeVuData + store.address, oldWords, sizeof(oldWords));
            }
            store = {};
            m_storeActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }

    if (m_vfWriteActiveMask != 0u)
    {
        uint16_t mask = m_vfWriteActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint16_t>(mask - 1u);
            PendingVfWrite &write = m_vfWritePipeline[idx];
            if (!write.valid || write.readyCycle > m_cycle)
                continue;
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((write.laneMask & laneForComponent(component)) != 0u &&
                    m_vfLatestWrite[write.reg][component] == write.sequence)
                {
                    m_state.vf[write.reg][component] = write.value[component];
                }
            }
            write = {};
            m_vfWriteActiveMask &= static_cast<uint16_t>(~(1u << idx));
        }
    }

    if (m_viWriteActiveMask != 0u)
    {
        uint8_t mask = m_viWriteActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            PendingViWrite &write = m_viWritePipeline[idx];
            if (!write.valid || write.readyCycle > m_cycle)
                continue;
            if (m_viLatestWrite[write.reg] == write.sequence)
                m_state.vi[write.reg] = static_cast<int16_t>(write.value);
            write = {};
            m_viWriteActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }

    if (m_accWriteActiveMask != 0u)
    {
        uint8_t mask = m_accWriteActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            PendingAccWrite &write = m_accWritePipeline[idx];
            if (!write.valid || write.readyCycle > m_cycle)
                continue;
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((write.laneMask & laneForComponent(component)) != 0u &&
                    m_accLatestWrite[component] == write.sequence)
                {
                    m_state.acc[component] = write.value[component];
                }
            }
            write = {};
            m_accWriteActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }
}

void VU1Interpreter::commitReadyPipelines()
{
    if (GetVu1OptConfigOnce().optSched)
    {
        commitReadyPipelinesFast();
        return;
    }

    // 默认关路径：保留旧全量线性扫描顺序，同时同步清除位掩码
    uint8_t stickyDeferred = 0u;
    for (uint32_t idx = 0; idx < kMaxFlagEntries; ++idx)
    {
        FlagPipelineEntry &entry = m_flagPipeline[idx];
        if (!entry.valid || entry.readyCycle > m_cycle)
            continue;
        if (entry.writesSticky)
        {
            stickyDeferred |= static_cast<uint8_t>(1u << idx);
            continue;
        }
        if (entry.writesMac)
            m_state.mac = entry.mac;
        if (entry.writesStatus)
        {
            const uint32_t current = entry.status & 0xFu;
            m_state.status = (m_state.status & 0xFF0u) | current | ((current | entry.extraSticky) << 6);
        }
        if (entry.writesClip)
            m_state.clip = entry.clip;
        entry = {};
        m_flagActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }
    for (uint32_t idx = 0; idx < kMaxFlagEntries; ++idx)
    {
        if ((stickyDeferred & (1u << idx)) == 0u)
            continue;
        FlagPipelineEntry &entry = m_flagPipeline[idx];
        m_state.status = (m_state.status & 0x03Fu) | (entry.status & 0xFC0u);
        entry = {};
        m_flagActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }

    if (m_fdiv.valid && m_fdiv.readyCycle <= m_cycle)
    {
        m_state.q = m_fdiv.value;
        const uint32_t currentDi = m_fdiv.statusDi & 0x30u;
        m_state.status = (m_state.status & 0xFCFu) | currentDi | (currentDi << 6);
        m_fdiv = {};
    }

    for (uint32_t idx = 0; idx < m_efu.size(); ++idx)
    {
        ScalarPipelineEntry &entry = m_efu[idx];
        if (entry.valid && entry.readyCycle <= m_cycle)
        {
            m_state.p = entry.value;
            entry = {};
            m_efuActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }

    for (uint32_t idx = 0; idx < kMaxPendingStores; ++idx)
    {
        PendingStore &store = m_storePipeline[idx];
        if (!store.valid || store.readyCycle > m_cycle)
            continue;
        if (m_activeVuData && store.address + 16u <= m_activeVuDataSize)
        {
            uint32_t oldWords[4]{};
            std::memcpy(oldWords, m_activeVuData + store.address, sizeof(oldWords));
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((store.laneMask & laneForComponent(component)) != 0u)
                    oldWords[component] = store.words[component];
            }
            std::memcpy(m_activeVuData + store.address, oldWords, sizeof(oldWords));
        }
        store = {};
        m_storeActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }

    for (uint32_t idx = 0; idx < kMaxPendingVfWrites; ++idx)
    {
        PendingVfWrite &write = m_vfWritePipeline[idx];
        if (!write.valid || write.readyCycle > m_cycle)
            continue;
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((write.laneMask & laneForComponent(component)) != 0u &&
                m_vfLatestWrite[write.reg][component] == write.sequence)
            {
                m_state.vf[write.reg][component] = write.value[component];
            }
        }
        write = {};
        m_vfWriteActiveMask &= static_cast<uint16_t>(~(1u << idx));
    }

    for (uint32_t idx = 0; idx < kMaxPendingViWrites; ++idx)
    {
        PendingViWrite &write = m_viWritePipeline[idx];
        if (!write.valid || write.readyCycle > m_cycle)
            continue;
        if (m_viLatestWrite[write.reg] == write.sequence)
            m_state.vi[write.reg] = static_cast<int16_t>(write.value);
        write = {};
        m_viWriteActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }

    for (uint32_t idx = 0; idx < kMaxPendingAccWrites; ++idx)
    {
        PendingAccWrite &write = m_accWritePipeline[idx];
        if (!write.valid || write.readyCycle > m_cycle)
            continue;
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((write.laneMask & laneForComponent(component)) != 0u &&
                m_accLatestWrite[component] == write.sequence)
            {
                m_state.acc[component] = write.value[component];
            }
        }
        write = {};
        m_accWriteActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }
}

bool VU1Interpreter::pipelinesPending() const
{
    if (GetVu1OptConfigOnce().optSched)
    {
        return m_fdiv.valid || m_xgkick.active ||
               m_flagActiveMask != 0u || m_efuActiveMask != 0u ||
               m_storeActiveMask != 0u || m_vfWriteActiveMask != 0u ||
               m_viWriteActiveMask != 0u || m_accWriteActiveMask != 0u;
    }

    if (m_fdiv.valid || m_xgkick.active)
        return true;
    for (const ScalarPipelineEntry &entry : m_efu)
        if (entry.valid)
            return true;
    for (const FlagPipelineEntry &entry : m_flagPipeline)
        if (entry.valid)
            return true;
    for (const PendingStore &store : m_storePipeline)
        if (store.valid)
            return true;
    for (const PendingVfWrite &write : m_vfWritePipeline)
        if (write.valid)
            return true;
    for (const PendingViWrite &write : m_viWritePipeline)
        if (write.valid)
            return true;
    for (const PendingAccWrite &write : m_accWritePipeline)
        if (write.valid)
            return true;
    return false;
}

uint64_t VU1Interpreter::calculatePairReadyCycle(const DecodedInstructionPair &decoded) const
{
    uint64_t ready = m_cycle;
    const InstructionUsage *usages[2] = {
        &decoded.upperUsage,
        &decoded.lowerUsage};
    for (const InstructionUsage *usage : usages)
    {
        for (uint32_t index = 0; index < usage->vfReadCount; ++index)
        {
            const VfAccess &access = usage->vfRead[index];
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((access.lanes & laneForComponent(component)) != 0u)
                    ready = std::max(ready, m_vfReady[access.reg][component]);
            }
        }
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((usage->accRead & laneForComponent(component)) != 0u)
                ready = std::max(ready, m_accReady[component]);
        }
    }

    if (GetVu1OptConfigOnce().optSched)
    {
        // O3：仅 Lower 读 VI，使用 countr_zero 位扫描跳过空位
        uint16_t viReadMask = static_cast<uint16_t>(decoded.lowerUsage.viRead & ~1u);
        while (viReadMask != 0u)
        {
            const uint32_t reg = static_cast<uint32_t>(std::countr_zero(viReadMask));
            viReadMask &= static_cast<uint16_t>(viReadMask - 1u);
            ready = std::max(ready, m_viReady[reg]);
        }
    }
    else
    {
        for (const InstructionUsage *usage : usages)
        {
            for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)
            {
                if ((usage->viRead & (1u << reg)) != 0u)
                    ready = std::max(ready, m_viReady[reg]);
            }
        }
    }

    if (decoded.lowerUsage.pipeline == PipelineFdiv && m_fdiv.valid)
        ready = std::max(ready, m_fdiv.readyCycle);
    if (decoded.lowerUsage.pipeline == PipelineEfu)
        ready = std::max(ready, m_efuResourceReady);
    if (decoded.lowerUsage.waitQ && m_fdiv.valid)
        ready = std::max(ready, m_fdiv.readyCycle);
    if (decoded.lowerUsage.waitP)
    {
        for (const ScalarPipelineEntry &entry : m_efu)
            if (entry.valid)
                ready = std::max(ready, entry.readyCycle);
    }
    if (decoded.lowerUsage.pipeline == PipelineXgkick && m_xgkick.active)
        ready = std::max(ready, m_cycle + 1u);
    return ready;
}

void VU1Interpreter::markPairWrites(const DecodedInstructionPair &decoded)
{
    const VfAccess lowerWrite = decoded.lowerUsage.vfWrite;
    if (lowerWrite.reg != 0u && decoded.lowerEffectiveVfLanes != 0u)
    {
        const uint32_t latency = decoded.lowerUsage.vfLatency != 0u
                                     ? decoded.lowerUsage.vfLatency
                                     : decoded.lowerUsage.latency;
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((decoded.lowerEffectiveVfLanes & laneForComponent(component)) != 0u)
                m_vfReady[lowerWrite.reg][component] = m_cycle + latency;
        }
    }

    const VfAccess upperWrite = decoded.upperUsage.vfWrite;
    if (upperWrite.reg != 0u)
    {
        const uint32_t latency = decoded.upperUsage.vfLatency != 0u
                                     ? decoded.upperUsage.vfLatency
                                     : decoded.upperUsage.latency;
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((upperWrite.lanes & laneForComponent(component)) != 0u)
                m_vfReady[upperWrite.reg][component] = m_cycle + latency;
        }
    }

    if (GetVu1OptConfigOnce().optSched)
    {
        // O3：直接用预计算的唯一 viWriteReg，跳过 15 次循环
        if (decoded.lowerUsage.viWriteReg != 0u)
        {
            m_viReady[decoded.lowerUsage.viWriteReg] =
                m_cycle + (decoded.lowerUsage.viLatency != 0u ? decoded.lowerUsage.viLatency : decoded.lowerUsage.latency);
        }
    }
    else
    {
        for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)
        {
            if ((decoded.lowerUsage.viWrite & (1u << reg)) != 0u)
                m_viReady[reg] = m_cycle + (decoded.lowerUsage.viLatency != 0u ? decoded.lowerUsage.viLatency : decoded.lowerUsage.latency);
        }
    }

    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((decoded.upperUsage.accWrite & laneForComponent(component)) != 0u)
            m_accReady[component] = m_cycle + kAccForwardLatency;
    }
}
```

```cpp
// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [替换 4] 替换 decodeInstructionPair / getDecodedInstructionPairForPc / run（O1 懒解码引用缓存 + R2-59 按 lane 合并）

VU1Interpreter::DecodedInstructionPair VU1Interpreter::decodeInstructionPair(const uint8_t *vuCode, uint32_t pc) const
{
    DecodedInstructionPair decoded;
    std::memcpy(&decoded.lower, vuCode + pc, sizeof(decoded.lower));
    std::memcpy(&decoded.upper, vuCode + pc + sizeof(decoded.lower), sizeof(decoded.upper));
    decoded.iBit = (decoded.upper & 0x80000000u) != 0u;
    decoded.eBit = (decoded.upper & 0x40000000u) != 0u;
    decoded.mBit = (decoded.upper & 0x20000000u) != 0u;
    decoded.dBit = (decoded.upper & 0x10000000u) != 0u;
    decoded.tBit = (decoded.upper & 0x08000000u) != 0u;
    decoded.upperUsage = decodeUpperUsage(decoded.upper);
    if (!decoded.iBit)
        decoded.lowerUsage = decodeLowerUsage(decoded.lower);

    // O1/O3：解码期预计算唯一写入 VI 编号
    const uint16_t viWriteMask = static_cast<uint16_t>(decoded.lowerUsage.viWrite & ~1u);
    if (viWriteMask != 0u)
        decoded.lowerUsage.viWriteReg = static_cast<uint8_t>(std::countr_zero(viWriteMask));

    // R2-59 精确规则：同周期 Upper/Lower 写同一 VF 时仅抑制重叠 lane，保留非重叠 lane
    const uint8_t upperWriteReg = decoded.upperUsage.vfWrite.reg;
    const uint8_t lowerWriteReg = decoded.lowerUsage.vfWrite.reg;
    decoded.lowerEffectiveVfLanes = ps2x::vu1::ComputeLowerVfWriteMaskAfterUpper(
        upperWriteReg,
        decoded.upperUsage.vfWrite.lanes,
        lowerWriteReg,
        decoded.lowerUsage.vfWrite.lanes);

    if (upperWriteReg != 0u &&
        (vfReadLanes(decoded.lowerUsage, upperWriteReg) != 0u || lowerWriteReg == upperWriteReg))
    {
        decoded.upperVfShadowReg = upperWriteReg;
        if (lowerWriteReg == upperWriteReg && decoded.lowerEffectiveVfLanes == 0u)
            decoded.suppressedLowerVf = upperWriteReg;
    }
    return decoded;
}

const VU1Interpreter::DecodedInstructionPair &VU1Interpreter::getDecodedInstructionPairForPc(
    const uint8_t *vuCode, uint32_t codeSize, PS2Memory *memory, uint32_t pc,
    DecodedInstructionPair &scratch)
{
    if ((pc & 7u) != 0u)
    {
        scratch = decodeInstructionPair(vuCode, pc);
        return scratch;
    }

    const bool trackedVuCode = memory != nullptr &&
                               ((m_unit == Unit::VU1 && vuCode == memory->getVU1Code()) ||
                                (m_unit == Unit::VU0 && vuCode == memory->getVU0Code()));
    if (!trackedVuCode)
    {
        scratch = decodeInstructionPair(vuCode, pc);
        return scratch;
    }

    const uint32_t pairIndex = pc / 8u;
    if (pairIndex >= kMaxDecodedPairs)
    {
        scratch = decodeInstructionPair(vuCode, pc);
        return scratch;
    }

    const uint64_t generation = m_unit == Unit::VU1 ? memory->getVU1CodeGeneration() : memory->getVU0CodeGeneration();
    const bool cacheMiss = !m_decodedCodeCacheValid ||
                           m_cachedVuCode != vuCode ||
                           m_cachedMemory != memory ||
                           m_cachedCodeSize != codeSize ||
                           m_cachedCodeGeneration != generation;

    if (GetVu1OptConfigOnce().optSched)
    {
        // O1：按 PC 懒解码 + epoch 戳失效，避免每次 VIF 上传微程序全量预解码 2048 对
        if (cacheMiss)
        {
            ++m_decodedCacheEpoch;
            if (m_decodedCacheEpoch == 0u)
            {
                m_decodedPairStamp.fill(0u);
                m_decodedCacheEpoch = 1u;
            }
            m_cachedVuCode = vuCode;
            m_cachedMemory = memory;
            m_cachedCodeSize = codeSize;
            m_cachedCodeGeneration = generation;
            m_decodedCodeCacheValid = true;
        }
        if (m_decodedPairStamp[pairIndex] != m_decodedCacheEpoch)
        {
            m_decodedCodeCache[pairIndex] = decodeInstructionPair(vuCode, pc);
            m_decodedPairStamp[pairIndex] = m_decodedCacheEpoch;
        }
        return m_decodedCodeCache[pairIndex];
    }

    if (cacheMiss)
        rebuildDecodedCodeCache(vuCode, codeSize, memory, generation);
    return m_decodedCodeCache[pairIndex];
}

void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,
                         uint8_t *vuData, uint32_t dataSize,
                         GS &gs, PS2Memory *memory, uint32_t maxCycles)
{
    m_activeVuData = vuData;
    m_activeVuDataSize = dataSize;
    m_activeGs = &gs;
    m_activeMemory = memory;

    const int previousRoundingMode = std::fegetround();
    const bool useVuRounding = std::fesetround(FE_TOWARDZERO) == 0;
    const uint64_t budgetEnd = m_cycle + maxCycles;
    const bool optSched = GetVu1OptConfigOnce().optSched;
    bool programEnded = false;

    if (IsVu1NativeEntryEnabledOnce() && m_unit == Unit::VU1 && !pipelinesPending())
    {
        const ps2x::vu1::Vu1EntryGuardState guardState = BuildVu1EntryGuardState(
            m_xgkick.active,
            m_state.branchPending,
            m_state.ebit,
            m_stopRequested,
            m_state.haltAfterDelaySlot);
        const ps2x::vu1::Vu1SafetyDebugConfig &debugCfg = GetVu1SafetyDebugConfigOnce();
        (void)debugCfg;
        if (!ps2x::vu1::ShouldDeclineNativeEntry(guardState))
        {
            // 待 native 块落地后绑定 concurrencyGuard + undoLog 回滚闭环
        }
    }

    // O2：循环前先提交一次就绪管线；开启 optSched 时循环体末尾 advanceOneCycle() 已负责提交，不再每周期重复调用
    if (optSched)
        commitReadyPipelines();
    DecodedInstructionPair scratchPair{};

    while (m_cycle < budgetEnd && !m_stopRequested)
    {
        if (!optSched)
            commitReadyPipelines();
        if (m_state.pc + 8u > codeSize)
            break;

        const DecodedInstructionPair &decoded =
            getDecodedInstructionPairForPc(vuCode, codeSize, memory, m_state.pc, scratchPair);
        if (decoded.upperUsage.reserved || decoded.lowerUsage.reserved)
        {
            reportReservedInstruction(decoded.upperUsage.reserved, decoded.upperUsage.reserved ? decoded.upper : decoded.lower);
            break;
        }

        uint64_t readyCycle = calculatePairReadyCycle(decoded);
        while (readyCycle > m_cycle)
        {
            if (readyCycle >= budgetEnd)
            {
                advanceTo(budgetEnd);
                break;
            }
            advanceTo(readyCycle);
            readyCycle = calculatePairReadyCycle(decoded);
        }
        if (m_cycle >= budgetEnd)
            break;

        const uint8_t writtenVi = decoded.lowerUsage.viWriteReg;
        const int32_t oldVi = writtenVi != 0u ? m_state.vi[writtenVi] : 0;

        const VfAccess upperWrite = decoded.upperUsage.vfWrite;
        const VfAccess lowerWrite = decoded.lowerUsage.vfWrite;
        const bool hasUpperWrite = upperWrite.reg != 0u;
        const bool hasLowerWrite = lowerWrite.reg != 0u && decoded.lowerEffectiveVfLanes != 0u;
        const bool sameVfWrite = hasUpperWrite && hasLowerWrite && (lowerWrite.reg == upperWrite.reg);
        const bool hasDistinctLowerWrite = hasLowerWrite && !sameVfWrite;

        float oldUpperVf[4]{};
        float newUpperVf[4]{};
        float oldLowerVf[4]{};
        float newLowerVf[4]{};
        float oldAcc[4]{};
        float newAcc[4]{};
        if (hasUpperWrite)
            std::memcpy(oldUpperVf, m_state.vf[upperWrite.reg], sizeof(oldUpperVf));
        if (hasDistinctLowerWrite)
            std::memcpy(oldLowerVf, m_state.vf[lowerWrite.reg], sizeof(oldLowerVf));
        if (decoded.upperUsage.accWrite != 0u)
            std::memcpy(oldAcc, m_state.acc, sizeof(oldAcc));

        if (decoded.iBit)
        {
            execUpper(decoded.upper);
            float immediate = 0.0f;
            std::memcpy(&immediate, &decoded.lower, sizeof(immediate));
            m_state.i = normalizeOperand(immediate);
        }
        else if (decoded.upperVfShadowReg != 0u)
        {
            float oldVf[4]{};
            float upperVf[4]{};
            std::memcpy(oldVf, m_state.vf[decoded.upperVfShadowReg], sizeof(oldVf));
            execUpper(decoded.upper);
            std::memcpy(upperVf, m_state.vf[decoded.upperVfShadowReg], sizeof(upperVf));
            // 恢复旧值供同周期 Lower 读取
            std::memcpy(m_state.vf[decoded.upperVfShadowReg], oldVf, sizeof(oldVf));
            execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);
            if (sameVfWrite)
            {
                // R2-59：保留 Lower 写入的非冲突 lane，重叠 lane 由 Upper 胜出
                std::memcpy(newLowerVf, m_state.vf[decoded.upperVfShadowReg], sizeof(newLowerVf));
            }
            std::memcpy(m_state.vf[decoded.upperVfShadowReg], upperVf, sizeof(upperVf));
        }
        else
        {
            execUpper(decoded.upper);
            m_state.vf[0][0] = 0.0f;
            m_state.vf[0][1] = 0.0f;
            m_state.vf[0][2] = 0.0f;
            m_state.vf[0][3] = 1.0f;
            execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);
        }

        m_viBranchBackupValid = false;

        if (hasUpperWrite)
        {
            std::memcpy(newUpperVf, m_state.vf[upperWrite.reg], sizeof(newUpperVf));
            std::memcpy(m_state.vf[upperWrite.reg], oldUpperVf, sizeof(oldUpperVf));
            const uint32_t latency =
                decoded.upperUsage.vfLatency != 0u
                    ? decoded.upperUsage.vfLatency
                    : decoded.upperUsage.latency;
            queueVfWrite(upperWrite.reg, upperWrite.lanes, newUpperVf, latency);
        }
        if (sameVfWrite)
        {
            const uint32_t latency = decoded.lowerUsage.vfLatency != 0u
                                         ? decoded.lowerUsage.vfLatency
                                         : decoded.lowerUsage.latency;
            queueVfWrite(lowerWrite.reg, decoded.lowerEffectiveVfLanes, newLowerVf, latency);
        }
        else if (hasDistinctLowerWrite)
        {
            std::memcpy(newLowerVf, m_state.vf[lowerWrite.reg], sizeof(newLowerVf));
            std::memcpy(m_state.vf[lowerWrite.reg], oldLowerVf, sizeof(oldLowerVf));
            const uint32_t latency = decoded.lowerUsage.vfLatency != 0u
                                         ? decoded.lowerUsage.vfLatency
                                         : decoded.lowerUsage.latency;
            queueVfWrite(lowerWrite.reg, decoded.lowerEffectiveVfLanes, newLowerVf, latency);
        }
        if (decoded.upperUsage.accWrite != 0u)
        {
            std::memcpy(newAcc, m_state.acc, sizeof(newAcc));
            std::memcpy(m_state.acc, oldAcc, sizeof(oldAcc));
            queueAccWrite(decoded.upperUsage.accWrite, newAcc, kAccForwardLatency);
        }
        if (writtenVi != 0u)
        {
            const int32_t newVi = m_state.vi[writtenVi];
            m_state.vi[writtenVi] = oldVi;
            const uint32_t latency =
                decoded.lowerUsage.viLatency != 0u
                    ? decoded.lowerUsage.viLatency
                    : decoded.lowerUsage.latency;
            queueViWrite(writtenVi, newVi, latency);
        }

        markPairWrites(decoded);
        if (writtenVi != 0u && decoded.lowerUsage.delaysNextBranchRead)
            recordViWriteForBranch(writtenVi, oldVi);

        m_state.vf[0][0] = 0.0f;
        m_state.vf[0][1] = 0.0f;
        m_state.vf[0][2] = 0.0f;
        m_state.vf[0][3] = 1.0f;
        m_state.vi[0] = 0;

        uint32_t nextPc = m_state.pc + 8u;
        if (nextPc >= codeSize)
            nextPc = 0u;
        m_state.pc = nextPc;

        if (m_state.branchPending)
        {
            if (m_state.branchDelay == 0u)
            {
                m_state.pc = m_state.branchTarget & microAddressMask();
                m_state.branchPending = false;
            }
            else
            {
                --m_state.branchDelay;
            }
        }

        const bool dHalt = decoded.dBit && m_state.dBitEnabled;
        const bool tHalt = decoded.tBit && m_state.tBitEnabled;
        const bool haltBit = dHalt || tHalt;
        const bool haltBranch = haltBit && decoded.lowerUsage.pipeline == PipelineBranch;

        if (m_state.haltAfterDelaySlot)
        {
            m_state.stoppedByD = m_pendingHaltD;
            m_state.stoppedByT = m_pendingHaltT;
            programEnded = true;
        }
        else if (m_state.ebit)
            programEnded = true;
        else if (haltBit && !haltBranch)
        {
            m_state.stoppedByD = dHalt;
            m_state.stoppedByT = tHalt;
            programEnded = true;
        }
        else if (decoded.eBit)
            m_state.ebit = true;
        else if (haltBranch)
        {
            m_state.haltAfterDelaySlot = true;
            m_pendingHaltD = dHalt;
            m_pendingHaltT = tHalt;
        }

        advanceOneCycle();
        if (programEnded)
            break;
    }

    if (programEnded)
    {
        flushPipelines();
        m_state.ebit = false;
        m_state.haltAfterDelaySlot = false;
        m_pendingHaltD = false;
        m_pendingHaltT = false;
    }
    m_state.cycles = m_cycle;
    if (useVuRounding && previousRoundingMode != -1)
        std::fesetround(previousRoundingMode);
}
```

---

#### 补丁 C：`ps2xRecomp/src/lib/vu_translator.cpp`（Recomp 侧实锤正确性修复）

**落点**：`ps2xRecomp/src/lib/vu_translator.cpp`
- 替换 1：`switch (format)` 中 `case COP2_CFC2`、`case COP2_QMTC2`、`case COP2_CTC2`
- 替换 2：Special2 `switch (vu_func)` 中 `case VU0_S2_VABS`、`case VU0_S2_VMOVE`、`case VU0_S2_VMR32`、`case VU0_S2_VCLIPw`

```cpp
// === PATCH: ps2xRecomp/src/lib/vu_translator.cpp ===
// [替换 1] 替换 switch (format) 中的 case COP2_CFC2 / COP2_QMTC2 / COP2_CTC2

        case COP2_CFC2:
        {
            if (rd < 16)
            {
                // PS2 EE 规范：CFC2 读 16 位 VI 寄存器必须做有符号扩展
                return fmt::format(
                    "SET_GPR_U32(ctx, {}, static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(ctx->vi[{}]))));",
                    rt, rd);
            }

            switch (rd)
            {
            case VU0_CR_STATUS:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_status);", rt);
            case VU0_CR_MAC:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_mac_flags);", rt);
            case VU0_CR_CLIP:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_clip_flags & 0x00FFFFFFu);", rt);
            case VU0_CR_R:
                // R 寄存器高位固定 0x3F800000（[1.0, 2.0)）
                return fmt::format(
                    "SET_GPR_U32(ctx, {}, 0x3F800000u | (static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_castps_si128(ctx->vu0_r))) & 0x007FFFFFu));",
                    rt);
            case VU0_CR_I:
                return fmt::format("{{ uint32_t bits; std::memcpy(&bits, &ctx->vu0_i, sizeof(bits)); SET_GPR_U32(ctx, {}, bits); }}", rt);
            case VU0_CR_Q:
                return fmt::format("{{ uint32_t bits; std::memcpy(&bits, &ctx->vu0_q, sizeof(bits)); SET_GPR_U32(ctx, {}, bits); }}", rt);
            case VU0_CR_TPC:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_tpc >> 3);", rt);
            case VU0_CR_CMSAR0:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_cmsar0);", rt);
            case VU0_CR_FBRST:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_fbrst);", rt);
            case VU0_CR_VPU_STAT:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_vpu_stat);", rt);
            case VU0_CR_CMSAR1:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_cmsar1);", rt);
            default:
                return fmt::format("// Unimplemented CFC2 VU control register: {}", rd);
            }
        }
        case COP2_QMTC2:
        {
            // VF0 硬连线为 (0,0,0,1)，禁止写入
            if (rd == 0)
            {
                return "// QMTC2 write to VF0 ignored";
            }
            return fmt::format("ctx->vu0_vf[{}] = _mm_castsi128_ps(GPR_VEC(ctx, {}));", rd, rt);
        }
        case COP2_CTC2:
        {
            if (rd < 16)
            {
                if (rd == 0)
                {
                    return "// CTC2 write to VI0 ignored";
                }
                return fmt::format("ctx->vi[{}] = static_cast<uint16_t>(GPR_U32(ctx, {}));", rd, rt);
            }

            switch (rd)
            {
            case VU0_CR_STATUS:
                return fmt::format("ctx->vu0_status = static_cast<uint16_t>(GPR_U32(ctx, {}) & 0xFFFFu);", rt);
            case VU0_CR_MAC:
            case VU0_CR_TPC:
            case VU0_CR_VPU_STAT:
                return fmt::format("// CTC2 write to read-only VU control register {} ignored", rd);
            case VU0_CR_CLIP:
                return fmt::format("ctx->vu0_clip_flags = GPR_U32(ctx, {}) & 0x00FFFFFFu;", rt);
            case VU0_CR_R:
                // 保持 0x3F800000 指数域不变，仅更新低 23 位尾数
                return fmt::format(
                    "ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>(0x3F800000u | (GPR_U32(ctx, {}) & 0x007FFFFFu))));",
                    rt);
            case VU0_CR_I:
                return fmt::format("{{ uint32_t tmp = GPR_U32(ctx, {}); std::memcpy(&ctx->vu0_i, &tmp, sizeof(tmp)); }}", rt);
            case VU0_CR_Q:
                return fmt::format("{{ uint32_t tmp = GPR_U32(ctx, {}); std::memcpy(&ctx->vu0_q, &tmp, sizeof(tmp)); }}", rt);
            case VU0_CR_CMSAR0:
                return fmt::format("ctx->vu0_cmsar0 = GPR_U32(ctx, {});", rt);
            case VU0_CR_FBRST:
                return fmt::format("ctx->vu0_fbrst = GPR_U32(ctx, {}) & 0x00000C0Cu;", rt);
            case VU0_CR_CMSAR1:
                return fmt::format("ctx->vu0_cmsar1 = GPR_U32(ctx, {});", rt);
            default:
                return fmt::format("// Unimplemented CTC2 VU control register: {}", rd);
            }
        }
```

```cpp
// === PATCH: ps2xRecomp/src/lib/vu_translator.cpp ===
// [替换 2] 替换 Special2 switch (vu_func) 中的 VU0_S2_VABS / VU0_S2_VMOVE / VU0_S2_VMR32 / VU0_S2_VCLIPw

                case VU0_S2_VABS:
                {
                    if (inst.rt == 0)
                        return "// VABS write to VF0 ignored";
                    uint8_t dest_mask = inst.vectorInfo.vectorField;
                    return fmt::format("{{ __m128 res = _mm_and_ps(ctx->vu0_vf[{}], _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF))); "
                                       "__m128i mask = _mm_set_epi32({}, {}, {}, {}); "
                                       "ctx->vu0_vf[{}] = _mm_blendv_ps(ctx->vu0_vf[{}], res, _mm_castsi128_ps(mask)); }}",
                                       inst.rd,
                                       (dest_mask & 0x1) ? -1 : 0, (dest_mask & 0x2) ? -1 : 0,
                                       (dest_mask & 0x4) ? -1 : 0, (dest_mask & 0x8) ? -1 : 0,
                                       inst.rt, inst.rt);
                }
                case VU0_S2_VMOVE:
                {
                    if (inst.rt == 0)
                        return "// VMOVE write to VF0 ignored";
                    uint8_t dest_mask = inst.vectorInfo.vectorField;
                    return fmt::format(
                        "{{ __m128i mask = _mm_set_epi32({}, {}, {}, {}); "
                        "ctx->vu0_vf[{}] = _mm_blendv_ps(ctx->vu0_vf[{}], ctx->vu0_vf[{}], _mm_castsi128_ps(mask)); }}",
                        (dest_mask & 0x1) ? -1 : 0,
                        (dest_mask & 0x2) ? -1 : 0,
                        (dest_mask & 0x4) ? -1 : 0,
                        (dest_mask & 0x8) ? -1 : 0,
                        inst.rt, inst.rt, inst.rd);
                }
                case VU0_S2_VMR32:
                {
                    if (inst.rt == 0)
                        return "// VMR32 write to VF0 ignored";
                    uint8_t dest_mask = inst.vectorInfo.vectorField;
                    return fmt::format(
                        "{{ __m128 res = _mm_shuffle_ps(ctx->vu0_vf[{}], ctx->vu0_vf[{}], _MM_SHUFFLE(0,3,2,1)); "
                        "__m128i mask = _mm_set_epi32({}, {}, {}, {}); "
                        "ctx->vu0_vf[{}] = _mm_blendv_ps(ctx->vu0_vf[{}], res, _mm_castsi128_ps(mask)); }}",
                        inst.rd, inst.rd,
                        (dest_mask & 0x1) ? -1 : 0,
                        (dest_mask & 0x2) ? -1 : 0,
                        (dest_mask & 0x4) ? -1 : 0,
                        (dest_mask & 0x8) ? -1 : 0,
                        inst.rt, inst.rt);
                }
                case VU0_S2_VCLIPw:
                {
                    // 修复 1：取 |ft.w| 再构造 ±|ft.w|，防止 ft.w < 0 时正负裁剪面反转
                    // 修复 2：按 PS2 规范排列 bit0=+X(gt), bit1=-X(lt), bit2=+Y, bit3=-Y, bit4=+Z, bit5=-Z
                    return fmt::format(
                        "{{ __m128 fs = ctx->vu0_vf[{}]; "
                        "__m128 ft_w = _mm_shuffle_ps(ctx->vu0_vf[{}], ctx->vu0_vf[{}], _MM_SHUFFLE(3,3,3,3)); "
                        "__m128 abs_w = _mm_and_ps(ft_w, _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF))); "
                        "__m128 neg_w = _mm_xor_ps(abs_w, _mm_castsi128_ps(_mm_set1_epi32(0x80000000))); "
                        "uint32_t gt_mask = static_cast<uint32_t>(_mm_movemask_ps(_mm_cmpgt_ps(fs, abs_w))); "
                        "uint32_t lt_mask = static_cast<uint32_t>(_mm_movemask_ps(_mm_cmplt_ps(fs, neg_w))); "
                        "uint32_t flags = "
                        "((gt_mask & 0x1u) << 0) | ((lt_mask & 0x1u) << 1) | "
                        "((gt_mask & 0x2u) << 1) | ((lt_mask & 0x2u) << 2) | "
                        "((gt_mask & 0x4u) << 2) | ((lt_mask & 0x4u) << 3); "
                        "ctx->vu0_clip_flags = ((ctx->vu0_clip_flags << 6) | (flags & 0x3Fu)) & 0xFFFFFFu; }}",
                        inst.rd, inst.rt, inst.rt);
                }
```

---

### 3. ③ 开关、验收与回退

#### 3.1 开关定义与既有开关关系

| 环境变量（env） | 配置字段 | 默认值 | 读取落点 | 与既有开关关系 |
|---|---|---|---|---|
| `PS2X_VU1_OPT_SCHED` | `Vu1OptConfig::optSched` | `0`（关） | **Runtime 侧**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（`GetVu1OptConfigOnce()`，进程内一次解析） | 独立于 `PS2X_VU1_NATIVE`；控制 O1 懒解码引用缓存、O2 活跃管线位掩码去重提交、O3 `viRead`/`viWrite` 位扫描；与精确基线逐比特等价。 |
| `PS2X_VU1_FAST_FMAC` | `Vu1OptConfig::fastFmac` | `0`（关） | **Runtime 侧**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（`GetVu1OptConfigOnce()`） | 控制 O4 SSE2 128-bit 快速 FMAC 规范化；当既有 `PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 开启时自动压制为 `false`；不依赖 `PS2X_CPU_AVX2`。 |
| `PS2X_VU1_NATIVE`（既有） | `IsVu1NativeEntryEnabledOnce()` | `0`（关） | Runtime 侧：`ps2_vu1_core.cpp` | 保持不变；未来 native 入口仍走 `ShouldDeclineNativeEntry` + `ValidateVu1PairStructure` + `Vu1QwordUndoLog`。 |
| `PS2X_VU1_FORCE_FALLBACK_REPLAY` / `PS2X_VU1_UNDO_CHECK`（既有） | `Vu1SafetyDebugConfig` | `0`（关） | Runtime 侧：`ps2_vu1_safety_guards.h` | 保持不变；作为回滚重放基线对照与 16KB 单写者并发检测探针。 |
| Recomp 侧修复 | 无特征开关 | 常开 | **Recomp 侧**：`ps2xRecomp/src/lib/vu_translator.cpp` | 属于明确的 `VCLIPw`/`VF0`/`CFC2`/`CTC2` 规范 Bug 修复，直接生效。 |

#### 3.2 验收口径

1. **上下校逐位 / 误差对照**：
   - 在相同微程序与 16KB `vuData` 初始快照下，对比 `PS2X_VU1_OPT_SCHED=0, PS2X_VU1_FAST_FMAC=0`（精确基线）与 `PS2X_VU1_OPT_SCHED=1, PS2X_VU1_FAST_FMAC=0`：要求 `vf[0..31]`、`vi[0..15]`、`acc`、`q`、`p`、`mac`、`clip`、`status`、`cycles`、`vuData[16KB]` 及 `XGKICK` 提交的 GIF 包 **100% 逐比特一致**。
   - 对比 `PS2X_VU1_FAST_FMAC=1` 与精确基线：常规有限浮点结果 `<= 1 ULP`、`clip` 24 位逐位一致、无任何 `Inf`/`NaN` 写入 `vf`/`acc`。
2. **标志位与分支行为专项回归**：
   - 覆盖 5 类边界用例：① `VCLIPw` 在 `ft.w > 0` 与 `ft.w < 0` 下的 6 面位序；② `QMTC2`/`VABS`/`VMOVE`/`VMR32` 写 `VF0` 保持 `(0,0,0,1)`；③ 同周期 Upper `ADD.xyz vf1` + Lower `LQ.w vf1` 保留 `vf1.w`（R2-59）；④ IALU 写 VI 后分支对遭遇 ≥1 周期 FMAC 停顿，分支读到新 VI；⑤ 同周期 Upper FMAC + Lower `FSSET` 保留当前 Z/S/U/O 位且 sticky 被 `FSSET` 覆写。
3. **i3-4170 热点耗时采样**：
   - 固定 Windows 电源计划，对同一段代表性 VU1 负载分别在 `(0,0)`、`(1,0)`、`(1,1)` 三档下用 ETW/VTune 采集：`VU1Interpreter::run` 总耗时、`commitReadyPipelines` / `calculatePairReadyCycle` / `normalizeFmacResult` / `rebuildDecodedCodeCache` 独占时间占比，以及每千 VU 周期平均微秒数（us/kcycle）。

#### 3.3 回退到精确解释器的判据与触发点

- **编译期 / 能力回退**：非 SSE2 平台 `PS2X_VU1_HAS_SSE2 == 0` 时，`tryNormalizeFmacFastSse()` 恒返回 `false`，直接回退标量精确路径。
- **指令级自动回退（O4）**：`PS2X_VU1_FAST_FMAC=1` 下，任意有效写入 lane 出现 `exponent == 0xFF`（`Inf`/`NaN`），`tryNormalizeFmacFastSse()` 返回 `false`，当条指令立即回退 `calculateFmacExactResult()` + `normalizeFmacExactResult()`。
- **块级 / 入口级回退（E.12 / R2-52 / R2-58）**：`PS2X_VU1_NATIVE=1` 下，满足 `ShouldDeclineNativeEntry(guardState)`（`xgkickActive` / `branchPending` / `ebit` / `stopRequested` / `haltAfterDelaySlot`）、`pipelinesPending()`、`ValidateVu1PairStructure(...) != Supported`、`!AreSpeculatedLanesSatisfied(...)`、并发守卫失败或运行时 bailout 时，经 `Vu1QwordUndoLog::RollbackAndReturnFalse(vuData)` 逆序恢复 16KB 数据内存并落回精确解释器。
- **全局 kill-switch**：将 `PS2X_VU1_OPT_SCHED=0`、`PS2X_VU1_FAST_FMAC=0`、`PS2X_VU1_NATIVE=0`（或置 `PS2X_VU1_FORCE_FALLBACK_REPLAY=1`）即可一键恢复保守精确路径。
WebChannel 会话已建立并关闭 (SID=1tT-nT...cQ0A)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_dfba34bad5cb09e9 requestId=r_76b919d72fd3f001 responseId=rc_22bb7d2a74b94b17
生成遥测: 出 19.9K tok · 解码 157.4 t/s (峰值 206) · 端到端 135.1 t/s · 首字 12.8s · 总 147.2s

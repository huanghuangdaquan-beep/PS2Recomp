# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q2 · VU1 真实微码位级快照夹具（headless，无窗口）

## 背景与约束

目标机 i3-4170（2C4T）；本任务只产出离线自检夹具，不改 VU 解释器/快路径代码。期望值来源口径必须写明：**优先用精确解释器 oracle（两份全新解释器双跑快照哈希一致）+ 公开 VU1 指令语义手算关键标量/lane 输出**；禁止把特定游戏微码固化为期望值。headless 路径：`GS gs;` 默认构造、不 `init()`，不传窗口/音频；`execute(GS&, PS2Memory*)` 用最小 GS 桩（现有夹具口径）。

现状：`dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp` 只有全零程序确定性/周期有界/Q=1.0 三条基本断言；本任务补齐真实 VU1 机器码夹具。

## 要交付的内容

### ① 完整可编译的扩展版 `vu_headless_selfcheck.cpp`

用 `=== FILE: dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp ===` 围栏给完整文件（保留现有确定性双跑/周期有界/Q 复位断言，新增下述夹具）。要求：
- 每条夹具：构造 VU1 代码内存（机器码 64-bit 上下指令对，按 `ps2_vu1_core.cpp` 的编码/位域口径）+ 数据内存（可预置 VF/VI/ACC/Q/P/I）；`execute(...)` 后断言 KEY 输出（逐 lane VF/VI/ACC 值、mac/clip/status 标志位、q/p/i、cycles、pc、top/itop）；打印 PASS/FAIL 与最终快照 FNV-1a 哈希；最终 `return pass ? 0 : 3`。
- 提供机器码小工具函数（按指令助记符/字段拼 64-bit 对），便于阅读与复核；编码口径必须与 core 解码一致（先读嵌入源码核对）。
- 每条夹具标注：指令语义、预期值来源（oracle 双跑 / 手算）、覆盖的红线点。

### ② 夹具清单（至少覆盖，可合并但不得少于下列红线点）

1. **FMAC 基本与累加**：`VADD/VFMA/VMUL` 单条与连续累加，VF 四 lane 精确值；ACC 链路 1 周期转发。
2. **FMAC sticky / 下溢 / NaN 边界**：接近 ±最大值、下溢归零、Inf/NaN 输入下 mac sticky/红旗（R 标志）置位口径；断言 mac/status 位。
3. **CLIP 24-bit 移位历史 + FCSET/CLIP 红旗**：CLIP 比较写 clip 寄存器与 FCSET 语义；红旗/clip 历史位。
4. **FTOI / ITOF**：定点-浮点往返，VI/VF 取值与饱和/截断口径。
5. **MAXI / MINI**：整数比较选大/选小，VI 结果。
6. **延迟槽内有效指令**：分支/跳转后延迟槽指令仍提交；核对 `branchDelay`/`haltAfterDelaySlot` 状态。
7. **上下校写同一 VF 碰撞 suppress**：同一周期 upper/lower 写同一 VF 时按解释器 suppress 口径；断言目标寄存器未被错误覆盖。
8. **VI 分支回绕 / 延迟槽分支**：`IBEQ/IBNE` 类分支（以 core 实际支持的分支指令为准）回绕 PC、延迟槽备份 VI 值。
9. **XGKICK 边界与 m_vuMemory**：XGKICK 包地址/字节数边界；不触发真实 GS 提交时的安全口径；cycles 与 pending 状态有界。
10. **Q/P/I 复位值**：Q=1.0 复位；P/I 复位口径；单条除法/EFU 后 Q/P 标量管线值与 ready 口径。
11. **EFU/ER/SQRT 边界**：平方根/倒数除零、Inf、NaN 输入的输出与标志（以 core 实际实现为准；未实现的指令标注 reserved/保留并安全退出）。
12. **保留/非法指令安全退出**：编码保留位指令不跑飞、cycles 有界、PC 不越界。

### ③ 断言与口径说明

- 快照哈希打包字段沿用现有 `SnapshotHash`（vf/vi/acc/q/p/i/r/pc/mac/clip/status/cycles/ebit/top/itop/分支状态）；新增字段不得破坏既有哈希口径。
- 每条夹具给：输入预置、执行后断言表达式、预期值手算说明或「oracle 双跑一致」标注；VI 分支备份、上下校碰撞等不可手算的点以解释器双跑 + 守卫不变量（对照 `vu1_guards_selfcheck.cpp`）为准。
- 给出 `compile_vu_headless.bat` 是否需要改动的说明（现有链接库口径）；如无需改动则明确写「沿用现有 bat」。

## 嵌入源码（核对用，禁止照抄）


----- FILE: ps2xRuntime/include/runtime/ps2_vu1.h -----
#ifndef PS2_VU1_H
#define PS2_VU1_H

#include <array>
#include <cstdint>

class GS;
class PS2Memory;

struct VU1State
{
    float vf[32][4];
    int32_t vi[16];
    float acc[4];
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
        uint8_t suppressedLowerVf = 0;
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
    std::array<DecodedInstructionPair, kMaxDecodedPairs> m_decodedCodeCache{};
    const uint8_t *m_cachedVuCode = nullptr;
    const PS2Memory *m_cachedMemory = nullptr;
    uint32_t m_cachedCodeSize = 0;
    uint64_t m_cachedCodeGeneration = 0;
    bool m_decodedCodeCacheValid = false;

    std::array<FlagPipelineEntry, kMaxFlagEntries> m_flagPipeline{};
    ScalarPipelineEntry m_fdiv{};
    std::array<ScalarPipelineEntry, 2> m_efu{};
    std::array<PendingStore, kMaxPendingStores> m_storePipeline{};
    std::array<PendingVfWrite, kMaxPendingVfWrites> m_vfWritePipeline{};
    std::array<PendingViWrite, kMaxPendingViWrites> m_viWritePipeline{};
    std::array<PendingAccWrite, kMaxPendingAccWrites> m_accWritePipeline{};
    XgkickPipeline m_xgkick{};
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
    uint8_t m_viBranchBackupReg = 0;
    bool m_viBranchBackupValid = false;
    uint8_t *m_activeVuData = nullptr;
    uint32_t m_activeVuDataSize = 0;
    GS *m_activeGs = nullptr;
    PS2Memory *m_activeMemory = nullptr;
    bool m_stopRequested = false;
    bool m_pendingHaltD = false;
    bool m_pendingHaltT = false;

    void run(uint8_t *vuCode, uint32_t codeSize,
             uint8_t *vuData, uint32_t dataSize,
             GS &gs, PS2Memory *memory, uint32_t maxCycles);

    InstructionUsage decodeUpperUsage(uint32_t upper) const;
    InstructionUsage decodeLowerUsage(uint32_t lower) const;
    static void addVfRead(InstructionUsage &usage, uint8_t reg, uint8_t lanes);
    static void addVfWrite(InstructionUsage &usage, uint8_t reg, uint8_t lanes);
    static uint8_t vfReadLanes(const InstructionUsage &usage, uint8_t reg);
    DecodedInstructionPair decodeInstructionPair(const uint8_t *vuCode, uint32_t pc) const;
    DecodedInstructionPair getDecodedInstructionPairForPc(const uint8_t *vuCode, uint32_t codeSize, PS2Memory *memory, uint32_t pc);
    void rebuildDecodedCodeCache(const uint8_t *vuCode, uint32_t codeSize, const PS2Memory *memory, uint64_t generation);

    void execUpper(uint32_t instr);
    void execLower(uint32_t instr, uint8_t *vuData, uint32_t dataSize, GS &gs, PS2Memory *memory, uint32_t upperInstr);

    void applyDest(float *dst, const float *result, uint8_t dest);
    void applyDestAcc(const float *result, uint8_t dest);
    void applyFmacDest(float *dst, float *result, uint8_t dest);
    void applyFmacDestAcc(float *result, uint8_t dest);
    void normalizeFmacResult(float *result, uint8_t dest, uint8_t laneFlags[4]);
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

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp -----
#include "runtime/ps2_vu1.h"
#include "runtime/gs/ps2_gif_arbiter.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#include "ps2_vu1_detail.h"
// round3: 接入 VU1 安全守卫谓词头。当前 core 仍是精确解释器、尚无 native 编译入口，
// 因此守卫暂不在热路径拦截；头文件随 TU 接入，待 native entry 落地后复用 ShouldDeclineNativeEntry。
// 开关回退：删除此 include 即回到未接线状态。
#include "ps2_vu1_safety_guards.h"

#include <algorithm>
#include <cfenv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <ps2_log.h>

namespace
{
    constexpr uint8_t laneForComponent(uint32_t component)
    {
        return static_cast<uint8_t>(1u << (3u - component));
    }

    // round4 Q7：一次解析 VU1 native 总开关（默认 OFF，禁止热路径调用 getenv）。
    bool IsVu1NativeEntryEnabledOnce() noexcept
    {
        static const bool enabled = []() noexcept -> bool
        {
            const char *raw = std::getenv("PS2X_VU1_NATIVE");
            return raw != nullptr &&
                   (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
                    std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0);
        }();
        return enabled;
    }

    // round4 Q7：一次解析 VU1 安全调试开关（默认均 OFF）。
    const ps2x::vu1::Vu1SafetyDebugConfig &GetVu1SafetyDebugConfigOnce() noexcept
    {
        static const ps2x::vu1::Vu1SafetyDebugConfig cfg =
            ps2x::vu1::LoadVu1SafetyDebugConfigFromEnvOnce();
        return cfg;
    }

    // 从解释器权威状态实时采样 E.12 入口守卫，不维护冗余副本以防状态漂移。
    ps2x::vu1::Vu1EntryGuardState BuildVu1EntryGuardState(bool xgkickActive,
                                                          bool branchPending,
                                                          bool ebit,
                                                          bool stopRequested,
                                                          bool haltAfterDelaySlot) noexcept
    {
        ps2x::vu1::Vu1EntryGuardState st{};
        st.xgkickActive = xgkickActive;
        st.branchPending = branchPending;
        st.ebit = ebit;
        st.stopRequested = stopRequested;
        st.haltAfterDelaySlot = haltAfterDelaySlot;
        return st;
    }
}

void VU1Interpreter::addVfRead(InstructionUsage &usage, uint8_t reg, uint8_t lanes)
{
    if (lanes == 0u)
        return;
    for (uint32_t index = 0; index < usage.vfReadCount; ++index)
    {
        if (usage.vfRead[index].reg == reg)
        {
            usage.vfRead[index].lanes |= lanes;
            return;
        }
    }
    if (usage.vfReadCount < usage.vfRead.size())
        usage.vfRead[usage.vfReadCount++] = {reg, lanes};
}

void VU1Interpreter::addVfWrite(InstructionUsage &usage, uint8_t reg, uint8_t lanes)
{
    if (reg == 0u || lanes == 0u)
        return;
    if (usage.vfWrite.reg == 0u)
        usage.vfWrite = {reg, lanes};
    else if (usage.vfWrite.reg == reg)
        usage.vfWrite.lanes |= lanes;
}

uint8_t VU1Interpreter::vfReadLanes(const InstructionUsage &usage, uint8_t reg)
{
    for (uint32_t index = 0; index < usage.vfReadCount; ++index)
    {
        if (usage.vfRead[index].reg == reg)
            return usage.vfRead[index].lanes;
    }
    return 0u;
}

VU1Interpreter::VU1Interpreter(Unit unit)
    : m_unit(unit)
{
    reset();
}

void VU1Interpreter::resetScheduler()
{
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
    m_viBranchBackupReg = 0;
    m_viBranchBackupValid = false;
    m_stopRequested = false;
    m_pendingHaltD = false;
    m_pendingHaltT = false;
}

void VU1Interpreter::reset()
{
    std::memset(&m_state, 0, sizeof(m_state));
    m_state.vf[0][3] = 1.0f;
    m_state.q = 1.0f;
    m_state.r = 0x3F800000u;
    m_cycle = 0;
    resetScheduler();
}

float VU1Interpreter::broadcast(const float *vf, uint8_t bc)
{
    return normalizeOperand(vf[bc & 3u]);
}

float VU1Interpreter::normalizeOperand(float value) const
{
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t exponent = (bits >> 23) & 0xFFu;
    if (exponent == 0u)
    {
        bits &= 0x80000000u;
    }
    else if (exponent == 0xFFu)
    {
        bits = (bits & 0x80000000u) | 0x7F7FFFFFu;
    }
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

float VU1Interpreter::normalizeResult(float value, uint32_t &laneFlags) const
{
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = bits & 0x80000000u;
    const uint32_t magnitude = bits & 0x7FFFFFFFu;
    const uint32_t exponent = (bits >> 23) & 0xFFu;

    laneFlags = sign != 0u ? 0x2u : 0u;
    if (magnitude == 0u)
    {
        laneFlags |= 0x1u;
    }
    else if (exponent == 0u)
    {
        laneFlags |= 0x5u;
        bits = sign;
    }
    else if (exponent == 0xFFu)
    {
        laneFlags |= 0x8u;
        bits = sign | 0x7F7FFFFFu;
    }

    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

uint32_t VU1Interpreter::microAddressMask() const
{
    return m_unit == Unit::VU1 ? 0x3FFFu : 0x0FFFu;
}

int32_t VU1Interpreter::readBranchVi(uint8_t reg) const
{
    if (reg == 0u)
        return 0;
    if (m_viBranchBackupValid &&
        m_viBranchBackupReg == reg)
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
    m_viBranchBackupValid = true;
}

void VU1Interpreter::applyDest(float *dst, const float *result, uint8_t dest)
{
    if (dest & 0x8u)
        dst[0] = result[0];
    if (dest & 0x4u)
        dst[1] = result[1];
    if (dest & 0x2u)
        dst[2] = result[2];
    if (dest & 0x1u)
        dst[3] = result[3];
}

void VU1Interpreter::applyDestAcc(const float *result, uint8_t dest)
{
    applyDest(m_state.acc, result, dest);
}

void VU1Interpreter::normalizeFmacResult(float *result, uint8_t dest,
                                         uint8_t laneFlags[4])
{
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

bool VU1Interpreter::calculateFmacExactResult(uint32_t component,
                                               long double &result) const
{
    const uint32_t upper = m_currentUpperInstruction;
    const uint8_t op = static_cast<uint8_t>(upper & 0x3Fu);
    const uint8_t special = op >= 0x3Cu
                                ? static_cast<uint8_t>((upper & 3u) | ((upper >> 4) & 0x7Cu))
                                : 0xFFu;
    const uint8_t fs = FS(upper);
    const uint8_t ft = FT(upper);

    const auto operand = [this](float value)
    {
        return static_cast<long double>(normalizeOperand(value));
    };
    const auto vs = [&](uint32_t lane)
    {
        return operand(m_state.vf[fs][lane]);
    };
    const auto vt = [&](uint32_t lane)
    {
        return operand(m_state.vf[ft][lane]);
    };
    const auto acc = [&](uint32_t lane)
    {
        return operand(m_state.acc[lane]);
    };

    const long double q = operand(m_state.q);
    const long double i = operand(m_state.i);

    if (op < 0x3Cu)
    {
        if (op <= 0x03u)
            result = vs(component) + vt(op & 3u);
        else if (op <= 0x07u)
            result = vs(component) - vt(op & 3u);
        else if (op <= 0x0Bu)
            result = acc(component) + vs(component) * vt(op & 3u);
        else if (op <= 0x0Fu)
            result = acc(component) - vs(component) * vt(op & 3u);
        else if (op >= 0x18u && op <= 0x1Bu)
            result = vs(component) * vt(op & 3u);
        else
        {
            switch (op)
            {
            case 0x1Cu:
                result = vs(component) * q;
                break;
            case 0x1Eu:
                result = vs(component) * i;
                break;
            case 0x20u:
                result = vs(component) + q;
                break;
            case 0x21u:
                result = acc(component) + vs(component) * q;
                break;
            case 0x22u:
                result = vs(component) + i;
                break;
            case 0x23u:
                result = acc(component) + vs(component) * i;
                break;
            case 0x24u:
                result = vs(component) - q;
                break;
            case 0x25u:
                result = acc(component) - vs(component) * q;
                break;
            case 0x26u:
                result = vs(component) - i;
                break;
            case 0x27u:
                result = acc(component) - vs(component) * i;
                break;
            case 0x28u:
                result = vs(component) + vt(component);
                break;
            case 0x29u:
                result = acc(component) + vs(component) * vt(component);
                break;
            case 0x2Au:
                result = vs(component) * vt(component);
                break;
            case 0x2Cu:
                result = vs(component) - vt(component);
                break;
            case 0x2Du:
                result = acc(component) - vs(component) * vt(component);
                break;
            case 0x2Eu:
            {
                static constexpr uint8_t left[4] = {1u, 2u, 0u, 3u};
                static constexpr uint8_t right[4] = {2u, 0u, 1u, 3u};
                result = component == 3u
                             ? 0.0L
                             : acc(component) - vs(left[component]) * vt(right[component]);
                break;
            }
            default:
                return false;
            }
        }
        return true;
    }

    if (special <= 0x03u)
        result = vs(component) + vt(special & 3u);
    else if (special <= 0x07u)
        result = vs(component) - vt(special & 3u);
    else if (special <= 0x0Bu)
        result = acc(component) + vs(component) * vt(special & 3u);
    else if (special <= 0x0Fu)
        result = acc(component) - vs(component) * vt(special & 3u);
    else if (special >= 0x18u && special <= 0x1Bu)
        result = vs(component) * vt(special & 3u);
    else
    {
        switch (special)
        {
        case 0x1Cu:
            result = vs(component) * q;
            break;
        case 0x1Eu:
            result = vs(component) * i;
            break;
        case 0x20u:
            result = vs(component) + q;
            break;
        case 0x21u:
            result = acc(component) + vs(component) * q;
            break;
        case 0x22u:
            result = vs(component) + i;
            break;
        case 0x23u:
            result = acc(component) + vs(component) * i;
            break;
        case 0x24u:
            result = vs(component) - q;
            break;
        case 0x25u:
            result = acc(component) - vs(component) * q;
            break;
        case 0x26u:
            result = vs(component) - i;
            break;
        case 0x27u:
            result = acc(component) - vs(component) * i;
            break;
        case 0x28u:
            result = vs(component) + vt(component);
            break;
        case 0x29u:
            result = acc(component) + vs(component) * vt(component);
            break;
        case 0x2Au:
            result = vs(component) * vt(component);
            break;
        case 0x2Cu:
            result = vs(component) - vt(component);
            break;
        case 0x2Du:
            result = acc(component) - vs(component) * vt(component);
            break;
        case 0x2Eu:
        {
            static constexpr uint8_t left[4] = {1u, 2u, 0u, 3u};
            static constexpr uint8_t right[4] = {2u, 0u, 1u, 3u};
            result = component == 3u
                         ? 0.0L
                         : vs(left[component]) * vt(right[component]);
            break;
        }
        default:
            return false;
        }
    }
    return true;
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

    return flags;
}

uint32_t VU1Interpreter::calculateFmacProductSticky(uint8_t dest) const
{
    uint32_t extraSticky = 0u;
    const uint32_t upper = m_currentUpperInstruction;
    const uint8_t op = static_cast<uint8_t>(upper & 0x3Fu);
    const uint8_t special = op >= 0x3Cu ? static_cast<uint8_t>((upper & 3u) | ((upper >> 4) & 0x7Cu)) : 0xFFu;
    const bool productSum =
        (op >= 0x08u && op <= 0x0Fu) ||
        op == 0x21u || op == 0x23u || op == 0x25u || op == 0x27u ||
        op == 0x29u || op == 0x2Du || op == 0x2Eu ||
        (special >= 0x08u && special <= 0x0Fu) ||
        special == 0x21u || special == 0x23u || special == 0x25u ||
        special == 0x27u || special == 0x29u || special == 0x2Du;
    if (!productSum)
        return 0u;

    const uint8_t fs = FS(upper);
    const uint8_t ft = FT(upper);
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((dest & laneForComponent(component)) == 0u)
            continue;
        static constexpr uint8_t crossLeft[4] = {1u, 2u, 0u, 3u};
        static constexpr uint8_t crossRight[4] = {2u, 0u, 1u, 3u};
        const uint8_t leftComponent = op == 0x2Eu ? crossLeft[component] : static_cast<uint8_t>(component);
        const float left = normalizeOperand(m_state.vf[fs][leftComponent]);
        float right = 0.0f;
        if ((op >= 0x08u && op <= 0x0Fu) || (special >= 0x08u && special <= 0x0Fu))
        {
            right = normalizeOperand(m_state.vf[ft][(op >= 0x08u && op <= 0x0Fu ? op : special) & 3u]);
        }
        else if (op == 0x21u || op == 0x25u || special == 0x21u || special == 0x25u)
        {
            right = normalizeOperand(m_state.q);
        }
        else if (op == 0x23u || op == 0x27u || special == 0x23u || special == 0x27u)
        {
            right = normalizeOperand(m_state.i);
        }
        else if (op == 0x2Eu)
        {
            right = normalizeOperand(m_state.vf[ft][crossRight[component]]);
        }
        else
        {
            right = normalizeOperand(m_state.vf[ft][component]);
        }

        float product = left * right;
        const long double exactProduct = static_cast<long double>(left) * static_cast<long double>(right);
        const uint8_t productFlags = normalizeFmacExactResult(product, exactProduct);
        // Product-sum instructions report Z/S/U/O from the add/subtract result
        // as current flags, while every product condition accumulates into the
        // corresponding sticky flag.
        extraSticky |= productFlags & 0xFu;
    }
    return extraSticky;
}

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

    FlagPipelineEntry *entry = nullptr;
    for (FlagPipelineEntry &candidate : m_flagPipeline)
    {
        if (!candidate.valid)
        {
            entry = &candidate;
            break;
        }
    }
    if (!entry)
    {
        reportReservedInstruction(true, 0xFFFFFFFFu);
        return;
    }

    *entry = {};
    entry->valid = true;
    entry->issueCycle = m_cycle;
    entry->readyCycle = m_cycle + kFmacLatency;
    entry->mac = mac;
    entry->status = status;
    entry->extraSticky = extraSticky;
    entry->writesMac = true;
    entry->writesStatus = true;
}

void VU1Interpreter::applyFmacDest(float *dst, float *result, uint8_t dest)
{
    uint8_t laneFlags[4]{};
    normalizeFmacResult(result, dest, laneFlags);
    updateFmacFlags(laneFlags, dest, calculateFmacProductSticky(dest));
    applyDest(dst, result, dest);
}

void VU1Interpreter::applyFmacDestAcc(float *result, uint8_t dest)
{
    uint8_t laneFlags[4]{};
    normalizeFmacResult(result, dest, laneFlags);
    updateFmacFlags(laneFlags, dest, calculateFmacProductSticky(dest));
    applyDestAcc(result, dest);
}

void VU1Interpreter::queueFsset(uint16_t immediate)
{
    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (entry.valid && entry.issueCycle == m_cycle)
            entry.writesStatus = false;
    }

    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (!entry.valid)
        {
            entry = {};
            entry.valid = true;
            entry.issueCycle = m_cycle;
            entry.readyCycle = m_cycle + kFmacLatency;
            entry.status = static_cast<uint32_t>(immediate) & 0xFC0u;
            entry.writesSticky = true;
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFFEu);
}

void VU1Interpreter::queueClip(uint32_t clip)
{
    m_workingClip = ((m_workingClip << 6) | (clip & 0x3Fu)) & 0xFFFFFFu;
    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (!entry.valid)
        {
            entry = {};
            entry.valid = true;
            entry.issueCycle = m_cycle;
            entry.readyCycle = m_cycle + kFmacLatency;
            entry.clip = m_workingClip;
            entry.writesClip = true;
            return;
        }
    }
    reportReservedInstruction(true, 0xFFFFFFFDu);
}

void VU1Interpreter::queueFcset(uint32_t clip)
{
    m_workingClip = clip & 0xFFFFFFu;
    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (entry.valid && entry.issueCycle == m_cycle)
            entry.writesClip = false;
    }
    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (!entry.valid)
        {
            entry = {};
            entry.valid = true;
            entry.issueCycle = m_cycle;
            entry.readyCycle = m_cycle + kFmacLatency;
            entry.clip = m_workingClip;
            entry.writesClip = true;
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFFAu);
}

void VU1Interpreter::queueQ(float value, uint32_t latency, uint32_t statusDi)
{
    uint32_t ignoredFlags = 0u;
    value = normalizeResult(value, ignoredFlags);
    m_fdiv.valid = true;
    m_fdiv.readyCycle = m_cycle + latency;
    m_fdiv.value = value;
    m_fdiv.statusDi = statusDi & 0x30u;
}

void VU1Interpreter::queueP(float value, uint32_t latency)
{
    uint32_t ignoredFlags = 0u;
    value = normalizeResult(value, ignoredFlags);
    for (ScalarPipelineEntry &entry : m_efu)
    {
        if (!entry.valid)
        {
            entry.valid = true;
            entry.readyCycle = m_cycle + latency;
            entry.value = value;
            // EFU throughput is one cycle shorter than result visibility.
            m_efuResourceReady = m_cycle + (latency > 0u ? latency - 1u : 0u);
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFF9u);
}

void VU1Interpreter::queueStore(uint32_t address, const uint32_t words[4], uint8_t laneMask)
{
    for (PendingStore &store : m_storePipeline)
    {
        if (!store.valid)
        {
            store.valid = true;
            store.readyCycle = m_cycle + 1u;
            store.address = address;
            store.laneMask = laneMask;
            std::copy(words, words + 4, store.words.begin());
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFFCu);
}

void VU1Interpreter::queueVfWrite(uint8_t reg, uint8_t laneMask,
                                  const float value[4], uint32_t latency)
{
    if (reg == 0u || laneMask == 0u)
        return;
    for (PendingVfWrite &write : m_vfWritePipeline)
    {
        if (!write.valid)
        {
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
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFF7u);
}

void VU1Interpreter::queueViWrite(uint8_t reg, int32_t value, uint32_t latency)
{
    if (reg == 0u)
        return;
    for (PendingViWrite &write : m_viWritePipeline)
    {
        if (!write.valid)
        {
            write = {};
            write.valid = true;
            write.readyCycle = m_cycle + latency;
            write.sequence = ++m_nextWriteSequence;
            write.reg = reg;
            write.value = value;
            m_viLatestWrite[reg] = write.sequence;
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFF6u);
}

void VU1Interpreter::queueAccWrite(uint8_t laneMask, const float value[4], uint32_t latency)
{
    if (laneMask == 0u)
        return;
    for (PendingAccWrite &write : m_accWritePipeline)
    {
        if (!write.valid)
        {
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
            return;
        }
    }
    reportReservedInstruction(true, 0xFFFFFFF5u);
}

void VU1Interpreter::commitReadyPipelines()
{
    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (!entry.valid || entry.readyCycle > m_cycle)
            continue;

        if (entry.writesMac)
            m_state.mac = entry.mac;
        if (entry.writesStatus)
        {
            const uint32_t current = entry.status & 0xFu;
            m_state.status = (m_state.status & 0xFF0u) | current | ((current | entry.extraSticky) << 6);
        }
        if (entry.writesSticky)
        {
            m_state.status = (m_state.status & 0x03Fu) | (entry.status & 0xFC0u);
        }
        if (entry.writesClip)
            m_state.clip = entry.clip;
        entry = {};
    }

    if (m_fdiv.valid && m_fdiv.readyCycle <= m_cycle)
    {
        m_state.q = m_fdiv.value;
        const uint32_t currentDi = m_fdiv.statusDi & 0x30u;
        m_state.status = (m_state.status & 0xFCFu) | currentDi | (currentDi << 6);
        m_fdiv = {};
    }

    for (ScalarPipelineEntry &entry : m_efu)
    {
        if (entry.valid && entry.readyCycle <= m_cycle)
        {
            m_state.p = entry.value;
            entry = {};
        }
    }

    for (PendingStore &store : m_storePipeline)
    {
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
    }

    for (PendingVfWrite &write : m_vfWritePipeline)
    {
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
    }

    for (PendingViWrite &write : m_viWritePipeline)
    {
        if (!write.valid || write.readyCycle > m_cycle)
            continue;
        if (m_viLatestWrite[write.reg] == write.sequence)
            m_state.vi[write.reg] = static_cast<int16_t>(write.value);
        write = {};
    }

    for (PendingAccWrite &write : m_accWritePipeline)
    {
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
    }
}

void VU1Interpreter::progressXgkick()
{
    if (!m_xgkick.active || !m_activeVuData || m_activeVuDataSize == 0u)
        return;

    ++m_xgkick.cycleCredit;
    while (m_xgkick.active && m_xgkick.cycleCredit >= 2u)
    {
        m_xgkick.cycleCredit -= 2u;
        if (m_xgkick.copiedBytes > XgkickPipeline::kBufferSize - 16u)
        {
            reportReservedInstruction(false, 0xFFFFFFFBu);
            m_xgkick.active = false;
            return;
        }

        const uint32_t qwordOffset = m_xgkick.copiedBytes;
        for (uint32_t i = 0; i < 16u; ++i)
        {
            const uint32_t source = (m_xgkick.sourceAddress + m_xgkick.copiedBytes + i) % m_activeVuDataSize;
            m_xgkick.packet[m_xgkick.copiedBytes + i] = m_activeVuData[source];
        }
        m_xgkick.copiedBytes += 16u;

        if (m_xgkick.currentTagEnd == 0u)
        {
            uint64_t tagLo = 0;
            std::memcpy(&tagLo, m_xgkick.packet.data() + qwordOffset, sizeof(tagLo));
            const uint32_t nloop = static_cast<uint32_t>(tagLo & 0x7FFFu);
            const uint32_t format = static_cast<uint32_t>((tagLo >> 58) & 0x3u);
            uint32_t nreg = static_cast<uint32_t>((tagLo >> 60) & 0xFu);
            if (nreg == 0u)
                nreg = 16u;

            uint64_t tagBytes = 16u;
            if (format == 0u)
                tagBytes += static_cast<uint64_t>(nloop) * nreg * 16u;
            else if (format == 1u)
                tagBytes += ((static_cast<uint64_t>(nloop) * nreg + 1u) & ~1ull) * 8u;
            else if (format == 2u || format == 3u) // FLG=3 ("disabled" in the GS manual) behaves exactly like IMAGE: NLOOP qwords of image data.
                tagBytes += static_cast<uint64_t>(nloop) * 16u;
            else
            {
                reportReservedInstruction(false, 0xFFFFFFF8u);
                m_xgkick.active = false;
                return;
            }

            if (tagBytes > XgkickPipeline::kBufferSize - qwordOffset)
            {
                reportReservedInstruction(false, 0xFFFFFFFBu);
                m_xgkick.active = false;
                return;
            }
            m_xgkick.currentTagEnd = qwordOffset + static_cast<uint32_t>(tagBytes);
            m_xgkick.currentTagEop = ((tagLo >> 15) & 1u) != 0u;
            if (m_xgkick.currentTagEop)
                m_xgkick.totalBytes = m_xgkick.currentTagEnd;
        }

        if (m_xgkick.copiedBytes >= m_xgkick.currentTagEnd)
        {
            if (m_xgkick.currentTagEop)
                finishXgkick();
            else
            {
                // The next transferred qword is another GIFtag.
                m_xgkick.currentTagEnd = 0u;
                m_xgkick.currentTagEop = false;
            }
        }
    }
}

void VU1Interpreter::finishXgkick()
{
    if (!m_xgkick.active)
        return;

    if (m_activeMemory)
        m_activeMemory->submitGifPacket(GifPathId::Path1, m_xgkick.packet.data(), m_xgkick.totalBytes);
    else if (m_activeGs)
        m_activeGs->processGIFPacket(m_xgkick.packet.data(), m_xgkick.totalBytes);
    m_xgkick.active = false;
}

void VU1Interpreter::startXgkick(uint32_t qwordAddress)
{
    if (m_unit != Unit::VU1 || !m_activeVuData || m_activeVuDataSize < 16u)
        return;

    const uint32_t sourceAddress = (qwordAddress * 16u) % m_activeVuDataSize;
    m_xgkick = {};
    m_xgkick.active = true;
    m_xgkick.sourceAddress = sourceAddress;
    m_xgkick.cycleCredit = 1u; // XGKICK's issue cycle counts toward PATH1.
    m_xgkick.issueCycle = m_cycle;
}

void VU1Interpreter::advanceOneCycle()
{
    ++m_cycle;
    m_state.cycles = m_cycle;
    // LSU commits become visible at the cycle boundary before PATH1 consumes
    // its next qword from VU memory.
    commitReadyPipelines();
    progressXgkick();
}

void VU1Interpreter::advanceTo(uint64_t targetCycle)
{
    while (m_cycle < targetCycle)
        advanceOneCycle();
}

bool VU1Interpreter::pipelinesPending() const
{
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

void VU1Interpreter::flushPipelines()
{
    while (pipelinesPending())
        advanceOneCycle();
}

uint64_t VU1Interpreter::calculatePairReadyCycle(const DecodedInstructionPair &decoded) const
{
    uint64_t ready = m_cycle;
    const InstructionUsage *usages[2] = {
        &decoded.upperUsage,
        &decoded.lowerUsage};
    for (const InstructionUsage *usage : usages)
    {
        if (!usage)
            continue;
        for (uint32_t index = 0; index < usage->vfReadCount; ++index)
        {
            const VfAccess &access = usage->vfRead[index];
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((access.lanes & laneForComponent(component)) != 0u)
                    ready = std::max(ready, m_vfReady[access.reg][component]);
            }
        }
        for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)
        {
            if ((usage->viRead & (1u << reg)) != 0u)
                ready = std::max(ready, m_viReady[reg]);
        }
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((usage->accRead & laneForComponent(component)) != 0u)
                ready = std::max(ready, m_accReady[component]);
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
    if (lowerWrite.reg != 0u &&
        decoded.suppressedLowerVf != lowerWrite.reg)
    {
        const uint32_t latency = decoded.lowerUsage.vfLatency != 0u
                                     ? decoded.lowerUsage.vfLatency
                                     : decoded.lowerUsage.latency;
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((lowerWrite.lanes & laneForComponent(component)) != 0u)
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

    for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)
    {
        if ((decoded.lowerUsage.viWrite & (1u << reg)) != 0u)
            m_viReady[reg] = m_cycle + (decoded.lowerUsage.viLatency != 0u ? decoded.lowerUsage.viLatency : decoded.lowerUsage.latency);
    }
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((decoded.upperUsage.accWrite & laneForComponent(component)) != 0u)
            m_accReady[component] = m_cycle + kAccForwardLatency;
    }
}

VU1Interpreter::InstructionUsage VU1Interpreter::decodeUpperUsage(uint32_t upper) const
{
    InstructionUsage usage;
    usage.pipeline = PipelineFmac;
    usage.latency = kFmacLatency;

    const uint8_t op = static_cast<uint8_t>(upper & 0x3Fu);
    const uint8_t dest = DEST(upper);
    const uint8_t fs = FS(upper);
    const uint8_t ft = FT(upper);
    const uint8_t fd = FD(upper);

    if (op <= 0x2Fu)
    {
        addVfRead(usage, fs, dest);
        addVfWrite(usage, fd, dest);
        if (op <= 0x1Bu)
            addVfRead(usage, ft, laneForComponent(op & 3u));
        else if (op >= 0x28u)
            addVfRead(usage, ft, op == 0x2Eu ? 0xEu : dest);
        if (op == 0x08u || op == 0x09u || op == 0x0Au || op == 0x0Bu ||
            op == 0x0Cu || op == 0x0Du || op == 0x0Eu || op == 0x0Fu ||
            op == 0x21u || op == 0x23u || op == 0x25u || op == 0x27u ||
            op == 0x29u || op == 0x2Du || op == 0x2Eu)
        {
            usage.accRead = dest;
        }
        return usage;
    }

    if (op >= 0x3Cu)
    {
        const uint8_t special = static_cast<uint8_t>((upper & 3u) | ((upper >> 4) & 0x7Cu));
        const bool writesAcc =
            special <= 0x0Fu ||
            (special >= 0x18u && special <= 0x1Cu) ||
            special == 0x1Eu ||
            (special >= 0x20u && special <= 0x2Au) ||
            (special >= 0x2Cu && special <= 0x2Eu);
        if (writesAcc)
        {
            addVfRead(usage, fs, dest);
            if (special <= 0x1Bu)
                addVfRead(usage, ft, laneForComponent(special & 3u));
            else if ((special >= 0x28u && special <= 0x2Eu))
                addVfRead(usage, ft, special == 0x2Eu ? 0xEu : dest);
            usage.accWrite = dest;
            if ((special >= 0x08u && special <= 0x0Fu) ||
                special == 0x21u || special == 0x23u || special == 0x25u ||
                special == 0x27u || special == 0x29u || special == 0x2Du)
            {
                usage.accRead = dest;
            }
        }
        else if (special >= 0x10u && special <= 0x17u)
        {
            addVfRead(usage, fs, dest);
            addVfWrite(usage, ft, dest);
        }
        else if (special == 0x1Du)
        {
            addVfRead(usage, fs, dest);
            addVfWrite(usage, ft, dest);
        }
        else if (special == 0x1Fu)
        {
            addVfRead(usage, fs, 0xEu);
            addVfRead(usage, ft, 0x1u);
            usage.writesClip = true;
        }
        else if (special != 0x2Fu && special != 0x30u)
        {
            usage.reserved = true;
        }
        return usage;
    }

    usage.reserved = true;
    return usage;
}

VU1Interpreter::InstructionUsage VU1Interpreter::decodeLowerUsage(uint32_t lower) const
{
    InstructionUsage usage;
    if (lower == 0u || lower == 0x8000033Cu)
        return usage;

    const uint8_t opHi = static_cast<uint8_t>((lower >> 25) & 0x7Fu);
    const uint8_t vfT = FT(lower);
    const uint8_t vfS = FS(lower);
    const uint8_t viT = VIT(lower);
    const uint8_t viS = VIS(lower);
    const uint8_t viD = VID(lower);
    const uint8_t dest = DEST(lower);
    auto readVi = [&](uint8_t reg)
    {
        if (reg != 0u)
            usage.viRead |= static_cast<uint16_t>(1u << reg);
    };
    auto writeVi = [&](uint8_t reg)
    {
        if (reg != 0u)
            usage.viWrite |= static_cast<uint16_t>(1u << reg);
    };

    switch (opHi)
    {
    case 0x00:
        usage.pipeline = PipelineLsu;
        usage.latency = 4u;
        readVi(viS);
        addVfWrite(usage, vfT, dest);
        return usage;
    case 0x01:
        usage.pipeline = PipelineLsu;
        usage.latency = 1u;
        readVi(viT);
        addVfRead(usage, vfS, dest);
        return usage;
    case 0x04:
        usage.pipeline = PipelineLsu;
        usage.latency = 4u;
        readVi(viS);
        writeVi(viT);
        return usage;
    case 0x05:
        usage.pipeline = PipelineLsu;
        usage.latency = 1u;
        readVi(viS);
        readVi(viT);
        return usage;
    case 0x08:
    case 0x09:
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        usage.delaysNextBranchRead = true;
        readVi(viS);
        writeVi(viT);
        return usage;
    case 0x10:
    case 0x12:
    case 0x13:
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        usage.readsClip = true;
        writeVi(1u);
        return usage;
    case 0x11:
        usage.pipeline = PipelineFmac;
        usage.latency = kFmacLatency;
        usage.writesClip = true;
        return usage;
    case 0x14:
    case 0x16:
    case 0x17:
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        writeVi(viT);
        return usage;
    case 0x15:
        usage.pipeline = PipelineFmac;
        usage.latency = kFmacLatency;
        return usage;
    case 0x18:
    case 0x1A:
    case 0x1B:
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        readVi(viS);
        writeVi(viT);
        return usage;
    case 0x1C:
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        usage.readsClip = true;
        writeVi(viT);
        return usage;
    case 0x20:
        usage.pipeline = PipelineBranch;
        return usage;
    case 0x21:
        usage.pipeline = PipelineBranch;
        usage.latency = 1u;
        writeVi(viT);
        return usage;
    case 0x24:
        usage.pipeline = PipelineBranch;
        readVi(viS);
        return usage;
    case 0x25:
        usage.pipeline = PipelineBranch;
        usage.latency = 1u;
        readVi(viS);
        writeVi(viT);
        return usage;
    case 0x28:
    case 0x29:
        usage.pipeline = PipelineBranch;
        readVi(viS);
        readVi(viT);
        return usage;
    case 0x2C:
    case 0x2D:
    case 0x2E:
    case 0x2F:
        usage.pipeline = PipelineBranch;
        readVi(viS);
        return usage;
    case 0x40:
        break;
    default:
        usage.reserved = true;
        return usage;
    }

    const uint8_t direct = static_cast<uint8_t>(lower & 0x3Fu);
    if (direct == 0x30u || direct == 0x31u || direct == 0x34u || direct == 0x35u)
    {
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        usage.delaysNextBranchRead = true;
        readVi(viS);
        readVi(viT);
        writeVi(viD);
        return usage;
    }
    if (direct == 0x32u)
    {
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        usage.delaysNextBranchRead = true;
        readVi(viS);
        writeVi(viT);
        return usage;
    }
    if (direct < 0x3Cu)
    {
        usage.reserved = true;
        return usage;
    }

    const uint8_t special = static_cast<uint8_t>((lower & 3u) | ((lower >> 4) & 0x7Cu));
    switch (special)
    {
    case 0x30:
    case 0x31:
        usage.pipeline = PipelineFmac;
        usage.latency = 4u;
        addVfRead(usage, vfS, special == 0x31u ? 0xFu : dest);
        addVfWrite(usage, vfT, dest);
        break;
    case 0x34:
    case 0x36:
        usage.pipeline = PipelineLsu;
        usage.latency = 4u;
        usage.viLatency = 1u;
        usage.delaysNextBranchRead = true;
        readVi(viS);
        writeVi(viS);
        addVfWrite(usage, vfT, dest);
        break;
    case 0x35:
    case 0x37:
        usage.pipeline = PipelineLsu;
        usage.latency = 1u;
        usage.delaysNextBranchRead = true;
        readVi(viT);
        writeVi(viT);
        addVfRead(usage, vfS, dest);
        break;
    case 0x38:
        usage.pipeline = PipelineFdiv;
        usage.latency = 7u;
        addVfRead(usage, vfS, laneForComponent((lower >> 21) & 3u));
        addVfRead(usage, vfT, laneForComponent((lower >> 23) & 3u));
        break;
    case 0x39:
        usage.pipeline = PipelineFdiv;
        usage.latency = 7u;
        addVfRead(usage, vfT, laneForComponent((lower >> 23) & 3u));
        break;
    case 0x3A:
        usage.pipeline = PipelineFdiv;
        usage.latency = 13u;
        addVfRead(usage, vfS, laneForComponent((lower >> 21) & 3u));
        addVfRead(usage, vfT, laneForComponent((lower >> 23) & 3u));
        break;
    case 0x3B:
        usage.pipeline = PipelineFdiv;
        usage.waitQ = true;
        break;
    case 0x3C:
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        usage.delaysNextBranchRead = true;
        addVfRead(usage, vfS, laneForComponent((lower >> 21) & 3u));
        writeVi(viT);
        break;
    case 0x3D:
        usage.pipeline = PipelineFmac;
        usage.latency = 4u;
        readVi(viS);
        addVfWrite(usage, vfT, dest);
        break;
    case 0x3E:
        usage.pipeline = PipelineLsu;
        usage.latency = 4u;
        readVi(viS);
        writeVi(viT);
        break;
    case 0x3F:
        usage.pipeline = PipelineLsu;
        usage.latency = 1u;
        readVi(viS);
        readVi(viT);
        break;
    case 0x40:
    case 0x41:
        usage.pipeline = PipelineFmac;
        usage.latency = 4u;
        addVfWrite(usage, vfT, dest);
        break;
    case 0x42:
    case 0x43:
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        addVfRead(usage, vfS, laneForComponent((lower >> 21) & 3u));
        break;
    case 0x64:
        if (m_unit == Unit::VU0)
        {
            usage.reserved = true;
            break;
        }
        usage.pipeline = PipelineFmac;
        usage.latency = 4u;
        addVfWrite(usage, vfT, dest);
        break;
    case 0x68:
    case 0x69:
        usage.pipeline = PipelineIalu;
        usage.latency = 1u;
        writeVi(viT);
        break;
    case 0x6C:
        if (m_unit == Unit::VU0)
        {
            usage.reserved = true;
            break;
        }
        usage.pipeline = PipelineXgkick;
        usage.latency = 2u;
        readVi(viS);
        break;
    case 0x70:
    case 0x71:
    case 0x72:
    case 0x73:
    case 0x74:
    case 0x75:
    case 0x76:
    case 0x78:
    case 0x79:
    case 0x7A:
    case 0x7C:
    case 0x7D:
    case 0x7E:
        // EFU (PCSX2 LowerOP_T3_xx): ESADD 70, ERSADD 71, ELENG 72, ERLENG 73, EATANxy 74, EATANxz 75, ESUM 76, ESQRT 78,
        // ERSQRT 79, ERCPR 7A, ESIN 7C, EATAN 7D, EEXP 7E (77 is invalid)
        if (m_unit == Unit::VU0)
        {
            usage.reserved = true;
            break;
        }
        usage.pipeline = PipelineEfu;
        switch (special)
        {
        case 0x70:
            usage.latency = 11u;
            break;
        case 0x71:
        case 0x72:
        case 0x79:
            usage.latency = 18u;
            break;
        case 0x73:
            usage.latency = 24u;
            break;
        case 0x74:
        case 0x75:
        case 0x7D:
            usage.latency = 54u;
            break;
        case 0x76:
        case 0x78:
        case 0x7A:
            usage.latency = 12u;
            break;
        case 0x7C:
            usage.latency = 29u;
            break;
        case 0x7E:
            usage.latency = 44u;
            break;
        default:
            break;
        }
        if (special >= 0x70u && special <= 0x73u)
            addVfRead(usage, vfS, 0xEu);
        else if (special == 0x74u)
            addVfRead(usage, vfS, 0xCu);
        else if (special == 0x75u)
            addVfRead(usage, vfS, 0xAu);
        else if (special == 0x76u)
            addVfRead(usage, vfS, 0xFu);
        else
            addVfRead(usage, vfS, laneForComponent((lower >> 21) & 3u));
        break;
    case 0x7B:
        if (m_unit == Unit::VU0)
        {
            usage.reserved = true;
            break;
        }
        usage.pipeline = PipelineEfu;
        usage.waitP = true;
        break;
    default:
        usage.reserved = true;
        break;
    }
    return usage;
}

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

    const uint8_t upperWriteReg = decoded.upperUsage.vfWrite.reg;
    if (upperWriteReg != 0u && (vfReadLanes(decoded.lowerUsage, upperWriteReg) != 0u || decoded.lowerUsage.vfWrite.reg == upperWriteReg))
    {
        decoded.upperVfShadowReg = upperWriteReg;
        if (decoded.lowerUsage.vfWrite.reg == upperWriteReg)
            decoded.suppressedLowerVf = upperWriteReg;
    }
    return decoded;
}

void VU1Interpreter::rebuildDecodedCodeCache(const uint8_t *vuCode, uint32_t codeSize,
                                             const PS2Memory *memory, uint64_t generation)
{
    const uint32_t pairCount = std::min<uint32_t>(codeSize / 8u, kMaxDecodedPairs);
    for (uint32_t i = 0; i < pairCount; ++i)
        m_decodedCodeCache[i] = decodeInstructionPair(vuCode, i * 8u);

    m_cachedVuCode = vuCode;
    m_cachedMemory = memory;
    m_cachedCodeSize = codeSize;
    m_cachedCodeGeneration = generation;
    m_decodedCodeCacheValid = true;
}

VU1Interpreter::DecodedInstructionPair VU1Interpreter::getDecodedInstructionPairForPc(
    const uint8_t *vuCode, uint32_t codeSize, PS2Memory *memory, uint32_t pc)
{
    if ((pc & 7u) != 0u)
        return decodeInstructionPair(vuCode, pc);

    const bool trackedVu1Code = memory != nullptr &&
                                ((m_unit == Unit::VU1 && vuCode == memory->getVU1Code()) ||
                                 (m_unit == Unit::VU0 && vuCode == memory->getVU0Code()));
    if (!trackedVu1Code)
        return decodeInstructionPair(vuCode, pc);

    const uint64_t generation = m_unit == Unit::VU1 ? memory->getVU1CodeGeneration() : memory->getVU0CodeGeneration();
    if (!m_decodedCodeCacheValid ||
        m_cachedVuCode != vuCode ||
        m_cachedMemory != memory ||
        m_cachedCodeSize != codeSize ||
        m_cachedCodeGeneration != generation)
    {
        rebuildDecodedCodeCache(vuCode, codeSize, memory, generation);
    }
    const uint32_t pairIndex = pc / 8u;
    if (pairIndex >= kMaxDecodedPairs)
        return decodeInstructionPair(vuCode, pc);
    return m_decodedCodeCache[pairIndex];
}

void VU1Interpreter::reportReservedInstruction(bool upper, uint32_t instruction)
{
    RUNTIME_ERROR(
        "[VU" << (m_unit == Unit::VU1 ? "1" : "0")
              << " reserved " << (upper ? "upper" : "lower")
              << "] cycle=" << m_cycle
              << " pc=0x" << std::hex << m_state.pc
              << " instruction=0x" << instruction
              << std::dec << '\n');
    m_stopRequested = true;
}

void VU1Interpreter::execute(uint8_t *vuCode, uint32_t codeSize,
                             uint8_t *vuData, uint32_t dataSize,
                             GS &gs, PS2Memory *memory,
                             uint32_t startPC, uint32_t top, uint32_t itop,
                             uint32_t maxCycles)
{
    resetScheduler();
    m_state.pc = startPC & microAddressMask();
    m_state.ebit = false;
    m_state.haltAfterDelaySlot = false;
    m_state.stoppedByD = false;
    m_state.stoppedByT = false;
    m_state.top = top;
    m_state.itop = itop;
    m_state.branchPending = false;
    m_state.branchTarget = 0;
    m_state.branchDelay = 0;
    m_state.vf[0][0] = 0.0f;
    m_state.vf[0][1] = 0.0f;
    m_state.vf[0][2] = 0.0f;
    m_state.vf[0][3] = 1.0f;
    run(vuCode, codeSize, vuData, dataSize, gs, memory, maxCycles);
}

void VU1Interpreter::resume(uint8_t *vuCode, uint32_t codeSize,
                            uint8_t *vuData, uint32_t dataSize,
                            GS &gs, PS2Memory *memory,
                            uint32_t top, uint32_t itop, uint32_t maxCycles)
{
    m_state.top = top;
    m_state.itop = itop;
    m_state.stoppedByD = false;
    m_state.stoppedByT = false;
    run(vuCode, codeSize, vuData, dataSize, gs, memory, maxCycles);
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
    bool programEnded = false;

    // round4 Q7：未来 native 块最小门控钩子。默认 OFF（PS2X_VU1_NATIVE=0），当前无 native 后端，
    // 恒回退下方精确解释器循环；开关默认关闭 + 守卫未通过时不改变任何现有行为。
    if (IsVu1NativeEntryEnabledOnce() && m_unit == Unit::VU1 && !pipelinesPending())
    {
        const ps2x::vu1::Vu1EntryGuardState guardState = BuildVu1EntryGuardState(
            m_xgkick.active,
            m_state.branchPending,
            m_state.ebit,
            m_stopRequested,
            m_state.haltAfterDelaySlot);
        const ps2x::vu1::Vu1SafetyDebugConfig &debugCfg = GetVu1SafetyDebugConfigOnce();
        (void)debugCfg; // 待 native 块落地后绑定 Vu1Mem16KBConcurrencyGuard 与 Vu1QwordUndoLog 回滚闭环
        // 守卫未通过（ShouldDeclineNativeEntry==true）时必须留在精确解释器；当前仓库尚未接入 native
        // 翻译块，即使守卫通过也安全落入下方解释器循环，不启用 UndoLog 开销。
        if (!ps2x::vu1::ShouldDeclineNativeEntry(guardState))
        {
            // 未来接入顺序：concurrencyGuard.TryEnter -> undoLog.BeginRun -> nativeBlock(..., &undoLog)
            // -> bailout/forceFallbackReplay 时 RollbackAndReturnFalse，否则 Commit()，最后 Leave。
        }
    }

    while (m_cycle < budgetEnd && !m_stopRequested)
    {
        commitReadyPipelines();
        if (m_state.pc + 8u > codeSize)
            break;

        const DecodedInstructionPair decoded = getDecodedInstructionPairForPc(vuCode, codeSize, memory, m_state.pc);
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

        uint8_t writtenVi = 0u;
        int32_t oldVi = 0;
        for (uint32_t reg = 1; reg < 16u; ++reg)
        {
            if ((decoded.lowerUsage.viWrite & (1u << reg)) != 0u)
            {
                writtenVi = static_cast<uint8_t>(reg);
                oldVi = m_state.vi[reg];
                break;
            }
        }

        const VfAccess upperWrite = decoded.upperUsage.vfWrite;
        const VfAccess lowerWrite = decoded.lowerUsage.vfWrite;
        const bool hasUpperWrite = upperWrite.reg != 0u;
        const bool hasLowerWrite = lowerWrite.reg != 0u && decoded.suppressedLowerVf != lowerWrite.reg;
        const bool hasDistinctLowerWrite = hasLowerWrite && (!hasUpperWrite || lowerWrite.reg != upperWrite.reg);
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
            std::memcpy(oldVf,
                        m_state.vf[decoded.upperVfShadowReg],
                        sizeof(oldVf));
            execUpper(decoded.upper);
            std::memcpy(upperVf,
                        m_state.vf[decoded.upperVfShadowReg],
                        sizeof(upperVf));
            std::memcpy(m_state.vf[decoded.upperVfShadowReg],
                        oldVf,
                        sizeof(oldVf));
            execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);
            std::memcpy(m_state.vf[decoded.upperVfShadowReg],
                        upperVf,
                        sizeof(upperVf));
        }
        else
        {
            execUpper(decoded.upper);
            // vf0 is constant. Microcode uses it as a discard destination to keep
            // only the MAC flags, so the lower instruction must still read (0,0,0,1).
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
        if (hasDistinctLowerWrite)
        {
            std::memcpy(newLowerVf, m_state.vf[lowerWrite.reg], sizeof(newLowerVf));
            std::memcpy(m_state.vf[lowerWrite.reg], oldLowerVf, sizeof(oldLowerVf));
            const uint32_t latency = decoded.lowerUsage.vfLatency != 0u
                                         ? decoded.lowerUsage.vfLatency
                                         : decoded.lowerUsage.latency;
            queueVfWrite(lowerWrite.reg, lowerWrite.lanes, newLowerVf, latency);
        }
        if (decoded.upperUsage.accWrite != 0u)
        {
            std::memcpy(newAcc, m_state.acc, sizeof(newAcc));
            std::memcpy(m_state.acc, oldAcc, sizeof(oldAcc));
            // ACC is forwarded to the next upper instruction. Its arithmetic
            // flags still use the normal four-cycle FMAC timeline.
            queueAccWrite(decoded.upperUsage.accWrite, newAcc,
                          kAccForwardLatency);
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

----- END FILE -----


----- FILE: dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp -----
// round8 项1：VU1 headless 位级快照对照脚手架（不接入新快路径）。
// round9-1：真实 FMAC ADD/MUL/MADD 逐 lane 断言 + 确定性哈希（已过）。
// round9b-1：按 01_experience/round9_optimization_directions.md 第 1 项 V1–V12 清单增量补齐。
//
// 口径（重要）：
//  - 每条夹具跑两份全新解释器（同输入），先比 SnapshotHash 一致（确定性 oracle），再核对可推导字段。
//  - 仅对能从 ps2_vu1_upper/lower.cpp 实现直接推导的结果写死期望值；sticky/红旗位级、CLIP 24-bit
//    历史、EFU/P 写回、XGKICK 状态、碰撞保留侧等解释器口径尚未与 ISA 逐项核对的字段，本轮只记录
//    实际值/哈希作为基线，标注「待 agx 确认」，不强行造 PASS。
//  - 不建窗口/音频；GS 为桩，不触发取画/提交路径。
#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <array>
#include <vector>
#include <cmath>
#include <functional>

namespace
{
int g_failures = 0;

void Check(bool cond, const char *name)
{
    std::printf("[vu-headless] %-46s %s\n", name, cond ? "OK" : "FAIL");
    if (!cond) ++g_failures;
}

uint64_t SnapshotHash(const VU1State &s)
{
    std::vector<uint8_t> buf;
    buf.reserve(sizeof(s.vf) + sizeof(s.vi) + sizeof(s.acc) + 96u);
    auto Push = [&buf](const void *p, size_t n)
    {
        const auto *b = static_cast<const uint8_t *>(p);
        buf.insert(buf.end(), b, b + n);
    };
    Push(s.vf, sizeof(s.vf));
    Push(s.vi, sizeof(s.vi));
    Push(s.acc, sizeof(s.acc));
    Push(&s.q, sizeof(s.q));
    Push(&s.p, sizeof(s.p));
    Push(&s.i, sizeof(s.i));
    Push(&s.r, sizeof(s.r));
    Push(&s.pc, sizeof(s.pc));
    Push(&s.mac, sizeof(s.mac));
    Push(&s.clip, sizeof(s.clip));
    Push(&s.status, sizeof(s.status));
    Push(&s.cycles, sizeof(s.cycles));
    Push(&s.ebit, sizeof(s.ebit));
    Push(&s.haltAfterDelaySlot, sizeof(s.haltAfterDelaySlot));
    Push(&s.dBitEnabled, sizeof(s.dBitEnabled));
    Push(&s.tBitEnabled, sizeof(s.tBitEnabled));
    Push(&s.stoppedByD, sizeof(s.stoppedByD));
    Push(&s.stoppedByT, sizeof(s.stoppedByT));
    Push(&s.top, sizeof(s.top));
    Push(&s.itop, sizeof(s.itop));
    Push(&s.branchPending, sizeof(s.branchPending));
    Push(&s.branchTarget, sizeof(s.branchTarget));
    Push(&s.branchDelay, sizeof(s.branchDelay));

    uint64_t h = 14695981039346656037ull;
    for (uint8_t b : buf)
    {
        h ^= b;
        h *= 1099511628211ull;
    }
    return h;
}

constexpr uint32_t kCodeBytes = 16u * 1024u;
constexpr uint32_t kDataBytes = 16u * 1024u;
constexpr uint32_t kPairs = 16u;

// 上位 FMAC 操作码（对照 ps2_vu1_upper.cpp）。
constexpr uint8_t kOpAdd = 0x28u;   // vd = vs + vt
constexpr uint8_t kOpMul = 0x2Au;   // vd = vs * vt
constexpr uint8_t kOpMadd = 0x29u;  // vd = acc + vs * vt
constexpr uint8_t kOpMulq = 0x1Cu;  // vd = vs * q
constexpr uint8_t kOpMuli = 0x1Eu;  // vd = vs * i
constexpr uint8_t kOpAddq = 0x20u;  // vd = vs + q
constexpr uint8_t kOpAddi = 0x22u;  // vd = vs + i

// 上位 special 组选择子（ITOF0/FTOI0/CLIP 等）。
constexpr uint8_t kSpItof0 = 0x10u;
constexpr uint8_t kSpFtoi0 = 0x14u;
constexpr uint8_t kSpClip = 0x1Fu;

// 下位操作码（对照 ps2_vu1_lower.cpp）。
constexpr uint8_t kLoB = 0x20u;     // 无条件分支
constexpr uint8_t kLoIbeq = 0x28u;
constexpr uint8_t kLoIbne = 0x29u;
constexpr uint8_t kLoXgkick = 0x6Cu;
constexpr uint8_t kLoErsqrt = 0x79u;
constexpr uint8_t kLoErcpr = 0x7Au;
constexpr uint8_t kLoEexp = 0x7Eu;

// 上位常规字：dest 21-24 / ft 16-20 / fs 11-15 / fd 6-10 / op 0-5。
uint32_t UpperWord(uint8_t dest, uint8_t ft, uint8_t fs, uint8_t fd, uint8_t op)
{
    return (static_cast<uint32_t>(dest) << 21) | (static_cast<uint32_t>(ft) << 16) |
           (static_cast<uint32_t>(fs) << 11) | (static_cast<uint32_t>(fd) << 6) | op;
}

// 上位 special 字：选择子 = (instr&3) | ((instr>>4)&0x7C)；opcode 位 0-5 = 0x3C 才进 special 组分派。
uint32_t UpperSpecial(uint8_t specialOp, uint8_t fs, uint8_t ft, uint8_t dest)
{
    return (static_cast<uint32_t>(dest) << 21) | (static_cast<uint32_t>(ft) << 16) |
           (static_cast<uint32_t>(fs) << 11) | 0x3Cu |
           ((static_cast<uint32_t>(specialOp >> 2)) << 6) | (specialOp & 3u);
}

// 下位 special 字：outer opHi=0x40 进 Lower1 分派，内部 funct2 选择子与上位同布局。
uint32_t LowerSpecial(uint8_t funct, uint8_t ft, uint8_t fs, uint8_t fd, int16_t imm)
{
    return (static_cast<uint32_t>(0x40u) << 25) | (static_cast<uint32_t>(ft) << 16) |
           (static_cast<uint32_t>(fs) << 11) |
           ((static_cast<uint32_t>(funct >> 2)) << 6) | (funct & 3u) |
           (static_cast<uint32_t>(imm & 0x7FF));
}

// 下位字：opHi 25-31 / ft 16-20 / fs 11-15 / fd 6-10 / imm11 0-10。
uint32_t LowerWord(uint8_t opHi, uint8_t ft, uint8_t fs, uint8_t fd, int16_t imm)
{
    return (static_cast<uint32_t>(opHi) << 25) | (static_cast<uint32_t>(ft) << 16) |
           (static_cast<uint32_t>(fs) << 11) | (static_cast<uint32_t>(fd) << 6) |
           (static_cast<uint32_t>(imm & 0x7FF));
}

bool LanesEqual(const float a[4], const float b[4])
{
    for (int c = 0; c < 4; ++c)
    {
        if (a[c] != b[c]) return false;
    }
    return true;
}

struct Fixture
{
    const char *tag;
    std::array<uint32_t, kPairs> upper{};
    std::array<uint32_t, kPairs> lower{};
    // 种子：在 execute 前写 vf/vi/acc/q/p/i。
    std::function<void(VU1State &)> seed;
};

VU1State RunFixture(GS &gs, const Fixture &fx)
{
    std::array<uint8_t, kCodeBytes> code{};
    std::array<uint8_t, kDataBytes> data{};
    for (uint32_t i = 0; i < kPairs; ++i)
    {
        std::memcpy(code.data() + i * 8u, &fx.lower[i], 4);
        std::memcpy(code.data() + i * 8u + 4, &fx.upper[i], 4);
    }
    VU1Interpreter vu(VU1Interpreter::Unit::VU1);
    vu.reset();
    if (fx.seed) fx.seed(vu.state());
    vu.execute(code.data(), static_cast<uint32_t>(code.size()),
               data.data(), static_cast<uint32_t>(data.size()),
               gs, nullptr, 0u, 0u, 0u, 65536u);
    return vu.state();
}

// 全零微码缓冲基线（保留原断言）。
VU1State RunZeroProgram(GS &gs)
{
    std::array<uint8_t, kCodeBytes> code{};
    std::array<uint8_t, kDataBytes> data{};
    VU1Interpreter vu(VU1Interpreter::Unit::VU1);
    vu.execute(code.data(), static_cast<uint32_t>(code.size()),
               data.data(), static_cast<uint32_t>(data.size()),
               gs, nullptr, 0u, 0u, 0u, 65536u);
    return vu.state();
}

// 通用确定性 + 边界约束检查。
void CheckCommon(const Fixture &fx, const VU1State &s1, const VU1State &s2)
{
    Check(SnapshotHash(s1) == SnapshotHash(s2), "deterministic snapshot hash");
    Check(s1.cycles <= 65536u, "cycles bounded");
    Check(s1.pc < kCodeBytes, "pc stays inside code memory");
    const float vf0[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    Check(LanesEqual(s1.vf[0], vf0), "VF0 constant channels preserved");
}

} // namespace

int main()
{
    std::printf("[vu-headless] main entered (headless, no window/audio)\n");
    GS gs;

    // ---- 基线：全零程序（保留原 4 断言口径）----
    const VU1State a = RunZeroProgram(gs);
    const VU1State b = RunZeroProgram(gs);
    const uint64_t ha = SnapshotHash(a);
    const uint64_t hb = SnapshotHash(b);
    Check(ha == hb, "zero-program deterministic hash");
    std::printf("[vu-headless] zero snapshot hash=0x%016llx cycles=%llu pc=0x%08x\n",
                static_cast<unsigned long long>(ha),
                static_cast<unsigned long long>(a.cycles), a.pc);
    Check(a.cycles <= 65536u, "zero cycles bounded");
    Check(a.pc < kCodeBytes, "zero pc inside code");
    Check(a.q == 1.0f, "VU Q reset to 1.0");

    // ============ V1 FMAC 累加（MADD 三轮）============
    {
        Fixture fx;
        fx.tag = "V01_FMAC_accumulate";
        for (uint32_t i = 0; i < kPairs; ++i)
        {
            fx.upper[i] = UpperWord(0xFu, 2u, 1u, 3u, kOpMadd);
            fx.lower[i] = 0x8000033Cu; // NOP
        }
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 2.0f + c; s.vf[2][c] = 3.0f + c; }
            for (int c = 0; c < 4; ++c) s.acc[c] = 0.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // 源可推导：vs*vt 每轮 (6,12,20,30)；acc 链是否三轮累加取决于解释器 MADD 写 ACC 口径，
        // 此处记录实际 vf3/acc 作为 oracle 基线；acc 三轮累加期望值待 agx 确认。
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) acc=(%g,%g,%g,%g) mac=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    s1.acc[0], s1.acc[1], s1.acc[2], s1.acc[3], s1.mac,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V2 sticky 位保持（MADD 后干净 MUL）============
    {
        Fixture fx;
        fx.tag = "V02_StickyKeep";
        fx.upper[0] = UpperWord(0xFu, 2u, 1u, 3u, kOpMadd);
        fx.upper[1] = UpperWord(0xFu, 2u, 1u, 4u, kOpMul);
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 1.0f; s.vf[2][c] = 1.0f; }
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // sticky/红旗位级口径待 agx 确认：本轮只记录 mac/status 实际值与确定性。
        std::printf("[vu-headless] %s mac=0x%08x status=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.mac, s1.status,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V3 CLIP 24-bit 移位历史 ============
    {
        Fixture fx;
        fx.tag = "V03_CLIP_history";
        fx.upper[0] = UpperSpecial(kSpClip, 1u, 2u, 0xFu);
        fx.seed = [](VU1State &s)
        {
            // vf1 取超大正值，使 clip 平面判定置位；vf2 提供 limit 通道（第 4 分量）。
            for (int c = 0; c < 4; ++c) s.vf[1][c] = 1.0e20f;
            s.vf[2][3] = 0.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s clip=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.clip,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V4 延迟槽内有效指令 ============
    {
        Fixture fx;
        fx.tag = "V04_DelaySlot";
        fx.lower[0] = LowerWord(kLoB, 0u, 0u, 0u, 2); // 跳 +2 指令（越过延迟槽）
        fx.upper[1] = UpperWord(0xFu, 2u, 1u, 4u, kOpAdd); // 延迟槽 ADD vf4
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 1.0f; s.vf[2][c] = 2.0f; }
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // 延迟槽指令必须先执行：vf4 应为 vf1+vf2=(3,3,3,3)；分支挂起状态由解释器状态机记录。
        const float expect[4] = {3.0f, 3.0f, 3.0f, 3.0f};
        Check(LanesEqual(s1.vf[4], expect), "delay-slot ADD vf4 lanes match");
        std::printf("[vu-headless] %s vf4=(%g,%g,%g,%g) branchPending=%d target=0x%x delay=%u hash=0x%016llx\n",
                    fx.tag, s1.vf[4][0], s1.vf[4][1], s1.vf[4][2], s1.vf[4][3],
                    (int)s1.branchPending, s1.branchTarget, s1.branchDelay,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V5 上下校同 VF 碰撞 suppress ============
    {
        Fixture fx;
        fx.tag = "V05_RawCollision";
        fx.upper[0] = UpperWord(0xFu, 2u, 1u, 3u, kOpMul); // 上写 vf3
        // 下位 MFIR(funct2=0x3D)：viS=vi1 移入 vfT=vf3，构造同 VF 竞争。
        fx.lower[0] = LowerSpecial(0x3Du, 3u, 1u, 0u, 0);
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 2.0f; s.vf[2][c] = 3.0f; }
            s.vi[1] = 5;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // 碰撞保留侧由解释器上下校口径决定；本轮记录实际 vf3 与确定性，suppress 计数见 vu1_guards。
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V6 VI 条件分支回绕 / 越界保护 ============
    {
        Fixture fx;
        fx.tag = "V06_VIBranchWrap";
        // IBNE vi0,vi1：不相等则跳远距 imm，目标按 microAddressMask 回绕；断言 pc 不越界。
        fx.lower[0] = LowerWord(kLoIbne, 1u, 0u, 0u, 0x3FF);
        fx.seed = [](VU1State &s) { s.vi[0] = 1; s.vi[1] = 2; };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s pc=0x%x branchPending=%d target=0x%x cycles=%llu hash=0x%016llx\n",
                    fx.tag, s1.pc, (int)s1.branchPending, s1.branchTarget,
                    static_cast<unsigned long long>(s1.cycles),
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V7 Q/P/I 标量链路 ============
    {
        Fixture fx;
        fx.tag = "V07_QPI_scalar";
        fx.upper[0] = UpperWord(0xFu, 0u, 1u, 3u, kOpMulq); // vf3 = vf1 * q
        fx.upper[1] = UpperWord(0xFu, 0u, 1u, 4u, kOpAddi); // vf4 = vf1 + i
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) s.vf[1][c] = 7.0f;
            s.q = 1.0f; s.i = 0.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // 复位 q=1、i=0：MULq 结果=vs，ADDi 结果=vs，标量不污染 vf。
        const float expect[4] = {7.0f, 7.0f, 7.0f, 7.0f};
        Check(LanesEqual(s1.vf[3], expect), "MULq vf3 = vf1*q");
        Check(LanesEqual(s1.vf[4], expect), "ADDi vf4 = vf1+i");
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) vf4=(%g,%g,%g,%g) q=%g i=%g p=%g hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    s1.vf[4][0], s1.vf[4][1], s1.vf[4][2], s1.vf[4][3],
                    s1.q, s1.i, s1.p,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V8 浮点↔整数转换（ITOF0/FTOI0）============
    {
        Fixture fx;
        fx.tag = "V08_FtoiItof";
        fx.upper[0] = UpperSpecial(kSpItof0, 1u, 2u, 0xFu); // vf2 = (float)int32(vf1)
        fx.upper[1] = UpperSpecial(kSpFtoi0, 2u, 3u, 0xFu); // vf3 = int(vf2) 位
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) s.vf[1][c] = 10.0f + c;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s vf2=(%g,%g,%g,%g) vf3 raw=(%g,%g,%g,%g) hash=0x%016llx\n",
                    fx.tag, s1.vf[2][0], s1.vf[2][1], s1.vf[2][2], s1.vf[2][3],
                    s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V9 EFU 超越函数（ERSQRT/ERCPR/EEXP）============
    {
        Fixture fx;
        fx.tag = "V09_EFU";
        fx.lower[0] = LowerSpecial(kLoErsqrt, 0u, 1u, 0u, 0);
        fx.lower[1] = LowerSpecial(kLoErcpr, 0u, 1u, 0u, 0);
        fx.lower[2] = LowerSpecial(kLoEexp, 0u, 1u, 0u, 0);
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) s.vf[1][c] = 4.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // EFU 结果写 P 队列；精度/排队延迟口径待 agx 确认，记录实际 p 与确定性。
        std::printf("[vu-headless] %s p=%g status=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.p, s1.status,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V10 XGKICK 边界（桩 GS 不实际提交）============
    {
        Fixture fx;
        fx.tag = "V10_XGKICK";
        fx.lower[0] = LowerSpecial(kLoXgkick, 0u, 1u, 0u, 0);
        fx.seed = [](VU1State &s) { s.vi[1] = 0; };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s cycles=%llu hash=0x%016llx\n",
                    fx.tag, static_cast<unsigned long long>(s1.cycles),
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V11 边界浮点（0 / 负 / 非规格化）============
    {
        Fixture fx;
        fx.tag = "V11_BoundaryFloat";
        fx.upper[0] = UpperWord(0xFu, 2u, 1u, 3u, kOpMul);
        fx.upper[1] = UpperWord(0xFu, 2u, 1u, 4u, kOpAdd);
        fx.seed = [](VU1State &s)
        {
            const float denorm = std::ldexp(1.0f, -126);
            s.vf[1][0] = 0.0f; s.vf[1][1] = -2.0f; s.vf[1][2] = denorm; s.vf[1][3] = 3.0f;
            s.vf[2][0] = 5.0f; s.vf[2][1] = 1.0f; s.vf[2][2] = 2.0f; s.vf[2][3] = 0.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) vf4=(%g,%g,%g,%g) mac=0x%08x status=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    s1.vf[4][0], s1.vf[4][1], s1.vf[4][2], s1.vf[4][3],
                    s1.mac, s1.status,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V12 裁剪叠加（dest 掩码 + 未写 lane 保持）============
    {
        Fixture fx;
        fx.tag = "V12_ClipOverlay";
        // 只写 X/Y 通道（dest=0xC：X=0x8,Y=0x4），Z/W 保持种子；前置 ADD 结果 + CLIP 判定。
        fx.upper[0] = UpperWord(0xCu, 2u, 1u, 3u, kOpAdd);
        fx.upper[1] = UpperSpecial(kSpClip, 1u, 2u, 0xFu);
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 1.0f; s.vf[2][c] = 1.0f; }
            s.vf[3][2] = 9.0f; s.vf[3][3] = 9.0f; // 未写 lane 种子，应保持
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        Check(s1.vf[3][2] == 9.0f, "unwritten Z lane preserved");
        Check(s1.vf[3][3] == 9.0f, "unwritten W lane preserved");
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) clip=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    s1.clip,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    const bool pass = g_failures == 0;
    std::printf("[vu-headless] STATUS: %s (failures=%d)\n", pass ? "PASS" : "FAIL", g_failures);
    return pass ? 0 : 3;
}

----- END FILE -----


----- FILE: dx11_work/03_impl/smoke/vu1_guards_selfcheck.cpp -----
// round3 D1 VU1 安全守卫谓词自检（不进运行时构建）。
// 直接验证 ps2_vu1_safety_guards.h 中的纯函数：入口守卫、结构拒绝枚举、
// 同 VF 上下位写掩码、lane 推测满足条件、UndoLog 记录/逆序回滚。
// 说明：当前 VU1 core 仍是精确解释器，尚无 native 编译路径；守卫谓词先以
// 独立用例固化，待接入 native entry 时复用。
#include "runtime/gs/gs_types.h"
#include "ps2_vu1_safety_guards.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <array>

namespace
{
int g_failures = 0;

void Check(bool cond, const char *name)
{
    std::printf("[vu1] %-42s %s\n", name, cond ? "OK" : "FAIL");
    if (!cond) ++g_failures;
}
} // namespace

int main()
{
    std::printf("[vu1] main entered\n");
    // 1) 入口守卫：任一活跃条件必须拒绝 native entry。
    ps2x::vu1::Vu1EntryGuardState idle{};
    Check(!ps2x::vu1::ShouldDeclineNativeEntry(idle), "idle entry accepted");

    ps2x::vu1::Vu1EntryGuardState xg{};
    xg.xgkickActive = true;
    Check(ps2x::vu1::ShouldDeclineNativeEntry(xg), "xgkick active declines");

    ps2x::vu1::Vu1EntryGuardState br{};
    br.branchPending = true;
    Check(ps2x::vu1::ShouldDeclineNativeEntry(br), "branch pending declines");

    ps2x::vu1::Vu1EntryGuardState eb{};
    eb.ebit = true;
    Check(ps2x::vu1::ShouldDeclineNativeEntry(eb), "ebit declines");

    // 2) 结构拒绝枚举。
    ps2x::vu1::Vu1PairFlags normal{};
    Check(ps2x::vu1::ValidateVu1PairStructure(normal, 0u, 2u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::Supported,
          "normal pair supported");

    ps2x::vu1::Vu1PairFlags branchEarly{};
    branchEarly.isBranch = true;
    Check(ps2x::vu1::ValidateVu1PairStructure(branchEarly, 0u, 4u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::BranchNotPenultimatePair,
          "branch not penultimate rejected");

    Check(ps2x::vu1::ValidateVu1PairStructure(branchEarly, 1u, 2u, true) ==
              ps2x::vu1::Vu1TranslateRejectReason::BranchInDelaySlot,
          "branch in delay slot rejected");

    ps2x::vu1::Vu1PairFlags branchEbit{};
    branchEbit.isBranch = true;
    branchEbit.hasEBit = true;
    Check(ps2x::vu1::ValidateVu1PairStructure(branchEbit, 0u, 2u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::BranchWithEdtBit,
          "branch with E-bit rejected");

    ps2x::vu1::Vu1PairFlags clipFcset{};
    clipFcset.writesClip = true;
    clipFcset.writesFcset = true;
    Check(ps2x::vu1::ValidateVu1PairStructure(clipFcset, 0u, 2u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::ClipAndFcsetSamePair,
          "CLIP+FCSET same pair rejected");

    ps2x::vu1::Vu1PairFlags rwHazard{};
    rwHazard.hasRwHazard = true;
    Check(ps2x::vu1::ValidateVu1PairStructure(rwHazard, 0u, 2u, false) ==
              ps2x::vu1::Vu1TranslateRejectReason::UpperLowerReadWriteHazard,
          "upper/lower RW hazard rejected");

    // 3) 同 VF 上下位写掩码：相同 VF 时下位写被上位覆盖的 lane 抑制。
    const uint8_t maskSame = ps2x::vu1::ComputeLowerVfWriteMaskAfterUpper(5u, 0b1111u, 5u, 0b1111u);
    Check(maskSame == 0u, "same VF lower mask suppressed to 0");
    const uint8_t maskDiff = ps2x::vu1::ComputeLowerVfWriteMaskAfterUpper(4u, 0b1010u, 5u, 0b1100u);
    Check(maskDiff == 0b1100u, "different VF lower mask kept");
    const uint8_t maskVf00 = ps2x::vu1::ComputeLowerVfWriteMaskAfterUpper(5u, 0xFu, 0u, 0xFu);
    Check(maskVf00 == 0u, "VF00 never writable");

    // 4) lane 推测：req 必须全部在 known 内。
    Check(ps2x::vu1::AreSpeculatedLanesSatisfied(0b1010u, 0b1111u), "speculated lanes satisfied");
    Check(!ps2x::vu1::AreSpeculatedLanesSatisfied(0b1100u, 0b0011u), "unsatisfied lanes detected");

    // 5) UndoLog：记录两份 qword，改坏后逆序回滚应恢复原始字节。
    // 注意：UndoLog 索引的是 16KB(1024 qword) VU1 数据内存，mem 必须按此尺寸分配，
    // 否则 RecordBeforeWrite/Rollback 的 qwordIndex*16 寻址会越界栈内存。
    std::array<uint8_t, ps2x::vu1::kVu1DataMemBytes> mem{};
    for (uint32_t i = 0u; i < ps2x::vu1::kVu1DataMemBytes; ++i) mem[i] = static_cast<uint8_t>(i & 0xFFu);
    ps2x::vu1::Vu1QwordUndoLog log;
    log.BeginRun(2u);
    const uint32_t qA = 10u, qB = 20u;
    const size_t offA = static_cast<size_t>(qA) * 16u;
    const size_t offB = static_cast<size_t>(qB) * 16u;
    const uint8_t origA = mem[offA], origB = mem[offB];
    log.RecordBeforeWrite(mem.data(), qA);
    log.RecordBeforeWrite(mem.data(), qB);
    mem[offA] = 0x7Fu; mem[offA + 1] = 0x7Fu; mem[offB] = 0x7Fu;
    const bool rolled = log.RollbackAndReturnFalse(mem.data());
    Check(!rolled && mem[offA] == origA && mem[offB] == origB, "undo log rollback restores bytes");

    const bool pass = g_failures == 0;
    std::printf("[vu1] STATUS: %s (failures=%d)\n", pass ? "PASS" : "FAIL", g_failures);
    return pass ? 0 : 3;
}

----- END FILE -----


----- FILE: dx11_work/03_impl/smoke/compile_vu_headless.bat -----
@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

set ROOT=C:\Users\nb\Desktop\ps2recomp
set INC=%ROOT%\ps2xRuntime\include
set RT_LIB=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release\ps2_runtime.lib
set RAYLIB_LIB=%ROOT%\dx11_work\baseline_build\_deps\raylib-build\raylib\Release\raylib.lib
set FFMPEG_BIN=%ROOT%\dx11_work\baseline_build\ThirdParty\ffmpeg-prefix\src\ffmpeg_external\bin
set SMOKE=%ROOT%\dx11_work\03_impl\smoke

set MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207
set SDK_LIB=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.22621.0
set SDK_INC=C:\Program Files (x86)\Windows Kits\10\Include\10.0.22621.0
set INCLUDE=%MSVC%\include;%SDK_INC%\um;%SDK_INC%\ucrt;%SDK_INC%\shared
set LIB=%MSVC%\lib\x64;%MSVC%\lib\onecore\x64;%SDK_LIB%\um\x64;%SDK_LIB%\ucrt\x64

cl /nologo /std:c++20 /EHsc /MD /utf-8 /I "%INC%" ^
   /Fe:"%SMOKE%\vu_headless_selfcheck.exe" ^
   /Fo:"%SMOKE%\vu_headless_selfcheck.obj" ^
   "%SMOKE%\vu_headless_selfcheck.cpp" ^
   "%RT_LIB%" "%RAYLIB_LIB%" ^
   "%FFMPEG_BIN%\swscale.lib" "%FFMPEG_BIN%\avcodec.lib" "%FFMPEG_BIN%\avutil.lib" "%FFMPEG_BIN%\avformat.lib" "%FFMPEG_BIN%\swresample.lib" ^
   d3d11.lib dxgi.lib dxguid.lib d3dcompiler.lib ^
   "%SDK_LIB%\um\x64\OpenGL32.Lib" "%SDK_LIB%\um\x64\User32.Lib" "%SDK_LIB%\um\x64\Gdi32.Lib"
endlocal

----- END FILE -----


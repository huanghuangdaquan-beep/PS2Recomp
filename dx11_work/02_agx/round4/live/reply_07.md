生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 分析ps2xRuntime的C++20源码实现方案
模型输出:
## 总裁决摘要

| 头文件 | 裁决 | 原因与落点 | 默认状态 / 回退开关 |
| :--- | :--- | :--- | :--- |
| `ps2_vu1_safety_guards.h` | **仅接入口守卫判定与配置一次解析，其余预留** | 当前 `VU1Interpreter` 为纯精确解释器，无 native 块；解释器天然满足结构校验与回退基线，不启用 `Vu1QwordUndoLog`。仅在 `VU1Interpreter::run` 入口接入 `ShouldDeclineNativeEntry` + `pipelinesPending()` 的门控钩子。 | 默认 OFF；`PS2X_VU1_NATIVE=0`、`PS2X_VU1_FORCE_FALLBACK_REPLAY=0`、`PS2X_VU1_UNDO_CHECK=0` |
| `gs_cpu_dirty_present.h` | **接最小闭环（同步路径标脏 + 脏行带解码）** | 仅在 `!m_async` 同步路径启用脏行复用（避免跨 `m_gsThread` 竞态）；补齐 `SubmitNow`/`ClearFramebufferNow`/`UploadImageNow`/`PerformLocalToLocalTransfer`/`WriteVramUnlocked` 全写口标脏与 `ResetUnlocked` 失效；修复 `gs_cpu_backend.h` 中 `struct`/`class` 前向声明不一致（MSVC C4099/符号修饰风险）。 | 默认 OFF；`PS2X_CPU_DIRTY_PRESENT=0` |
| `gs_cpu_opt_helpers.h` | **接初始化期一次探针 + 安全线性跨度 AVX2 + 可选 2C4T 线程上限** | `InitializeNow` 一次解析 `LoadCpuOptConfigFromEnvOnce()`（验证 `OSXSAVE + AVX + XCR0[2:1] + CPUID.7(0).EBX.bit5`）；`FillCt32Span32` 仅用于线性 host RGBA 缓冲及整页同色清屏（严禁直写 swizzled CT32 水平跨度）；`ResolveRasterParticipantsCount` 仅在显式开启开关时生效。 | 默认 OFF；`PS2X_CPU_AVX2=0`、`PS2X_CPU_FAST_QUEUE=0`、`PS2X_GS_RASTER_THREADS=0`、`PS2X_CPU_UMA_THREAD_CAP=0` |
| `ps2_vif1_path2_guard.h` | **暂不接线，头落树预留** | `ps2_vif1_interpreter.cpp` 已内联实现 R15 语义（IMAGE 欠账仅在 `DIRECT/DIRECTHL` 兑现，旧顶块吞字由 `PS2X_VIF1_LEGACY_PENDING_IMAGE=1` 隔离），且无异步 VIF1 worker，`FLUSHE/FLUSH/FLUSHA` 保持 no-op 即是精确同步语义。 | 现状内联生效；旧行为开关 `PS2X_VIF1_LEGACY_PENDING_IMAGE=1` |
| `ps2_runtime_arbiter_guard.h` | **暂不接线，头落树预留** | 当前无异步 VIF1/VU1 并发生产者线程，`submitGifPacket` 全在单线程按序提交，接入只徒增热路径原子/锁开销；待引入异步 worker 时与 `ps2_vif1_path2_guard.h` 同批接入。 | N/A（未接入） |

## 1) VU1 守卫接入 `ps2_vu1_core.cpp` 裁决与补丁

### 1.1 `Vu1EntryGuardState` 各字段置位/清位落点对照
无需在 `VU1Interpreter` 中维护一份冗余的 `Vu1EntryGuardState` 副本（防状态漂移），直接在 `run()` 入口从现有权威状态实时采样：

| 守卫字段 | 对应仓库权威状态 | 置位落点 | 清位落点 |
| :--- | :--- | :--- | :--- |
| `xgkickActive` | `m_xgkick.active` | `startXgkick()` | `resetScheduler()`、`finishXgkick()`、`progressXgkick()`（异常停机分支） |
| `branchPending` | `m_state.branchPending` | `execLower()`（分支指令） | `reset()`、`execute()`、`run()`（延迟槽归零跳转时） |
| `ebit` | `m_state.ebit` | `run()`（`decoded.eBit` 分支） | `reset()`、`execute()`、`run()`（`if (programEnded)` 块） |
| `stopRequested` | `m_stopRequested` | `reportReservedInstruction()` | `resetScheduler()`（`reset()`/`execute()` 调用；`resume()` 不清，保持错误停机） |
| `haltAfterDelaySlot` | `m_state.haltAfterDelaySlot` | `run()`（`haltBranch` 分支） | `reset()`、`execute()`、`run()`（`if (programEnded)` 块） |

**补充硬前置条件**：`queueStore()` 仅入队 `m_storePipeline`、`commitReadyPipelines()` 在周期边界提交全部延迟流水线。未来 native 入口判定时，除 `ShouldDeclineNativeEntry(st) == false` 外，还必须要求 `!pipelinesPending()`，否则未提交的 VF/VI/ACC/Store/FDIV/EFU 写会被 native 块漏读。

### 1.2 其余守卫组件在纯解释器现状下的去留
- **纯解释器天然保证，不接**：
  - `ValidateVu1PairStructure`（R2-52）：解释器天然逐对支持任意位置分支、延迟槽分支、分支带 E/D/T、`CLIP+FCSET` 同对（`queueFcset` 清同周期 `writesClip`）及 upper/lower 读写冒险（`upperVfShadowReg`）。仅留给未来 native 翻译器编译期拒收。
  - `AreSpeculatedLanesSatisfied`（R2-58）：解释器不做 lane 推测，预留给未来 native 调度器。
  - `ComputeLowerVfWriteMaskAfterUpper`（R2-59）：当前解释器在 `decodeInstructionPair()` 中采用 `suppressedLowerVf = upperWriteReg`（整寄存器抑制，而非按 4-bit lane 掩码抑制）。按“未验证路径不得改变现状行为”原则，现状解释器不强行替换，留作未来 native 翻译器精确 lane 合并口径。
- **UndoLog 回滚闭环（`Vu1QwordUndoLog` + `Vu1Mem16KBConcurrencyGuard`）**：
  - **当前纯解释器路径完全不启用 UndoLog**：解释器本身是精确参考基线，不存在回滚重放需求；在 `commitReadyPipelines()` 的 `PendingStore` 热路径上记录 UndoLog 只会徒增 `memcpy` 和 bitset 开销。
  - **将来 native 块写 16KB VU1 内存时的最小接入点**：在 `run()` 进入 native 块前顺序执行：`!pipelinesPending() && !ShouldDeclineNativeEntry(st)` -> `concurrencyGuard.TryEnter(cfg.checkSingleWriter)` -> `undoLog.BeginRun()` -> native 块每次写 `vuData + (qw & 1023) * 16` **前**调用 `undoLog.RecordBeforeWrite(vuData, qw)` -> 成功且 `!cfg.forceFallbackReplay` 时 `undoLog.Commit()`，否则 `undoLog.RollbackAndReturnFalse(vuData)` 并无缝落回 `while (m_cycle < budgetEnd)` 解释循环 -> `concurrencyGuard.Leave(cfg.checkSingleWriter)`。

### 1.3 最小接线补丁（仅修改 `ps2_vu1_core.cpp`，不改 `ps2_vu1.h` 签名）

新增配置项：
- 环境变量 `PS2X_VU1_NATIVE`：默认 `0`（OFF），总开关，控制是否允许进入未来 native 入口判定；
- 复用头内 `PS2X_VU1_FORCE_FALLBACK_REPLAY`（默认 `0`）与 `PS2X_VU1_UNDO_CHECK`（默认 `0`），在初始化期通过 `static const` 一次解析，零热路径 `getenv`。

=== FILE: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
```cpp
// === 补丁落点 1：匿名命名空间（第 21 行 laneForComponent 下方插入） ===
namespace
{
    constexpr uint8_t laneForComponent(uint32_t component)
    {
        return static_cast<uint8_t>(1u << (3u - component));
    }

    // 一次解析 VU1 native 总开关（默认 OFF，禁止热路径调用 getenv）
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

    // 一次解析 VU1 安全调试开关（PS2X_VU1_FORCE_FALLBACK_REPLAY / PS2X_VU1_UNDO_CHECK，默认均 OFF）
    const ps2x::vu1::Vu1SafetyDebugConfig &GetVu1SafetyDebugConfigOnce() noexcept
    {
        static const ps2x::vu1::Vu1SafetyDebugConfig cfg =
            ps2x::vu1::LoadVu1SafetyDebugConfigFromEnvOnce();
        return cfg;
    }

    // 从 VU1Interpreter 权威状态实时采样 E.12 入口守卫，不维护冗余副本以防状态漂移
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

// === 补丁落点 2：VU1Interpreter::run 函数顶部（替换原 run 函数开头至 while 循环前） ===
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

    // 未来 native 块最小门控钩子：默认 OFF（PS2X_VU1_NATIVE=0），当前无 native 后端时恒回退精确解释器。
    // 只有当 native 开关开启、所有延迟流水线排空且 E.12 守卫全部为 false 时，才允许进入 native 路径。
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

        if (!ps2x::vu1::ShouldDeclineNativeEntry(guardState))
        {
            // 当前仓库尚未接入 native 翻译块，安全落入下方精确解释器循环，不改变现状任何行为。
            // 未来接入顺序：
            // 1. concurrencyGuard.TryEnter(debugCfg.checkSingleWriter)
            // 2. undoLog.BeginRun(); nativeBlock(..., &undoLog) // 每次写 16KB VU1 mem 前 RecordBeforeWrite
            // 3. 若 bailout 或 debugCfg.forceFallbackReplay -> undoLog.RollbackAndReturnFalse(vuData)
            // 4. 否则 undoLog.Commit()，最后 concurrencyGuard.Leave(debugCfg.checkSingleWriter)
        }
    }

    while (m_cycle < budgetEnd && !m_stopRequested)
    {
        // 原有精确解释器循环体完全保持不变（不引入 UndoLog 开销）
        commitReadyPipelines();
        if (m_state.pc + 8u > codeSize)
            break;
        // ...（此处衔接原文件第 733 行至函数末尾，原样保留）
```

## 2) CPU 后端接脏 Present 缓存 + AVX2 探针裁决与补丁

### 2.1 关键工程约束与排雷点
1. **前向声明修复**：`gs_cpu_backend.h` 原第 20 行写为 `struct GSCpuDirtyPresentCache;`，而 `gs_cpu_dirty_present.h` 定义为 `class GSCpuDirtyPresentCache`。在 MSVC（Windows）下会触发 C4099 且可能引发名称修饰不一致，需改为 `class GSCpuDirtyPresentCache;`。
2. **FBP 单位对齐**：`GSCpuDirtyPresentCache::MarkFrameRowsDirty` 内部执行 `basePage = (fbpBlocks >> 5u) & 511u`，要求入参以 **block（64 words / 256B）** 为单位。PS2 的 `FRAME.FBP` 与 `DISPFB.FBP` 以 **page（32 blocks）** 为单位，传入时必须 `<< 5u`；而 `BITBLTBUF.DBP` 与 `ReadVram`/`WriteVram` 的 `base` 已是 block 单位，直接传入。
3. **异步模式线程安全**：`m_async == true` 时，`SubmitNow` 在 `m_gsThread` 运行而 `Present` 在前端线程读 `m_capturedVram`。为防止竞态，`PresentFromLocalMemory` 仅在 `!m_async` 时走 `m_dirtyPresent` 脏行缓存，`m_async` 路径保守回退全帧解码。
4. **AVX2 `FillCt32Span32` 安全边界**：PS2 `PSMCT32` VRAM 是 8×8 block / 8×2 column swizzled 布局，**严禁**对一般水平像素跨度直接用线性 `_mm256_storeu_si256` 写 VRAM。`FillCt32Span32` 仅可安全用于：
   - `PresentFromLocalMemory` 的线性 host RGBA 缓冲（如 `bgcolor` 背景填充）；
   - `ClearFramebufferNow` 在全通道掩码（`fbmsk == 0`）且整页连续清屏时（所有 32-bit word 写入同一 `rgba` 值，swizzle 双射不影响结果）。
   - CPU 探针通过 `LoadCpuOptConfigFromEnvOnce()` 在 `InitializeNow` 解析一次：要求同时满足编译期 `PS2X_COMPILED_WITH_AVX2`、`PS2X_CPU_AVX2=1` 以及 `ProbeCpuAvx2Support()`（`CPUID.0 >= 7`、`OSXSAVE`、`AVX`、`XCR0[2:1] == 0b11`、`CPUID.7(0).EBX bit 5`）。i3-4170 之外的 AVX1-only 或无 YMM 保存 OS 自动回退标量循环。
5. **2C4T 光栅参与者口径（`ResolveRasterParticipantsCount`）**：仅当 `PS2X_GS_RASTER_THREADS > 0` 或显式开启 `PS2X_CPU_UMA_THREAD_CAP=1`（默认 OFF）时启用 `ResolveRasterParticipantsCount`（在 i3-4170 4 逻辑核上收敛为 2 参与者，即调用线程 + 1 个 `RasterWorkers` 线程，避免与 EE/VIF1/音频争抢 20.8GB/s UMA 带宽）；未开启时完全保持现有 `PS2X_GS_THREADS` / `m_rasterParticipants` 旧口径。

### 2.2 头文件补丁（`gs_cpu_backend.h`）

新增配置项与成员（保持私有头不泄漏到 public header）：
- `m_cpuFastQueue`（`bool`，默认 `false`，来自 `PS2X_CPU_FAST_QUEUE`）
- `m_cpuAvx2`（`bool`，默认 `false`，来自 `PS2X_CPU_AVX2` 且通过 `ProbeCpuAvx2Support()`）
- `m_cpuOptRasterParticipants`（`uint32_t`，默认 `0u`，来自 `PS2X_GS_RASTER_THREADS`）
- `m_cpuUmaThreadCap`（`bool`，默认 `false`，来自 `PS2X_CPU_UMA_THREAD_CAP`）

=== FILE: ps2xRuntime/include/runtime/gs/gs_cpu_backend.h ===
```cpp
// === 补丁落点 1：第 20 行前向声明替换（修复 MSVC struct/class 不一致） ===
namespace ps2x { namespace gs { namespace cpu { class GSCpuDirtyPresentCache; } } }

// === 补丁落点 2：类尾部成员变量（替换原第 344-348 行） ===
    // round3 C1：脏行簿记缓存（PS2X_CPU_DIRTY_PRESENT=1 开启，默认 OFF，仅同步路径复用）。
    std::unique_ptr<ps2x::gs::cpu::GSCpuDirtyPresentCache> m_dirtyPresent;
    // round3 C2：运行期 CPUID.7(0).EBX.bit5 + OSXSAVE/AVX/XCR0 探针结果（PS2X_CPU_AVX2=1 且探针通过才为 true，默认 OFF）。
    bool m_cpuAvx2 = false;
    // round3 C2：快速 512-page bitset 队列开关（PS2X_CPU_FAST_QUEUE=1，默认 OFF）。
    bool m_cpuFastQueue = false;
    // round3 C2：可选光栅线程覆盖值（PS2X_GS_RASTER_THREADS=<N>，0 表示未覆盖，默认 0）。
    uint32_t m_cpuOptRasterParticipants = 0u;
    // round3 C2：UMA 2C4T 线程上限策略开关（PS2X_CPU_UMA_THREAD_CAP=1 开启 ResolveRasterParticipantsCount，默认 OFF）。
    bool m_cpuUmaThreadCap = false;
```

### 2.3 实现文件最小接线补丁（`gs_cpu_backend.cpp`）

=== FILE: ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp ===
```cpp
// === 补丁落点 1：文件顶部 include 区新增 ===
#include "gs_cpu_dirty_present.h"
#include "gs_cpu_opt_helpers.h"

namespace
{
    // 将 FRAME/DISPFB 的 page 基址统一转换为 GSCpuDirtyPresentCache 约定的 block 基址（1 page = 32 blocks）
    inline uint32_t FramePageToBlocks(uint32_t fbpPages) noexcept
    {
        return fbpPages << 5u;
    }

    // 计算图元批次在 framebuffer 坐标系下受 scissor 约束的保守脏行范围 [outY0, outY1]
    bool ComputeBatchDirtyRowRange(const GSPrimitiveBatch &batch,
                                   uint32_t &outY0,
                                   uint32_t &outY1) noexcept
    {
        const uint32_t scay0 = static_cast<uint32_t>(batch.state.scissor.scay0);
        const uint32_t scay1 = static_cast<uint32_t>(batch.state.scissor.scay1);
        if (scay0 > scay1)
            return false;

        // 若批内无顶点列表可直接裁剪，或为全屏图元，保守使用 scissor 垂直范围
        if (batch.vertices.empty())
        {
            outY0 = scay0;
            outY1 = scay1;
            return true;
        }

        int32_t minY = static_cast<int32_t>(scay1);
        int32_t maxY = static_cast<int32_t>(scay0);
        const int32_t ofy = static_cast<int32_t>(batch.state.xyoffset.ofy);
        for (const auto &v : batch.vertices)
        {
            // XYZ 坐标为 12.4 定点数，减去 XYOFFSET 后右移 4 位得到整数像素行
            const int32_t py = (static_cast<int32_t>(v.y) - ofy) >> 4;
            if (py < minY)
                minY = py;
            if (py > maxY)
                maxY = py;
        }

        const int32_t clampedY0 = std::max<int32_t>(minY, static_cast<int32_t>(scay0));
        const int32_t clampedY1 = std::min<int32_t>(maxY, static_cast<int32_t>(scay1));
        if (clampedY0 > clampedY1)
            return false;

        outY0 = static_cast<uint32_t>(clampedY0);
        outY1 = static_cast<uint32_t>(clampedY1);
        return true;
    }
} // namespace

// === 补丁落点 2：GSCpuBackend::InitializeNow（在 m_vram/m_vramSize 赋值后、ResetUnlocked 前插入） ===
void GSCpuBackend::InitializeNow(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_vram = vram;
    m_vramSize = vramSize;

    // 一次解析所有 CPU 优化开关与运行期 AVX2 探针（避免热路径 getenv 与重复 CPUID）
    const ps2x::gs::cpu::GSCpuOptConfig optCfg = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
    m_cpuFastQueue = optCfg.enableFastPageBitsetQueue;
    m_cpuAvx2 = optCfg.enableAvx2SpanFill; // 仅当编译期开 AVX2 + PS2X_CPU_AVX2=1 + CPUID/XCR0 通过时为 true
    m_cpuOptRasterParticipants = optCfg.envRasterParticipants;
    m_cpuUmaThreadCap = ps2x::gs::cpu::ParseCpuOptBoolEnvOnce("PS2X_CPU_UMA_THREAD_CAP", false);

    // 初始化脏行 Present 缓存（PS2X_CPU_DIRTY_PRESENT 默认 OFF）
    if (!m_dirtyPresent)
        m_dirtyPresent = std::make_unique<ps2x::gs::cpu::GSCpuDirtyPresentCache>();
    m_dirtyPresent->ConfigureFromEnv();

    ResetUnlocked();
}

// === 补丁落点 3：GSCpuBackend::ResetUnlocked（函数末尾插入） ===
    // 复位时清空所有脏行槽位，防止旧帧像素跨 Reset 泄漏
    if (m_dirtyPresent)
        m_dirtyPresent->InvalidateAll();

// === 补丁落点 4：GSCpuBackend::RasterParticipants（完整替换函数体） ===
uint32_t GSCpuBackend::RasterParticipants() const
{
    // 新路径（opt-in）：仅当用户设置了 PS2X_GS_RASTER_THREADS 或显式开启 PS2X_CPU_UMA_THREAD_CAP=1 时，
    // 才走 2C4T/UMA 友好的 ResolveRasterParticipantsCount（i3-4170 上默认 2 参与者，避免挤占 EE/VIF1）。
    if (m_cpuOptRasterParticipants > 0u || m_cpuUmaThreadCap)
    {
        const uint32_t req = (m_rasterParticipants > 0u) ? m_rasterParticipants : m_cpuOptRasterParticipants;
        return ps2x::gs::cpu::ResolveRasterParticipantsCount(req);
    }

    // 旧路径默认行为：完全保持现有 m_rasterParticipants / PS2X_GS_THREADS / (hw - 2) 口径不变
    if (m_rasterParticipants > 0u)
        return m_rasterParticipants;

    static const uint32_t legacyDefault = []() -> uint32_t
    {
        if (const char *env = std::getenv("PS2X_GS_THREADS"); env && env[0] != '\0')
        {
            const unsigned long parsed = std::strtoul(env, nullptr, 10);
            if (parsed >= 1ul)
                return static_cast<uint32_t>(std::min<unsigned long>(parsed, 16ul));
        }
        const uint32_t hw = std::thread::hardware_concurrency();
        return hw > 2u ? (hw - 2u) : 1u;
    }();
    return legacyDefault;
}

// === 补丁落点 5：全写口标脏（分别插入对应函数内，m_dirtyPresent->IsEnabled() 为 false 时 O(1) 返回） ===

// 5a. SubmitNow 末尾（提交图元后标脏对应 framebuffer 行带）
    if (m_dirtyPresent && m_dirtyPresent->IsEnabled())
    {
        uint32_t y0 = 0u;
        uint32_t y1 = 0u;
        if (ComputeBatchDirtyRowRange(batch, y0, y1))
        {
            m_dirtyPresent->MarkFrameRowsDirty(
                FramePageToBlocks(static_cast<uint32_t>(batch.state.frame.fbp)),
                static_cast<uint32_t>(batch.state.frame.fbw),
                static_cast<uint8_t>(batch.state.frame.psm),
                y0,
                y1);
        }
    }

// 5b. ClearFramebufferNow（清屏完成返回 true 前；同时展示全通道整页 CT32 的安全 AVX2 落点）
    // 说明：仅当 PSMCT32、fbmsk == 0 且清屏覆盖整块连续 page 区域时，由于所有 32-bit word 值相同，
    // swizzle 映射为双射，可直接对连续 VRAM 页调用 FillCt32Span32（非整页或有掩码仍走原逐像素写）。
    if (context.frame.psm == GS_PSM_CT32 && context.frame.fbmsk == 0u &&
        m_vram != nullptr && m_cpuAvx2)
    {
        const uint32_t fbwPages = std::max<uint32_t>(1u, static_cast<uint32_t>(context.frame.fbw));
        const uint32_t clearW = static_cast<uint32_t>(context.scissor.scax1) + 1u;
        const uint32_t clearH = static_cast<uint32_t>(context.scissor.scay1) + 1u;
        const bool isFullAlignedPages =
            context.scissor.scax0 == 0u && context.scissor.scay0 == 0u &&
            clearW == fbwPages * 64u && (clearH % 32u) == 0u;
        if (isFullAlignedPages)
        {
            const uint32_t startByte = static_cast<uint32_t>(context.frame.fbp) * 8192u;
            const uint32_t totalBytes = fbwPages * (clearH / 32u) * 8192u;
            if (startByte < m_vramSize && totalBytes <= m_vramSize - startByte)
            {
                ps2x::gs::cpu::FillCt32Span32(
                    reinterpret_cast<uint32_t *>(m_vram + startByte),
                    totalBytes / 4u,
                    rgba,
                    m_cpuAvx2);
            }
        }
    }
    if (m_dirtyPresent && m_dirtyPresent->IsEnabled())
    {
        const uint32_t y0 = static_cast<uint32_t>(context.scissor.scay0);
        const uint32_t y1 = static_cast<uint32_t>(context.scissor.scay1);
        if (y0 <= y1)
        {
            m_dirtyPresent->MarkFrameRowsDirty(
                FramePageToBlocks(static_cast<uint32_t>(context.frame.fbp)),
                static_cast<uint32_t>(context.frame.fbw),
                static_cast<uint8_t>(context.frame.psm),
                y0,
                y1);
        }
    }

// 5c. UploadImageNow（Host->Local 传输写 VRAM 后）与 PerformLocalToLocalTransfer（Local->Local 写后）
    if (m_dirtyPresent && m_dirtyPresent->IsEnabled() && m_transfer.rrh > 0u)
    {
        // BITBLTBUF.DBP 本身以 block 为单位，直接传入 MarkFrameRowsDirty
        const uint32_t y0 = static_cast<uint32_t>(m_transfer.dsay);
        const uint32_t y1 = y0 + static_cast<uint32_t>(m_transfer.rrh) - 1u;
        m_dirtyPresent->MarkFrameRowsDirty(
            static_cast<uint32_t>(m_transfer.dbp),
            static_cast<uint32_t>(m_transfer.dbw),
            static_cast<uint8_t>(m_transfer.dpsm),
            y0,
            y1);
    }

// 5d. WriteVramUnlocked（单像素写 VRAM 后）
    if (m_dirtyPresent && m_dirtyPresent->IsEnabled())
    {
        m_dirtyPresent->MarkSinglePixelDirty(psm, base, bw, x, y);
    }

// === 补丁落点 6：PresentFromLocalMemory（脏行解码与线性背景 AVX2 填充闭环） ===
// 插入位置：PresentFromLocalMemory 内，解析完 request 的主显示缓冲 (frame, width, height, dbx, dby, smode2, bgcolor, pmode) 后，
// 在调用原有 CopyFrameToHostRgba 之前插入；命中脏行缓存时直接返回，未命中或关闭时无缝走原全帧路径。
    if (!m_async && m_dirtyPresent && m_dirtyPresent->IsEnabled() &&
        m_vram != nullptr && width > 0u && height > 0u)
    {
        ps2x::gs::cpu::GSCpuPresentCacheKey key{};
        key.fbp = FramePageToBlocks(static_cast<uint32_t>(frame.fbp));
        key.fbw = static_cast<uint32_t>(frame.fbw);
        key.psm = static_cast<uint8_t>(frame.psm);
        key.alphaNormalize = preserveAlpha ? 0u : 1u;
        key.dualCrt = isDualCrt ? 1u : 0u;
        key.interlaceMode = static_cast<uint8_t>(request.smode2 & 0x3ull);
        key.dbx = sourceOriginX;
        key.dby = sourceOriginY;
        key.width = width;
        key.height = height;
        key.hostWidth = width;
        key.hostHeight = height;
        key.bgcolor = request.bgcolor;
        key.pmode = request.pmode;

        ps2x::gs::cpu::GSDirtyScanlineMask rowsToDecode{};
        auto *slot = m_dirtyPresent->BeginPresentSlot(key, rowsToDecode);
        if (slot != nullptr)
        {
            // 仅解码脏行；未脏行直接复用 slot->rgba 中缓存的上一帧解码结果
            const uint32_t strideBytes = width * 4u;
            const uint32_t baseBlocks = key.fbp;
            const uint32_t fbwUnits = std::max<uint32_t>(1u, key.fbw);
            const uint32_t psm = key.psm;

            for (uint32_t y = 0u; y < height; ++y)
            {
                if (!rowsToDecode.TestRow(y))
                    continue;

                uint32_t *dstRow = reinterpret_cast<uint32_t *>(slot->rgba.data() + static_cast<size_t>(y) * strideBytes);
                if (!hasDisplayBuffer)
                {
                    // 线性 host RGBA 缓冲：安全走 AVX2/标量 FillCt32Span32 填充背景色
                    ps2x::gs::cpu::FillCt32Span32(dstRow, width, bgRgba32, m_cpuAvx2);
                    continue;
                }

                const uint32_t srcY = sourceOriginY + y;
                for (uint32_t x = 0u; x < width; ++x)
                {
                    uint32_t rgba = ReadVramUnlocked(psm, baseBlocks, fbwUnits, sourceOriginX + x, srcY);
                    if (!preserveAlpha)
                        rgba |= 0xFF000000u;
                    dstRow[x] = rgba;
                }
            }

            PresentationFrame outFrame{};
            outFrame.width = width;
            outFrame.height = height;
            outFrame.pixels = slot->rgba; // 保持 slot 持久化，返回帧拷贝给前端（与原接口语义完全一致）
            return outFrame;
        }
    }
    // 开关关闭、隔行场模式（interlaceMode==1）或异步模式均直接落回原 CopyFrameToHostRgba 全帧路径
```

## 3) VIF1 `ProcessVif1DirectPayloadSafe` / FLUSH 分流与两枚守卫头裁决

### 3.1 现状核查与裁决
1. **`ProcessVif1DirectPayloadSafe`**：**不接线，现状解释循环内联处理即可，守卫头预留。**
   - 仓库 `ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp` 已完整内联 R15 语义：
     -
WebChannel 会话已建立并关闭 (SID=FoNE2A...GM9g)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_0a0bcd3d0dd2e87a requestId=r_50667b99314c3e46 responseId=rc_928a953e48d05ad6
生成遥测: 出 7.1K tok · 解码 14.4 t/s (峰值 42) · 端到端 11.5 t/s · 首字 85.7s · 总 612.3s

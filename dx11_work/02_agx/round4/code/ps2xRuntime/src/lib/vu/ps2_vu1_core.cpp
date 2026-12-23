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
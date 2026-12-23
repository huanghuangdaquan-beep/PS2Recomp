生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Integrating recompilation feedback into the runtime environment
[Agent 状态] Configuring feedback engine member integration
[Agent 状态] Patching EE dispatch and scheduler logic
[Agent 状态] Implementing VU1 hit and fallback telemetry
[Agent 状态] Synchronizing presentation frame telemetry data
[Agent 状态] Creating feedback engine profiling smoke test
[思考] 读取ps2xRuntime文件以分析recomp_feedback头文件结构
模型输出:
### 总体结论与裁决

1. **`feedbackEngine_` 归属裁决**：挂接在 `PS2Runtime` 作为独占成员（`std::unique_ptr[https://www.google.com/search?q=ps2x::feedback::RecompFeedbackEngine](https://www.google.com/search?q=ps2x::feedback::RecompFeedbackEngine) m_feedbackEngine;
WebChannel 会话已建立并关闭 (SID=A7ircw...iO-Q)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_a3257a44f22e25d6 requestId=r_d3e263040476b438 responseId=rc_45560861fc5cc05e
模型输出 (最终修订):
### 总体结论与裁决

1. **`feedbackEngine_` 归属裁决**：挂接在 `PS2Runtime` 作为独占成员（`std::unique_ptr<ps2x::feedback::RecompFeedbackEngine> m_feedbackEngine;`），而非 GS 后端或进程全局单例。
   - **原因**：`PS2Runtime` 是 `m_eeScheduler`、`m_vu1`、`m_gs`、`m_memory` 与 `loadELF` 的共同宿主；挂在 GS 后端会导致 EE/VU1 无法访问且切换后端时丢失热点表，全局单例则破坏多实例测试隔离并引入与 `gameThread` 的析构竞态。
   - **热路径零开销保证**：总闸 `PS2X_FEEDBACK_ENABLE=0`（默认）时，`m_feedbackEngine` **不构造**（连 256 KiB 热点表与 16 KiB 环形缓冲都不分配），各子系统持有的非拥有观察指针 `m_feedback` / `feedback_` 恒为 `nullptr`。热路径仅执行单次 `if (m_feedback != nullptr)` 指针判空分支，零 QPC、零原子 RMW、零堆分配。
2. **4 处主线接线定位**：
   - **EE 分派前**：落点在 `PS2Runtime::dispatchGuestBranch`（`ps2_runtime.cpp`），查 `LookupPromoted(EeFunction)` 并做延迟槽/EXL/有效指针守卫；守卫拒绝、缺失目标或调用后触发异常均记 `RecordBlockFallback` 并回退基线 `lookupFunction`，冷块未命中仅记 `RecordBlockHit` 以防误触发降级黑名单。
   - **EeScheduler 检查点**：落点在 `EeScheduler::run` 安全点与 `EeScheduler::checkpointDue` / `renewTimeSlice`（`EeScheduler.cpp`）；仅在启用反馈时生效，读取帧边界异步同步的 `eeSliceBudget`，在预算耗尽、中断/事件挂起、EXL/COP0 变更或 SMC 脏标记置位时立即返回 `true` 退出闭合循环交还调度器。
   - **VU1 块计数**：落点在 `VU1Interpreter::run`（`ps2_vu1_core.cpp`），对接现有 `pipelinesPending()`、`BuildVu1EntryGuardState`、`ShouldDeclineNativeEntry` 与 `reserved` 判定，区分快路径命中、守卫拒绝、回退精确解释器三类计数。
   - **Present 遥测与白名单热切**：落点在 `GSDx11Backend::Present`（`gs_dx11_backend.cpp`），帧边界完成 `FlushPending` 与 `PullGpu` 后采样并调用 `RecordFrameAndTick`，随后在 `mtx_` 保护下将白名单参数同步回 `config_` 与 `EeScheduler`（强制遵守 `enableCompare => asyncPull=false` 与 `useBatcherV2` 主开关前置约束；重启项由决策层直接拒绝）。

---

### ① `feedbackEngine_` 成员挂接、生命周期与配置落点

#### 1. 头文件前向声明与 include 顺序
- `ps2xRuntime/include/ps2_runtime.h`：
  - **禁止**在 `ps2_runtime.h` 中直接 `#include "runtime/recomp_feedback.h"`（避免把 `<thread>`、`gs_dx11_config.h` 扩散到所有重编译翻译单元）。
  - 仅在头文件中做前向声明：
    ```cpp
    namespace ps2x::feedback { class RecompFeedbackEngine; }
    ```
  - 完整 `#include "runtime/recomp_feedback.h"` 和 `#include "runtime/recomp_feedback_config.h"` 仅放在 `ps2_runtime.cpp`、`EeScheduler.cpp`、`ps2_vu1_core.cpp`、`gs_dx11_backend.cpp` 四个 `.cpp` 实现文件中。
- `ps2xRuntime/include/runtime/ps2_vu1.h` 与 `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`：同样只前向声明 `namespace ps2x::feedback { class RecompFeedbackEngine; }`，仅存非拥有裸指针 `RecompFeedbackEngine *`，绝不在热路径构造/析构引擎。

#### 2. 成员声明与新增配置项补丁

- **落点 1**：`ps2xRuntime/include/ps2_runtime.h`（`class PS2Runtime` 成员与访问器声明处）

```cpp
// 在 class PS2Runtime 顶部（namespace 外部）前向声明：
namespace ps2x::feedback
{
    class RecompFeedbackEngine;
}

// 在 class PS2Runtime public 区域新增：
public:
    // 获取运行期反馈引擎指针（总闸 PS2X_FEEDBACK_ENABLE=0 时恒为 nullptr，热路径仅单次判空）
    ps2x::feedback::RecompFeedbackEngine *feedbackEngine() noexcept { return m_feedbackEngine.get(); }
    const ps2x::feedback::RecompFeedbackEngine *feedbackEngine() const noexcept { return m_feedbackEngine.get(); }
    uint64_t codeImageHash64() const noexcept { return m_codeImageHash64; }
    void initializeFeedbackEngineIfEnabled(const struct GSDx11Config &gsStaticCfg);
    void shutdownFeedbackEngine() noexcept;
    void notifyEeCodeModified() noexcept;

// 在 class PS2Runtime private 区域新增：
private:
    std::unique_ptr<ps2x::feedback::RecompFeedbackEngine> m_feedbackEngine;
    uint64_t m_codeImageHash64 = 0ull;
    std::atomic<uint64_t> m_eeDispatchCounter{0ull}; // 仅反馈开启时按块累加，供 Present 帧采样消费
```

- **落点 2**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`（若当前树尚未声明 `batchMaxPrims` / `batcherV2MaxPrims`，补齐如下字段与 env 约定，默认值保持与 `HotSwitchableState` 一致）

```cpp
// 归属：struct GSDx11Config（均受白名单热切约束，关闭反馈时维持默认值不变）
uint32_t batchMaxPrims = 256u;     // PS2X_DX11_BATCH_MAX_PRIMS: [16, 4096]，默认 256
uint32_t batcherV2MaxPrims = 256u; // PS2X_DX11_BATCHER_V2_MAX_PRIMS: [16, 4096]，默认 256
```

- **配置项读取落点**：
  - 统一经 `LoadRecompFeedbackConfigFromEnv()`（进程内一次性 `static` 缓存，线程安全，热路径不读 env），关键开关默认值均为关闭：
    - `PS2X_FEEDBACK_ENABLE=0`（总闸）
    - `PS2X_FEEDBACK_PROMOTION=0`（后台单线程提升）
    - `PS2X_FEEDBACK_ADAPTIVE=0`（白名单自适应热切）
    - `PS2X_FEEDBACK_ALLOW_VISUAL_SCALE=0`（像素不变安全边界）
    - `PS2X_FEEDBACK_EE_SLICE=1024`（区间 `[256, 4096]`）
    - `PS2X_FEEDBACK_PGO_LOAD=0` / `PS2X_FEEDBACK_PGO_SAVE=0`

#### 3. 初始化与关闭/销毁顺序（`ps2xRuntime/src/lib/ps2_runtime.cpp`）

- **初始化落点**：`PS2Runtime::loadELF` 末尾算出 `m_codeImageHash64`（由 `elfCrc32`、入口 PC、加载段总大小混合生成，禁止使用游戏名）；在 `PS2Runtime::run()` 启动 `gameThread` **之前**调用 `initializeFeedbackEngineIfEnabled(LoadGSDx11ConfigFromEnv())`。
- **销毁顺序**：`PS2Runtime::run()` 在 `requestStop(); gameThread.join();` **之后**调用 `shutdownFeedbackEngine()`；`~PS2Runtime()` 中同样在 `requestStop()` 后幂等调用 `shutdownFeedbackEngine()`：
  1. 先解绑 `m_eeScheduler`、`m_vu1`、GS 后端上的非拥有指针（置为 `nullptr`），阻断任何新采样写入；
  2. 若 `pgoSaveOnShutdown` 开启且路径非空，先落盘 `.p2pg` 与符号排序文件；
  3. 调用 `m_feedbackEngine->Shutdown()` 停止并 `join` 后台单线程，随后释放所有 `ownedArtifacts_` / `retiredArtifacts_`；
  4. 最后 `m_feedbackEngine.reset()` 销毁引擎实例。

```cpp
// 落点：ps2xRuntime/src/lib/ps2_runtime.cpp（新增成员函数定义）
void PS2Runtime::initializeFeedbackEngineIfEnabled(const GSDx11Config &gsStaticCfg)
{
    // 总闸关闭即严格 no-op：不分配引擎对象、不启线程、子系统指针恒为 nullptr
    const RecompFeedbackConfig &fbCfg = LoadRecompFeedbackConfigFromEnv();
    if (!fbCfg.enable)
    {
        if (m_eeScheduler) m_eeScheduler->setFeedbackEngine(nullptr);
        m_vu1.setFeedbackEngine(nullptr);
        return;
    }

    if (!m_feedbackEngine)
    {
        m_feedbackEngine = std::make_unique<ps2x::feedback::RecompFeedbackEngine>();
    }

    // 绑定静态配置与镜像哈希；默认 builder 为空（零 JIT，待 L3 显式开启时注入）
    m_feedbackEngine->Initialize(fbCfg, gsStaticCfg, m_codeImageHash64, nullptr);
    if (fbCfg.pgoLoadOnStart && !fbCfg.pgoProfilePath.empty())
    {
        // 损坏或镜像哈希不符时 LoadPgoProfileAndSeed 内部自动丢弃并回退基线
        (void)m_feedbackEngine->LoadPgoProfileAndSeed(fbCfg.pgoProfilePath);
    }

    if (m_eeScheduler)
    {
        m_eeScheduler->setFeedbackEngine(m_feedbackEngine.get());
    }
    m_vu1.setFeedbackEngine(m_feedbackEngine.get());
}

void PS2Runtime::shutdownFeedbackEngine() noexcept
{
    // 1. 先断开各子系统的非拥有指针，防止残余调用访问已停机引擎
    if (m_eeScheduler)
    {
        m_eeScheduler->setFeedbackEngine(nullptr);
    }
    m_vu1.setFeedbackEngine(nullptr);

    if (!m_feedbackEngine)
    {
        return;
    }

    // 2. 可选 PGO 落盘与符号排序导出（此时 gameThread 已 join，无写者竞争）
    const RecompFeedbackConfig &fbCfg = LoadRecompFeedbackConfigFromEnv();
    if (fbCfg.pgoSaveOnShutdown && !fbCfg.pgoProfilePath.empty())
    {
        (void)m_feedbackEngine->SavePgoProfile(fbCfg.pgoProfilePath);
    }
    if (fbCfg.pgoSaveOnShutdown && !fbCfg.pgoOrderOutputPath.empty())
    {
        (void)m_feedbackEngine->ExportSymbolOrderFile(fbCfg.pgoOrderOutputPath);
    }

    // 3. 先停后台提升线程，再释放缓存与引擎本体
    m_feedbackEngine->Shutdown();
    m_feedbackEngine.reset();
}

void PS2Runtime::notifyEeCodeModified() noexcept
{
    if (m_eeScheduler)
    {
        m_eeScheduler->markSmcDirty();
    }
    if (m_feedbackEngine)
    {
        m_feedbackEngine->NotifyCodeInvalidated();
    }
}
```

---

### ② 4 处主线接线完整函数级补丁

#### 接线 1：EE 块分派前（`ps2xRuntime/src/lib/ps2_runtime.cpp`）

- **落点**：替换 `PS2Runtime::dispatchGuestBranch` 完整函数体，并在文件顶部匿名 `namespace` 新增轻量哈希辅助函数 `makeEeBlockHash64`。
- **回退边界说明**：
  1. 总闸关闭（`fb == nullptr`）→ 单次空指针分支跳过，100% 走原基线逻辑；
  2. 命中 `LookupPromoted` 但运行时守卫不满足（延迟槽、`COP0_STATUS_EXL` 置位、`fastEntryPtr == nullptr`）→ 记 `RecordBlockFallback(..., GuardReject)` 并回退基线 `lookupFunction(targetPc)`；
  3. 命中快路径执行后新触发客机异常（调用前 `EXL==0` 且调用后 `EXL!=0`）→ 记 `RecordBlockFallback(..., GuestException)`；
  4. 目标函数缺失（`!hasFunction(targetPc)`）→ 记 `RecordBlockFallback(..., ReservedOp)` 后走原缺失策略；
  5. 冷块未命中（`LookupPromoted == nullptr`）→ 记 `RecordBlockHit` 积累热点周期（**不**误记 fallback，避免冷块被滞回状态机误拉黑），正常走基线 `lookupFunction(targetPc)`。

```cpp
// 落点：ps2xRuntime/src/lib/ps2_runtime.cpp（匿名 namespace 内新增辅助函数）
namespace
{
    // 基于 ELF 镜像哈希与目标 PC 生成确定性 64 位块标识（纯 ALU 混合，零内存扫描、零特化地址）
    inline uint64_t makeEeBlockHash64(uint64_t imageHash64, uint32_t pc) noexcept
    {
        uint64_t h = imageHash64 ^ (static_cast<uint64_t>(pc) * 0x9E3779B97F4A7C15ull);
        h ^= (h >> 33u);
        h *= 0xFF51AFD7ED558CCDull;
        h ^= (h >> 33u);
        return h;
    }
}

// 落点：ps2xRuntime/src/lib/ps2_runtime.cpp（完整替换 PS2Runtime::dispatchGuestBranch）
bool PS2Runtime::dispatchGuestBranch(uint8_t *rdram,
                                     R5900Context *ctx,
                                     uint32_t targetPc,
                                     uint32_t sourcePc,
                                     uint32_t fallthroughPc,
                                     GuestBranchKind kind,
                                     const char *debugName)
{
    ctx->pc = targetPc;
    const bool isCall = (kind == GuestBranchKind::DirectCall || kind == GuestBranchKind::IndirectCall);

    // 跨函数跳转同样是确定性 EE 安全点，防止无局部回边的直线调用链饿死调度器
    if (m_eeScheduler && m_eeScheduler->checkpointDue(EeScheduler::kGuestDispatchCycles))
    {
        return false;
    }

    // 单次非原子指针判空：PS2X_FEEDBACK_ENABLE=0 时 m_feedbackEngine 为空，零额外开销
    ps2x::feedback::RecompFeedbackEngine *const fb = m_feedbackEngine.get();
    if (fb != nullptr)
    {
        m_eeDispatchCounter.fetch_add(1u, std::memory_order_relaxed);
    }

    if (!isCall)
    {
        if (!hasFunction(targetPc))
        {
            if (fb != nullptr)
            {
                fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                        targetPc,
                                        ps2x::feedback::FallbackReason::ReservedOp);
            }
            reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);
        }
        else if (fb != nullptr)
        {
            // 非调用跳转（尾调用/间接跳）仅记录热点采样，由 EeScheduler 主循环负责实际分派
            fb->RecordBlockHit(ps2x::feedback::BlockDomain::EeFunction,
                               targetPc,
                               makeEeBlockHash64(m_codeImageHash64, targetPc),
                               EeScheduler::kGuestDispatchCycles,
                               true,
                               true);
        }

        ctx->pc = targetPc;
        return false;
    }

    if (!hasFunction(targetPc))
    {
        if (fb != nullptr)
        {
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::ReservedOp);
        }
        reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);

        const MissingFunctionPolicy policy = missingFunctionPolicy();

        if (policy == MissingFunctionPolicy::SkipCallDebug && isCall)
        {
            ctx->pc = fallthroughPc;
            return true;
        }

        if (policy == MissingFunctionPolicy::ContinueToTarget)
        {
            ctx->pc = targetPc;
            return false;
        }

        return false;
    }

    RecompiledFunction targetFn = nullptr;
    bool usedPromotedFastPath = false;
    const uint64_t blockHash = (fb != nullptr) ? makeEeBlockHash64(m_codeImageHash64, targetPc) : 0ull;
    const bool exlBefore = (ctx->cop0_status & COP0_STATUS_EXL) != 0u;

    if (fb != nullptr)
    {
        const ps2x::feedback::PromotedArtifact *const artifact =
            fb->LookupPromoted(ps2x::feedback::BlockDomain::EeFunction, targetPc, blockHash);
        if (artifact != nullptr)
        {
            // 快路径入口守卫：禁止在延迟槽、异常态(EXL)或空入口指针下进入特化快路径
            const bool guardOk = !ctx->in_delay_slot &&
                                 !exlBefore &&
                                 artifact->fastEntryPtr != nullptr;
            if (guardOk)
            {
                pushDispatchPc(targetPc);
                targetFn = reinterpret_cast<RecompiledFunction>(artifact->fastEntryPtr);
                usedPromotedFastPath = true;
            }
            else
            {
                // 守卫不满足：记录回退计数（驱动滞回降级/冷却），无缝回退基线函数表
                fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                        targetPc,
                                        ps2x::feedback::FallbackReason::GuardReject);
            }
        }
        else
        {
            // 未提升冷/候选块：记录命中与周期，喂给热点表（不计为 fallback）
            fb->RecordBlockHit(ps2x::feedback::BlockDomain::EeFunction,
                               targetPc,
                               blockHash,
                               EeScheduler::kGuestDispatchCycles,
                               true,
                               true);
        }
    }

    if (targetFn == nullptr)
    {
        targetFn = lookupFunction(targetPc);
    }

    const uint32_t entryPc = ctx->pc;
    targetFn(rdram, ctx, this);

    // 快路径执行后若新进入异常态，记录 GuestException 回退以便后续降级保护
    if (fb != nullptr && usedPromotedFastPath)
    {
        const bool exlAfter = (ctx->cop0_status & COP0_STATUS_EXL) != 0u;
        if (!exlBefore && exlAfter)
        {
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::GuestException);
        }
        else
        {
            fb->RecordBlockHit(ps2x::feedback::BlockDomain::EeFunction,
                               targetPc,
                               blockHash,
                               EeScheduler::kGuestDispatchCycles,
                               true,
                               true);
        }
    }

    if (isStopRequested() || ctx->pc == 0u)
    {
        return false;
    }

    if (ctx->pc == entryPc)
    {
        ctx->pc = fallthroughPc;
    }

    return ctx->pc == fallthroughPc;
}
```

---

#### 接线 2：EeScheduler 检查点（`ps2xRuntime/include/runtime/ee_scheduler.h` & `ps2xRuntime/src/lib/Kernel/EeScheduler.cpp`）

- **现有安全点与闭合循环口径核对**：
  - `EeScheduler` 存在两类确定性安全点：生成函数内部回边调用 `PS2Runtime::eeCheckpointDue(cycles)`，以及跨函数调用 `dispatchGuestBranch` 调用 `checkpointDue(kGuestDispatchCycles)`；两者返回 `true` 后均退出当前重编译函数返回 `EeScheduler::run()` 主循环。
  - `EeScheduler::run()` 在调用 `function(...)` 前后都会执行 `processPendingEvents()` 与抢占切换，因此在安全点提交后台提升产物（`CommitReadyPromotionsOnMainThread()`）与同步 `eeSliceBudget` 完全线程安全。
- **落点 1**：`ps2xRuntime/include/runtime/ee_scheduler.h`（`class EeScheduler` 新增接口与成员）

```cpp
// 在 class EeScheduler public 区域新增：
public:
    void setFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept;
    void setPendingFeedbackSliceBudget(uint32_t budget) noexcept;
    void markSmcDirty() noexcept;

// 在 class EeScheduler private 区域新增：
private:
    ps2x::feedback::RecompFeedbackEngine *m_feedback = nullptr; // 关闭时为 nullptr，热路径仅单次判空
    std::atomic<uint32_t> m_pendingSliceBudget{1024u};          // 由 Present 线程写入，仅在安全点/renewTimeSlice 锁存
    uint32_t m_activeSliceBudget = 1024u;
    uint32_t m_sliceBudgetRemaining = 1024u;
    uint32_t m_sliceEntryCop0Status = 0u;                       // 进入客机函数前的 COP0 Status 快照
    std::atomic<bool> m_smcDirty{false};                        // 代码自修改/DMA 覆写代码区脏标记
```

- **落点 2**：`ps2xRuntime/src/lib/Kernel/EeScheduler.cpp`（新增 3 个轻接口，并完整替换 `EeScheduler::run`、`EeScheduler::checkpointDue`、`EeScheduler::renewTimeSlice`）

```cpp
// 落点：ps2xRuntime/src/lib/Kernel/EeScheduler.cpp（文件顶部补充 include）
#include "runtime/recomp_feedback.h"

// 新增：反馈引擎绑定、切片预算异步下发、SMC 脏标记
void EeScheduler::setFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept
{
    m_feedback = engine;
    if (engine != nullptr)
    {
        const uint32_t initBudget = std::clamp(engine->CurrentHotState().eeSliceBudget, 256u, 4096u);
        m_pendingSliceBudget.store(initBudget, std::memory_order_relaxed);
        m_activeSliceBudget = initBudget;
        m_sliceBudgetRemaining = initBudget;
    }
}

void EeScheduler::setPendingFeedbackSliceBudget(uint32_t budget) noexcept
{
    // 严格夹紧到合法像素不变区间 [256, 4096]，避免外部异常值导致饥饿或卡顿
    const uint32_t clamped = std::clamp(budget, 256u, 4096u);
    m_pendingSliceBudget.store(clamped, std::memory_order_relaxed);
}

void EeScheduler::markSmcDirty() noexcept
{
    m_smcDirty.store(true, std::memory_order_release);
    m_checkpointPending.store(true, std::memory_order_release);
}

// 完整替换：EeScheduler::renewTimeSlice
void EeScheduler::renewTimeSlice()
{
    m_sliceEndCycle = m_eeCycle + kDefaultTimeSliceCycles;
    m_timeSliceExpired = false;
    if (m_feedback != nullptr)
    {
        // 在时间片续期边界锁存最新热切 eeSliceBudget，热路径不读原子
        m_activeSliceBudget = std::clamp(m_pendingSliceBudget.load(std::memory_order_relaxed), 256u, 4096u);
        m_sliceBudgetRemaining = m_activeSliceBudget;
    }
}

// 完整替换：EeScheduler::checkpointDue
bool EeScheduler::checkpointDue(uint32_t cycles) noexcept
{
    advanceGuestCycles(cycles);
    if (m_iopPendingEeCycles >= kIopBatchEeCycles)
    {
        flushIopCycles();
    }

    if (m_checkpointPending.load(std::memory_order_acquire) ||
        m_stopRequested.load(std::memory_order_acquire))
    {
        return true;
    }

    const uint64_t nextEventCycle = m_nextDeadlineCycle.load(std::memory_order_acquire);
    if (nextEventCycle != 0u && m_eeCycle >= nextEventCycle)
    {
        m_checkpointPending.store(true, std::memory_order_release);
        return true;
    }

    // 反馈总闸关闭时（m_feedback == nullptr），单次分支直接跳过以下全部检查，与 HEAD 行为零差异
    if (m_feedback != nullptr)
    {
        // 1. SMC 脏标记：代码区被改写，立即通知失效并交还调度器，防止停留在旧快路径闭合循环
        if (m_smcDirty.load(std::memory_order_acquire))
        {
            m_smcDirty.store(false, std::memory_order_release);
            m_feedback->NotifyCodeInvalidated();
            m_checkpointPending.store(true, std::memory_order_release);
            return true;
        }

        // 2. 挂起中断/回调或客机异常/COP0 Status 变更（EXL/EI/DI/BEV）：立即退出交还调度器
        if (!m_pendingInvocations.empty() || m_pendingEeTimerInterrupts != 0u)
        {
            m_checkpointPending.store(true, std::memory_order_release);
            return true;
        }
        if (const GuestThread *running = currentThread())
        {
            const R5900Context &ctx = running->activeContext();
            constexpr uint32_t kCop0StatusExl = 0x00000002u;
            if ((ctx.cop0_status & kCop0StatusExl) != 0u ||
                ctx.cop0_status != m_sliceEntryCop0Status)
            {
                m_checkpointPending.store(true, std::memory_order_release);
                return true;
            }
        }

        // 3. eeSliceBudget 预算耗尽：立即退出当前闭合循环交还调度器，保证安全点及时提交与切换
        if (m_sliceBudgetRemaining <= 1u)
        {
            m_sliceBudgetRemaining = 0u;
            const GuestThread *running = currentThread();
            if (running != nullptr && hasReadyAtOrAbovePriority(running->currentPriority))
            {
                m_rescheduleRequested = true;
                m_timeSliceExpired = true;
            }
            return true;
        }
        --m_sliceBudgetRemaining;
    }

    if (m_eeCycle < m_sliceEndCycle)
    {
        return false;
    }

    const GuestThread *running = currentThread();
    if (running != nullptr && hasReadyAtOrAbovePriority(running->currentPriority))
    {
        m_rescheduleRequested = true;
        m_timeSliceExpired = true;
        return true;
    }

    renewTimeSlice();
    return false;
}

// 完整替换：EeScheduler::run（仅在客机函数外安全点补齐提交与 COP0 快照）
void EeScheduler::run()
{
    assertExecutor();
    m_running.store(true, std::memory_order_release);

    while (!m_stopRequested.load(std::memory_order_acquire))
    {
        // 主线程安全点：排空后台提升队列并原子发布已校验 epoch 的快路径产物
        if (m_feedback != nullptr)
        {
            (void)m_feedback->CommitReadyPromotionsOnMainThread();
            if (m_sliceBudgetRemaining == 0u)
            {
                m_activeSliceBudget = std::clamp(m_pendingSliceBudget.load(std::memory_order_relaxed), 256u, 4096u);
                m_sliceBudgetRemaining = m_activeSliceBudget;
            }
        }

        processPendingEvents();
        if (m_stopRequested.load(std::memory_order_acquire))
        {
            break;
        }

        if (m_currentThreadId == 0)
        {
            GuestThread *next = selectReady();
            if (!next && m_pendingInvocations.empty())
            {
                copyMainContextToRuntime();
                publishIdleDebugContext();
                publishSnapshot();
                waitForEvent();
                continue;
            }
            if (next)
            {
                makeRunning(*next);
            }
            else
            {
                GuestThread *owner = &acquireInvocationThread();
                GuestInvocation invocation = std::move(m_pendingInvocations.front());
                m_pendingInvocations.pop_front();
                owner->status = EeThreadStatus::Running;
                m_currentThreadId = owner->id;
                renewTimeSlice();
                if (getRegU32(&invocation.context, 29) == 0u)
                {
                    SET_GPR_U32(&invocation.context, 29, invocationStackTop());
                }
                owner->invocations.push_back(std::move(invocation));
            }
        }

        GuestThread *running = currentThread();
        assert(running != nullptr);
        if (running->resumeCompletion)
        {
            auto completion = std::move(running->resumeCompletion);
            running->resumeCompletion = {};
            try
            {
                completion(running->activeContext());
            }
            catch (const EeDispatcherTransfer &)
            {
            }
            if (m_currentThreadId == 0)
            {
                continue;
            }
        }
        R5900Context &context = running->activeContext();
        if (m_debugPublishCountdown == 0u)
        {
            copyMainContextToRuntime();
            publishSnapshot();
            m_debugPublishCountdown = kDebugPublishDispatchInterval - 1u;
        }
        else
        {
            --m_debugPublishCountdown;
        }

        publishDebugContext(context);

        if (context.pc == 0u)
        {
            if (!running->invocations.empty())
            {
                GuestInvocation completed = std::move(running->invocations.back());
                running->invocations.pop_back();
                if (completed.onComplete)
                {
                    try
                    {
                        completed.onComplete(completed.context, running->activeContext());
                    }
                    catch (const EeDispatcherTransfer &)
                    {
                    }
                }
                continue;
            }
            if (running->id > 0)
                std::cerr << "[EeScheduler] thread " << running->id << " reached pc=0 from branch_pc=0x" << std::hex
                          << context.branch_pc << " ra=0x" << getRegU32(&context, 31) << std::dec
                          << "; treating as thread exit" << std::endl;
            makeDormant(*running);
            m_currentThreadId = 0;
            copyMainContextToRuntime();
            publishIdleDebugContext();
            publishSnapshot();
            continue;
        }

        if (!m_pendingInvocations.empty() && running->invocations.empty())
        {
            GuestInvocation invocation = std::move(m_pendingInvocations.front());
            m_pendingInvocations.pop_front();
            if (getRegU32(&invocation.context, 29) == 0u)
            {
                SET_GPR_U32(&invocation.context, 29, invocationStackTop());
            }
            running->invocations.push_back(std::move(invocation));
            continue;
        }

        if (!m_runtime.hasFunction(context.pc))
        {
            if (!running->invocations.empty())
            {
                context.pc = 0u;
            }
            else
            {
                m_runtime.reportMissingFunction(m_rdram,
                                                &context,
                                                context.pc,
                                                context.pc,
                                                PS2Runtime::GuestBranchKind::DirectJump,
                                                "EE scheduler");
                makeDormant(*running);
                m_currentThreadId = 0;
            }
            continue;
        }
        PS2Runtime::RecompiledFunction function = m_runtime.lookupFunction(context.pc);

        // 记录进入客机函数前的 COP0 Status，供 checkpointDue 检测异常/状态变更
        m_sliceEntryCop0Status = context.cop0_status;

        if (checkpointDue(kGuestDispatchCycles))
        {
            continue;
        }

        try
        {
            m_insideInterrupt = !running->invocations.empty() && running->invocations.back().kind == GuestInvocationKind::Interrupt;
            m_guestExecuting.store(true, std::memory_order_release);
            function(m_rdram, &context, &m_runtime);
            m_guestExecuting.store(false, std::memory_order_release);
            m_insideInterrupt = false;
        }
        catch (const EeDispatcherTransfer &)
        {
            m_guestExecuting.store(false, std::memory_order_release);
            m_insideInterrupt = false;
        }
        catch (...)
        {
            m_guestExecuting.store(false, std::memory_order_release);
            m_running.store(false, std::memory_order_release);
            publishSnapshot();
            throw;
        }

        processPendingEvents();
        if (m_rescheduleRequested && m_currentThreadId != 0)
        {
            GuestThread *preempted = currentThread();
            assert(preempted != nullptr);
            enqueueReady(*preempted, !m_timeSliceExpired);
            m_currentThreadId = 0;
            m_rescheduleRequested = false;
            m_timeSliceExpired = false;
        }
    }

    m_guestExecuting.store(false, std::memory_order_release);
    m_running.store(false, std::memory_order_release);
    copyMainContextToRuntime();
    publishSnapshot();
}
```

---

#### 接线 3：VU1 块 hit/fallback 计数（`ps2xRuntime/include/runtime/ps2_vu1.h` & `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`）

- **落点 1**：`ps2xRuntime/include/runtime/ps2_vu1.h`（`class VU1Interpreter` 新增非拥有指针与三类计数器）

```cpp
// 在 ps2_vu1.h 顶部前向声明：
namespace ps2x::feedback
{
    class RecompFeedbackEngine;
}

// 在 class VU1Interpreter public 区域新增：
public:
    struct Vu1FeedbackStats
    {
        uint64_t fastPathHits = 0ull;         // 命中已提升快路径并成功提交
        uint64_t guardRejects = 0ull;         // 管线未排空或 E.12 入口守卫拒绝
        uint64_t interpreterFallbacks = 0ull; // 回退精确解释器执行（未提升或快路径 bailout）
        uint64_t kicks = 0ull;                // VU1 微程序启动/恢复次数
        uint64_t stalls = 0ull;               // 精确解释器管线停顿次数
    };

    // 预留的 VU1 特化快路径函数签名（L3 启用时由 PromotedArtifact::fastEntryPtr 承载）
    using Vu1FastBlockFn = bool (*)(VU1State &state,
                                    uint8_t *vuData,
                                    uint32_t dataSize,
                                    GS &gs,
                                    PS2Memory *memory,
                                    uint32_t maxCycles,
                                    uint64_t &outCycles);

    void setFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept { m_feedback = engine; }
    const Vu1FeedbackStats &feedbackStats() const noexcept { return m_feedbackStats; }

// 在 class VU1Interpreter private 区域新增：
private:
    ps2x::feedback::RecompFeedbackEngine *m_feedback = nullptr;
    Vu1FeedbackStats m_feedbackStats{};
    uint64_t m_lastVu1FeedbackCodeGen = 0ull;
```

- **落点 2**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（文件顶部新增 `#include "runtime/recomp_feedback.h"`，匿名 `namespace` 新增 `HashVu1MicroBlockEntry`，并完整替换 `VU1Interpreter::run`）

```cpp
// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp（顶部 include 区域补充）
#include "runtime/recomp_feedback.h"

// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp（匿名 namespace 内新增）
namespace
{
    // 基于当前微程序代次与入口起最多 8 对指令生成块指纹，不特化任何固定 PC 或游戏
    uint64_t HashVu1MicroBlockEntry(const uint8_t *vuCode,
                                    uint32_t codeSize,
                                    uint32_t entryPc,
                                    uint64_t codeGen) noexcept
    {
        uint64_t h = 14695981039346656037ull ^ (codeGen * 0x9E3779B97F4A7C15ull);
        h ^= static_cast<uint64_t>(entryPc);
        h *= 1099511628211ull;
        if (vuCode != nullptr && entryPc + 8u <= codeSize)
        {
            const uint32_t maxPairs = std::min<uint32_t>(8u, (codeSize - entryPc) / 8u);
            for (uint32_t i = 0u; i < maxPairs; ++i)
            {
                uint64_t pairBits = 0ull;
                std::memcpy(&pairBits, vuCode + entryPc + i * 8u, sizeof(pairBits));
                h ^= pairBits;
                h *= 1099511628211ull;
            }
        }
        return h;
    }
}

// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp（完整替换 VU1Interpreter::run）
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

    // 反馈采样总闸：m_feedback == nullptr 时单次判空跳过，零额外开销
    ps2x::feedback::RecompFeedbackEngine *const fb = (m_unit == Unit::VU1) ? m_feedback : nullptr;
    const uint32_t entryPc = m_state.pc & microAddressMask();
    const uint64_t startCycle = m_cycle;
    uint64_t blockHash = 0ull;
    bool hitReservedOp = false;

    if (fb != nullptr)
    {
        ++m_feedbackStats.kicks;
        const uint64_t codeGen = memory != nullptr ? memory->getVU1CodeGeneration() : 0ull;
        if (codeGen != m_lastVu1FeedbackCodeGen)
        {
            m_lastVu1FeedbackCodeGen = codeGen;
            // 微码被 VIF1/DMA 覆写时刷新代码代次，确保旧块不误命中
            fb->NotifyCodeInvalidated();
        }
        blockHash = HashVu1MicroBlockEntry(vuCode, codeSize, entryPc, codeGen);
    }

    // 对接现有管线与 E.12 入口守卫：区分 ①快路径命中 ②
生成遥测: 出 8.6K tok · 解码 10.8 t/s (峰值 190) · 端到端 9.0 t/s · 首字 84.3s · 总 958.1s

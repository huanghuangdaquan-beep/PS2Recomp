生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 优化 EE 指令发射与热路径调度性能
[Agent 状态] EE 调度循环指令分发热点优化
[Agent 状态] R5900 翻译器冗余计算消除
[Agent 状态] 调度器中断与检查降频开关实现
[思考] 编写补丁以修复调度程序热路径性能问题
模型输出:
### 总结与核心定位

1. **EE 调度热路径（`EeScheduler`）的首要瓶颈不在指令本身，而在每轮分发的锁/时钟/快照与线性扫描**：
   - `EeScheduler::run()` 在每次函数分发的首尾各无条件调用一次 `processPendingEvents()`，每次内部获取 `m_eventMutex` 3 次、调用 `steady_clock::now()` 1 次、线性扫描 `m_deadlines` 1 次，导致**单次函数分发产生 6 次互斥锁加解锁与 2 次高精度时钟查询**，即便无任何待处理事件。
   - `publishSnapshot()` 在约 20 个高频内核 syscall（`waitSemaphore`/`signalSemaphore`/`pollSemaphore`/`setEventFlag`/`wakeupThread`/`blockCurrent` 等）内同步执行，每次分配并排序 3 个 `std::vector` 且锁 `m_snapshotMutex`；`publishDebugContext()` 也在每次分发无条件写 4 个原子字段。
   - `currentThread()` 每次分发都在 `std::unordered_map<int, GuestThread>` 中做哈希查找；`selectReady()` 与 `hasReadyAtOrAbovePriority()` 线性扫描 128 个 `std::deque`；执行线程私有热字段（`m_eeCycle`、`m_iopPendingEeCycles`）与跨线程原子量（`m_checkpointPending`、`m_guestExecuting`、`m_stopRequested`）共享同一 64B 缓存行，在 i3-4170（2C4T）上引发伪共享（false sharing）。
   - **结构性开销提示**：`blockCurrent`/`transferIfRequested`/`exitCurrent`/`invokeCurrent` 依赖 `throw EeDispatcherTransfer{}` 做控制流跳转，Windows x64 SEH 展开单次开销达数微秒；因公共接口标注 `[[noreturn]]`，本轮补丁保持 ABI 兼容不改签名，但列入后续架构演进项。
2. **R5900 翻译/发射热路径（`ps2xRecomp`）存在冗余死写、分支型 FP 标志更新、64 位有符号溢出 UB 与启动期构造膨胀**：
   - `special_translator.cpp` / `mmi_translator.cpp` / `fpu_translator.cpp` / `cop0_translator.cpp` 除 `SPECIAL_SLL` 外均未对 `$zero` 目标寄存器（`rd==0`/`ft==0`/`rt==0`）做翻译期消除，也未折叠 `ADDU/OR/DADDU` 的 `move`/零化/`sa==0` 恒等移位与 `DSLL32/DSRL32/DSRA32` 的常量移位量 `32+sa`。
   - **正确性隐患（确认）**：`SPECIAL_DADD`/`SPECIAL_DSUB` 先做 `int64_t r = a + b` 再检查溢出，属于 C++ 有符号溢出 UB，在 `-O2` 下编译器可能直接删掉 `EXCEPTION_INTEGER_OVERFLOW` 分支；`SPECIAL_DIVU` 与 `MMI_DIVU1` 重复求值 `GPR_U32(ctx, rs)` 3 次；`COP0_CO` 重复用 `FUNCTION(inst.raw)` 解码；`fpu_translator.cpp` 的 14 条 `COP1_S_C_*` 比较指令用三目表达式更新 `fcr31` 易产生分支误预测。
   - `function_table_emitter.cpp` 生成超大 `GeneratedFunctionTableInitializer()` 逐条赋值语句，且当地址空间跨度大时稀疏扁平数组 `g_ps2RecompiledFunctionTable[slotCount]` 会消耗数十 MB `.bss` 并在 Haswell L2 TLB（1024 项 4KB 页 = 4MB 覆盖）上造成 TLB 抖动。
3. **所有新路径默认关闭（`0`）**：通过 `PS2_EE_FAST_SCHED`、`PS2_EE_CHECKPOINT_STRIDE`、`PS2_RECOMP_OPT_FAST_CODEGEN`、`PS2_RECOMP_COMPACT_FUNC_TABLE_INIT` 控制，未开启时旧路径行为零改动。

---

### ① EE 调度热路径分析与可落地补丁

#### 热点拆解、优化口径与风险评估

| 热点位置 | 现状问题 | 优化方案（`PS2_EE_FAST_SCHED=1`） | i3-4170 采样收益口径（不预设数字） | 风险与兜底 |
| :--- | :--- | :--- | :--- | :--- |
| `EeScheduler::run()` 首尾 `processPendingEvents()` | 每分发 6 次 `m_eventMutex` 锁 + 2 次 `steady_clock::now()` + 2 次 `m_deadlines` 扫描 | 增加无锁快判 `hasPendingEventFast()`：仅当 `m_checkpointPending`、`m_pendingEeTimerInterrupts`、`m_rescheduleRequested` 或 `m_eeCycle >= m_nextDeadlineCycle` 命中时进入 `processPendingEvents()` | 采样 `EeScheduler::run()` 独占周期占比及 `EnterCriticalSection`/`QueryPerformanceCounter` 样本数下降 | 零漏判风险：`postEvent()`/`requestStop()` 均写 `m_checkpointPending(release)`，`m_nextDeadlineCycle` 仅在执行线程修改 |
| 高频 syscall 内 `publishSnapshot()` + 每分发 `publishDebugContext()` | 每次 `WaitSema`/`SignalSema`/`PollSema`/`SetEventFlag` 分配并排序 3 个 `vector` + 锁 `m_snapshotMutex` | 改为置脏位 `m_snapshotDirty = true`，仅在 4096 次分发周期、进入 `waitForEvent()` 空闲或退出时刷新；`publishDebugContext()` 同步降频到 4096 次分发与空闲边界 | 采样 `publishSnapshot` 与 `std::sort` / `malloc` 在 EE 线程 CPU 样本中的占比归近于零 | 仅影响调试器 UI 的实时刷新粒度，对 guest 寄存器/内存/调度零语义影响 |
| `currentThread()` + `selectReady()` + `hasReadyAtOrAbovePriority()` | 每分发查 `unordered_map`；优先级就绪队列做 128 槽线性扫描 | 维护 `GuestThread *m_currentThreadPtr` 指针缓存（`std::unordered_map` 保证未 `erase` 元素指针稳定）+ 128-bit 双字位图 `m_readyMask[2]`，用 C++20 `std::countr_zero` 实现 O(1) 选优与抢占判定 | 采样 `unordered_map::find` 与 `hasReadyAtOrAbovePriority` 函数热点消失 | 任何 `m_currentThreadId` 变更处同步更新指针，`erase` 前先清零，无悬垂指针风险 |
| `EeScheduler` 成员布局 | `m_eeCycle` 与跨线程原子量同在一条 64B cache line | 用 `alignas(64)` 将执行线程高频私有字段与跨线程原子字段隔离 | 采样 Haswell `MEM_LOAD_UOPS_L3_HIT_RETIRED.XSNP_HITM` / L1D miss 下降 | 仅增加约 64–128 字节对象体积，零行为风险 |
| `checkpointDue()` 中 `advanceEeTimers()` | 每 32 EE cycles（分发前 8 cycles）调用一次 `advanceEeTimers` | 可选 `PS2_EE_CHECKPOINT_STRIDE`（默认 `1` 不降频；设为 `2..16` 时累积 `m_deferredTimerCycles` 达阈值或遇 `accountCycles()`/`processPendingEvents()`/`waitForEvent()` 时冲刷） | 采样 `advanceEeTimers` 与 `checkpointDue` 热点占比变化 | **时序风险**：stride > 1 时，若 guest 在两次 checkpoint 之间直接 MMIO 读 `T0..T3_COUNT`，可见最多 `32*(stride-1)` 周期延迟；默认 `1` 保持精确 |

#### 补丁 1：`ps2xRuntime/include/runtime/ee_scheduler.h`（完整文件）

=== FILE: ps2xRuntime/include/runtime/ee_scheduler.h ===
```h
#pragma once

#include "ps2_runtime.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <variant>
#include <vector>

// This exception is the EE equivalent of a longjmp to the dispatcher.  It is
// not an error and must only be caught at EeScheduler::run().
struct EeDispatcherTransfer final
{
};

enum class EeThreadStatus : uint8_t
{
    Running,
    Ready,
    Waiting,
    WaitingSuspended,
    Suspended,
    Dormant,
};

enum class EeWaitReason : uint8_t
{
    None,
    Sleep,
    Semaphore,
    EventFlag,
    VSync,
    External,
    Mpeg,
};

struct EeSemaphoreWait
{
    int id = 0;
};

struct EeEventFlagWait
{
    int id = 0;
    uint32_t bits = 0;
    uint32_t mode = 0;
    uint32_t resultAddress = 0;
};

struct EeVSyncWait
{
    uint64_t afterTick = 0;
    int fixedResult = -1;
};

struct EeExternalWait
{
    uint32_t type = 0;
    uint64_t token = 0;
};

using EeWaitPayload = std::variant<std::monostate,
                                   EeSemaphoreWait,
                                   EeEventFlagWait,
                                   EeVSyncWait,
                                   EeExternalWait>;

struct EeWaitState
{
    EeWaitReason reason = EeWaitReason::None;
    EeWaitPayload payload{};
    std::function<void(R5900Context &)> completion;
};

enum class GuestInvocationKind : uint8_t
{
    Interrupt,
    Alarm,
    GsCallback,
    RpcCallback,
    SyscallOverride,
    ExitHandler,
    HleCall,
    SifCommand,
};

struct GuestInvocation
{
    GuestInvocationKind kind = GuestInvocationKind::Interrupt;
    uint64_t sequence = 0;
    uint64_t tag = 0;
    R5900Context context{};
    std::function<void(const R5900Context &, R5900Context &)> onComplete;
};

struct GuestThread
{
    int id = 0;
    R5900Context context{};
    uint32_t entry = 0;
    uint32_t stack = 0;
    uint32_t stackSize = 0;
    uint32_t gp = 0;
    uint32_t attr = 0;
    uint32_t option = 0;
    uint32_t arg = 0;
    int initialPriority = 0;
    int currentPriority = 0;
    EeThreadStatus status = EeThreadStatus::Dormant;
    int suspendCount = 0;
    uint32_t wakeupCount = 0;
    bool ownsStack = false;
    uint32_t tlsBase = 0;
    EeWaitState wait{};
    std::function<void(R5900Context &)> resumeCompletion;
    std::vector<GuestInvocation> invocations;

    [[nodiscard]] R5900Context &activeContext()
    {
        return invocations.empty() ? context : invocations.back().context;
    }

    [[nodiscard]] const R5900Context &activeContext() const
    {
        return invocations.empty() ? context : invocations.back().context;
    }
};

struct EeSemaphore
{
    int id = 0;
    int count = 0;
    int maxCount = 0;
    int initCount = 0;
    uint32_t attr = 0;
    uint32_t option = 0;
    std::deque<int> waiters;
};

struct EeEventFlag
{
    int id = 0;
    uint32_t attr = 0;
    uint32_t option = 0;
    uint32_t initBits = 0;
    uint32_t bits = 0;
    std::deque<int> waiters;
};

struct EeAlarm
{
    int id = 0;
    uint16_t ticks = 0;
    uint32_t handler = 0;
    uint32_t argument = 0;
    uint32_t gp = 0;
    uint32_t sp = 0;
};

struct EeIrqHandler
{
    int id = 0;
    uint32_t cause = 0;
    uint32_t handler = 0;
    uint32_t argument = 0;
    uint32_t gp = 0;
    uint32_t sp = 0;
    bool enabled = true;
    int order = 0;
};

struct EeThreadSnapshot
{
    int id = 0;
    uint32_t pc = 0;
    uint32_t ra = 0;
    uint32_t sp = 0;
    uint32_t contextGp = 0;
    uint32_t entry = 0;
    uint32_t stack = 0;
    uint32_t stackSize = 0;
    uint32_t gp = 0;
    int initialPriority = 0;
    int currentPriority = 0;
    EeThreadStatus status = EeThreadStatus::Dormant;
    EeWaitReason waitReason = EeWaitReason::None;
    int waitId = 0;
    int suspendCount = 0;
    uint32_t wakeupCount = 0;
    uint32_t invocationDepth = 0;
};

struct EeSemaphoreSnapshot
{
    int id = 0;
    int count = 0;
    int maxCount = 0;
    uint32_t waiters = 0;
};

struct EeEventFlagSnapshot
{
    int id = 0;
    uint32_t bits = 0;
    uint32_t initBits = 0;
    uint32_t attr = 0;
    uint32_t waiters = 0;
};

struct EeKernelSnapshot
{
    uint64_t sequence = 0;
    uint64_t eeCycle = 0;
    uint64_t sliceEndCycle = 0;
    uint64_t nextEventCycle = 0;
    int runningThreadId = 0;
    std::vector<EeThreadSnapshot> threads;
    std::vector<EeSemaphoreSnapshot> semaphores;
    std::vector<EeEventFlagSnapshot> eventFlags;
};

enum class EeEventType : uint8_t
{
    Stop,
    VBlankStart,
    VBlankEnd,
    Dmac,
    ExternalWake,
    Alarm,
};

struct EeEvent
{
    EeEventType type = EeEventType::ExternalWake;
    uint32_t id = 0;
    uint64_t value = 0;
};

struct EeThreadCreateParams
{
    uint32_t attr = 0;
    uint32_t entry = 0;
    uint32_t stack = 0;
    uint32_t stackSize = 0;
    uint32_t gp = 0;
    int priority = 0;
    uint32_t option = 0;
};

// 新优化配置：默认全关（0），保持旧路径零改动
struct EeSchedulerPerfConfig
{
    bool fastSched = false;          // env: PS2_EE_FAST_SCHED (默认 0)
    uint32_t checkpointStride = 1u;  // env: PS2_EE_CHECKPOINT_STRIDE (默认 1，范围 1..16，仅 fastSched=true 生效)
};

class EeScheduler
{
public:
    static constexpr int kMainThreadId = 1;
    static constexpr int kFirstThreadId = 2;
    static constexpr int kLastThreadId = 255;
    static constexpr int kPriorityCount = 128;
    static constexpr uint64_t kEeClockHz = 294912000ull;
    static constexpr uint32_t kGeneratedCheckpointCycles = 32u;
    static constexpr uint32_t kGuestDispatchCycles = 8u;
    static constexpr uint64_t kDefaultTimeSliceCycles = 65536ull;
    // Guest checkpoints arrive every few dozen cycles; running the IOP that often spent more time
    // in its scheduler than in IRX code. One IOP time slice (256 IOP cycles) per batch keeps the
    // processors within a few microseconds of each other.
    static constexpr uint64_t kIopBatchEeCycles = 2048ull;

    explicit EeScheduler(PS2Runtime &runtime);
    ~EeScheduler();

    EeScheduler(const EeScheduler &) = delete;
    EeScheduler &operator=(const EeScheduler &) = delete;

    void reset(uint8_t *rdram, const R5900Context &mainContext);
    void run();
    void requestStop();
    void postEvent(EeEvent event);
    [[nodiscard]] bool checkpointDue(uint32_t cycles = kGeneratedCheckpointCycles) noexcept;
    // Advances EE time and runs the IOP up to it immediately.
    void accountCycles(uint32_t cycles) noexcept;
    [[nodiscard]] bool isExecutingGuest() const noexcept;

    // Kernel object API. All calls except postEvent/requestStop execute on the
    // EE executor and therefore need no host synchronization.
    void setupCurrentThread(uint32_t stack, uint32_t stackSize, uint32_t gp);
    int createThread(const EeThreadCreateParams &params);
    int deleteThread(int id, uint32_t &ownedStack);
    int startThread(int id, uint32_t arg, const R5900Context &caller, bool interruptSafe);
    [[noreturn]] void exitCurrent(bool deleteThread);
    int terminateThread(int id, uint32_t &ownedStack, bool interruptSafe);
    int suspendThread(int id, bool interruptSafe);
    int resumeThread(int id, bool interruptSafe);
    void sleepCurrent();
    int wakeupThread(int id, bool interruptSafe);
    int cancelWakeup(int id);
    int changePriority(int id, int priority, bool interruptSafe, int &oldPriority);
    int rotateReadyQueue(int priority, bool interruptSafe);
    int releaseWait(int id, bool interruptSafe);
    void transferIfRequested(bool interruptSafe);

    int createSemaphore(int initCount, int maxCount, uint32_t attr, uint32_t option);
    int deleteSemaphore(int id, bool interruptSafe);
    int signalSemaphore(int id, bool interruptSafe);
    int pollSemaphore(int id);
    void waitSemaphore(int id);

    int createEventFlag(uint32_t initialBits, uint32_t attr, uint32_t option);
    int deleteEventFlag(int id, bool interruptSafe);
    int setEventFlag(int id, uint32_t bits, bool interruptSafe);
    int clearEventFlag(int id, uint32_t mask);
    int pollEventFlag(int id, uint32_t bits, uint32_t mode, uint32_t &observedBits);
    void waitEventFlag(int id, uint32_t bits, uint32_t mode, uint32_t resultAddress);

    int setAlarm(uint16_t ticks, uint32_t handler, uint32_t argument, uint32_t gp, uint32_t sp);
    int cancelAlarm(int id);
    void queueInvocation(GuestInvocation invocation);
    [[noreturn]] void invokeCurrent(GuestInvocation invocation);
    [[noreturn]] void invokeCurrentSequence(std::vector<GuestInvocation> invocations);
    [[nodiscard]] bool hasInvocation(GuestInvocationKind kind, uint64_t tag) const;
    [[nodiscard]] uint32_t invocationStackTop();

    int addIrqHandler(bool dmac,
                      uint32_t cause,
                      uint32_t handler,
                      bool append,
                      uint32_t argument,
                      uint32_t gp,
                      uint32_t sp);
    int removeIrqHandler(bool dmac, uint32_t cause, int id);
    int setIrqHandlerEnabled(bool dmac, int id, bool enabled);
    int setIrqCauseEnabled(bool dmac, uint32_t cause, bool enabled);
    void dispatchIrq(bool dmac, uint32_t cause);
    void setVSyncFlag(uint32_t flagAddress, uint32_t tickAddress);
    [[nodiscard]] uint64_t currentVSyncTick() const noexcept;
    uint32_t setGsVSyncCallback(uint32_t callback, uint32_t gp, uint32_t sp);

    [[noreturn]] void waitVSync(uint64_t afterTick, int fixedResult = -1, std::function<void(R5900Context &)> completion = {});
    void completeVSync(uint64_t tick);
    void completeExternalWait(uint32_t type, uint64_t token, int result);
    [[noreturn]] void waitExternal(EeWaitReason reason, uint32_t type, uint64_t token, std::function<void(R5900Context &)> completion = {});

    [[nodiscard]] GuestThread *thread(int id);
    [[nodiscard]] const GuestThread *thread(int id) const;
    [[nodiscard]] EeSemaphore *semaphore(int id);
    [[nodiscard]] const EeSemaphore *semaphore(int id) const;
    [[nodiscard]] EeEventFlag *eventFlag(int id);
    [[nodiscard]] const EeEventFlag *eventFlag(int id) const;
    [[nodiscard]] GuestThread *currentThread();
    [[nodiscard]] const GuestThread *currentThread() const;
    [[nodiscard]] int currentThreadId() const noexcept;
    [[nodiscard]] R5900Context *currentContext();
    [[nodiscard]] uint8_t *rdram() const noexcept;

    // Direct syscall tests use the same main-thread record without starting a
    // second executor. Production execution calls reset() before run().
    void bindMainContextForSyscall(R5900Context &ctx, uint8_t *rdram);

    [[nodiscard]] EeKernelSnapshot snapshot() const;
    void publishSnapshot();

private:
    struct ScheduledEvent
    {
        uint64_t deadlineCycle = 0;
        std::chrono::steady_clock::time_point hostDeadline{};
        EeEvent event{};
        uint64_t sequence = 0;
    };

    void assertExecutor() const;
    void loadPerfConfigFromEnv() noexcept;
    void setCurrentThread(GuestThread *thread) noexcept;
    [[nodiscard]] bool hasPendingEventFast() const noexcept;
    void maybePublishSnapshot();
    void flushPendingTimers() noexcept;
    void advanceGuestCycles(uint32_t cycles) noexcept;
    void flushIopCycles() noexcept;
    [[nodiscard]] int allocateThreadId();
    GuestThread &acquireInvocationThread();
    void enqueueReady(GuestThread &thread, bool front = false);
    void removeReady(GuestThread &thread);
    [[nodiscard]] GuestThread *selectReady();
    void makeRunning(GuestThread &thread);
    void makeDormant(GuestThread &thread);
    void removeFromWaitObject(GuestThread &thread);
    [[noreturn]] void blockCurrent(EeWaitState wait);
    void makeReady(GuestThread &thread, int result, bool interruptSafe);
    void requestPreemptionIfHigher(const GuestThread &readyThread, bool interruptSafe);
    void applyPendingPreemption();
    void processPendingEvents();
    void processDueDeadlines();
    void processEvent(const EeEvent &event);
    void finishEventWaiters(EeEventFlag &flag, bool interruptSafe);
    [[nodiscard]] static bool eventCondition(uint32_t current, uint32_t requested, uint32_t mode);
    static int waitObjectId(const EeWaitState &wait);
    void writeGuestU32(uint32_t address, uint32_t value);
    void waitForEvent();
    void scheduleEvent(uint64_t deadlineCycle, std::chrono::steady_clock::time_point hostDeadline, EeEvent event);
    void updateNextDeadline();
    [[nodiscard]] bool hasReadyAtOrAbovePriority(int priority) const;
    void renewTimeSlice();
    void copyMainContextToRuntime();
    void publishDebugContext(const R5900Context &context);
    void publishIdleDebugContext();

    PS2Runtime &m_runtime;
    uint8_t *m_rdram = nullptr;
    std::array<std::deque<int>, kPriorityCount> m_readyQueues{};
    std::unordered_map<int, GuestThread> m_threads;
    std::unordered_map<int, EeSemaphore> m_semaphores;
    std::unordered_map<int, EeEventFlag> m_eventFlags;
    std::unordered_map<int, EeAlarm> m_alarms;
    std::unordered_map<int, EeIrqHandler> m_intcHandlers;
    std::unordered_map<int, EeIrqHandler> m_dmacHandlers;
    int m_nextThreadId = kFirstThreadId;
    int m_nextInvocationThreadId = -1;
    int m_nextSemaphoreId = 1;
    int m_nextEventFlagId = 1;
    int m_nextAlarmId = 1;
    int m_nextIntcHandlerId = 1;
    int m_nextDmacHandlerId = 1;
    int m_intcHeadOrder = 0;
    int m_intcTailOrder = 1000;
    int m_dmacHeadOrder = 0;
    int m_dmacTailOrder = 1000;
    uint32_t m_enabledIntcMask = 0xFFFFFFFFu;
    uint32_t m_enabledDmacMask = 0xFFFFFFFFu;

    // 执行线程独占热字段：独立 64B 缓存行，避免与跨线程原子量伪共享
    alignas(64) uint64_t m_eeCycle = 0;
    uint64_t m_iopPendingEeCycles = 0;
    uint64_t m_sliceEndCycle = kDefaultTimeSliceCycles;
    uint64_t m_deferredTimerCycles = 0;
    uint64_t m_timerAdvanceThreshold = kGeneratedCheckpointCycles;
    std::array<uint64_t, 2> m_readyMask{0u, 0u};
    GuestThread *m_currentThreadPtr = nullptr;
    int m_currentThreadId = 0;
    uint32_t m_pendingEeTimerInterrupts = 0;
    uint32_t m_debugPublishCountdown = 0u;
    bool m_rescheduleRequested = false;
    bool m_timeSliceExpired = false;
    bool m_insideInterrupt = false;
    bool m_snapshotDirty = false;
    EeSchedulerPerfConfig m_perfConfig{};

    // 跨线程共享原子字段：与执行线程私有热字段隔离到不同缓存行
    alignas(64) std::thread::id m_executorThread{};
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_guestExecuting{false};
    std::atomic<bool> m_stopRequested{false};
    std::atomic<bool> m_checkpointPending{false};
    std::atomic<uint64_t> m_nextDeadlineCycle{0};

    mutable std::mutex m_eventMutex;
    std::condition_variable m_eventCv;
    std::deque<EeEvent> m_events;
    std::vector<ScheduledEvent> m_deadlines;
    std::deque<GuestInvocation> m_pendingInvocations;
    uint64_t m_eventSequence = 0;
    uint64_t m_invocationSequence = 0;
    uint64_t m_vsyncTick = 0;
    uint32_t m_vsyncFlagAddress = 0;
    uint32_t m_vsyncTickAddress = 0;
    uint32_t m_gsVSyncCallback = 0;
    uint32_t m_gsVSyncCallbackGp = 0;
    uint32_t m_gsVSyncCallbackSp = 0;
    std::unordered_map<uint64_t, uint32_t> m_invocationStackTops;

    mutable std::mutex m_snapshotMutex;
    EeKernelSnapshot m_snapshot;
    uint64_t m_snapshotSequence = 0;
};
```

#### 补丁 2：`ps2xRuntime/src/lib/Kernel/EeScheduler.cpp`（函数级补丁）

- **落点 1**：文件顶部 `#include` 区域后新增 `<bit>`、`<cstdlib>`；构造函数 `EeScheduler::EeScheduler`、辅助方法 `loadPerfConfigFromEnv` / `setCurrentThread` / `hasPendingEventFast` / `maybePublishSnapshot` / `flushPendingTimers` 插入位置。

```cpp
// 在 EeScheduler.cpp 顶部 #include <algorithm> 旁增加：
#include <bit>
#include <cstdlib>

// 替换 EeScheduler::EeScheduler(PS2Runtime &runtime)
EeScheduler::EeScheduler(PS2Runtime &runtime)
    : m_runtime(runtime)
{
    loadPerfConfigFromEnv();
}

void EeScheduler::loadPerfConfigFromEnv() noexcept
{
    m_perfConfig = EeSchedulerPerfConfig{};
    // 读取 PS2_EE_FAST_SCHED（默认 0，未设置或非 "1" 时保持旧路径零改动）
    if (const char *fastEnv = std::getenv("PS2_EE_FAST_SCHED"); fastEnv && fastEnv[0] == '1' && fastEnv[1] == '\0')
    {
        m_perfConfig.fastSched = true;
    }
    // 读取 PS2_EE_CHECKPOINT_STRIDE（默认 1，范围 1..16，仅 fastSched=true 时生效）
    if (m_perfConfig.fastSched)
    {
        if (const char *strideEnv = std::getenv("PS2_EE_CHECKPOINT_STRIDE"); strideEnv && strideEnv[0] != '\0')
        {
            const unsigned long parsed = std::strtoul(strideEnv, nullptr, 10);
            if (parsed >= 1ul && parsed <= 16ul)
            {
                m_perfConfig.checkpointStride = static_cast<uint32_t>(parsed);
            }
        }
    }
    m_timerAdvanceThreshold = static_cast<uint64_t>(kGeneratedCheckpointCycles) * m_perfConfig.checkpointStride;
}

void EeScheduler::setCurrentThread(GuestThread *threadPtr) noexcept
{
    // 同步维护 m_currentThreadId 与指针缓存，std::unordered_map 未 erase 前指针地址稳定
    m_currentThreadPtr = threadPtr;
    m_currentThreadId = threadPtr ? threadPtr->id : 0;
}

bool EeScheduler::hasPendingEventFast() const noexcept
{
    // 无锁快速判定：外部 postEvent/requestStop 会置 m_checkpointPending，定时器溢出置 m_pendingEeTimerInterrupts
    if (m_checkpointPending.load(std::memory_order_acquire) ||
        m_pendingEeTimerInterrupts != 0u ||
        m_rescheduleRequested)
    {
        return true;
    }
    // m_nextDeadlineCycle 仅在执行线程修改，relaxed 读取即可
    const uint64_t nextDc = m_nextDeadlineCycle.load(std::memory_order_relaxed);
    return nextDc != 0u && m_eeCycle >= nextDc;
}

void EeScheduler::maybePublishSnapshot()
{
    if (!m_perfConfig.fastSched)
    {
        publishSnapshot();
        return;
    }
    // 快路径下延迟快照构建，避免高频 syscall 内分配并排序 3 个 vector
    m_snapshotDirty = true;
}

void EeScheduler::flushPendingTimers() noexcept
{
    if (m_deferredTimerCycles == 0u)
    {
        return;
    }
    const uint64_t pending = m_deferredTimerCycles;
    m_deferredTimerCycles = 0u;
    m_pendingEeTimerInterrupts |= m_runtime.memory().advanceEeTimers(pending);
    if (m_pendingEeTimerInterrupts != 0u)
    {
        m_checkpointPending.store(true, std::memory_order_release);
    }
}
```

- **落点 2**：替换 `EeScheduler::reset`、`EeScheduler::run`、`EeScheduler::checkpointDue`、`EeScheduler::accountCycles`、`EeScheduler::advanceGuestCycles`（完整函数体）。

```cpp
void EeScheduler::reset(uint8_t *rdram, const R5900Context &mainContext)
{
    loadPerfConfigFromEnv();
    m_executorThread = std::this_thread::get_id();
    m_rdram = rdram;
    m_readyQueues = {};
    m_readyMask = {0u, 0u};
    m_threads.clear();
    m_semaphores.clear();
    m_eventFlags.clear();
    m_alarms.clear();
    m_intcHandlers.clear();
    m_dmacHandlers.clear();
    m_nextThreadId = kFirstThreadId;
    m_nextInvocationThreadId = -1;
    m_nextSemaphoreId = 1;
    m_nextEventFlagId = 1;
    m_nextAlarmId = 1;
    m_nextIntcHandlerId = 1;
    m_nextDmacHandlerId = 1;
    m_intcHeadOrder = 0;
    m_intcTailOrder = 1000;
    m_dmacHeadOrder = 0;
    m_dmacTailOrder = 1000;
    m_enabledIntcMask = 0xFFFFFFFFu;
    m_enabledDmacMask = 0xFFFFFFFFu;
    setCurrentThread(nullptr);
    m_rescheduleRequested = false;
    m_timeSliceExpired = false;
    m_insideInterrupt = false;
    m_snapshotDirty = false;
    m_pendingEeTimerInterrupts = 0u;
    m_eeCycle = 0u;
    m_iopPendingEeCycles = 0u;
    m_deferredTimerCycles = 0u;
    m_sliceEndCycle = kDefaultTimeSliceCycles;
    m_stopRequested.store(false, std::memory_order_release);
    m_checkpointPending.store(false, std::memory_order_release);
    m_debugPublishCountdown = 0u;
    {
        std::lock_guard lock(m_eventMutex);
        m_events.clear();
        m_deadlines.clear();
        m_pendingInvocations.clear();
    }
    m_eventSequence = 0;
    m_invocationSequence = 0;
    m_vsyncTick = 0;
    m_vsyncFlagAddress = 0;
    m_vsyncTickAddress = 0;
    m_gsVSyncCallback = 0;
    m_gsVSyncCallbackGp = 0;
    m_gsVSyncCallbackSp = 0;
    m_runtime.memory().gs().vsyncTick.store(0u, std::memory_order_release);
    m_runtime.memory().resetEeTimers();

    GuestThread main{};
    main.id = kMainThreadId;
    main.context = mainContext;
    main.entry = mainContext.pc;
    // $sp is live execution state, not the stable initial stack descriptor
    // returned by ReferThreadStatus. SetupThread records that metadata.
    main.stack = 0u;
    main.gp = getRegU32(&mainContext, 28);
    main.initialPriority = 0;
    main.currentPriority = 0;
    main.status = EeThreadStatus::Ready;
    m_threads.emplace(main.id, std::move(main));
    m_readyQueues[0].push_back(kMainThreadId);
    m_readyMask[0] |= 1ull; // 优先级 0 就绪位图同步置位
    scheduleEvent(m_eeCycle + kVBlankPeriodCycles,
                  std::chrono::steady_clock::now() + kVBlankPeriod,
                  EeEvent{EeEventType::VBlankStart, 0, 0});
    publishSnapshot();
}

void EeScheduler::run()
{
    assertExecutor();
    m_running.store(true, std::memory_order_release);

    while (!m_stopRequested.load(std::memory_order_acquire))
    {
        // 快路径：无待处理事件/到期 deadline/定时器中断时跳过加锁与 steady_clock::now()
        if (!m_perfConfig.fastSched || hasPendingEventFast())
        {
            processPendingEvents();
        }
        if (m_stopRequested.load(std::memory_order_acquire)) [[unlikely]]
        {
            break;
        }

        if (m_currentThreadId == 0) [[unlikely]]
        {
            GuestThread *next = selectReady();
            if (!next && m_pendingInvocations.empty())
            {
                flushPendingTimers();
                copyMainContextToRuntime();
                publishIdleDebugContext();
                publishSnapshot();
                m_snapshotDirty = false;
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
                setCurrentThread(owner);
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
        if (running->resumeCompletion) [[unlikely]]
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
        if (m_debugPublishCountdown == 0u) [[unlikely]]
        {
            copyMainContextToRuntime();
            if (!m_perfConfig.fastSched || m_snapshotDirty)
            {
                publishSnapshot();
                m_snapshotDirty = false;
            }
            if (m_perfConfig.fastSched)
            {
                // 快路径下将调试寄存器采样与 4096 次分发周期对齐，避免每分发 4 次原子写
                publishDebugContext(context);
            }
            m_debugPublishCountdown = kDebugPublishDispatchInterval - 1u;
        }
        else
        {
            --m_debugPublishCountdown;
        }

        if (!m_perfConfig.fastSched)
        {
            publishDebugContext(context);
        }

        if (context.pc == 0u) [[unlikely]]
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
            setCurrentThread(nullptr);
            copyMainContextToRuntime();
            publishIdleDebugContext();
            publishSnapshot();
            m_snapshotDirty = false;
            continue;
        }

        if (!m_pendingInvocations.empty() && running->invocations.empty()) [[unlikely]]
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

        if (!m_runtime.hasFunction(context.pc)) [[unlikely]]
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
                setCurrentThread(nullptr);
            }
            continue;
        }
        PS2Runtime::RecompiledFunction function = m_runtime.lookupFunction(context.pc);

        if (checkpointDue(kGuestDispatchCycles)) [[unlikely]]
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

        // 快路径：函数返回后仅在有待处理事件或抢占请求时进入事件处理，省去 3 次锁与时钟查询
        if (!m_perfConfig.fastSched || hasPendingEventFast())
        {
            processPendingEvents();
        }
        if (m_rescheduleRequested && m_currentThreadId != 0) [[unlikely]]
        {
            GuestThread *preempted = currentThread();
            assert(preempted != nullptr);
            enqueueReady(*preempted, !m_timeSliceExpired);
            setCurrentThread(nullptr);
            m_rescheduleRequested = false;
            m_timeSliceExpired = false;
        }
    }

    flushPendingTimers();
    m_guestExecuting.store(false, std::memory_order_release);
    m_running.store(false, std::memory_order_release);
    copyMainContextToRuntime();
    publishSnapshot();
    m_snapshotDirty = false;
}

bool EeScheduler::checkpointDue(uint32_t cycles) noexcept
{
    advanceGuestCycles(cycles);
    if (m_iopPendingEeCycles >= kIopBatchEeCycles) [[unlikely]]
    {
        flushIopCycles();
    }

    if (m_checkpointPending.load(std::memory_order_acquire) ||
        m_stopRequested.load(std::memory_order_acquire)) [[unlikely]]
    {
        return true;
    }

    const uint64_t nextEventCycle = m_perfConfig.fastSched
                                        ? m_nextDeadlineCycle.load(std::memory_order_relaxed)
                                        : m_nextDeadlineCycle.load(std::memory_order_acquire);
    if (nextEventCycle != 0u && m_eeCycle >= nextEventCycle) [[unlikely]]
    {
        m_checkpointPending.store(true, std::memory_order_release);
        return true;
    }

    if (m_eeCycle < m_sliceEndCycle) [[likely]]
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

void EeScheduler::accountCycles(uint32_t cycles) noexcept
{
    advanceGuestCycles(cycles);
    flushPendingTimers();
    flushIopCycles();
}

void EeScheduler::advanceGuestCycles(uint32_t cycles) noexcept
{
    const uint64_t elapsed = std::max<uint64_t>(1u, cycles);
    m_eeCycle += elapsed;
    m_iopPendingEeCycles += elapsed;

    // 仅当 fastSched=true 且 checkpointStride > 1 时合并 advanceEeTimers；默认 stride=1 保持精确步进
    if (m_perfConfig.fastSched && m_perfConfig.checkpointStride > 1u)
    {
        m_deferredTimerCycles += elapsed;
        if (m_deferredTimerCycles >= m_timerAdvanceThreshold)
        {
            flushPendingTimers();
        }
        return;
    }

    m_pendingEeTimerInterrupts |= m_runtime.memory().advanceEeTimers(elapsed);
    if (m_pendingEeTimerInterrupts != 0u) [[unlikely]]
    {
        m_checkpointPending.store(true, std::memory_order_release);
    }
}
```

- **落点 3**：替换 `currentThread`、`enqueueReady`、`removeReady`、`selectReady`、`makeRunning`、`hasReadyAtOrAbovePriority`、`processPendingEvents`、`blockCurrent`、`applyPendingPreemption`、`exitCurrent`、`suspendThread`、`rotateReadyQueue`、`transferIfRequested` 中相关实现（并将高频 syscall 内的 `publishSnapshot()` 替换为 `maybePublishSnapshot()`）。

```cpp
GuestThread *EeScheduler::currentThread()
{
    return m_perfConfig.fastSched ? m_currentThreadPtr : thread(m_currentThreadId);
}

const GuestThread *EeScheduler::currentThread() const
{
    return m_perfConfig.fastSched ? m_currentThreadPtr : thread(m_currentThreadId);
}

void EeScheduler::enqueueReady(GuestThread &item, bool front)
{
    assert(item.currentPriority >= 0 && item.currentPriority < kPriorityCount);
    item.status = EeThreadStatus::Ready;
    const unsigned p = static_cast<unsigned>(item.currentPriority);
    auto &queue = m_readyQueues[p];
    if (front)
    {
        queue.push_front(item.id);
    }
    else
    {
        queue.push_back(item.id);
    }
    m_readyMask[p >> 6] |= (1ull << (p & 63u));
}

void EeScheduler::removeReady(GuestThread &item)
{
    if (item.status != EeThreadStatus::Ready)
    {
        return;
    }
    const unsigned p = static_cast<unsigned>(item.currentPriority);
    auto &queue = m_readyQueues[p];
    auto it = std::find(queue.begin(), queue.end(), item.id);
    assert(it != queue.end());
    queue.erase(it);
    if (queue.empty())
    {
        m_readyMask[p >> 6] &= ~(1ull << (p & 63u));
    }
}

GuestThread *EeScheduler::selectReady()
{
    if (m_perfConfig.fastSched)
    {
        // O(1) 位图查找最高优先级（数值最小）非空就绪队列，Haswell 上编译为 tzcnt/bsf
        int p = -1;
        if (m_readyMask[0] != 0u)
        {
            p = std::countr_zero(m_readyMask[0]);
        }
        else if (m_readyMask[1] != 0u)
        {
            p = 64 + std::countr_zero(m_readyMask[1]);
        }
        if (p < 0)
        {
            return nullptr;
        }
        auto &queue = m_readyQueues[static_cast<size_t>(p)];
        const int id = queue.front();
        queue.pop_front();
        if (queue.empty())
        {
            const unsigned up = static_cast<unsigned>(p);
            m_readyMask[up >> 6] &= ~(1ull << (up & 63u));
        }
        GuestThread *selected = thread(id);
        assert(selected != nullptr);
        assert(selected->status == EeThreadStatus::Ready);
        return selected;
    }

    for (size_t p = 0; p < m_readyQueues.size(); ++p)
    {
        auto &queue = m_readyQueues[p];
        if (queue.empty())
        {
            continue;
        }
        const int id = queue.front();
        queue.pop_front();
        if (queue.empty())
        {
            m_readyMask[p >> 6] &= ~(1ull << (p & 63u));
        }
        GuestThread *selected = thread(id);
        assert(selected != nullptr);
        assert(selected->status == EeThreadStatus::Ready);
        return selected;
    }
    return nullptr;
}

void EeScheduler::makeRunning(GuestThread &item)
{
    assert(m_currentThreadId == 0);
    assert(item.status == EeThreadStatus::Ready);
    item.status = EeThreadStatus::Running;
    setCurrentThread(&item);
    renewTimeSlice();
}

void EeScheduler::blockCurrent(EeWaitState wait)
{
    GuestThread *self = currentThread();
    assert(self != nullptr);
    self->wait = std::move(wait);
    self->status = self->suspendCount == 0 ? EeThreadStatus::Waiting : EeThreadStatus::WaitingSuspended;
    setCurrentThread(nullptr);
    maybePublishSnapshot();
    throw EeDispatcherTransfer{};
}

void EeScheduler::applyPendingPreemption()
{
    if (!m_rescheduleRequested)
    {
        return;
    }
    if (m_currentThreadId == 0)
    {
        m_rescheduleRequested = false;
        m_timeSliceExpired = false;
        return;
    }
    GuestThread *self = currentThread();
    assert(self != nullptr);
    enqueueReady(*self, !m_timeSliceExpired);
    setCurrentThread(nullptr);
    m_rescheduleRequested = false;
    m_timeSliceExpired = false;
}

void EeScheduler::processPendingEvents()
{
    assertExecutor();
    flushPendingTimers();
    processDueDeadlines();
    const uint32_t timerInterrupts = m_pendingEeTimerInterrupts;
    m_pendingEeTimerInterrupts = 0u;
    for (uint32_t timer = 0u; timer < 4u; ++timer)
    {
        if ((timerInterrupts & (1u << timer)) != 0u)
        {
            dispatchIrq(false, 9u + timer);
        }
    }
    std::deque<EeEvent> pending;
    {
        std::lock_guard lock(m_eventMutex);
        pending.swap(m_events);
    }
    for (const EeEvent &event : pending)
    {
        processEvent(event);
    }

    {
        std::lock_guard lock(m_eventMutex);
        const uint64_t nextEventCycle = m_nextDeadlineCycle.load(std::memory_order_acquire);
        const bool cycleEventDue = nextEventCycle != 0u && m_eeCycle >= nextEventCycle;
        const bool pendingWork = !m_events.empty() || cycleEventDue || m_stopRequested.load(std::memory_order_acquire);
        m_checkpointPending.store(pendingWork, std::memory_order_release);
    }
    applyPendingPreemption();
}

bool EeScheduler::hasReadyAtOrAbovePriority(int priority) const
{
    const int last = std::clamp(priority, 0, kPriorityCount - 1);
    if (m_perfConfig.fastSched)
    {
        // O(1) 位掩码检测 [0..last] 区间内是否存在就绪线程
        if (last < 64)
        {
            const uint64_t mask0 = (last == 63) ? ~0ull : ((1ull << (last + 1)) - 1ull);
            return (m_readyMask[0] & mask0) != 0u;
        }
        if (m_readyMask[0] != 0u)
        {
            return true;
        }
        const int hi = last - 64;
        const uint64_t mask1 = (hi == 63) ? ~0ull : ((1ull << (hi + 1)) - 1ull);
        return (m_readyMask[1] & mask1) != 0u;
    }

    for (int p = 0; p <= last; ++p)
    {
        if (!m_readyQueues[static_cast<size_t>(p)].empty())
        {
            return true;
        }
    }
    return false;
}
```

> 同步落点清单（同一 `EeScheduler.cpp` 文件内）：
> - 将 `exitCurrent`、`suspendThread`（Running 分支）、`rotateReadyQueue`（self 分支）、`transferIfRequested` 中的 `m_currentThreadId = 0;` 统一替换为 `setCurrentThread(nullptr);`。
> - 将高频内核调用 `startThread`、`exitCurrent`、`suspendThread`、`resumeThread`、`wakeupThread`、`cancelWakeup`、`changePriority`、`rotateReadyQueue`、`releaseWait`、`transferIfRequested`、`signalSemaphore`、`pollSemaphore`、`waitSemaphore`、`setEventFlag`、`clearEventFlag`、`pollEventFlag`、`waitEventFlag`、`invokeCurrent`、`invokeCurrentSequence`、`completeVSync`、`completeExternalWait` 末尾的 `publishSnapshot();` 统一替换为 `maybePublishSnapshot();`。

---

### ② R5900 翻译/发射热路径分析与可落地补丁

#### 1. Translator 与 Emitter 重复计算与冗余发射清单

- **`special_translator.cpp`**：
  - 除 `SPECIAL_SLL` 外，23 条无副作用指令未消除 `rd == 0` 死写；未在翻译期折叠 `ADDU/OR/DADDU` 与 `$0` 的寄存器搬移、`XOR/SUBU/DSUBU/SLT/SLTU` 同源归零、`sa == 0` 恒等移位、`DSLL32/DSRL32/DSRA32` 的 `32 + inst.sa` 常量。
  - `SPECIAL_DIVU` 重复展开 `GPR_U32(ctx, rs)` 3 次。
  - `SPECIAL_DADD`/`SPECIAL_DSUB` 存在 **C++ 有符号 64 位溢出 UB**；所有溢出与 Trap 分支缺少 `[[unlikely]]`。
- **`mmi_translator.cpp`**：
  - `MMI_MFHI1`/`MMI_MFLO1`/`MMI_PLZCW` 及 6 条向量移位 `MMI_PSLLH/PSRLH/PSRAH/PSLLW/PSRLW/PSRAW` 未消除 `rd == 0` 死写；`sa == 0`（或 `sa & 0xF == 0`）仍发射 SSE 移位内建函数；`MMI_DIVU1` 重复求值 `GPR_U32(ctx, rs)` 3 次。
- **`fpu_translator.cpp`**：
  - `COP1_MF`/`COP1_CF` 未消除 `ft == 0` 死写；`COP1_S_MOV` 未消除 `fd == fs` 自拷贝；`COP1_S_DIV` 除零标志分支缺 `[[unlikely]]`；14 条 `COP1_S_C_*` 比较指令用三目运算符写 `ctx->fcr31`，改用无分支位运算 `(ctx->fcr31 & ~0x800000u) | (static_cast<uint32_t>(cond) << 23)` 可消除 Haswell 分支预测惩罚。
- **`cop0_translator.cpp`**：
  - `COP0_MF` 未消除 `rt == 0` 死写；`COP0_CO` 重复调用 `FUNCTION(inst.raw)` 而非复用 `inst.function`；`COP0_CO_ERET` 的 `ERL` 罕见分支缺 `[[unlikely]]`。
- **`function_table_emitter.cpp`**：
  - 当前在 `GeneratedFunctionTableInitializer()` 构造函数体内为每个函数/恢复点发射一条赋值语句，当函数量上万时编译期优化器膨胀明显；开启 `PS2_RECOMP_COMPACT_FUNC_TABLE_INIT=1`（或 `PS2_RECOMP_OPT_FAST_CODEGEN=1`）后，改为在 `.rdata` 生成 `static constexpr` 紧凑 `{slot, fn}` 表并用 4 行循环初始化，完全保留外部 ABI 符号（`g_ps2RecompiledFunctionTableBase`/`End`/`SlotCount`/`Table`）。
  - **缺失目标回填与缓存键（基于当前源码可见部分）**：当前函数表以 4 字节对齐槽位 `(pc - tableBase) >> 2` 直接寻址，静态表一旦固定，`EeScheduler::run()` 遇到 `!m_runtime.hasFunction(context.pc)` 直接走 `reportMissingFunction` 并终止线程，不存在运行时回填或重翻译缓存键。若后续接入动态覆盖层/重翻译，需以 `(guest_pc, code_hash_or_generation)` 为键并在写保护/自修改代码页失效时增量更新槽位。

#### 2. 翻译质量审计（分支延迟槽 / 链接寄存器 / 寄存器绕道 / 溢出恢复）

基于已提供的源码逐字核查（未提供 `function_emitter.cpp` / `instruction_translator.cpp` / `r5900_decoder.cpp` 原文，涉及文件外部分仅标注待核查项，不做臆断）：
1. **已确认缺陷 — `SPECIAL_DADD` / `SPECIAL_DSUB` 有符号溢出 UB**：`int64_t r = a + b;` 溢出本身是 C++ UB，`-O2` 下溢出异常检测可能被静默删除；须改用 `uint64_t` 运算后转 `int64_t`。
2. **存疑项 — 异常/Trap 后控制流未 `return`**：`SPECIAL_ADD/SUB/DADD/DSUB` 调用 `runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW)` 以及 `SPECIAL_T*` / `SPECIAL_BREAK` 调用 `handleTrap`/`handleBreak` 后未发射 `return;`。若运行时实现未抛出 `EeDispatcherTransfer` 而是仅修改 `ctx->pc`，代码会继续向下执行后续指令。**回退判据**：若异常处理器非 `[[noreturn]]`，必须回退或补全 `return;`。
3. **存疑项 — `SPECIAL_SYSCALL` 位于分支延迟槽**：`special_translator.cpp` 硬编码 `ctx->pc = inst.address + 4u;`。若 `SYSCALL` 位于分支延迟槽内且分支已跳转，将覆盖正确目标地址（需在 `function_emitter.cpp` 核查延迟槽发射顺序）。
4. **存疑项 — `COP0_CO_EI` 延迟中断触发**：`cop0_translator.cpp` 中 `EI` 仅执行 `ctx->cop0_status |= 0x10000;`，未通知调度器检查待决 IRQ，若中断在 `DI` 期间被挂起，会推迟到下一次 `checkpointDue` 才响应。
5. **性能损耗 — `m_resumeEntryTargetsByOwner` 恢复点分发**：`function_table_emitter.cpp` 将所有 mid-function resume 目标重新映射到 `ownerName`，意味着每次从子调用/syscall 恢复都需经过 `EeScheduler::run()` -> `lookupFunction` -> 函数入口 `switch(ctx->pc)`，在深调用链或高频短函数下是主要间接跳转热点。
6. **存疑项 — `COP1_S_MAX` / `COP1_S_MIN` 负零语义**：`std::max(-0.0f, +0.0f)` 返回 `-0.0f`，若游戏依赖 R5900 硬件特定零符号比较结果，需对照硬件测试并视情况回退到专用 helper。

#### 补丁 3：`ps2xRecomp/src/lib/special_translator.cpp`（完整文件）

=== FILE: ps2xRecomp/src/lib/special_translator.cpp ===
```cpp
#include "ps2recomp/Translators/special_translator.h"
#include "ps2recomp/code_generator.h"
#include "ps2recomp/codegen_helpers.h"
#include "ps2recomp/instructions.h"
#include "ps2recomp/types.h"

#include <cmath>
#include <cstdlib>
#include <fmt/format.h>
#include <sstream>

namespace ps2recomp
{
    namespace
    {
        // 读取重编译优化开关 PS2_RECOMP_OPT_FAST_CODEGEN（默认 0，未开启时旧路径零改动）
        bool isFastCodegenEnabled() noexcept
        {
            static const bool enabled = []() noexcept
            {
                const char *env = std::getenv("PS2_RECOMP_OPT_FAST_CODEGEN");
                return env != nullptr && env[0] == '1' && env[1] == '\0';
            }();
            return enabled;
        }
    }

    SpecialTranslator::SpecialTranslator(CodeGenerator &codeGenerator)
        : m_codeGenerator(codeGenerator)
    {
    }

    std::string SpecialTranslator::translate(const Instruction &inst)
    {
        const bool fast = isFastCodegenEnabled();

        switch (inst.function)
        {
        case SPECIAL_SLL:
            if (inst.rd == 0 && inst.rt == 0 && inst.sa == 0)
                return "// NOP";
            if (inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SLL32(GPR_U32(ctx, {}), {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_SRL:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SRL32(GPR_U32(ctx, {}), {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_SRA:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_S32(ctx, {}, SRA32(GPR_S32(ctx, {}), {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_SLLV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SLL32(GPR_U32(ctx, {}), GPR_U32(ctx, {}) & 0x1F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_SRLV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SRL32(GPR_U32(ctx, {}), GPR_U32(ctx, {}) & 0x1F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_SRAV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_S32(ctx, {}, SRA32(GPR_S32(ctx, {}), GPR_U32(ctx, {}) & 0x1F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_JR:
            return fmt::format("// JR ${} - Handled by branch logic", inst.rs);
        case SPECIAL_JALR:
            return fmt::format("// JALR ${}, ${} - Handled by branch logic", inst.rd, inst.rs);
        case SPECIAL_SYSCALL:
            return fmt::format("ctx->pc = 0x{:X}u;\nruntime->handleSyscall(rdram, ctx, 0x{:X}u);",
                               inst.address + 4u,
                               (inst.raw >> 6) & 0xFFFFFu);
        case SPECIAL_BREAK:
            return fmt::format("runtime->handleBreak(rdram, ctx);");
        case SPECIAL_SYNC:
            return "// SYNC instruction - memory barrier\n// In recompiled code, we don't need explicit memory barriers";
        case SPECIAL_MFHI:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, ctx->hi);", inst.rd);
        case SPECIAL_MTHI:
            return fmt::format("ctx->hi = GPR_U64(ctx, {});", inst.rs);
        case SPECIAL_MFLO:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, ctx->lo);", inst.rd);
        case SPECIAL_MTLO:
            return fmt::format("ctx->lo = GPR_U64(ctx, {});", inst.rs);
        case SPECIAL_MULT:
            if (inst.rd != 0)
            {
                return fmt::format("{{ int64_t result = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); ctx->lo = (uint64_t)(int64_t)(int32_t)result; ctx->hi = (uint64_t)(int64_t)(int32_t)(result >> 32); SET_GPR_S32(ctx, {}, (int32_t)result); }}", inst.rs, inst.rt, inst.rd);
            }
            return fmt::format("{{ int64_t result = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); ctx->lo = (uint64_t)(int64_t)(int32_t)result; ctx->hi = (uint64_t)(int64_t)(int32_t)(result >> 32); }}", inst.rs, inst.rt);
        case SPECIAL_MULTU:
            if (inst.rd != 0)
            {
                return fmt::format("{{ uint64_t result = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); ctx->lo = (uint64_t)(int64_t)(int32_t)result; ctx->hi = (uint64_t)(int64_t)(int32_t)(result >> 32); SET_GPR_S32(ctx, {}, (int32_t)result); }}", inst.rs, inst.rt, inst.rd);
            }
            return fmt::format("{{ uint64_t result = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); ctx->lo = (uint64_t)(int64_t)(int32_t)result; ctx->hi = (uint64_t)(int64_t)(int32_t)(result >> 32); }}", inst.rs, inst.rt);
        case SPECIAL_DIV:
            return fmt::format("{{ int32_t divisor = GPR_S32(ctx, {}); "
                               "   int32_t dividend = GPR_S32(ctx, {}); "
                               "   if (divisor != 0) {{ "
                               "       if (divisor == -1 && dividend == INT32_MIN) {{ "
                               "           ctx->lo = (uint64_t)(int64_t)INT32_MIN; ctx->hi = 0; "
                               "       }} else {{ "
                               "           ctx->lo = (uint64_t)(int64_t)(dividend / divisor); "
                               "           ctx->hi = (uint64_t)(int64_t)(dividend % divisor); "
                               "       }} "
                               "   }} else {{ "
                               "       ctx->lo = (dividend < 0) ? 1ull : 0xFFFFFFFFFFFFFFFFull; ctx->hi = (uint64_t)(int64_t)dividend; "
                               "   }} }}",
                               inst.rt, inst.rs);
        case SPECIAL_DIVU:
            if (fast)
            {
                // 缓存 dividend 避免 3 次重复展开 GPR_U32(ctx, rs)
                return fmt::format("{{ uint32_t divisor = GPR_U32(ctx, {}); uint32_t dividend = GPR_U32(ctx, {}); "
                                   "if (divisor != 0) [[likely]] {{ ctx->lo = (uint64_t)(int64_t)(int32_t)(dividend / divisor); ctx->hi = (uint64_t)(int64_t)(int32_t)(dividend % divisor); }} "
                                   "else {{ ctx->lo = 0xFFFFFFFFFFFFFFFFull; ctx->hi = (uint64_t)(int64_t)(int32_t)dividend; }} }}",
                                   inst.rt, inst.rs);
            }
            return fmt::format("{{ uint32_t divisor = GPR_U32(ctx, {}); if (divisor != 0) {{ ctx->lo = (uint64_t)(int64_t)(int32_t)(GPR_U32(ctx, {}) / divisor); ctx->hi = (uint64_t)(int64_t)(int32_t)(GPR_U32(ctx, {}) % divisor); }} else {{ ctx->lo = 0xFFFFFFFFFFFFFFFFull; ctx->hi = (uint64_t)(int64_t)(int32_t)GPR_U32(ctx,{}); }} }}", inst.rt, inst.rs, inst.rs, inst.rs);
        case SPECIAL_ADD:
            if (fast)
            {
                return fmt::format(
                    "{{ "
                    "    int32_t rs_val = GPR_S32(ctx, {}); "
                    "    int32_t rt_val = GPR_S32(ctx, {}); "
                    "    int64_t result = (int64_t)rs_val + (int64_t)rt_val; "
                    "    if (result > INT32_MAX || result < INT32_MIN) [[unlikely]] {{ "
                    "        runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                    "    }} else {{ "
                    "        SET_GPR_S32(ctx, {}, (int32_t)result); "
                    "    }} "
                    "}}",
                    inst.rs, inst.rt, inst.rd);
            }
            return fmt::format(
                "{{ "
                "    int32_t rs_val = GPR_S32(ctx, {}); "
                "    int32_t rt_val = GPR_S32(ctx, {}); "
                "    int64_t result = (int64_t)rs_val + (int64_t)rt_val; "
                "    if (result > INT32_MAX || result < INT32_MIN) {{ "
                "        runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                "    }} else {{ "
                "        SET_GPR_S32(ctx, {}, (int32_t)result); "
                "    }} "
                "}}",
                inst.rs, inst.rt, inst.rd);
        case SPECIAL_ADDU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                // 翻译期折叠常见 MIPS move 惯用法：addu rd, rs, $0 / addu rd, $0, rt
                if (inst.rs == 0 && inst.rt == 0)
                    return fmt::format("SET_GPR_S32(ctx, {}, 0);", inst.rd);
                if (inst.rt == 0)
                    return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rs);
                if (inst.rs == 0)
                    return fmt::format("SET_GPR_S32(ctx, {}, GPR_S32(ctx, {}));", inst.rd, inst.rt);
            }
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ADD32(GPR_U32(ctx, {}), GPR_U32(ctx, {})));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_SUB:
            if (fast)
            {
                return fmt::format(
                    "{{ uint32_t tmp; bool ov; "
                    "SUB32_OV(GPR_U32(ctx, {}), GPR_U32(ctx, {}), tmp, ov); "
                    "if (ov) [[unlikely]] runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                    "else SET_GPR_S32(ctx, {}, (int32_t)tmp); }}",
                    inst.rs, inst.rt, inst.rd);
            }
            return fmt::format(
                "{{ uint32_t tmp; bool ov; "
                "SUB32_OV(GPR_U32(ctx, {}), GPR_U32(ctx, {}), tmp, ov); "
                "if (ov) runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                "else SET_GPR_S32(ctx, {}, (int32_t)tmp); }}",
                inst.rs, inst.rt, inst.rd);
        case SPECIAL_SUBU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_S32(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)SUB32(GPR_U32(ctx, {}), GPR_U32(ctx, {})));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_AND:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == 0 || inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rs);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) & GPR_U64(ctx, {}));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_OR:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                // 翻译期折叠 64 位 move 惯用法：or rd, rs, $0 / or rd, $0, rt
                if (inst.rs == 0 && inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
                if (inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rs);
                if (inst.rs == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rt);
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rs);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) | GPR_U64(ctx, {}));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_XOR:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) ^ GPR_U64(ctx, {}));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_NOR:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, ~(GPR_U64(ctx, {}) | GPR_U64(ctx, {})));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_SLT:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, ((int64_t)GPR_S64(ctx, {}) < (int64_t)GPR_S64(ctx, {})) ? 1 : 0);", inst.rd, inst.rs, inst.rt);
        case SPECIAL_SLTU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, ((uint64_t)GPR_U64(ctx, {}) < (uint64_t)GPR_U64(ctx, {})) ? 1 : 0);", inst.rd, inst.rs, inst.rt);
        // MOVZ/MOVN move the low 64 bits of rs; the upper 64 bits of rd are left unchanged.
        case SPECIAL_MOVZ:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("if (GPR_U64(ctx, {}) == 0) SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rt, inst.rd, inst.rs);
        case SPECIAL_MOVN:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("if (GPR_U64(ctx, {}) != 0) SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rt, inst.rd, inst.rs);
        case SPECIAL_MFSA:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U32(ctx, {}, ctx->sa);", inst.rd);
        case SPECIAL_MTSA:
            return fmt::format("ctx->sa = GPR_U32(ctx, {}) & 0x7F;", inst.rs);
        case SPECIAL_DADD:
            if (fast)
            {
                // 使用无符号 64 位加法避免 C++ 有符号溢出 UB 导致 -O2 消除溢出检测
                return fmt::format(
                    "{{ int64_t a = (int64_t)GPR_S64(ctx, {}); "
                    "int64_t b = (int64_t)GPR_S64(ctx, {}); "
                    "int64_t r = (int64_t)((uint64_t)a + (uint64_t)b); "
                    "if (((a ^ b) >= 0) && ((a ^ r) < 0)) [[unlikely]] runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                    "else SET_GPR_S64(ctx, {}, r); }}",
                    inst.rs, inst.rt, inst.rd);
            }
            return fmt::format(
                "{{ int64_t a = (int64_t)GPR_S64(ctx, {}); "
                "int64_t b = (int64_t)GPR_S64(ctx, {}); "
                "int64_t r = a + b; "
                "if (((a ^ b) >= 0) && ((a ^ r) < 0)) runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                "else SET_GPR_S64(ctx, {}, r); }}",
                inst.rs, inst.rt, inst.rd);
        case SPECIAL_DADDU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == 0 && inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
                if (inst.rt == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rs);
                if (inst.rs == 0)
                    return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rt);
            }
            return fmt::format(
                "SET_GPR_U64(ctx, {}, (uint64_t)GPR_U64(ctx, {}) + (uint64_t)GPR_U64(ctx, {}));",
                inst.rd, inst.rs, inst.rt);
        case SPECIAL_DSUB:
            if (fast)
            {
                // 使用无符号 64 位减法避免 C++ 有符号溢出 UB 导致 -O2 消除溢出检测
                return fmt::format(
                    "{{ int64_t a = (int64_t)GPR_S64(ctx, {}); "
                    "int64_t b = (int64_t)GPR_S64(ctx, {}); "
                    "int64_t r = (int64_t)((uint64_t)a - (uint64_t)b); "
                    "if (((a ^ b) < 0) && ((a ^ r) < 0)) [[unlikely]] runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                    "else SET_GPR_S64(ctx, {}, r); }}",
                    inst.rs, inst.rt, inst.rd);
            }
            return fmt::format(
                "{{ int64_t a = (int64_t)GPR_S64(ctx, {}); "
                "int64_t b = (int64_t)GPR_S64(ctx, {}); "
                "int64_t r = a - b; "
                "if (((a ^ b) < 0) && ((a ^ r) < 0)) runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); "
                "else SET_GPR_S64(ctx, {}, r); }}",
                inst.rs, inst.rt, inst.rd);
        case SPECIAL_DSUBU:
            if (fast)
            {
                if (inst.rd == 0)
                    return "";
                if (inst.rs == inst.rt)
                    return fmt::format("SET_GPR_U64(ctx, {}, 0);", inst.rd);
            }
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) - GPR_U64(ctx, {}));", inst.rd, inst.rs, inst.rt);
        case SPECIAL_DSLL:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) << {});", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSRL:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) >> {});", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSRA:
            if (fast && inst.rd == 0)
                return "";
            if (fast && inst.sa == 0)
                return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}));", inst.rd, inst.rt);
            return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}) >> {});", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSLLV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) << (GPR_U32(ctx, {}) & 0x3F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_DSRLV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) >> (GPR_U32(ctx, {}) & 0x3F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_DSRAV:
            if (fast && inst.rd == 0)
                return "";
            return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}) >> (GPR_U32(ctx, {}) & 0x3F));", inst.rd, inst.rt, inst.rs);
        case SPECIAL_DSLL32:
            if (fast && inst.rd == 0)
                return "";
            if (fast)
                return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) << {});", inst.rd, inst.rt, 32u + inst.sa);
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) << (32 + {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSRL32:
            if (fast && inst.rd == 0)
                return "";
            if (fast)
                return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) >> {});", inst.rd, inst.rt, 32u + inst.sa);
            return fmt::format("SET_GPR_U64(ctx, {}, GPR_U64(ctx, {}) >> (32 + {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_DSRA32:
            if (fast && inst.rd == 0)
                return "";
            if (fast)
                return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}) >> {});", inst.rd, inst.rt, 32u + inst.sa);
            return fmt::format("SET_GPR_S64(ctx, {}, GPR_S64(ctx, {}) >> (32 + {}));", inst.rd, inst.rt, inst.sa);
        case SPECIAL_TGE:
            return fmt::format("if (GPR_S64(ctx, {}) >= GPR_S64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TGEU:
            return fmt::format("if (GPR_U64(ctx, {}) >= GPR_U64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TLT:
            return fmt::format("if (GPR_S64(ctx, {}) < GPR_S64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TLTU:
            return fmt::format("if (GPR_U64(ctx, {}) < GPR_U64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TEQ:
            return fmt::format("if (GPR_U64(ctx, {}) == GPR_U64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        case SPECIAL_TNE:
            return fmt::format("if (GPR_U64(ctx, {}) != GPR_U64(ctx, {})){} {{ runtime->handleTrap(rdram, ctx); }}", inst.rs, inst.rt, fast ? " [[unlikely]]" : "");
        default:
            return m_codeGenerator.emitUnhandledInstruction(inst, fmt::format("Unhandled SPECIAL instruction: 0x{:X}", inst.function));
        }
    }

}
```

#### 补丁 4：`ps2xRecomp/src/lib/mmi_translator.cpp`（完整文件）

=== FILE: ps2xRecomp/src/lib/mmi_translator.cpp ===
```cpp
#include "ps2recomp/Translators/mmi_translator.h"
#include "ps2recomp/code_generator.h"
#include "ps2recomp/codegen_helpers.h"
#include "ps2recomp/instructions.h"
#include "ps2recomp/types.h"

#include <cmath>
#include <cstdlib>
#include <fmt/format.h>
#include <sstream>

namespace ps2recomp
{
    namespace
    {
        bool isFastCodegenEnabled() noexcept
        {
            static const bool enabled = []() noexcept
            {
                const char *env = std::getenv("PS2_RECOMP_OPT_FAST_CODEGEN");
                return env != nullptr && env[0] == '1' && env[1] == '\0';
            }();
            return enabled;
        }
    }

    MmiTranslator::MmiTranslator(CodeGenerator &codeGenerator)
        : m_codeGenerator(codeGenerator)
    {
    }

    std::string MmiTranslator::translate(const Instruction &inst)
    {
        const bool fast = isFastCodegenEnabled();
        uint32_t function = inst.function;
        uint8_t rs = inst.rs;
        uint8_t rt = inst.rt;
        uint8_t rd = inst.rd;
        uint8_t sa = inst.sa;
        switch (function)
        {
        case MMI_MFHI1:
            if (fast && rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, ctx->hi1);", rd);
        case MMI_MTHI1:
            return fmt::format("ctx->hi1 = GPR_U64(ctx, {});", rs);
        case MMI_MFLO1:
            if (fast && rd == 0)
                return "";
            return fmt::format("SET_GPR_U64(ctx, {}, ctx->lo1);", rd);
        case MMI_MTLO1:
            return fmt::format("ctx->lo1 = GPR_U64(ctx, {});", rs);
        case MMI_MULT1:
            if (rd != 0)
            {
                return fmt::format("{{ int64_t result = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); ctx->lo1 = (uint64_t)(int64_t)(int32_t)result; ctx->hi1 = (uint64_t)(int64_t)(int32_t)(result >> 32); SET_GPR_S32(ctx, {}, (int32_t)result); }}", rs, rt, rd);
            }
            return fmt::format("{{ int64_t result = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); ctx->lo1 = (uint64_t)(int64_t)(int32_t)result; ctx->hi1 = (uint64_t)(int64_t)(int32_t)(result >> 32); }}", rs, rt);
        case MMI_MULTU1:
            if (rd != 0)
            {
                return fmt::format("{{ uint64_t result = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); ctx->lo1 = (uint64_t)(int64_t)(int32_t)result; ctx->hi1 = (uint64_t)(int64_t)(int32_t)(result >> 32); SET_GPR_S32(ctx, {}, (int32_t)result); }}", rs, rt, rd);
            }
            return fmt::format("{{ uint64_t result = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); ctx->lo1 = (uint64_t)(int64_t)(int32_t)result; ctx->hi1 = (uint64_t)(int64_t)(int32_t)(result >> 32); }}", rs, rt);
        case MMI_DIV1:
            return fmt::format("{{ int32_t divisor = GPR_S32(ctx, {}); "
                               "int32_t dividend = GPR_S32(ctx, {}); "
                               "if (divisor != 0) {{ "
                               "    if (divisor == -1 && dividend == INT32_MIN) {{ "
                               "        ctx->lo1 = (uint64_t)(int64_t)INT32_MIN; ctx->hi1 = 0; "
                               "    }} else {{ "
                               "        ctx->lo1 = (uint64_t)(int64_t)(dividend / divisor); "
                               "        ctx->hi1 = (uint64_t)(int64_t)(dividend % divisor); "
                               "    }} "
                               "}} else {{ "
                               "    ctx->lo1 = (dividend < 0) ? 1ull : 0xFFFFFFFFFFFFFFFFull; ctx->hi1 = (uint64_t)(int64_t)dividend; "
                               "}} }}",
                               rt, rs);
        case MMI_DIVU1:
            if (fast)
            {
                // 缓存 dividend，避免 3 次重复宏求值
                return fmt::format("{{ uint32_t divisor = GPR_U32(ctx, {}); uint32_t dividend = GPR_U32(ctx, {}); "
                                   "if (divisor != 0) [[likely]] {{ ctx->lo1 = (uint64_t)(int64_t)(int32_t)(dividend / divisor); ctx->hi1 = (uint64_t)(int64_t)(int32_t)(dividend % divisor); }} "
                                   "else {{ ctx->lo1 = 0xFFFFFFFFFFFFFFFFull; ctx->hi1 = (uint64_t)(int64_t)(int32_t)dividend; }} }}",
                                   rt, rs);
            }
            return fmt::format("{{ uint32_t divisor = GPR_U32(ctx, {}); if (divisor != 0) {{ ctx->lo1 = (uint64_t)(int64_t)(int32_t)(GPR_U32(ctx, {}) / divisor); ctx->hi1 = (uint64_t)(int64_t)(int32_t)(GPR_U32(ctx, {}) % divisor); }} else {{ ctx->lo1=0xFFFFFFFFFFFFFFFFull; ctx->hi1=(uint64_t)(int64_t)(int32_t)GPR_U32(ctx,{}); }} }}", rt, rs, rs, rs);
        case MMI_MADD:
            if (rd != 0)
            {
                return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi, ctx->lo); int64_t prod = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); int64_t result = acc + prod; ctx->lo = Ps2SignExt32ToU64((uint32_t)result); ctx->hi = Ps2SignExt32ToU64((uint32_t)(result >> 32)); SET_GPR_S32(ctx, {}, (int32_t)result); }}", rs, rt, rd);
            }
            return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi, ctx->lo); int64_t prod = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); int64_t result = acc + prod; ctx->lo = Ps2SignExt32ToU64((uint32_t)result); ctx->hi = Ps2SignExt32ToU64((uint32_t)(result >> 32)); }}", rs, rt);
        case MMI_MADDU:
            if (rd != 0)
            {
                return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi, ctx->lo); uint64_t prod = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); uint64_t result = acc + prod; ctx->lo = Ps2SignExt32ToU64((uint32_t)result); ctx->hi = Ps2SignExt32ToU64((uint32_t)(result >> 32)); SET_GPR_S32(ctx, {}, (int32_t)result); }}", rs, rt, rd);
            }
            return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi, ctx->lo); uint64_t prod = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); uint64_t result = acc + prod; ctx->lo = Ps2SignExt32ToU64((uint32_t)result); ctx->hi = Ps2SignExt32ToU64((uint32_t)(result >> 32)); }}", rs, rt);
        case MMI_MSUB:
            if (rd != 0)
            {
                return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi, ctx->lo); int64_t prod = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); int64_t result = acc - prod; ctx->lo = Ps2SignExt32ToU64((uint32_t)result); ctx->hi = Ps2SignExt32ToU64((uint32_t)(result >> 32)); SET_GPR_S32(ctx, {}, (int32_t)result); }}", rs, rt, rd);
            }
            return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi, ctx->lo); int64_t prod = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); int64_t result = acc - prod; ctx->lo = Ps2SignExt32ToU64((uint32_t)result); ctx->hi = Ps2SignExt32ToU64((uint32_t)(result >> 32)); }}", rs, rt);
        case MMI_MSUBU:
            if (rd != 0)
            {
                return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi, ctx->lo); uint64_t prod = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); uint64_t result = acc - prod; ctx->lo = Ps2SignExt32ToU64((uint32_t)result); ctx->hi = Ps2SignExt32ToU64((uint32_t)(result >> 32)); SET_GPR_S32(ctx, {}, (int32_t)result); }}", rs, rt, rd);
            }
            return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi, ctx->lo); uint64_t prod = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); uint64_t result = acc - prod; ctx->lo = Ps2SignExt32ToU64((uint32_t)result); ctx->hi = Ps2SignExt32ToU64((uint32_t)(result >> 32)); }}", rs, rt);
        case MMI_MADD1:
            if (rd != 0)
            {
                return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi1, ctx->lo1); int64_t prod = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); int64_t result = acc + prod; ctx->lo1 = Ps2SignExt32ToU64((uint32_t)result); ctx->hi1 = Ps2SignExt32ToU64((uint32_t)(result >> 32)); SET_GPR_S32(ctx, {}, (int32_t)result); }}", rs, rt, rd);
            }
            return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi1, ctx->lo1); int64_t prod = (int64_t)GPR_S32(ctx, {}) * (int64_t)GPR_S32(ctx, {}); int64_t result = acc + prod; ctx->lo1 = Ps2SignExt32ToU64((uint32_t)result); ctx->hi1 = Ps2SignExt32ToU64((uint32_t)(result >> 32)); }}", rs, rt);
        case MMI_MADDU1:
            if (rd != 0)
            {
                return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi1, ctx->lo1); uint64_t prod = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); uint64_t result = acc + prod; ctx->lo1 = Ps2SignExt32ToU64((uint32_t)result); ctx->hi1 = Ps2SignExt32ToU64((uint32_t)(result >> 32)); SET_GPR_S32(ctx, {}, (int32_t)result); }}", rs, rt, rd);
            }
            return fmt::format("{{ uint64_t acc = Ps2HiLoToU64(ctx->hi1, ctx->lo1); uint64_t prod = (uint64_t)GPR_U32(ctx, {}) * (uint64_t)GPR_U32(ctx, {}); uint64_t result = acc + prod; ctx->lo1 = Ps2SignExt32ToU64((uint32_t)result); ctx->hi1 = Ps2SignExt32ToU64((uint32_t)(result >> 32)); }}", rs, rt);
        case MMI_PLZCW:
            if (fast && rd == 0)
                return "";
            return fmt::format(
                "{{ "
                "uint64_t v = GPR_U64(ctx, {}); "
                "uint32_t lo = (uint32_t)(v & 0xFFFFFFFFu); "
                "uint32_t hi = (uint32_t)(v >> 32); "
                "uint64_t out = ((uint64_t)ps2_plzcw32(hi) << 32) | (uint64_t)ps2_plzcw32(lo); "
                "SET_GPR_U64(ctx, {}, out); "
                "}}",
                rs, rd);
        // EE halfword shifts use sa[3:0]; SSE zeroes/sign-fills counts above 15.
        case MMI_PSLLH:
            if (fast && rd == 0)
                return "";
            if (fast && (sa & 0xF) == 0)
                return fmt::format("SET_GPR_VEC(ctx, {}, GPR_VEC(ctx, {}));", rd, rt);
            return fmt::format("SET_GPR_VEC(ctx, {}, _mm_slli_epi16(GPR_VEC(ctx, {}), {}));", rd, rt, sa & 0xF);
        case MMI_PSRLH:
            if (fast && rd == 0)
                return "";
            if (fast && (sa & 0xF) == 0)
                return fmt::format("SET_GPR_VEC(ctx, {}, GPR_VEC(ctx, {}));", rd, rt);
            return fmt::format("SET_GPR_VEC(ctx, {}, _mm_srli_epi16(GPR_VEC(ctx, {}), {}));", rd, rt, sa & 0xF);
        case MMI_PSRAH:
            if (fast && rd == 0)
                return "";
            if (fast && (sa & 0xF) == 0)
                return fmt::format("SET_GPR_VEC(ctx, {}, GPR_VEC(ctx, {}));", rd, rt);
            return fmt::format("SET_GPR_VEC(ctx, {}, _mm_srai_epi16(GPR_VEC(ctx, {}), {}));", rd, rt, sa & 0xF);
        case MMI_PSLLW:
            if (fast && rd == 0)
                return "";
            if (fast && sa == 0)
                return fmt::format("SET_GPR_VEC(ctx, {}, GPR_VEC(ctx, {}));", rd, rt);
            return fmt::format("SET_GPR_VEC(ctx, {}, _mm_slli_epi32(GPR_VEC(ctx, {}), {}));", rd, rt, sa);
        case MMI_PSRLW:
            if (fast && rd == 0)
                return "";
            if (fast && sa == 0)
                return fmt::format("SET_GPR_VEC(ctx, {}, GPR_VEC(ctx, {}));", rd, rt);
            return fmt::format("SET_GPR_VEC(ctx, {}, _mm_srli_epi32(GPR_VEC(ctx, {}), {}));", rd, rt, sa);
        case MMI_PSRAW:
            if (fast && rd == 0)
                return "";
            if (fast && sa == 0)
                return fmt::format("SET_GPR_VEC(ctx, {}, GPR_VEC(ctx, {}));", rd, rt);
            return fmt::format("SET_GPR_VEC(ctx, {}, _mm_srai_epi32(GPR_VEC(ctx, {}), {}));", rd, rt, sa);
        case MMI_MMI0:
            return m_codeGenerator.translateMMI0Instruction(inst);
        case MMI_MMI1:
            return m_codeGenerator.translateMMI1Instruction(inst);
        case MMI_MMI2:
            return m_codeGenerator.translateMMI2Instruction(inst);
        case MMI_MMI3:
            return m_codeGenerator.translateMMI3Instruction(inst);
        case MMI_PMFHL:
            return m_codeGenerator.translatePMFHLInstruction(inst);
        case MMI_PMTHL:
            return m_codeGenerator.translatePMTHLInstruction(inst);
        default:
            return m_codeGenerator.emitUnhandledInstruction(inst, fmt::format("Unhandled MMI instruction: function 0x{:X}", function));
        }
    }

}
```

#### 补丁 5：`ps2xRecomp/src/lib/fpu_translator.cpp`（完整文件）

=== FILE: ps2xRecomp/src/lib/fpu_translator.cpp ===
```cpp
#include "ps2recomp/Translators/fpu_translator.h"
#include "ps2recomp/code_generator.h"
#include "ps2recomp/codegen_helpers.h"
#include "ps2recomp/instructions.h"
#include "ps2recomp/types.h"

#include <cmath>
#include <cstdlib>
#include <fmt/format.h>
#include <sstream>

namespace ps2recomp
{
    namespace
    {
        bool isFastCodegenEnabled() noexcept
        {
            static const bool enabled = []() noexcept
            {
                const char *env = std::getenv("PS2_RECOMP_OPT_FAST_CODEGEN");
                return env != nullptr && env[0] == '1' && env[1] == '\0';
            }();
            return enabled;
        }

        // 无分支更新 FCR31 条件位（bit 23），避免 Haswell 分支预测惩罚
        std::string emitFpuCompare(bool fast, const char *macroName, uint32_t fs, uint32_t ft)
        {
            if (fast)
            {
                return fmt::format("ctx->fcr31 = (ctx->fcr31 & ~0x800000u) | (static_cast<uint32_t>({}(ctx->f[{}], ctx->f[{}])) << 23);",
                                   macroName, fs, ft);
            }
            return fmt::format("ctx->fcr31 = ({}(ctx->f[{}], ctx->f[{}])) ? (ctx->fcr31 | 0x800000) : (ctx->fcr31 & ~0x800000);",
                               macroName, fs, ft);
        }
    }

    FpuTranslator::FpuTranslator(CodeGenerator &codeGenerator)
        : m_codeGenerator(codeGenerator)
    {
    }

    std::string FpuTranslator::translate(const Instruction &inst)
    {
        const bool fast = isFastCodegenEnabled();
        uint8_t format = inst.rs; // Format field
        uint32_t ft = inst.rt;    // FPU source register
        uint32_t fs = inst.rd;    // FPU source register
        uint32_t fd = inst.sa;    // FPU destination register
        uint32_t function = inst.function;

        switch (format)
        {
        case COP1_MF:
            if (fast && ft == 0)
                return "";
            return fmt::format("{{ uint32_t bits; std::memcpy(&bits, &ctx->f[{}], sizeof(bits)); SET_GPR_U32(ctx, {}, bits); }}", fs, ft);
        case COP1_MT:
            return fmt::format("{{ uint32_t bits = GPR_U32(ctx, {}); std::memcpy(&ctx->f[{}], &bits, sizeof(bits)); }}", ft, fs);
        case COP1_CF:
            if (fast && ft == 0)
                return "";
            if (fs == 31)
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->fcr31);", ft); // FCR31 contains status/control
            if (fs == 0)
                return fmt::format("SET_GPR_U32(ctx, {}, 0x00000000);", ft); // FCR0 is the FPU implementation register
            return fmt::format("SET_GPR_U32(ctx, {}, 0); // Unimplemented FCR{}", ft, fs);
        case COP1_CT:
            if (fs == 31)
                return fmt::format("ctx->fcr31 = GPR_U32(ctx, {}) & 0x0183FFFF;", ft);
            else
                return fmt::format("// CTC1 to FCR{} ignored", fs);
        case COP1_BC:
            return "// FPU branch instruction - handled elsewhere";
        case COP1_S:
            switch (function)
            {
            case COP1_S_ADD:
                return fmt::format("ctx->f[{}] = FPU_ADD_S(ctx->f[{}], ctx->f[{}]);", fd, fs, ft);
            case COP1_S_SUB:
                return fmt::format("ctx->f[{}] = FPU_SUB_S(ctx->f[{}], ctx->f[{}]);", fd, fs, ft);
            case COP1_S_MUL:
                return fmt::format("ctx->f[{}] = FPU_MUL_S(ctx->f[{}], ctx->f[{}]);", fd, fs, ft);
            case COP1_S_DIV:
                // The EE has no Inf/NaN: x/0 gives +-max (sign of fs xor ft), see ps2_fdiv.
                return fmt::format("{{ if (ctx->f[{}] == 0.0f){} ctx->fcr31 |= 0x100000; /* DZ flag */ "
                                   "ctx->f[{}] = FPU_DIV_S(ctx->f[{}], ctx->f[{}]); }}",
                                   ft, fast ? " [[unlikely]]" : "", fd, fs, ft);
            case COP1_S_SQRT:
                // The R5900 encodes SQRT.S as fd, ft (fs is zero), unlike MIPS-I's fd, fs.
                return fmt::format("ctx->f[{}] = FPU_SQRT_S(ctx->f[{}]);", fd, ft);
            case COP1_S_ABS:
                return fmt::format("ctx->f[{}] = FPU_ABS_S(ctx->f[{}]);", fd, fs);
            case COP1_S_MOV:
                if (fast && fd == fs)
                    return "";
                return fmt::format("ctx->f[{}] = FPU_MOV_S(ctx->f[{}]);", fd, fs);
            case COP1_S_NEG:
                return fmt::format("ctx->f[{}] = FPU_NEG_S(ctx->f[{}]);", fd, fs);
            case COP1_S_ROUND_W:
                return fmt::format("{{ int32_t tmp = FPU_ROUND_W_S(ctx->f[{}]); std::memcpy(&ctx->f[{}], &tmp, sizeof(tmp)); }}", fs, fd);
            case COP1_S_TRUNC_W:
                return fmt::format("{{ int32_t tmp = FPU_TRUNC_W_S(ctx->f[{}]); std::memcpy(&ctx->f[{}], &tmp, sizeof(tmp)); }}", fs, fd);
            case COP1_S_CEIL_W:
                return fmt::format("{{ int32_t tmp = FPU_CEIL_W_S(ctx->f[{}]); std::memcpy(&ctx->f[{}], &tmp, sizeof(tmp)); }}", fs, fd);
            case COP1_S_FLOOR_W:
                return fmt::format("{{ int32_t tmp = FPU_FLOOR_W_S(ctx->f[{}]); std::memcpy(&ctx->f[{}], &tmp, sizeof(tmp)); }}", fs, fd);
            case COP1_S_CVT_W:
                return fmt::format("{{ int32_t tmp = FPU_CVT_W_S(ctx->f[{}]); std::memcpy(&ctx->f[{}], &tmp, sizeof(tmp)); }}", fs, fd);
            case COP1_S_RSQRT:
                // RSQRT.S fd, fs, ft computes fs / sqrt(ft), not 1 / sqrt(fs).
                return fmt::format("ctx->f[{}] = FPU_RSQRT_S(ctx->f[{}], ctx->f[{}]);", fd, fs, ft);
            case COP1_S_ADDA:
                return fmt::format("FPU_SET_ACC(ctx, FPU_ADD_S(ctx->f[{}], ctx->f[{}]));", fs, ft);
            case COP1_S_SUBA:
                return fmt::format("FPU_SET_ACC(ctx, FPU_SUB_S(ctx->f[{}], ctx->f[{}]));", fs, ft);
            case COP1_S_MULA:
                return fmt::format("FPU_SET_ACC(ctx, FPU_MUL_S(ctx->f[{}], ctx->f[{}]));", fs, ft);
            case COP1_S_MADD:
                return fmt::format("ctx->f[{}] = FPU_ADD_S(ctx->f_acc, FPU_MUL_S(ctx->f[{}], ctx->f[{}]));", fd, fs, ft);
            case COP1_S_MSUB:
                return fmt::format("ctx->f[{}] = FPU_SUB_S(ctx->f_acc, FPU_MUL_S(ctx->f[{}], ctx->f[{}]));", fd, fs, ft);
            case COP1_S_MADDA:
                return fmt::format("FPU_SET_ACC(ctx, FPU_ADD_S(ctx->f_acc, FPU_MUL_S(ctx->f[{}], ctx->f[{}])));", fs, ft);
            case COP1_S_MSUBA:
                return fmt::format("FPU_SET_ACC(ctx, FPU_SUB_S(ctx->f_acc, FPU_MUL_S(ctx->f[{}], ctx->f[{}])));", fs, ft);
            case COP1_S_MAX:
                return fmt::format("ctx->f[{}] = std::max(ctx->f[{}], ctx->f[{}]);", fd, fs, ft);
            case COP1_S_MIN:
                return fmt::format("ctx->f[{}] = std::min(ctx->f[{}], ctx->f[{}]);", fd, fs, ft);
            case COP1_S_C_F:
                return fmt::format("ctx->fcr31 &= ~0x800000;");
            case COP1_S_C_UN:
                return emitFpuCompare(fast, "FPU_C_UN_S", fs, ft);
            case COP1_S_C_EQ:
                return emitFpuCompare(fast, "FPU_C_EQ_S", fs, ft);
            case COP1_S_C_UEQ:
                return emitFpuCompare(fast, "FPU_C_UEQ_S", fs, ft);
            case COP1_S_C_OLT:
                return emitFpuCompare(fast, "FPU_C_OLT_S", fs, ft);
            case COP1_S_C_ULT:
                return emitFpuCompare(fast, "FPU_C_ULT_S", fs, ft);
            case COP1_S_C_OLE:
                return emitFpuCompare(fast, "FPU_C_OLE_S", fs, ft);
            case COP1_S_C_ULE:
                return emitFpuCompare(fast, "FPU_C_ULE_S", fs, ft);
            case COP1_S_C_SF:
                return fmt::format("ctx->fcr31 &= ~0x800000;");
            case COP1_S_C_NGLE:
                return emitFpuCompare(fast, "FPU_C_NGLE_S", fs, ft);
            case COP1_S_C_SEQ:
                return emitFpuCompare(fast, "FPU_C_SEQ_S", fs, ft);
            case COP1_S_C_NGL:
                return emitFpuCompare(fast, "FPU_C_NGL_S", fs, ft);
            case COP1_S_C_LT:
                return emitFpuCompare(fast, "FPU_C_LT_S", fs, ft);
            case COP1_S_C_NGE:
                return emitFpuCompare(fast, "FPU_C_NGE_S", fs, ft);
            case COP1_S_C_LE:
                return emitFpuCompare(fast, "FPU_C_LE_S", fs, ft);
            case COP1_S_C_NGT:
                return emitFpuCompare(fast, "FPU_C_NGT_S", fs, ft);
            default:
                return m_codeGenerator.emitUnhandledInstruction(inst, fmt::format("Unhandled FPU.S instruction: function 0x{:X}", function));
            }
        case COP1_W:
            switch (function)
            {
            case COP1_W_CVT_S:
                return fmt::format("{{ int32_t tmp; std::memcpy(&tmp, &ctx->f[{}], sizeof(tmp)); ctx->f[{}] = FPU_CVT_S_W(tmp); }}", fs, fd);
            default:
                return m_codeGenerator.emitUnhandledInstruction(inst, fmt::format("Unhandled FPU.W instruction: function 0x{:X}", function));
            }
        default:
            return m_codeGenerator.emitUnhandledInstruction(inst, fmt::format("Unhandled FPU instruction: format 0x{:X}, function 0x{:X}", format, function));
        }
    }

}
```

#### 补丁 6：`ps2xRecomp/src/lib/cop0_translator.cpp`（完整文件）

=== FILE: ps2xRecomp/src/lib/cop0_translator.cpp ===
```cpp
#include "ps2recomp/Translators/cop0_translator.h"
#include "ps2recomp/code_generator.h"
#include "ps2recomp/codegen_helpers.h"
#include "ps2recomp/instructions.h"
#include "ps2recomp/types.h"

#include <cmath>
#include <cstdlib>
#include <fmt/format.h>
#include <sstream>

namespace ps2recomp
{
    namespace
    {
        bool isFastCodegenEnabled() noexcept
        {
            static const bool enabled = []() noexcept
            {
                const char *env = std::getenv("PS2_RECOMP_OPT_FAST_CODEGEN");
                return env != nullptr && env[0] == '1' && env[1] == '\0';
            }();
            return enabled;
        }
    }

    Cop0Translator::Cop0Translator(CodeGenerator &codeGenerator)
        : m_codeGenerator(codeGenerator)
    {
    }

    std::string Cop0Translator::translate(const Instruction &inst)
    {
        const bool fast = isFastCodegenEnabled();
        uint32_t format = inst.rs; // Format field
        uint32_t rt = inst.rt;     // GPR register
        uint32_t rd = inst.rd;     // COP0 register

        switch (format)
        {
        case COP0_MF:
            if (fast && rt == 0)
                return "";
            switch (rd)
            {
            case COP0_REG_INDEX:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_index);", rt);
            case COP0_REG_RANDOM:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_random);", rt);
            case COP0_REG_ENTRYLO0:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_entrylo0);", rt);
            case COP0_REG_ENTRYLO1:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_entrylo1);", rt);
            case COP0_REG_CONTEXT:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_context);", rt);
            case COP0_REG_PAGEMASK:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_pagemask);", rt);
            case COP0_REG_WIRED:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_wired);", rt);
            case COP0_REG_BADVADDR:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_badvaddr);", rt);
            case COP0_REG_COUNT:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_count);", rt);
            case COP0_REG_ENTRYHI:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_entryhi);", rt);
            case COP0_REG_COMPARE:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_compare);", rt);
            case COP0_REG_STATUS:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_status);", rt);
            case COP0_REG_CAUSE:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_cause);", rt);
            case COP0_REG_EPC:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_epc);", rt);
            case COP0_REG_PRID:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_prid);", rt);
            case COP0_REG_CONFIG:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_config);", rt);
            case COP0_REG_BADPADDR:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_badpaddr);", rt);
            case COP0_REG_DEBUG:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_debug);", rt);
            case COP0_REG_PERF:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_perf);", rt);
            case COP0_REG_TAGLO:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_taglo);", rt);
            case COP0_REG_TAGHI:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_taghi);", rt);
            case COP0_REG_ERROREPC:
                return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_errorepc);", rt);
            default:
                return fmt::format("SET_GPR_S32(ctx, {}, 0);  // Unimplemented COP0 register {}", rt, rd);
            }
        case COP0_MT:
            switch (rd)
            {
            case COP0_REG_INDEX:
                return fmt::format("ctx->cop0_index = GPR_U32(ctx, {}) & 0x3F;", rt);
            case COP0_REG_RANDOM:
                return "// MTC0 to RANDOM register ignored (read-only)";
            case COP0_REG_ENTRYLO0:
                return fmt::format("ctx->cop0_entrylo0 = GPR_U32(ctx, {}) & 0x3FFFFFFF;", rt);
            case COP0_REG_ENTRYLO1:
                return fmt::format("ctx->cop0_entrylo1 = GPR_U32(ctx, {}) & 0x3FFFFFFF;", rt);
            case COP0_REG_CONTEXT:
                return fmt::format("ctx->cop0_context = (ctx->cop0_context & 0xFF800000) | (GPR_U32(ctx, {}) & 0x7FFFFF);", rt);
            case COP0_REG_PAGEMASK:
                return fmt::format("ctx->cop0_pagemask = GPR_U32(ctx, {}) & 0x01FFE000;", rt);
            case COP0_REG_WIRED:
                return fmt::format("ctx->cop0_wired = GPR_U32(ctx, {}) & 0x3F; ctx->cop0_random = 47;", rt);
            case COP0_REG_BADVADDR:
                return "// MTC0 to BADVADDR register ignored (read-only)";
            case COP0_REG_COUNT:
                return fmt::format("ctx->cop0_count = GPR_U32(ctx, {});", rt);
            case COP0_REG_ENTRYHI:
                return fmt::format("ctx->cop0_entryhi = GPR_U32(ctx, {}) & 0xC00000FF;", rt);
            case COP0_REG_COMPARE:
                return fmt::format("ctx->cop0_compare = GPR_U32(ctx, {}); ctx->cop0_cause &= ~0x8000;", rt);
            case COP0_REG_STATUS:
                return fmt::format("ctx->cop0_status = GPR_U32(ctx, {}) & 0xFF57FFFF;", rt);
            case COP0_REG_CAUSE:
                return fmt::format("ctx->cop0_cause = (ctx->cop0_cause & ~0x00000300) | (GPR_U32(ctx, {}) & 0x00000300);", rt);
            case COP0_REG_EPC:
                return fmt::format("ctx->cop0_epc = GPR_U32(ctx, {});", rt);
            case COP0_REG_PRID:
                return "// MTC0 to PRID register ignored (read-only)";
            case COP0_REG_CONFIG:
                return fmt::format("ctx->cop0_config = (ctx->cop0_config & ~0x7) | (GPR_U32(ctx, {}) & 0x7);", rt);
            case COP0_REG_BADPADDR:
                return "// MTC0 to BADPADDR register ignored (read-only)";
            case COP0_REG_DEBUG:
                return fmt::format("ctx->cop0_debug = GPR_U32(ctx, {});", rt);
            case COP0_REG_PERF:
                return fmt::format("ctx->cop0_perf = GPR_U32(ctx, {});", rt);
            case COP0_REG_TAGLO:
                return fmt::format("ctx->cop0_taglo = GPR_U32(ctx, {});", rt);
            case COP0_REG_TAGHI:
                return fmt::format("ctx->cop0_taghi = GPR_U32(ctx, {});", rt);
            case COP0_REG_ERROREPC:
                return fmt::format("ctx->cop0_errorepc = GPR_U32(ctx, {});", rt);
            default:
                return fmt::format("// Unimplemented MTC0 to COP0 {}", rd);
            }
        case COP0_BC:
            return fmt::format("// BC0 (Condition: 0x{:X}) - Handled by branch logic", rt);
        case COP0_CO:
        {
            // 快路径复用已解码的 inst.function，避免重复位域提取
            uint8_t function = fast ? static_cast<uint8_t>(inst.function) : FUNCTION(inst.raw);
            switch (function)
            {
            case COP0_CO_TLBR:
                return fmt::format("runtime->handleTLBR(rdram, ctx);");
            case COP0_CO_TLBWI:
                return fmt::format("runtime->handleTLBWI(rdram, ctx);");
            case COP0_CO_TLBWR:
                return fmt::format("runtime->handleTLBWR(rdram, ctx);");
            case COP0_CO_TLBP:
                return fmt::format("runtime->handleTLBP(rdram, ctx);");
            case COP0_CO_ERET:
                return fmt::format(
                    "if (ctx->cop0_status & 0x4){} {{ \n" // Check ERL bit (bit 2)
                    "    ctx->pc = ctx->cop0_errorepc; \n"
                    "    ctx->cop0_status &= ~0x4; \n" // Clear ERL bit
                    "}} else {{ \n"                    // If ERL is not set, use EPC and clear EXL (bit 1)
                    "    ctx->pc = ctx->cop0_epc; \n"  // Note: If neither ERL/EXL set, behavior is undefined; using EPC is common.
                    "    ctx->cop0_status &= ~0x2; \n" // Clear EXL bit
                    "}} \n
WebChannel 会话已建立并关闭 (SID=a2uhN_...NFMw)
执行阶段: ROUTED -> STREAMING -> RESUMABLE
实际响应模型: Neon High
会话坐标: conversationId=c_dbf6c53e4bb6d114 requestId=r_bb60b3cdde369702 responseId=rc_74baab36362ab1bf
生成遥测: 出 27.7K tok · 解码 161.5 t/s (峰值 426) · 端到端 101.4 t/s · 首字 100.0s · 总 273.4s

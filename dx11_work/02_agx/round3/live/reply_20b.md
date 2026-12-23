生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补全VU1防护代码及复核清单
[Agent 状态] 补全VU1安全卫士与待核清单
[思考] 读取源码文件以恢复截断内容
模型输出:
### 一、补全 `src/lib/vu/ps2_vu1_safety_guards.h`（接上文 `class Vu1Q` 断点）及配套调用块

=== FILE: src/lib/vu/ps2_vu1_safety_guards.h ===
```cpp
// （接上文 `AreSpeculatedLanesSatisfied` 之后，从 `class Vu1QwordUndoLog` 续写至文件末尾）

// E.12 / R2-57 UndoLog:
// - Snapshots original 16-byte qword strictly BEFORE the first VU write to each qword index.
// - On failure, rolls back ALL modified qwords in reverse order and returns false to exact interpreter.
// - Never implements lazy undo (a snapshot taken after any write violates E.12).
class Vu1QwordUndoLog
{
public:
    struct Entry
    {
        uint16_t qwordIndex = 0u; // 0..1023 within 16KB VU1 data memory
        std::array<uint8_t, 16> originalBytes{};
    };

    void BeginRun(uint32_t reserveEntries = 64u)
    {
        entries_.clear();
        if (entries_.capacity() < reserveEntries)
            entries_.reserve(reserveEntries);
        recordedMask_.fill(0ull);
        active_ = true;
    }

    // MUST be called strictly BEFORE writing vuMem16KB + (qwordIndex & 1023) * 16.
    void RecordBeforeWrite(const uint8_t *vuMem16KB, uint32_t qwordIndex)
    {
        if (!active_ || !vuMem16KB)
            return;
        const uint32_t idx = qwordIndex & (kVu1DataMemQwords - 1u);
        const uint64_t bit = 1ull << (idx & 63u);
        if ((recordedMask_[idx >> 6u] & bit) != 0ull)
            return; // Original pre-run qword already snapshotted.

        recordedMask_[idx >> 6u] |= bit;
        Entry e{};
        e.qwordIndex = static_cast<uint16_t>(idx);
        std::memcpy(e.originalBytes.data(), vuMem16KB + static_cast<size_t>(idx) * 16u, 16u);
        entries_.push_back(e);
    }

    // Commits run without rollback.
    void Commit() noexcept
    {
        entries_.clear();
        recordedMask_.fill(0ull);
        active_ = false;
    }

    // Full reverse-order rollback of all modified qwords; always returns false for exact interpreter fallback.
    bool RollbackAndReturnFalse(uint8_t *vuMem16KB) noexcept
    {
        if (vuMem16KB && active_)
        {
            for (size_t i = entries_.size(); i > 0u; --i)
            {
                const Entry &e = entries_[i - 1u];
                std::memcpy(vuMem16KB + static_cast<size_t>(e.qwordIndex) * 16u,
                            e.originalBytes.data(),
                            16u);
            }
        }
        entries_.clear();
        recordedMask_.fill(0ull);
        active_ = false;
        return false;
    }

    size_t RecordedQwordCount() const noexcept { return entries_.size(); }
    bool IsActive() const noexcept { return active_; }

private:
    std::vector<Entry> entries_;
    std::array<uint64_t, kVu1DataMemQwords / 64u> recordedMask_{};
    bool active_ = false;
};

// Optional verification switches (both default OFF, parsed once at init, zero hot-path getenv).
struct Vu1SafetyDebugConfig
{
    bool forceFallbackReplay = false; // PS2X_VU1_FORCE_FALLBACK_REPLAY=1 (forces rollback+replay baseline check)
    bool checkSingleWriter = false;   // PS2X_VU1_UNDO_CHECK=1 (verifies no concurrent writer to 16KB VU1 mem)
};

inline Vu1SafetyDebugConfig LoadVu1SafetyDebugConfigFromEnvOnce() noexcept
{
    auto parseBool = [](const char *name) noexcept -> bool
    {
        const char *raw = std::getenv(name);
        return raw != nullptr &&
               (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
                std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0);
    };
    Vu1SafetyDebugConfig cfg{};
    cfg.forceFallbackReplay = parseBool("PS2X_VU1_FORCE_FALLBACK_REPLAY");
    cfg.checkSingleWriter = parseBool("PS2X_VU1_UNDO_CHECK");
    return cfg;
}

// Lightweight single-writer concurrency detector for 16KB VU1 data memory during native run (E.12).
class Vu1Mem16KBConcurrencyGuard
{
public:
    bool TryEnter(bool checkEnabled) noexcept
    {
        if (!checkEnabled)
            return true;
        return !inUse_.exchange(true, std::memory_order_acq_rel);
    }

    void Leave(bool checkEnabled) noexcept
    {
        if (!checkEnabled)
            return;
        inUse_.store(false, std::memory_order_release);
    }

private:
    std::atomic<bool> inUse_{false};
};

} // namespace ps2x::vu1
```

=== FILE: src/lib/vu/ps2_vu1_core.cpp ===
```cpp
// === 配套调用块：VU1 原生/快引擎统一入口守卫 + 写前 UndoLog 与全量回滚闭环 ===
// 遵守 E.12 / R2-57 红线：
// 1. 入口 5 条件任一成立立即 decline(0) 退精确解释器；
// 2. 可选单写者守卫（PS2X_VU1_UNDO_CHECK=1）检测到并发写同一 16KB 时立即退精确解释器；
// 3. 首次 VU 写之前调用 undoLog.BeginRun(...)；执行失败或开启 PS2X_VU1_FORCE_FALLBACK_REPLAY=1 时，
//    先逆序全量回滚全部已改写 qword，再 return false 交精确解释器重跑。

bool ExecuteVu1NativeBlockWithGuards(const ps2x::vu1::Vu1EntryGuardState &entryState,
                                     const ps2x::vu1::Vu1SafetyDebugConfig &dbgCfg,
                                     ps2x::vu1::Vu1Mem16KBConcurrencyGuard &memGuard,
                                     ps2x::vu1::Vu1QwordUndoLog &undoLog,
                                     uint8_t *vuMem16KB,
                                     uint64_t reqLanes,
                                     uint64_t knownLanes,
                                     bool (*despeculateFn)(void *ctx),
                                     bool (*runNativeBodyFn)(void *ctx, ps2x::vu1::Vu1QwordUndoLog &log),
                                     void *ctx)
{
    if (ps2x::vu1::ShouldDeclineNativeEntry(entryState))
        return false;

    if (!memGuard.TryEnter(dbgCfg.checkSingleWriter))
        return false;

    if (!ps2x::vu1::AreSpeculatedLanesSatisfied(reqLanes, knownLanes))
    {
        if (!despeculateFn || !despeculateFn(ctx))
        {
            memGuard.Leave(dbgCfg.checkSingleWriter);
            return false;
        }
    }

    // Snapshot strictly BEFORE first VU write (no lazy undo).
    undoLog.BeginRun(64u);
    const bool bodyOk = runNativeBodyFn ? runNativeBodyFn(ctx, undoLog) : false;

    if (!bodyOk || dbgCfg.forceFallbackReplay)
    {
        const bool ret = undoLog.RollbackAndReturnFalse(vuMem16KB);
        memGuard.Leave(dbgCfg.checkSingleWriter);
        return ret; // always false -> exact interpreter replay
    }

    undoLog.Commit();
    memGuard.Leave(dbgCfg.checkSingleWriter);
    return true;
}
```

---

### 二、第 4 节：待核清单（R2-61 遗留项 + R2-62 生成器同步纪律在本仓库的核对口径）

| 编号 | 待核项目 | 本地 HEAD 需检查的文件 / 位置 | 核对判据与最小验证方法 | 当前状态 |
| --- | --- | --- | --- | --- |
| **1** | **`ESIN` 角度约化（mod 2π / 象限折叠）缺失风险** | `src/lib/vu/ps2_vu1_lower.cpp`、EFU 实现与 `vu1_hot_ops.h` | 检查 `ESIN` 入口是否先做周期约化（`mod 2π`）与象限折叠；喂入大角度测试向量（如 `±10π`、`±1000.0`）对比精确参考值，检查多项式截断误差是否发散 | **待实测 / 未验证**（资料中未见源码） |
| **2** | **EFU 多项式系数为 host 浮点近似，未对照真机 EFU 定点微码表** | `src/lib/vu/ps2_vu1_lower.cpp` 及 EFU 常量表 | 核查 `ESIN / EATAN / EEXP / ERSQRT` 等系数来源是否为 host `float/double` 多项式近似；在完成真机 EFU 定点微码表对照前，**不得宣称与真机逐比特等价** | **待实测 / 未验证**（资料中未见源码） |
| **3** | **`vu1_native_hand.inc` 与解释器 / `vu1_hot_ops.h` 逐算子一致性** | `vu1_native_hand.inc`、`ps2_vu1_upper.cpp`、`ps2_vu1_lower.cpp`、`vu1_hot_ops.h` | 逐算子比对 clamp 顺序、NaN/Inf/非规格化处理、`MAXi/MINIi` clamp、`I` 读入、`suppress_vf`（同对 upper 胜出）；通过单指令 fuzz + `PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 对照精确解释器 | **待实测 / 未验证**（资料中未见源码） |
| **4** | **VU0 fast 路径逐指令对照** | VU0 分类器与 fast 执行器（`PS2X_VU0_FAST` / `PS2X_VU0_FAST_CHECK`） | 开启 `PS2X_VU0_FAST=1` 与 `PS2X_VU0_FAST_CHECK=1` 做逐指令对照；确认分类器未覆盖指令严格由 `return false` 拦截，无静默跳过；核实默认开关为 OFF | **待实测 / 未验证**（资料中未见源码） |
| **5** | **状态位 sticky bit 是否建模** | `ps2_vu1_core.cpp`、`ps2_vu1_upper.cpp`、`ps2_vu1_lower.cpp`、`ps2_vu1_detail.h` | 核查 `STATUS` 寄存器中 sticky 位（如 `ZS/DS/IS/OS/US/SS`）在原生/快引擎中是否缺失建模；若缺失，凡含 `FSAND / FSEQ / FSOR / FSSET` 读取 sticky 位的块必须回退精确引擎 | **待实测 / 未验证**（资料中未见源码） |
| **6** | **无 x64 JIT unwind 表** | x64 JIT 发射器 / 代码缓冲区分配处 | 核查是否未调用 Windows `RtlAddFunctionTable` / 未注册 `.pdata` unwind 信息；若缺失，JIT 帧内发生 SEH 异常/崩溃时栈回溯会断裂，需标记为已知稳定性风险 | **待实测 / 未验证**（资料中未见源码） |
| **7** | **RWX 1GB 内存权限** | x64 JIT 内存分配（`VirtualAlloc`） | 核查是否一次性映射 1 GB `PAGE_EXECUTE_READWRITE` 且未做 `RW -> RX` 权限切换（W^X）；在 12 GB 共享 UMA 机器上还需确认仅 `MEM_RESERVE` 按页 `MEM_COMMIT`，不提前吃掉物理内存 | **待实测 / 未验证**（资料中未见源码） |
| **8** | **`vu1n_gen.py` 与 `vu1x::translate` 生成器同步纪律（R2-62）** | `vu1n_gen.py` 与进程内 `vu1x::translate` 实现 | 比对两者对同一微码块的语义规则（branch 检查、`suppress_vf`、lane 推测、clamp）是否同次更新，并运行生成器输出 vs JIT 输出的位级 fuzz 对照 | **待实测 / 未验证**（资料中未见源码） |

---

### 未验证 / 风险

1. **源码不可见与未实机编译（待实测 / 未验证）**：当前会话未提供仓库内 VU1/VIF1/JIT 源码，`ps2_vu1_safety_guards.h` 与 `ExecuteVu1NativeBlockWithGuards` 未在目标仓库实际编译或运行，所有第 4 节核对项均需在本地 `C:\Users\nb\Desktop\ps2recomp`（HEAD=`ad1f68c`）完成实测。
2. **Fast VU 近似与基线对比纪律**：Fast VU 属于语义近似（非逐比特等价），且基线 `fallback=0` 无法覆盖 UndoLog 回滚路径；验收时必须开启 `PS2X_VU1_FORCE_FALLBACK_REPLAY=1`（默认 OFF）与纯精确解释器做逐帧对照，才能验证回滚无漏写。
3. **2C/4T + UMA 性能优先级**：在 GS/DX11 绘制墙仍是主要瓶颈前，对 VU1 的改动应仅限于正确性与回退安全红线，不引入高开销常驻校验或对 VU1 做 AVX2 宽度堆砌（实测 0% 收益）。
WebChannel 会话已建立并关闭 (SID=G7hEQT...Dflg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_4c67a2456b2a8875 responseId=rc_a3b3341c616cecab
生成遥测: 出 2.9K tok · 解码 148.3 t/s (峰值 205) · 端到端 57.1 t/s · 首字 27.1s · 总 51.0s

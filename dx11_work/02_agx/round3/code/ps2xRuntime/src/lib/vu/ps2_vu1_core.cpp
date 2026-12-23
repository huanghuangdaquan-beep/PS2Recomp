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

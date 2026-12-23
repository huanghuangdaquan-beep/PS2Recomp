// 落点：ps2xRuntime/src/lib/ps2_runtime.cpp :: PS2Runtime::initialize() 末尾
// 插入位置：现有模块初始化全部完成后、return true 之前
{
    auto &recompGate = ps2x::runtime::GetGlobalRecompGate();
    recompGate.initializeOnce();
    // S1 默认 PS2X_RECOMP_SELFCHECK=0，此处不触发任何执行路径变更
    if (recompGate.selfCheckCfg.enabled)
    {
        // 运行确定性空跑快照自检，验证 CompareEeSnapshots / CompareVu1Snapshots 与熔断器通路
        ps2x::selfcheck::EeStateSnapshot zeroEe{};
        const auto eeRep = ps2x::selfcheck::CompareEeSnapshots(zeroEe, zeroEe, 0u);
        ps2x::selfcheck::Vu1StateSnapshot zeroVu{};
        zeroVu.hasVuData = true;
        const auto vuRep = ps2x::selfcheck::CompareVu1Snapshots(zeroVu, zeroVu, 0u);
        if (eeRep.severity != ps2x::selfcheck::DiffSeverity::ExactMatch ||
            vuRep.severity != ps2x::selfcheck::DiffSeverity::ExactMatch)
        {
            recompGate.tripEeFastPath();
            recompGate.tripVu1FastPath();
        }
    }
}
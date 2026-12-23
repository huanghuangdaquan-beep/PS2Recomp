// 将 S2 表开关与 S1 熔断器同步：默认 PS2X_RECOMP_FAST_DISPATCH=0 时为 false
        m_fastDispatchTable.setEnabled(isEeFastDispatchActive());
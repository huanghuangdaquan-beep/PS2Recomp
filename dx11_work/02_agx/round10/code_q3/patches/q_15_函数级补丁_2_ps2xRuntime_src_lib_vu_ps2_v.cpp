// S3 VU1 native 槽：默认 PS2X_VU1_NATIVE=0 直接跳过；命中合法直线块走 bridge，
    // 任一守卫/编译/执行违例或强回放均无损回滚并立即落入下方精确解释器循环。
    if (IsVu1NativeEntryEnabledOnce() && m_unit == Unit::VU1)
    {
        while (m_cycle < budgetEnd && !m_stopRequested &&
               tryExecuteNativeBlock(vuCode, codeSize, vuData, dataSize, gs, memory, budgetEnd))
        {
            if (m_state.pc + 8u > codeSize)
            {
                break;
            }
        }
    }
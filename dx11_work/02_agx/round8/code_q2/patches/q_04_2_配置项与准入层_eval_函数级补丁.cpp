// 深度门控（严格沿用仓库 ZMSK 极性：zmask==true 禁写，zmask==false 允许写）
    const bool zWriteEnabled = !gs.zbuf.zmask;
    if (!ctx.enableZ32Depth)
    {
        // 默认基线（PS2X_DX11_Z32_DEPTH=0）：仅放行禁写 + ZTST=ALWAYS(1)，旧行为零改动
        if (zWriteEnabled || test.ztst != 1u)
        {
            return Reject(GSDx11RejectReason::DepthTestOrWrite);
        }
    }
    else
    {
        // ZTE=0 与 DATE=1（含 DATM）一律回退 CPU；仅承接 Z32/Z24
        const uint8_t zpsm = static_cast<uint8_t>(gs.zbuf.psm & 0x3Fu);
        const bool isZ32OrZ24 = (zpsm == GS_PSM_Z32 || zpsm == GS_PSM_Z24);
        if (!test.zte || test.date || !isZ32OrZ24)
        {
            return Reject(GSDx11RejectReason::DepthTestOrWrite);
        }
        if (ctx.mode == GSDx11PathMode::HwRtExperimental)
        {
            // HW_RT/DSV 路径：Z32 在 D32_FLOAT 下有损 -> 回退 CPU；反深度归一化未完成前仅放行 ALWAYS(1)
            if (zpsm != GS_PSM_Z24 || !ctx.depthDsvReady)
            {
                return Reject(GSDx11RejectReason::DepthTestOrWrite);
            }
            if (!ctx.zReverseNormReady && test.ztst != 1u)
            {
                return Reject(GSDx11RejectReason::DepthTestOrWrite);
            }
        }
        else if (test.ztst > 3u)
        {
            // M1 UAV 路径：PS 在 g_vram 中以 32/24 位精确整数完成 Z 测（0/1/2/3）与写回
            return Reject(GSDx11RejectReason::DepthTestOrWrite);
        }
    }
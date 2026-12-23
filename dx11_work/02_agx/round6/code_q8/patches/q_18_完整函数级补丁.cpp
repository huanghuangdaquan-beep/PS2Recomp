// gs_gl_device.cpp ProbeCapabilities 中在 caps_.hasSync 之后追加：
    GSGlInt maxDualSrc = 0;
    procs_.GetIntegerv(gs_gl_const::kMaxDualSourceDrawBuffers, &maxDualSrc);
    // GL 3.3+ 核心或 GL_ARB_blend_func_extended 且至少支持 1 个双源绘制缓冲
    caps_.hasDualSourceBlend = (caps_.majorVersion > 3u || (caps_.majorVersion == 3u && caps_.minorVersion >= 3u)) &&
                               (maxDualSrc >= 1);
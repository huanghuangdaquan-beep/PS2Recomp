// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp (LoadGSGlConfigFromEnv 内插入) ===
    if (const auto v = ReadEnvBool("PS2X_GL_PBO_CROSS_SOURCE_SYNC"); v.has_value())
    {
        cfg.pboCrossSourceBlockingHarvest = *v;
    }
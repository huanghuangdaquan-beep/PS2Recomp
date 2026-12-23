// 落点：ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp 第 154 行
    // 默认 0(false)；与既有 enableSwizzleC16 对齐，兼容测试脚本中的 PS2X_GS_SWIZZLE_C16 别名
    cfg.enableSwizzleC16 = ParseBoolEnv("PS2X_DX11_SWIZZLE_C16",
                                        ParseBoolEnv("PS2X_GS_SWIZZLE_C16", false));
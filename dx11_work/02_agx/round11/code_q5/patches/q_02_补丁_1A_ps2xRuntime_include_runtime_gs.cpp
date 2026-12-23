// 落点 1：enum class GSDx11RejectReason 末尾
    XyOffset,
    // 默认关（enableSwizzleC16=false）时显式拒收 CT16/CT16S 帧缓冲，回退 CPU 精确 swizzle 路径
    UnsupportedC16Layout,
};

// 落点 2：struct GSDx11EvalContext 成员列表
    bool enableZ32Depth = false;
    // 透传 GSDx11Config::enableSwizzleC16（默认 false，对应 PS2X_DX11_SWIZZLE_C16 / PS2X_GS_SWIZZLE_C16）
    bool enableSwizzleC16 = false;
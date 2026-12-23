// 落点 A：enum class GSDx11RejectReason 末尾（紧跟 XyOffset 之后）
    XyOffset,
    // 默认关（enableSwizzleC16=false）时拒收 CT16/CT16S 帧缓冲，显式回退 CPU 精确 swizzle 路径
    UnsupportedC16Layout,
};

// 落点 B：struct GSDx11EvalContext 成员列表（紧跟 enableZ32Depth 之后）
    bool enableZ32Depth = false;
    // 默认 0：对应 GSDx11Config::enableSwizzleC16（PS2X_DX11_SWIZZLE_C16 / PS2X_GS_SWIZZLE_C16）
    bool enableSwizzleC16 = false;
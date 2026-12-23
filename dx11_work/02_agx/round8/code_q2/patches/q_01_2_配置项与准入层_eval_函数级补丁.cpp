// R6-D2：非索引纹理经 C++ GSMem 解 swizzle 上传 R8G8B8A8_UNORM 槽位 + HLSL Load 采样
    // env: PS2X_DX11_TEX_MIRROR_LAYOUT，默认 false (0)
    bool enableTexMirrorLayout = false;
    // R6-D3：CT16 / CT16S swizzle 地址（env: PS2X_DX11_SWIZZLE_C16，默认 false）
    bool enableSwizzleC16 = false;
    // R6-D3：Z32 / Z24 swizzle 地址（env: PS2X_DX11_SWIZZLE_Z32，默认 false）
    bool enableSwizzleZ32 = false;
    // Q2-②：I_Z32 / Z24 DX 深度写与深度测试最小路径（env: PS2X_DX11_Z32_DEPTH，默认 false）
    bool enableZ32Depth = false;
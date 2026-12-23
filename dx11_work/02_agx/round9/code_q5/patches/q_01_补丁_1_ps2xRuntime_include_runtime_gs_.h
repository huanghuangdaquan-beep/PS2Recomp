// R6-D2：非索引纹理解码槽开关与就绪态（默认 false，不影响旧路径）
    bool enableTexMirrorLayout = false;
    bool nonIndexedTexReady = false;
    // Q5-②：I_Z32 / Z24 深度写开关与 DSV 能力状态（默认 false，不影响旧路径）
    bool enableZ32Depth = false;
    bool depthTargetReady = false;
    bool supportsD24S8 = false;
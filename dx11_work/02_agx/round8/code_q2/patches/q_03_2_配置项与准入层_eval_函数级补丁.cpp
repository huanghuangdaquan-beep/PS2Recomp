bool enableNonIndexedTexSlot = false; // enableTexMirrorLayout && nonIdxTex_->Ready()
    bool enableZ32Depth = false;          // PS2X_DX11_Z32_DEPTH（默认 false）
    bool depthDsvReady = false;           // HW_RT/DSV 路径是否支持当前 zpsm
    bool zReverseNormReady = false;       // 反深度归一化完成前强制 false，禁套用 DSV GEQUAL/GREATER
// gs_dx11_config.h
    bool useBatcherV2 = false;            // env: PS2X_DX11_BATCHER_V2 (默认 0)
    bool useBatcherV2SpriteIb = false;    // env: PS2X_DX11_BATCHER_V2_SPRITE_IB (默认 0)
    bool useBatcherV2UavInst = false;     // env: PS2X_DX11_BATCHER_V2_UAV_INST (默认 0)
    bool useBatcherV2Swizzle = true;      // env: PS2X_DX11_TEX_SWIZZLE (默认 1)
    uint32_t useBatcherV2MaxPrims = 256u; // env: PS2X_DX11_BATCHER_V2_MAX_PRIMS (1..1024, 默认 256)

// gs_dx11_config.cpp
    cfg.useBatcherV2 = ParseBoolEnv("PS2X_DX11_BATCHER_V2", false);
    cfg.useBatcherV2SpriteIb = ParseBoolEnv("PS2X_DX11_BATCHER_V2_SPRITE_IB", false);
    cfg.useBatcherV2UavInst = ParseBoolEnv("PS2X_DX11_BATCHER_V2_UAV_INST", false);
    cfg.useBatcherV2Swizzle = ParseBoolEnv("PS2X_DX11_TEX_SWIZZLE", true);
    cfg.useBatcherV2MaxPrims = ParseUintEnv("PS2X_DX11_BATCHER_V2_MAX_PRIMS", 256u, 1u, 1024u);